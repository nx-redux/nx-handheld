// One window's state: device/display/SD settings, the launch loop, the button state
// shared by the controller panel and the keyboard, and the SD card scripts.
import AppKit
import Combine
import SwiftUI

@MainActor
final class Instance: ObservableObject {
    /// Live instances of this app process, in creation order (DebugControl, quit).
    static private(set) var all: [Instance] = []
    static private var counter = 0

    /// Each platform gets its own default SD folder: Brick and Brick Pro (tg5040) share
    /// one library, Smart Pro S (tg5050) never mixes its .system with theirs.
    nonisolated static func defaultFolder(platform: String) -> URL {
        URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("NXReduxDesktop/\(platform)")
    }
    /// The folder last used for `platform` (Choose… remembers it per platform), else its default.
    nonisolated static func folder(for platform: String) -> URL {
        UserDefaults.standard.string(forKey: "sdFolder.\(platform)").map { URL(fileURLWithPath: $0) }
            ?? defaultFolder(platform: platform)
    }

    /// Where nextui, the dylib, keymap.json, the scripts and repo_root are: the bundle's
    /// Resources (NXDESKTOP_RESOURCES overrides it, e.g. workspace/desktop/build).
    static let resources: URL = {
        if let r = ProcessInfo.processInfo.environment["NXDESKTOP_RESOURCES"], !r.isEmpty {
            return URL(fileURLWithPath: r)
        }
        return Bundle.main.resourceURL ?? URL(fileURLWithPath: ".")
    }()

    let n: Int
    let loop: LaunchLoop
    let keyMap: KeyMap?
    /// The device's buttons. Stored, because every panel button looks itself up here on
    /// each render; keyMap never changes, so only `device` replaces it.
    private(set) var buttons: [PanelButton] = []

    @Published var device: DeviceProfile {
        didSet {
            guard device != oldValue else { return }
            buttons = keyMap?.buttons(for: device) ?? []
            deviceChanged(from: oldValue)
        }
    }
    @Published var mode: DisplayMode {
        didSet {
            UserDefaults.standard.set(mode.rawValue, forKey: "displayMode")
            recomputeScale()
        }
    }
    @Published var sdFolder: URL {
        didSet {
            UserDefaults.standard.set(sdFolder.path, forKey: "sdFolder.\(device.platform)")
            refreshSharing()
        }
    }
    /// The key map popover (here, not @State: the SwiftUI macro plugin is not in the
    /// Command Line Tools).
    @Published var showKeys = false
    /// Points per device pixel for the screen view.
    @Published private(set) var scale: Double = 1
    /// The title of the SD script that is running (Launch etc. are disabled meanwhile).
    @Published private(set) var scriptRunning: String?
    /// Other live instances (any app process) whose SDCARD points at the same folder.
    @Published private(set) var sharing: [String] = []
    /// Buttons nextui currently sees held (lit on the panel), and the latched ones.
    @Published private(set) var lit: Set<String> = []
    @Published private(set) var latched: Set<String> = []

    typealias Source = ButtonState.Source
    private var held = ButtonState()
    /// Every button event sent to nextui, "MENU down" etc. (capped; DebugControl reads it).
    private(set) var pushes: [String] = []

    private(set) weak var window: NSWindow?
    private var keyMonitor: Any?
    private var observers: [NSObjectProtocol] = []
    private var sharingTimer: Timer?
    private var cancellables: Set<AnyCancellable> = []
    private var closed = false
    private var lastScaleNote = ""
    private var script: ScriptRunner?

    init() {
        Instance.counter += 1
        n = Instance.counter
        loop = LaunchLoop(instanceID: "\(getpid())-\(Instance.counter)")
        let d = UserDefaults.standard
        let dev = DeviceProfile.byID(d.string(forKey: "device") ?? "") ?? .brick
        device = dev
        mode = DisplayMode(rawValue: d.string(forKey: "displayMode") ?? "") ?? .devicePixels
        sdFolder = Instance.folder(for: dev.platform)
        do {
            keyMap = try KeyMap(contentsOf: Instance.resources.appendingPathComponent("keymap.json"))
        } catch {
            keyMap = nil
            loop.note("cannot read keymap.json in \(Instance.resources.path): \(error.localizedDescription)")
        }
        buttons = keyMap?.buttons(for: dev) ?? []
        Instance.all.append(self)
        // nextui stopped or exited, or a child (nextui or a tool) starts with an empty
        // input ring: nothing is held any more
        loop.$state.sink { [weak self] st in
            if st != .running { MainActor.assumeIsolated { self?.clearHeld() } }
        }.store(in: &cancellables)
        loop.onChildStart = { [weak self] in self?.clearHeld() }
        let t = Timer(timeInterval: 1.5, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.refreshSharing() }
        }
        RunLoop.main.add(t, forMode: .common)
        sharingTimer = t
    }

    func button(_ token: String) -> PanelButton? { buttons.first { $0.button == token } }

    // MARK: - window

    func attach(window w: NSWindow) {
        guard window !== w, !closed else { return }
        window = w
        w.tabbingMode = .disallowed
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        let nc = NotificationCenter.default
        observers = [
            nc.addObserver(forName: NSWindow.didChangeScreenNotification, object: w, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.recomputeScale() }
            },
            nc.addObserver(forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.recomputeScale() }
            },
            // keys held while the window loses focus would never see their key-up
            nc.addObserver(forName: NSWindow.didResignKeyNotification, object: w, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.releaseAll(.key) }
            },
            nc.addObserver(forName: NSWindow.willCloseNotification, object: w, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.close() }
            },
        ]
        if keyMonitor == nil {
            keyMonitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .keyUp, .flagsChanged]) { [weak self] e in
                // local monitors run on the main thread
                nonisolated(unsafe) let ev = e
                let consumed = MainActor.assumeIsolated { self?.handleKey(ev) ?? false }
                return consumed ? nil : e
            }
        }
        w.title = "NX Redux Desktop (\(n))"
        recomputeScale()
        refreshSharing()
    }

    /// Window closed / app quit: stop nextui, remove the instance dir and shm. Idempotent.
    func close() {
        guard !closed else { return }
        closed = true
        if let m = keyMonitor { NSEvent.removeMonitor(m) }
        keyMonitor = nil
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        observers = []
        sharingTimer?.invalidate()
        script?.terminate()
        loop.removeInstance()
        Instance.all.removeAll { $0 === self }
    }

    // MARK: - display

    func recomputeScale() {
        let screen = window?.screen ?? NSScreen.main
        var pointsW = 0.0, mmW = 0.0
        if let s = screen, let num = s.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
            pointsW = Double(s.frame.width)
            mmW = Double(CGDisplayScreenSize(num.uint32Value).width)
        }
        let r = pointsPerDevicePixel(mode: mode, device: device, screenPointsWidth: pointsW, screenWidthMM: mmW)
        scale = r.scale
        var line = ""
        if mode == .trueSize {
            let name = screen?.localizedName ?? "?"
            if r.fellBack {
                line = "true size: \(name) reports no physical size; showing device pixels"
            } else {
                let diag = hypot(Double(device.width), Double(device.height)) * r.scale
                line = String(format: "true size: %.4f pt per device px on %@ (%.0f pt / %.1f mm wide): %.0f×%.0f pt, diagonal %.1f pt = %.2f in",
                              r.scale, name, pointsW, mmW, Double(device.width) * r.scale, Double(device.height) * r.scale,
                              diag, diag / (pointsW / (mmW / 25.4)))
            }
        }
        if !line.isEmpty && line != lastScaleNote { loop.note(line) }
        lastScaleNote = line
    }

    private func deviceChanged(from old: DeviceProfile) {
        UserDefaults.standard.set(device.id, forKey: "device")
        // a different platform uses its own SD folder (system files differ per platform)
        if device.platform != old.platform { sdFolder = Instance.folder(for: device.platform) }
        releaseAll(nil)
        recomputeScale()
        // the running nextui is the old device's: start the new one
        if loop.state == .running { launch() }
    }

    // MARK: - launch / SD

    func launch() {
        guard scriptRunning == nil else { return }
        // LaunchLoop refuses a folder that is not a prepared desktop folder (folderRefusal)
        loop.launch(device: device, sdFolder: sdFolder, binDir: Instance.resources)
    }

    func relaunch() { loop.relaunch() }
    func stop() { loop.stop() }

    var repoRoot: String? {
        let s = try? String(contentsOf: Instance.resources.appendingPathComponent("repo_root"), encoding: .utf8)
        return s?.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    func prepareSD(then done: (@MainActor (Bool) -> Void)? = nil) {
        guard let repo = repoRoot else { loop.note("Prepare SD card: no repo_root in \(Instance.resources.path)"); done?(false); return }
        runScript("Prepare SD card", "sdcard.sh", [sdFolder.path, device.platform, repo], then: done)
    }

    func importCard(from source: URL, then done: (@MainActor (Bool) -> Void)? = nil) {
        guard let repo = repoRoot else { loop.note("Import from card: no repo_root in \(Instance.resources.path)"); done?(false); return }
        runScript("Import from card", "import-card.sh", [source.path, sdFolder.path, device.platform, repo], then: done)
    }

    func chooseFolder() {
        let p = NSOpenPanel()
        p.canChooseDirectories = true
        p.canChooseFiles = false
        p.canCreateDirectories = true
        p.prompt = "Use as SD card"
        p.message = "Folder that nextui sees as its SD card"
        p.directoryURL = sdFolder.deletingLastPathComponent()
        if p.runModal() == .OK, let u = p.url {
            sdFolder = u
            warnAboutFolder(u)
        }
    }

    /// Choose…: warn (never block) about a folder Launch would refuse. Not prepared yet
    /// is only a log note (Prepare fixes it); a card, /tmp or a foreign .system get an alert.
    private func warnAboutFolder(_ u: URL) {
        let script = Instance.resources.appendingPathComponent("sdcard.sh")
        guard let r = LaunchLoop.folderCheck(u, sdcardScript: script) else {
            if let w = LaunchLoop.platformWarning(u, device: device) { loop.note(w) }
            return
        }
        loop.note("SD folder: \(r.reason)")
        if r.preparable { return }
        let a = NSAlert()
        a.alertStyle = .warning
        a.messageText = "Launch will refuse this SD folder"
        a.informativeText = r.reason
        a.runModal()
    }

    func chooseImportSource() {
        let p = NSOpenPanel()
        p.canChooseDirectories = true
        p.canChooseFiles = false
        p.prompt = "Import"
        p.message = "A real SD card (or a copy of one). It is only read, never written."
        if p.runModal() == .OK, let u = p.url { importCard(from: u) }
    }

    /// Runs Resources/<script> with bash, in its own process group (ScriptRunner: a
    /// window close stops rsync/cp too, not just bash); output goes line by line into
    /// the log.
    private func runScript(_ title: String, _ script: String, _ args: [String], then done: (@MainActor (Bool) -> Void)?) {
        guard scriptRunning == nil else { done?(false); return }
        let path = Instance.resources.appendingPathComponent(script).path
        var env = ProcessInfo.processInfo.environment
        env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
        let runner = ScriptRunner()
        loop.note("\(title): \(script) \(args.joined(separator: " "))")
        do {
            try runner.start(executable: "/bin/bash", args: [path] + args, environment: env,
                             onLine: { [weak self] line in self?.loop.note(line) },
                             onExit: { [weak self] status in
                                 guard let self else { return }
                                 self.loop.note(status == 0 ? "\(title): done" : "\(title): failed (exit \(status))")
                                 self.scriptRunning = nil
                                 self.script = nil
                                 done?(status == 0)
                             })
            scriptRunning = title
            self.script = runner
        } catch {
            loop.note("\(title): could not run \(path): \(error.localizedDescription)")
            done?(false)
        }
    }

    func refreshSharing() {
        guard !closed else { return }
        let s = LaunchLoop.otherInstances(sharing: sdFolder, except: loop.instanceID)
        if s != sharing { sharing = s }
    }

    // MARK: - buttons (panel + keyboard share this state)

    /// A source pressed/released a button; nextui gets a down when the first source
    /// presses it and an up when the last one lets go (ButtonState).
    func set(_ b: PanelButton, _ source: Source, _ down: Bool) {
        apply(b, held.set(b.button, source, down))
    }

    func mouseDown(_ b: PanelButton) { apply(b, held.mouseDown(b.button)) }
    func mouseUp(_ b: PanelButton) { apply(b, held.mouseUp(b.button)) }
    func toggleLatch(_ b: PanelButton) { apply(b, held.toggleLatch(b.button)) }

    /// nil = every source.
    func releaseAll(_ source: Source?) {
        for b in buttons where !held.sources(of: b.button).isEmpty {
            if let source { set(b, source, false) } else {
                for s in held.sources(of: b.button) { set(b, s, false) }
            }
        }
        // buttons the new device lacks
        if source == nil { clearHeld() }
    }

    /// A child (nextui or a tool) is starting with an empty input ring, or none runs:
    /// nothing it sees is held (ButtonState.forget).
    private func clearHeld() {
        held.forget()
        updateLit()
    }

    private func apply(_ b: PanelButton, _ change: Bool?) {
        if let down = change { push(b, down) }
        updateLit()
    }

    private func push(_ b: PanelButton, _ down: Bool) {
        loop.screen?.push(scancode: b.scancode, down: down)
        pushes.append("\(b.button) \(down ? "down" : "up")")
        if pushes.count > 1000 { pushes.removeFirst(pushes.count - 1000) }
    }

    private func updateLit() {
        let l = held.lit, t = held.latched
        if l != lit { lit = l }
        if t != latched { latched = t }
    }

    // MARK: - keyboard

    /// macOS virtual key code → SDL scancode, for exactly the keys in keymap.json.
    nonisolated static let keyCodeToScancode: [UInt16: UInt32] = [
        126: 82, 125: 81, 123: 80, 124: 79,          // arrows
        7: 27, 6: 29, 1: 22, 0: 4,                   // X Z S A
        12: 20, 13: 26,                              // Q W
        18: 30, 19: 31, 20: 32, 21: 33, 23: 34, 22: 35, // 1 2 3 4 5 6
        4: 11, 24: 46, 27: 45, 35: 19,               // H = - P
        36: 40, 76: 40, 53: 41,                      // Return, keypad Enter, Esc
        60: 229,                                     // Right Shift
    ]

    /// Local key monitor: mapped keys in this window drive buttons and are consumed (no
    /// beep); ⌘ shortcuts and other windows' keys pass through (a ⌘ key-up still
    /// releases). Repeats are ignored.
    /// true = consumed.
    private func handleKey(_ e: NSEvent) -> Bool {
        guard let w = window, e.window === w, !closed else { return false }
        guard let sc = Instance.keyCodeToScancode[e.keyCode] else { return false }
        // ⌘ shortcuts pass through. A key-up always releases its button, even with ⌘
        // held (press X, hold ⌘, release X must not leave X stuck down); it then passes
        // through too.
        if e.modifierFlags.contains(.command) && e.type != .flagsChanged {
            if e.type == .keyUp, let b = keyMap?.button(scancode: sc, for: device) { set(b, .key, false) }
            return false
        }
        let down: Bool
        switch e.type {
        case .keyDown:
            if e.isARepeat { return true }
            down = true
        case .keyUp:
            down = false
        case .flagsChanged:
            guard e.keyCode == 60 else { return false }
            down = (e.modifierFlags.rawValue & 0x04) != 0 // NX_DEVICERSHIFTKEYMASK
        default:
            return false
        }
        // a key for a button this device lacks does nothing (but still no beep)
        if let b = keyMap?.button(scancode: sc, for: device) { set(b, .key, down) }
        return true
    }
}

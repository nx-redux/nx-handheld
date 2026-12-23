// Scripted control for automated checks, off unless NXDESKTOP_CONTROL=<dir> is set
// (<dir> must be owned by this user, mode 0700, or the hook stays off):
// the app reads commands appended to <dir>/in (one per line, polled) and appends
// results to <dir>/out. Keys and clicks are sent as real NSEvents through the window,
// so they take the same path as the keyboard and the mouse.
//
//   [@N] device brick|brickpro|smartpros   [@N] mode devicePixels|trueSize
//   [@N] folder <path>     [@N] prepare     [@N] import <source>
//   [@N] launch | relaunch | stop | close
//   [@N] key <name> [down|up|tap] [cmd]   (Up Down Left Right X Z S A Q W 1-6 H = - P Return Esc RShift)
//   [@N] minimize | deminimize
//   [@N] click <TOKEN> | press <TOKEN> | release <TOKEN> | rclick <TOKEN>
//   [@N] state             [@N] snap <png>      [@N] log <file>     [@N] keys (popover)
//   newwindow (posts ⌘N)   openwindow   windows (each window's N:windowNumber)   quit
// @N picks the N-th live window of this process (default 1).
import AppKit
import ImageIO
import UniformTypeIdentifiers

@MainActor
enum DebugControl {
    static var openWindow: (() -> Void)?
    private static var dir: String?
    private static var offset: UInt64 = 0
    private static var timer: Timer?

    static func startIfRequested() {
        guard let d = ProcessInfo.processInfo.environment["NXDESKTOP_CONTROL"], !d.isEmpty else { return }
        // Anyone who can write <dir>/in can drive the app (and its scripts): the folder
        // must be a real directory owned by this user with mode 0700. A missing one is
        // created that way; anything else disables the hook.
        if mkdir(d, 0o700) != 0 && errno != EEXIST {
            NSLog("NXDESKTOP_CONTROL: cannot create %@: %s; control disabled", d, strerror(errno))
            return
        }
        var st = stat()
        guard lstat(d, &st) == 0, (st.st_mode & S_IFMT) == S_IFDIR, st.st_uid == getuid(),
              (st.st_mode & 0o777) == 0o700 else {
            NSLog("NXDESKTOP_CONTROL: %@ must be a directory owned by uid %d with mode 0700 (it is uid %d mode %o); control disabled",
                  d, getuid(), st.st_uid, st.st_mode & 0o7777)
            return
        }
        dir = d
        FileManager.default.createFile(atPath: "\(d)/in", contents: nil)
        FileManager.default.createFile(atPath: "\(d)/out", contents: nil)
        out("ready pid \(getpid())")
        let t = Timer(timeInterval: 0.1, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    private static func poll() {
        guard let d = dir, let h = FileHandle(forReadingAtPath: "\(d)/in") else { return }
        defer { try? h.close() }
        // truncated (": > in"): start over
        if let size = try? h.seekToEnd(), size < offset { offset = 0 }
        try? h.seek(toOffset: offset)
        let data = h.readDataToEndOfFile()
        guard let nl = data.lastIndex(of: 0x0A) else { return }
        let chunk = data[data.startIndex...nl]
        offset += UInt64(chunk.count)
        for line in String(decoding: chunk, as: UTF8.self).split(separator: "\n") {
            let l = line.trimmingCharacters(in: .whitespaces)
            if !l.isEmpty { run(l) }
        }
    }

    private static func out(_ s: String) {
        guard let d = dir, let h = FileHandle(forWritingAtPath: "\(d)/out") else { return }
        h.seekToEndOfFile()
        h.write((s + "\n").data(using: .utf8)!)
        try? h.close()
    }

    private static let keyCodes: [String: UInt16] = [
        "Up": 126, "Down": 125, "Left": 123, "Right": 124, "X": 7, "Z": 6, "S": 1, "A": 0, "Q": 12, "W": 13,
        "1": 18, "2": 19, "3": 20, "4": 21, "5": 23, "6": 22, "H": 4, "=": 24, "-": 27, "P": 35,
        "Return": 36, "Esc": 53, "RShift": 60,
    ]

    private static func run(_ line: String) {
        var words = line.split(separator: " ").map(String.init)
        var index = 1
        if let f = words.first, f.hasPrefix("@"), let n = Int(f.dropFirst()) { index = n; words.removeFirst() }
        guard let cmd = words.first else { return }
        let arg = words.dropFirst().joined(separator: " ")
        let all = Instance.all
        func reply(_ s: String) { out("\(line) -> \(s)") }

        switch cmd {
        case "quit": reply("ok"); NSApp.terminate(nil); return
        case "openwindow": openWindow?(); reply("ok"); return
        case "newwindow":
            guard let w = all.first?.window ?? NSApp.windows.first else { return reply("no window") }
            let e = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .command,
                                     timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber,
                                     context: nil, characters: "n", charactersIgnoringModifiers: "n",
                                     isARepeat: false, keyCode: 45)
            if let e { NSApp.postEvent(e, atStart: false) }
            return reply("posted ⌘N")
        case "windows":
            return reply(all.map { "\($0.n):\($0.window?.windowNumber ?? 0)" }.joined(separator: " "))
        default: break
        }

        guard index >= 1, index <= all.count else { return reply("no window @\(index) (\(all.count) live)") }
        let inst = all[index - 1]
        switch cmd {
        case "device":
            guard let d = DeviceProfile.byID(arg) else { return reply("unknown device") }
            inst.device = d; reply("ok")
        case "mode":
            guard let m = DisplayMode(rawValue: arg) else { return reply("unknown mode") }
            inst.mode = m; reply("ok scale \(inst.scale)")
        case "folder": inst.sdFolder = URL(fileURLWithPath: arg); reply("ok")
        case "prepare": inst.prepareSD { ok in out("\(line) -> finished \(ok)") }; reply("started")
        case "import": inst.importCard(from: URL(fileURLWithPath: arg)) { ok in out("\(line) -> finished \(ok)") }; reply("started")
        case "launch": inst.launch(); reply("ok")
        case "relaunch": inst.relaunch(); reply("ok")
        case "stop": inst.stop(); reply("ok")
        case "close": inst.window?.performClose(nil); reply("ok")
        case "minimize": inst.window?.miniaturize(nil); reply("ok")
        case "deminimize": inst.window?.deminiaturize(nil); reply("ok \(inst.window?.isMiniaturized ?? false)")
        case "key":
            let parts = arg.split(separator: " ").map(String.init)
            guard let name = parts.first, let kc = keyCodes[name], let w = inst.window else { return reply("bad key") }
            let how = parts.count > 1 ? parts[1] : "tap"
            let cmd = parts.contains("cmd")
            if how == "down" || how == "tap" { postKey(kc, down: true, w, cmd: cmd) }
            if how == "up" { postKey(kc, down: false, w, cmd: cmd) }
            if how == "tap" {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.08) { MainActor.assumeIsolated { postKey(kc, down: false, w, cmd: cmd) } }
            }
            reply("ok")
        case "click", "press", "release", "rclick":
            guard let v = MouseCatcher.CatcherView.registry["\(inst.loop.instanceID)/\(arg)"]?.view,
                  let w = v.window else { return reply("no button \(arg)") }
            let p = v.convert(NSPoint(x: v.bounds.midX, y: v.bounds.midY), to: nil)
            switch cmd {
            case "rclick":
                mouse(.rightMouseDown, p, w); mouse(.rightMouseUp, p, w)
            case "press": mouse(.leftMouseDown, p, w)
            case "release": mouse(.leftMouseUp, p, w)
            default:
                mouse(.leftMouseDown, p, w)
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.08) { MainActor.assumeIsolated { mouse(.leftMouseUp, p, w) } }
            }
            reply("ok at \(Int(p.x)),\(Int(p.y))")
        case "state": reply(state(inst))
        case "keys": inst.showKeys.toggle(); reply("ok \(inst.showKeys)")
        case "snap":
            guard let (img, seq) = inst.loop.screen?.latestFrame() else { return reply("no frame") }
            let ok = writePNG(img, arg)
            reply("\(ok ? "wrote" : "FAILED") \(img.width)x\(img.height) seq \(seq)")
        case "log":
            let ok = (try? inst.loop.log.joined(separator: "\n").write(toFile: arg, atomically: true, encoding: .utf8)) != nil
            reply(ok ? "wrote \(inst.loop.log.count) lines" : "FAILED")
        default: reply("unknown command")
        }
    }

    private static func state(_ i: Instance) -> String {
        let w = i.window
        let screenPts = (Double(i.device.width) * i.scale, Double(i.device.height) * i.scale)
        let d: [String: Any] = [
            "n": i.n, "id": i.loop.instanceID, "device": i.device.id, "mode": i.mode.rawValue, "scale": i.scale,
            "screen_view_pt": [screenPts.0.rounded(), screenPts.1.rounded()],
            "state": "\(i.loop.state)", "child": i.loop.childPID,
            "frame_seq": i.loop.screen?.frameSeq ?? 0, "nextui_pid": i.loop.screen?.nextuiPid ?? 0,
            "window_number": w?.windowNumber ?? 0, "window_frame": w.map { NSStringFromRect($0.frame) } ?? "",
            "window_screen": w?.screen?.localizedName ?? "",
            "lit": i.lit.sorted(), "latched": i.latched.sorted(), "sharing": i.sharing,
            "buttons": i.buttons.map(\.button), "pushes": Array(i.pushes.suffix(20)),
            "script": i.scriptRunning ?? "", "sd": i.sdFolder.path, "log_lines": i.loop.log.count,
        ]
        guard JSONSerialization.isValidJSONObject(d),
              let data = try? JSONSerialization.data(withJSONObject: d, options: [.sortedKeys]) else { return "state: not JSON" }
        return String(decoding: data, as: UTF8.self)
    }

    private static func postKey(_ kc: UInt16, down: Bool, _ w: NSWindow, cmd: Bool = false) {
        let type: NSEvent.EventType
        var flags: NSEvent.ModifierFlags = cmd ? .command : []
        if kc == 60 {
            type = .flagsChanged
            if down { flags = NSEvent.ModifierFlags(rawValue: NSEvent.ModifierFlags.shift.rawValue | 0x04) }
        } else {
            type = down ? .keyDown : .keyUp
        }
        guard let e = NSEvent.keyEvent(with: type, location: .zero, modifierFlags: flags,
                                       timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber,
                                       context: nil, characters: "", charactersIgnoringModifiers: "",
                                       isARepeat: false, keyCode: kc) else { return }
        NSApp.postEvent(e, atStart: false)
    }

    private static func mouse(_ type: NSEvent.EventType, _ p: NSPoint, _ w: NSWindow) {
        guard let e = NSEvent.mouseEvent(with: type, location: p, modifierFlags: [],
                                         timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber,
                                         context: nil, eventNumber: 0, clickCount: 1, pressure: 1) else { return }
        w.sendEvent(e)
    }

    private static func writePNG(_ img: CGImage, _ path: String) -> Bool {
        guard let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL,
                                                        UTType.png.identifier as CFString, 1, nil) else { return false }
        CGImageDestinationAddImage(dst, img, nil)
        return CGImageDestinationFinalize(dst)
    }
}

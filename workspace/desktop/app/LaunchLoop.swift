// The app's stand-in for MinUI.pak/launch.sh's loop, one per instance (window); spec
// "Launch loop (app)" and "Multiple instances".
//
// Instance dir /tmp/nxdesktop/<id>/ holds tmp/, an SDCARD symlink to the SD folder and
// nextui.pid; libnxdesktop_paths.dylib (NXDESKTOP_ROOT) maps nextui's /tmp/... and
// /tmp/nxdesktop/SDCARD/... into it, so the markers nextui writes as /tmp/next,
// /tmp/poweroff and /tmp/reboot land in <inst>/tmp/.
//
// When nextui queues a pak the tool table knows (Tools.swift, a system Tools/<X>.pak),
// the tool's desktop build runs in nextui's place, in the same instance (same shm, env,
// paths dylib); nextui comes back when it exits. Anything else in tmp/next is only
// logged ("would launch: ..."), and nextui comes back at once.
//
// Only one nextui (or tool) per instance runs at a time: a (re)launch while a stopped nextui is
// still exiting waits for it (at most the 1 s SIGKILL deadline), and the stale markers
// are cleared right before the new one starts.
//
// Each child runs in its own process group (posix_spawn with POSIX_SPAWN_SETPGROUP;
// Foundation's Process can't set one), so stop() signals what it started too, eg. the
// background curl of a wget_fetch download.
import Combine
import Darwin
import Foundation

@MainActor
final class LaunchLoop: ObservableObject {
    enum State: Equatable, Sendable {
        case stopped
        case running
        /// nextui ended on its own with a non-zero status, or a signal (128 + signal).
        case exited(Int32)
    }

    nonisolated static let root = "/tmp/nxdesktop"
    nonisolated static let maxLogLines = 5000
    nonisolated static let dylibName = "libnxdesktop_paths.dylib"
    /// A nextui that hands over tmp/next (or reboots) within quickRun of starting, more than
    /// quickRunLimit times in a row, is relaunched only after backoff. (A var for the
    /// tests: a fake nextui on a loaded machine can take longer than 1 s to start and end.)
    static var quickRun: TimeInterval = 1.0
    nonisolated static let quickRunLimit = 5
    nonisolated static let backoff: TimeInterval = 1.0

    @Published private(set) var state: State = .stopped
    @Published private(set) var log: [String] = []
    /// Lines ever appended (log is capped at maxLogLines, so its count stops growing):
    /// the log pane scrolls to the bottom whenever this changes.
    @Published private(set) var logTotal = 0
    /// The instance's shm, created by the first launch (before nextui starts) and kept
    /// until removeInstance(), so a relaunched nextui attaches to the same one.
    @Published private(set) var screen: SharedScreen?

    let instanceID: String
    let instanceDir: String
    let shmName: String

    private struct Params {
        let device: DeviceProfile; let sdFolder: URL; let binDir: URL; let dylib: URL?; let sdcardScript: URL
    }
    private var params: Params?
    /// The running nextui (nil when none, or while waiting to start one).
    private var current: Child?
    /// Stopped children that have not exited yet; a start waits for them.
    private var dying: [Child] = []
    private var pendingStart = false
    /// Bumped by every start and stop: an older child's exit or a scheduled start is ignored.
    private var generation = 0
    private var quickRuns = 0
    nonisolated(unsafe) private var liveChild: pid_t = 0
    /// Process groups sent a SIGTERM by stop() whose SIGKILL is still due.
    private static var stopping: Set<pid_t> = []

    /// Called at every child start (nextui, or a tool in its place), right after its
    /// input ring was emptied and before it runs: the window forgets held buttons, so the
    /// child never gets the up of a press it did not see.
    var onChildStart: (@MainActor () -> Void)?

    var childPID: Int32 { current?.pid ?? 0 }
    var device: DeviceProfile? { params?.device }
    var sdFolder: URL? { params?.sdFolder }

    /// instanceID: "<app pid>-<window n>" (reapStaleInstances relies on that form).
    init(instanceID: String) {
        self.instanceID = instanceID
        instanceDir = "\(LaunchLoop.root)/\(instanceID)"
        shmName = "/nxds-\(instanceID)"
    }

    deinit {
        if liveChild > 0 { kill(-liveChild, SIGKILL); kill(liveChild, SIGKILL) }
    }

    // MARK: - control

    /// Start nextui for `device` on `sdFolder`. binDir holds <platform>/nextui and
    /// libnxdesktop_paths.dylib (the app bundle's Resources, or workspace/desktop/build);
    /// dylib overrides the latter. sdcardScript (default binDir/sdcard.sh) runs the
    /// folder check (folderRefusal). A running nextui is stopped first (and waited for).
    func launch(device: DeviceProfile, sdFolder: URL, binDir: URL, dylib: URL? = nil, sdcardScript: URL? = nil) {
        params = Params(device: device, sdFolder: sdFolder.standardizedFileURL, binDir: binDir, dylib: dylib,
                        sdcardScript: sdcardScript ?? binDir.appendingPathComponent("sdcard.sh"))
        quickRuns = 0
        guard folderUsable() else { return }
        startChild()
    }

    /// Stop + launch with the last parameters (after a rebuild).
    func relaunch() {
        guard params != nil else { append("relaunch: nothing launched yet"); return }
        quickRuns = 0
        guard folderUsable() else { return }
        startChild()
    }

    // MARK: - SD folder checks

    /// Why Launch must not use `folder` (nil = it may). Only a folder Prepare SD card (or
    /// Import, which runs it) has set up is used: it must not resolve under /tmp (the
    /// paths dylib would remap it into the instance's own tmp), must pass
    /// `sdcard.sh --check` (not a mounted card under /Volumes or off the boot volume, no
    /// foreign .system), must exist and must have the .nxdesktop marker.
    nonisolated static func folderRefusal(_ folder: URL, sdcardScript: URL) -> String? {
        folderCheck(folder, sdcardScript: sdcardScript)?.reason
    }

    /// folderRefusal with `preparable`: true when only Prepare SD card is missing (the
    /// folder does not exist yet or has no marker), false for a card, /tmp, a foreign
    /// .system or a failed check.
    nonisolated static func folderCheck(_ folder: URL, sdcardScript: URL) -> (reason: String, preparable: Bool)? {
        let path = folder.standardizedFileURL.path
        let prepareHint = "run Prepare SD card (or Import from card) for this folder first"
        if let r = tmpResolved(path) {
            return ("SD folder \(path) is under /tmp (\(r)): nextui's /tmp is redirected per instance, so it can't be used; choose a folder outside /tmp", false)
        }
        guard FileManager.default.isReadableFile(atPath: sdcardScript.path) else {
            return ("missing \(sdcardScript.path) (needed to check the SD folder)", false)
        }
        let (status, err) = runCheck(script: sdcardScript.path, folder: path)
        if status != 0 {
            let why = err.isEmpty ? "sdcard.sh --check failed (exit \(status))" : err
            return ("\(why); the SD folder must be a desktop folder made by Prepare SD card or Import from card, not a real card", false)
        }
        var isDir: ObjCBool = false
        guard FileManager.default.fileExists(atPath: path, isDirectory: &isDir), isDir.boolValue else {
            return ("SD folder \(path) does not exist: \(prepareHint)", true)
        }
        guard FileManager.default.fileExists(atPath: "\(path)/.nxdesktop") else {
            return ("SD folder \(path) has no .nxdesktop marker (not prepared): \(prepareHint)", true)
        }
        return nil
    }

    /// The real path of `path` (or of its deepest existing ancestor) when it is /tmp or
    /// under it (also as /private/tmp), else nil.
    nonisolated static func tmpResolved(_ path: String) -> String? {
        var p = path, rest = ""
        var buf = [CChar](repeating: 0, count: Int(PATH_MAX))
        while realpath(p, &buf) == nil {
            let parent = (p as NSString).deletingLastPathComponent
            if parent == p || parent.isEmpty { return nil }
            rest = "/" + (p as NSString).lastPathComponent + rest
            p = parent
        }
        var real = String(decoding: buf.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self)
        real = (real == "/" ? "" : real) + rest
        for t in ["/private/tmp", "/tmp"] where real == t || real.hasPrefix(t + "/") { return real }
        return nil
    }

    /// `bash <script> --check <folder>` (argument array, no shell): exit status + stderr.
    nonisolated private static func runCheck(script: String, folder: String) -> (Int32, String) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/bin/bash")
        p.arguments = [script, "--check", folder]
        let err = Pipe()
        p.standardError = err
        p.standardOutput = FileHandle.nullDevice
        p.standardInput = FileHandle.nullDevice
        do { try p.run() } catch { return (-1, "could not run \(script): \(error.localizedDescription)") }
        let data = err.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        return (p.terminationStatus, String(decoding: data, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines))
    }

    /// The platforms the folder's .nxdesktop marker records (`platform=<plat>` lines, or
    /// the older single `nxdesktop <plat>` line).
    nonisolated static func preparedPlatforms(_ folder: URL) -> [String] {
        guard let s = try? String(contentsOfFile: folder.appendingPathComponent(".nxdesktop").path, encoding: .utf8)
        else { return [] }
        var out: [String] = []
        for line in s.split(separator: "\n").map({ $0.trimmingCharacters(in: .whitespaces) }) {
            var plat: String?
            if line.hasPrefix("platform=") { plat = String(line.dropFirst("platform=".count)) }
            else if line.hasPrefix("nxdesktop ") { plat = String(line.dropFirst("nxdesktop ".count)) }
            if let p = plat, !p.isEmpty, !out.contains(p) { out.append(p) }
        }
        return out
    }

    /// A launch-time warning (not a refusal) about the folder's prepared platform(s).
    nonisolated static func platformWarning(_ folder: URL, device: DeviceProfile) -> String? {
        let plats = preparedPlatforms(folder)
        if !plats.contains(device.platform) {
            let was = plats.isEmpty ? "an unknown platform" : plats.joined(separator: " + ")
            return "warning: SD folder was prepared for \(was), not \(device.platform) (\(device.name)): its .system may not match; run Prepare SD card for this device"
        }
        if plats.count > 1 {
            return "warning: SD folder was prepared for \(plats.joined(separator: " + ")): its .system mixes their system files"
        }
        return nil
    }

    /// Checks the last launch parameters' SD folder; on a refusal stops what runs and logs it.
    private func folderUsable() -> Bool {
        guard let pr = params else { return false }
        if let why = LaunchLoop.folderRefusal(pr.sdFolder, sdcardScript: pr.sdcardScript) {
            stop()
            refuse(why)
            return false
        }
        if let w = LaunchLoop.platformWarning(pr.sdFolder, device: pr.device) { append(w) }
        return true
    }

    /// SIGTERM its process group (the child and whatever it started), then SIGKILL after
    /// 1 s if anything in it is still running. Cancels a pending start.
    func stop() {
        generation += 1
        pendingStart = false
        if let c = current {
            current = nil
            liveChild = 0
            let pid = c.pid
            // the group can outlive the child (a background curl), so signal it even when
            // the child itself has already exited
            kill(-pid, SIGTERM)
            LaunchLoop.stopping.insert(pid)
            if !c.exited {
                dying.append(c)
                kill(pid, SIGTERM)
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) { [weak self] in
                MainActor.assumeIsolated {
                    LaunchLoop.stopping.remove(pid)
                    // (not a newer child that got the same pid, and so the same pgid)
                    guard self?.current?.pid != pid else { return }
                    if killpg(pid, 0) == 0 { killpg(pid, SIGKILL) }
                    if !c.exited { kill(pid, SIGKILL) }
                }
            }
            append("stopped \(c.label) (pid \(pid))")
        }
        state = .stopped
    }

    /// App quit: stop()'s delayed SIGKILL would never run, so give the stopped groups
    /// 300 ms here and kill what is left.
    static func killStopping() {
        for _ in 0..<30 where stopping.contains(where: { killpg($0, 0) == 0 }) { usleep(10_000) }
        for pid in stopping where killpg(pid, 0) == 0 { killpg(pid, SIGKILL) }
        stopping.removeAll()
    }

    /// A line from the app itself (SD scripts, display notes) into this instance's log.
    func note(_ line: String) { append(line) }

    /// Window closed: stop, drop the shm, remove the instance dir.
    func removeInstance() {
        stop()
        screen?.close()
        screen = nil
        LaunchLoop.removeInstanceDir(instanceDir)
    }

    // MARK: - multiple instances

    /// For /tmp/nxdesktop/<pid>-<n> dirs of app pids that are no longer alive: SIGKILL
    /// the nextui they left running (nextui.pid, only when that pid really is a
    /// .../tg5040/nextui or .../tg5050/nextui and is orphaned, i.e. its parent is
    /// launchd (pid 1): a reused pid that belongs to a live window's nextui has that
    /// app as its parent and is never killed), then remove the dir and shm
    /// /nxds-<pid>-<n>. Nothing else in /tmp/nxdesktop is touched.
    nonisolated static func reapStaleInstances() {
        for (name, pid) in instanceEntries() where pid != getpid() && !pidAlive(pid) {
            let dir = "\(root)/\(name)"
            if let s = try? String(contentsOfFile: "\(dir)/nextui.pid", encoding: .utf8),
               let child = pid_t(s.trimmingCharacters(in: .whitespacesAndNewlines)), child > 1,
               child != getpid(), isOurNextui(child), parentPid(child) == 1 {
                // its process group too (pgid = its pid, see run()): what it started
                if getpgid(child) == child { kill(-child, SIGKILL) }
                kill(child, SIGKILL)
            }
            removeInstanceDir(dir)
            shm_unlink("/nxds-\(name)")
        }
    }

    /// Ids of other live instances (any app process) whose SDCARD points at sdFolder,
    /// for the "shared SD folder" warning.
    nonisolated static func otherInstances(sharing sdFolder: URL, except id: String) -> [String] {
        let want = sdFolder.resolvingSymlinksInPath().path
        return instanceEntries().compactMap { name, pid in
            guard name != id, pidAlive(pid),
                  let dest = try? FileManager.default.destinationOfSymbolicLink(atPath: "\(root)/\(name)/SDCARD"),
                  URL(fileURLWithPath: dest).resolvingSymlinksInPath().path == want else { return nil }
            return name
        }
    }

    // MARK: - internals

    /// One nextui process. Its exit is handled once both the process has terminated and
    /// its output reached EOF (or 0.5 s after termination, if a grandchild holds the pipe).
    /// Its mutable fields are only touched on the main actor (the callbacks hop there).
    private final class Child: @unchecked Sendable {
        /// also its process group id
        let pid: pid_t
        /// its output pipe, kept for the run (the read end closes when the Pipe goes)
        var pipe: Pipe?
        /// nil = nextui, else the tool's name (ToolLaunch.name).
        let tool: String?
        /// the tool's launch (nil = nextui), for its chain (ToolTable.followUp)
        var launch: ToolLaunch?
        let started = Date()
        var exited = false, eof = false, finished = false
        var status: Int32 = 0, signaled = false
        init(pid: pid_t, tool: String? = nil) { self.pid = pid; self.tool = tool }
        var label: String { tool.map { "tool \($0)" } ?? "nextui" }
    }

    private nonisolated static func instanceEntries() -> [(String, pid_t)] {
        guard let names = try? FileManager.default.contentsOfDirectory(atPath: root) else { return [] }
        return names.compactMap { name in
            let parts = name.split(separator: "-", omittingEmptySubsequences: false)
            guard parts.count == 2, let pid = Int32(parts[0]), pid > 0, !parts[1].isEmpty,
                  parts[1].allSatisfy(\.isNumber), parts[0].allSatisfy(\.isNumber) else { return nil }
            var st = stat()
            guard lstat("\(root)/\(name)", &st) == 0, (st.st_mode & S_IFMT) == S_IFDIR else { return nil }
            return (name, pid)
        }
    }

    private nonisolated static func pidAlive(_ pid: pid_t) -> Bool {
        kill(pid, 0) == 0 || errno == EPERM
    }

    /// The executable of pid ends in /tg5040/nextui or /tg5050/nextui, or is a tool the
    /// loop runs in its place (/tg5040/tools/<name>, /tg5050/tools/<name>).
    nonisolated static func isOurNextui(_ pid: pid_t) -> Bool {
        var buf = [CChar](repeating: 0, count: 4 * Int(MAXPATHLEN))
        guard proc_pidpath(pid, &buf, UInt32(buf.count)) > 0 else { return false }
        let path = String(decoding: buf.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self)
        if path.hasSuffix("/tg5040/nextui") || path.hasSuffix("/tg5050/nextui") { return true }
        let parts = path.split(separator: "/", omittingEmptySubsequences: false)
        return parts.count >= 4 && parts[parts.count - 2] == "tools"
            && ["tg5040", "tg5050"].contains(String(parts[parts.count - 3])) && !parts[parts.count - 1].isEmpty
    }

    /// The parent pid of pid (nil when it can't be read).
    nonisolated static func parentPid(_ pid: pid_t) -> pid_t? {
        var info = proc_bsdinfo()
        let size = Int32(MemoryLayout<proc_bsdinfo>.size)
        guard proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, size) == size else { return nil }
        return pid_t(info.pbi_ppid)
    }

    /// The SDCARD symlink is unlinked first, so the SD folder itself is never followed.
    private nonisolated static func removeInstanceDir(_ dir: String) {
        unlink("\(dir)/SDCARD")
        try? FileManager.default.removeItem(atPath: dir)
    }

    private func path(_ rel: String) -> String { "\(instanceDir)/\(rel)" }
    /// where a captureStdout tool's stdout goes (instance-relative)
    static let toolStdout = "tmp/tool-stdout"

    /// Stop the current nextui, then start a new one once every stopped one has exited.
    private func startChild() {
        guard params != nil else { return }
        stop()
        if !dying.isEmpty {
            pendingStart = true
            state = .running
            append("waiting for the previous nextui to exit")
            return
        }
        spawn()
    }

    /// Start after `delay` unless something else started or stopped meanwhile.
    private func startChild(after delay: TimeInterval) {
        let gen = generation
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.generation == gen, self.current == nil else { return }
                self.startChild()
            }
        }
    }

    private func spawn() {
        guard let pr = params else { return }
        generation += 1
        let bin = pr.binDir.appendingPathComponent("\(pr.device.platform)/nextui").path
        guard FileManager.default.isExecutableFile(atPath: bin) else { return refuse("missing nextui binary \(bin)") }
        guard prepareInstance() else { return }
        var env: [String: String] = [:]
        if let d = pr.device.deviceEnv { env["DEVICE"] = d }
        append("launch: \(pr.device.name): \(bin)\(pr.device.deviceEnv.map { " DEVICE=\($0)" } ?? "") in \(pr.sdFolder.path)")
        guard let child = run(bin: bin, args: [], cwd: pr.sdFolder, env: env, tool: nil) else { return }
        current = child
        state = .running
    }

    /// nextui queued a pak the tool table knows: run that tool in nextui's place (same
    /// instance, shm, paths dylib); when it exits, nextui comes back (toolFinished).
    private func spawnTool(_ t: ToolLaunch) {
        guard params != nil else { return }
        generation += 1
        guard FileManager.default.isExecutableFile(atPath: t.binary.path) else {
            append("tool \(t.name): missing \(t.binary.path) (make -C workspace/desktop tools): relaunching nextui")
            return startChild()
        }
        guard prepareInstance() else { return }
        for dir in t.mkdirs {
            do { try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true) } catch {
                append("tool \(t.name): mkdir \(dir.path): \(error.localizedDescription)")
            }
        }
        append("tool: \(t.name): \(([t.binary.path] + t.args).joined(separator: " ")) in \(t.cwd.path)")
        guard let child = run(bin: t.binary.path, args: t.args, cwd: t.cwd, env: t.env, tool: t.name,
                              stdoutFile: t.captureStdout ? path(LaunchLoop.toolStdout) : nil) else { return }
        child.launch = t
        current = child
        state = .running
    }

    /// The instance dir (tmp/, SDCARD -> the SD folder), the dylib and the shm (created
    /// once: the first child attaches to it before drawing). false = refused (logged).
    private func prepareInstance() -> Bool {
        guard let pr = params else { return false }
        let fm = FileManager.default
        let dylib = (pr.dylib ?? pr.binDir.appendingPathComponent(LaunchLoop.dylibName)).path
        var isDir: ObjCBool = false
        guard fm.fileExists(atPath: dylib) else { refuse("missing \(dylib)"); return false }
        guard fm.fileExists(atPath: pr.sdFolder.path, isDirectory: &isDir), isDir.boolValue else {
            refuse("SD folder \(pr.sdFolder.path) does not exist"); return false
        }
        guard shmName.utf8.count <= 31 else { refuse("shm name \(shmName) is over 31 characters"); return false }

        do {
            try fm.createDirectory(atPath: path("tmp"), withIntermediateDirectories: true)
            unlink(path("SDCARD"))
            try fm.createSymbolicLink(atPath: path("SDCARD"), withDestinationPath: pr.sdFolder.path)
        } catch {
            refuse("instance dir \(instanceDir): \(error.localizedDescription)"); return false
        }

        // the shm must exist before nextui starts: it attaches once
        if screen == nil {
            guard let s = SharedScreen(name: shmName) else {
                refuse("shm \(shmName): \(String(cString: strerror(errno)))"); return false
            }
            screen = s
        }
        return true
    }

    /// Start bin (nextui or a tool) with the instance env plus `extraEnv`, its output into
    /// the log. nil = could not start (logged, state .stopped).
    /// stdoutFile: the child's stdout goes there (truncated) instead of the log.
    private func run(bin: String, args: [String], cwd: URL, env extraEnv: [String: String], tool: String?,
                     stdoutFile: String? = nil) -> Child? {
        guard let pr = params else { return nil }
        let dylib = (pr.dylib ?? pr.binDir.appendingPathComponent(LaunchLoop.dylibName)).path
        var env = ProcessInfo.processInfo.environment
        for k in env.keys where k.hasPrefix("DYLD_") || k.hasPrefix("NXDESKTOP_") || k == "DEVICE" { env[k] = nil }
        // passed through for the bridge's key logging (README "Debugging")
        if let v = ProcessInfo.processInfo.environment["NXDESKTOP_BRIDGE_LOG"] { env["NXDESKTOP_BRIDGE_LOG"] = v }
        env.merge(extraEnv) { _, new in new }
        env["SDL_VIDEODRIVER"] = "offscreen"
        env["NXDESKTOP_ROOT"] = instanceDir
        env["NXDESKTOP_SHM"] = shmName
        env["DYLD_INSERT_LIBRARIES"] = dylib

        var stdoutFD: Int32 = -1
        if let f = stdoutFile {
            stdoutFD = open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o644)
            guard stdoutFD >= 0 else {
                refuse("cannot create \(f)")
                return nil
            }
        }
        // the child has its own copy once started (or never will)
        defer { if stdoutFD >= 0 { close(stdoutFD) } }
        let pipe = Pipe()
        let wfd = pipe.fileHandleForWriting.fileDescriptor

        var attr: posix_spawnattr_t?
        posix_spawnattr_init(&attr)
        defer { posix_spawnattr_destroy(&attr) }
        // own process group (pgid = its pid), no other inherited fds, default signal
        // handlers and an empty mask (as Process gives its children)
        posix_spawnattr_setflags(&attr, Int16(POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_CLOEXEC_DEFAULT
                                              | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK))
        posix_spawnattr_setpgroup(&attr, 0)
        var all = sigset_t(), none = sigset_t()
        sigfillset(&all)
        sigemptyset(&none)
        posix_spawnattr_setsigdefault(&attr, &all)
        posix_spawnattr_setsigmask(&attr, &none)
        var fa: posix_spawn_file_actions_t?
        posix_spawn_file_actions_init(&fa)
        defer { posix_spawn_file_actions_destroy(&fa) }
        posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0)
        posix_spawn_file_actions_adddup2(&fa, stdoutFD >= 0 ? stdoutFD : wfd, 1)
        posix_spawn_file_actions_adddup2(&fa, wfd, 2)
        if #available(macOS 26.0, *) {
            posix_spawn_file_actions_addchdir(&fa, cwd.path)
        } else {
            posix_spawn_file_actions_addchdir_np(&fa, cwd.path)
        }

        let lines = LineSplitter { [weak self] batch in
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.append(lines: batch) } }
        }

        // no stale markers: the previous child is gone by now (also a nextui that wrote
        // tmp/poweroff on its way out of a SIGTERM)
        for m in ["next", "poweroff", "reboot"] { unlink(path("tmp/\(m)")) }
        screen?.dropPendingInput()
        onChildStart?()

        let argv = ([bin] + args).map { strdup($0) } + [nil]
        let envp = env.map { strdup("\($0.key)=\($0.value)") } + [nil]
        defer { argv.forEach { free($0) }; envp.forEach { free($0) } }
        var pid: pid_t = 0
        let rc = posix_spawn(&pid, bin, &fa, &attr, argv, envp)
        pipe.fileHandleForWriting.closeFile() // the child has its copy
        guard rc == 0 else {
            refuse("could not start \(bin): \(String(cString: strerror(rc)))")
            return nil
        }
        let spawned = pid
        let child = Child(pid: spawned, tool: tool)
        child.pipe = pipe
        // Lines and the EOF all go through main.async from this one handler, so they
        // arrive in order; the handler tears itself down at EOF.
        pipe.fileHandleForReading.readabilityHandler = { [weak self] h in
            let d = h.availableData
            if !d.isEmpty { lines.feed(d); return }
            h.readabilityHandler = nil
            lines.flush()
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.childEOF(child) } }
        }
        DispatchQueue.global().async { [weak self] in
            var st: Int32 = 0
            while waitpid(spawned, &st, 0) < 0 && errno == EINTR {}
            let sig = st & 0x7f
            let signaled = sig != 0 && sig != 0x7f
            let status = signaled ? sig : (st >> 8) & 0xff
            DispatchQueue.main.async {
                MainActor.assumeIsolated { self?.childTerminated(child, status: status, signaled: signaled) }
            }
        }
        liveChild = pid
        // the reaper's record of the live child (nextui or the tool in its place)
        try? "\(pid)\n".write(toFile: path("nextui.pid"), atomically: true, encoding: .utf8)
        return child
    }

    private func refuse(_ why: String) {
        append("cannot launch: \(why)")
        state = .stopped
    }

    private func childTerminated(_ c: Child, status: Int32, signaled: Bool) {
        c.exited = true
        // nextui.pid only ever names a live nextui (a newer child may have replaced it)
        let pidFile = path("nextui.pid")
        if let s = try? String(contentsOfFile: pidFile, encoding: .utf8),
           s.trimmingCharacters(in: .whitespacesAndNewlines) == "\(c.pid)" {
            unlink(pidFile)
        }
        c.status = status
        c.signaled = signaled
        if let i = dying.firstIndex(where: { $0 === c }) {
            dying.remove(at: i)
            if dying.isEmpty && pendingStart {
                pendingStart = false
                spawn()
            }
            return
        }
        if c.eof {
            finish(c)
        } else {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { [weak self] in
                MainActor.assumeIsolated { self?.finish(c) }
            }
        }
    }

    private func childEOF(_ c: Child) {
        c.eof = true
        c.pipe = nil
        if c.exited { finish(c) }
    }

    private func finish(_ c: Child) {
        guard !c.finished else { return }
        c.finished = true
        guard c === current else { return } // stopped or relaunched meanwhile
        current = nil
        liveChild = 0
        if let tool = c.tool { return toolFinished(c, tool: tool) }
        let fm = FileManager.default
        if let raw = try? String(contentsOfFile: path("tmp/next"), encoding: .utf8) {
            unlink(path("tmp/next"))
            let cmd = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            if let pr = params,
               let t = ToolTable.resolve(nextCommand: cmd, sdFolder: pr.sdFolder, device: pr.device, binDir: pr.binDir) {
                restart(after: c) { $0.spawnTool(t) }
                return
            }
            if let pr = params, let pak = ToolTable.toolPak(nextCommand: cmd, sdFolder: pr.sdFolder),
               ToolTable.noDesktopBuild.contains(pak) {
                append("would launch: \(cmd) (\(pak): no desktop build)")
            } else {
                append("would launch: \(cmd)")
            }
            restart(after: c)
            return
        }
        if fm.fileExists(atPath: path("tmp/poweroff")) {
            quickRuns = 0
            unlink(path("tmp/poweroff"))
            append("nextui powered off")
            state = .stopped
        } else if fm.fileExists(atPath: path("tmp/reboot")) {
            unlink(path("tmp/reboot"))
            append("nextui rebooted: relaunching")
            restart(after: c)
        } else if !c.signaled && c.status == 0 {
            quickRuns = 0
            append("nextui exited")
            state = .stopped
        } else {
            quickRuns = 0
            let code = c.signaled ? 128 + c.status : c.status
            append(c.signaled ? "nextui exited (code \(code), signal \(c.status))" : "nextui exited (code \(code))")
            state = .exited(code)
        }
    }

    /// A tool ended: like MinUI.pak/launch.sh after `eval "$CMD"`, drop a tmp/next it
    /// left (the device loop removes it unrun), stop on tmp/poweroff, else bring nextui
    /// back (tmp/reboot too: a reboot comes back to nextui).
    private func toolFinished(_ c: Child, tool: String) {
        let fm = FileManager.default
        if c.signaled { append("tool \(tool) exited (code \(128 + c.status), signal \(c.status))") }
        else if c.status != 0 { append("tool \(tool) exited (code \(c.status))") }
        else { append("tool \(tool) exited") }
        if let cmd = try? String(contentsOfFile: path("tmp/next"), encoding: .utf8) {
            unlink(path("tmp/next"))
            append("tool \(tool) left tmp/next: ignored, as on the device: \(cmd.trimmingCharacters(in: .whitespacesAndNewlines))")
        }
        if fm.fileExists(atPath: path("tmp/poweroff")) {
            quickRuns = 0
            unlink(path("tmp/poweroff"))
            append("tool \(tool) powered off")
            state = .stopped
            return
        }
        if fm.fileExists(atPath: path("tmp/reboot")) {
            unlink(path("tmp/reboot"))
            append("tool \(tool) rebooted: relaunching nextui")
            return startChild()
        }
        // its launch.sh's loop (Emulator Settings: picker -> editor -> picker ...)
        if let t = c.launch, t.chain != nil, let pr = params {
            var out = ""
            if t.captureStdout {
                out = (try? String(contentsOfFile: path(LaunchLoop.toolStdout), encoding: .utf8)) ?? ""
                unlink(path(LaunchLoop.toolStdout))
                for l in out.split(separator: "\n") { append("tool \(tool) stdout: \(l)") }
            }
            let (next, notes) = ToolTable.followUp(after: t, stdout: out, status: c.status, signaled: c.signaled,
                                                   sdFolder: pr.sdFolder, device: pr.device)
            notes.forEach(append)
            if let next { return spawnTool(next) }
        }
        startChild()
    }

    /// nextui handed over (tmp/next) or rebooted: start the next one (nextui, or `next`:
    /// the tool it queued), after backoff when it keeps ending within quickRun of starting.
    private func restart(after c: Child, next: ((LaunchLoop) -> Void)? = nil) {
        quickRuns = Date().timeIntervalSince(c.started) < LaunchLoop.quickRun ? quickRuns + 1 : 0
        if quickRuns > LaunchLoop.quickRunLimit {
            append("nextui relaunched \(quickRuns) times in a row within \(LaunchLoop.quickRun) s: backing off \(LaunchLoop.backoff) s")
            if let next {
                let gen = generation
                DispatchQueue.main.asyncAfter(deadline: .now() + LaunchLoop.backoff) { [weak self] in
                    MainActor.assumeIsolated {
                        guard let self, self.generation == gen, self.current == nil else { return }
                        next(self)
                    }
                }
            } else {
                startChild(after: LaunchLoop.backoff)
            }
        } else if let next {
            next(self)
        } else {
            startChild()
        }
    }

    private func append(_ line: String) { append(lines: [line]) }

    /// A batch at a time: every call re-renders the window.
    private func append(lines: [String]) {
        logTotal += lines.count
        log.append(contentsOf: lines)
        if log.count > LaunchLoop.maxLogLines { log.removeFirst(log.count - LaunchLoop.maxLogLines) }
    }
}

/// Child output → whole lines, one batch per read (a partial last line is held until its newline or flush).
private final class LineSplitter: @unchecked Sendable {
    private let lock = NSLock()
    private var pending = Data()
    private let emit: ([String]) -> Void
    init(_ emit: @escaping ([String]) -> Void) { self.emit = emit }

    func feed(_ d: Data) {
        guard !d.isEmpty else { return }
        lock.lock()
        pending.append(d)
        var out: [String] = []
        while let nl = pending.firstIndex(of: 0x0A) {
            out.append(String(decoding: pending[pending.startIndex..<nl], as: UTF8.self))
            pending.removeSubrange(pending.startIndex...nl)
        }
        lock.unlock()
        if !out.isEmpty { emit(out) }
    }

    func flush() {
        lock.lock()
        let rest = pending.isEmpty ? nil : String(decoding: pending, as: UTF8.self)
        pending.removeAll()
        lock.unlock()
        if let rest { emit([rest]) }
    }
}

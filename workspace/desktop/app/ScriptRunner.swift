// Runs an SD card script (sdcard.sh / import-card.sh) in its own process group, so
// terminate() stops the script and everything it started (rsync, cp, find, ...), not
// just bash. Foundation's Process can't set a process group, hence posix_spawn with
// POSIX_SPAWN_SETPGROUP.
import Darwin
import Foundation

@MainActor
final class ScriptRunner {
    /// The script's pid, which is also its process group id; 0 before start / after exit.
    private(set) var pid: pid_t = 0
    private var exited = false
    /// Kept for the run: the read end closes when the Pipe is deallocated.
    private var pipe: Pipe?

    /// Starts `executable args` with stdin /dev/null and stdout+stderr as lines to
    /// onLine (on main), then onExit(status) on main after the output: exit code, or
    /// 128 + signal. Throws when posix_spawn fails.
    func start(executable: String, args: [String], environment: [String: String],
               onLine: @escaping @MainActor (String) -> Void,
               onExit: @escaping @MainActor (Int32) -> Void) throws {
        precondition(pid == 0, "ScriptRunner is single-use")
        let pipe = Pipe()
        let wfd = pipe.fileHandleForWriting.fileDescriptor

        var attr: posix_spawnattr_t?
        posix_spawnattr_init(&attr)
        defer { posix_spawnattr_destroy(&attr) }
        // own process group (pgid = its pid); no other inherited fds
        posix_spawnattr_setflags(&attr, Int16(POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_CLOEXEC_DEFAULT))
        posix_spawnattr_setpgroup(&attr, 0)
        var fa: posix_spawn_file_actions_t?
        posix_spawn_file_actions_init(&fa)
        defer { posix_spawn_file_actions_destroy(&fa) }
        posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0)
        posix_spawn_file_actions_adddup2(&fa, wfd, 1)
        posix_spawn_file_actions_adddup2(&fa, wfd, 2)

        let argv = ([executable] + args).map { strdup($0) } + [nil]
        let envp = environment.map { strdup("\($0.key)=\($0.value)") } + [nil]
        defer { argv.forEach { free($0) }; envp.forEach { free($0) } }
        var child: pid_t = 0
        let rc = posix_spawn(&child, executable, &fa, &attr, argv, envp)
        pipe.fileHandleForWriting.closeFile() // the child has its copy
        guard rc == 0 else {
            throw NSError(domain: NSPOSIXErrorDomain, code: Int(rc),
                          userInfo: [NSLocalizedDescriptionKey: String(cString: strerror(rc))])
        }
        pid = child
        self.pipe = pipe
        let spawned = child

        // Output and exit both arrive through main.async; the exit is reported once the
        // pipe has reached EOF (or 0.5 s after the exit, if a stray child keeps it open).
        // EOF and the status are recorded on main, by blocks queued after the lines they
        // follow: a status-side check that ran first could otherwise see EOF (set on the
        // reader's thread) while that reader's last lines still waited in the main queue,
        // and report the exit before them.
        let state = ExitState()
        let lines = LineBuffer { line in DispatchQueue.main.async { MainActor.assumeIsolated { onLine(line) } } }
        let finish: @MainActor () -> Void = {
            guard let status = state.takeIfDone() else { return }
            self.pid = 0
            self.exited = true
            self.pipe = nil
            onExit(status)
        }
        pipe.fileHandleForReading.readabilityHandler = { h in
            let d = h.availableData
            if !d.isEmpty { lines.feed(d); return }
            h.readabilityHandler = nil
            lines.flush()
            DispatchQueue.main.async { MainActor.assumeIsolated { state.setEOF(); finish() } }
        }
        DispatchQueue.global().async {
            var st: Int32 = 0
            while waitpid(spawned, &st, 0) < 0 && errno == EINTR {}
            let sig = st & 0x7f
            let status = sig == 0 ? (st >> 8) & 0xff : 128 + sig
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    state.setStatus(status)
                    finish()
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) {
                        MainActor.assumeIsolated { state.setEOF(); finish() }
                    }
                }
            }
        }
    }

    /// SIGTERM the whole process group, SIGKILL it 1 s later if anything is left.
    func terminate() {
        guard pid > 0, !exited else { return }
        let pg = pid
        kill(-pg, SIGTERM)
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            // the group outlives bash when its children ignore TERM
            if killpg(pg, 0) == 0 { killpg(pg, SIGKILL) }
        }
    }

    private final class ExitState: @unchecked Sendable {
        private let lock = NSLock()
        private var status: Int32?
        private var eof = false
        private var reported = false
        func setStatus(_ s: Int32) { lock.lock(); status = s; lock.unlock() }
        func setEOF() { lock.lock(); eof = true; lock.unlock() }
        /// The status, once: when both the exit and EOF have been seen.
        func takeIfDone() -> Int32? {
            lock.lock(); defer { lock.unlock() }
            guard let s = status, eof, !reported else { return nil }
            reported = true
            return s
        }
    }
}

/// Process output → whole lines.
final class LineBuffer: @unchecked Sendable {
    private let lock = NSLock()
    private var pending = Data()
    private let emit: (String) -> Void
    init(_ emit: @escaping (String) -> Void) { self.emit = emit }

    func feed(_ d: Data) {
        lock.lock()
        pending.append(d)
        var out: [String] = []
        while let nl = pending.firstIndex(of: 0x0A) {
            out.append(String(decoding: pending[pending.startIndex..<nl], as: UTF8.self))
            pending.removeSubrange(pending.startIndex...nl)
        }
        lock.unlock()
        out.forEach(emit)
    }

    func flush() {
        lock.lock()
        let rest = pending.isEmpty ? nil : String(decoding: pending, as: UTF8.self)
        pending.removeAll()
        lock.unlock()
        if let rest { emit(rest) }
    }
}

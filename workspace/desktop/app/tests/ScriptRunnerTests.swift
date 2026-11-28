// ScriptRunner: output lines, exit status, and terminate() stopping the whole process
// group (a child the script started, which ignores nothing special, must die too).
import Darwin
import Foundation

@MainActor
func runScriptRunnerTests(scratch: String) {
    let env = ProcessInfo.processInfo.environment

    // 1. lines and the exit status, after the output
    do {
        let r = ScriptRunner()
        var lines: [String] = [], status: Int32? = nil, linesAtExit = 0
        try? r.start(executable: "/bin/bash", args: ["-c", "echo one; echo two >&2; printf three; exit 4"],
                     environment: env, onLine: { lines.append($0) },
                     onExit: { status = $0; linesAtExit = lines.count })
        _ = waitUntil(5) { status != nil }
        check(lines == ["one", "two", "three"], "script output lines, got \(lines)")
        check(status == 4 && linesAtExit == 3, "exit 4 reported after all output, got \(String(describing: status))")
    }

    // 1b. the same, many times over: the exit must never overtake the last lines (it
    //     did ~2 in 10 runs when the reader set EOF off main while its lines still sat
    //     in the main queue)
    do {
        var bad = 0, done = 0
        for i in 0..<150 {
            let r = ScriptRunner()
            var n = 0, atExit = -1
            try? r.start(executable: "/bin/sh", args: ["-c", "echo a; echo b >&2; printf c; exit \(i % 7)"],
                         environment: env, onLine: { _ in n += 1 }, onExit: { _ in atExit = n })
            _ = waitUntil(5) { atExit >= 0 }
            if atExit != 3 { bad += 1 }
            if atExit >= 0 { done += 1 }
        }
        check(bad == 0 && done == 150, "150 quick scripts: exit reported after all 3 lines every time (\(bad) early, \(done) done)")
    }

    // 2. terminate() kills the script and the sleep it started (same process group)
    do {
        let r = ScriptRunner()
        var lines: [String] = [], status: Int32? = nil
        try? r.start(executable: "/bin/bash", args: ["-c", "sleep 30 & echo $!; wait"], environment: env,
                     onLine: { lines.append($0) }, onExit: { status = $0 })
        _ = waitUntil(5) { !lines.isEmpty }
        let child = pid_t(lines.first ?? "") ?? 0
        let alive: (pid_t) -> Bool = { $0 > 0 && kill($0, 0) == 0 }
        check(alive(child) && getpgid(child) == r.pid && r.pid != getpgrp(),
              "the script's sleep child \(child) runs in the script's own group \(r.pid)")
        r.terminate()
        _ = waitUntil(5) { status != nil && !alive(child) }
        check(status != nil, "terminated script reported its exit, got \(String(describing: status))")
        check(!alive(child), "the script's child is gone after terminate()")
        if alive(child) { kill(child, SIGKILL) }
    }

    // 3. a child that ignores TERM is SIGKILLed 1 s later
    do {
        let r = ScriptRunner()
        var lines: [String] = [], status: Int32? = nil
        try? r.start(executable: "/bin/bash",
                     args: ["-c", "(trap '' TERM; exec sleep 30) & echo $!; wait"], environment: env,
                     onLine: { lines.append($0) }, onExit: { status = $0 })
        _ = waitUntil(5) { !lines.isEmpty }
        let child = pid_t(lines.first ?? "") ?? 0
        let alive: (pid_t) -> Bool = { $0 > 0 && kill($0, 0) == 0 }
        RunLoop.main.run(until: Date().addingTimeInterval(0.2))
        r.terminate()
        _ = waitUntil(4) { !alive(child) }
        check(!alive(child), "a TERM-ignoring child is killed by the follow-up SIGKILL")
        _ = waitUntil(2) { status != nil }
        if alive(child) { kill(child, SIGKILL) }
    }
}

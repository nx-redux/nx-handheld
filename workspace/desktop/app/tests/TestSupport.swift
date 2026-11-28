// Plain-assert test support (no XCTest without Xcode): make -C workspace/desktop app-test
import Foundation

nonisolated(unsafe) var testFailures = 0
nonisolated(unsafe) var testChecks = 0

func check(_ cond: Bool, _ msg: @autoclosure () -> String, file: StaticString = #fileID, line: UInt = #line) {
    testChecks += 1
    if cond {
        print("ok: \(msg())")
    } else {
        testFailures += 1
        print("FAIL: \(msg()) (\(file):\(line))")
    }
}

func approx(_ a: Double, _ b: Double, _ tol: Double) -> Bool { abs(a - b) <= tol }

/// Run the main run loop until cond() or the timeout; true when cond() held.
@MainActor
func waitUntil(_ timeout: TimeInterval, _ cond: () -> Bool) -> Bool {
    let end = Date().addingTimeInterval(timeout)
    while Date() < end {
        if cond() { return true }
        RunLoop.main.run(until: Date().addingTimeInterval(0.02))
    }
    return cond()
}

func makeExecutable(_ path: String, _ body: String) {
    try? FileManager.default.createDirectory(atPath: (path as NSString).deletingLastPathComponent,
                                             withIntermediateDirectories: true)
    FileManager.default.createFile(atPath: path, contents: body.data(using: .utf8),
                                   attributes: [.posixPermissions: 0o755])
}

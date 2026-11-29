// make -C workspace/desktop app-test      (fake binaries)
// make -C workspace/desktop app-real-test (the real build/tg5040/nextui)
import Foundation

let args = CommandLine.arguments
let buildDir = URL(fileURLWithPath: ProcessInfo.processInfo.environment["NXDESKTOP_BUILD"] ?? "build").standardizedFileURL.path
let scratch = NSTemporaryDirectory() + "nxds-app-test-\(getpid())"
try? FileManager.default.createDirectory(atPath: scratch, withIntermediateDirectories: true)

MainActor.assumeIsolated {
    if args.count >= 2 && args[1] == "--real" {
        runRealNextuiCheck(buildDir: buildDir, sdFolder: args.count >= 3 ? args[2] : NSTemporaryDirectory() + "nxdesktop-prep-test",
                           png: args.count >= 4 ? args[3] : "\(buildDir)/tests/real-frame.png")
    } else {
        runDisplayMathTests()
        runKeyMapTests(buildDir: buildDir)
        runSharedScreenTests()
        runButtonStateTests()
        runLaunchLoopTests(buildDir: buildDir, scratch: scratch)
        runToolTableTests(buildDir: buildDir, scratch: scratch)
        runToolEntriesTests(buildDir: buildDir, scratch: scratch)
        runScriptRunnerTests(scratch: scratch)
    }
}
try? FileManager.default.removeItem(atPath: scratch)
print(testFailures == 0 ? "app tests: ok (\(testChecks) checks)" : "app tests: \(testFailures) of \(testChecks) FAILED")
exit(testFailures == 0 ? 0 : 1)

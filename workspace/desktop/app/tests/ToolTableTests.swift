// ToolTable (Tools.swift) and LaunchLoop running a tool from nextui's tmp/next.
import Foundation

func toolRuns(_ id: String) -> Int {
    guard let s = try? String(contentsOfFile: "\(instRoot)/\(id)/toolruns", encoding: .utf8) else { return 0 }
    return s.split(separator: "\n").count
}

/// A fake nextui that queues `next` on its first run only, then exits 0.
func fakeNextuiQueueing(_ next: String) -> String {
    """
    #!/bin/sh
    echo x >> "$NXDESKTOP_ROOT/runs"
    n=$(wc -l < "$NXDESKTOP_ROOT/runs" | tr -d ' ')
    if [ "$n" = 1 ]; then
      cat > "$NXDESKTOP_ROOT/tmp/next" <<'NXEOF'
    \(next)
    NXEOF
    fi
    exit 0
    """
}

/// A fake tool binary at <bin>/<plat>/tools/<name> running `body` after logging its env.
func makeFakeTool(_ bin: String, name: String, body: String) {
    for plat in ["tg5040", "tg5050"] {
        makeExecutable("\(bin)/\(plat)/tools/\(name)", """
        #!/bin/sh
        echo x >> "$NXDESKTOP_ROOT/toolruns"
        echo "tool ran in $PWD dev=$DEVICE shm=$NXDESKTOP_SHM video=$SDL_VIDEODRIVER logs=$LOGS_PATH args=$*"
        \(body)
        """)
    }
}

@MainActor
func runToolTableTests(buildDir: String, scratch: String) {
    let fm = FileManager.default
    let sd = "\(scratch)/sd-tools"
    makePreparedFolder(sd)
    let sdURL = URL(fileURLWithPath: sd)
    let pakDir = "\(sd)/.system/paks/Tools/Settings.pak"
    try? fm.createDirectory(atPath: pakDir, withIntermediateDirectories: true)
    let binURL = URL(fileURLWithPath: "/bin-dir")

    // 1. shellWords: what nextui writes (single quotes, '\'' for a quote)
    check(ToolTable.shellWords("'/a b/c.sh'") == ["/a b/c.sh"], "one quoted word")
    check(ToolTable.shellWords("'/x/it'\\''s.pak/launch.sh' '/r o m'\n") == ["/x/it's.pak/launch.sh", "/r o m"],
          "escaped quote and two words")
    check(ToolTable.shellWords("'unbalanced") == nil, "unbalanced quote -> nil")
    check(ToolTable.shellWords("'/a' ; rm x") == nil && ToolTable.shellWords("$(x)") == nil, "shell syntax -> nil")

    // 2. toolPak / resolve
    let realForm = "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/Settings.pak/launch.sh'"
    let sdForm = "'\(sd)/.system/paks/Tools/Settings.pak/launch.sh'"
    check(ToolTable.toolPak(nextCommand: realForm, sdFolder: sdURL) == "Settings.pak", "SDCARD form -> Settings.pak")
    check(ToolTable.toolPak(nextCommand: sdForm, sdFolder: sdURL) == "Settings.pak", "SD folder form -> Settings.pak")
    check(ToolTable.toolPak(nextCommand: "'/tmp/nxdesktop/SDCARD/Tools/tg5040/Settings.pak/launch.sh'", sdFolder: sdURL) == nil,
          "a user Tools/<plat> pak is not a system tool")
    check(ToolTable.toolPak(nextCommand: "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/../Emus/X.pak/launch.sh'", sdFolder: sdURL) == nil,
          "a path leaving Tools/ is not a tool")
    check(ToolTable.toolPak(nextCommand: "'/tmp/nxdesktop/SDCARD/Emus/tg5040/GBA.pak/launch.sh' '/r.gba'", sdFolder: sdURL) == nil,
          "emu launch is not a tool")
    if let t = ToolTable.resolve(nextCommand: realForm, sdFolder: sdURL, device: .smartProS, binDir: binURL) {
        check(t.name == "settings" && t.binary.path == "/bin-dir/tg5050/tools/settings", "Settings -> tg5050/tools/settings: \(t.binary.path)")
        check(t.cwd.path == pakDir, "cwd = pak dir in the SD folder: \(t.cwd.path)")
        check(t.args.isEmpty, "settings has no args")
        check(t.env["DEVICE"] == "smartpros" && t.env["TRIMUI_MODEL"] == "Trimui Smart Pro S", "DEVICE/TRIMUI_MODEL for Smart Pro S")
        check(t.env["LOGS_PATH"] == "/tmp/nxdesktop/SDCARD/.userdata/tg5050/logs"
              && t.env["SDCARD_PATH"] == "/tmp/nxdesktop/SDCARD" && t.env["HOME"] == "/tmp/nxdesktop/SDCARD/.userdata/tg5050",
              "device paths env through the mapped SDCARD")
    } else { check(false, "Settings resolves") }
    check(ToolTable.resolve(nextCommand: "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/Files.pak/launch.sh'", sdFolder: sdURL,
                            device: .brick, binDir: binURL) == nil, "Files.pak does not resolve")
    check(ToolTable.noDesktopBuild.contains("Files.pak"), "Files.pak is listed as no desktop build")

    // 3. LaunchLoop: nextui queues Settings, the tool exits 0 -> nextui relaunched
    do {
        let bin = "\(scratch)/bin-tool-ok"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(sdForm), realBuild: buildDir)
        makeFakeTool(bin, name: "settings", body: "exit 0")
        let id = "t-20"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        // every child start (nextui, the tool, nextui again) calls onChildStart with its
        // input ring already empty: a B down pushed while the previous child ran (and
        // that child never read: the fakes are shell scripts) is not inherited
        var starts = 0, ringEmptyAtEachStart = true
        loop.onChildStart = {
            starts += 1
            guard let shm = loop.screen?.shared else { ringEmptyAtEachStart = false; return }
            var ev = NXDSInputEvent()
            if NXDS_popInput(shm, &ev) { ringEmptyAtEachStart = false }
            // after run() returns: the child is running
            DispatchQueue.main.async { loop.screen?.push(scancode: 29, down: true) }
        }
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(starts == 3 && ringEmptyAtEachStart,
              "onChildStart at each of the 3 child starts, ring empty each time (starts \(starts), empty \(ringEmptyAtEachStart))")
        check(toolRuns(id) == 1, "tool ran once, got \(toolRuns(id))")
        check(runs(id) == 2 && loop.state == .stopped, "nextui relaunched after the tool: runs \(runs(id)) \(loop.state)")
        check(loop.log.contains { $0.hasPrefix("tool: settings") }, "log has tool: settings")
        check(loop.log.contains { ($0.contains("tool ran in \(pakDir)") || $0.contains("tool ran in /private\(pakDir)"))
                && $0.contains("dev=brick shm=/nxds-t-20 video=offscreen logs=/tmp/nxdesktop/SDCARD/.userdata/tg5040/logs") },
              "tool cwd = pak dir, env: \(loop.log.filter { $0.contains("tool ran") })")
        check(loop.log.contains { $0.contains("tool settings exited") }, "tool exit logged")
        check(!loop.log.contains { $0.contains("would launch:") }, "no would launch for a known tool")
        loop.removeInstance()
    }

    // 4. the tool exits non-zero -> logged, nextui relaunched; the SDCARD form works too
    do {
        let bin = "\(scratch)/bin-tool-fail"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(realForm), realBuild: buildDir)
        makeFakeTool(bin, name: "settings", body: "exit 3")
        let id = "t-21"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .smartProS, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(toolRuns(id) == 1 && runs(id) == 2 && loop.state == .stopped,
              "failing tool: nextui relaunched (tool \(toolRuns(id)), nextui \(runs(id)), \(loop.state))")
        check(loop.log.contains { $0.contains("tool settings exited (code 3)") }, "non-zero exit logged")
        check(loop.log.contains { $0.contains("dev=smartpros") }, "Smart Pro S tool gets DEVICE=smartpros")
        loop.removeInstance()
    }

    // 5. unknown pak -> would launch; Files.pak -> no desktop build; both relaunch nextui
    for (n, cmd, want) in [(22, "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/Nope.pak/launch.sh'", "would launch: "),
                           (23, "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/Files.pak/launch.sh'", "no desktop build")] {
        let bin = "\(scratch)/bin-tool-\(n)"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(cmd), realBuild: buildDir)
        makeFakeTool(bin, name: "settings", body: "exit 0")
        let id = "t-\(n)"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(runs(id) == 2 && toolRuns(id) == 0 && loop.state == .stopped, "\(cmd): no tool run, nextui relaunched")
        check(loop.log.contains { $0.contains(want) && $0.contains(cmd) }, "\(cmd) logged as '\(want)'")
        loop.removeInstance()
    }

    // 6. the tool's own markers: its tmp/next is dropped (the device loop removes it);
    //    tmp/reboot relaunches nextui; tmp/poweroff stops
    do {
        let bin = "\(scratch)/bin-tool-next"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(realForm), realBuild: buildDir)
        makeFakeTool(bin, name: "settings", body: "echo \"'/x/y.pak/launch.sh'\" > \"$NXDESKTOP_ROOT/tmp/next\"; touch \"$NXDESKTOP_ROOT/tmp/reboot\"; exit 0")
        let id = "t-24"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(runs(id) == 2 && loop.state == .stopped, "after tool next+reboot: nextui ran again (\(runs(id)), \(loop.state))")
        check(!loop.log.contains { $0.contains("would launch: '/x/y.pak") }, "the tool's tmp/next is not run")
        check(loop.log.contains { $0.contains("ignored") && $0.contains("tmp/next") }, "the dropped tmp/next is logged")
        check(loop.log.contains { $0.contains("rebooted") }, "the tool's reboot is logged")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/next") && !fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/reboot"),
              "markers consumed")
        loop.removeInstance()

        let binP = "\(scratch)/bin-tool-poweroff"
        makeFakeBinDir(binP, script: fakeNextuiQueueing(realForm), realBuild: buildDir)
        makeFakeTool(binP, name: "settings", body: "touch \"$NXDESKTOP_ROOT/tmp/poweroff\"; exit 0")
        let idP = "t-25"
        try? fm.removeItem(atPath: "\(instRoot)/\(idP)")
        let lp = LaunchLoop(instanceID: idP)
        lp.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: binP))
        _ = waitUntil(10) { toolRuns(idP) >= 1 && lp.state == .stopped }
        RunLoop.main.run(until: Date().addingTimeInterval(0.3))
        check(runs(idP) == 1 && lp.state == .stopped && lp.log.contains { $0.contains("powered off") },
              "tool poweroff stops the instance (nextui runs \(runs(idP)), \(lp.state))")
        lp.removeInstance()
    }

    // 7. stop() while the tool runs kills it; nextui.pid names the tool meanwhile
    do {
        let bin = "\(scratch)/bin-tool-hang"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(realForm), realBuild: buildDir)
        makeFakeTool(bin, name: "settings", body: "echo toolup\nwhile :; do sleep 0.1; done")
        let id = "t-26"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(5) { loop.log.contains("toolup") }
        let pid = loop.childPID
        check(pid > 0 && loop.state == .running, "tool running (pid \(pid))")
        let rec = (try? String(contentsOfFile: "\(loop.instanceDir)/nextui.pid", encoding: .utf8))?
            .trimmingCharacters(in: .whitespacesAndNewlines)
        check(rec == "\(pid)", "nextui.pid names the running tool (\(rec ?? "nil"))")
        check(LaunchLoop.isOurNextui(pid) == false, "a /bin/sh fake tool is not one of ours (isOurNextui)")
        loop.stop()
        check(waitUntil(3) { kill(pid, 0) != 0 }, "stop kills the tool")
        check(loop.log.contains { $0.contains("stopped tool settings") }, "stop logged with the tool name")
        RunLoop.main.run(until: Date().addingTimeInterval(0.3))
        check(loop.state == .stopped && runs(id) == 1, "no nextui relaunch after a stop (\(loop.state), \(runs(id)))")
        loop.removeInstance()
    }

    // 8. a known tool whose binary is missing: logged, nextui relaunched
    do {
        let bin = "\(scratch)/bin-tool-missing"
        makeFakeBinDir(bin, script: fakeNextuiQueueing(realForm), realBuild: buildDir)
        let id = "t-27"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(runs(id) == 2 && loop.state == .stopped, "missing tool binary: nextui relaunched")
        check(loop.log.contains { $0.contains("missing") && $0.contains("tg5040/tools/settings") }, "missing tool binary logged")
        loop.removeInstance()
    }

    // 9. isOurNextui accepts the tool binaries too (reaping an orphaned tool)
    do {
        let tb = "\(scratch)/orph-tool/tg5040/tools/settings"
        try? fm.createDirectory(atPath: (tb as NSString).deletingLastPathComponent, withIntermediateDirectories: true)
        try? fm.copyItem(atPath: "\(buildDir)/tests/sleeper", toPath: tb)
        let p = Process()
        p.executableURL = URL(fileURLWithPath: tb); p.arguments = ["30"]
        do { try p.run() } catch { check(false, "start tool sleeper: \(error)") }
        check(LaunchLoop.isOurNextui(p.processIdentifier), "isOurNextui: .../tg5040/tools/<name> yes")
        p.terminate()
    }
}

import Foundation

let instRoot = "/tmp/nxdesktop"

/// workspace/desktop/sdcard.sh (the folder check LaunchLoop runs before a launch).
func sdcardScript(_ realBuild: String) -> String {
    URL(fileURLWithPath: "\(realBuild)/../sdcard.sh").standardizedFileURL.path
}

/// A folder LaunchLoop accepts: exists, with the .nxdesktop marker Prepare writes.
func makePreparedFolder(_ dir: String, platforms: [String] = ["tg5040", "tg5050"]) {
    try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
    let marker = (["nxdesktop"] + platforms.map { "platform=\($0)" }).joined(separator: "\n") + "\n"
    FileManager.default.createFile(atPath: "\(dir)/.nxdesktop", contents: marker.data(using: .utf8))
}

/// A binDir holding a fake tg5040/nextui (and tg5050/nextui), the paths dylib and sdcard.sh.
/// SIP strips DYLD_* for /bin/sh, so the fake writes $NXDESKTOP_ROOT/tmp/... (what the
/// dylib maps nextui's /tmp/... to) and counts its runs in $NXDESKTOP_ROOT/runs.
func makeFakeBinDir(_ dir: String, script: String, realBuild: String) {
    let fm = FileManager.default
    try? fm.removeItem(atPath: dir)
    for plat in ["tg5040", "tg5050"] { makeExecutable("\(dir)/\(plat)/nextui", script) }
    try? fm.createSymbolicLink(atPath: "\(dir)/libnxdesktop_paths.dylib",
                               withDestinationPath: "\(realBuild)/libnxdesktop_paths.dylib")
    try? fm.createSymbolicLink(atPath: "\(dir)/sdcard.sh", withDestinationPath: sdcardScript(realBuild))
}

let fakeNextOnce = """
#!/bin/sh
echo "fake run in $PWD shm=$NXDESKTOP_SHM dev=${DEVICE:-none} video=$SDL_VIDEODRIVER"
echo x >> "$NXDESKTOP_ROOT/runs"
n=$(wc -l < "$NXDESKTOP_ROOT/runs" | tr -d ' ')
if [ "$n" = 1 ]; then
  sleep 0.3
  printf '"/sd/Emus/GBA.pak/launch.sh" "/sd/Roms/GBA/%s.gba"\\n' "$NXDESKTOP_SHM" > "$NXDESKTOP_ROOT/tmp/next"
fi
exit 0
"""

func runs(_ id: String) -> Int {
    guard let s = try? String(contentsOfFile: "\(instRoot)/\(id)/runs", encoding: .utf8) else { return 0 }
    return s.split(separator: "\n").count
}

@MainActor
func runLaunchLoopTests(buildDir: String, scratch: String) {
    let fm = FileManager.default
    let sd = "\(scratch)/sd"
    makePreparedFolder(sd)
    let bin = "\(scratch)/bin-next"
    makeFakeBinDir(bin, script: fakeNextOnce, realBuild: buildDir)

    // 1. /tmp/next once, then a plain exit
    do {
        let id = "t-1"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        check(loop.instanceDir == "\(instRoot)/t-1" && loop.shmName == "/nxds-t-1", "instance dir and shm name")
        // a stale marker from an earlier session must not trigger anything
        try? fm.createDirectory(atPath: "\(instRoot)/\(id)/tmp", withIntermediateDirectories: true)
        fm.createFile(atPath: "\(instRoot)/\(id)/tmp/poweroff", contents: Data())
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bin))
        check(loop.state == .running, "running after launch, got \(loop.state)")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/poweroff"), "stale tmp/poweroff removed")
        let link = try? fm.destinationOfSymbolicLink(atPath: "\(instRoot)/\(id)/SDCARD")
        check(link == sd, "SDCARD symlink -> \(sd), got \(link ?? "nil")")
        check(loop.screen != nil, "shm created before nextui")
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(runs(id) == 2, "fake ran twice, got \(runs(id))")
        check(loop.state == .stopped, "final state .stopped, got \(loop.state)")
        check(loop.log.contains { $0.contains("would launch: \"/sd/Emus/GBA.pak/launch.sh\" \"/sd/Roms/GBA//nxds-t-1.gba\"") },
              "log has would launch: <content>")
        check(loop.log.contains { $0.contains("fake run in \(sd)") || $0.contains("fake run in /private\(sd)") },
              "cwd = SD folder, output logged")
        check(loop.log.contains { $0.contains("shm=/nxds-t-1 dev=brick video=offscreen") }, "env DEVICE/SHM/video")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/next"), "tmp/next gone")
        loop.removeInstance()
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)"), "removeInstance removes the dir")
    }

    // 2. exit 3 -> .exited(3); a signal -> .exited
    do {
        let b3 = "\(scratch)/bin-exit3"
        makeFakeBinDir(b3, script: "#!/bin/sh\necho dying\nexit 3\n", realBuild: buildDir)
        let loop = LaunchLoop(instanceID: "t-3")
        loop.launch(device: .smartProS, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: b3))
        _ = waitUntil(5) { loop.state != .running }
        check(loop.state == .exited(3), "exit 3 -> .exited(3), got \(loop.state)")
        check(loop.log.contains { $0.contains("nextui exited (code 3)") }, "log says nextui exited (code 3)")

        let bs = "\(scratch)/bin-segv"
        makeFakeBinDir(bs, script: "#!/bin/sh\nkill -SEGV $$\n", realBuild: buildDir)
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bs))
        _ = waitUntil(5) { loop.state != .running }
        if case .exited(let c) = loop.state { check(c != 0, "signal -> .exited(non-zero), got \(c)") }
        else { check(false, "signal -> .exited, got \(loop.state)") }
        loop.removeInstance()
    }

    // 3. poweroff marker -> stopped (even with exit 0 and no relaunch); reboot -> relaunch
    do {
        let bp = "\(scratch)/bin-power"
        makeFakeBinDir(bp, script: """
        #!/bin/sh
        echo x >> "$NXDESKTOP_ROOT/runs"
        n=$(wc -l < "$NXDESKTOP_ROOT/runs" | tr -d ' ')
        [ "$n" = 1 ] && touch "$NXDESKTOP_ROOT/tmp/reboot"
        [ "$n" = 2 ] && touch "$NXDESKTOP_ROOT/tmp/poweroff"
        exit 0
        """, realBuild: buildDir)
        let id = "t-4"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brickPro, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bp))
        _ = waitUntil(5) { runs(id) >= 2 && loop.state != .running }
        check(runs(id) == 2 && loop.state == .stopped, "reboot relaunches, poweroff stops: runs \(runs(id)) \(loop.state)")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/poweroff") && !fm.fileExists(atPath: "\(instRoot)/\(id)/tmp/reboot"),
              "markers consumed")
        loop.removeInstance()
    }

    // 4. stop(): SIGTERM, then SIGKILL after 1 s when ignored
    do {
        let bh = "\(scratch)/bin-hang"
        makeFakeBinDir(bh, script: "#!/bin/sh\ntrap '' TERM\necho hanging\nwhile :; do sleep 0.1; done\n", realBuild: buildDir)
        let loop = LaunchLoop(instanceID: "t-5")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bh))
        _ = waitUntil(3) { loop.log.contains { $0.contains("hanging") } }
        let pid = loop.childPID
        check(pid > 0, "child pid known")
        let t0 = Date()
        loop.stop()
        check(loop.state == .stopped, "stop -> .stopped at once")
        _ = waitUntil(4) { kill(pid, 0) != 0 }
        let dt = Date().timeIntervalSince(t0)
        check(kill(pid, 0) != 0 && dt >= 0.9 && dt < 3, "TERM-ignoring child killed after ~1 s (\(dt) s)")
        RunLoop.main.run(until: Date().addingTimeInterval(0.2))
        check(loop.state == .stopped, "still .stopped after the child's exit is reaped")

        // relaunch = stop + launch with the last parameters
        loop.relaunch()
        check(loop.state == .running && loop.childPID != pid, "relaunch starts a new child")

        // app quit: the SIGKILL can't wait for the run loop
        _ = waitUntil(3) { loop.log.filter { $0.contains("hanging") }.count >= 2 }
        let pid2 = loop.childPID
        loop.stop()
        let t1 = Date()
        LaunchLoop.killStopping()
        let killTime = Date().timeIntervalSince(t1)
        _ = waitUntil(0.4) { kill(pid2, 0) != 0 }
        check(pid2 > 0 && kill(pid2, 0) != 0 && killTime < 0.9, "killStopping kills a TERM-ignoring child (\(killTime) s)")
        loop.removeInstance()
    }

    // 4b. stop() signals the child's process group: a background job it started (as
    // wget_fetch's background curl) is stopped too, even one that ignores TERM
    do {
        let bb = "\(scratch)/bin-bg"
        makeFakeBinDir(bb, script: """
        #!/bin/sh
        sleep 30 &
        echo $! > "$NXDESKTOP_ROOT/bg-term"
        # its pid file is written once TERM is ignored (the test waits for it)
        sh -c 'trap "" TERM; echo $$ > "$NXDESKTOP_ROOT/bg-hang"; while :; do sleep 0.1; done' &
        wait
        """, realBuild: buildDir)
        let id = "t-bg"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bb))
        let pid = loop.childPID
        func bgPid(_ f: String) -> pid_t {
            pid_t((try? String(contentsOfFile: "\(instRoot)/\(id)/\(f)", encoding: .utf8))?
                .trimmingCharacters(in: .whitespacesAndNewlines) ?? "") ?? 0
        }
        _ = waitUntil(3) { bgPid("bg-term") > 0 && bgPid("bg-hang") > 0 }
        let term = bgPid("bg-term"), hang = bgPid("bg-hang")
        check(pid > 0 && getpgid(pid) == pid, "child leads its own process group (pgid \(getpgid(pid)) pid \(pid))")
        check(getpgid(pid) != getpgrp(), "child's group is not the app's")
        check(term > 0 && hang > 0 && kill(term, 0) == 0 && kill(hang, 0) == 0 && getpgid(term) == pid,
              "background jobs running in the child's group (\(term), \(hang))")
        let t0 = Date()
        loop.stop()
        _ = waitUntil(1) { kill(term, 0) != 0 }
        check(kill(term, 0) != 0, "background sleep stopped by the group SIGTERM")
        _ = waitUntil(4) { kill(hang, 0) != 0 && kill(pid, 0) != 0 }
        let dt = Date().timeIntervalSince(t0)
        check(kill(hang, 0) != 0 && kill(pid, 0) != 0 && dt >= 0.9 && dt < 3,
              "TERM-ignoring background job killed with the group after ~1 s (\(dt) s)")
        check(killpg(pid, 0) != 0, "nothing left in the group")
        loop.removeInstance()
    }

    // 5. two instances at once, each with its own tmp/next
    do {
        try? fm.removeItem(atPath: "\(instRoot)/t-1")
        try? fm.removeItem(atPath: "\(instRoot)/t-2")
        let a = LaunchLoop(instanceID: "t-1"), b = LaunchLoop(instanceID: "t-2")
        let sd2 = "\(scratch)/sd2"
        makePreparedFolder(sd2)
        a.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bin))
        b.launch(device: .brickPro, sdFolder: URL(fileURLWithPath: sd2), binDir: URL(fileURLWithPath: bin))
        check(a.state == .running && b.state == .running, "both running at once")
        _ = waitUntil(10) { a.state == .stopped && b.state == .stopped }
        let la = a.log.filter { $0.contains("would launch:") }, lb = b.log.filter { $0.contains("would launch:") }
        check(la.count == 1 && la[0].contains("/nxds-t-1.gba"), "t-1 sees only its own tmp/next: \(la)")
        check(lb.count == 1 && lb[0].contains("/nxds-t-2.gba"), "t-2 sees only its own tmp/next: \(lb)")
        check(runs("t-1") == 2 && runs("t-2") == 2, "each ran twice")
        check((try? fm.destinationOfSymbolicLink(atPath: "\(instRoot)/t-2/SDCARD")) == sd2, "t-2 SDCARD -> its own folder")
        a.removeInstance(); b.removeInstance()
    }

    // 6. missing binary / dylib: logged, not running
    do {
        let loop = LaunchLoop(instanceID: "t-6")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: "\(scratch)/nope"),
                    sdcardScript: URL(fileURLWithPath: sdcardScript(buildDir)))
        check(loop.state != .running && loop.log.contains { $0.contains("nope/tg5040/nextui") }, "missing binary logged")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: "\(scratch)/nope"))
        check(loop.state != .running && loop.log.contains { $0.contains("missing") && $0.contains("nope/sdcard.sh") },
              "missing sdcard.sh logged")
        loop.removeInstance()
    }

    // 7. reapStaleInstances
    do {
        let dead = "\(instRoot)/999999-1"
        try? fm.createDirectory(atPath: "\(dead)/tmp", withIntermediateDirectories: true)
        let deadShm = NXDS_create("/nxds-999999-1")
        check(deadShm != nil, "made a stale shm")
        if let deadShm { munmap(deadShm, NXDS_sharedSize()) }
        let liveID = "\(getpid())-7"
        let live = LaunchLoop(instanceID: liveID)
        live.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: "\(scratch)/bin-hang"))
        let hadSD = (try? fm.attributesOfItem(atPath: "\(instRoot)/SDCARD")) != nil
        let other = "\(instRoot)/t-keep"
        try? fm.createDirectory(atPath: other, withIntermediateDirectories: true)
        LaunchLoop.reapStaleInstances()
        check(!fm.fileExists(atPath: dead), "dead-pid instance dir removed")
        check(!NXDS_exists("/nxds-999999-1"), "dead-pid shm unlinked")
        shm_unlink("/nxds-999999-1")
        check(fm.fileExists(atPath: live.instanceDir) && live.state == .running, "live instance kept")
        check(fm.fileExists(atPath: other), "non-instance entry kept")
        check(LaunchLoop.otherInstances(sharing: URL(fileURLWithPath: sd), except: "x") == [liveID],
              "otherInstances finds the live instance on the same SD folder")
        check(LaunchLoop.otherInstances(sharing: URL(fileURLWithPath: sd), except: liveID).isEmpty,
              "otherInstances skips the caller")
        check(!hadSD || (try? fm.attributesOfItem(atPath: "\(instRoot)/SDCARD")) != nil, "SDCARD symlink kept")
        try? fm.removeItem(atPath: other)
        live.stop()
        live.removeInstance()
    }

    // 8. relaunch waits for the old nextui: one that writes tmp/poweroff 0.5 s after
    //    SIGTERM must not overlap the new one, nor turn its exit 3 into "powered off"
    do {
        let bw = "\(scratch)/bin-slowterm"
        makeFakeBinDir(bw, script: """
        #!/bin/sh
        R="$NXDESKTOP_ROOT"
        mkdir "$R/lock" 2>/dev/null || echo overlap >> "$R/overlap"
        echo x >> "$R/runs"
        n=$(wc -l < "$R/runs" | tr -d ' ')
        if [ "$n" = 1 ]; then
          trap 'sleep 0.5; touch "$R/tmp/poweroff"; rmdir "$R/lock"; exit 0' TERM
          echo up1
          while :; do sleep 0.05; done
        fi
        rmdir "$R/lock"
        exit 3
        """, realBuild: buildDir)
        let id = "t-8"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bw))
        _ = waitUntil(3) { loop.log.contains { $0 == "up1" } }
        let t0 = Date()
        loop.relaunch()
        check(loop.state == .running && loop.log.contains { $0.contains("waiting for the previous nextui") },
              "relaunch waits for the stopped nextui")
        _ = waitUntil(5) { if case .exited = loop.state { return true }; return false }
        check(loop.state == .exited(3), "new child's exit 3 -> .exited(3) despite the old one's poweroff, got \(loop.state)")
        check(runs(id) == 2, "ran twice, got \(runs(id))")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/overlap"), "the two nextuis never ran at once")
        check(Date().timeIntervalSince(t0) >= 0.5, "the new one started after the old one's 0.5 s exit")
        loop.removeInstance()
    }

    // 9. a tight tmp/next loop backs off
    do {
        let bt = "\(scratch)/bin-tight"
        makeFakeBinDir(bt, script: """
        #!/bin/sh
        R="$NXDESKTOP_ROOT"
        echo x >> "$R/runs"
        n=$(wc -l < "$R/runs" | tr -d ' ')
        if [ "$n" -le 7 ]; then printf 'cmd %s\\n' "$n" > "$R/tmp/next"; exit 0; fi
        exit 3
        """, realBuild: buildDir)
        let id = "t-9"
        // every run counts as quick, however slow the machine is right now
        let savedQuickRun = LaunchLoop.quickRun
        LaunchLoop.quickRun = 60
        defer { LaunchLoop.quickRun = savedQuickRun }
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        let t0 = Date()
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: bt))
        _ = waitUntil(15) { if case .exited = loop.state { return true }; return false }
        let dt = Date().timeIntervalSince(t0)
        check(loop.state == .exited(3) && runs(id) == 8, "tight loop ends: \(loop.state), runs \(runs(id))")
        let backoffs = loop.log.filter { $0.contains("backing off") }.count
        check(backoffs == 2, "backed off after quick runs 6 and 7, got \(backoffs)")
        check(dt >= 1.9, "the backoff delayed the relaunches (\(dt) s)")
        loop.removeInstance()
    }

    // 10. reap kills the nextui a crashed app left running (orphaned: parent = launchd),
    // and only a real, orphaned nextui: not a non-nextui pid, not a nextui that a live
    // app (here the test process) is still the parent of (a reused pid)
    do {
        let orphBin = "\(scratch)/orph/tg5040/nextui"
        let liveBin = "\(scratch)/orph/tg5050/nextui"
        try? fm.createDirectory(atPath: "\(scratch)/orph/tg5040", withIntermediateDirectories: true)
        try? fm.createDirectory(atPath: "\(scratch)/orph/tg5050", withIntermediateDirectories: true)
        // build/tests/sleeper (make app-test builds it): copies of /bin/sleep get killed
        try? fm.copyItem(atPath: "\(buildDir)/tests/sleeper", toPath: orphBin)
        try? fm.copyItem(atPath: "\(buildDir)/tests/sleeper", toPath: liveBin)
        // the orphan: started in the background by a shell that exits at once
        let sh = Process(), out = Pipe()
        sh.executableURL = URL(fileURLWithPath: "/bin/sh")
        sh.arguments = ["-c", "'\(orphBin)' 30 </dev/null >/dev/null 2>&1 & echo $!"]
        sh.standardOutput = out
        let decoy = Process(), live = Process()
        decoy.executableURL = URL(fileURLWithPath: "/bin/sleep"); decoy.arguments = ["30"]
        live.executableURL = URL(fileURLWithPath: liveBin); live.arguments = ["30"]
        do { try sh.run(); try decoy.run(); try live.run() } catch { check(false, "start orphan/decoy/live: \(error)") }
        sh.waitUntilExit()
        let orphan = pid_t(String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
            .trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0
        _ = waitUntil(2) { LaunchLoop.parentPid(orphan) == 1 }
        let alive: (pid_t) -> Bool = { kill($0, 0) == 0 }
        check(orphan > 0 && LaunchLoop.parentPid(orphan) == 1, "orphan \(orphan) reparented to launchd")
        check(LaunchLoop.parentPid(live.processIdentifier) == getpid(), "live nextui's parent is this process")
        check(LaunchLoop.isOurNextui(orphan) && LaunchLoop.isOurNextui(live.processIdentifier)
              && !LaunchLoop.isOurNextui(decoy.processIdentifier),
              "isOurNextui: .../tg5040/nextui and .../tg5050/nextui yes, /bin/sleep no")
        let stale = [("999998-1", orphan), ("999997-1", decoy.processIdentifier), ("999996-1", live.processIdentifier)]
        for (dir, pid) in stale {
            try? fm.createDirectory(atPath: "\(instRoot)/\(dir)/tmp", withIntermediateDirectories: true)
            try? "\(pid)\n".write(toFile: "\(instRoot)/\(dir)/nextui.pid", atomically: true, encoding: .utf8)
        }
        LaunchLoop.reapStaleInstances()
        check(waitUntil(3) { !alive(orphan) }, "orphaned nextui killed")
        check(decoy.isRunning, "a non-nextui pid in nextui.pid is left alone")
        check(live.isRunning, "a nextui whose parent is alive (reused pid) is left alone")
        check(stale.allSatisfy { !fm.fileExists(atPath: "\(instRoot)/\($0.0)") }, "all stale dirs removed")
        decoy.terminate()
        live.terminate()
        if alive(orphan) { kill(orphan, SIGKILL) }
    }

    // 11. the running instance records its nextui pid
    do {
        let loop = LaunchLoop(instanceID: "t-11")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: "\(scratch)/bin-hang"))
        let rec = (try? String(contentsOfFile: "\(loop.instanceDir)/nextui.pid", encoding: .utf8))?
            .trimmingCharacters(in: .whitespacesAndNewlines)
        check(rec == "\(loop.childPID)", "nextui.pid = child pid (\(rec ?? "nil") vs \(loop.childPID))")
        loop.stop()
        check(waitUntil(3) { !fm.fileExists(atPath: "\(loop.instanceDir)/nextui.pid") },
              "nextui.pid removed once the child has exited")
        loop.removeInstance()
    }

    // 12. Launch refuses folders Prepare did not set up (I2), under /tmp (M5) or on a card
    do {
        let script = URL(fileURLWithPath: sdcardScript(buildDir))
        let bare = "\(scratch)/bare"
        try? fm.createDirectory(atPath: bare, withIntermediateDirectories: true)
        let r1 = LaunchLoop.folderCheck(URL(fileURLWithPath: bare), sdcardScript: script)
        check(r1 != nil && r1!.preparable && r1!.reason.contains("Prepare SD card"),
              "folder without .nxdesktop refused (preparable): \(r1?.reason ?? "nil")")
        check(LaunchLoop.folderRefusal(URL(fileURLWithPath: sd), sdcardScript: script) == nil,
              "prepared folder allowed")
        // a really Prepare'd folder (sdcard.sh, no fonts) passes too
        let prep = "\(scratch)/prepared"
        let sh = Process()
        sh.executableURL = URL(fileURLWithPath: "/bin/bash")
        sh.arguments = [script.path, prep, "tg5040"]
        var env = ProcessInfo.processInfo.environment
        env["NXDESKTOP_SKIP_FONTS"] = "1"
        sh.environment = env
        sh.standardOutput = FileHandle.nullDevice
        sh.standardError = FileHandle.nullDevice
        do { try sh.run(); sh.waitUntilExit() } catch { check(false, "run sdcard.sh: \(error)") }
        check(sh.terminationStatus == 0, "sdcard.sh prepared \(prep)")
        check(LaunchLoop.folderRefusal(URL(fileURLWithPath: prep), sdcardScript: script) == nil,
              "sdcard.sh-prepared folder allowed")
        check(LaunchLoop.preparedPlatforms(URL(fileURLWithPath: prep)) == ["tg5040"], "marker records tg5040")
        let vol = LaunchLoop.folderCheck(URL(fileURLWithPath: "/Volumes/NXDS-NOCARD"), sdcardScript: script)
        check(vol != nil && !vol!.preparable && vol!.reason.contains("/Volumes"), "/Volumes path refused: \(vol?.reason ?? "nil")")
        let vroot = LaunchLoop.folderCheck(URL(fileURLWithPath: "/Volumes"), sdcardScript: script)
        check(vroot != nil && !vroot!.preparable, "/Volumes itself refused")
        // /tmp and /private/tmp (and a symlink into /tmp) would be remapped by the paths dylib
        let tmpSD = "/tmp/nxds-app-test-\(getpid())-sd"
        makePreparedFolder(tmpSD)
        let link = "\(scratch)/tmp-link"
        try? fm.createSymbolicLink(atPath: link, withDestinationPath: tmpSD)
        for p in [tmpSD, "/private\(tmpSD)", link, "/tmp/nxds-not-there/x", "/tmp"] {
            let r = LaunchLoop.folderCheck(URL(fileURLWithPath: p), sdcardScript: script)
            check(r != nil && !r!.preparable && r!.reason.contains("under /tmp"), "\(p) refused as /tmp: \(r?.reason ?? "nil")")
        }
        check(LaunchLoop.tmpResolved(NSTemporaryDirectory()) == nil, "$TMPDIR (\(NSTemporaryDirectory())) is not under /tmp")
        check(LaunchLoop.tmpResolved("/tmpfoo/x") == nil, "/tmpfoo is not /tmp")
        // through launch(): logged, nothing started
        let loop = LaunchLoop(instanceID: "t-12")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: bare), binDir: URL(fileURLWithPath: bin))
        check(loop.state == .stopped && loop.childPID == 0, "launch on an unprepared folder: not started, \(loop.state)")
        check(loop.log.contains { $0.hasPrefix("cannot launch:") && $0.contains("Prepare SD card") }, "refusal logged with the Prepare hint")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: tmpSD), binDir: URL(fileURLWithPath: bin))
        check(loop.state == .stopped && loop.log.contains { $0.contains("under /tmp") }, "launch on a /tmp folder refused")
        // relaunch re-checks: the folder lost its marker meanwhile
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: "\(scratch)/bin-hang"))
        check(loop.state == .running, "launch on the prepared folder runs")
        try? fm.moveItem(atPath: "\(sd)/.nxdesktop", toPath: "\(sd)/.nxdesktop.off")
        loop.relaunch()
        check(loop.state == .stopped && loop.childPID == 0, "relaunch after the marker went away: stopped, refused")
        try? fm.moveItem(atPath: "\(sd)/.nxdesktop.off", toPath: "\(sd)/.nxdesktop")
        loop.removeInstance()
        unlink(link)
        try? fm.removeItem(atPath: tmpSD)
    }

    // 13. platform warning (M4): logged, not blocking
    do {
        let only50 = "\(scratch)/sd-5050"
        makePreparedFolder(only50, platforms: ["tg5050"])
        let w = LaunchLoop.platformWarning(URL(fileURLWithPath: only50), device: .brick)
        check(w?.contains("prepared for tg5050, not tg5040") == true, "tg5050 folder on a Brick warns: \(w ?? "nil")")
        check(LaunchLoop.platformWarning(URL(fileURLWithPath: only50), device: .smartProS) == nil, "tg5050 folder on Smart Pro S: no warning")
        let mixed = LaunchLoop.platformWarning(URL(fileURLWithPath: sd), device: .brick)
        check(mixed?.contains("mixes") == true, "folder prepared for both warns about mixed files: \(mixed ?? "nil")")
        let legacy = "\(scratch)/sd-legacy"
        try? fm.createDirectory(atPath: legacy, withIntermediateDirectories: true)
        fm.createFile(atPath: "\(legacy)/.nxdesktop", contents: "nxdesktop tg5040\n".data(using: .utf8))
        check(LaunchLoop.preparedPlatforms(URL(fileURLWithPath: legacy)) == ["tg5040"], "older marker read")
        let loop = LaunchLoop(instanceID: "t-13")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: only50), binDir: URL(fileURLWithPath: "\(scratch)/bin-hang"))
        check(loop.state == .running, "platform mismatch does not block")
        check(loop.log.contains { $0.contains("warning: SD folder was prepared for tg5050") }, "platform mismatch logged")
        loop.stop()
        loop.removeInstance()
    }

    // 14. a tight reboot loop backs off too (M1)
    do {
        let br = "\(scratch)/bin-rebootloop"
        makeFakeBinDir(br, script: """
        #!/bin/sh
        R="$NXDESKTOP_ROOT"
        echo x >> "$R/runs"
        n=$(wc -l < "$R/runs" | tr -d ' ')
        if [ "$n" -le 7 ]; then touch "$R/tmp/reboot"; exit 0; fi
        exit 3
        """, realBuild: buildDir)
        let id = "t-14"
        // every run counts as quick, however slow the machine is right now
        let savedQuickRun = LaunchLoop.quickRun
        LaunchLoop.quickRun = 60
        defer { LaunchLoop.quickRun = savedQuickRun }
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        let t0 = Date()
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: br))
        _ = waitUntil(15) { if case .exited = loop.state { return true }; return false }
        let dt = Date().timeIntervalSince(t0)
        check(loop.state == .exited(3) && runs(id) == 8, "reboot loop ends: \(loop.state), runs \(runs(id))")
        let backoffs = loop.log.filter { $0.contains("backing off") }.count
        check(backoffs == 2, "reboot loop backed off after quick runs 6 and 7, got \(backoffs)")
        check(dt >= 1.9, "the backoff delayed the reboot relaunches (\(dt) s)")
        loop.removeInstance()
    }

    // 15. NXDESKTOP_BRIDGE_LOG passes through to nextui; other NXDESKTOP_* do not (M3);
    //     logTotal keeps counting past the log cap (M2)
    do {
        let be = "\(scratch)/bin-env"
        makeFakeBinDir(be, script: "#!/bin/sh\necho \"bridge=${NXDESKTOP_BRIDGE_LOG:-unset} other=${NXDESKTOP_OTHER:-unset}\"\nexit 0\n",
                       realBuild: buildDir)
        setenv("NXDESKTOP_BRIDGE_LOG", "1", 1)
        setenv("NXDESKTOP_OTHER", "x", 1)
        let loop = LaunchLoop(instanceID: "t-15")
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd), binDir: URL(fileURLWithPath: be))
        _ = waitUntil(5) { loop.state == .stopped && loop.log.contains { $0.hasPrefix("bridge=") } }
        check(loop.log.contains("bridge=1 other=unset"), "BRIDGE_LOG passed, other NXDESKTOP_* stripped: \(loop.log.filter { $0.hasPrefix("bridge=") })")
        unsetenv("NXDESKTOP_BRIDGE_LOG")
        unsetenv("NXDESKTOP_OTHER")
        let before = loop.logTotal
        for i in 0..<(LaunchLoop.maxLogLines + 10) { loop.note("filler \(i)") }
        check(loop.log.count == LaunchLoop.maxLogLines, "log capped at \(LaunchLoop.maxLogLines)")
        check(loop.logTotal == before + LaunchLoop.maxLogLines + 10, "logTotal keeps growing past the cap (\(loop.logTotal))")
        loop.removeInstance()
    }
}

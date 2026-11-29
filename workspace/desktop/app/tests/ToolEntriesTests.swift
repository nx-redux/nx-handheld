// The ToolTable entries for Image Viewer, Game Tracker, Emulator Settings, RetroAchievements,
// Xtras, Artwork Manager, Device Sync, Music Player and Media Player (Tools.swift),
// against what their launch.sh files do (skeleton/SYSTEM/<plat>/paks/Tools/<X>.pak).
import Foundation

private func writeFile(_ path: String, _ text: String) {
    try? FileManager.default.createDirectory(atPath: (path as NSString).deletingLastPathComponent,
                                             withIntermediateDirectories: true)
    FileManager.default.createFile(atPath: path, contents: text.data(using: .utf8))
}

private func pakCommand(_ pak: String) -> String { "'/tmp/nxdesktop/SDCARD/.system/paks/Tools/\(pak)/launch.sh'" }

@MainActor
func runToolEntriesTests(buildDir: String, scratch: String) {
    let fm = FileManager.default
    let sd = "\(scratch)/sd-tool-entries"
    try? fm.removeItem(atPath: sd)
    makePreparedFolder(sd)
    let sdURL = URL(fileURLWithPath: sd)
    let binURL = URL(fileURLWithPath: "/bin-dir")
    let S = ToolTable.sdcardPath

    // 1. Image Viewer: HOME = the SD card (launch.sh: HOME=/mnt/SDCARD), Images created in it
    if let t = ToolTable.resolve(nextCommand: pakCommand("Image Viewer.pak"), sdFolder: sdURL, device: .brick, binDir: binURL) {
        check(t.name == "imageviewer" && t.binary.path == "/bin-dir/tg5040/tools/imageviewer", "Image Viewer -> imageviewer: \(t.binary.path)")
        check(t.args.isEmpty, "imageviewer has no args")
        check(t.env["HOME"] == sdURL.standardizedFileURL.path, "imageviewer HOME = the SD folder: \(t.env["HOME"] ?? "nil")")
        check(t.mkdirs == [sdURL.standardizedFileURL.appendingPathComponent("Images")], "imageviewer creates <sd>/Images: \(t.mkdirs)")
        check(t.env["SDCARD_PATH"] == S, "imageviewer keeps the base env")
    } else { check(false, "Image Viewer resolves") }

    // 2. Game Tracker: plain ./gametime.elf (the cpufreq cap is device-only)
    if let t = ToolTable.resolve(nextCommand: pakCommand("Game Tracker.pak"), sdFolder: sdURL, device: .smartProS, binDir: binURL) {
        check(t.name == "gametime" && t.binary.path == "/bin-dir/tg5050/tools/gametime", "Game Tracker -> gametime: \(t.binary.path)")
        check(t.args.isEmpty && t.mkdirs.isEmpty, "gametime: no args, no folders")
    } else { check(false, "Game Tracker resolves") }

    // 2b. RetroAchievements, Xtras, Artwork Manager, Device Sync: plain `cd <pak>;
    // ./<tool>.elf &> $LOGS_PATH/<x>.txt` (cpufreq caps / cpu4 offline are device-only);
    // cwd = the pak dir (Xtras reads ./catalog from it), both platforms
    let plain: [(String, String)] = [("RetroAchievements.pak", "ratools"), ("Xtras.pak", "extras"),
                                     ("Artwork Manager.pak", "scraper"), ("Device Sync.pak", "sync")]
    for (pak, tool) in plain {
        let pakDir = sdURL.standardizedFileURL.appendingPathComponent(".system/paks/Tools/\(pak)")
        try? fm.createDirectory(at: pakDir, withIntermediateDirectories: true)
        for (device, plat) in [(DeviceProfile.brick, "tg5040"), (DeviceProfile.smartProS, "tg5050")] {
            if let t = ToolTable.resolve(nextCommand: pakCommand(pak), sdFolder: sdURL, device: device, binDir: binURL) {
                check(t.name == tool && t.binary.path == "/bin-dir/\(plat)/tools/\(tool)", "\(pak) -> \(tool) (\(plat)): \(t.binary.path)")
                check(t.args.isEmpty && t.mkdirs.isEmpty && !t.captureStdout && t.chain == nil, "\(tool): no args, folders or chain")
                check(t.cwd.path == pakDir.path, "\(tool) cwd = its pak dir: \(t.cwd.path)")
                check(t.env["SDCARD_PATH"] == S && t.env["HOME"] != nil, "\(tool) keeps the base env")
            } else { check(false, "\(pak) resolves (\(plat))") }
        }
    }

    // 2c. Music Player: `mkdir -p /mnt/SDCARD/Music; ./musicplayer.elf` (cpufreq cap and
    // tg5050 cpu4 offline are device-only); Music created in the SD folder, both platforms
    do {
        let pakDir = sdURL.standardizedFileURL.appendingPathComponent(".system/paks/Tools/Music Player.pak")
        try? fm.createDirectory(at: pakDir, withIntermediateDirectories: true)
        for (device, plat) in [(DeviceProfile.brick, "tg5040"), (DeviceProfile.smartProS, "tg5050")] {
            if let t = ToolTable.resolve(nextCommand: pakCommand("Music Player.pak"), sdFolder: sdURL, device: device, binDir: binURL) {
                check(t.name == "musicplayer" && t.binary.path == "/bin-dir/\(plat)/tools/musicplayer", "Music Player -> musicplayer (\(plat)): \(t.binary.path)")
                check(t.args.isEmpty && !t.captureStdout && t.chain == nil, "musicplayer: no args or chain")
                check(t.mkdirs == [sdURL.standardizedFileURL.appendingPathComponent("Music")], "musicplayer creates <sd>/Music: \(t.mkdirs)")
                check(t.cwd.path == pakDir.path, "musicplayer cwd = its pak dir: \(t.cwd.path)")
                check(t.env["SDCARD_PATH"] == S && t.env["HOME"] != nil, "musicplayer keeps the base env")
            } else { check(false, "Music Player.pak resolves (\(plat))") }
        }
    }

    // 2d. Media Player: `export HOME=/mnt/SDCARD; mkdir -p /mnt/SDCARD/Videos;
    // ./mediaplayer.elf` (cpufreq governor and SDL_NOMOUSE are device-only); both platforms
    do {
        let pakDir = sdURL.standardizedFileURL.appendingPathComponent(".system/paks/Tools/Media Player.pak")
        try? fm.createDirectory(at: pakDir, withIntermediateDirectories: true)
        for (device, plat) in [(DeviceProfile.brick, "tg5040"), (DeviceProfile.smartProS, "tg5050")] {
            if let t = ToolTable.resolve(nextCommand: pakCommand("Media Player.pak"), sdFolder: sdURL, device: device, binDir: binURL) {
                check(t.name == "mediaplayer" && t.binary.path == "/bin-dir/\(plat)/tools/mediaplayer", "Media Player -> mediaplayer (\(plat)): \(t.binary.path)")
                check(t.args.isEmpty && !t.captureStdout && t.chain == nil, "mediaplayer: no args or chain")
                check(t.env["HOME"] == sdURL.standardizedFileURL.path, "mediaplayer HOME = the SD folder: \(t.env["HOME"] ?? "nil")")
                check(t.mkdirs == [sdURL.standardizedFileURL.appendingPathComponent("Videos")], "mediaplayer creates <sd>/Videos: \(t.mkdirs)")
                check(t.cwd.path == pakDir.path, "mediaplayer cwd = its pak dir: \(t.cwd.path)")
                check(t.env["SDCARD_PATH"] == S, "mediaplayer keeps the base env")
            } else { check(false, "Media Player.pak resolves (\(plat))") }
        }
    }

    // 3. Emulator Settings: the --entry list, built the way its launch.sh scans the paks
    let emu = "\(sd)/Emus", sys = "\(sd)/.system/paks/Emus"
    // with no pak shipping options.sh / launch_options.sh: just --pick (options.elf
    // reports the usage error and exits before drawing; the device script exits 0)
    if let t = ToolTable.resolve(nextCommand: pakCommand("Emulator Settings.pak"), sdFolder: sdURL, device: .brick, binDir: binURL) {
        check(t.name == "emu-options" && t.binary.path == "/bin-dir/tg5040/tools/emu-options", "Emulator Settings -> emu-options")
        check(t.args == ["--pick"], "no paks: --pick only: \(t.args)")
        check(t.captureStdout && t.chain == .emuPicker, "the picker's stdout is captured, chain = picker")
    } else { check(false, "Emulator Settings resolves") }

    writeFile("\(emu)/GBA.pak/options.sh", "#!/bin/sh\n# NAME: GBA from SD\n# NAME: second\n")
    writeFile("\(emu)/Foo.pak/options.sh", "#!/bin/sh\n#NAME: not a name line\n")
    writeFile("\(emu)/Baz.pak/options.sh", "# NAME: Baz SD\n")
    writeFile("\(emu)/Bar.pak/launch_options.sh", "#!/bin/sh\n")
    writeFile("\(emu)/.Hidden.pak/options.sh", "# NAME: hidden\n")        // a glob * skips dot names
    writeFile("\(emu)/NotAPak/options.sh", "# NAME: not a pak\n")
    try? fm.createDirectory(atPath: "\(emu)/Empty.pak", withIntermediateDirectories: true)
    try? fm.createDirectory(atPath: "\(emu)/Dir.pak/options.sh", withIntermediateDirectories: true) // not a file
    writeFile("\(sys)/GBA.pak/options.sh", "# NAME: GBA system\n")         // SD GBA wins
    writeFile("\(sys)/MD.pak/options.sh", "# NAME: Mega Drive\n")
    writeFile("\(sys)/MD.pak/launch_options.sh", "# NAME: MD launch\n")    // has options.sh: skipped
    writeFile("\(sys)/Bar.pak/launch_options.sh", "# NAME: Bar system\n")  // SD Bar launch_options wins
    writeFile("\(sys)/Baz.pak/launch_options.sh", "# NAME: Baz system\n")  // SD Baz options.sh: skipped
    writeFile("\(sys)/PORTS.pak/launch_options.sh", "# NAME: Ports\n")
    writeFile("\(sys)/Plain.pak/options.sh", "#!/bin/sh\n")               // name falls back to the tag

    let want = ["--pick",
                "--entry", "Baz SD", "\(S)/Emus/Baz.pak/options.sh",
                "--entry", "Foo", "\(S)/Emus/Foo.pak/options.sh",
                "--entry", "GBA from SD", "\(S)/Emus/GBA.pak/options.sh",
                "--entry", "Mega Drive", "\(S)/.system/paks/Emus/MD.pak/options.sh",
                "--entry", "Plain", "\(S)/.system/paks/Emus/Plain.pak/options.sh",
                "--entry", "Bar (Launch Options)", "\(S)/Emus/Bar.pak/launch_options.sh",
                "--entry", "Ports (Launch Options)", "\(S)/.system/paks/Emus/PORTS.pak/launch_options.sh"]
    if let t = ToolTable.resolve(nextCommand: pakCommand("Emulator Settings.pak"), sdFolder: sdURL, device: .brick, binDir: binURL) {
        check(t.args == want, "Emulator Settings --entry list:\n got  \(t.args)\n want \(want)")
    } else { check(false, "Emulator Settings resolves with paks") }

    // 4. LaunchLoop: Image Viewer runs with HOME and finds <sd>/Images created
    do {
        let sd2 = "\(scratch)/sd-iv-loop"
        try? fm.removeItem(atPath: sd2)
        makePreparedFolder(sd2)
        try? fm.createDirectory(atPath: "\(sd2)/.system/paks/Tools/Image Viewer.pak", withIntermediateDirectories: true)
        let bin = "\(scratch)/bin-tool-iv"
        makeFakeBinDir(bin, script: fakeNextuiQueueing("'\(sd2)/.system/paks/Tools/Image Viewer.pak/launch.sh'"), realBuild: buildDir)
        makeFakeTool(bin, name: "imageviewer", body: "[ -d \"$HOME/Images\" ] && echo images-ok home=$HOME; exit 0")
        let id = "t-30"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sd2), binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(10) { runs(id) >= 2 && loop.state == .stopped }
        check(toolRuns(id) == 1 && runs(id) == 2, "imageviewer ran, nextui back: tool \(toolRuns(id)) nextui \(runs(id))")
        check(loop.log.contains { $0.contains("images-ok home=\(sd2)") || $0.contains("images-ok home=/private\(sd2)") },
              "imageviewer saw $HOME/Images: \(loop.log.filter { $0.contains("images") || $0.contains("tool ran") })")
        loop.removeInstance()
    }

    runEmuEditorTests(buildDir: buildDir, scratch: scratch)
}

private func copyFile(_ from: String, _ to: String) {
    try? FileManager.default.createDirectory(atPath: (to as NSString).deletingLastPathComponent, withIntermediateDirectories: true)
    try? FileManager.default.removeItem(atPath: to)
    do { try FileManager.default.copyItem(atPath: from, toPath: to) } catch { check(false, "copy \(from): \(error)") }
}

/// Emulator Settings past the picker: the chosen options.sh read as text (emuEditorPlan),
/// followUp's picker -> editor -> picker chain, and LaunchLoop running it.
@MainActor
func runEmuEditorTests(buildDir: String, scratch: String) {
    let fm = FileManager.default
    // workspace/desktop/build -> the repo root
    let repo = URL(fileURLWithPath: buildDir).deletingLastPathComponent().deletingLastPathComponent()
        .deletingLastPathComponent().path
    let skel = "\(repo)/skeleton/SYSTEM"
    let sd = "\(scratch)/sd-emu-editor"
    try? fm.removeItem(atPath: sd)
    makePreparedFolder(sd)
    let sdURL = URL(fileURLWithPath: sd)
    let S = ToolTable.sdcardPath
    let sys = "\(sd)/.system/paks/Emus"
    for (plat, pak) in [("tg5040", "GBA"), ("tg5040", "A2600"), ("tg5050", "PSP"), ("tg5040", "P8")] {
        copyFile("\(skel)/\(plat)/paks/Emus/\(pak).pak/options.sh", "\(sys)/\(pak).pak/options.sh")
    }
    let U = "\(S)/.userdata/tg5040", P = "\(S)/.system/paks/Emus"

    // 1. real options.sh files -> the exact editor argv (no device cfg variants present)
    func plan(_ pak: String, _ dev: DeviceProfile = .brick) -> ToolTable.EmuEditorPlan? {
        switch ToolTable.emuEditorPlan(optionsPath: "\(P)/\(pak).pak/options.sh", sdFolder: sdURL, device: dev) {
        case .success(let p): return p
        case .failure(let e): check(false, "\(pak) options.sh plan: \(e)"); return nil
        }
    }
    if let p = plan("GBA") {
        check(p.args == ["--json", "\(U)/GBA-gpsp/options.json", "--minarch-system", "\(S)/.system/system.cfg",
                         "--minarch-default", "\(P)/GBA.pak/default.cfg", "--minarch-dir", "\(U)/GBA-gpsp",
                         "--game", "Game Boy Advance (gpsp)"], "GBA editor argv: \(p.args)")
        check(p.configDirHost.path == "\(sd)/.userdata/tg5040/GBA-gpsp" && p.notes.isEmpty, "GBA config dir in the SD folder: \(p.configDirHost.path)")
        check(p.cacheHost.path == "\(sd)/.userdata/tg5040/GBA-gpsp/options.json", "GBA cache host path")
    }
    if let p = plan("A2600") {  // CORES_PATH="$(dirname "$0")" variant: same argv shape
        check(p.args == ["--json", "\(U)/A2600-stella2014/options.json", "--minarch-system", "\(S)/.system/system.cfg",
                         "--minarch-default", "\(P)/A2600.pak/default.cfg", "--minarch-dir", "\(U)/A2600-stella2014",
                         "--game", "Atari 2600 (stella2014)"], "A2600 editor argv: \(p.args)")
    }
    // P8: --game "$EMU_LABEL"; the pico8_runtime.sh-conditional override is not evaluated
    if let p = plan("P8") {
        check(p.args.suffix(4) == ["--minarch-dir", "\(U)/P8-fake08", "--game", "Pico-8 (fake08)"], "P8 editor argv: \(p.args)")
        check(p.notes.contains { $0.contains("conditional EMU_EXE") }, "P8 notes the conditional override: \(p.notes)")
    }
    // device variants: system-<DEVICE>.cfg / default-<DEVICE>.cfg when they exist (Smart Pro S, PSP)
    writeFile("\(sd)/.system/system-smartpros.cfg", "")
    writeFile("\(sys)/PSP.pak/default-smartpros.cfg", "")
    if let p = plan("PSP", .smartProS) {
        let U5 = "\(S)/.userdata/tg5050"
        check(p.args == ["--json", "\(U5)/PSP-ppsspp/options.json", "--minarch-system", "\(S)/.system/system-smartpros.cfg",
                         "--minarch-default", "\(P)/PSP.pak/default-smartpros.cfg", "--minarch-dir", "\(U5)/PSP-ppsspp",
                         "--game", "PlayStation Portable (PPSSPP)"], "PSP Smart Pro S editor argv: \(p.args)")
    }
    // not the known shape / outside the SD card -> failure
    writeFile("\(sys)/ODD.pak/options.sh", "#!/bin/sh\n# NAME: Odd\nexec ./odd.elf \"$@\"\n")
    if case .success = ToolTable.emuEditorPlan(optionsPath: "\(P)/ODD.pak/options.sh", sdFolder: sdURL, device: .brick) {
        check(false, "an unknown options.sh shape is refused")
    }
    if case .success = ToolTable.emuEditorPlan(optionsPath: "/etc/x.pak/options.sh", sdFolder: sdURL, device: .brick) {
        check(false, "an options.sh outside the SD card is refused")
    }
    if case .success = ToolTable.emuEditorPlan(optionsPath: "\(P)/../../../x.pak/options.sh", sdFolder: sdURL, device: .brick) {
        check(false, ".. in the options.sh path is refused")
    }

    // 2. followUp: picker -> editor (cache missing logged) -> picker; cancel ends it
    let picker = ToolLaunch(name: "emu-options", binary: URL(fileURLWithPath: "/b/emu-options"), args: ["--pick", "--entry", "x", "y"],
                            env: ["A": "1"], cwd: sdURL, captureStdout: true, chain: .emuPicker)
    let f1 = ToolTable.followUp(after: picker, stdout: "\(P)/GBA.pak/options.sh\n", status: 0, signaled: false, sdFolder: sdURL, device: .brick)
    if let ed = f1.next {
        check(ed.args.first == "--json" && ed.chain == .emuEditor(pickArgs: picker.args) && !ed.captureStdout
              && ed.env == picker.env && ed.mkdirs == [URL(fileURLWithPath: "\(sd)/.userdata/tg5040/GBA-gpsp")],
              "picker pick -> editor launch: \(ed)")
        check(f1.log.contains { $0.contains("options cache missing") }, "missing cache logged: \(f1.log)")
        let f2 = ToolTable.followUp(after: ed, stdout: "", status: 1, signaled: false, sdFolder: sdURL, device: .brick)
        check(f2.next == picker, "editor exit (any code) -> the same picker again")
    } else { check(false, "picker pick -> editor") }
    check(ToolTable.followUp(after: picker, stdout: "", status: 0, signaled: false, sdFolder: sdURL, device: .brick).next == nil,
          "empty pick ends the loop")
    check(ToolTable.followUp(after: picker, stdout: "\(P)/GBA.pak/options.sh", status: 1, signaled: false, sdFolder: sdURL, device: .brick).next == nil,
          "picker B (exit 1) ends the loop")
    let odd = ToolTable.followUp(after: picker, stdout: "\(P)/ODD.pak/options.sh", status: 0, signaled: false, sdFolder: sdURL, device: .brick)
    check(odd.next == picker && odd.log.contains { $0.contains("not a known options.sh shape") }, "unknown shape -> logged, picker again: \(odd.log)")
    writeFile("\(sd)/.userdata/tg5040/GBA-gpsp/options.json", "{}")
    let f3 = ToolTable.followUp(after: picker, stdout: "\(P)/GBA.pak/options.sh", status: 0, signaled: false, sdFolder: sdURL, device: .brick)
    check(!f3.log.contains { $0.contains("cache missing") }, "cache present: no missing note")

    // 3. LaunchLoop: nextui -> picker (unknown shape) -> picker (GBA) -> editor -> picker (B) -> nextui
    do {
        try? fm.createDirectory(atPath: "\(sd)/.system/paks/Tools/Emulator Settings.pak", withIntermediateDirectories: true)
        let bin = "\(scratch)/bin-tool-emu"
        makeFakeBinDir(bin, script: fakeNextuiQueueing("'\(S)/.system/paks/Tools/Emulator Settings.pak/launch.sh'"), realBuild: buildDir)
        // not makeFakeTool: its "tool ran" line would land in the captured stdout
        for plat in ["tg5040", "tg5050"] { makeExecutable("\(bin)/\(plat)/tools/emu-options", """
        #!/bin/sh
        echo x >> "$NXDESKTOP_ROOT/toolruns"
        case "$1" in
        --pick)
          echo x >> "$NXDESKTOP_ROOT/picks"; n=$(wc -l < "$NXDESKTOP_ROOT/picks" | tr -d ' ')
          echo "picker noise on stderr" >&2
          case "$n" in
          1) echo "\(P)/ODD.pak/options.sh"; exit 0 ;;
          2) echo "\(P)/GBA.pak/options.sh"; exit 0 ;;
          *) exit 1 ;;
          esac ;;
        *) echo "editor argv: $*" > "$NXDESKTOP_ROOT/editor"; echo "editor ran"; exit 0 ;;
        esac
        """) }
        let id = "t-31"
        try? fm.removeItem(atPath: "\(instRoot)/\(id)")
        let loop = LaunchLoop(instanceID: id)
        loop.launch(device: .brick, sdFolder: sdURL, binDir: URL(fileURLWithPath: bin))
        _ = waitUntil(15) { runs(id) >= 2 && loop.state == .stopped }
        let picks = (try? String(contentsOfFile: "\(instRoot)/\(id)/picks", encoding: .utf8))?.split(separator: "\n").count ?? 0
        let editor = (try? String(contentsOfFile: "\(instRoot)/\(id)/editor", encoding: .utf8)) ?? ""
        check(picks == 3 && toolRuns(id) == 4, "picker ran 3 times, editor once: picks \(picks) tool runs \(toolRuns(id))")
        check(editor.contains("editor argv: --json \(U)/GBA-gpsp/options.json --minarch-system \(S)/.system/system.cfg"
                              + " --minarch-default \(P)/GBA.pak/default.cfg --minarch-dir \(U)/GBA-gpsp --game Game Boy Advance (gpsp)"),
              "editor argv: \(editor)")
        check(runs(id) == 2 && loop.state == .stopped, "nextui back after the picker's B: runs \(runs(id)) \(loop.state)")
        check(loop.log.contains { $0.contains("stdout: \(P)/GBA.pak/options.sh") }, "the pick is logged")
        check(loop.log.contains { $0.contains("not a known options.sh shape") && $0.contains("back to the picker") }, "unknown shape logged")
        check(loop.log.contains { $0.contains("picker noise on stderr") } && loop.log.contains { $0.contains("editor ran") },
              "stderr and the editor's stdout still reach the log")
        check(!fm.fileExists(atPath: "\(instRoot)/\(id)/\(LaunchLoop.toolStdout)"), "the stdout capture file is removed")
        check(loop.log.filter { $0.hasPrefix("tool: emu-options") }.count == 4, "4 tool starts logged")
        loop.removeInstance()
    }
}

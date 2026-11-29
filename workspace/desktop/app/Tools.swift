// The tool table: which Tools/<X>.pak launches the app runs itself (desktop builds of
// the tools, build/<plat>/tools/<tool>), and how. Spec part 2 "Launching tools".
//
// nextui queues a pak as `'<SDCARD>/.system/paks/Tools/<X>.pak/launch.sh'` in /tmp/next
// (launcher.c queuePakLaunch: each word single-quoted, ' escaped as '\''), with SDCARD =
// /tmp/nxdesktop/SDCARD (the desktop SDCARD_PATH, mapped into the instance by the paths
// dylib). The pak's launch.sh is not run (SIP strips DYLD_* from /bin/sh, and it uses
// device paths); each entry reproduces what its launch.sh does that matters on the
// desktop: the binary, its argv, its env and its cwd (the pak dir in the SD folder).
// Only the system paks (.system/paks/Tools) are mapped: a pak of the same name in the
// user's Tools/<plat> folder is someone else's and stays "would launch".
import Foundation

struct ToolLaunch: Equatable, Sendable {
    /// The pak's tool name (build/<plat>/tools/<name>), for the log.
    let name: String
    let binary: URL
    let args: [String]
    /// Added to the instance's base env (DYLD/NXDESKTOP/SDL vars come from LaunchLoop).
    let env: [String: String]
    let cwd: URL
    /// Folders the tool expects in the SD folder (launch.sh's mkdir -p), created by
    /// LaunchLoop before the tool starts.
    var mkdirs: [URL] = []
    /// The tool's stdout goes to a file instead of the log (LaunchLoop hands it to
    /// ToolTable.followUp, then logs it): the picker's answer channel.
    var captureStdout = false
    /// What runs after this tool, as its launch.sh's loop would (ToolTable.followUp).
    var chain: ToolChain? = nil
}

/// The steps of a launch.sh loop the app plays itself.
enum ToolChain: Equatable, Sendable {
    /// Emulator Settings' `options.elf --pick ...` (args = the picker argv)
    case emuPicker
    /// the chosen pak's options.sh editor; back to the picker (pickArgs) when it exits
    case emuEditor(pickArgs: [String])
}

struct ToolTableError: Error, Equatable, CustomStringConvertible {
    let description: String
    init(_ d: String) { description = d }
}

enum ToolTable {
    /// What a pak's launch.sh needs from the desktop: the tool binary's name and, from
    /// the context, its argv and extra env.
    struct Entry: Sendable {
        let tool: String
        let args: @Sendable (Context) -> [String]
        let env: @Sendable (Context) -> [String: String]
        /// SD-folder-relative folders to create before the tool runs.
        let folders: [String]
        let captureStdout: Bool
        let chain: ToolChain?
        init(_ tool: String, args: @escaping @Sendable (Context) -> [String] = { _ in [] },
             env: @escaping @Sendable (Context) -> [String: String] = { _ in [:] }, folders: [String] = [],
             captureStdout: Bool = false, chain: ToolChain? = nil) {
            self.tool = tool; self.args = args; self.env = env; self.folders = folders
            self.captureStdout = captureStdout; self.chain = chain
        }
    }

    struct Context: Sendable {
        let sdFolder: URL
        let device: DeviceProfile
        /// The pak dir in the SD folder (<sd>/.system/paks/Tools/<X>.pak).
        let pakDir: URL
        /// The words of the queued command after launch.sh, unmapped.
        let extraArgs: [String]
    }

    /// The SDCARD_PATH the desktop tools are built with (platform/<plat>/platform.h).
    static let sdcardPath = "/tmp/nxdesktop/SDCARD"

    /// Pak folder name -> entry. Each launch.sh: skeleton/SYSTEM/<plat>/paks/Tools/<X>.pak.
    static let entries: [String: Entry] = [
        // cd <pak>; ./settings.elf &> $LOGS_PATH/settings.txt (output goes to the log pane)
        "Settings.pak": Entry("settings"),
        // HOME=/mnt/SDCARD; mkdir -p /mnt/SDCARD/Images; ./imageviewer.elf (it browses
        // SDCARD_PATH/Images, mapped into the SD folder)
        "Image Viewer.pak": Entry("imageviewer", env: { ["HOME": $0.sdFolder.path] }, folders: ["Images"]),
        // ./gametime.elf (the launch.sh cpufreq cap is device-only)
        "Game Tracker.pak": Entry("gametime"),
        // options.elf --pick --entry NAME PATH ... (the launch.sh scan, emuSettingsArgs). On the
        // device the chosen options.sh then runs (minarch --dump-options + the editor); it is
        // a shell script, so on the desktop the pick ends the tool (printed to the log).
        // the device's loop: `while CHOSEN="$(options.elf --pick "$@")" && [ -n "$CHOSEN" ];
        // do "$CHOSEN"; done`. The chosen options.sh is not run (a shell script): its
        // editor call is derived from its text (emuEditorPlan) and run, then the picker
        // again (followUp).
        "Emulator Settings.pak": Entry("emu-options", args: { emuSettingsArgs(sdFolder: $0.sdFolder) },
                                       captureStdout: true, chain: .emuPicker),
        // These four are `cd <pak>; ./<tool>.elf &> $LOGS_PATH/<x>.txt` after a device-only
        // cpufreq cap (and, on tg5050, cpu4 offline). Their output goes to the log pane.
        // Network: curl/wget through desktop_shell; the desktop reports Wi-Fi connected.
        // ./ratools.elf (RetroAchievements: login, sync, library, prefetch)
        "RetroAchievements.pak": Entry("ratools"),
        // ./extras.elf: reads ./catalog (cwd = the pak dir); its install/uninstall scripts
        // are skipped by desktop_shell (logged), the GitHub latest-release checks run
        "Xtras.pak": Entry("extras"),
        // ./scraper.elf (Artwork Manager; ScreenScraper through curl)
        "Artwork Manager.pak": Entry("scraper"),
        // ./sync.elf (Device Sync: UDP discovery on the LAN; its rsync runs are skipped)
        "Device Sync.pak": Entry("sync"),
        // mkdir -p /mnt/SDCARD/Music; ./musicplayer.elf (after a device-only cpufreq cap,
        // and on tg5050 cpu4 offline). UI only: its playback owner (musicplayerd.elf, its
        // own process on the device) runs on a thread inside this binary with SDL's dummy
        // audio driver (platform/stubs/desktop_music.c), so nothing is heard; the owner
        // stops when the tool exits
        "Music Player.pak": Entry("musicplayer", folders: ["Music"]),
        // export HOME=/mnt/SDCARD; mkdir -p /mnt/SDCARD/Videos; ./mediaplayer.elf (after a
        // device-only cpufreq governor; SDL_NOMOUSE is moot). UI only: ffplay (the device's
        // player process) is not run; platform/stubs/desktop_ffplay.c shows its OSD and
        // controls over a placeholder picture with a real-time clock, nothing decoded or heard
        "Media Player.pak": Entry("mediaplayer", env: { ["HOME": $0.sdFolder.path] }, folders: ["Videos"]),
    ]

    /// Emulator Settings.pak/launch.sh's picker argv: `--pick` then `--entry NAME PATH` for
    /// each emulator pak shipping options.sh, then each shipping only launch_options.sh
    /// (NAME + " (Launch Options)"), SD card Emus/ paks first, then the system paks
    /// (.system/paks/Emus) whose tag the SD card does not override. NAME is the script's
    /// first "# NAME: " line, else the pak tag. Paths are the device form (SDCARD_PATH),
    /// which the paths dylib maps into the SD folder.
    static func emuSettingsArgs(sdFolder: URL) -> [String] {
        let sdEmus = sdFolder.appendingPathComponent("Emus").path
        let sysEmus = sdFolder.appendingPathComponent(".system/paks/Emus").path
        let sdForm = "\(sdcardPath)/Emus", sysForm = "\(sdcardPath)/.system/paks/Emus"
        let fm = FileManager.default
        func isFile(_ p: String) -> Bool {
            var d: ObjCBool = false
            return fm.fileExists(atPath: p, isDirectory: &d) && !d.boolValue
        }
        // "$dir"/*.pak/<file>: glob order, dot names not matched
        func tags(_ dir: String, _ file: String) -> [String] {
            let names = (try? fm.contentsOfDirectory(atPath: dir)) ?? []
            return names.filter { $0.hasSuffix(".pak") && !$0.hasPrefix(".") && isFile("\(dir)/\($0)/\(file)") }
                .sorted { $0.utf8.lexicographicallyPrecedes($1.utf8) }
                .map { String($0.dropLast(4)) }
        }
        // sed -n 's/^# NAME: //p' | head -1, else the tag
        func name(_ path: String, _ tag: String) -> String {
            let text = (try? String(contentsOfFile: path, encoding: .utf8)) ?? ""
            for line in text.split(separator: "\n", omittingEmptySubsequences: false) where line.hasPrefix("# NAME: ") {
                let n = String(line.dropFirst("# NAME: ".count))
                if !n.isEmpty { return n }
                break
            }
            return tag
        }
        var args = ["--pick"]
        func add(_ name: String, _ path: String) { args += ["--entry", name, path] }
        for tag in tags(sdEmus, "options.sh") {
            add(name("\(sdEmus)/\(tag).pak/options.sh", tag), "\(sdForm)/\(tag).pak/options.sh")
        }
        for tag in tags(sysEmus, "options.sh") where !isFile("\(sdEmus)/\(tag).pak/options.sh") {
            add(name("\(sysEmus)/\(tag).pak/options.sh", tag), "\(sysForm)/\(tag).pak/options.sh")
        }
        for tag in tags(sdEmus, "launch_options.sh") where !isFile("\(sdEmus)/\(tag).pak/options.sh") {
            add(name("\(sdEmus)/\(tag).pak/launch_options.sh", tag) + " (Launch Options)", "\(sdForm)/\(tag).pak/launch_options.sh")
        }
        for tag in tags(sysEmus, "launch_options.sh") where !isFile("\(sysEmus)/\(tag).pak/options.sh")
            && !isFile("\(sdEmus)/\(tag).pak/launch_options.sh") && !isFile("\(sdEmus)/\(tag).pak/options.sh") {
            add(name("\(sysEmus)/\(tag).pak/launch_options.sh", tag) + " (Launch Options)", "\(sysForm)/\(tag).pak/launch_options.sh")
        }
        return args
    }

    /// System tool paks with no desktop build (prebuilt third-party binaries, no source).
    static let noDesktopBuild: Set<String> = ["Files.pak"]

    /// The pak folder name ("Settings.pak") when `nextCommand` launches a system tool pak
    /// (<SDCARD or the SD folder>/.system/paks/Tools/<X>.pak/launch.sh), else nil.
    static func toolPak(nextCommand: String, sdFolder: URL) -> String? {
        guard let words = shellWords(nextCommand), let first = words.first else { return nil }
        let roots = [sdcardPath, sdFolder.standardizedFileURL.path, sdFolder.resolvingSymlinksInPath().path]
        for root in roots where !root.isEmpty {
            let prefix = root + "/.system/paks/Tools/"
            guard first.hasPrefix(prefix), first.hasSuffix("/launch.sh") else { continue }
            let pak = String(first.dropFirst(prefix.count).dropLast("/launch.sh".count))
            guard pak.hasSuffix(".pak"), pak.count > 4, !pak.contains("/"), pak != ".pak" else { return nil }
            return pak
        }
        return nil
    }

    /// The tool to run for `nextCommand`, or nil when the table does not know it (not a
    /// system tool pak, a pak with no desktop build, or an emulator/ROM launch).
    /// binDir holds <platform>/tools/<tool> (the bundle's Resources or the build dir).
    static func resolve(nextCommand: String, sdFolder: URL, device: DeviceProfile, binDir: URL) -> ToolLaunch? {
        guard let pak = toolPak(nextCommand: nextCommand, sdFolder: sdFolder), let entry = entries[pak],
              let words = shellWords(nextCommand) else { return nil }
        let sd = sdFolder.standardizedFileURL
        let pakDir = sd.appendingPathComponent(".system/paks/Tools/\(pak)")
        let ctx = Context(sdFolder: sd, device: device, pakDir: pakDir, extraArgs: Array(words.dropFirst()))
        var env = baseEnv(device: device)
        env.merge(entry.env(ctx)) { _, new in new }
        var isDir: ObjCBool = false
        let cwd = FileManager.default.fileExists(atPath: pakDir.path, isDirectory: &isDir) && isDir.boolValue ? pakDir : sd
        return ToolLaunch(name: entry.tool,
                          binary: binDir.appendingPathComponent("\(device.platform)/tools/\(entry.tool)"),
                          args: entry.args(ctx), env: env, cwd: cwd,
                          mkdirs: entry.folders.map { sd.appendingPathComponent($0) },
                          captureStdout: entry.captureStdout, chain: entry.chain)
    }

    // MARK: - launch.sh loops (Emulator Settings)

    /// What runs after `t` exits (its `chain`), given its captured stdout and exit, plus
    /// lines for the log. nil = the loop is over: back to nextui.
    static func followUp(after t: ToolLaunch, stdout: String, status: Int32, signaled: Bool,
                         sdFolder: URL, device: DeviceProfile) -> (next: ToolLaunch?, log: [String]) {
        switch t.chain {
        case nil:
            return (nil, [])
        case .emuPicker:
            // `CHOSEN="$(options.elf --pick ...)" && [ -n "$CHOSEN" ]`: a failed or empty pick ends it
            let chosen = stdout.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !signaled, status == 0, !chosen.isEmpty else { return (nil, []) }
            switch emuEditorPlan(optionsPath: chosen, sdFolder: sdFolder, device: device) {
            case .failure(let why):
                return (t, ["emu-options: \(chosen): \(why): back to the picker"])
            case .success(let plan):
                var log = plan.notes
                if !FileManager.default.fileExists(atPath: plan.cacheHost.path) {
                    log.append("emu-options: options cache missing — run the emulator once on the device or import a card (\(plan.cache))")
                }
                var next = ToolLaunch(name: t.name, binary: t.binary, args: plan.args, env: t.env, cwd: t.cwd,
                                      mkdirs: [plan.configDirHost])
                next.chain = .emuEditor(pickArgs: t.args)
                return (next, log)
            }
        case .emuEditor(let pickArgs):
            // `do "$CHOSEN"; done`: whatever the editor's exit, the picker comes back
            var picker = ToolLaunch(name: t.name, binary: t.binary, args: pickArgs, env: t.env, cwd: t.cwd)
            picker.captureStdout = true
            picker.chain = .emuPicker
            return (picker, [])
        }
    }

    struct EmuEditorPlan: Equatable {
        /// options.elf's argv (the script's no-argument branch), device-form paths
        let args: [String]
        /// CACHE, device form, and where it is in the SD folder
        let cache: String
        let cacheHost: URL
        /// CONFIG_DIR in the SD folder (the script's mkdir -p)
        let configDirHost: URL
        /// what the desktop could not evaluate (logged)
        let notes: [String]
    }

    /// A device-form (SDCARD_PATH) or SD-folder path -> the SD-folder path; nil outside both.
    static func hostPath(_ p: String, sdFolder: URL) -> URL? {
        let sd = sdFolder.standardizedFileURL.path
        for root in [sdcardPath, sd] where p.hasPrefix(root + "/") {
            let rest = String(p.dropFirst(root.count + 1))
            guard !rest.split(separator: "/").contains(where: { $0 == ".." || $0 == "." }) else { return nil }
            return URL(fileURLWithPath: sd).appendingPathComponent(rest)
        }
        return nil
    }

    /// The lines every shipped Emus/<X>.pak/options.sh has (skeleton/SYSTEM/<plat>/paks/Emus):
    /// the script's variable logic, which emuEditorPlan reproduces. A script without all of
    /// them is not one the desktop knows how to read.
    static let emuOptionsShape = [
        #"PAK_DIR="$(dirname "$0")""#,
        #"EMU_TAG="$(basename "$PAK_DIR" .pak)""#,
        #"CORE="$CORES_PATH/${EMU_EXE}_libretro.so""#,
        #"CORE_BASE="$(basename "$CORE")""#,
        #"CORE_NAME="${CORE_BASE%_*}""#,
        #"CONFIG_DIR="$USERDATA_PATH/$EMU_TAG-$CORE_NAME""#,
        #"CACHE="$CONFIG_DIR/options.json""#,
        #"mkdir -p "$CONFIG_DIR""#,
        #"SYS_CFG="$SYSTEM_PATH/system.cfg""#,
        #"[ -n "${DEVICE:-}" ] && [ -f "$SYSTEM_PATH/system-$DEVICE.cfg" ] && SYS_CFG="$SYSTEM_PATH/system-$DEVICE.cfg""#,
        #"DEF_CFG="$PAK_DIR/default.cfg""#,
        #"[ -n "${DEVICE:-}" ] && [ -f "$PAK_DIR/default-$DEVICE.cfg" ] && DEF_CFG="$PAK_DIR/default-$DEVICE.cfg""#,
        #"options.elf --json "$CACHE" \"#,
        #"--minarch-system "$SYS_CFG" --minarch-default "$DEF_CFG" \"#,
        #"--minarch-dir "$CONFIG_DIR" \"#,
    ]

    /// What the chosen options.sh (run with no argument: the console-wide config) would run
    /// after its schema dump: `options.elf --json CACHE --minarch-system SYS_CFG
    /// --minarch-default DEF_CFG --minarch-dir CONFIG_DIR --game NAME`, its variables
    /// worked out from the script's text the way sh would. The dump itself (minarch.elf
    /// --dump-options) is skipped: there is no host minarch.
    static func emuEditorPlan(optionsPath: String, sdFolder: URL, device: DeviceProfile) -> Result<EmuEditorPlan, ToolTableError> {
        guard optionsPath.hasSuffix("/options.sh"), let host = hostPath(optionsPath, sdFolder: sdFolder) else {
            return .failure(.init("not an options.sh in the SD card"))
        }
        guard let text = try? String(contentsOf: host, encoding: .utf8) else { return .failure(.init("cannot read it")) }
        let lines = text.split(separator: "\n", omittingEmptySubsequences: false)
            .map { $0.trimmingCharacters(in: .whitespaces) }
        for want in emuOptionsShape where !lines.contains(want) {
            return .failure(.init("not a known options.sh shape (no line: \(want))"))
        }
        // VAR=word / VAR="literal" at the start of a line (unconditional; the last one is
        // what sh leaves). nil when it is not a plain literal (expansions, quoting, ...).
        func literal(_ name: String) -> String? {
            guard let l = lines.last(where: { $0.hasPrefix(name + "=") }) else { return nil }
            var v = String(l.dropFirst(name.count + 1))
            let quoted = v.count >= 2 && v.hasPrefix("\"") && v.hasSuffix("\"")
            if quoted { v = String(v.dropFirst().dropLast()) }
            let bad: Set<Character> = quoted ? ["$", "`", "\"", "\\"]
                : ["$", "`", "\"", "\\", "'", " ", "\t", ";", "&", "|", "<", ">", "(", ")", "#"]
            guard !v.isEmpty, !v.contains(where: { bad.contains($0) }) else { return nil }
            return v
        }
        guard let exe = literal("EMU_EXE"), exe.allSatisfy({ $0.isLetter || $0.isNumber || "_.+-".contains($0) }) else {
            return .failure(.init("no plain EMU_EXE= line"))
        }
        var notes: [String] = []
        if lines.contains(where: { $0.contains("&& EMU_EXE=") }) {
            notes.append("emu-options: \(optionsPath): conditional EMU_EXE override not evaluated on the desktop (keeps \(exe))")
        }
        // the no-argument branch: the script's last --game "..."
        guard let gameLine = lines.last(where: { $0.hasPrefix("--game \"") }) else { return .failure(.init("no --game line")) }
        let afterQuote = gameLine.dropFirst("--game \"".count)
        guard let close = afterQuote.firstIndex(of: "\"") else { return .failure(.init("unterminated --game")) }
        var game = String(afterQuote[..<close])
        if game.hasPrefix("$") {
            let v = game.dropFirst().trimmingCharacters(in: CharacterSet(charactersIn: "{}"))
            guard v.allSatisfy({ $0.isLetter || $0.isNumber || $0 == "_" }), let val = literal(v) else {
                return .failure(.init("--game \(game) is not a plain variable"))
            }
            game = val
        }
        guard !game.isEmpty, !game.contains("$"), !game.contains("`") else { return .failure(.init("--game \(game) is not plain")) }

        let env = baseEnv(device: device)
        let pakDir = (optionsPath as NSString).deletingLastPathComponent
        var tag = (pakDir as NSString).lastPathComponent
        if tag.hasSuffix(".pak") && tag != ".pak" { tag = String(tag.dropLast(4)) }  // basename "$PAK_DIR" .pak
        let coreBase = "\(exe)_libretro.so"                                          // basename "$CORE"
        let coreName = coreBase.lastIndex(of: "_").map { String(coreBase[..<$0]) } ?? coreBase  // ${CORE_BASE%_*}
        let configDir = "\(env["USERDATA_PATH"]!)/\(tag)-\(coreName)"
        let cache = "\(configDir)/options.json"
        let systemPath = env["SYSTEM_PATH"]!, dev = env["DEVICE"] ?? ""
        func isFile(_ p: String) -> Bool {
            guard let h = hostPath(p, sdFolder: sdFolder) else { return false }
            var d: ObjCBool = false
            return FileManager.default.fileExists(atPath: h.path, isDirectory: &d) && !d.boolValue
        }
        var sysCfg = "\(systemPath)/system.cfg"
        if !dev.isEmpty && isFile("\(systemPath)/system-\(dev).cfg") { sysCfg = "\(systemPath)/system-\(dev).cfg" }
        var defCfg = "\(pakDir)/default.cfg"
        if !dev.isEmpty && isFile("\(pakDir)/default-\(dev).cfg") { defCfg = "\(pakDir)/default-\(dev).cfg" }
        guard let cacheHost = hostPath(cache, sdFolder: sdFolder), let configHost = hostPath(configDir, sdFolder: sdFolder) else {
            return .failure(.init("config dir outside the SD card"))
        }
        return .success(EmuEditorPlan(
            args: ["--json", cache, "--minarch-system", sysCfg, "--minarch-default", defCfg,
                   "--minarch-dir", configDir, "--game", game],
            cache: cache, cacheHost: cacheHost, configDirHost: configHost, notes: notes))
    }

    /// What MinUI.pak/launch.sh exports for every pak, with SDCARD_PATH = the desktop's
    /// (the paths dylib maps it into the instance). DEVICE and TRIMUI_MODEL as the
    /// device's launch.sh derives them from the stock MainUI.
    static func baseEnv(device: DeviceProfile) -> [String: String] {
        let sd = sdcardPath, plat = device.platform
        let userdata = "\(sd)/.userdata/\(plat)", shared = "\(sd)/.userdata/shared"
        return [
            "PLATFORM": plat,
            "SDCARD_PATH": sd,
            "BIOS_PATH": "\(sd)/Bios",
            "ROMS_PATH": "\(sd)/Roms",
            "SAVES_PATH": "\(sd)/Saves",
            "CHEATS_PATH": "\(sd)/Cheats",
            "SYSTEM_PATH": "\(sd)/.system",
            "CORES_PATH": "\(sd)/.system/cores",
            "USERDATA_PATH": userdata,
            "SHARED_USERDATA_PATH": shared,
            "LOGS_PATH": "\(userdata)/logs",
            "DATETIME_PATH": "\(shared)/datetime.txt",
            "SHARED_SYSTEM_PATH": "\(sd)/.system/shared",
            "HOME": userdata,
            "IS_NEXT": "yes",
            "DEVICE": device.id,
            "TRIMUI_MODEL": trimuiModel(device),
        ]
    }

    static func trimuiModel(_ device: DeviceProfile) -> String {
        switch device.id {
        case "brick": return "Trimui Brick"
        case "brickpro": return "Trimui Brick Pro"
        case "smartpros": return "Trimui Smart Pro S"
        default: return "Trimui \(device.name)"
        }
    }

    /// Splits a /tmp/next command the way sh would for what nextui writes: words split by
    /// blanks, '...' literal, \x outside quotes = x. nil for anything else (unbalanced
    /// quotes, or a $ ` ; | & < > ( ) * ? outside quotes: not a plain argument list).
    static func shellWords(_ s: String) -> [String]? {
        var words: [String] = []
        var cur = "", inWord = false, inQuote = false, escape = false
        for ch in s.trimmingCharacters(in: .whitespacesAndNewlines) {
            if escape { cur.append(ch); escape = false; inWord = true; continue }
            if inQuote {
                if ch == "'" { inQuote = false } else { cur.append(ch) }
                continue
            }
            switch ch {
            case "'": inQuote = true; inWord = true
            case "\\": escape = true
            case " ", "\t":
                if inWord { words.append(cur); cur = ""; inWord = false }
            case "$", "`", ";", "|", "&", "<", ">", "(", ")", "*", "?", "\n", "\"":
                return nil
            default: cur.append(ch); inWord = true
            }
        }
        if inQuote || escape { return nil }
        if inWord { words.append(cur) }
        return words.isEmpty ? nil : words
    }
}

# Dev TODO

Work that is **planned but not built** — decided on, scoped, and worth doing, with no code
written yet. Each entry records enough context (why, where, known constraints) that a later
session can start implementing without re-deriving the design.

Delete an entry when it lands — this file is a to-do list, not a changelog.

---

## DC pre-launch options: no launch transition into the editor (cosmetic)

Opening "Emulator Options" from the game-list context menu doesn't play the
usual into-game transition. `gameactions.c`'s `GameActions_emuOptions` (→
`openScript`, the pre-launch editor launch) doesn't set nextui's `startgame` flag,
so the screen-blank-out at `nextui.c:577-580` is skipped and the game list stays visible until the editor
draws over it. Cosmetic only — decide on-device how it actually looks before
choosing whether it's worth setting the flag (which would blank the screen on
the way in, matching a normal launch).

- [ ] On device, watch the transition into the editor from the context menu and
      decide whether to set `startgame` in `GameActions_emuOptions`.

---

## Convert libretro cheats to DraStic (DS) format for the standalone emulator

Scope is **DS only** — see the N64/DC note at the bottom.

**Why this is needed.** The Cheat Database already downloads libretro's `cheats.zip`
and drops per-system `.cht` files flat into `Cheats/<TAG>/`. For libretro cores,
minarch reads that format directly. But one mapped tag (`NDS`) is served by a
**standalone** emulator, not a libretro core, and DraStic (DS) cannot
read libretro's `.cht` wrapper — so the DS files we deliver today are inert. This
entry adds the format conversion so DraStic actually sees them.

**The DS plumbing already exists.** `skeleton/SYSTEM/{tg5040,tg5050}/paks/Emus/NDS.pak/launch.sh`
bind-mounts `$SDCARD_PATH/Cheats/NDS` into DraStic's own `cheats/` dir, and
`.../NDS.pak/devices/*/config/drastic.cfg` ships `enable_cheats = 1`. The cheat DB
already populates `Cheats/NDS` from the libretro folder "Nintendo - Nintendo DS"
(map in `workspace/all/cheatdb/cheatdb_data.c:20`). The **only** gap is file format.

**The conversion is mechanical — same Action Replay codes, different wrapper:**

- libretro side (one INI-ish file per game, many cheats):
  ```
  cheats = N
  cheat0_desc = "Anti-Piracy Bypass Code"
  cheat0_code = "0204E334+E3A00000+0204E338+E12FFF1E"
  cheat0_enable = false
  ```
  Inside `cheatN_code`, individual 8-hex-digit words are joined by `+`
  (verified against a real libretro NDS file — see Sources).
- DraStic side (`<ROM name>.cht`, one file per game):
  ```
  [Anti-Piracy Bypass Code]
  0204E334 E3A00000
  0204E338 E12FFF1E
  ```

- Transform per cheat: strip quotes off `desc`/`code`; split `code` on `+`; flatten
  to a list of 8-hex-digit words (be robust: also split on whitespace, so a token
  that already reads `AAAAAAAA VVVVVVVV` still works); regroup two words per line as
  `WORD1 WORD2`. Emit the header `[desc]`, appending a trailing `+` **only** when
  `cheatN_enable = true` (the `+` = "active by default" in DraStic; the libretro DB
  mostly ships `enable = false`, so cheats land **off** and the user toggles them in
  DraStic's "Configure Cheats" menu). Pass codes through verbatim otherwise.

**The one real caveat — filename keying (matters, discussed with the user).** DraStic
matches a cheat file to a game by **exact filename** minus extension
(`Mario Kart DS (USA).nds` ↔ `Mario Kart DS (USA).cht`), no fuzzy logic of its own,
and the DB ships files under **No-Intro** names. Consequences:
- NX Redux's in-launcher **"Rename Rom" is alias-only** (writes `map.txt`, never
  touches the file on disk; DraStic never reads `map.txt`) — so that kind of rename
  does **not** break matching. This is fine.
- A **physically renamed file** (e.g. renamed over USB to `Mario Kart DS.nds`) will
  **not** find cheats under v1, because the DB only has `Mario Kart DS (USA).cht`.
- Most DS sets are No-Intro-named, so the v1 match rate is high in practice.

### v1 — extract-time, in-place (recommended first)

Simple, host-testable, covers the common (No-Intro-named) case. Breaks only on
physically-renamed files.

- [ ] Add a **pure** converter to `workspace/all/cheatdb/cheatdb_data.c`
      (e.g. `Cheatdb_convertNdsCheat(const char *libretro_text, char *out, size_t cap)`
      or a file-to-file variant), mirroring the existing pure data layer.
- [ ] Host test it in `scripts/tests/test-cheatdb-data.sh` (feed a known libretro
      block, assert exact DraStic output incl. the `+`-header enable mapping and
      word-pairing).
- [ ] In the download/extract loop (`workspace/all/cheatdb/cheatdb.c` `do_download`,
      which calls `Cheatdb_extractFolder` + `Cheatdb_appendManifest` per system),
      **special-case the `NDS` tag**: after extracting, rewrite each `.cht` in
      `Cheats/NDS` from libretro to DraStic format.
- [ ] Make the rewrite **exFAT-safe**: drive the filename list from the **archive
      index** (the same source `Cheatdb_appendManifest` uses — `7zzs l` / `unzip -l`),
      never a live `readdir` of the just-written dir. Opening each known path to
      read+rewrite is fine; *listing* the fresh dir risks stale entries on exFAT.
- [ ] Leave every other tag byte-for-byte unchanged (minarch's libretro path must not
      change). Nothing but DraStic reads `Cheats/NDS`, so converting in place is safe.
- [ ] Idempotent: "Check for updates" re-extracts and re-converts — converting an
      already-libretro file each time is fine; guard against double-converting an
      already-DraStic file if the loop could ever re-see one.

### v2 — launch-time, fuzzy-matched (only if physical renames matter)

Survives any rename. More moving parts; layer on later if v1's match rate proves
insufficient.

- [ ] Keep the libretro NDS **source** files in a staging dir (NOT `Cheats/NDS`,
      which DraStic reads and can't parse as libretro).
- [ ] At DS launch (`NDS.pak/launch.sh`), for the exact ROM being launched, pick the
      best-matching source via the existing ranker in
      `workspace/all/minarch/ma_cheat_match.c` (strips region tags, ranks
      `Mario Kart DS` → `Mario Kart DS (USA)`), convert it, and write
      `Cheats/NDS/<exact ROM basename>.cht`.

**N64 / DC — no conversion needed.** Both now run in minarch (`N64.pak`: mupen64plus-next
libretro; `DC.pak`: flycast libretro), which reads the libretro `.cht` files directly.

**Sources:**
[DraStic cheat readme (Gamestarter)](https://github.com/bite-your-idols/Gamestarter/blob/master/repository.gamestarter/game.drastic/drastic/drastic_readme.txt),
[DraStic cheat guide](https://drastic-ds.com/viewtopic.php?f=7&t=288),
[libretro-database NDS cht](https://github.com/libretro/libretro-database/tree/master/cht/Nintendo%20-%20Nintendo%20DS).

---

## Credit Kenney for the button-hint glyphs

The button-hint glyphs come from Kenney's **Input Prompts** pack (1.5A, CC0: credit
is not required, but credit should still be given). Source pack: `~/Downloads/kenney_input-prompts_1.5/`.

- [ ] Add a line to the `## Credits` section of `README.md`, e.g.
      `- [Kenney](https://kenney.nl/assets/input-prompts) for the Input Prompts glyphs used in the button hints (CC0)`.
- [ ] Add the same credit to the docs site page `nx-redux-docs/docs/reference/credits.md`.

---

## Music player: replace fdk-aac with FFmpeg's native AAC decoder (7.1+)

`libfdk-aac.so` (fdk-aac v0.1.6, a TrimUI-SDK prebuilt in
`workspace/all/musicplayer/include/fdk_aac/lib/`) is under the FDK-AAC license, which the FSF
lists as GPL-incompatible, and `musicplayer.elf` + `musicplayerd.elf` (GPLv3) link it
(`-lfdk-aac`, `workspace/all/musicplayer/Makefile`). A GPLv3 linking exception isn't an option:
the binaries also link `common/` code from many other authors (MinUI, NextUI contributors).

Replace it with a static, minimal libavcodec from **FFmpeg ≥ 7.1** (LGPL-2.1+, no
`--enable-gpl`), float `aac` decoder (7.1 added xHE-AAC/USAC, float decoder only; the float
decoder also has AArch64 NEON, `aac_fixed` doesn't).

- [ ] Build script (toolchain image) for a minimal static FFmpeg 7.1+:
      `--disable-everything --enable-decoder=aac --enable-decoder=aac_latm --enable-parser=aac
      --enable-parser=aac_latm --disable-programs --enable-static --disable-shared`, sha256-pinned
      tarball; build it in CI next to ffplay (could share the FFmpeg version with ffplay's build).
- [ ] Port the four fdk call paths (~30 `aacDecoder_*` calls, `player_decoders.c`, `radio.c`, `radio_icy.c`, `radio_hls_stream.c`):
      `.m4a` via minimp4 (DSI → `extradata`, one `avcodec_send_packet` per MP4 sample), `.aac`
      ADTS files, Icecast/ICY AAC/AAC+ streams, and HLS radio (our TS demux → ADTS). ADTS paths
      need `av_parser_parse2` to split frames (fdk took arbitrary byte chunks via `Fill`).
- [ ] Output is planar float (FLTP): add interleave + clamp to our s16 path. Seek =
      `avcodec_flush_buffers`; take rate/channels from `frame->sample_rate`/`ch_layout`.
- [ ] Check HE-AAC (implicit SBR) `.m4a`: today the rate comes from the stsd box, not the
      decoder, which can be half the real output rate.
- [ ] Device-test LC, HE-AAC v1/v2 radio ("aacp"), m4a seek, HLS rate changes; measure the
      size of the two ELFs (estimate +0.5–0.9 MB each).
- [ ] Remove `include/fdk_aac/` and the `libfdk-aac.so*` copy in the root `Makefile`, and
      `licenses/fdk-aac.txt`.

Fallback if this stalls: faad2 (GPL-2.0-or-later, API close to fdk's, no USAC).

---

## Files tool: device test of the in-tree file manager

The Files tool is now built from `workspace/all/files/`, our own copy of od-contrib/commander
(MIT) at `a6ef30eb`, instead of the unlicensed LoveRetro/NextCommander. It was built for both
platforms. Tested on a Brick on 2026-12-26 with injected button presses: browsing, copy, delete,
rename with the keyboard, text and image viewers, MENU, held D-pad, L1/R1 paging, theme-coloured
icons and cursor, and the Xbox button layout.

- [ ] Brick, by hand: move, the text editor, left stick repeat.
- [ ] Smart Pro S: the same run (no device available).

---

## Netplay wizard: harden the 3-4 player lobby before enabling it

The lobby in `workspace/all/netplay-wizard/wizard_net_host.c` (`wiz_host_rendezvous`) already
handles up to four players, but no launcher passes `--max-players` above 2, so only the
two-player auto-start runs today. These faults only show with three or more players and must
be fixed before the limit is raised:

- **A joiner can launch with no host.** The host sends `START <count>` to every joiner, then
  reads the echoes one by one and aborts on the first failure. A joiner launches as soon as it
  has echoed. One dead joiner therefore strands the others in a game with no host.
- **The host never notices a joiner that left.** The lobby loop does not read the joiner
  sockets it holds, so the count on screen stays wrong and START still goes to the dead one.
- **The joiner gives up after 60 s** (`WIZ_NET_RECV_TIMEOUT_MS * 12`) while the host's lobby
  has no limit, so the first joiner leaves while the host waits for more players.
- **Seats are handed out as `njoin + 2`**, which repeats a seat number once a joiner has been
  dropped from the table.

Constraints: the phone app speaks the same protocol and gives up after 60 s too, so prefer a
fix with no new wire messages. The seat is told to the joiner in the HELLO reply and the count
in `START`, and neither can be changed afterwards.

- [ ] Drop joiners whose socket closed while in the lobby, and reuse their seat.
- [ ] Remove the joiner's 60 s limit (B already cancels the wait).
- [ ] Once a START is out, start the host too and treat a joiner that does not echo as a
      player who left; fail only when nobody echoes.
- [ ] Decide what the game does with an empty seat in the middle (seats 1 and 3, no 2).

---

## Release material for the next version

The handheld and phone versions go out together: netplay refuses an older version on the other
side (#446, nx-mobile#461). Nothing of this is written yet.

- [ ] Release notes, handheld and phone: both sides must be updated before they can play together.
- [ ] Guide texts for what the review fixes changed for the player (netplay end reasons and the
      region question, a save state that is refused, files kept in `save-backup`).
- [ ] The website's netplay page: what works with what, and the update requirement.
- [ ] Before the release: a netplay test between two phones.

---

## Device tests owed for the code review fixes

Fixes that passed host tests and builds but have not run on hardware, because they need a
second device or an accessory.

Two handhelds in a netplay session:

- [ ] MENU opens while the session is stalled, and closing it resumes play.
- [ ] A peer powered off while in its menu ends the session about 30 s later.
- [ ] A peer sitting in its menu for longer than 30 s keeps the session alive.
- [ ] Normal play does not drop under the 3 s stall limit on real Wi-Fi
      (`NETPLAY_STALL_TIMEOUT_MS` in `netplay.h` is the value to raise if it does).
- [ ] A two-player wizard start still works, and a start that fails shows a message.
- [ ] With the host's menu open, the peer quits: the host goes back to waiting and a rejoin
      works.
- [ ] A hotspot join with no DHCP answer fails at once; the Wi-Fi and hotspot pickers keep the
      cursor on the selected network across a rescan.
- [ ] GBA cable link trades still work with the queue backpressure and the single-write send.
      (Union Room trades do: 2027-01-01, gpSP and mGBA, Brick and Smart Pro S.)
- [ ] After a netplay session, Save Changes keeps the user's own values for the options the
      session forced.

Two devices in Device Sync:

- [ ] A short sync still completes, handheld to handheld and phone to handheld.
- [ ] A sync longer than one hour is not cut.
- [ ] A client pulled mid-transfer still ends in a timeout on the server.
- [ ] The server cancels (B or quit) while the client waits: the client shows that the other
      device cancelled, and the server's screen does not freeze.
- [ ] Handheld to handheld with ROMs on, a different game renamed on each: both devices show
      both names after one sync.
- [ ] Handheld to handheld, a save replaced on the client and another on the server: both old
      files are in `.userdata/<platform>/sync-backup/` on the client (the higher IP).
- [ ] As client and as server, "Writing to the card..." shows before the result, and
      `/proc/meminfo`'s `Dirty` is near zero once the result shows. B during it returns at once.
- [ ] The confirm screen's clock lines fit on 1280x720 (tg5050), set and not set; the sync
      itself on tg5050.
- [ ] The Syncing, Done and Error pages as the client (step and file count lines) and on
      1280x720: the heading and the rows fit, the last row fades.

A paired Bluetooth accessory:

- [ ] With Bluetooth off, open Settings > Bluetooth, turn it on and let it scan: paired
      accessories that are not connected stay paired.
- [ ] Sound moves to the speaker when the accessory disconnects, and back when it returns.
- [ ] Volume steps still change a Bluetooth headphone's volume.
- [ ] Leaving Settings > Bluetooth stops the scan; a long device name is cut before the
      status label.
- [ ] Pairing a second controller of a model that is already paired. The Available list
      hides a device whose name matches a paired one, because 8BitDo pads advertise one pad
      under two addresses; fixing it needs such a pad in hand to see how the two addresses
      relate.
- [ ] Bluetooth headphones or a USB DAC, with a song playing in Music Player: connect them
      and the sound moves to them; disconnect them and it comes back to the speaker, without
      restarting the player (the music daemon reloads the audio settings; seen on the Brick
      only that it starts with the ALSA library loaded).
- [ ] Bluetooth headphones connected: Settings > Audio > "Bluetooth max sample rate" changes
      the "Output" row and `/tmp/nx_audio_sink` at once (checked on the Brick only that the
      value is in the settings file when `audiomon` is signalled).

A Wi-Fi network (check before changing any code; the finding is unverified):

- [ ] A network name with a non-ASCII character (for example `Ana’s iPhone`) shows correctly
      and connects.
- [ ] A password containing `"` or `\` connects.
- [ ] A WEP or WPA3-only network shows "Not supported".

Other:

- [ ] tg5050: FN mode on the display settings and full-strength rumble; brightness, colour
      temperature, contrast, saturation and exposure look the same at every step; a debug HUD
      turned off on a Vulkan core clears; the fan tile shows auto with the fan on Performance.
- [ ] tg5050: in an N64 game a power tap sleeps and wakes, and a power hold powers off with a
      quicksave that resumes.
- [ ] tg5050: Power off in the OSD during a game (N64, and one with a battery save such as GB)
      shuts down cleanly and keeps a save just made inside the game.
- [ ] Power off in the OSD does nothing while an update is being unpacked and during a Device Sync,
      and works again afterwards.
- [ ] tg5050: an update whose boot files (`.tmp_update`) changed installs through the staged
      swap on the FUSE mount, and the next boot starts with the new ones and no
      `.tmp_update.new`.
- [ ] tg5050: the free-space check before an update gives a sensible answer on the FUSE mount
      (`du` sizes there): a normal update is not refused, and a nearly full card is.
- [ ] A first install on a device that is not set up yet (either platform): the stock start
      script is kept as `runtrimui-original.sh` and the device boots into the launcher.
- [ ] The Bluetooth upgrade on a device not yet upgraded (either platform):
      `/usr/lib/libsbc.so.1.3.1` is in place afterwards and Bluetooth works.
- [ ] Brick Pro: a failed stick calibration (sticks not moved) keeps the previous calibration.
- [ ] An in-app update (the download path) replaces a stock overlay on the card.
- [ ] Long-press power-off during a port and during an NDS game: one clean shutdown, saves
      intact, no `sleepmon.elf` left after a DraStic crash.
- [ ] A RetroAchievements account whose password changed shows "Sign in again" at launch.
- [ ] The next release run: pinned actions, attestation and the tag push under the per-job
      permissions, and the main-only guard.
- [ ] Two devices: a Game Boy link that drops and reconnects keeps trading bytes correctly.
- [ ] Two devices: Device Sync with ROMs on at one side only; the other side's ROMs choice is
      still OFF at its next sync.
- [ ] Settings > Network: a password shorter than 8 characters is refused with a RETRY.
- [ ] tg5050: volume, brightness and Home keys, the FN switch (two buzzes, mute), fan, LEDs and time
  zone after the move to the shared `generic_{keymon,msettings,platform}.c`.
- [ ] tg5050: calibrating a stick that sends nothing ends in "Calibration failed".
- [ ] Unsubscribing from a podcast and subscribing again brings back its episodes and artwork.
- [ ] Two handhelds, netplay with a lockstep core: the host of a multi-disc game (save named after the
  folder's `.m3u`), and a host or joiner with Save format = MinUI, both start from the host's save.
- [ ] tg5050: a failed auto-save on a full card boots to the game list, and an unreadable save is copied
  to `.userdata/tg5050/save-backup/` (run on the Brick only).
- [ ] Xtras > Gen1Recomp: a real uninstall shows "Saves and ROMs are kept. Mods you added are removed."
  on the result screen (the confirm dialog was checked on the Brick).
- [ ] tg5050: the OSD Wi-Fi and Bluetooth tiles still switch the radio and keep `minuisettings.txt`
  whole (the Smart Pro S has its own Bluetooth tile script; run on the Brick only).
- [ ] tg5050: sleep and wake through `bin/suspend` (the "slept longer than 5 s" guard), a reboot from
  Settings (boot logo) through `poweroff_next --reboot`, a DS game's and a port's play time across
  sleep, and the power button in a video, Splore and the PortMaster app. None of it has run on a
  Smart Pro S.
- [ ] Brick Pro: sleep again while Bluetooth is still restarting from the last wake (the
  `/tmp/nx_suspending` marker); the sticks must work after the wake.
- [ ] Brick: change the boot logo in Settings and install an update from Settings; both must end in a
  clean restart (the reboot path itself was run, not these two screens).
- [ ] Video: sleep during playback with Bluetooth audio (sound comes back), and leave a video longer
  than the screen timeout on battery (the screen stays on).
- [ ] Two handhelds: leave a link or lockstep game with MENU+SELECT, the Game Switcher shortcut and
  Save & Quit; no state is saved, and the game's slot markers and switcher picture stay as they were.
- [ ] tg5050: the "Older save in the resume point" question (text fits at 1280x720, both answers),
  and MENU+SELECT, the Game Switcher shortcut and Save & Quit saving to the auto slot without
  touching a manual slot (run on the Brick only).
- [ ] A multi-disc game: MENU+SELECT on disc 2 writes the auto slot's disc marker, and a resume opens
  disc 2.
- [ ] A core without save states: MENU+SELECT still gives the game switcher a picture.
- [ ] The "Older save" question after a sleep that was followed by a hard power cut, and its "game's
  save" answer on a game other than the three run (Pokemon Red, Donkey Kong Country, Zelda).
- [ ] tg5050: an in-game save reaches the card about 10 s later with no menu opened, and the game
  does not stutter when it is written (run on the Brick only, frame times not measured).
- [ ] The background save write with a compressed save format (Save format = Retroarch), with a large
  save (N64, PlayStation memory card), and on a full card (the old save must stay).
- [ ] Rewind held across an in-game save, and Load State right after one: no save is written until
  the game saves again or the menu opens.
- [ ] tg5050: the built-in buttons and sticks work, and a USB controller and a Bluetooth controller
  are found when connected while the launcher and a game are open (SDL looks for joysticks its
  default way there; the udev switch is set on tg5040 only).
- [ ] tg5050: the speaker plays after boot and after a game starts (the speaker guard reads the
  whole codec power file). For the record, `wc -c` on the codec's `dapm_widget` file.
- [ ] A full card: the sound output still switches when Bluetooth or USB audio connects and
  disconnects, and an LED Color or Brightness change stays on the LEDs and in its row.

Smart Pro S, the platform differences found by the parity review (none of it has run on a Smart
Pro S; "Smart Pro" lines need that device):

- [ ] Vulkan on the Smart Pro S: fast-forward in a PlayStation (SwanStation) and a Dreamcast game.
- [ ] Vulkan: with `NX_VK_FAIL=start` and `NX_VK_FAIL=frames` in minarch's environment the "Vulkan
  could not start" notice shows and the launcher comes back, also in Simple mode (its own wording).
- [ ] The Vulkan present thread now runs on the helper cores in the paks that set
  `minarch_cpu_affinity` and use Vulkan (Dreamcast, Dreamcast Lite, PlayStation on SwanStation): the same scene with and without
  `PWR_pinHelperThread()` in `present_main()`, frame times and dropped frames.
- [ ] A port that links or binds folders under its HOME: after it exits
  `grep PORTS-portmaster /proc/mounts` prints nothing, and the power-off log says the card was
  unmounted at the first try.
- [ ] Speaker: in a game at volume 0 press Volume + three times quickly (the sound must match the
  bar); mute from the OSD in the first half second of a game (must stay muted); ten game starts with
  no pop; the same with wired headphones in, and the speaker plays when they are pulled out.
- [ ] Sleep from a game with sound: with the screen off `/sys/class/speaker/mute` reads 1, no hiss,
  no click on wake, and sleep is not slower to the eye. Run it with the FN switch off, or FN volume
  at 0 or "Unchanged": with FN on and an FN volume above 0, `SetRawVolume(0)` writes the FN level,
  so the sleep mute is not applied (an older fault on all four devices, not fixed here; the mute at
  sleep in `pwr_vib.c` and `sleepmon.c` needs a way past the FN level).
- [ ] FN switch on, "FN volume" from 0 to "Unchanged": sound at once. Each FN row previews while it
  is stepped (all devices).
- [ ] Debug HUD: the GPU line against `thermal_zone2/temp`; in a GBA game the CPU clock is not "0hz"
  and the temperature is zone 0's, in an SNES game it is zone 1's. For the record:
  `for z in /sys/class/thermal/thermal_zone*; do echo "$z $(cat $z/type)"; done`.
- [ ] A fixed fan speed keeps blowing after a game start, a return to the launcher and a wake, and a
  game starts as fast as in the automatic mode.
- [ ] `arecord -D default -d 1 /tmp/x.wav` opens the default device (`CaptureMIC`).
- [ ] Bluetooth switched on in Settings or the OSD as soon as the launcher shows, and right after a
  wake, is still on 15 s later.
- [ ] Network Time Sync after the update: the Settings row is On and `pidof ntpd` prints a pid; set
  it Off, reboot and update again: it stays Off. "Restore stock files" removes `/etc/default/ntpd`.
- [ ] Record the screen across the start and the end of a GBA game:
  `cat /sys/devices/system/cpu/online` at each step (the game keeps four small cores, the recorder
  keeps core 2).
- [ ] Wi-Fi off and on in Settings and across a sleep (the `rfkill` lines are gone).
- [ ] Splore: a 60 fps cart runs at full speed; Image Viewer opens large pictures; core 4 is back
  online in the launcher after each.
- [ ] Virtual Boy: "right stick as D-pad" is in the options and works (also on a Smart Pro).
- [ ] Nintendo 64 with the default plugin: bind Screenshot, take one, the picture shows the game.
- [ ] Ambient LEDs: each mode in one game. "LR" lights the stick rings, "Top/LR" the logo and the
  rings, "FN" the rings (also on a Smart Pro). Brick Pro: "LR" the triggers, "Top/LR" the top bar
  and the triggers, "Sticks" the stick rings, "Sticks/LR" rings and triggers, "All" every zone
  (the mapping follows #340, which its author ran on a Brick Pro; the build here has not).
- [ ] Settings > System has no "Safe poweroff" row. Settings > Boot logo lists only pictures that fit
  the screen; pick one and reboot.
- [ ] Nintendo DS at 1280x720: the layout step after the first one swaps the two screens (also on a
  Smart Pro); a Smart Pro's first DS start shows two screens.
- [ ] Smart Pro: Amiga games run well with the Brick's speed profile; Dreamcast with the Bricks'
  frame skip; the Input Tester shows no "L3+R3 CALIBRATE"; the Music Player help says "L2" and "R2".
- [ ] Mina the Hollower still opens sound at 48 kHz on the Smart Pro S, the rate that gave static on
  the Brick. Try it on the speaker at 48000 and at 44100
  (`cat /proc/asound/audiocodec/pcm0p/sub0/hw_params`); the codec's rate table holds 44100. Copy the
  tg5040 fix only if 44100 plays cleanly: a refused rate would make the game silent.
- [ ] The in-game menu runs on the big core held at 672 MHz: hold Down in the Options list and
  compare the frame time at 672, 1008 and 1200 MHz before changing it.
- [ ] The Bluetooth upgrade package now carries the current install script; the upgrade itself has
  not been run from the new archive on either platform.
- [ ] Brick and Brick Pro: ten cold boots with Bluetooth on, headphones reconnect each time (the
  start path now waits for the stock attach). OSD LED tile with the top bar at 0 and another zone
  lit, and with one zone's brightness at 0: "on" brings back each zone's own brightness, colour
  and effect, "off" leaves no zone lit, also inside a port. OSD Motor tile switched on with the
  motor off since boot: one buzz of the usual strength (Brick Pro: 1.7 V).

The shell layer review (scripts, paks, Xtras, OSD, commands built in C). A full update was installed on
a Brick and the Brick's part was run there (2026-12-29); what is left needs a hand, a hotspot or
another device. None of it has run on a Smart Pro S, a Smart Pro or a Brick Pro:

- [ ] Wi-Fi: join a hotspot named `Café`, one with a `"`, a `\` or a `'` in its name, and one with a
  password that holds `"` or `\`; join a name of nine or more non-ASCII bytes from the netplay
  picker; join a plain network again. On the Smart Pro S too (its `wpa_supplicant` is 2.10; the
  `P"..."` name form was run on the Brick's 2.6 only).
- [ ] OSD panel: with the launcher in front, five quick D-pad presses by hand move five tiles, also
  straight after opening the panel on a Smart Pro S (its daemon refreshes at every open). Smart
  Pro S: every tile shows its value after a boot.
- [ ] Smart Pro S and Brick Pro: Bluetooth tile off and on within a second, and on then off before
  the radio is up: it ends in the state of the last tap, and the tile shows that state meanwhile
  (the Smart Pro S ignores a tap while switching). Any tg5040 device: Power pressed during a
  Bluetooth start: how long until the screen sleeps (the stop now waits for the start, about 9 s
  at worst).
- [ ] Sleep and wake with no known Wi-Fi in range: Bluetooth is back within a few seconds, not 9 s
  later. Brick Pro: a wake with both radios on (they now start side by side, and each can stall
  the stick bus). Bluetooth switched off in Settings right after a wake stays off.
- [ ] Smart Pro S: Wi-Fi tile on and off within half a second ends off; Bluetooth tile "on" with
  `bluetoothd` stopped starts it; fan from a fixed 100% to automatic while cool goes to 0; GPU
  governor is `simple_ondemand` after quitting a game that was auto-resumed at boot; L2+R2 takes a
  screenshot after a stick calibration; `kill` of `osdmusic.elf` and then the Music tile leaves the
  OSD running; `stat -f /mnt/SDCARD` reports the card's real cluster size (the Xtras space check
  relies on it).
- [ ] Smart Pro and Smart Pro S: in a port or a DS game the LED tile switches the effect off and
  brings each zone's own look back.
- [ ] Media Player: Online TV and radio lists and a podcast subscribe on Wi-Fi that does not answer:
  a progress page that B leaves at once; the power button works on it. Smart Pro S: a video with an
  apostrophe in its name shows its subtitles.
- [ ] Xtras: a Gen1Recomp install (the page's space figure against the real peak; the rename into
  place is quick); an update of an installed Cheat Database (the wait before the download) and its
  uninstall from Xtras (the script took 17 s for 26,000 files in `/tmp`; on the card, with
  progress). A port started from a subfolder of Ports; a small port started on a card with no free
  cluster keeps its script.
- [ ] N64 with texture packs: the "Preparing memory" message is gone before the netplay wizard
  draws. Smart Pro S: the message, and `cat /proc/swaps` during the game.
- [ ] The Power tile during a real update or a Device Sync shows "Busy, try again later" (shown on
  the Brick with a hand-made flag). A recording that ends on a full card shows "Recording stopped".
- [ ] One system update with Gen1Recomp installed: its launcher is refreshed. One on a Smart Pro S:
  Wi-Fi and Bluetooth start, `.extras_tmp` is gone, Emulator Options opens with a fresh list.
- [ ] A Bluetooth speaker with a comma in its name: the volume keys work.
- [ ] Two devices, off the cable: the host sleeps for more than two minutes in a link game (deep
  sleep); both say why the link ended and play on.
- [ ] A Game Boy link whose Wi-Fi is gone for about 10 s: the link comes back by itself.
- [ ] PICO-8: a state made with another version of `pico8_64` is refused with a message; a cart that
  saves its play time all the time does not ask about an older save at every resume.
- [ ] A real Sega CD game in netplay with Genesis Plus GX's backup RAM set to "per game" on the host.

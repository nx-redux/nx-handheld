#!/usr/bin/env bash
# Fixture-based test for the shared minarch netplay pre-launch helper.
# Runs the helper exactly as a pak launch.sh would: sourced from a /bin/sh
# script, with netplay.elf stubbed on PATH and the /tmp paths overridden.
set -euo pipefail
cd "$(dirname "$0")/../.."
HELPER="$PWD/skeleton/SYSTEM/shared/bin/netplay-prelaunch.sh"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
fail() { echo "FAIL: $1" >&2; exit 1; }

mkdir -p "$TMP/bin" "$TMP/logs"
FLAG="$TMP/netplay_launch"
SESSION="$TMP/netplay_session"
ARGS="$TMP/wizard_args"
CLEANUP="$TMP/wizard_cleanup"
PROBE="$TMP/wizard_probe"
CHECKS="$TMP/wizard_checks"
OUT="$TMP/out"

# Stub wizard: records argv; parses --fetch-to; optionally writes a session file
# (role = $NPELF_ROLE, peer caps = $NPELF_PEER_CAPS) and, for a client fetch,
# drops the host's save into --fetch-to under the fixed staged names (extensions
# in $NPELF_FETCH, content HOSTSAVE.<ext>). Exits
# NPELF_RC. --cleanup is logged to $NPELF_CLEANUP_OUT and removes the session.
# --gba-link-mode prints $NPELF_WL (logged to $NPELF_PROBE_OUT) and writes no
# session. --game-checks prints $NPELF_CHECKS. Like the real wizard, the session carries our --caps as NETPLAY_CAPS.
cat > "$TMP/bin/netplay.elf" <<'EOF'
#!/bin/sh
if [ "$1" = "--gba-link-mode" ]; then
	printf '%s\n' "$2" >> "$NPELF_PROBE_OUT"
	printf '%s\n' "${NPELF_WL:-}"
	exit 0
fi
if [ "$1" = "--game-checks" ]; then
	printf '%s|' "$@" > "$NPELF_CHECKS_OUT"
	for c in ${NPELF_CHECKS:-}; do echo "$c"; done
	exit 0
fi
if [ "$1" = "--cleanup" ]; then
	printf '%s\n' "$*" >> "$NPELF_CLEANUP_OUT"
	rm -f "$NPELF_SESSION_OUT"
	exit 0
fi
printf '%s\n' "$*" > "$NPELF_ARGS_OUT"
fetchto=""; caps=""; prev=""
for a in "$@"; do
	[ "$prev" = "--fetch-to" ] && fetchto="$a"
	[ "$prev" = "--caps" ] && caps="$a"
	prev="$a"
done
if [ -n "$NPELF_WRITE_SESSION" ]; then
	cat > "$NPELF_SESSION_OUT" <<SESH
NETPLAY_ROLE=${NPELF_ROLE:-host}
NETPLAY_PEER_IP=10.0.0.2
NETPLAY_MODE=hotspot
NETPLAY_GAME='stub'
NETPLAY_PREV_SSID=''
NETPLAY_PEER_CAPS='${NPELF_PEER_CAPS:-}'
NETPLAY_CAPS='$caps'
SESH
fi
if [ -n "${NPELF_FETCH:-}" ] && [ -n "$fetchto" ]; then
	mkdir -p "$fetchto"
	for ext in $NPELF_FETCH; do
		case "$ext" in
			*.brm) printf 'HOSTSAVE.%s' "$ext" > "$fetchto/$ext" ;;
			*) printf 'HOSTSAVE.%s' "$ext" > "$fetchto/nxsave.$ext" ;;
		esac
	done
fi
exit "${NPELF_RC:-0}"
EOF
chmod +x "$TMP/bin/netplay.elf"

# Simulated pak launch.sh: source the helper, then a stand-in minarch line that
# prints whether the session env (and the client save redirect) arrived.
cat > "$TMP/launch.sh" <<EOF
#!/bin/sh
ROM="\$1"
. "$HELPER"
sh -c 'echo "MINARCH role=\${NETPLAY_ROLE:-} peer=\${NETPLAY_PEER_IP:-} mode=\${NETPLAY_MODE:-} saves=\${NETPLAY_SAVES_DIR:-}"; echo "CAPS ours=\${NETPLAY_CAPS:-} peer=\${NETPLAY_PEER_CAPS:-}"'
EOF
chmod +x "$TMP/launch.sh"

run() { # $1 = rom path; env: NPELF_RC NPELF_WRITE_SESSION NPELF_ROLE NPELF_FETCH NPELF_PEER_CAPS NPELF_WL EMU_EXE EMU_TAG
	rm -f "$ARGS" "$OUT" "$CLEANUP" "$PROBE" "$CHECKS"
	rm -rf "$TMP/stage" "$TMP/data"
	PATH="$TMP/bin:$PATH" LOGS_PATH="$TMP/logs" \
	NETPLAY_LAUNCH_FLAG="$FLAG" NETPLAY_SESSION_FILE="$SESSION" \
	NETPLAY_SAVE_STAGE_DIR="$TMP/stage" NETPLAY_SAVE_DATA_DIR="$TMP/data" \
	SAVES_PATH="$TMP/Saves" USERDATA_PATH="$TMP/Userdata" SHARED_USERDATA_PATH="$TMP/Shared" DEVICE="${DEVICE:-}" EMU_TAG="${EMU_TAG:-SFC}" EMU_EXE="${EMU_EXE:-snes9x}" \
	NPELF_ARGS_OUT="$ARGS" NPELF_SESSION_OUT="$SESSION" NPELF_CLEANUP_OUT="$CLEANUP" \
	NPELF_PEER_CAPS="${NPELF_PEER_CAPS:-}" NPELF_WL="${NPELF_WL-none}" NPELF_PROBE_OUT="$PROBE" \
	NPELF_CHECKS="${NPELF_CHECKS:-}" NPELF_CHECKS_OUT="$CHECKS" SDCARD_PATH="$TMP" \
	NPELF_RC="${NPELF_RC:-0}" NPELF_WRITE_SESSION="${NPELF_WRITE_SESSION:-}" \
	NPELF_ROLE="${NPELF_ROLE:-host}" NPELF_FETCH="${NPELF_FETCH:-}" \
	sh "$TMP/launch.sh" "$1" > "$OUT"
	# `VAR=x run …` prefixes outlive the call when this runs as `sh` (POSIX
	# mode keeps assignments made before a function call), so case 3's
	# NPELF_RC=1 would fail every later wizard. Clear them; no-op under bash.
	unset NPELF_RC NPELF_WRITE_SESSION NPELF_ROLE NPELF_FETCH NPELF_PEER_CAPS NPELF_WL NPELF_CHECKS EMU_EXE EMU_TAG DEVICE
}

# 1. Plain launch: no flag -> wizard never invoked, minarch reached, no env.
rm -f "$FLAG" "$SESSION"
run "/Roms/SFC/Mario Kart.sfc"
[ ! -f "$ARGS" ] || fail "wizard invoked without launch flag"
grep -q '^MINARCH role= peer= mode= saves=$' "$OUT" || fail "plain launch didn't reach minarch cleanly: $(cat "$OUT")"

# 2. Success path: flag consumed, correct --game, session env exported.
rm -f "$SESSION"; touch "$FLAG"
NPELF_WRITE_SESSION=1 run "/Roms/SFC/Mario Kart.sfc"
[ ! -f "$FLAG" ] || fail "launch flag not consumed"
grep -q -- '--game Mario Kart --session-file' "$ARGS" || fail "wizard args wrong: $(cat "$ARGS")"
grep -q '^MINARCH role=host peer=10.0.0.2 mode=hotspot saves=$' "$OUT" || fail "session env not exported: $(cat "$OUT")"

# 3. Wizard cancelled (exit 1): launch.sh exits 0 BEFORE the minarch line.
touch "$FLAG"; rm -f "$SESSION"
NPELF_RC=1 run "/Roms/SFC/Mario Kart.sfc"   # set -e would abort if exit != 0
grep -q 'MINARCH' "$OUT" && fail "cancelled wizard fell through to the emulator" || true

[ ! -f "$CLEANUP" ] || fail "cancelled wizard cleaned up twice"

# 3b. Wizard killed by a signal: same way out, but its hotspot or cable link is
#     taken down first.
touch "$FLAG"; rm -f "$SESSION"
NPELF_RC=139 run "/Roms/SFC/Mario Kart.sfc"
grep -q 'MINARCH' "$OUT" && fail "crashed wizard fell through to the emulator" || true
grep -q -- "^--cleanup --crashed --session-file $SESSION\$" "$CLEANUP" || fail "crashed wizard not cleaned up"

# 4. Wizard exit 0 but session file missing (defensive): same bail-out.
touch "$FLAG"; rm -f "$SESSION"
run "/Roms/SFC/Mario Kart.sfc"              # stub does NOT write a session
grep -q 'MINARCH' "$OUT" && fail "missing session file fell through" || true

# 5. Dotted game name: only the final extension is stripped.
touch "$FLAG"; rm -f "$SESSION"
NPELF_WRITE_SESSION=1 run "/Roms/FC/Super Mario Bros. 3.nes"
grep -q -- '--game Super Mario Bros. 3 --session-file' "$ARGS" || fail "dotted name mishandled: $(cat "$ARGS")"

# 6. Lockstep HOST: save-sync args passed, real save staged under the safe name,
#    minarch NOT redirected, real save untouched.
mkdir -p "$TMP/Saves/SFC"; printf 'MYSAVE' > "$TMP/Saves/SFC/Mario Kart.srm"
touch "$FLAG"; rm -f "$SESSION"
NPELF_WRITE_SESSION=1 NPELF_ROLE=host run "/Roms/SFC/Mario Kart.sfc"
grep -q -- '--serve-dir .* --fetch-to .* --fetch-files nxsave.srm,nxsave.sav' "$ARGS" \
	|| fail "host: sync args missing: $(cat "$ARGS")"
[ -f "$TMP/stage/nxsave.srm" ] || fail "host: real save not staged under safe name"
grep -q 'MYSAVE' "$TMP/stage/nxsave.srm" || fail "host: staged save has wrong content"
grep -q '^MINARCH role=host .* saves=$' "$OUT" || fail "host: should NOT redirect saves: $(cat "$OUT")"
grep -q 'MYSAVE' "$TMP/Saves/SFC/Mario Kart.srm" || fail "host: real save was altered"

# 7. Lockstep CLIENT: host save fetched, renamed for minarch, save dir
#    redirected, and the player's real save left untouched.
printf 'MYSAVE' > "$TMP/Saves/SFC/Mario Kart.srm"
touch "$FLAG"; rm -f "$SESSION"
NPELF_WRITE_SESSION=1 NPELF_ROLE=client NPELF_FETCH=srm run "/Roms/SFC/Mario Kart.sfc"
grep -q "^MINARCH role=client .* saves=$TMP/data$" "$OUT" || fail "client: saves not redirected: $(cat "$OUT")"
[ -f "$TMP/data/Mario Kart.srm" ] || fail "client: fetched save not renamed for minarch"
grep -q 'HOSTSAVE' "$TMP/data/Mario Kart.srm" || fail "client: isolated save has wrong content"
grep -q 'MYSAVE' "$TMP/Saves/SFC/Mario Kart.srm" || fail "client: real save was overwritten"
[ ! -f "$TMP/Saves/SFC/nxsave.srm" ] || fail "client: staged name leaked into real Saves"

# 7b. A multi-disc folder game launches a disc, but its save is named after the
#     folder's .m3u. --game keeps the disc's name (the peers compare it).
save_format() { # $1 = saveFormat value; none = setting never written
	mkdir -p "$TMP/Shared"
	if [ -n "${1:-}" ]; then printf 'wifi=1\nsaveFormat=%s\nstateFormat=3\n' "$1" > "$TMP/Shared/minuisettings.txt"
	else rm -f "$TMP/Shared/minuisettings.txt"; fi
}
host_case() { # $1 = saveFormat, $2 = rom, $3 = the only staged file, $4 = its content
	save_format "$1"; touch "$FLAG"; rm -f "$SESSION"
	EMU_EXE=pcsx_rearmed EMU_TAG=PS NPELF_WRITE_SESSION=1 NPELF_ROLE=host run "$2"
	[ "$(ls "$TMP/stage")" = "$3" ] || fail "host format '$1' $2: staged '$(ls "$TMP/stage")', expected '$3'"
	[ "$(cat "$TMP/stage/$3")" = "$4" ] || fail "host format '$1' $2: staged '$(cat "$TMP/stage/$3")', expected '$4'"
}
client_case() { # $1 = saveFormat, $2 = rom, $3 = extensions the host sent, $4 = save name, $5 = its content
	save_format "$1"; touch "$FLAG"; rm -f "$SESSION"
	EMU_EXE=pcsx_rearmed EMU_TAG=PS NPELF_WRITE_SESSION=1 NPELF_ROLE=client NPELF_FETCH="$3" run "$2"
	[ -f "$TMP/data/$4" ] || fail "client format '$1' $2: no '$4' in: $(ls "$TMP/data")"
	[ "$(cat "$TMP/data/$4")" = "$5" ] || fail "client format '$1' $2: '$4' holds '$(cat "$TMP/data/$4")', expected '$5'"
}
PS_DIR="$TMP/Roms/PS/FF7"; PS_SAVES="$TMP/Saves/PS"
mkdir -p "$PS_DIR" "$PS_SAVES"; : > "$PS_DIR/FF7.m3u"
printf 'M3USRM' > "$PS_SAVES/FF7.srm"
host_case "" "$PS_DIR/FF7 (Disc 1).chd" nxsave.srm M3USRM
grep -q -- '--game FF7 (Disc 1) --session-file' "$ARGS" || fail "multi-disc: --game changed: $(cat "$ARGS")"
client_case "" "$PS_DIR/FF7 (Disc 1).chd" srm FF7.srm HOSTSAVE.srm

# 7c. MinUI format keeps the ROM's extension; the .sav format (2) does not.
printf 'MINUI' > "$PS_SAVES/Tekken 3.cue.sav"
printf 'GENERIC' > "$PS_SAVES/Tekken 3.sav"
printf 'SRM' > "$PS_SAVES/Tekken 3.srm"
printf 'M3UMINUI' > "$PS_SAVES/FF7.m3u.sav"
host_case 0 "/Roms/PS/Tekken 3.cue" nxsave.sav MINUI
host_case 0 "$PS_DIR/FF7 (Disc 1).chd" nxsave.sav M3UMINUI
client_case 0 "/Roms/PS/Tekken 3.cue" sav "Tekken 3.cue.sav" HOSTSAVE.sav
client_case 0 "$PS_DIR/FF7 (Disc 1).chd" sav FF7.m3u.sav HOSTSAVE.sav

# 7d. Only the save of the host's own setting is staged.
host_case 2 "/Roms/PS/Tekken 3.cue" nxsave.sav GENERIC
host_case 1 "/Roms/PS/Tekken 3.cue" nxsave.srm SRM
host_case 3 "/Roms/PS/Tekken 3.cue" nxsave.srm SRM

# 7e. Host and client with different formats: stored as the client's own reads it.
client_case 2 "/Roms/PS/Tekken 3.cue" srm "Tekken 3.sav" HOSTSAVE.srm
client_case 0 "/Roms/PS/Tekken 3.cue" srm "Tekken 3.cue.sav" HOSTSAVE.srm
client_case 3 "/Roms/PS/Tekken 3.cue" sav "Tekken 3.srm" HOSTSAVE.sav

# 7f. A host that sent both: the one in the client's own format.
client_case 0 "/Roms/PS/Tekken 3.cue" "srm sav" "Tekken 3.cue.sav" HOSTSAVE.sav
client_case 3 "$PS_DIR/FF7 (Disc 1).chd" "srm sav" FF7.srm HOSTSAVE.srm

# 7g. Only a 2 to 4 character extension is dropped from the save name.
printf 'LONGEXT' > "$PS_SAVES/Homebrew.v1 final.srm"
host_case "" "/Roms/PS/Homebrew.v1 final" nxsave.srm LONGEXT
save_format ""

# 8. Link core (gambatte): NO save sync -- link-cable play needs distinct saves.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=gambatte NPELF_WRITE_SESSION=1 NPELF_ROLE=host run "/Roms/GB/Tetris.gb"
grep -q -- '--serve-dir' "$ARGS" && fail "link core should not sync saves: $(cat "$ARGS")" || true
grep -q '^MINARCH role=host .* saves=$' "$OUT" || fail "link core: unexpected save redirect: $(cat "$OUT")"

# 9. mGBA: USB Cable only, no save sync, and it says which core it runs.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=mgba EMU_TAG=MGBA NPELF_WRITE_SESSION=1 NPELF_ROLE=host run "/Roms/GBA/Pokemon Ruby.gba"
grep -q -- '--modes usb' "$ARGS" || fail "mgba: wizard not limited to USB: $(cat "$ARGS")"
grep -q -- '--serve-dir' "$ARGS" && fail "mgba: link core should not sync saves: $(cat "$ARGS")" || true
grep -q -- '--caps core=mgba,tag=MGBA,wl=none$' "$ARGS" || fail "mgba: core caps missing: $(cat "$ARGS")"
grep -qx '/Roms/GBA/Pokemon Ruby.gba' "$PROBE" || fail "mgba: ROM not probed: $(cat "$PROBE" 2>/dev/null)"
grep -q '^MINARCH role=host .* saves=$' "$OUT" || fail "mgba: emulator not reached: $(cat "$OUT")"

# 10. gpSP passes its core too, with every mode on offer.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=gpsp EMU_TAG=GBA NPELF_WRITE_SESSION=1 run "/Roms/GBA/Pokemon Ruby.gba"
grep -q -- '--caps core=gpsp,tag=GBA,wl=none$' "$ARGS" || fail "gpsp: core caps missing: $(cat "$ARGS")"
grep -q -- '--modes' "$ARGS" && fail "gpsp: modes should not be limited: $(cat "$ARGS")" || true
grep -q 'MINARCH' "$OUT" || fail "gpsp: emulator not reached: $(cat "$OUT")"

# 10b. mGBA on a game with a Wi-Fi link mode: every mode on offer, and the
#      mode goes into the caps.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=mgba EMU_TAG=MGBA NPELF_WL=poke NPELF_WRITE_SESSION=1 run "/Roms/GBA/Pokemon Ruby.gba"
grep -q -- '--modes' "$ARGS" && fail "mgba wl=poke: modes should not be limited: $(cat "$ARGS")" || true
grep -q -- '--caps core=mgba,tag=MGBA,wl=poke$' "$ARGS" || fail "mgba wl=poke: caps wrong: $(cat "$ARGS")"

# 10c. gpSP's caps end with the game's mode too.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=gpsp EMU_TAG=GBA NPELF_WL=rfu NPELF_WRITE_SESSION=1 run "/Roms/GBA/Pokemon Emerald.gba"
grep -q -- '--caps core=gpsp,tag=GBA,wl=rfu$' "$ARGS" || fail "gpsp wl=rfu: caps wrong: $(cat "$ARGS")"
grep -qx '/Roms/GBA/Pokemon Emerald.gba' "$PROBE" || fail "gpsp: ROM not probed: $(cat "$PROBE" 2>/dev/null)"

# 10d. Both caps reach the emulator: ours from the session file, the peer's too.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=gpsp EMU_TAG=GBA NPELF_WL=rfu NPELF_WRITE_SESSION=1 NPELF_PEER_CAPS=core=mgba,tag=MGBA,wl=rfu run "/Roms/GBA/Pokemon Emerald.gba"
grep -q '^NETPLAY_CAPS=' "$SESSION" || fail "session file has no NETPLAY_CAPS: $(cat "$SESSION")"
grep -q '^CAPS ours=core=gpsp,tag=GBA,wl=rfu peer=core=mgba,tag=MGBA,wl=rfu$' "$OUT" || fail "caps not exported: $(cat "$OUT")"

# 10e. A probe that prints nothing (an older netplay.elf) counts as no Wi-Fi
#      mode: mGBA stays on the USB Cable.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=mgba EMU_TAG=MGBA NPELF_WL= NPELF_WRITE_SESSION=1 run "/Roms/GBA/Pokemon Ruby.gba"
grep -q -- '--modes usb' "$ARGS" || fail "mgba empty probe: not limited to USB: $(cat "$ARGS")"
grep -q -- '--caps core=mgba,tag=MGBA,wl=none$' "$ARGS" || fail "mgba empty probe: caps wrong: $(cat "$ARGS")"

# 10f. Caps too long to send: the peer can't hear about the Wi-Fi mode, so
#      mGBA stays on the USB Cable.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=mgba EMU_TAG=MGBA_with_a_folder_name_far_too_long_for_caps NPELF_WL=poke NPELF_WRITE_SESSION=1 run "/Roms/GBA/Pokemon Ruby.gba"
grep -q -- '--caps' "$ARGS" && fail "mgba long tag: caps should be skipped: $(cat "$ARGS")" || true
grep -q -- '--modes usb' "$ARGS" || fail "mgba long tag: not limited to USB: $(cat "$ARGS")"

# 10g. Lockstep cores never probe the ROM.
touch "$FLAG"; rm -f "$SESSION"
NPELF_WRITE_SESSION=1 run "/Roms/SFC/Mario Kart.sfc"
[ ! -f "$PROBE" ] || fail "snes9x: ROM probed: $(cat "$PROBE")"

# 11. Every lockstep core says which core and folder it runs, too.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=picodrive EMU_TAG=MD NPELF_WRITE_SESSION=1 run "/Roms/MD/Sonic.md"
grep -q -- '--caps core=picodrive,tag=MD,pad=3$' "$ARGS" || fail "picodrive: core caps missing: $(cat "$ARGS")"
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=genesis_plus_gx EMU_TAG=GPGX NPELF_WRITE_SESSION=1 run "/Roms/GPGX/Sonic.md"
grep -q -- '--caps core=genesis_plus_gx,tag=GPGX,pad=auto$' "$ARGS" || fail "gpgx: core caps missing: $(cat "$ARGS")"
touch "$FLAG"; rm -f "$SESSION"
NPELF_WRITE_SESSION=1 run "/Roms/SFC/Mario Kart.sfc"
grep -q -- '--caps core=snes9x,tag=SFC$' "$ARGS" || fail "snes9x: core caps missing: $(cat "$ARGS")"

# 11b. The Sega pad tags send the player's Controller Type (pad=), read as
#      minarch reads it: pak default.cfg, default-<device>.cfg, then game cfg else console cfg.
UD="$TMP/Userdata"
pad_case() { # $1 exe, $2 tag, $3 rom, $4 expected caps
	touch "$FLAG"; rm -f "$SESSION"
	EMU_EXE="$1" EMU_TAG="$2" DEVICE="${PAD_DEVICE:-}" NPELF_WRITE_SESSION=1 run "$3"
	grep -q -- "--caps $4\$" "$ARGS" || fail "$1 $2: expected caps $4: $(cat "$ARGS")"
	unset PAD_DEVICE # a `VAR=x pad_case` prefix outlives the call under sh (see run)
}
mkdir -p "$UD/MD-picodrive" "$UD/GPGX-genesis_plus_gx"
echo 'minarch_gamepad_type = 1' > "$UD/MD-picodrive/minarch.cfg"
pad_case picodrive MD "/Roms/MD/Sonic.md" "core=picodrive,tag=MD,pad=6"
echo 'minarch_gamepad_type = 0' > "$UD/MD-picodrive/Sonic.md.cfg"
pad_case picodrive MD "/Roms/MD/Sonic.md" "core=picodrive,tag=MD,pad=3"
pad_case picodrive MD "/Roms/MD/Streets.md" "core=picodrive,tag=MD,pad=6"
# a game cfg without the key falls through to the pak's default, as minarch reads it
echo 'minarch_screen_scaling = Aspect' > "$UD/MD-picodrive/Streets.md.cfg"
pad_case picodrive MD "/Roms/MD/Streets.md" "core=picodrive,tag=MD,pad=3"
echo '-minarch_gamepad_type = 1' > "$TMP/default.cfg"
pad_case picodrive MD "/Roms/MD/Streets.md" "core=picodrive,tag=MD,pad=6"
# default-<device>.cfg sits on top of default.cfg: one without the key
# inherits it, one with the key overrides it
echo 'minarch_screen_scaling = Native' > "$TMP/default-brick.cfg"
PAD_DEVICE=brick pad_case picodrive MD "/Roms/MD/Streets.md" "core=picodrive,tag=MD,pad=6"
echo 'minarch_gamepad_type = 0' > "$TMP/default-brick.cfg"
PAD_DEVICE=brick pad_case picodrive MD "/Roms/MD/Streets.md" "core=picodrive,tag=MD,pad=3"
rm -f "$TMP/default.cfg" "$TMP/default-brick.cfg"
# the device's own cfg files
mkdir -p "$UD/SEGACD-picodrive"
echo 'minarch_gamepad_type = 1' > "$UD/SEGACD-picodrive/minarch-brick.cfg"
PAD_DEVICE=brick pad_case picodrive SEGACD "/Roms/SEGACD/Sonic CD.chd" "core=picodrive,tag=SEGACD,pad=6"
pad_case picodrive SEGACD "/Roms/SEGACD/Sonic CD.chd" "core=picodrive,tag=SEGACD,pad=3"
echo 'minarch_gamepad_type = 2' > "$UD/GPGX-genesis_plus_gx/minarch.cfg"
pad_case genesis_plus_gx GPGX "/Roms/GPGX/Sonic.md" "core=genesis_plus_gx,tag=GPGX,pad=6"
echo 'minarch_gamepad_type = 1' > "$UD/GPGX-genesis_plus_gx/minarch.cfg"
pad_case genesis_plus_gx GPGX "/Roms/GPGX/Sonic.md" "core=genesis_plus_gx,tag=GPGX,pad=3"
pad_case picodrive 32X "/Roms/32X/Knuckles.32x" "core=picodrive,tag=32X,pad=3"
# a multi-disc folder game launches its first disc; its cfg is the folder's .m3u
DISC_DIR="$TMP/Roms/SEGACD/Snatcher"
mkdir -p "$DISC_DIR"
: > "$DISC_DIR/Snatcher.m3u"
echo 'minarch_gamepad_type = 1' > "$UD/SEGACD-picodrive/Snatcher.m3u.cfg"
pad_case picodrive SEGACD "$DISC_DIR/Snatcher (Disc 1).chd" "core=picodrive,tag=SEGACD,pad=6"
# other picodrive folders keep their fixed pad and send none
pad_case picodrive SMS "/Roms/SMS/Alex Kidd.sms" "core=picodrive,tag=SMS"

# 11c. A lockstep pak adds the check values of the game file and the BIOS; the
#      link cable cores are never asked for them.
touch "$FLAG"; rm -f "$SESSION"
NPELF_CHECKS="rc=1a2b bc=aa--cc" EMU_EXE=picodrive EMU_TAG=SEGACD NPELF_WRITE_SESSION=1 run "/Roms/SEGACD/Sonic CD.chd"
grep -q -- '--caps core=picodrive,tag=SEGACD,pad=3,rc=1a2b,bc=aa--cc$' "$ARGS" || fail "check values missing: $(cat "$ARGS")"
grep -qF -- "--game-checks|picodrive|/Roms/SEGACD/Sonic CD.chd|$TMP/Bios/SEGACD|" "$CHECKS" || fail "probe arguments wrong: $(cat "$CHECKS")"
touch "$FLAG"; rm -f "$SESSION"
NPELF_CHECKS="rc=1a2b" EMU_EXE=gambatte EMU_TAG=GB NPELF_WRITE_SESSION=1 run "/Roms/GB/Tetris.gb"
[ ! -f "$CHECKS" ] || fail "gambatte: game checked"
# anything else the probe says is left out, and a value that no longer fits is
# dropped rather than the core check
touch "$FLAG"; rm -f "$SESSION"
NPELF_CHECKS="usage error" NPELF_WRITE_SESSION=1 run "/Roms/SFC/Mario Kart.sfc"
grep -q -- '--caps core=snes9x,tag=SFC$' "$ARGS" || fail "odd probe output reached the caps: $(cat "$ARGS")"
touch "$FLAG"; rm -f "$SESSION"
NPELF_CHECKS="rc=1a2b bc=aabbcc" EMU_TAG=A_rather_long_folder_name_of_my_own NPELF_WRITE_SESSION=1 run "/Roms/SFC/Mario Kart.sfc"
grep -q -- '--caps core=snes9x,tag=A_rather_long_folder_name_of_my_own,rc=1a2b$' "$ARGS" || fail "caps over the limit: $(cat "$ARGS")"

# 11d. Genesis Plus GX's own Sega CD saves travel too: one file per region, or
#      the game's own with the core's Per-Game setting.
GSAVES="$TMP/Saves/GPGX"; mkdir -p "$GSAVES"
printf 'USA' > "$GSAVES/scd_U.brm"; printf 'JPN' > "$GSAVES/scd_J.brm"; printf 'OWN' > "$GSAVES/Sonic CD.brm"
gpgx() { # $1 = role, $2 = rom, $3 = what the host sent
	touch "$FLAG"; rm -f "$SESSION"
	EMU_EXE=genesis_plus_gx EMU_TAG=GPGX NPELF_WRITE_SESSION=1 NPELF_ROLE="$1" NPELF_FETCH="${3:-}" run "$2"
}
gpgx host "/Roms/GPGX/Sonic CD.CHD"
[ "$(ls "$TMP/stage" | tr '\n' ' ')" = "nxscdj.brm nxscdu.brm " ] || fail "gpgx disc: staged '$(ls "$TMP/stage")'"
[ "$(cat "$TMP/stage/nxscdu.brm")" = USA ] || fail "gpgx disc: wrong region file staged"
grep -q -- '--fetch-files nxsave.srm,nxsave.sav,nxscd.brm,nxscdu.brm,nxscde.brm,nxscdj.brm ' "$ARGS" || fail "gpgx: fetch list wrong: $(cat "$ARGS")"
gpgx host "/Roms/GPGX/Sonic.md"
[ -z "$(ls "$TMP/stage")" ] || fail "gpgx cartridge: staged '$(ls "$TMP/stage")'"
gpgx client "/Roms/GPGX/Sonic CD.chd" "nxscdu.brm nxscdj.brm"
[ "$(cat "$TMP/data/scd_U.brm")$(cat "$TMP/data/scd_J.brm")" = HOSTSAVE.nxscdu.brmHOSTSAVE.nxscdj.brm ] && [ ! -e "$TMP/data/scd_E.brm" ] \
	|| fail "gpgx joiner: region files wrong: $(ls "$TMP/data")"
gpgx client "/Roms/GPGX/Sonic CD.chd" "nxscd.brm"
[ "$(ls "$TMP/data" | tr '\n' ' ')" = "scd_E.brm scd_J.brm scd_U.brm " ] || fail "gpgx joiner: the game's own file not used: $(ls "$TMP/data")"
[ "$(cat "$GSAVES/scd_U.brm")" = USA ] || fail "gpgx joiner: own save changed"
echo 'genesis_plus_gx_system_bram = per game' > "$UD/GPGX-genesis_plus_gx/minarch.cfg"
gpgx host "/Roms/GPGX/Sonic CD.chd"
[ "$(ls "$TMP/stage")" = nxscd.brm ] && [ "$(cat "$TMP/stage/nxscd.brm")" = OWN ] || fail "gpgx per game: staged '$(ls "$TMP/stage")'"

# 12. The wizard refuses a different core in its handshake; a session it did
#     write is never second-guessed here, whatever the peer's caps say.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=mgba EMU_TAG=MGBA NPELF_WRITE_SESSION=1 NPELF_ROLE=client NPELF_PEER_CAPS=core=gpsp,tag=GBA run "/Roms/GBA/Pokemon Ruby.gba"
grep -q '^MINARCH role=client ' "$OUT" || fail "script refused a wizard-approved session: $(cat "$OUT")"
[ ! -f "$CLEANUP" ] || fail "script ran cleanup on a wizard-approved session"

# 13. A tag (or core) outside the caps charset skips the check rather than
#     failing the wizard's --caps validation.
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE=picodrive EMU_TAG="My MD" NPELF_WRITE_SESSION=1 run "/Roms/My MD/Sonic.md"
grep -q -- '--caps' "$ARGS" && fail "unsafe tag passed caps: $(cat "$ARGS")" || true
grep -q 'MINARCH role=host' "$OUT" || fail "unsafe tag: emulator not reached: $(cat "$OUT")"
touch "$FLAG"; rm -f "$SESSION"
EMU_EXE='pico;drive' EMU_TAG=MD NPELF_WRITE_SESSION=1 run "/Roms/MD/Sonic.md"
grep -q -- '--caps' "$ARGS" && fail "unsafe core passed caps: $(cat "$ARGS")" || true

echo "PASS: netplay-prelaunch.sh"

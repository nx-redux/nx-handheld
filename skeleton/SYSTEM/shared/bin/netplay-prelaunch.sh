#!/bin/sh
# netplay-prelaunch.sh - shared pre-launch netplay wizard step for minarch paks.
#
# Source (don't exec) from a pak's launch.sh after ROM="$1" is set, before the
# minarch.elf line:
#     . "$SHARED_SYSTEM_PATH/bin/netplay-prelaunch.sh"
# Pair it with a teardown block after minarch.elf exits:
#     if [ -f /tmp/netplay_session ]; then
#         netplay.elf --cleanup >> "$LOGS_PATH/netplay-wizard.txt" 2>&1
#     fi
#
# Plain launches (no /tmp/netplay_launch flag): no-op.
# Netplay launches: consume the flag, run the wizard, and on success export
# NETPLAY_ROLE / NETPLAY_PEER_IP / NETPLAY_MODE / NETPLAY_CAPS /
# NETPLAY_PEER_CAPS for minarch's boot-time engine start. Env vars on purpose:
# /tmp/netplay_session can survive an OSD/power-quit, env cannot, so a stale
# session file never starts netplay.
# On wizard cancel/error, exit the SOURCING launch.sh with status 0 - MinUI
# restarts nextui and the user is back at the game list; the emulator never
# starts (and never falls through to a peerless single-player launch).
#
# Save sync (lockstep cores only): the lockstep link engine mirrors the
# emulator's full state, but PicoDrive (Sega) and PCSX (PlayStation) leave cart
# SRAM / the memory card OUT of that state, so the two devices must also START
# from the same save or they desync. And a client that adopts the host's save
# must not have it written back over its own file. Both are solved the same way
# the Dreamcast pak already does it: the host serves its save read-only and the
# client plays on a copy in an isolated dir (NETPLAY_SAVES_DIR, read by
# minarch's Core_open). GB/GBC/GBA are LINK-CABLE cores (gambatte/gpsp/mgba) and are
# excluded on purpose - link play (Pokemon trading) needs DISTINCT saves.
#
# The wizard's transfer only accepts filenames matching [A-Za-z0-9._-], but a
# save is named after the game (spaces, brackets), so the real file is staged
# under a fixed safe name to be served (nxsave.srm or nxsave.sav, by its
# extension; the phone app uses them too), and the client renames the fetch to
# what its own minarch reads. That name depends on the device's Save format
# setting, which the two players need not share, and on the folder's .m3u for a
# multi-disc game (see NP_LOCAL_SAVE). With "Use extracted file name" minarch
# names the save after the file inside the archive, which is not covered here.
#
# Genesis Plus GX keeps a Sega CD game's saves in its own .brm files, which are
# not in its state either; they travel as nxscd.brm (the game's own file) or
# nxscdu/nxscde/nxscdj.brm (one per region, the core's default).
#
# Core check: every pak tells the wizard its core and folder (--caps
# core=<EMU_EXE>,tag=<EMU_TAG>). The wizards trade it in their handshake and
# refuse a pair running different cores, with the reason on both screens, so
# this script never has to second-guess a successful wizard. A lockstep pak adds
# a check value of the game file and the BIOS (rc=, bc=; wiz_game_check.h), so
# the wizard can ask before a match between two versions of a game.
#
# NETPLAY_LAUNCH_FLAG / NETPLAY_SESSION_FILE and the save dirs are overridable
# for tests only.
NETPLAY_LAUNCH_FLAG="${NETPLAY_LAUNCH_FLAG:-/tmp/netplay_launch}"
NETPLAY_SESSION_FILE="${NETPLAY_SESSION_FILE:-/tmp/netplay_session}"
NETPLAY_SAVE_STAGE_DIR="${NETPLAY_SAVE_STAGE_DIR:-/tmp/netplay-serve}"
NETPLAY_SAVE_DATA_DIR="${NETPLAY_SAVE_DATA_DIR:-/tmp/netplay-saves}"

# np_cfg_value <key> <value pattern>: the option as minarch reads it: the pak's
# default.cfg, then its default-<device>.cfg on top, then the game's cfg, else
# the console's; the last one that sets it wins.
np_cfg_value() {
	NP_DEV="${DEVICE:+-$DEVICE}"
	NP_PAK_DIR=$(dirname "$0")
	NP_USER_CFG="${USERDATA_PATH:-}/$EMU_TAG-${EMU_EXE:-}/$NP_GAME$NP_DEV.cfg"
	[ -f "$NP_USER_CFG" ] || NP_USER_CFG="${USERDATA_PATH:-}/$EMU_TAG-${EMU_EXE:-}/minarch$NP_DEV.cfg"
	for NP_CFG in "$NP_PAK_DIR/default.cfg" ${NP_DEV:+"$NP_PAK_DIR/default$NP_DEV.cfg"} "$NP_USER_CFG"; do
		[ -f "$NP_CFG" ] && sed -n "s/^-\{0,1\}$1 = \($2\).*\$/\1/p" "$NP_CFG"
	done | tail -n 1
}

# np_stage_brm <save name> <wire name>: offer one Sega CD backup memory file.
np_stage_brm() {
	[ -f "$NP_REAL_SAVES/$1.brm" ] && cp -f "$NP_REAL_SAVES/$1.brm" "$NETPLAY_SAVE_STAGE_DIR/$2.brm"
	return 0
}

if [ -f "$NETPLAY_LAUNCH_FLAG" ]; then
	rm -f "$NETPLAY_LAUNCH_FLAG"
	NETPLAY_GAME_NAME=$(basename "$ROM")
	NETPLAY_GAME_NAME="${NETPLAY_GAME_NAME%.*}"

	# minarch names a multi-disc folder game's files after the folder's .m3u
	NP_GAME="${ROM##*/}"
	NP_ROM_DIR="${ROM%/*}"
	[ -f "$NP_ROM_DIR/${NP_ROM_DIR##*/}.m3u" ] && NP_GAME="${NP_ROM_DIR##*/}.m3u"

	# Lockstep cores sync saves; the two link-cable cores never do.
	case "${EMU_EXE:-}" in
		gambatte|gpsp|mgba) NETPLAY_SYNC_SAVES=0 ;;
		*)                  NETPLAY_SYNC_SAVES=1 ;;
	esac
	# Tell the peer which emulator core (and pak folder) we run. Two different
	# cores never sync (MD's PicoDrive vs GPGX's Genesis Plus GX: "State size
	# mismatch"; gpSP's link vs mGBA's real cable: different protocols), so the
	# wizard refuses such a pair in its handshake and names the other side's
	# core and folder on both screens. Values outside the wizard's caps charset
	# (a custom pak named with spaces, say) or too long for it skip the check.
	NP_WIZ_CAPS_ARGS=""
	NP_CAPS="core=${EMU_EXE:-},tag=${EMU_TAG:-}"
	# The GBA link cores add the game's Wi-Fi link mode (wl=), which lets gpSP
	# and mGBA link with each other and mGBA leave the USB Cable. The probe
	# reads the whole ROM, so it runs here, once per session, not per boot.
	# Anything but a known mode (an older netplay.elf prints nothing) is none.
	NP_WL=""
	case "${EMU_EXE:-}" in
		gpsp|mgba)
			NP_WL=$(netplay.elf --gba-link-mode "$ROM" 2>/dev/null)
			case "$NP_WL" in
				rfu|poke|aw1|aw2) ;;
				*) NP_WL=none ;;
			esac
			NP_CAPS="$NP_CAPS,wl=$NP_WL" ;;
	esac
	# Mega Drive / Sega CD / 32X: the player's Controller Type (pad=), which
	# minarch plays when the session agrees on it (WizCaps_sessionPad).
	# picodrive's rows are 3-Button / 6-Button, Genesis Plus GX's Auto /
	# 3-Button / 6-Button.
	case "${EMU_TAG:-}" in
		MD | SEGACD | 32X | GPGX)
			NP_PAD_TYPE=$(np_cfg_value minarch_gamepad_type '[0-9][0-9]*')
			case "${EMU_EXE:-}:$NP_PAD_TYPE" in
				picodrive:1) NP_CAPS="$NP_CAPS,pad=6" ;;
				picodrive:*) NP_CAPS="$NP_CAPS,pad=3" ;;
				genesis_plus_gx:1) NP_CAPS="$NP_CAPS,pad=3" ;;
				genesis_plus_gx:2) NP_CAPS="$NP_CAPS,pad=6" ;;
				genesis_plus_gx:*) NP_CAPS="$NP_CAPS,pad=auto" ;;
			esac ;;
	esac
	# Lockstep: a check value of the game file and the BIOS (rc=, bc=). It is
	# only there to ask the joiner a question, so it goes in when it fits.
	if [ "$NETPLAY_SYNC_SAVES" = "1" ]; then
		for NP_CHECK in $(netplay.elf --game-checks "${EMU_EXE:-}" "$ROM" "${SDCARD_PATH:-}/Bios/${EMU_TAG:-}" 2>/dev/null); do
			case "$NP_CHECK" in
				rc=???? | bc=??????) if [ $((${#NP_CAPS} + 1 + ${#NP_CHECK})) -lt 64 ]; then NP_CAPS="$NP_CAPS,$NP_CHECK"; fi ;;
			esac
		done
	fi
	case "${EMU_EXE:-}" in
		"" | *[!A-Za-z0-9._-]*) ;;
		*) case "${EMU_TAG:-}" in
			"" | *[!A-Za-z0-9._-]*) ;;
			*) if [ ${#NP_CAPS} -lt 64 ]; then NP_WIZ_CAPS_ARGS="--caps $NP_CAPS"; fi ;;
		esac ;;
	esac
	# mGBA's real cable runs only over the USB Cable; off it mGBA needs a Wi-Fi
	# mode, and the peer has to hear about it in the caps.
	NP_WIZ_MODE_ARGS=""
	if [ "${EMU_EXE:-}" = "mgba" ]; then
		if [ "$NP_WL" = "none" ] || [ -z "$NP_WIZ_CAPS_ARGS" ]; then
			NP_WIZ_MODE_ARGS="--modes usb"
		fi
	fi

	# The save file this device's minarch uses (SRAM_getPath in ma_saves.c):
	# saveFormat 1 and 3 (the default) are .srm, 2 is .sav, both without the ROM's
	# extension (2 to 4 characters, SavePaths_stripExtension); 0 (MinUI) is .sav
	# after the full file name.
	NP_SAVE_STEM="$NP_GAME"
	case "$NP_GAME" in
		*.*)
			NP_EXT="${NP_GAME##*.}"
			if [ ${#NP_EXT} -ge 2 ] && [ ${#NP_EXT} -le 4 ]; then NP_SAVE_STEM="${NP_GAME%.*}"; fi ;;
	esac
	NP_SAVE_FORMAT=$(sed -n 's/^saveFormat=\([0-9][0-9]*\).*$/\1/p' "${SHARED_USERDATA_PATH:-}/minuisettings.txt" 2>/dev/null | tail -n 1)
	case "${NP_SAVE_FORMAT:-3}" in
		1 | 3) NP_LOCAL_SAVE="$NP_SAVE_STEM.srm" ;;
		2)     NP_LOCAL_SAVE="$NP_SAVE_STEM.sav" ;;
		*)     NP_LOCAL_SAVE="$NP_GAME.sav" ;;
	esac
	NP_SAVE_EXT="${NP_LOCAL_SAVE##*.}"

	# Stage the local save under a safe name so it can be served if we host, and
	# give the client a clean dir to fetch into. Both dirs live in /tmp (thrown
	# away next reboot); rebuilt each session so a stale copy never leaks in.
	# Paths here are space-free by construction (Saves/<TAG>, /tmp), so the
	# unquoted expansion of NP_WIZ_SYNC_ARGS below splits into args correctly.
	NP_WIZ_SYNC_ARGS=""
	if [ "$NETPLAY_SYNC_SAVES" = "1" ]; then
		NP_REAL_SAVES="$SAVES_PATH/$EMU_TAG"
		rm -rf "$NETPLAY_SAVE_STAGE_DIR" "$NETPLAY_SAVE_DATA_DIR"
		mkdir -p "$NETPLAY_SAVE_STAGE_DIR" "$NETPLAY_SAVE_DATA_DIR"
		# only the one minarch plays on: a leftover from another Save format
		# would reach the client as a second save
		if [ -f "$NP_REAL_SAVES/$NP_LOCAL_SAVE" ]; then
			cp -f "$NP_REAL_SAVES/$NP_LOCAL_SAVE" "$NETPLAY_SAVE_STAGE_DIR/nxsave.$NP_SAVE_EXT"
		fi
		NP_FETCH_FILES="nxsave.srm,nxsave.sav"
		# Sega CD saves: the core names the game's own file after the disc.
		if [ "${EMU_EXE:-}" = "genesis_plus_gx" ]; then
			NP_FETCH_FILES="$NP_FETCH_FILES,nxscd.brm,nxscdu.brm,nxscde.brm,nxscdj.brm"
			case "$(echo "${ROM##*.}" | tr 'A-Z' 'a-z')" in
				chd | cue | iso | m3u)
					if [ "$(np_cfg_value genesis_plus_gx_system_bram 'per [a-z]*')" = "per game" ]; then
						np_stage_brm "$NETPLAY_GAME_NAME" nxscd
					else
						np_stage_brm scd_U nxscdu
						np_stage_brm scd_E nxscde
						np_stage_brm scd_J nxscdj
					fi ;;
			esac
		fi
		NP_WIZ_SYNC_ARGS="--serve-dir $NETPLAY_SAVE_STAGE_DIR --fetch-to $NETPLAY_SAVE_DATA_DIR --fetch-files $NP_FETCH_FILES"
	fi

	netplay.elf --game "$NETPLAY_GAME_NAME" --session-file "$NETPLAY_SESSION_FILE" \
		$NP_WIZ_SYNC_ARGS $NP_WIZ_MODE_ARGS $NP_WIZ_CAPS_ARGS \
		> "$LOGS_PATH/netplay-wizard.txt" 2>&1
	NP_WIZ_RC=$?
	# Ended by a signal: nothing took down its hotspot or cable link.
	if [ $NP_WIZ_RC -ge 128 ]; then
		netplay.elf --cleanup --crashed --session-file "$NETPLAY_SESSION_FILE" >> "$LOGS_PATH/netplay-wizard.txt" 2>&1
	fi
	if [ $NP_WIZ_RC -ne 0 ]; then
		exit 0
	fi
	[ -f "$NETPLAY_SESSION_FILE" ] || exit 0
	. "$NETPLAY_SESSION_FILE"
	export NETPLAY_ROLE NETPLAY_PEER_IP NETPLAY_MODE NETPLAY_CAPS NETPLAY_PEER_CAPS

	# Client: the wizard fetched the host's save under the fixed staged name.
	# Rename it to the one our minarch reads and point minarch's save path at the
	# isolated dir, so the player's own Saves/<tag> is never read or written. The
	# host plays on its real save (it "brings the save"). minarch tells a
	# compressed save from a raw one by its content, so either extension will do;
	# a host that sent both gets the one in our format.
	if [ "$NETPLAY_SYNC_SAVES" = "1" ] && [ "$NETPLAY_ROLE" = "client" ]; then
		for ext in "$NP_SAVE_EXT" srm sav; do
			if [ -f "$NETPLAY_SAVE_DATA_DIR/nxsave.$ext" ]; then
				mv -f "$NETPLAY_SAVE_DATA_DIR/nxsave.$ext" "$NETPLAY_SAVE_DATA_DIR/$NP_LOCAL_SAVE"
				break
			fi
		done
		# minarch has the joiner's core read the files of each region
		# (netplay_core_rules.c), whichever way the host keeps them.
		for region in U:u E:e J:j; do
			if [ -f "$NETPLAY_SAVE_DATA_DIR/nxscd.brm" ]; then
				cp -f "$NETPLAY_SAVE_DATA_DIR/nxscd.brm" "$NETPLAY_SAVE_DATA_DIR/scd_${region%:*}.brm"
			elif [ -f "$NETPLAY_SAVE_DATA_DIR/nxscd${region#*:}.brm" ]; then
				mv -f "$NETPLAY_SAVE_DATA_DIR/nxscd${region#*:}.brm" "$NETPLAY_SAVE_DATA_DIR/scd_${region%:*}.brm"
			fi
		done
		rm -f "$NETPLAY_SAVE_DATA_DIR/nxscd.brm"
		export NETPLAY_SAVES_DIR="$NETPLAY_SAVE_DATA_DIR"
	fi
fi

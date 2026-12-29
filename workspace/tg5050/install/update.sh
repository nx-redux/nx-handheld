#!/bin/sh

SDCARD_PATH=/mnt/SDCARD

# An update started by an older boot script has already deleted MinUI.zip, so
# flush the new system to the card before the one-time steps below.
sync

# Shows a line on the install splash. show2 reads /tmp/show2.fifo; a write to a
# fifo with no reader never returns, so write only while show2 is running.
# Fails when nothing was shown.
say() {
	[ -p /tmp/show2.fifo ] && pidof show2.elf > /dev/null 2>&1 && echo "TEXT:$1" > /tmp/show2.fifo
}

# --------------------------------------
# Firmware validation - same single system-level gate as tg5040's update.sh
# (see the comment there). The Smart Pro S
# firmware line is versioned separately from the tg5040 family: 1.0.1
# (v1.0.1-20251218) is the oldest one supported (releases:
# github.com/trimui/firmware_smartpro_s).
MIN_FW="1.0.1"
FW="$(cat /etc/version 2>/dev/null)"
if [ -n "$MIN_FW" ] && [ -n "$FW" ] && [ "$FW" != "$MIN_FW" ]; then
	# dotted-decimal compare via numeric per-field sort; oldest sorts first
	OLDEST="$(printf '%s\n%s\n' "$FW" "$MIN_FW" | sort -t. -k1,1n -k2,2n -k3,3n | head -1)"
	if [ "$OLDEST" = "$FW" ]; then
		echo "firmware $FW older than supported $MIN_FW"
		if say "TrimUI firmware too old - update to $MIN_FW+"; then
			sleep 12
		fi
	fi
fi

# --------------------------------------
# A failed or interrupted in-app update download of an older release left a
# truncated .tmp_update.zip in the card root.
# Windows Explorer opens the root when the card is plugged in and asks for
# "the last disk of the multi-volume set" on that broken zip. A successful
# OTA deletes it before rebooting, so anything left here is stale.
rm -f "$SDCARD_PATH/.tmp_update.zip" "$SDCARD_PATH/.tmp_update.zip.done" "$SDCARD_PATH/.tmp_update.zip.headers" 2>/dev/null
# A MinUI.zip that was refused or found corrupt is set aside under this name
# (about 240 MB); a good update makes it useless.
rm -f "$SDCARD_PATH/MinUI.zip.failed" 2>/dev/null
# The temp folder of an Xtras install that was cut short (up to 2 GB).
rm -rf "$SDCARD_PATH/.extras_tmp" 2>/dev/null
# Emulator Options lists, rebuilt when next opened: a core keeps its build date,
# so a list written before this update can look newer than the new core.
rm -f "$SDCARD_PATH/.userdata/tg5050"/*/options.json 2>/dev/null

# --------------------------------------
# --- psp-standalone-cleanup-begin
# PSP moved from the standalone PPSSPP pak (ben16w/minui-psp, installed from
# Xtras into Emus/<platform>/PSP.pak, earlier the flat Emus/PSP.pak) to the
# PPSSPP libretro core in the system PSP.pak. The standalone (identified by its
# PPSSPPSDL binary, or the PPSSPP/.config shell an Xtras uninstall leaves) has
# its memory stick carried to the libretro one (Saves/PSP: PPSSPP maps ms0:/PSP
# straight onto a save dir named PSP) and is removed. Any
# other user PSP.pak is left alone (the shipped PSP.pak wins over a
# same-named user pak). Standalone saves (Saves/PSP/<ID>: the standalone bind-mounted
# Saves/PSP as SAVEDATA) move to Saves/PSP/SAVEDATA/<ID>; an existing
# destination is never overwritten.
# Standalone save states (.userdata/shared/PSP-ppsspp) are not portable and
# are left alone. One-shot per update; must never fail the update.
PSP_SAVES="$SDCARD_PATH/Saves/PSP"
for PSP_PAK in "$SDCARD_PATH/Emus/tg5040/PSP.pak" "$SDCARD_PATH/Emus/tg5050/PSP.pak" "$SDCARD_PATH/Emus/PSP.pak"; do
	if ! ls "$PSP_PAK"/PPSSPP/PPSSPPSDL* >/dev/null 2>&1; then
		[ ! -f "$PSP_PAK/launch.sh" ] && [ -d "$PSP_PAK/PPSSPP/.config" ] || continue
	fi
	# its memory stick: what the libretro one (Saves/PSP) uses moves over, never
	# overwriting; the rest (settings, its cheat files, name clashes) is kept in
	# Saves/PSP/standalone-backup/<tg5040|tg5050|flat> rather than deleted
	PSP_MS="$PSP_PAK/PPSSPP/.config/ppsspp/PSP"
	for PSP_D in GAME TEXTURES SAVEDATA PLUGINS SCREENSHOT; do
		for PSP_T in "$PSP_MS/$PSP_D"/*; do
			[ -e "$PSP_T" ] || continue
			[ -e "$PSP_SAVES/$PSP_D/${PSP_T##*/}" ] && continue
			mkdir -p "$PSP_SAVES/$PSP_D" 2>/dev/null
			mv "$PSP_T" "$PSP_SAVES/$PSP_D/" 2>/dev/null
		done
	done
	if [ -n "$(find "$PSP_MS" -type f 2>/dev/null | head -n 1)" ]; then
		PSP_B="${PSP_PAK%/PSP.pak}"
		PSP_B="${PSP_B##*/}"
		[ "$PSP_B" = Emus ] && PSP_B=flat
		mkdir -p "$PSP_SAVES/standalone-backup" 2>/dev/null
		# an earlier update's backup is never reused: a fresh -2, -3, ... name
		PSP_BK="$PSP_SAVES/standalone-backup/$PSP_B"
		PSP_I=1
		while [ -e "$PSP_BK" ]; do
			PSP_I=$((PSP_I + 1))
			PSP_BK="$PSP_SAVES/standalone-backup/$PSP_B-$PSP_I"
		done
		mv "$PSP_MS" "$PSP_BK" 2>/dev/null
	fi
	# the pak goes only once nothing of its memory stick is left in it
	# (save states, settings): a failed move keeps the whole pak instead
	if [ -n "$(find "$PSP_MS" -type f 2>/dev/null | head -n 1)" ]; then
		echo "kept the standalone PPSSPP pak ${PSP_PAK#"$SDCARD_PATH"/}: its memory stick could not be backed up"
		continue
	fi
	rm -rf "$PSP_PAK" && echo "removed the standalone PPSSPP pak ${PSP_PAK#"$SDCARD_PATH"/}"
	rmdir "${PSP_PAK%/*}" 2>/dev/null
done
rm -f "$SDCARD_PATH/.userdata/shared/xtras/psp.version" "$SDCARD_PATH/.userdata/shared/xtras/psp.latest" 2>/dev/null
for PSP_S in "$PSP_SAVES"/*; do
	[ -f "$PSP_S/PARAM.SFO" ] || continue
	PSP_N="${PSP_S##*/}"
	[ -e "$PSP_SAVES/SAVEDATA/$PSP_N" ] && continue
	mkdir -p "$PSP_SAVES/SAVEDATA" 2>/dev/null
	mv "$PSP_S" "$PSP_SAVES/SAVEDATA/" 2>/dev/null && echo "moved PSP save $PSP_N"
done
true
# --- psp-standalone-cleanup-end

# --------------------------------------
# The bluez upgrade (nextui.upgrade_bluez.pakz) of older releases tarred the
# stock Bluetooth stack into the card root as btmgr_<date>.tar. Nothing
# restores from it, so clear any leftover.
rm -f "${SDCARD_PATH}"/btmgr_*.tar
# The pakz (in every release) also unpacks .update_bluez/ (~26 MB) into the
# card root, and an older post_install.sh left it there on an
# already-upgraded device. The pakz has already run by now (boot installs
# pakz before MinUI.zip), so anything left is stale.
rm -rf "${SDCARD_PATH}/.update_bluez"

# Compiled shader cache: entries are keyed by a hash of the driver and the
# shader source, so files left by a build that named them by shader alone are
# never read again.
rm -rf "$SDCARD_PATH/.shadercache" 2>/dev/null

# --------------------------------------
# --- portmaster-refresh-begin
# PortMaster (an Xtras entry) installs its GUI pak and the Ports console
# runner as user-level copies (Tools/PortMaster.pak, Emus/PORTS.pak/launch.sh)
# outside .system, so unpacking the zip leaves them stale. Re-sync them from
# the freshly unpacked catalog whenever PortMaster is installed. The pak is
# launch.sh only: an older install's portmaster.elf and ports_launch.sh copy
# are deleted, and a pak still at the pre-flat Tools/tg5050/ location
# is moved up. One-shot per update; must never fail the update. The platform
# tag is hard-coded on purpose: $PLATFORM is not set here, and an empty
# value would make the old path equal the flat pak.
PM_CATALOG="$SDCARD_PATH/.system/paks/Tools/Xtras.pak/catalog/portmaster/pak"
PM_TOOLS="$SDCARD_PATH/Tools/PortMaster.pak"
PM_OLD_TOOLS="$SDCARD_PATH/Tools/tg5050/PortMaster.pak"
PM_PORTS="$SDCARD_PATH/Emus/PORTS.pak"
if [ -d "$PM_CATALOG" ] && [ -f "$SDCARD_PATH/Emus/shared/PortMaster/version" ]; then
	PM_OK=1 # cleared by a copy that fails
	if [ -d "$PM_OLD_TOOLS" ] && [ ! -d "$PM_TOOLS" ]; then
		mkdir -p "$PM_TOOLS" 2>/dev/null
	fi
	if [ -d "$PM_TOOLS" ]; then
		if cp -f "$PM_CATALOG/launch.sh" "$PM_TOOLS/" 2>/dev/null; then
			chmod +x "$PM_TOOLS/launch.sh" 2>/dev/null \
				&& rm -f "$PM_TOOLS/portmaster.elf" "$PM_TOOLS/ports_launch.sh" \
				&& echo "refreshed $PM_TOOLS from the Xtras catalog"
		else
			PM_OK=
		fi
	fi
	if [ -n "$PM_OK" ] && [ -d "$PM_OLD_TOOLS" ] && [ -x "$PM_TOOLS/launch.sh" ]; then
		rm -rf "$PM_OLD_TOOLS"
		rmdir "$SDCARD_PATH/Tools/tg5050" 2>/dev/null
		echo "moved the PortMaster pak from Tools/tg5050 to $PM_TOOLS"
	fi
	if [ -d "$PM_PORTS" ]; then
		if cp -f "$PM_CATALOG/ports_launch.sh" "$PM_PORTS/launch.sh" 2>/dev/null; then
			chmod +x "$PM_PORTS/launch.sh" 2>/dev/null \
				&& echo "refreshed $PM_PORTS/launch.sh from the Xtras catalog"
		else
			PM_OK=
		fi
		if cp -f "$PM_CATALOG/launch_options.sh" "$PM_CATALOG/launch_options.json" "$PM_PORTS/" 2>/dev/null; then
			chmod +x "$PM_PORTS/launch_options.sh" 2>/dev/null \
				&& echo "refreshed $PM_PORTS Launch Options from the Xtras catalog"
		else
			PM_OK=
		fi
	fi
	# gl4es's EGL shim in PortMaster/lib broke Xwayland for Weston ports (the
	# catalog install.sh no longer keeps it); remove it from existing installs.
	rm -f "$SDCARD_PATH/Emus/shared/PortMaster/lib/libEGL.so.1" 2>/dev/null
	# The Weston runtime older releases bundled (files/libs.zip) is a CrossMix
	# preview (Westonwrap 0.2.8) whose bare `udevadm trigger` unmounts the SD
	# card. Drop the zip and, only when it is still
	# that exact preview build, the extracted squashfs, so PortMaster downloads
	# the official one the next time a port needs it.
	rm -f "$SDCARD_PATH/Emus/shared/PortMaster/files/libs.zip" 2>/dev/null
	PM_WESTON="$SDCARD_PATH/Emus/shared/PortMaster/libs/weston_pkg_0.2.squashfs"
	if [ -f "$PM_WESTON" ] && [ "$(md5sum "$PM_WESTON" 2>/dev/null | cut -d' ' -f1)" = 91dc57a0c0a49c8a3af55fc64711e587 ]; then
		rm -f "$PM_WESTON" && echo "removed the bundled preview Weston runtime"
	fi
	# PortMaster is version_source=internal: refresh the pak-code marker to
	# the catalog version so Xtras does not show a phantom "update available"
	# against an old upstream tag left by a pre-migration install (PM_CATALOG is
	# the .../portmaster/pak dir, so meta.txt is one level up). After a failed
	# copy the old marker stays, so Xtras still offers the update.
	PM_VER="$(sed -n 's/^version=//p' "$SDCARD_PATH/.system/paks/Tools/Xtras.pak/catalog/portmaster/meta.txt" 2>/dev/null | head -1 | tr -d '\r')"
	if [ -n "$PM_OK" ] && [ -n "$PM_VER" ]; then # an if, not &&: a missing version must not fail the block
		printf '%s\n' "$PM_VER" > "$SDCARD_PATH/.userdata/shared/xtras/portmaster.version" 2>/dev/null
	fi
fi
# --- portmaster-refresh-end

# --------------------------------------
# --- cheatdb-refresh-begin
# Cheat Database (an internal Xtras entry) installs its launchable pak as a
# user-level copy (Tools/Cheat Database.pak) outside .system, so unpacking the zip
# leaves it stale. Re-copy it from the freshly unpacked catalog whenever the
# Cheat Database is installed (the $XTRAS_STATE_DIR/cheatdb.version marker
# exists), and refresh the pak-code marker to the catalog version so Xtras does
# not show a phantom "update available" after the OTA already refreshed the
# code; a failed copy keeps the old one, so Xtras still offers the update.
# One-shot per update; must never fail the update. Platform tag hard-coded
# ($PLATFORM is not set here).
CD_CATALOG="$SDCARD_PATH/.system/paks/Tools/Xtras.pak/catalog/cheatdb"
CD_TOOLS="$SDCARD_PATH/Tools/Cheat Database.pak"
CD_MARK="$SDCARD_PATH/.userdata/shared/xtras/cheatdb.version"
if [ -d "$CD_CATALOG/pak" ] && [ -f "$CD_MARK" ]; then
	if mkdir -p "$CD_TOOLS" 2>/dev/null \
		&& cp -f "$CD_CATALOG/pak/launch.sh" "$CD_TOOLS/launch.sh" 2>/dev/null \
		&& cp -f "$CD_CATALOG/pak/cheatdb.elf" "$CD_TOOLS/cheatdb.elf" 2>/dev/null; then
		chmod +x "$CD_TOOLS/launch.sh" "$CD_TOOLS/cheatdb.elf" 2>/dev/null
		echo "refreshed $CD_TOOLS from the Xtras catalog"
		CD_VER="$(sed -n 's/^version=//p' "$CD_CATALOG/meta.txt" 2>/dev/null | head -1 | tr -d '\r')"
		if [ -n "$CD_VER" ]; then # an if, not &&: a missing version must not fail the block
			printf '%s\n' "$CD_VER" > "$CD_MARK" 2>/dev/null
		fi
	fi
fi
# --- cheatdb-refresh-end

# --------------------------------------
# --- splore-refresh-begin
# Splore (an internal Xtras entry) is installed the same way: only its
# launch.sh is ours, PICO-8 itself is the user's (Bios/P8). Re-copy it whenever
# Splore is installed ($XTRAS_STATE_DIR/splore.version exists), then refresh the
# marker; a failed copy keeps the old one, so Xtras still offers the update.
# One-shot per update; must never fail the update.
SP_CATALOG="$SDCARD_PATH/.system/paks/Tools/Xtras.pak/catalog/splore"
SP_TOOLS="$SDCARD_PATH/Tools/Splore.pak"
SP_MARK="$SDCARD_PATH/.userdata/shared/xtras/splore.version"
if [ -f "$SP_CATALOG/pak/launch.sh" ] && [ -f "$SP_MARK" ]; then
	if mkdir -p "$SP_TOOLS" 2>/dev/null && cp -f "$SP_CATALOG/pak/launch.sh" "$SP_TOOLS/launch.sh" 2>/dev/null; then
		chmod +x "$SP_TOOLS/launch.sh" 2>/dev/null
		echo "refreshed $SP_TOOLS from the Xtras catalog"
		SP_VER="$(sed -n 's/^version=//p' "$SP_CATALOG/meta.txt" 2>/dev/null | head -1 | tr -d '\r')"
		if [ -n "$SP_VER" ]; then # an if, not &&: a missing version must not fail the block
			printf '%s\n' "$SP_VER" > "$SP_MARK" 2>/dev/null
		fi
	fi
fi
# --- splore-refresh-end

# --------------------------------------
# --- gen1recomp-refresh-begin
# Gen1Recomp's launcher is a user-level copy too. Refresh it only with version
# record and launcher both there, so an uninstalled game does not come back. The
# record holds the game's own release tag and is left alone. The copy goes
# through a temp name: a full card must not cost the launcher that works.
# Launchers of v1.6.0 to v1.10.0 left an unused swap file on internal storage.
# NX_SWAP_ROOT is for the host test. One-shot per update; must never fail the
# update.
G1_SRC="$SDCARD_PATH/.system/paks/Tools/Xtras.pak/catalog/gen1recomp/files/Gen1recomp.sh"
G1_ROMS="$SDCARD_PATH/Roms/Xtra Games (EXTRAS)"
if [ -f "$G1_SRC" ] && [ -f "$SDCARD_PATH/.userdata/shared/xtras/gen1recomp.version" ] && [ -f "$G1_ROMS/Gen1recomp.sh" ]; then
	if ! cmp -s "$G1_SRC" "$G1_ROMS/Gen1recomp.sh"; then
		if cp -f "$G1_SRC" "$G1_ROMS/.Gen1recomp.sh.nxtmp" 2>/dev/null \
			&& mv -f "$G1_ROMS/.Gen1recomp.sh.nxtmp" "$G1_ROMS/Gen1recomp.sh" 2>/dev/null; then
			chmod +x "$G1_ROMS/Gen1recomp.sh" 2>/dev/null
			echo "refreshed the Gen1Recomp launcher from the Xtras catalog"
		else
			rm -f "$G1_ROMS/.Gen1recomp.sh.nxtmp" 2>/dev/null
		fi
	fi
	for G1_SWAP in "${NX_SWAP_ROOT:-}/swapfile" "${NX_SWAP_ROOT:-}/mnt/UDISK/swapfile" "${NX_SWAP_ROOT:-}/mnt/UDISK/swapfile.new"; do
		[ -e "$G1_SWAP" ] || continue
		if grep -q "^$G1_SWAP " /proc/swaps 2>/dev/null; then
			swapoff "$G1_SWAP" 2>/dev/null || continue
		fi
		rm -f "$G1_SWAP" && echo "removed the old Gen1Recomp swap file $G1_SWAP"
	done
fi
true
# --- gen1recomp-refresh-end

# --------------------------------------
# --- dc-standalone-cleanup-begin
# Dreamcast moved from standalone flycast to the flycast libretro core on
# minarch. The install replaces .system/paks/Emus wholesale, so only the
# standalone OSD overlay file on the card root is left over. Players' flycast
# data (.userdata/shared/DC-flycast/) is never touched. One-shot per update; must never
# fail the update.
DC_OLD="$SDCARD_PATH/Emus/shared/flycast"
if [ -f "$DC_OLD/overlay_settings.json" ]; then
	rm -f "$DC_OLD/overlay_settings.json"
	rmdir "$DC_OLD" 2>/dev/null
	echo "removed the standalone flycast overlay settings"
fi
# --- dc-standalone-cleanup-end

# --------------------------------------
# --- n64-standalone-cleanup-begin
# N64 moved from the standalone mupen64plus (its own overlay, GLideN64 .so)
# to mupen64plus-next in minarch. The install replaces
# .system/paks/Emus wholesale; this removes what the standalone left on the
# card. Players' standalone saves and states (.userdata/shared/N64-mupen64plus)
# are never touched: N64.pak's core imports a game's saves from there on first
# launch. Hi-res texture packs stay in Roms/Nintendo 64 (N64)/.hires_texture.
# One-shot per update; must never fail the update.
N64_OLD="$SDCARD_PATH/Emus/shared/mupen64plus"
[ -d "$N64_OLD" ] && rm -rf "$N64_OLD" && echo "removed the standalone mupen64plus data"
true
# --- n64-standalone-cleanup-end

# --------------------------------------
# --- folder-game-art-begin
# A folder game's art (Roms/<Console>/.media/) is named by its whole folder
# name; older releases cut it at the last dot ("Mr. Driller" -> Mr.png), so games
# sharing a start shared one picture. Rename each old file to its game's full
# name. When another game has the same cut name, whose picture it is cannot be
# told: it stays, and the games are fetched again. Never overwrites; must never
# fail the update. Ports are skipped (their folders are game data).
find "$SDCARD_PATH/Roms" -mindepth 2 \( -name '.*' -o -path '*(PORTS)/*' \) -prune -o -type d -name '*.*' -print 2>/dev/null |
	while IFS= read -r FG_DIR; do
		FG_NAME="${FG_DIR##*/}"
		FG_PARENT="${FG_DIR%/*}"
		FG_OLD="${FG_NAME%.*}"
		[ -d "$FG_PARENT/.media" ] || continue
		FG_SHARED=
		for FG_E in "$FG_PARENT/$FG_OLD" "$FG_PARENT/$FG_OLD".*; do
			[ -e "$FG_E" ] && [ "$FG_E" != "$FG_DIR" ] || continue
			FG_E="${FG_E##*/}"
			[ "$FG_E" = "$FG_OLD" ] || [ "${FG_E%.*}" = "$FG_OLD" ] && FG_SHARED=1
		done
		[ -z "$FG_SHARED" ] || continue
		for FG_M in "$FG_PARENT/.media" "$FG_PARENT/.media"/*; do
			[ -d "$FG_M" ] || continue
			# the console's own pictures
			case "$FG_M/$FG_OLD" in */.media/bg | */.media/bglist | */.media/logo) continue ;; esac
			FG_HAS=
			for FG_X in png jpg jpeg webp json; do
				[ -e "$FG_M/$FG_NAME.$FG_X" ] && FG_HAS=1
			done
			[ -z "$FG_HAS" ] || continue
			for FG_X in png jpg jpeg webp json; do
				[ -f "$FG_M/$FG_OLD.$FG_X" ] && mv "$FG_M/$FG_OLD.$FG_X" "$FG_M/$FG_NAME.$FG_X" 2>/dev/null
			done
		done
	done
true
# --- folder-game-art-end

# --------------------------------------
# --- ra-shared-cache-begin
# RetroAchievements badges are kept per game
# (.userdata/shared/.ra/cache/badges/<game id>/). The old flat folder (tens of
# thousands of files) and its per-game "all cached" markers are deleted
# rather than regrouped: badges download again per game on an online launch
# or with the RetroAchievements pak's Download. Game data (.ra/cache/games)
# and pending offline unlocks (.ra/pending) are never touched.
# One-shot per update, harmless if repeated; must never fail the update.
rm -rf "$SDCARD_PATH/.userdata/shared/.ra/badges" "$SDCARD_PATH/.userdata/shared/.ra/badge_sets" 2>/dev/null
true
# --- ra-shared-cache-end

# --------------------------------------
# --- ntp-off-gate-begin
# Stock /etc/init.d/S49ntp starts ntpd on every boot, and Network Time Sync
# Off used to stop it only until the next reboot. Settings now keeps Off in
# /etc/default/ntpd (sourced by S49ntp: a boot-time "start" returns early);
# this writes or removes that file from the saved setting (ntp=0 is off; a
# missing key or file is the default, on). Older releases saved ntp=0 for
# everyone who never touched the setting, so it is turned on once per card; the
# marker keeps a later Off. One-shot per update; must never fail the update.
if [ -f /etc/init.d/S49ntp ]; then
	NTP_CFG="$SDCARD_PATH/.userdata/shared/minuisettings.txt"
	NTP_MARK="$SDCARD_PATH/.userdata/tg5050/.ntp-default-on"
	if [ ! -f "$NTP_MARK" ]; then
		NTP_OK=1
		if grep -q '^ntp=0' "$NTP_CFG" 2>/dev/null; then
			# the size check catches a copy cut short by a full card
			if sed 's/^ntp=0/ntp=1/' "$NTP_CFG" > "$NTP_CFG.ntp" 2>/dev/null \
				&& [ "$(wc -c < "$NTP_CFG.ntp")" -eq "$(wc -c < "$NTP_CFG")" ] \
				&& sync && mv -f "$NTP_CFG.ntp" "$NTP_CFG" 2>/dev/null; then
				echo "network time sync: turned on once"
			else
				rm -f "$NTP_CFG.ntp" 2>/dev/null
				NTP_OK=
			fi
		fi
		[ -n "$NTP_OK" ] && mkdir -p "${NTP_MARK%/*}" 2>/dev/null && touch "$NTP_MARK" 2>/dev/null
	fi
	NTP_ON="$(sed -n 's/^ntp=//p' "$NTP_CFG" 2>/dev/null | head -1 | tr -d '\r')"
	if [ "$NTP_ON" != 0 ]; then
		rm -f /etc/default/ntpd 2>/dev/null
		/etc/init.d/S49ntp restart >/dev/null 2>&1 &
		echo "network time sync: on"
	else
		mkdir -p /etc/default 2>/dev/null
		printf '%s\n' '# NX Redux: Network Time Sync is off - skip the boot-time start' \
			'[ "$1" = start ] && exit 0' > /etc/default/ntpd 2>/dev/null
		/etc/init.d/S49ntp stop >/dev/null 2>&1
		echo "network time sync: off"
	fi
fi
true
# --- ntp-off-gate-end

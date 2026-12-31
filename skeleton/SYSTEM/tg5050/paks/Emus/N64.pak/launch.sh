#!/bin/sh
# N64: mupen64plus-next (GLideN64 + Rice) in minarch. GLideN64 is the default
# on the Smart Pro S (default.cfg); Emulator Options switches per game.

EMU_EXE=mupen64plus_next
CORES_PATH=$(dirname "$0")

###############################

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
HOME="$USERDATA_PATH"
cd "$HOME"
SYS="${NX_N64_SYSFS_ROOT:-/sys}"

# Saves from the standalone N64.pak: the core copies a game's files in on its
# first launch here (patch 0004); an existing .srm wins, the old files stay.
export NX_M64P_LEGACY_SAVE_DIR="$SHARED_USERDATA_PATH/N64-mupen64plus/data/mupen64plus/save"
# GLideN64 hi-res texture packs and their cache stay where the standalone
# kept them (core patch 0007; the core's own default is Bios/N64/Mupen64plus).
export NX_M64P_TX_PATH="$SDCARD_PATH/Roms/Nintendo 64 (N64)/.hires_texture"
export NX_M64P_TX_CACHE_PATH="$SDCARD_PATH/Roms/Nintendo 64 (N64)/.cache"

# Hi-res texture packs (off by default; Emulator Options turns them on):
# GLideN64 keeps up to 200 MB of loaded textures (default*.cfg), more than
# the free RAM with a game running, so the standalone's 512 MB swap file is
# on for the session -- only for players who have packs or caches.
SWAPFILE="${NX_UDISK:-/mnt/UDISK}/n64_swap"
NX_HAS_TX=0
for NX_TXDIR in "$NX_M64P_TX_PATH" "$NX_M64P_TX_CACHE_PATH"; do
	# no -A: a Mac's .DS_Store is not a texture pack
	[ -n "$(ls "$NX_TXDIR" 2>/dev/null)" ] && NX_HAS_TX=1
done
# Made before the netplay wizard (a paired player waits only seconds). A file
# without mkswap's mark was cut short: make it again, as mkswap on it would
# turn the piece into a valid small swap.
if [ "$NX_HAS_TX" = 1 ] &&
	[ "$(dd if="$SWAPFILE" bs=1 skip=4086 count=10 2>/dev/null | tr -d '\0')" != SWAPSPACE2 ]; then
	rm -f "$SWAPFILE"
	# No room, no swap: the failing write would repeat at every start
	NX_SWAP_MB="${NX_N64_SWAP_MB:-512}"
	NX_FREE_KB=$(df -Pk "${SWAPFILE%/*}" 2>/dev/null | awk 'NR == 2 { print $4 }')
	if [ "${NX_FREE_KB:-0}" -gt $(((NX_SWAP_MB + 16) * 1024)) ] 2>/dev/null; then
		show2.elf --mode=progress --image=/dev/null --progress=-1 --texty=45 --progressy=55 --fontsize=28 \
			--text="Preparing memory for texture packs..." >/dev/null 2>&1 &
		NX_MSG=$!
		dd if=/dev/zero of="$SWAPFILE" bs=1M count="$NX_SWAP_MB" 2>/dev/null &&
			mkswap "$SWAPFILE" >/dev/null 2>&1 || rm -f "$SWAPFILE"
		# gone before the wizard or minarch takes the screen
		kill "$NX_MSG" 2>/dev/null
		wait "$NX_MSG" 2>/dev/null
	fi
fi

# Netplay launch (Y / "Launch with Netplay"): minarch's lockstep engine, two
# players, with the wizard and save sync every lockstep pak uses; a no-op for a
# plain launch
. "$SHARED_SYSTEM_PATH/bin/netplay-prelaunch.sh"
# A guest plays on the host's save: its own old one, copied in, would differ
[ "$NETPLAY_ROLE" = client ] && unset NX_M64P_LEGACY_SAVE_DIR

# After the wizard: it exits on a cancel, and nothing would turn the swap off
[ "$NX_HAS_TX" = 1 ] && [ -f "$SWAPFILE" ] && swapon "$SWAPFILE" 2>/dev/null

# BIG cluster (cpu4-7) online; minarch_cpu_affinity = big places the threads.
echo 1 >"$SYS/devices/system/cpu/cpu5/online" 2>/dev/null
echo 1 >"$SYS/devices/system/cpu/cpu6/online" 2>/dev/null
echo 1 >"$SYS/devices/system/cpu/cpu7/online" 2>/dev/null
# GPU: GLideN64 is GPU-heavy
echo performance >"$SYS/devices/platform/soc@3000000/1800000.gpu/devfreq/1800000.gpu/governor" 2>/dev/null

minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"

if [ -f /tmp/netplay_session ]; then
	netplay.elf --cleanup >> "$LOGS_PATH/netplay-wizard.txt" 2>&1
fi
swapoff "$SWAPFILE" 2>/dev/null

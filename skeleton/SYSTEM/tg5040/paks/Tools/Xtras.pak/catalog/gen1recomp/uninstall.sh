#!/bin/sh
# Xtras catalog: gen1recomp keep-saves uninstall.
# Contract: run with the same env as install.sh, streamed the same way.
# Removes the visible launcher FIRST (reverse of install's register-last),
# then the version marker, then the engine/runtime payload. PRESERVES user
# data: lovegame/red|blue|yellow (ROM save caches), the user's own *.gb/
# *.gbc ROMs, lovegame/options.lua, and conf/ - none of those paths are
# touched below. Mods the player added in lovegame/mods go with the bundled
# ones. Idempotent (safe on an already-uninstalled, partially
# uninstalled, or never-installed entry - every removal is a no-op-safe
# rm -f/-rf). Exit code is the verdict; every step prints a progress line.
# Needs no network access at all, so (unlike install.sh) no command here
# needs a timeout - only busybox rm/printf-safe commands are used.
# Progress hints: same "@NN status text" convention as install.sh -
# see its header for the full contract text.
set -u

TARGET="$EXTRAS_DATA_DIR/gen1recomp"
LOVE="$TARGET/lovegame"
: "${XTRAS_STATE_DIR:=$SDCARD_PATH/.userdata/shared/xtras}"

echo "@10 Removing launcher..."
echo "Removing launcher..."
rm -f "$EXTRAS_ROMS_DIR/Gen1recomp.sh"

echo "@30 Removing version marker..."
echo "Removing version marker..."
rm -f "$TARGET/.nx_addon_version"
rm -f "$XTRAS_STATE_DIR/gen1recomp.version"

echo "@55 Removing engine..."
echo "Removing engine..."
rm -rf "${TARGET:?}/bin" "${TARGET:?}/libs.aarch64" "${TARGET:?}/licenses"

echo "@80 Removing game runtime..."
echo "Removing game runtime..."
rm -rf "${LOVE:?}/src" "${LOVE:?}/data" "${LOVE:?}/assets" "${LOVE:?}/libs" "${LOVE:?}/tools" "${LOVE:?}/mods"
rm -f "$LOVE/main.lua" "$LOVE/conf.lua" "$LOVE/portable.txt"

# Drop only this entry's display-alias line from the shared map.txt (see
# install.sh: filename<TAB>alias); other entries' lines are kept, and the
# file itself is removed once nothing is left in it.
# After the payload removal, which frees the space the new file needs. On a
# full card busybox grep writes nothing and still exits 0, so the line count
# decides whether the new file is complete.
MAP="$EXTRAS_ROMS_DIR/map.txt"
TAB="$(printf '\t')"
if [ -f "$MAP" ]; then
    kept="$(grep -vc "^Gen1recomp\.sh$TAB" "$MAP")"
    if [ "$kept" = 0 ]; then
        # a file that cannot be read also counts 0 lines, and is left alone
        if [ ! -s "$MAP" ] || grep -q "^Gen1recomp\.sh$TAB" "$MAP"; then
            rm -f "$MAP"
        fi
    else
        grep -v "^Gen1recomp\.sh$TAB" "$MAP" > "$MAP.tmp"
        if [ "$(wc -l < "$MAP.tmp" | tr -d ' ')" = "$kept" ]; then
            sync
            mv "$MAP.tmp" "$MAP"
        else
            rm -f "$MAP.tmp"
        fi
    fi
fi

# Legacy swapfile cleanup: older launchers created an eMMC swapfile of up to
# 2GB (/swapfile, later /mnt/UDISK/swapfile[.new]) that the game does not
# need. Non-fatal throughout.
# NX_SWAP_ROOT is a test seam (the host test can't touch the real /).
for _sf in "${NX_SWAP_ROOT:-}/swapfile" "${NX_SWAP_ROOT:-}/mnt/UDISK/swapfile" "${NX_SWAP_ROOT:-}/mnt/UDISK/swapfile.new"; do
    [ -e "$_sf" ] || continue
    if grep -q "^$_sf " /proc/swaps 2>/dev/null; then
        swapoff "$_sf" 2>/dev/null || { echo "  swapfile $_sf still in use - left in place"; continue; }
    fi
    rm -f "$_sf" && echo "Removed legacy swapfile $_sf"
done

echo "@100 Done"
echo "Done. Saves and ROMs kept, added mods removed - reinstall to play again."
exit 0

#!/bin/sh
# Xtras catalog: Cheat Database uninstall. Full removal: the pak code, the
# downloaded cheat data (manifest-based, keeping hand-authored .cht), the
# data-version marker, and the $XTRAS_STATE_DIR/cheatdb.version pak-code marker
# (removed here, like the other Xtras entries do in their own uninstall.sh).
# Self-contained; no network.
set -u

: "${XTRAS_STATE_DIR:=$SDCARD_PATH/.userdata/shared/xtras}"
MANIFEST="$XTRAS_STATE_DIR/cheatdb.manifest"
CHEATS_DIR="${CHEATS_PATH:-$SDCARD_PATH/Cheats}"
TOOLS_PAK="$SDCARD_PATH/Tools/Cheat Database.pak"
USERDATA_DIR="$SDCARD_PATH/.userdata/$PLATFORM"

echo "@10 Removing cheat data..."
if [ -f "$MANIFEST" ]; then
    dirs=""
    # About 26,000 names: starting rm for each one takes minutes, so they go
    # to it in batches. tr, not awk: busybox awk writes no NUL.
    remove_batch() {
        [ -n "$batch" ] || return 0
        printf '%s' "$batch" | tr '\n' '\0' | xargs -0 rm -f -- || failed=1
        batch=""
    }
    NL="
"
    batch=""
    failed=0
    n=0
    total="$(wc -l < "$MANIFEST" | tr -d ' ')"
    while IFS= read -r p || [ -n "$p" ]; do
        n=$((n + 1))
        if [ $((n % 500)) -eq 0 ]; then
            remove_batch
            echo "@$((10 + 60 * n / total)) Removing cheat data..."
            echo "$n of $total cheats"
        fi
        # A damaged list must never remove anything but a cheat file
        case "$p" in
            */../*) continue ;;
            "$CHEATS_DIR"/*/*.cht) ;;
            *) continue ;;
        esac
        batch="$batch$p$NL"
        d="${p%/*}"
        case "$dirs" in *"|$d|"*) : ;; *) dirs="$dirs|$d|" ;; esac
    done < "$MANIFEST"
    remove_batch
    # Only the list names these files: without it they could never be removed.
    if [ "$failed" = 1 ]; then
        echo "ERROR: some cheats could not be removed - try again"
        exit 1
    fi
    OLDIFS="$IFS"; IFS='|'
    for d in $dirs; do [ -n "$d" ] && [ -d "$d" ] && rmdir "$d" 2>/dev/null; done
    IFS="$OLDIFS"
fi

echo "@70 Removing records..."
rm -f "$MANIFEST" "$XTRAS_STATE_DIR/cheatdb.db_lastmod" "$XTRAS_STATE_DIR/cheatdb.version"

echo "@85 Removing the tool..."
rm -rf "$TOOLS_PAK"
rm -f "$USERDATA_DIR/emulist_cache.txt" "$USERDATA_DIR/romindex_cache.txt"

echo "@100 Done"
echo "Removed. Hand-made cheats kept."
exit 0

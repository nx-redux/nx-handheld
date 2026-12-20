#!/bin/bash
# Prepare SD card: lay out a desktop SD folder for the desktop nextui build.
#
#   sdcard.sh <folder> <tg5040|tg5050> [<repo_root>]
#   sdcard.sh --check <folder>      (only the refusal checks; import-card.sh uses it)
#
# From <repo_root> (default: this script's ../..):
#   - creates the skeleton/BASE top-level folders that are missing,
#   - syncs skeleton/SYSTEM/res and shared into <folder>/.system/res and .system/shared,
#     and the contents of skeleton/SYSTEM/<plat> into <folder>/.system/ (the layout the
#     release package uses: .system/paks, .system/bin, ...), without .keep files,
#   - copies the MiSans fonts (font1.ttf, font1-regular.ttf, font1-arabic.ttf) from <repo_root>/.cache/misans
#     into .system/res, running scripts/fetch-misans.py first if they are missing
#     (network; on failure it warns and goes on). NXDESKTOP_SKIP_FONTS=1 skips this step.
#   - creates .userdata/<plat> and .userdata/shared.
# The .nxdesktop marker ("nxdesktop", then one "platform=<plat>" line per platform the
# folder was prepared for) is written right after the checks, before any copying.
# Never deletes anything and never touches ROMs or user files.
#
# Exit 0 on success; exit 2 with a one-line reason on stderr when it refuses: <folder>
# has a '..' component, is under /Volumes/ (also via the /System/Volumes/Data/Volumes
# alias), is not on the boot volume (any mounted card or disk), or has a .system without
# the .nxdesktop marker.
# NXDESKTOP_RSYNC overrides the rsync binary (default /usr/bin/rsync).
set -euo pipefail

refuse() { echo "sdcard.sh: $*" >&2; exit 2; }

# Absolute, symlink-free form of a path that may not exist yet: resolve the deepest
# existing ancestor and append the rest. Callers reject ".." components first, so the
# appended rest is plain names.
resolve_path() {
	local p=$1 rest=""
	case "$p" in /*) ;; *) p="$PWD/$p" ;; esac
	while [ ! -d "$p" ]; do
		rest="/$(basename "$p")$rest"
		p=$(dirname "$p")
	done
	echo "$(cd "$p" && pwd -P)$rest"
}

# The deepest existing ancestor of a path (resolved).
existing_ancestor() {
	local p=$1
	case "$p" in /*) ;; *) p="$PWD/$p" ;; esac
	while [ ! -d "$p" ]; do p=$(dirname "$p"); done
	(cd "$p" && pwd -P)
}

# Refusal checks for a target folder (shared with import-card.sh via --check).
# A mounted card must never be written: refuse paths under /Volumes/, any existing
# ancestor that is /Volumes itself by dev:inode (catches the firmlink alias
# /System/Volumes/Data/Volumes), and any folder that is not on the boot volume group
# (/ or /System/Volumes/Data), wherever a card is mounted.
check_folder() {
	local folder=$1 real anc dev vol_id a
	[ -n "$folder" ] || refuse "no folder given"
	case "/$folder/" in */../*) refuse "refusing $folder: '..' components are not allowed" ;; esac
	case "$folder" in /Volumes/*|/Volumes) refuse "refusing $folder: it is under /Volumes/ (a mounted card)" ;; esac
	real=$(resolve_path "$folder")
	case "$real" in /Volumes/*|/Volumes) refuse "refusing $folder: it resolves under /Volumes/ ($real)" ;; esac
	anc=$(existing_ancestor "$folder")
	vol_id=$(stat -f '%d:%i' /Volumes 2>/dev/null || echo none)
	a=$anc
	while :; do
		[ "$(stat -f '%d:%i' "$a")" != "$vol_id" ] || refuse "refusing $folder: it is under /Volumes (via $a)"
		[ "$a" != / ] || break
		a=$(dirname "$a")
	done
	dev=$(stat -f %d "$anc")
	if [ "$dev" != "$(stat -f %d /)" ] && { [ ! -d /System/Volumes/Data ] || [ "$dev" != "$(stat -f %d /System/Volumes/Data)" ]; }; then
		refuse "refusing $folder: it is not on the boot volume (a mounted card or external disk)"
	fi
	[ ! -e "$folder" ] || [ -d "$folder" ] || refuse "refusing $folder: not a folder"
	if [ -e "$folder/.system" ] && [ ! -f "$folder/.nxdesktop" ]; then
		refuse "refusing $folder: it has a .system that Prepare did not create (no .nxdesktop marker)"
	fi
}

if [ "${1:-}" = "--check" ]; then
	[ $# -eq 2 ] || refuse "usage: sdcard.sh --check <folder>"
	check_folder "$2"
	exit 0
fi

[ $# -ge 2 ] && [ $# -le 3 ] || refuse "usage: sdcard.sh <folder> <tg5040|tg5050> [<repo_root>]"
FOLDER=$1
PLAT=$2
case "$PLAT" in tg5040|tg5050) ;; *) refuse "unknown platform '$PLAT' (tg5040 or tg5050)" ;; esac
REPO=${3:-$(cd "$(dirname "$0")/../.." && pwd)}
SKEL="$REPO/skeleton"
[ -d "$SKEL/BASE" ] && [ -d "$SKEL/SYSTEM/$PLAT" ] || refuse "no skeleton in $REPO"

RSYNC=${NXDESKTOP_RSYNC:-/usr/bin/rsync}
[ -x "$RSYNC" ] || RSYNC=rsync

check_folder "$FOLDER"
mkdir -p "$FOLDER"
# marker first, so a Prepare that fails part-way can simply be re-run. It records every
# platform the folder was prepared for ("platform=<plat>" lines; the older marker's
# "nxdesktop <plat>" first line counts too): .system is synced without --delete, so a
# second platform's files mix in, and the app warns at Launch when the current device's
# platform is missing or another one is listed.
PLATS=$PLAT
if [ -f "$FOLDER/.nxdesktop" ]; then
	PLATS=$(
		{
			echo "$PLAT"
			sed -n -e 's/^platform=//p' -e 's/^nxdesktop \(tg50[45]0\)$/\1/p' "$FOLDER/.nxdesktop"
		} | grep -E '^tg50[45]0$' | sort -u
	)
fi
{
	echo nxdesktop
	for p in $PLATS; do echo "platform=$p"; done
} > "$FOLDER/.nxdesktop"

# skeleton/BASE top-level folders (README.txt and friends are not needed by nextui)
for d in "$SKEL"/BASE/*/; do
	mkdir -p "$FOLDER/$(basename "$d")"
done

# system files (no --delete: never removes anything in the desktop folder)
mkdir -p "$FOLDER/.system"
SYNC=("$RSYNC" -a --exclude=.keep --exclude=.DS_Store --exclude='*.meta')
"${SYNC[@]}" "$SKEL/SYSTEM/res" "$SKEL/SYSTEM/shared" "$FOLDER/.system/"
"${SYNC[@]}" "$SKEL/SYSTEM/$PLAT/" "$FOLDER/.system/"

# MiSans UI fonts (fetched at build time, not in skeleton/; repo Makefile "setup")
if [ "${NXDESKTOP_SKIP_FONTS:-0}" = 1 ]; then
	echo "sdcard.sh: NXDESKTOP_SKIP_FONTS=1, skipping fonts"
else
	MISANS="$REPO/.cache/misans"
	if [ ! -f "$MISANS/font1.ttf" ] || [ ! -f "$MISANS/font1-regular.ttf" ] || [ ! -f "$MISANS/font1-arabic.ttf" ]; then
		echo "sdcard.sh: fetching MiSans fonts into $MISANS"
		if ! python3 "$REPO/scripts/fetch-misans.py" "$MISANS" >&2; then
			echo "sdcard.sh: warning: could not fetch the MiSans fonts; nextui needs .system/res/font1.ttf (run python3 scripts/fetch-misans.py .cache/misans and Prepare again)" >&2
		fi
	fi
	for f in font1.ttf font1-regular.ttf font1-arabic.ttf; do
		if [ -f "$MISANS/$f" ]; then
			cp "$MISANS/$f" "$FOLDER/.system/res/$f"
		else
			echo "sdcard.sh: warning: $MISANS/$f missing, not copied" >&2
		fi
	done
fi

mkdir -p "$FOLDER/.userdata/$PLAT" "$FOLDER/.userdata/shared"
if [ ! -f "$FOLDER/.userdata/shared/scraper.env" ]; then
	cat > "$FOLDER/.userdata/shared/scraper.env" <<'EOF'
# Artwork Manager credentials (also editable in Artwork Manager > Settings)
SCREENSCRAPER_USER=
SCREENSCRAPER_PASSWORD=
STEAMGRIDDB_API_KEY=
EOF
fi
echo "sdcard.sh: prepared $FOLDER ($PLAT)"

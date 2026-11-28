#!/bin/bash
# Import from card: mirror a real SD card (or a copy of one) into a desktop SD folder,
# then run Prepare SD card (sdcard.sh) on it.
#
#   import-card.sh <source> <folder> <tg5040|tg5050> [<repo_root>]
#
# Read-only on <source>: it is only ever an rsync/find source (no --remove-source-files,
# nothing written under it). Into <folder>:
#   - Roms/**: same tree and names. Artwork and metadata (.media/**, *.png *.webp *.jpg
#     *.txt *.cue *.m3u, any case) are copied for real; every other file becomes a
#     zero-byte placeholder, created only if nothing exists at that path yet.
#   - Collections/, Recently Played/, Favorites/, .userdata/shared/ and .userdata/<plat>/
#     (minus its logs/) are copied.
#   - Saves, Bios, Cheats, Music, Videos, .system, cores and paks are not imported
#     (system files come from Prepare, built from this repo).
# Re-running refreshes what changed (rsync -a, no --delete).
#
# Exit 0 on success; exit 2 with a one-line reason on stderr when it refuses (the same
# folder checks as sdcard.sh, a missing source, or source/folder nested in each other).
# NXDESKTOP_RSYNC overrides the rsync binary (default /usr/bin/rsync).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
SDCARD="$HERE/sdcard.sh"
refuse() { echo "import-card.sh: $*" >&2; exit 2; }

[ $# -ge 3 ] && [ $# -le 4 ] || refuse "usage: import-card.sh <source> <folder> <tg5040|tg5050> [<repo_root>]"
SRC=$1
FOLDER=$2
PLAT=$3
REPO=${4:-$(cd "$HERE/../.." && pwd)}
case "$PLAT" in tg5040|tg5050) ;; *) refuse "unknown platform '$PLAT' (tg5040 or tg5050)" ;; esac
[ -d "$SRC" ] || refuse "source $SRC is not a folder"

# same refusals as Prepare, before anything is written
"$SDCARD" --check "$FOLDER"

resolve_path() {
	local p=$1 rest=""
	case "$p" in /*) ;; *) p="$PWD/$p" ;; esac
	while [ ! -d "$p" ]; do
		rest="/$(basename "$p")$rest"
		p=$(dirname "$p")
	done
	echo "$(cd "$p" && pwd -P)$rest"
}
SRC_REAL=$(resolve_path "$SRC")
DST_REAL=$(resolve_path "$FOLDER")
case "$DST_REAL/" in "$SRC_REAL"/*) refuse "refusing $FOLDER: it is inside the source $SRC" ;; esac
case "$SRC_REAL/" in "$DST_REAL"/*) refuse "refusing $FOLDER: the source $SRC is inside it" ;; esac

RSYNC=${NXDESKTOP_RSYNC:-/usr/bin/rsync}
[ -x "$RSYNC" ] || RSYNC=rsync

mkdir -p "$FOLDER"

# --- Roms: real art/metadata, zero-byte placeholders for the rest ---
is_art() { # relative path (from Roms/)
	case "/$1" in */.media/*) return 0 ;; esac
	shopt -s nocasematch
	local r=1
	case "$1" in *.png|*.webp|*.jpg|*.txt|*.cue|*.m3u) r=0 ;; esac
	shopt -u nocasematch
	return $r
}

if [ -d "$SRC/Roms" ]; then
	mkdir -p "$FOLDER/Roms"
	LIST=$(mktemp "${TMPDIR:-/tmp}/nxdesktop-import.XXXXXX")
	trap 'rm -f "$LIST"' EXIT
	# Roms: find lists only real dirs and regular files, so symlinks are never mirrored
	n_art=0 n_new=0 n_rom=0
	while IFS= read -r -d '' p; do
		rel=${p#"$SRC/Roms/"}
		[ "$p" != "$SRC/Roms" ] || continue
		case "$(basename "$rel")" in ._*|.DS_Store) continue ;; esac
		if [ -d "$p" ]; then
			mkdir -p "$FOLDER/Roms/$rel"
		elif is_art "$rel"; then
			printf '%s\0' "$rel" >> "$LIST"
			n_art=$((n_art + 1))
		else
			n_rom=$((n_rom + 1))
			if [ ! -e "$FOLDER/Roms/$rel" ]; then
				: > "$FOLDER/Roms/$rel"
				n_new=$((n_new + 1))
			fi
		fi
	done < <(find "$SRC/Roms" \( -type d -o -type f \) -print0)
	if [ -s "$LIST" ]; then
		"$RSYNC" -a -0 --files-from="$LIST" "$SRC/Roms/" "$FOLDER/Roms/"
	fi
	rm -f "$LIST"
	trap - EXIT
	echo "import-card.sh: Roms: $n_rom ROM files ($n_new new placeholders), $n_art art/metadata files"
fi

# --- collections, recents, userdata ---
copy_dir() { # <relative dir> [rsync excludes...]
	local d=$1; shift
	[ -d "$SRC/$d" ] || return 0
	mkdir -p "$FOLDER/$d"
	# --no-links: a symlink on the card (e.g. -> /etc) must not land in the desktop folder,
	# where nextui could later write through it (rsync prints "skipping non-regular file")
	"$RSYNC" -a --no-links --exclude='._*' --exclude=.DS_Store "$@" "$SRC/$d/" "$FOLDER/$d/"
	echo "import-card.sh: copied $d"
}
copy_dir Collections
copy_dir "Recently Played"
copy_dir Favorites
copy_dir .userdata/shared
copy_dir ".userdata/$PLAT" --exclude=logs/

# --- system files from this repo ---
exec "$SDCARD" "$FOLDER" "$PLAT" "$REPO"

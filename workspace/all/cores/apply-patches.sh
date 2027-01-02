#!/bin/sh
# apply-patches.sh <checkout> <patches> <marker>: applies <patches> (a folder's
# *.patch, sorted, or one file; neither has to exist) to a core checkout once.
# <checkout>/<marker> records a checksum of them, so a patch added or changed
# after the checkout was patched fails loudly instead of being silently skipped.
# Runs on every build: once applied it leaves the marker's date alone, as a newer
# marker rebuilds the core. An empty marker comes from before the checksum and is
# taken over unless a patch is newer.
set -e
SRC="$1"
DIR="$2"
MARK="$SRC/${3:?marker name missing}"
PATCHES=""
[ -d "$DIR" ] && PATCHES=$(ls "$DIR"/*.patch 2>/dev/null | sort) || true
[ -f "$DIR" ] && PATCHES="$DIR" || true
# The checksum skips each patch's leading "# license:" line, so adding or
# rewording it doesn't invalidate an already-patched checkout.
WANT=$(cat /dev/null $PATCHES | grep -v '^# license: ' | cksum | cut -d' ' -f1-2)
if [ -f "$MARK" ]; then
	HAVE=$(cat "$MARK")
	[ "$HAVE" != "$WANT" ] || exit 0
	if [ -z "$HAVE" ] && { [ -z "$PATCHES" ] || [ -z "$(find $PATCHES -newer "$MARK")" ]; }; then
		echo "$WANT" > "$MARK.new"
		touch -r "$MARK" "$MARK.new"
		mv "$MARK.new" "$MARK"
		exit 0
	fi
	echo "error: $DIR changed after $SRC was patched; rm -rf $SRC and rebuild" >&2
	exit 1
fi
# All or nothing: git apply is atomic per patch, and when one fails the ones
# before it are reversed (newest first), so the checkout is left unpatched and
# the next build retries the whole set instead of re-applying patch 1 onto a
# half-patched tree.
APPLIED=""
for P in $PATCHES; do
	F="$(cd "$(dirname "$P")" && pwd)/$(basename "$P")"
	if ! (cd "$SRC" && git apply -p1 < "$F"); then
		for R in $APPLIED; do
			(cd "$SRC" && git apply -R -p1 < "$R") ||
				echo "error: could not reverse $R; rm -rf $SRC and rebuild" >&2
		done
		echo "error: $(basename "$P") does not apply to $SRC (earlier patches reversed)" >&2
		exit 1
	fi
	APPLIED="$F $APPLIED"
done
echo "$WANT" > "$MARK"

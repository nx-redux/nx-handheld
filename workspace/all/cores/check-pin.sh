#!/bin/sh
# check-pin.sh <checkout> <commit>: fails when a source checkout (a core, libchdr,
# unzip60, libretro-common, rcheevos) isn't at its pinned commit.
set -e
SRC="$1"
WANT="$2"
# --git-dir: without its own .git, a checkout would report the commit of the
# repo around it.
if ! HAVE=$(git --git-dir="$SRC/.git" rev-parse HEAD 2>/dev/null); then
	# git is missing or refuses the checkout (owned by another user, as in a
	# container build): a detached HEAD file holds the commit, a branch names
	# the file that does.
	HAVE=$(cat "$SRC/.git/HEAD" 2>/dev/null) || true
	case "$HAVE" in
	"ref: "*) HAVE=$(cat "$SRC/.git/${HAVE#ref: }" 2>/dev/null) || true ;;
	esac
fi
if [ "$HAVE" != "$WANT" ]; then
	echo "error: $SRC is at ${HAVE:-an unknown commit}, but the Makefile pins $WANT; rm -rf $SRC and rebuild" >&2
	exit 1
fi

#!/bin/sh
# The third-party prebuilts' inputs and whether the built ones still match them.
# A prebuilt is named <name>/<platform>, like its folder in
# workspace/all/prebuilts/output/; <name>/<platform>.inputs beside it holds the hash of
# what it was built from.
#   prebuilts.sh key <prebuilt>         prints the hash (also the release's cache key)
#   prebuilts.sh current <prebuilt>     fails when it is missing or built from something else
#   prebuilts.sh check <prebuilt>...    the same for a list, naming what to run
set -eu
OUT=workspace/all/prebuilts/output

key() {
	NAME=${1%/*}
	PLAT=${1#*/}
	case "$NAME" in
	ffplay) MORE=workspace/all/mediaplayer/include/ffplay ;;
	sdl2-drastic) MORE=workspace/all/other/sdl2-drastic ;;
	tun-ko) MORE=workspace/tg5050/other/kernel ;;
	*) MORE= ;;
	esac
	IMAGE=$(grep "^TOOLCHAIN_IMAGE_$PLAT=" toolchains.mk)
	[ -f "workspace/all/prebuilts/$NAME.sh" ] || { echo "error: no prebuilt $NAME" >&2; exit 1; }
	# git's own hash: the same on macOS and Linux; untracked files count, ignored ones don't
	FILES=$(git ls-files -co --exclude-standard -- "workspace/all/prebuilts/$NAME.sh" $MORE | LC_ALL=C sort -u)
	{
		echo "$IMAGE"
		for F in $FILES; do
			[ ! -f "$F" ] || echo "$F $(git hash-object "$F")"
		done
	} | git hash-object --stdin
}

current() {
	[ -d "$OUT/$1" ] && [ -f "$OUT/$1.inputs" ] && [ "$(cat "$OUT/$1.inputs")" = "$(key "$1")" ]
}

CMD=$1
shift
case "$CMD" in
key) key "$1" ;;
current) current "$1" ;;
check)
	FAIL=0
	for P in "$@"; do
		current "$P" && continue
		if [ -d "$OUT/$P" ]; then WHY="is older than its sources"; else WHY="is missing"; fi
		echo "error: prebuilt $P $WHY: run make build-prebuilt PLATFORM=${P#*/} PREBUILT=${P%/*}" >&2
		FAIL=1
	done
	exit $FAIL
	;;
*) echo "usage: prebuilts.sh key|current|check <name>/<platform>..." >&2; exit 1 ;;
esac

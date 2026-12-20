#!/bin/sh
# Fetches the sources a minarch build clones (not in git) that some host tests
# include, at the same commits the build uses: libretro-common and rcheevos at
# their pins, libchdr at its head (the build does not pin it). Skips any already
# there. Without them, scripts/run-host-tests.sh still passes but skips those steps.
set -eu
cd "$(dirname "$0")/../workspace/all/minarch"

clone() { # url, dir, commit (empty = head)
	[ -d "$2" ] && return
	if [ -n "$3" ]; then
		git clone --quiet --filter=blob:none "$1" "$2.tmp"
		git -C "$2.tmp" checkout --quiet "$3"
	else
		git clone --quiet --depth 1 "$1" "$2.tmp"
	fi
	mv "$2.tmp" "$2"
	echo "fetched $2"
}

clone https://github.com/libretro/libretro-common libretro-common \
	"$(sed -n 's/^LIBRETRO_COMMON_COMMIT = //p' Makefile)"
# laid out as rcheevos.Makefile's clone target leaves it
clone https://github.com/RetroAchievements/rcheevos.git rcheevos/src \
	"$(sed -n 's/^RCHEEVOS_VERSION ?= //p' rcheevos.Makefile)"
clone https://github.com/rtissera/libchdr libchdr ""

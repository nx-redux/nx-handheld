#!/bin/sh
# Host-side test for screenshot/. It needs Linux (evdev headers, ppoll, the
# linker's --wrap): on another host it runs itself in the toolchain container.
set -eu
cd "$(dirname "$0")"
if [ "$(uname -s)" != Linux ]; then
	WS=$(cd ../../.. && pwd)
	exec docker run --rm -v "$WS:/root/workspace" \
		ghcr.io/loveretro/tg5040-toolchain:latest /bin/sh /root/workspace/all/screenshot/tests/run_tests.sh
fi
cc -std=gnu99 -Wall -Werror -Wno-format-truncation -g -DPLATFORM=\"tg5050\" \
	-Wl,--wrap=open,--wrap=fopen,--wrap=usleep,--wrap=clock_gettime \
	-o /tmp/nx_test_input_lost test_input_lost.c ../../common/drm_scanout.c ../../common/proc_spawn.c ../../common/shot_link.c
/tmp/nx_test_input_lost

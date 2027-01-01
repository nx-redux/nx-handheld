#!/bin/sh
# Host-side unit tests for the pure netplay link modules (siolink handshake,
# gpsp_serial resolution). Run from anywhere.
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
OUT=${TMPDIR:-/tmp}/test_netplay_link
cc -std=gnu99 -Wall -Wextra -Werror -I"$D" -I"$D/../usblink" -I"$D/../cores/gba_wifi_link" -I"$D/../netplay-wizard" \
	"$D/siolink_proto.c" "$D/gbalink_mode.c" "$D/../cores/gba_wifi_link/gwl_mode.c" "$D/../netplay-wizard/wiz_caps.c" "$D/tests/test_netplay_link.c" -o "$OUT"
"$OUT"
OUT_IO=${TMPDIR:-/tmp}/test_net_io
cc -std=gnu99 -Wall -Wextra -Werror -I"$D" "$D/network_common.c" "$D/tests/test_net_io.c" -o "$OUT_IO"
"$OUT_IO"
OUT_GS=${TMPDIR:-/tmp}/test_gbalink_stream
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I"$D" "$D/network_common.c" "$D/tests/test_gbalink_stream.c" -o "$OUT_GS"
"$OUT_GS"
OUT_DISC=${TMPDIR:-/tmp}/test_discovery
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I"$D" "$D/network_common.c" "$D/tests/test_discovery.c" -o "$OUT_DISC"
"$OUT_DISC"
OUT_FW=${TMPDIR:-/tmp}/test_frame_window
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I"$D" "$D/tests/test_frame_window.c" -o "$OUT_FW"
"$OUT_FW"
OUT_CR=${TMPDIR:-/tmp}/test_core_rules
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I"$D" "$D/netplay_core_rules.c" "$D/tests/test_core_rules.c" -o "$OUT_CR"
"$OUT_CR"
OUT_SE=${TMPDIR:-/tmp}/test_session
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I"$D/tests/stub" -I"$D" "$D/netplay.c" "$D/network_common.c" "$D/tests/test_session.c" -o "$OUT_SE" -lpthread
"$OUT_SE"
OUT_LS=${TMPDIR:-/tmp}/test_link_session
# libretro-common is cloned by minarch's build and is not tracked; without it, use the stub
LR="$D/../minarch"
if [ ! -f "$LR/libretro-common/include/libretro.h" ]; then
	LR=${TMPDIR:-/tmp}/test_link_stub
	mkdir -p "$LR/libretro-common/include"
	cp "$D/tests/stub/libretro.h" "$LR/libretro-common/include/"
fi
cc -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address -g -I"$D/tests/stub" -I"$D" -I"$D/../cores/sio_lockstep" -I"$D/../cores/gba_wifi_link" \
	-I"$D/../netplay-wizard" -I"$LR" "$D/gbalink.c" "$D/gbalink_conn.c" "$D/gbalink_rfu_joybus.c" "$D/gbalink_sio_lockstep.c" "$D/gbalink_mode.c" \
	"$D/gblink.c" "$D/network_common.c" "$D/../cores/gba_wifi_link/gwl_mode.c" "$D/../cores/sio_lockstep/sio_lockstep.c" "$D/../netplay-wizard/wiz_caps.c" \
	"$D/tests/test_link_session.c" -o "$OUT_LS" -lpthread
"$OUT_LS"

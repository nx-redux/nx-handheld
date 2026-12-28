#!/bin/sh
# Host-side unit tests for minarch/. No SDL, no cross toolchain.
set -eu
cd "$(dirname "$0")"
# Compile and run on separate lines: set -e ignores a failure on the left of &&, so a test that
# fails to compile would otherwise be skipped silently.
CC="cc -std=gnu99 -Wall -Werror -fsanitize=address -g"
# common/defines.h (via utils.c, ma_cheats.h, config.h) needs a platform.h
PLAT="-I../../common -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -Wno-deprecated-declarations"

$CC -I.. -I../../common -o /tmp/nx_test_archive_cache ../ma_archive_cache.c ../../common/file_ops.c test_archive_cache.c
/tmp/nx_test_archive_cache
$CC -I.. -o /tmp/nx_test_cheat_match ../ma_cheat_match.c test_cheat_match.c
/tmp/nx_test_cheat_match
$CC -I.. -o /tmp/nx_test_cheat_mem ../ma_cheat_mem.c test_cheat_mem.c
/tmp/nx_test_cheat_mem
$CC -I.. $PLAT -o /tmp/nx_test_cheat_parse ../ma_cheat_parse.c ../ma_cheat_mem.c ../../common/utils.c test_cheat_parse.c
/tmp/nx_test_cheat_parse
$CC -I.. -o /tmp/nx_test_core_progress ../ma_core_progress.c test_core_progress.c -lpthread
/tmp/nx_test_core_progress
$CC -I.. -o /tmp/nx_test_ff_show test_ff_show.c
/tmp/nx_test_ff_show
$CC -I../../common -o /tmp/nx_test_flip_schedule test_flip_schedule.c
/tmp/nx_test_flip_schedule
$CC -I.. $PLAT -o /tmp/nx_test_save_paths ../ma_save_paths.c test_save_paths.c
/tmp/nx_test_save_paths
$CC -I.. -o /tmp/nx_test_save_settle ../ma_save_settle.c test_save_settle.c
/tmp/nx_test_save_settle
$CC -I.. -o /tmp/nx_test_rewind_budget ../ma_rewind_budget.c test_rewind_budget.c
/tmp/nx_test_rewind_budget
$CC -I.. -o /tmp/nx_test_rewind_ring ../ma_rewind_ring.c test_rewind_ring.c
/tmp/nx_test_rewind_ring
$CC -I.. -o /tmp/nx_test_state_read ../ma_state_read.c test_state_read.c
/tmp/nx_test_state_read
$CC -I.. -o /tmp/nx_test_config_binds ../ma_config_binds.c test_config_binds.c
/tmp/nx_test_config_binds
$CC -I.. -o /tmp/nx_test_file_list ../ma_file_list.c test_file_list.c
/tmp/nx_test_file_list
$CC -I.. -o /tmp/nx_test_option_list ../ma_option_list.c test_option_list.c
/tmp/nx_test_option_list
$CC -I.. -o /tmp/nx_test_ra_helpers ../ra_helpers.c test_ra_helpers.c
/tmp/nx_test_ra_helpers

# The rest include headers from libraries the minarch build fetches (not in git):
# libretro-common (libretro.h), rcheevos and libchdr. Run a minarch build once first.
if [ -d ../libretro-common/include ]; then
	$CC -I.. -I../libretro-common/include -o /tmp/nx_test_avinfo ../ma_avinfo.c test_avinfo.c
	/tmp/nx_test_avinfo
	$CC -I.. -I../libretro-common/include -o /tmp/nx_test_emutime ../ma_emutime.c test_emutime.c -lm
	/tmp/nx_test_emutime
	$CC -I.. -I../../common -I../libretro-common/include -o /tmp/nx_test_hwrender ../ma_hwrender.c ../ma_emutime.c test_hwrender.c
	/tmp/nx_test_hwrender
	# again as the devices build it, with the Vulkan bridge (stubbed in the test)
	$CC -DNX_VULKAN_BRIDGE -I.. -I../../common -I../libretro-common/include -o /tmp/nx_test_hwrender_vk ../ma_hwrender.c ../ma_emutime.c test_hwrender.c
	/tmp/nx_test_hwrender_vk
	# rzip_stream.c and what it needs, as in the Makefile's OBJECTS; not our code, so no -Wall -Werror
	LRC_O=/tmp/nx_test_lrc
	rm -rf $LRC_O && mkdir -p $LRC_O
	for src in $(sed -n 's/^OBJECTS = //p' ../Makefile); do
		src=${src%.o}.c
		cc -std=gnu99 -w -g -DHAVE_ZLIB -I../libretro-common/include -c -o "$LRC_O/$(basename "$src" .c).o" "../libretro-common/$src"
	done
	$CC -I.. -I../../common -I../libretro-common/include -o /tmp/nx_test_save_write ../ma_save_write.c test_save_write.c $LRC_O/*.o -lz
	/tmp/nx_test_save_write
else
	echo "SKIP: test_avinfo, test_emutime, test_hwrender, test_save_write (libretro-common not fetched)"
fi

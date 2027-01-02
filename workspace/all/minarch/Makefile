###########################################################

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

SDL?=SDL

###########################################################

TARGET = minarch
PRODUCT= build/$(PLATFORM)/$(TARGET).elf
INCDIR = -I. -I./libretro-common/include/ -I../common/ -I../../$(PLATFORM)/platform/ -I../netplay/ -I../usblink/ -I../cores/sio_lockstep/ -I../cores/gba_wifi_link/ -I../netplay-wizard/
include ../common/ui/ui.mk
SOURCE = $(TARGET).c ma_hwrender.c ma_avinfo.c ma_emutime.c ma_game.c ma_cheats.c ma_cheat_parse.c ma_cheat_match.c ma_cheat_mem.c ma_saves.c ma_save_paths.c ma_save_write.c ma_save_settle.c ma_state_read.c ma_archive_cache.c ma_rewind.c ma_rewind_ring.c ma_rewind_budget.c ma_config.c ma_config_defaults.c ma_config_netplay.c ma_netplay.c ma_config_binds.c ../common/minarch_cfg.c ../common/game_preset.c ma_file_list.c ma_shaders.c ma_options.c ma_option_list.c \
         ../common/png_write.c ma_input.c ma_turbo.c ma_bench.c ma_cpu_profile.c ma_cpu_affinity.c ma_environment.c ma_video.c ma_debug_hud.c ma_pixel_conv.c ma_audio.c ma_core.c ma_menu.c ma_menu_ach.c ma_menu_options.c ma_menu_states.c ma_screenshot.c ../common/map_alias.c ma_frontend_opts.c ma_runframe.c ma_present.c ma_core_progress.c \
         ma_opts_schema.c ma_opts_dump.c ../common/cjson/cJSON.c \
         ../common/utils.c ../common/file_ops.c ../common/proc_spawn.c ../common/archive_util.c $(CONFIG_SRCS) $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c ../common/notification.c ../common/emu_shortcuts.c ../common/arcade_names.c ../common/shot_link.c $(UI_COMPONENT_SRCS) $(PLATFORM_SRCS) ../netplay/netplay.c ../netplay/gbalink.c ../netplay/gbalink_conn.c ../netplay/gbalink_rfu_joybus.c ../netplay/gbalink_sio_lockstep.c ../netplay/gblink.c ../netplay/network_common.c ../netplay/netplay_helper.c ../netplay/core_netplay.c ../netplay/netplay_boot.c ../netplay/siolink.c ../netplay/siolink_proto.c ../netplay/gbalink_mode.c ../netplay/netplay_core_rules.c ../cores/gba_wifi_link/gwl_mode.c ../netplay-wizard/wiz_caps.c ../usblink/usblink_state.c

# RA support
ifneq (,$(filter $(PLATFORM),tg5040 tg5050))
# RA source files
SOURCE += ../common/http.c ../common/ra_badges.c ../common/ra_badge_path.c ../common/ra_offline.c ../common/ra_offline_net.c ../common/ra_hash_cache.c ../common/ra_hash_cdreader.c ra_integration.c ra_helpers.c ../common/chd_reader.c ../common/chd_tracks.c
endif

# Netplay WiFi (hotspot/AP) support.
# wifi_direct.c provides AP hosting and delegates client ops to the platform
# WiFi stack (common/wifi_wpa.c -> PLAT_wifi*), so it only builds on
# platforms that ship that stack.
ifneq (,$(filter $(PLATFORM),tg5040 tg5050))
SOURCE += ../netplay/wifi_direct.c
CFLAGS += -DHAS_WIFIMG
endif

# Opt-in Vulkan -> GLES zero-copy DMA-BUF bridge (tg5040 PowerVR & tg5050 Mali).
# Dormant unless NX_HWR_VULKAN=1 is set in the pak's launch.sh.
ifneq (,$(filter $(PLATFORM),tg5040 tg5050))
SOURCE += ma_vulkan.c ma_vulkan_slots.c
CFLAGS += -DNX_VULKAN_BRIDGE
endif

CC = $(CROSS_COMPILE)gcc
CFLAGS  += $(OPT) $(UI_CFLAGS)
CFLAGS  += $(INCDIR) -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\" -std=gnu99
LDFLAGS	 += $(UI_LDFLAGS) -L../../$(PLATFORM)/libmsettings -lmsettings -lsamplerate

ifeq ($(PROFILE), 1)
CFLAGS  += -pg
LDFLAGS += -pg
endif

ifeq ($(GPERFTOOLS), 1)
CFLAGS  += -g
LDFLAGS += -lprofiler
endif

# Rewind support
LDFLAGS  += -llz4

# SaveRAM support
LDFLAGS	 +=  -Llibretro-common -lsrm -lzip -lz
LDFLAGS +=  -lasound

# RA support: rcheevos and libchdr linking
ifneq (,$(filter $(PLATFORM),tg5040 tg5050))
LDFLAGS += -lrcheevos -lchdr
CFLAGS += -DRC_CLIENT_SUPPORTS_HASH -DHAS_CHEEVOS -DHAS_CHDR
endif

AR=$(CROSS_COMPILE)ar
ARFLAGS=rc

BUILD_DATE!=date +%Y.%m.%d
BUILD_HASH!=cat ../../hash.txt
CFLAGS += -DBUILD_DATE=\"${BUILD_DATE}\" -DBUILD_HASH=\"${BUILD_HASH}\"
BUILD_VERSION:=$(shell cat ../../version.txt 2>/dev/null)
ifneq (,$(BUILD_VERSION))
CFLAGS += -DBUILD_VERSION=\"$(BUILD_VERSION)\"
endif

ifneq (,$(filter $(PLATFORM),tg5040 tg5050))
# Platforms with RA support
all: clean pin-libretro-common libsrm.a rcheevos libchdr $(PREFIX_LOCAL)/include/msettings.h
	mkdir -p build/$(PLATFORM)
	cp -L $(PREFIX)/lib/libsamplerate.so.* build/$(PLATFORM)
	cp -L $(PREFIX)/lib/libsamplerate.so.0 build/$(PLATFORM)
	cp -L $(PREFIX)/lib/libzip.so.5 build/$(PLATFORM)
	cp -L $(PREFIX)/lib/libbz2.so.1.0 build/$(PLATFORM)
	cp -L $(PREFIX)/lib/liblzma.so.5 build/$(PLATFORM)
	cp -L $(PREFIX)/lib/libzstd.so.1 build/$(PLATFORM)
	cp -L $(PREFIX)/lib/liblz4.so.1 build/$(PLATFORM)
	cp -L libchdr/build/$(PLATFORM)/libchdr.so.0 build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)
endif

# pinned: unpinned master broke the build 2026-07-31 (upstream moved the
# deflate backends out of trans_stream_zlib.c into trans_stream_deflate.c);
# keep OBJECTS below in sync with this pin when bumping it
LIBRETRO_COMMON_COMMIT = 692124dbd8a0b2f5526b48f3bc2026421754e3c5

libretro-common:
	git clone https://github.com/libretro/libretro-common
	cd libretro-common && git checkout $(LIBRETRO_COMMON_COMMIT)

.PHONY: pin-libretro-common
pin-libretro-common: | libretro-common
	@sh ../cores/check-pin.sh $(CURDIR)/libretro-common $(LIBRETRO_COMMON_COMMIT)

rcheevos: rcheevos/Makefile $(PREFIX_LOCAL)/lib/librcheevos.a

# libchdr.Makefile doesn't rebuild a library that exists, so a checkout at another commit
# has to go rather than be moved to the pin
.PHONY: pin-libchdr
pin-libchdr: | libchdr/CMakeLists.txt
	@sh ../cores/check-pin.sh $(CURDIR)/libchdr $(LIBCHDR_COMMIT)

libchdr: libchdr/CMakeLists.txt pin-libchdr $(PREFIX_LOCAL)/lib/libchdr.so

rcheevos/Makefile:
	rm -rf rcheevos
	mkdir -p rcheevos
	cp rcheevos.Makefile rcheevos/Makefile

$(PREFIX_LOCAL)/lib/librcheevos.a:
	cp rcheevos.Makefile rcheevos/Makefile
	cd rcheevos && make build install PLATFORM=$(PLATFORM)

# the host tests and the desktop build read this too
LIBCHDR_COMMIT = 72db197125ab29f1ef3bec4066884ec0e10851c8

libchdr/CMakeLists.txt:
	rm -rf libchdr
	git clone https://github.com/rtissera/libchdr
	cd libchdr && git checkout -q $(LIBCHDR_COMMIT)
	cp libchdr.Makefile libchdr/Makefile

$(PREFIX_LOCAL)/lib/libchdr.so:
	cp libchdr.Makefile libchdr/Makefile
	cd libchdr && make build install PLATFORM=$(PLATFORM)
  
$(PREFIX_LOCAL)/include/msettings.h:
	cd ../../$(PLATFORM)/libmsettings && make

### libsrm stuff
OBJECTS = streams/rzip_stream.o streams/file_stream.o vfs/vfs_implementation.o file/file_path.o file/file_path_io.o compat/compat_strl.o time/rtime.o string/stdstring.o encodings/encoding_utf.o encodings/encoding_deflate.o streams/trans_stream.o streams/trans_stream_pipe.o streams/trans_stream_zlib.o streams/trans_stream_deflate.o

# no -flto here: the archive persists in the untracked libretro-common/ dir
# across toolchain-image upgrades, and LTO bytecode is GCC-version-locked —
# a stale libsrm.a then kills every minarch link with
# "bytecode stream ... generated with GCC compiler older than X"
$(OBJECTS) :
	cd libretro-common && $(CC) $(filter-out -flto,$(CFLAGS)) -DHAVE_ZLIB -c -o $@ $(subst .o,.c,$@) -I include/

libsrm.a: $(OBJECTS)
	cd libretro-common && $(AR) $(ARFLAGS) $@ $?

clean:
	rm -f $(PRODUCT)
	rm -f $(addprefix libretro-common/,$(OBJECTS)) libretro-common/libsrm.a
	rm -f $(OBJECTS) $(LIBRARY)
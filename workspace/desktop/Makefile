###########################################################
# Desktop (macOS host) build of nextui, for the NX Redux desktop app.
#
#   make -C workspace/desktop nextui
#     -> build/tg5040/nextui  build/tg5050/nextui
#
# Host clang + Homebrew SDL2 (sdl2-compat), SDL2_image, SDL2_ttf, sqlite3,
# libsamplerate. The source list is nextui's own (../all/nextui/sources.mk) minus
# the device platform.c, plus the desktop stubs in platform/. Every nextui/common
# file gets -DNX_DESKTOP and platform/nx_desktop.h force-included; the files in
# platform/ do not (they implement what that header redirects to).
###########################################################

WORKSPACE := $(abspath ..)
DESKTOP := $(WORKSPACE)/desktop
NEXTUI_DIR := $(WORKSPACE)/all/nextui
BUILD := $(DESKTOP)/build
PLATFORMS := tg5040 tg5050

CC := clang

# api.c also needs libsamplerate (<samplerate.h>) and zlib
DESKTOP_PKGS := sdl2 SDL2_image SDL2_ttf sqlite3 samplerate
DESKTOP_CFLAGS := $(shell pkg-config --cflags $(DESKTOP_PKGS) 2>/dev/null)
DESKTOP_LIBS := $(shell pkg-config --libs $(DESKTOP_PKGS) 2>/dev/null)
ifeq (,$(DESKTOP_LIBS))
DESKTOP_CFLAGS := -I/opt/homebrew/include -I/opt/homebrew/include/SDL2 -D_THREAD_SAFE
DESKTOP_LIBS := -L/opt/homebrew/lib -lSDL2 -lSDL2_image -lSDL2_ttf -lsqlite3 -lsamplerate
endif
DESKTOP_LIBS += -lz -lpthread -lm
# sdl.h includes SDL_opengl.h; macOS's GL is only compiled and linked against (the
# desktop build never creates a GL context), so silence its deprecation notices.
DESKTOP_CFLAGS += -DGL_SILENCE_DEPRECATION
DESKTOP_LIBS += -framework OpenGL
# api.c calls ALSA's snd_config_update_free_global only when present (a weak
# reference); leave it undefined, so it is NULL at run time
DESKTOP_LIBS += -Wl,-U,_snd_config_update_free_global

OPT ?= -O2 -g
BASE_CFLAGS := $(OPT) -Wall -std=gnu99 -MMD -MP -DUSE_SDL2 -DGL_GLEXT_PROTOTYPES -DNX_DESKTOP

# Device-only platform TUs dropped in desktop builds (replaced by desktop_platform.c).
DESKTOP_PLATFORM_DROP := \
	__desktop__/platform/platform.c \
	all/common/platform_common.c \
	all/common/wifi_wpa.c \
	all/common/bt_linux.c \
	all/common/alsa_config_watcher.c

# Video pipeline TUs: linked into nextui and desktop tools, dropped from musicplayerd.o
# so the background playback owner binds to the UI thread's single video context.
DESKTOP_VIDEO_SRCS := \
	all/common/video/vid_core.c \
	all/common/video/vid_compositor.c \
	all/common/video/vid_shaders.c \
	all/common/video/vid_hwr.c \
	all/common/video/vid_capture.c

# nextui's SOURCE list (paths relative to workspace/all/nextui), as workspace-relative paths
TARGET := nextui
UI_DIR := ../common/ui
PLATFORM := __desktop__
include $(NEXTUI_DIR)/../common/ui/ui.mk
include $(NEXTUI_DIR)/sources.mk
NEXTUI_SRCS := $(patsubst $(WORKSPACE)/%,%,$(abspath $(addprefix $(NEXTUI_DIR)/,$(SOURCE))))
NEXTUI_SRCS := $(filter-out $(DESKTOP_PLATFORM_DROP),$(NEXTUI_SRCS))
# straight into the binary instead of the device's libgametimedb.so
NEXTUI_SRCS += all/libgametimedb/gametimedb.c

# what nx_desktop.h redirects to, and the stand-ins for the device platform.c/libmsettings
DESKTOP_SRCS := desktop/platform/desktop_platform.c desktop/platform/desktop_msettings.c \
	desktop/platform/desktop_shell.c desktop/platform/desktop_bridge.c \
	desktop/platform/nxdesktop_shm.c

# librcheevos, from the minarch checkout: rcheevos.Makefile's SOURCES and flags
# (that Makefile needs a cross toolchain, so its list is read rather than included)
RC_MAKEFILE := $(WORKSPACE)/all/minarch/rcheevos.Makefile
RC_DIR := all/minarch/rcheevos/src
RC_SRCS := $(patsubst $$(SRCDIR)/%,$(RC_DIR)/src/%,$(shell grep -o '$$(SRCDIR)/[^ %\\]*\.c' $(RC_MAKEFILE)))
RC_CFLAGS := $(OPT) -std=gnu99 -MMD -MP -I$(WORKSPACE)/$(RC_DIR)/include -I$(WORKSPACE)/$(RC_DIR)/src \
	-I$(WORKSPACE)/all/minarch/libretro-common/include -DRC_DISABLE_LUA -DRC_CLIENT_SUPPORTS_HASH

# Git-ignored inputs the device build clones on demand; a fresh clone has neither, so
# the desktop build fetches them into the same places, at the same versions (read from
# minarch's Makefiles), with host git: rcheevos into all/minarch/rcheevos/src and
# libretro-common (formats/webp, formats/vp8 and headers) into all/minarch/libretro-common.
MINARCH_DIR := $(WORKSPACE)/all/minarch
RCHEEVOS_VERSION := $(shell sed -n 's/^RCHEEVOS_VERSION[ ?:]*=[ ]*//p' $(RC_MAKEFILE))
RCHEEVOS_URL := $(shell grep -o 'https://github.com/RetroAchievements/rcheevos[^ ;]*' $(RC_MAKEFILE) | head -1)
LRC_DIR := $(MINARCH_DIR)/libretro-common
LRC_COMMIT := $(shell sed -n 's/^LIBRETRO_COMMON_COMMIT[ ?:]*=[ ]*//p' $(MINARCH_DIR)/Makefile)
LRC_URL := $(shell grep -o 'https://github.com/libretro/libretro-common[^ ;]*' $(MINARCH_DIR)/Makefile | head -1)
LRC_STAMP := $(LRC_DIR)/include/retro_common_api.h
RC_STAMP := $(WORKSPACE)/$(RC_DIR)/include/rc_client.h
ifeq (,$(and $(RCHEEVOS_VERSION),$(RCHEEVOS_URL),$(LRC_COMMIT),$(LRC_URL)))
$(error could not read the rcheevos / libretro-common URL and version from $(RC_MAKEFILE) and $(MINARCH_DIR)/Makefile)
endif
# libchdr (RetroAchievements' CHD hashing), the git-ignored all/minarch/libchdr that
# minarch's "libchdr" rule clones (URL read from there). The device build clones the
# default branch unpinned; the desktop pins a commit so host builds are reproducible. Built with host cmake, out
# of tree into build/libchdr (static, bundled zlib/miniz like the device's
# -DWITH_SYSTEM_ZLIB=OFF), then merged into one build/libchdr.a.
LIBCHDR_DIR := $(MINARCH_DIR)/libchdr
LIBCHDR_URL := $(shell grep -o 'https://github.com/rtissera/libchdr[^ ;]*' $(MINARCH_DIR)/Makefile | head -1)
LIBCHDR_COMMIT := 47d794151b2b64f6aba60304e6480f4f5a2bc24b
LIBCHDR_STAMP := $(LIBCHDR_DIR)/CMakeLists.txt
LIBCHDR_LIB := $(BUILD)/libchdr.a
ifeq (,$(LIBCHDR_URL))
$(error could not read the libchdr URL from $(MINARCH_DIR)/Makefile)
endif
# libzip (RetroAchievements' zip prefetch), Homebrew, through pkg-config; checked
# (libzip-check) only when ratools is built
LIBZIP_CFLAGS := $(shell pkg-config --cflags libzip 2>/dev/null)
LIBZIP_LIBS := $(shell pkg-config --libs libzip 2>/dev/null)
# the release tag for http.c's User-Agent, as the ratools/scraper device Makefiles pass it
BUILD_VERSION := $(shell cat $(WORKSPACE)/version.txt 2>/dev/null)
VERSION_CFLAGS := $(if $(BUILD_VERSION),-DBUILD_VERSION=\"$(BUILD_VERSION)\")

.PHONY: all nextui tools shmprobe keymap paths app clean test fetch FORCE
all: nextui tools shmprobe keymap paths app
nextui: $(foreach p,$(PLATFORMS),$(BUILD)/$(p)/nextui)

# Host builds that read desktop_keys.h through defines.h ($(1) = platform): the
# wrapper platform.h ahead of the real one, and what they depend on
KEYS_CFLAGS = -I$(DESKTOP)/platform/$(1) -I$(WORKSPACE)/all/common -I$(WORKSPACE)/$(1)/platform $(DESKTOP_CFLAGS)
KEYS_DEPS = $(wildcard $(DESKTOP)/platform/*.h $(DESKTOP)/platform/$(1)/*.h) \
	$(WORKSPACE)/$(1)/platform/platform.h $(WORKSPACE)/all/common/defines.h
upper = $(shell echo $(1) | tr a-z A-Z)

# keymap.json for the desktop app (controller panel + key mapping), generated from
# desktop_keys.h's NXD_KEYS by tools/keymap_gen.c, one generator per platform
keymap: $(BUILD)/keymap.json
$(BUILD)/keymap.json: $(foreach p,$(PLATFORMS),$(BUILD)/keymap_gen_$(p))
	{ echo '['; first=1; for g in $^; do [ $$first = 1 ] || echo ','; first=0; $$g; done; echo ']'; } > $@.tmp
	mv $@.tmp $@

define KEYMAP_RULES
$(BUILD)/keymap_gen_$(1): $(DESKTOP)/tools/keymap_gen.c $(call KEYS_DEPS,$(1))
	@mkdir -p $$(dir $$@)
	$(CC) $(OPT) -Wall -std=gnu99 -DKEYMAP_$(call upper,$(1)) $(call KEYS_CFLAGS,$(1)) -o $$@ $$<
endef
$(foreach p,$(PLATFORMS),$(eval $(call KEYMAP_RULES,$(p))))

# dev/test stand-in for the app's side of the shm (tools/shmprobe.c); no SDL
shmprobe: $(BUILD)/shmprobe
$(BUILD)/shmprobe: $(DESKTOP)/tools/shmprobe.c $(DESKTOP)/platform/nxdesktop_shm.c $(DESKTOP)/platform/nxdesktop_shm.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -Wall -std=gnu99 -I$(DESKTOP)/platform -o $@ $(filter %.c,$^)

# per-instance path redirection, injected into nextui with DYLD_INSERT_LIBRARIES
# (platform/nxdesktop_paths.c); a plain dylib: no SDL, not force-included
paths: $(BUILD)/libnxdesktop_paths.dylib
$(BUILD)/libnxdesktop_paths.dylib: $(DESKTOP)/platform/nxdesktop_paths.c $(DESKTOP)/platform/nxdesktop_paths.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -Wall -std=gnu99 -I$(DESKTOP)/platform -dynamiclib \
		-install_name @rpath/libnxdesktop_paths.dylib -o $@ $< -lsqlite3

clean:
	rm -rf build

###########################################################
# Host unit tests: make -C workspace/desktop test
# Each test is tests/<name>.c plus the sources it needs. To add one: append
# <name> to TESTS and set <name>_SRCS (workspace-relative .c files) and, if needed,
# <name>_CFLAGS and <name>_DEPS (files it depends on but does not compile, eg. an
# #included .c). Shell tests are tests/<name>.sh, listed in SHELL_TESTS (run with bash;
# what they need built goes in SHELL_TEST_DEPS).
###########################################################
TESTS := test_desktop_shell test_bridge test_paths test_exec_wrap test_media_probe test_ffplay_stub test_desktop_msettings
SHELL_TESTS := test_sdcard test_paths_inject
SHELL_TEST_DEPS := $(BUILD)/libnxdesktop_paths.dylib
test_desktop_msettings_SRCS := desktop/platform/desktop_msettings.c
test_desktop_msettings_CFLAGS := -DPLATFORM_TG5050 -I$(WORKSPACE)/all/common
test_desktop_shell_SRCS := desktop/platform/desktop_shell.c
# desktop_shell.c #includes the pure path mapper
test_desktop_shell_DEPS := desktop/platform/nxdesktop_paths.c
test_bridge_SRCS := desktop/platform/nxdesktop_shm.c
# the mapper only, without the interposers
test_paths_SRCS := desktop/platform/nxdesktop_paths.c
test_paths_CFLAGS := -DNXDP_MAP_ONLY
# nx_desktop.h's exec / posix_spawn wrappers, also through the real common/proc_spawn.c
# (#included by the test, after nx_desktop.h)
test_exec_wrap_SRCS := desktop/platform/desktop_shell.c
test_exec_wrap_DEPS := desktop/platform/nxdesktop_paths.c all/common/proc_spawn.c
test_exec_wrap_CFLAGS := -I$(WORKSPACE)/all/common
# the Media Player's container-duration reader (no decoder; platform/stubs/)
test_media_probe_SRCS := desktop/platform/stubs/desktop_media_probe.c
# the Media Player's ffplay stand-in, against fake GFX/PAD/PWR in the test (tg5040 headers;
# the tool's include order; SDL for the surface only)
test_ffplay_stub_SRCS := desktop/platform/stubs/desktop_ffplay.c desktop/platform/stubs/desktop_media_probe.c
test_ffplay_stub_DEPS := all/mediaplayer/ffplay_engine.h
test_ffplay_stub_CFLAGS := -DUSE_SDL2 -DPLATFORM=\"tg5040\" -I$(DESKTOP)/platform/tg5040 -I$(WORKSPACE)/all/mediaplayer \
	-I$(WORKSPACE)/all/common -I$(WORKSPACE)/tg5040/platform -I$(WORKSPACE)/all/common/ui \
	-I$(WORKSPACE)/all/minarch/libretro-common/include \
	-I$(DESKTOP)/platform/stubs $(DESKTOP_CFLAGS) $(DESKTOP_LIBS)

TEST_BIN := $(BUILD)/tests
TEST_CFLAGS := $(OPT) -Wall -std=gnu99 -I$(DESKTOP)/platform

# test_keys is built once per platform, against that platform's wrapper platform.h
KEY_TESTS := $(addprefix test_keys_,$(PLATFORMS))

test: $(addprefix $(TEST_BIN)/,$(TESTS) $(KEY_TESTS)) $(SHELL_TEST_DEPS)
	@set -e; for t in $(filter $(TEST_BIN)/%,$^); do echo "== $$t"; $$t; done
	@set -e; for t in $(SHELL_TESTS); do echo "== $$t.sh"; bash $(DESKTOP)/tests/$$t.sh; done

# $(1) = test name
define TEST_RULES
$(TEST_BIN)/$(1): $(DESKTOP)/tests/$(1).c $$(addprefix $(WORKSPACE)/,$$($(1)_SRCS)) $(wildcard $(DESKTOP)/platform/*.h) \
		$$(addprefix $(WORKSPACE)/,$$($(1)_DEPS))
	@mkdir -p $$(dir $$@)
	$(CC) $(TEST_CFLAGS) $$($(1)_CFLAGS) -o $$@ \
		$$(filter-out $$(addprefix $(WORKSPACE)/,$$($(1)_DEPS)),$$(filter %.c,$$^))
endef
$(foreach t,$(TESTS),$(eval $(call TEST_RULES,$(t))))

# $(1) = platform
define KEY_TEST_RULES
$(TEST_BIN)/test_keys_$(1): $(DESKTOP)/tests/test_keys.c $(call KEYS_DEPS,$(1))
	@mkdir -p $$(dir $$@)
	$(CC) $(TEST_CFLAGS) -DTEST_$(call upper,$(1)) $(call KEYS_CFLAGS,$(1)) -o $$@ $$<
endef
$(foreach p,$(PLATFORMS),$(eval $(call KEY_TEST_RULES,$(p))))

# make fetch: both git-ignored source trees (each is also fetched on demand). Each is
# cloned into <dir>.tmp and moved into place once checked out, so an interrupted fetch
# leaves no half tree behind the stamp file.
fetch: $(RC_STAMP) $(LRC_STAMP) $(LIBCHDR_STAMP)

# rcheevos at RCHEEVOS_VERSION, laid out like rcheevos.Makefile's "clone" (+ its Makefile
# copied in as the device build's rcheevos/Makefile rule does, so that build reuses it)
$(RC_STAMP):
	@command -v git >/dev/null || { echo "git is needed to fetch rcheevos: xcode-select --install"; exit 1; }
	@if [ -e $(WORKSPACE)/$(RC_DIR) ]; then echo "$(WORKSPACE)/$(RC_DIR) exists but has no include/rc_client.h: remove it and run make again"; exit 1; fi
	@if [ -e $(WORKSPACE)/$(RC_DIR).tmp ]; then echo "$(WORKSPACE)/$(RC_DIR).tmp is left from an interrupted fetch: remove it and run make again"; exit 1; fi
	git clone $(RCHEEVOS_URL) $(WORKSPACE)/$(RC_DIR).tmp
	git -C $(WORKSPACE)/$(RC_DIR).tmp checkout -q $(RCHEEVOS_VERSION)
	mv $(WORKSPACE)/$(RC_DIR).tmp $(WORKSPACE)/$(RC_DIR)
	[ -f $(MINARCH_DIR)/rcheevos/Makefile ] || cp $(RC_MAKEFILE) $(MINARCH_DIR)/rcheevos/Makefile

# libretro-common at LIBRETRO_COMMON_COMMIT, like minarch's "libretro-common" rule
$(LRC_STAMP):
	@command -v git >/dev/null || { echo "git is needed to fetch libretro-common: xcode-select --install"; exit 1; }
	@if [ -e $(LRC_DIR) ]; then echo "$(LRC_DIR) exists but has no include/retro_common_api.h: remove it and run make again"; exit 1; fi
	@if [ -e $(LRC_DIR).tmp ]; then echo "$(LRC_DIR).tmp is left from an interrupted fetch: remove it and run make again"; exit 1; fi
	git clone $(LRC_URL) $(LRC_DIR).tmp
	git -C $(LRC_DIR).tmp checkout -q $(LRC_COMMIT)
	mv $(LRC_DIR).tmp $(LRC_DIR)

# libchdr at LIBCHDR_COMMIT, where minarch's "libchdr" rule clones it (an existing
# checkout, eg. the device build's, is reused as is)
$(LIBCHDR_STAMP):
	@command -v git >/dev/null || { echo "git is needed to fetch libchdr: xcode-select --install"; exit 1; }
	@if [ -e $(LIBCHDR_DIR) ]; then echo "$(LIBCHDR_DIR) exists but has no CMakeLists.txt: remove it and run make again"; exit 1; fi
	@if [ -e $(LIBCHDR_DIR).tmp ]; then echo "$(LIBCHDR_DIR).tmp is left from an interrupted fetch: remove it and run make again"; exit 1; fi
	git clone $(LIBCHDR_URL) $(LIBCHDR_DIR).tmp
	git -C $(LIBCHDR_DIR).tmp checkout -q $(LIBCHDR_COMMIT)
	mv $(LIBCHDR_DIR).tmp $(LIBCHDR_DIR)

# The checkout's HEAD, rewritten only when it changes, so libchdr.a is rebuilt after the
# checkout moves (eg. a device build's unpinned clone replaced it). A HEAD other than
# LIBCHDR_COMMIT is built as is, with a warning.
LIBCHDR_HEAD := $(BUILD)/libchdr.head
$(LIBCHDR_HEAD): FORCE | $(LIBCHDR_STAMP)
	@mkdir -p $(@D)
	@h=$$(git -C $(LIBCHDR_DIR) rev-parse HEAD 2>/dev/null || echo unknown); \
	if [ "$$h" != "$(LIBCHDR_COMMIT)" ]; then \
		echo "warning: $(LIBCHDR_DIR) is at $$h, not the pinned LIBCHDR_COMMIT $(LIBCHDR_COMMIT); building it as is (remove that folder and run make to fetch the pin)" >&2; \
	fi; \
	[ "$$(cat $@ 2>/dev/null)" = "$$h" ] || echo "$$h" > $@
FORCE:

# static libchdr + its bundled lzma/miniz/zstd, merged into one archive (host cmake;
# the generated Makefiles run as a sub-make, so they share this make's -j)
$(LIBCHDR_LIB): $(LIBCHDR_HEAD) | $(LIBCHDR_STAMP)
	@command -v cmake >/dev/null || { echo "cmake is needed to build libchdr: brew install cmake"; exit 1; }
	cmake -S $(LIBCHDR_DIR) -B $(BUILD)/libchdr -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
		-DCHDR_WANT_TESTS=OFF -DWITH_SYSTEM_ZLIB=OFF -DCMAKE_OSX_ARCHITECTURES=arm64 >/dev/null
	$(MAKE) -C $(BUILD)/libchdr chdr-static chdr-lzma miniz zstd
	@rm -f $@
	libtool -static -o $@ $$(find $(BUILD)/libchdr -name '*.a' | sort)

# nextui's libretro-common sources (rwebp.c, rvp8.c) and the rcheevos sources appear
# once their tree is fetched
$(addprefix $(WORKSPACE)/,$(filter all/minarch/libretro-common/%,$(NEXTUI_SRCS))): | $(LRC_STAMP) ;
$(addprefix $(WORKSPACE)/,$(RC_SRCS)): | $(RC_STAMP) ;

# $(1) = platform
define PLATFORM_RULES
$(1)_OBJ := $(BUILD)/$(1)/obj
# the wrapper platform.h comes before the real platform dir
$(1)_INC := -I$(DESKTOP)/platform/$(1) -I$(NEXTUI_DIR) -I$(WORKSPACE)/all/common \
	-I$(WORKSPACE)/$(1)/platform -I$(WORKSPACE)/all/libgametimedb \
	-I$(WORKSPACE)/all/minarch/libretro-common/include -I$(WORKSPACE)/all/common/ui \
	-I$(BUILD)/$(1)/include
# (ahead of the pkg-config dirs: on a case-insensitive disk "sdl.h" would match SDL2/SDL.h)
$(1)_CFLAGS := $(BASE_CFLAGS) -DPLATFORM=\"$(1)\" $$($(1)_INC) $(DESKTOP_CFLAGS)

$(1)_NEXTUI_OBJS := $$(patsubst %.c,$$($(1)_OBJ)/%.o,$(NEXTUI_SRCS))
$(1)_DESKTOP_OBJS := $$(patsubst %.c,$$($(1)_OBJ)/%.o,$(DESKTOP_SRCS))
$(1)_RC_OBJS := $$(patsubst %.c,$$($(1)_OBJ)/%.o,$(RC_SRCS))

# <rcheevos/...> headers, laid out like the device's PREFIX_LOCAL/include/rcheevos
$(BUILD)/$(1)/include/rcheevos: | $(RC_STAMP)
	mkdir -p $(BUILD)/$(1)/include
	ln -sfn $(WORKSPACE)/$(RC_DIR)/include $$@

$$($(1)_NEXTUI_OBJS): $$($(1)_OBJ)/%.o: $(WORKSPACE)/%.c | $(BUILD)/$(1)/include/rcheevos $(LRC_STAMP)
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -include $(DESKTOP)/platform/nx_desktop.h -c -o $$@ $$<

# PLATFORM_TG5040 / PLATFORM_TG5050 select the per-platform stubs (these files only)
$$($(1)_DESKTOP_OBJS): $$($(1)_OBJ)/%.o: $(WORKSPACE)/%.c
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -DPLATFORM_$(call upper,$(1)) -c -o $$@ $$<

$$($(1)_RC_OBJS): $$($(1)_OBJ)/%.o: $(WORKSPACE)/%.c | $(RC_STAMP) $(LRC_STAMP)
	@mkdir -p $$(dir $$@)
	$(CC) $(RC_CFLAGS) -c -o $$@ $$<

$(BUILD)/$(1)/librcheevos.a: $$($(1)_RC_OBJS)
	@rm -f $$@
	ar rcs $$@ $$^

$(BUILD)/$(1)/nextui: $$($(1)_NEXTUI_OBJS) $$($(1)_DESKTOP_OBJS) $(BUILD)/$(1)/librcheevos.a
	$(CC) -o $$@ $$($(1)_NEXTUI_OBJS) $$($(1)_DESKTOP_OBJS) $(BUILD)/$(1)/librcheevos.a $(DESKTOP_LIBS)

-include $$($(1)_NEXTUI_OBJS:.o=.d) $$($(1)_DESKTOP_OBJS:.o=.d) $$($(1)_RC_OBJS:.o=.d)
endef

$(foreach p,$(PLATFORMS),$(eval $(call PLATFORM_RULES,$(p))))

###########################################################
# Tools (Tools/<X>.pak), built like nextui: build/<plat>/tools/<name>
#
#   $(eval $(call DESKTOP_TOOL,<name>,<dir>,<extra libs>,<extra -I dirs>))
#
# <dir> is the tool's workspace-relative source dir (all/settings). Its source list is
# <dir>/sources.mk (the device Makefile includes the same file), read with TARGET,
# PLATFORM, COMMON_PATH, PLATFORM_PATH and UI_DIR set the way the device Makefiles set
# them, so its paths are relative to <dir>. The device platform/platform.c is dropped;
# the desktop stand-ins and common/generic_video.c (which the device platform.c
# #includes) are linked instead. <extra -I dirs> are relative to <dir> as well (the
# device Makefile's INCDIR additions, eg. ../minarch). Optional, set before the call:
#   <name>_TARGET   the device TARGET when it is not <name> (emu-options: options)
#   <name>_SRCS     more workspace-relative .c files (eg. desktop-only stubs)
#   <name>_DROP     workspace-relative .c files of the list to leave out
#   <name>_CFLAGS   more compiler flags
#   <name>_RC := 1  link librcheevos (and its <rcheevos/...> headers)
#   <name>_ORDER    order-only prerequisites of its objects (eg. a fetched header tree)
#   <name>_LINK     more files to link (and build first), eg. build/libchdr.a
#   <name>_CFLAGS_<plat>, <name>_LINK_<plat>   the same, for one platform only
# Every tool source gets -DNX_DESKTOP and nx_desktop.h force-included, like nextui's.
# Objects go to build/<plat>/tools-obj/<name>/, not shared with nextui's (each tool
# compiles the common files with its own include order, as on the device).
###########################################################
TOOLS :=

# $(1) = name, $(2) = dir, $(3) = extra libs, $(4) = extra -I dirs
define DESKTOP_TOOL
TOOLS += $(1)
$(1)_TARGET ?= $(1)
TARGET := $$($(1)_TARGET)
PLATFORM := __desktop__
COMMON_PATH := ../common
PLATFORM_PATH := ../../__desktop__
UI_DIR := ../common/ui
SOURCE :=
include $(WORKSPACE)/$(2)/sources.mk
$(1)_ALL_SRCS := $$(patsubst $(WORKSPACE)/%,%,$$(abspath $$(addprefix $(WORKSPACE)/$(2)/,$$(SOURCE))))
$(1)_TOOL_SRCS := $$(filter-out $(DESKTOP_PLATFORM_DROP) $$($(1)_DROP),$$($(1)_ALL_SRCS)) $$($(1)_SRCS)
$(1)_DIR := $(2)
$(1)_LIBS := $(3)
$(1)_INCS := $(addprefix -I$(WORKSPACE)/$(2)/,$(4))
$$(foreach p,$(PLATFORMS),$$(eval $$(call TOOL_PLATFORM_RULES,$(1),$$(p))))
endef

# $(1) = tool name, $(2) = platform
define TOOL_PLATFORM_RULES
$(1)_$(2)_OBJ := $(BUILD)/$(2)/tools-obj/$(1)
# the wrapper platform.h first, then the tool's own dir (the device's -I.)
$(1)_$(2)_CFLAGS := $(BASE_CFLAGS) -DPLATFORM=\"$(2)\" -I$(DESKTOP)/platform/$(2) -I$(WORKSPACE)/$$($(1)_DIR) \
	-I$(WORKSPACE)/all/common -I$(WORKSPACE)/$(2)/platform $$($(1)_INCS) \
	-I$(WORKSPACE)/all/minarch/libretro-common/include -I$(WORKSPACE)/all/common/ui \
	-I$(BUILD)/$(2)/include $$($(1)_CFLAGS) $$($(1)_CFLAGS_$(2)) $(DESKTOP_CFLAGS)
$(1)_$(2)_OBJS := $$(patsubst %.c,$$($(1)_$(2)_OBJ)/%.o,$$($(1)_TOOL_SRCS))
$(1)_$(2)_RCLIB := $$(if $$($(1)_RC),$(BUILD)/$(2)/librcheevos.a)

$$($(1)_$(2)_OBJS): $$($(1)_$(2)_OBJ)/%.o: $(WORKSPACE)/%.c | $$(if $$($(1)_RC),$(BUILD)/$(2)/include/rcheevos) $(LRC_STAMP) $$($(1)_ORDER)
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_$(2)_CFLAGS) -include $(DESKTOP)/platform/nx_desktop.h -c -o $$@ $$<

$(BUILD)/$(2)/tools/$(1): $$($(1)_$(2)_OBJS) $$($(2)_DESKTOP_OBJS) $$($(1)_$(2)_RCLIB) $$($(1)_LINK) $$($(1)_LINK_$(2))
	@mkdir -p $$(dir $$@)
	$(CC) -o $$@ $$($(1)_$(2)_OBJS) $$($(2)_DESKTOP_OBJS) $$($(1)_$(2)_RCLIB) $$($(1)_LINK) $$($(1)_LINK_$(2)) $$($(1)_LIBS) $(DESKTOP_LIBS)

-include $$($(1)_$(2)_OBJS:.o=.d)
endef

# Settings.pak (settings.elf)
$(eval $(call DESKTOP_TOOL,settings,all/settings,,))

# Image Viewer.pak (imageviewer.elf)
$(eval $(call DESKTOP_TOOL,imageviewer,all/imageviewer,,))

# Game Tracker.pak (gametime.elf): libgametimedb compiled in (as nextui's), not the
# device's libgametimedb.so; sqlite3 comes with DESKTOP_LIBS
gametime_SRCS := all/libgametimedb/gametimedb.c
$(eval $(call DESKTOP_TOOL,gametime,all/gametime,,../libgametimedb))

# Emulator Settings.pak (options.elf); the EMU_OVL_* limits are the device Makefile's
emu-options_TARGET := options
emu-options_CFLAGS := -DEMU_OVL_MAX_SECTIONS=32 -DEMU_OVL_MAX_ITEMS=64 -DEMU_OVL_MAX_DESC=512
$(eval $(call DESKTOP_TOOL,emu-options,all/emu-options,,../settings))

# RetroAchievements.pak (ratools.elf): the device Makefile's defines and -I dirs;
# librcheevos as nextui's, libchdr built from the fetched checkout, Homebrew libzip
ratools_RC := 1
ratools_CFLAGS := -DRC_CLIENT_SUPPORTS_HASH -DHAS_CHDR -I$(LIBCHDR_DIR)/include $(LIBZIP_CFLAGS) $(VERSION_CFLAGS)
ratools_ORDER := $(LIBCHDR_STAMP) libzip-check
ratools_LINK := $(LIBCHDR_LIB)
$(eval $(call DESKTOP_TOOL,ratools,all/ratools,$(LIBZIP_LIBS),../settings))

# (the recipe, and so the $(error), is only expanded when ratools is built)
.PHONY: libzip-check
libzip-check:
	$(if $(shell pkg-config --exists libzip 2>/dev/null && echo y),,$(error libzip not found through pkg-config (needed for RetroAchievements): brew install pkg-config libzip))
	@:

# Xtras.pak (extras.elf)
$(eval $(call DESKTOP_TOOL,extras,all/extras,,))

# Artwork Manager.pak (scraper.elf); the ScreenScraper dev credentials only when the
# git-ignored ss_credentials.h is there, as the device Makefile does
scraper_CFLAGS := $(VERSION_CFLAGS) $(if $(wildcard $(WORKSPACE)/all/scraper/ss_credentials.h),-DHAVE_SS_CREDENTIALS)
$(eval $(call DESKTOP_TOOL,scraper,all/scraper,,../settings))

# Device Sync.pak (sync.elf)
$(eval $(call DESKTOP_TOOL,sync,all/sync,,../usblink ../netplay))

# Music Player.pak (musicplayer.elf), UI only: no audio output. The playback owner
# (musicplayerd.elf on the device, its own process) is DAEMON_SOURCE prelinked with
# `ld -r` into build/<plat>/tools-obj/musicplayerd.o, where every symbol but
# musicplayerd_main is made local, so its copies of player.c, radio.c, api.c, ... keep
# their own state next to the UI's (as two processes would); what it leaves undefined
# (the desktop platform stand-ins, msettings, SDL, opus, fdk-aac) binds to the UI
# binary's. platform/stubs/desktop_music.c runs it on a thread (SDL dummy audio
# driver, socket in the instance tmp); platform/stubs/fdk_aac_stub.c stands in for
# libfdk-aac (a silent decoder: AAC frames come out as silence). The flags and -I dirs
# are the device Makefile's.
MUSIC_DIR := $(WORKSPACE)/all/musicplayer
comma := ,
# the device Makefile's wildcard, relative to all/musicplayer (sources.mk uses it)
MBEDTLS_SRC := $(patsubst $(WORKSPACE)/all/%,../%,$(wildcard $(WORKSPACE)/all/include/mbedtls_lib/*.c))
# the opus archive (OPUS_ALL_SRC from sources.mk, built below with the device's
# OPUS_CFLAGS / OPUS_INCDIR, apart from the rest)
MUSIC_OPUS_LIB := $(BUILD)/libmusicopus.a
NXD_OPUS_ROOT := $(MUSIC_DIR)/

# musicplayer_compat.h: st_mtim, pthread_mutex_timedlock (glibc names macOS lacks)
musicplayer_CFLAGS := -DMUSIC_UI_BUILD -include $(DESKTOP)/platform/stubs/musicplayer_compat.h -DMBEDTLS_CONFIG_FILE='<mbedtls_config.h>' -DOPUS_BUILD -DHAVE_LRINTF -DOP_DISABLE_HTTP -DOP_DISABLE_FLOAT_API
musicplayer_CFLAGS_tg5040 := -DPLATFORM_TG5040
musicplayer_CFLAGS_tg5050 := -DPLATFORM_TG5050
musicplayer_SRCS := desktop/platform/stubs/desktop_music.c desktop/platform/stubs/fdk_aac_stub.c
musicplayer_LINK := $(MUSIC_OPUS_LIB)
musicplayer_LINK_tg5040 := $(BUILD)/tg5040/tools-obj/musicplayerd.o
musicplayer_LINK_tg5050 := $(BUILD)/tg5050/tools-obj/musicplayerd.o
# -dead_strip: the device links the UI with --gc-sections, which drops radio.c's unused
# player/decoder paths (Player_*, drmp3dec_* live only in the owner)
$(eval $(call DESKTOP_TOOL,musicplayer,all/musicplayer,-Wl$(comma)-dead_strip,../settings audio ../include ../include/mbedtls_lib include/yxml include/libogg include/libopus/include include/opusfile/include include/fdk_aac))
# DAEMON_SOURCE, read by the call above from the same sources.mk
MUSICD_SRCS := $(filter-out $(DESKTOP_PLATFORM_DROP) $(DESKTOP_VIDEO_SRCS),$(patsubst $(WORKSPACE)/%,%,$(abspath $(addprefix $(MUSIC_DIR)/,$(DAEMON_SOURCE)))))
# OPUS_ALL_SRC, also from sources.mk (absolute through NXD_OPUS_ROOT)
MUSIC_OPUS_SRCS := $(patsubst $(MUSIC_DIR)/%,%,$(OPUS_ALL_SRC))
ifeq (,$(filter include/libopus/src/%,$(MUSIC_OPUS_SRCS)))
$(error no libopus sources found through OPUS_ALL_SRC in $(MUSIC_DIR)/sources.mk)
endif
MUSIC_OPUS_CFLAGS := $(OPT) -fomit-frame-pointer -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINTF -DOP_DISABLE_HTTP -DOP_DISABLE_FLOAT_API -std=gnu99 -w \
	$(addprefix -I$(MUSIC_DIR)/,include/libogg include/libopus/include include/opusfile/include include/libopus \
		include/libopus/src include/libopus/celt include/libopus/silk include/libopus/silk/float)
MUSIC_OPUS_OBJS := $(patsubst %.c,$(BUILD)/musicplayer-opus/%.o,$(MUSIC_OPUS_SRCS))
$(MUSIC_OPUS_OBJS): $(BUILD)/musicplayer-opus/%.o: $(MUSIC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(MUSIC_OPUS_CFLAGS) -c -o $@ $<
$(MUSIC_OPUS_LIB): $(MUSIC_OPUS_OBJS)
	@rm -f $@
	ar rcs $@ $^

# $(1) = platform: the owner's objects (the UI's flags) and the prelinked object.
# -fno-common: Apple clang still emits tentative definitions (api.c's `GFX_Fonts font;`,
# THEME_COLOR*, lights*, ...) as common symbols, which `ld -r -exported_symbol` leaves
# global, so the final link would merge them with the UI's copies; as real definitions
# they become local like the rest.
define MUSICD_RULES
musicd_$(1)_OBJS := $$(patsubst %.c,$(BUILD)/$(1)/tools-obj/musicplayerd/%.o,$(MUSICD_SRCS))
$$(musicd_$(1)_OBJS): $(BUILD)/$(1)/tools-obj/musicplayerd/%.o: $(WORKSPACE)/%.c | $(LRC_STAMP)
	@mkdir -p $$(dir $$@)
	$(CC) $$(filter-out -DMUSIC_UI_BUILD,$$(musicplayer_$(1)_CFLAGS)) -fno-common -include $(DESKTOP)/platform/nx_desktop.h -c -o $$@ $$<
$(BUILD)/$(1)/tools-obj/musicplayerd.o: $$(musicd_$(1)_OBJS)
	ld -r -arch arm64 -exported_symbol _musicplayerd_main -o $$@ $$^
	@syms=$$$$(nm -gU $$@) || { echo "$$@: nm failed"; rm -f $$@; exit 1; }; \
		echo "$$$$syms" | awk '$$$$3 == "_musicplayerd_main" {f = 1} END {exit !f}' || \
			{ echo "$$@: _musicplayerd_main is not exported"; rm -f $$@; exit 1; }; \
		extra=$$$$(echo "$$$$syms" | awk '$$$$3 != "_musicplayerd_main" {print $$$$3}'); \
		if [ -n "$$$$extra" ]; then echo "$$@: global symbols besides _musicplayerd_main: $$$$extra"; rm -f $$@; exit 1; fi
-include $$(musicd_$(1)_OBJS:.o=.d)
endef
$(foreach p,$(PLATFORMS),$(eval $(call MUSICD_RULES,$(p))))

# Media Player.pak (mediaplayer.elf), UI only: no decoding, no audio. The device's
# ffplay_engine.c forks the patched ffplay (SYSTEM/shared/bin/ffplay, FFmpeg 6.1), which
# takes over the screen and draws its own OSD; it is dropped here and
# platform/stubs/desktop_ffplay.c stands in, in-process: a placeholder picture under
# ffplay's OSD (title, time, PAUSED, progress bar), its controls, a real-time clock from
# the resume position and the container's duration (platform/stubs/desktop_media_probe.c).
# The flags and -I dirs are the device Makefile's; MBEDTLS_SRC is the one set above.
mediaplayer_CFLAGS := -I$(DESKTOP)/platform/stubs
mediaplayer_DROP := all/mediaplayer/ffplay_engine.c
mediaplayer_SRCS := desktop/platform/stubs/desktop_ffplay.c desktop/platform/stubs/desktop_media_probe.c
$(eval $(call DESKTOP_TOOL,mediaplayer,all/mediaplayer,,../include))

TOOL_BINS := $(foreach t,$(TOOLS),$(foreach p,$(PLATFORMS),$(BUILD)/$(p)/tools/$(t)))
tools: $(TOOL_BINS)

###########################################################
# Swift app core tests (no XCTest without Xcode: a plain executable with asserts)
#   make -C workspace/desktop app-test       fake nextui binaries
#   make -C workspace/desktop app-real-test  the real build/tg5040/nextui on
#                                            APP_REAL_SD (a Prepare'd SD folder)
# nxdesktop_shm.c is built with clang into a static lib (swiftc compiles no C) and
# imported through app/Bridging.h. Swift 6 language mode (strict concurrency).
###########################################################
APP_DIR := $(DESKTOP)/app
# the UI-free core; App/ContentView/... are not part of the tests
APP_CORE_SWIFT := $(addprefix $(APP_DIR)/,Devices.swift DisplayMath.swift SharedScreen.swift LaunchLoop.swift Tools.swift ScriptRunner.swift ButtonState.swift)
APP_TEST_SWIFT := $(wildcard $(APP_DIR)/tests/*.swift)
SWIFTC := swiftc
SWIFT_FLAGS := -swift-version 6 -import-objc-header $(APP_DIR)/Bridging.h -I$(DESKTOP)/platform
# not under /tmp: Launch refuses /tmp folders (the paths dylib remaps /tmp per instance);
# the per-user temp dir (/var/folders/.../T) is not remapped
APP_REAL_SD ?= $(patsubst %/,%,$(shell getconf DARWIN_USER_TEMP_DIR))/nxdesktop-prep-test

$(BUILD)/app/libnxds_shm.a: $(DESKTOP)/platform/nxdesktop_shm.c $(DESKTOP)/platform/nxdesktop_shm.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -Wall -std=gnu99 -mmacosx-version-min=14.0 -I$(DESKTOP)/platform -c -o $(BUILD)/app/nxdesktop_shm.o $<
	@rm -f $@
	ar rcs $@ $(BUILD)/app/nxdesktop_shm.o

$(TEST_BIN)/app_tests: $(APP_CORE_SWIFT) $(APP_TEST_SWIFT) $(APP_DIR)/Bridging.h $(BUILD)/app/libnxds_shm.a
	@mkdir -p $(dir $@)
	$(SWIFTC) -Onone -g $(SWIFT_FLAGS) -o $@ $(APP_CORE_SWIFT) $(APP_TEST_SWIFT) $(BUILD)/app/libnxds_shm.a

# the reap test's stand-in nextui (a copy of a platform binary like /bin/sleep gets killed)
$(TEST_BIN)/sleeper: $(DESKTOP)/tests/sleeper.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -Wall -o $@ $<

.PHONY: app-test app-real-test
app-test: $(TEST_BIN)/app_tests $(TEST_BIN)/sleeper $(BUILD)/keymap.json $(BUILD)/libnxdesktop_paths.dylib
	NXDESKTOP_BUILD=$(BUILD) $<

app-real-test: $(TEST_BIN)/app_tests $(BUILD)/tg5040/nextui $(BUILD)/libnxdesktop_paths.dylib
	NXDESKTOP_BUILD=$(BUILD) $< --real $(APP_REAL_SD) $(TEST_BIN)/real-frame.png

###########################################################
# The app: make -C workspace/desktop app -> build/NX Redux Desktop.app
# Contents/MacOS/NXReduxDesktop (core + UI Swift, Swift 6 mode) and, in
# Contents/Resources, everything it runs: <plat>/nextui, <plat>/tools/<tool>, libnxdesktop_paths.dylib,
# keymap.json, sdcard.sh, import-card.sh and repo_root (this checkout's absolute path,
# passed to the scripts as their <repo_root>: the bundle copies can't find the repo by
# relative path). nextui keeps its absolute /opt/homebrew dylib paths. Ad-hoc signed,
# no hardened runtime. NXDESKTOP_RESOURCES=<dir> makes the app use another dir.
###########################################################
APP_NAME := NX Redux Desktop
APP_BUNDLE := $(BUILD)/$(APP_NAME).app
APP_EXE := $(BUILD)/app/NXReduxDesktop
APP_UI_SWIFT := $(filter-out $(APP_CORE_SWIFT),$(wildcard $(APP_DIR)/*.swift))
APP_STAMP := $(BUILD)/app/bundle.stamp
APP_RESOURCES := $(foreach p,$(PLATFORMS),$(BUILD)/$(p)/nextui) $(TOOL_BINS) $(BUILD)/libnxdesktop_paths.dylib \
	$(BUILD)/keymap.json $(DESKTOP)/sdcard.sh $(DESKTOP)/import-card.sh
REPO_ROOT := $(abspath $(WORKSPACE)/..)

app: $(APP_STAMP)

$(APP_EXE): $(APP_CORE_SWIFT) $(APP_UI_SWIFT) $(APP_DIR)/Bridging.h $(BUILD)/app/libnxds_shm.a
	@mkdir -p $(dir $@)
	$(SWIFTC) -O $(SWIFT_FLAGS) -target arm64-apple-macos14.0 -parse-as-library -o $@ \
		$(APP_CORE_SWIFT) $(APP_UI_SWIFT) $(BUILD)/app/libnxds_shm.a

$(APP_STAMP): $(APP_EXE) $(APP_DIR)/Info.plist $(APP_RESOURCES)
	rm -rf "$(APP_BUNDLE)"
	mkdir -p "$(APP_BUNDLE)/Contents/MacOS" $(foreach p,$(PLATFORMS),"$(APP_BUNDLE)/Contents/Resources/$(p)/tools")
	cp $(APP_DIR)/Info.plist "$(APP_BUNDLE)/Contents/Info.plist"
	cp $(APP_EXE) "$(APP_BUNDLE)/Contents/MacOS/NXReduxDesktop"
	$(foreach p,$(PLATFORMS),cp $(BUILD)/$(p)/nextui "$(APP_BUNDLE)/Contents/Resources/$(p)/nextui";)
	$(foreach p,$(PLATFORMS),$(foreach t,$(TOOLS),cp $(BUILD)/$(p)/tools/$(t) "$(APP_BUNDLE)/Contents/Resources/$(p)/tools/$(t)";))
	cp $(BUILD)/libnxdesktop_paths.dylib $(BUILD)/keymap.json "$(APP_BUNDLE)/Contents/Resources/"
	cp $(DESKTOP)/sdcard.sh $(DESKTOP)/import-card.sh "$(APP_BUNDLE)/Contents/Resources/"
	printf '%s\n' "$(REPO_ROOT)" > "$(APP_BUNDLE)/Contents/Resources/repo_root"
	codesign -s - --force --deep "$(APP_BUNDLE)"
	touch $@

###########################################################
# Supported platforms
SUPPORTED_PLATFORMS = tg5040 tg5050
DEFAULT_PLATFORM = tg5040

# Set platform from environment or default
ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
PLATFORM=$(DEFAULT_PLATFORM)
endif

# Validate platform
ifeq (,$(filter $(PLATFORM),$(SUPPORTED_PLATFORMS)))
$(error Invalid PLATFORM '$(PLATFORM)'. Supported: $(SUPPORTED_PLATFORMS))
endif

# Validate cross-compiler
ifeq (,$(CROSS_COMPILE))
$(error Missing CROSS_COMPILE for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

TARGET = musicplayer
SERVICE_TARGET = musicplayerd
CTL_TARGET = musicplayerctl
include ../common/ui/ui.mk
INCDIR = -I. -I./audio -I../common/ -I../../$(PLATFORM)/platform/ -I../minarch/libretro-common/include
INCDIR += $(UI_INCDIR)
INCDIR += -I../include -I../include/mbedtls_lib -I./include/yxml
INCDIR += -I./include/libogg -I./include/libopus/include -I./include/opusfile/include

# mbedTLS source files (for HTTPS support)
MBEDTLS_SRC = $(wildcard ../include/mbedtls_lib/*.c)

# Opus/OGG library sources: OPUS_ALL_SRC in sources.mk (NXD_OPUS_ROOT is only the
# desktop build's; cleared here so no environment variable can move the device sources)
NXD_OPUS_ROOT :=

# Opus-specific include paths and flags (isolated to avoid API.h conflicts with project)
OPUS_INCDIR = -I./include/libogg -I./include/libopus/include -I./include/opusfile/include \
              -I./include/libopus -I./include/libopus/src -I./include/libopus/celt \
              -I./include/libopus/silk -I./include/libopus/silk/float
OPUS_CFLAGS = -O2 -fomit-frame-pointer -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINTF \
              -DOP_DISABLE_HTTP -DOP_DISABLE_FLOAT_API -std=gnu99

include sources.mk

CC = $(CROSS_COMPILE)gcc

# Daemon / service flags (also read by scripts/tests/test-music-service-e2e.sh via `make --eval`)
MY_CFLAGS = -O2 -fomit-frame-pointer
MY_CFLAGS += -DMBEDTLS_CONFIG_FILE='<mbedtls_config.h>'
MY_CFLAGS += -DOPUS_BUILD -DHAVE_LRINTF -DOP_DISABLE_HTTP -DOP_DISABLE_FLOAT_API
MY_CFLAGS += $(INCDIR) -DPLATFORM=\"$(PLATFORM)\" -DPLATFORM_$(shell echo $(PLATFORM) | tr a-z A-Z) -ffunction-sections -fdata-sections -std=gnu99
MY_CFLAGS += -DUSE_SDL2 -DUSE_GLES -DGL_GLEXT_PROTOTYPES
MY_CFLAGS += -I$(PREFIX)/include -I$(PREFIX_LOCAL)/include -I./include/fdk_aac
MY_CFLAGS += -I../../$(PLATFORM)/libmsettings

MY_LDFLAGS = -L$(PREFIX)/lib -L$(PREFIX_LOCAL)/lib -L./include/fdk_aac/lib
MY_LDFLAGS += -L$(PREFIX)/lib/$(CROSS_TRIPLE)
MY_LDFLAGS += -L../../$(PLATFORM)/libmsettings
MY_LDFLAGS += -L../minarch/build/$(PLATFORM)
MY_LDFLAGS += -Wl,--as-needed -Wl,--gc-sections
MY_LDFLAGS += $(shell pkg-config --libs sdl2 glesv2 2>/dev/null || echo "-lSDL2 -lGLESv2")
MY_LDFLAGS += -lSDL2_image -lSDL2_ttf
MY_LDFLAGS += -lmsettings -lsamplerate -lzip -lm -lpthread -ldl -lz
# The daemon's only use of ALSA is the weak snd_config_update_free_global in common/snd.c. --as-needed drops a
# library that only a weak name asks for, and SND_flushALSAConfig would then do nothing.
MY_LDFLAGS += -Wl,--no-as-needed -lasound -Wl,--as-needed -lfdk-aac

# Platform-specific dependencies
ifeq ($(PLATFORM), tg5050)
MY_LDFLAGS += -ltinyalsa
endif

# UI frontend flags: playback lives in musicplayerd, so musicplayer.elf drops
# opus, fdk-aac, samplerate, alsa, zip, and the ~2 MB streaming ring buffers.
UI_APP_CFLAGS = $(MY_CFLAGS) -DMUSIC_UI_BUILD
UI_APP_LDFLAGS = -L$(PREFIX)/lib -L$(PREFIX_LOCAL)/lib -L$(PREFIX)/lib/$(CROSS_TRIPLE)
UI_APP_LDFLAGS += -L../../$(PLATFORM)/libmsettings
UI_APP_LDFLAGS += -Wl,--as-needed -Wl,--gc-sections
UI_APP_LDFLAGS += $(shell pkg-config --libs sdl2 glesv2 2>/dev/null || echo "-lSDL2 -lGLESv2")
UI_APP_LDFLAGS += -lSDL2_image -lSDL2_ttf
UI_APP_LDFLAGS += -lmsettings -lm -lpthread -ldl -lz

PRODUCT = build/$(PLATFORM)/$(TARGET).elf
SERVICE_PRODUCT = build/$(PLATFORM)/$(SERVICE_TARGET).elf
CTL_PRODUCT = build/$(PLATFORM)/$(CTL_TARGET).elf
OPUS_OBJ_DIR = build/$(PLATFORM)/opus_obj
OPUS_OBJS = $(patsubst %.c,$(OPUS_OBJ_DIR)/%.o,$(OPUS_ALL_SRC))

.PHONY: all clean

all: $(OPUS_OBJS)
	@mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(UI_APP_CFLAGS) $(UI_APP_LDFLAGS)
	$(CC) $(DAEMON_SOURCE) $(OPUS_OBJS) -o $(SERVICE_PRODUCT) $(MY_CFLAGS) $(MY_LDFLAGS)
	$(CC) musicplayerctl.c ../common/music_service_client.c ../common/ipc_unix.c -o $(CTL_PRODUCT) $(MY_CFLAGS) -Wl,--as-needed -Wl,--gc-sections

-include $(OPUS_OBJS:.o=.d)

$(OPUS_OBJ_DIR)/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) -MMD -MP -c $< -o $@ $(OPUS_CFLAGS) $(OPUS_INCDIR)

# Host unit tests live in tests/run_tests.sh (run on this machine, no toolchain).
# The two device tests (tests/test_music_service.c, tests/test_music_client.c) are
# cross-compiled and run on a Brick by scripts/tests/test-music-service-e2e.sh,
# which reads CC/MY_CFLAGS/MY_LDFLAGS from this Makefile with `make --eval`.

clean:
	rm -rf build/$(PLATFORM) opus_obj

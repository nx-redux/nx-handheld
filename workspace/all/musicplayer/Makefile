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
INCDIR = -I. -I./audio -I../common/ -I../../$(PLATFORM)/platform/ -I../minarch/libretro-common/include -I../settings/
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

# Reset CFLAGS to avoid issues with platform Makefile.env
MY_CFLAGS = -O2 -fomit-frame-pointer
# mbedTLS config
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
MY_LDFLAGS += $(shell pkg-config --libs sdl2 glesv2 2>/dev/null || echo "-lSDL2 -lGLESv2")
MY_LDFLAGS += -lSDL2_image -lSDL2_ttf
MY_LDFLAGS += -lmsettings -lsamplerate -lzip -lm -lpthread -ldl -lz
MY_LDFLAGS += -lasound -lfdk-aac

# Platform-specific dependencies
ifeq ($(PLATFORM), tg5050)
MY_LDFLAGS += -ltinyalsa
endif

PRODUCT = build/$(PLATFORM)/$(TARGET).elf
SERVICE_PRODUCT = build/$(PLATFORM)/$(SERVICE_TARGET).elf
CTL_PRODUCT = build/$(PLATFORM)/$(CTL_TARGET).elf
OPUS_OBJ_DIR = opus_obj

all:
	@mkdir -p build/$(PLATFORM) $(OPUS_OBJ_DIR)
	$(CC) -c $(OPUS_ALL_SRC) $(OPUS_CFLAGS) $(OPUS_INCDIR)
	@mv *.o $(OPUS_OBJ_DIR)/
	$(CC) $(SOURCE) $(OPUS_OBJ_DIR)/*.o -o $(PRODUCT) $(MY_CFLAGS) $(MY_LDFLAGS) -Wl,--gc-sections
	$(CC) $(DAEMON_SOURCE) $(OPUS_OBJ_DIR)/*.o -o $(SERVICE_PRODUCT) $(MY_CFLAGS) $(MY_LDFLAGS)
	$(CC) musicplayerctl.c music_service_client.c -o $(CTL_PRODUCT) $(MY_CFLAGS)
	@rm -rf $(OPUS_OBJ_DIR)

# Host unit tests live in tests/run_tests.sh (run on this machine, no toolchain).
# The two device tests (tests/test_music_service.c, tests/test_music_client.c) are
# cross-compiled and run on a Brick by scripts/tests/test-music-service-e2e.sh,
# which reads CC/MY_CFLAGS/MY_LDFLAGS from this Makefile with `make --eval`.

clean:
	rm -f build/tg5040/$(TARGET).elf build/tg5050/$(TARGET).elf \
		build/tg5040/$(SERVICE_TARGET).elf build/tg5050/$(SERVICE_TARGET).elf \
		build/tg5040/$(CTL_TARGET).elf build/tg5050/$(CTL_TARGET).elf
	rm -rf $(OPUS_OBJ_DIR)

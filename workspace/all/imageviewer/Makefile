###########################################################
# Supported platforms
SUPPORTED_PLATFORMS = tg5040 tg5050
DEFAULT_PLATFORM = tg5040

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif
ifeq (,$(PLATFORM))
PLATFORM=$(DEFAULT_PLATFORM)
endif
ifeq (,$(filter $(PLATFORM),$(SUPPORTED_PLATFORMS)))
$(error Invalid PLATFORM '$(PLATFORM)'. Supported: $(SUPPORTED_PLATFORMS))
endif
ifeq (,$(CROSS_COMPILE))
$(error Missing CROSS_COMPILE for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

TARGET = imageviewer
INCDIR = -I. -I../common/ -I../../$(PLATFORM)/platform/
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR += -I../minarch/libretro-common/include
include ../common/ui/ui.mk
include sources.mk

CC = $(CROSS_COMPILE)gcc
CFLAGS += $(OPT)
CFLAGS += $(INCDIR) -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\" -std=gnu99
LDFLAGS += -L../../$(PLATFORM)/libmsettings -lmsettings

PRODUCT = build/$(PLATFORM)/$(TARGET).elf

all: ../minarch/libretro-common
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)

../minarch/libretro-common:
	cd ../minarch && make libretro-common

clean:
	rm -f build/tg5040/$(TARGET).elf build/tg5050/$(TARGET).elf

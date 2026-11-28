###########################################################

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
	$(error please specify PLATFORM, eg. PLATFORM=trimui make)
endif

ifeq (,$(CROSS_COMPILE))
	$(error missing CROSS_COMPILE for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

SDL?=SDL

###########################################################

TARGET = ratools
INCDIR = -I. -I../common/ -I../settings/ -I../minarch/ -I../../$(PLATFORM)/platform/
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR += -I../minarch/libretro-common/include

COMMON_PATH = ../common

include ../common/ui/ui.mk
include sources.mk

CC = $(CROSS_COMPILE)gcc
CFLAGS += $(OPT)
CFLAGS += $(INCDIR) -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\" -std=gnu99
# the release tag, for http.c's User-Agent
BUILD_VERSION:=$(shell cat ../../version.txt 2>/dev/null)
ifneq (,$(BUILD_VERSION))
CFLAGS += -DBUILD_VERSION=\"$(BUILD_VERSION)\"
endif
CFLAGS += -DRC_CLIENT_SUPPORTS_HASH -DHAS_CHDR
LDFLAGS += -L../../$(PLATFORM)/libmsettings -lmsettings -lrcheevos -lchdr -lzip -lz

PRODUCT= build/$(PLATFORM)/$(TARGET).elf

all: $(PREFIX_LOCAL)/include/msettings.h $(PREFIX_LOCAL)/lib/librcheevos.a $(PREFIX_LOCAL)/lib/libchdr.so ../minarch/libretro-common
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)
clean:
	rm -f $(PRODUCT)

$(PREFIX_LOCAL)/include/msettings.h:
	cd ../../$(PLATFORM)/libmsettings && make

$(PREFIX_LOCAL)/lib/librcheevos.a:
	cd ../minarch && make rcheevos

$(PREFIX_LOCAL)/lib/libchdr.so:
	cd ../minarch && make libchdr

../minarch/libretro-common:
	cd ../minarch && make libretro-common

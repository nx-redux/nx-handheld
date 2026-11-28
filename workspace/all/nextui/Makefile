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

TARGET = nextui
INCDIR = -I. -I../common/ -I../../$(PLATFORM)/platform/
# gameinfo.c: ratools data code + RA offline cache, game time DB
INCDIR += -I../ratools -I../libgametimedb
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR += -I../minarch/libretro-common/include
include ../common/ui/ui.mk
include sources.mk

CC = $(CROSS_COMPILE)gcc
CFLAGS  += $(OPT)
CFLAGS  += $(INCDIR) -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\" -std=gnu99
LDFLAGS	 += -L../../$(PLATFORM)/libmsettings -lmsettings
LDFLAGS	 += -lgametimedb -lsqlite3 -lrcheevos -lpthread

PRODUCT= build/$(PLATFORM)/$(TARGET).elf

all: $(PREFIX_LOCAL)/include/msettings.h $(PREFIX_LOCAL)/include/gametimedb.h $(PREFIX_LOCAL)/lib/librcheevos.a
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)
clean:
	rm -f $(PRODUCT)

$(PREFIX_LOCAL)/include/msettings.h:
	cd ../../$(PLATFORM)/libmsettings && make

$(PREFIX_LOCAL)/include/gametimedb.h:
	cd ../libgametimedb && make

# nextui builds before minarch in workspace/Makefile, so also fetch the
# libretro-common checkout rcheevos' rc_libretro.c includes (no-op once present)
$(PREFIX_LOCAL)/lib/librcheevos.a:
	cd ../minarch && make libretro-common rcheevos

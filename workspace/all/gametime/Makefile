TARGET = gametime
USE_UI = 1
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR = -I../minarch/libretro-common/include
EXTRA_LDFLAGS = -lgametimedb -lsqlite3
APP_PREREQS = $(PREFIX_LOCAL)/include/gametimedb.h ../minarch/libretro-common

include ../common/app.mk
include sources.mk

../minarch/libretro-common:
	$(MAKE) -C ../minarch libretro-common

$(PREFIX_LOCAL)/include/gametimedb.h:
	$(MAKE) -C ../libgametimedb

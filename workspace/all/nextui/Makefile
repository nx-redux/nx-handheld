TARGET = nextui
USE_UI = 1
# gameinfo.c: ratools data code + RA offline cache, game time DB
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR = -I../ratools -I../libgametimedb -I../minarch/libretro-common/include
EXTRA_LDFLAGS = -lgametimedb -lsqlite3 -lrcheevos -lpthread
APP_PREREQS = $(PREFIX_LOCAL)/include/gametimedb.h $(PREFIX_LOCAL)/lib/librcheevos.a

include ../common/app.mk
include sources.mk

$(PREFIX_LOCAL)/include/gametimedb.h:
	$(MAKE) -C ../libgametimedb

# nextui builds before minarch in workspace/Makefile, so also fetch the
# libretro-common checkout rcheevos' rc_libretro.c includes (no-op once present)
$(PREFIX_LOCAL)/lib/librcheevos.a:
	$(MAKE) -C ../minarch libretro-common rcheevos

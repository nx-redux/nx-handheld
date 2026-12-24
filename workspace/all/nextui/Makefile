TARGET = nextui
USE_UI = 1
USE_IMAGE_LOAD = 1
INCDIR = -I../libgametimedb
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

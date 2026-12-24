TARGET = gametime
USE_UI = 1
USE_IMAGE_LOAD = 1
EXTRA_LDFLAGS = -lgametimedb -lsqlite3
APP_PREREQS = $(PREFIX_LOCAL)/include/gametimedb.h

include ../common/app.mk
include sources.mk

$(PREFIX_LOCAL)/include/gametimedb.h:
	$(MAKE) -C ../libgametimedb

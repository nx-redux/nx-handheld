TARGET = gametimectl
USE_UI = 0
USE_MSETTINGS = 0
EXTRA_LDFLAGS = -lgametimedb -lsqlite3
APP_PREREQS = $(PREFIX_LOCAL)/include/gametimedb.h

include ../common/app.mk

SOURCE = $(TARGET).c

$(PREFIX_LOCAL)/include/gametimedb.h:
	$(MAKE) -C ../libgametimedb

TARGET = ratools
USE_UI = 1
USE_IMAGE_LOAD = 1
INCDIR = -I../settings/
# the release tag, for http.c's User-Agent
BUILD_VERSION := $(shell cat ../../version.txt 2>/dev/null)
ifneq (,$(BUILD_VERSION))
EXTRA_CFLAGS += -DBUILD_VERSION=\"$(BUILD_VERSION)\"
endif
EXTRA_CFLAGS += -DRC_CLIENT_SUPPORTS_HASH -DHAS_CHDR
EXTRA_LDFLAGS = -lrcheevos -lchdr -lzip -lz
APP_PREREQS = $(PREFIX_LOCAL)/lib/librcheevos.a $(PREFIX_LOCAL)/lib/libchdr.so

include ../common/app.mk
include sources.mk

$(PREFIX_LOCAL)/lib/librcheevos.a:
	$(MAKE) -C ../minarch rcheevos

$(PREFIX_LOCAL)/lib/libchdr.so:
	$(MAKE) -C ../minarch libchdr

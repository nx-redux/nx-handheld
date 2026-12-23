# Shared build rules for first-party apps and CLIs under workspace/all/<app>/.
#
# Set TARGET (and optional USE_UI, USE_MSETTINGS, INCDIR, EXTRA_CFLAGS,
# EXTRA_LDFLAGS, APP_PREREQS) BEFORE including this file; set SOURCE (or
# `include sources.mk`) AFTER including it so $(UI_COMPONENT_SRCS),
# $(COMMON_PATH), $(PLATFORM_PATH), and $(PLATFORM) are already defined.

ifeq (,$(PLATFORM))
PLATFORM = $(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

include ../../$(PLATFORM)/platform/Makefile.env

USE_UI ?= 1
USE_MSETTINGS ?= $(USE_UI)

COMMON_PATH ?= ../common
PLATFORM_PATH ?= ../../$(PLATFORM)

CC = $(CROSS_COMPILE)gcc
PRODUCT ?= build/$(PLATFORM)/$(TARGET).elf

ifeq ($(USE_UI),1)
include ../common/ui/ui.mk
CFLAGS += $(UI_CFLAGS)
LDFLAGS += $(UI_LDFLAGS)
endif

ifeq ($(USE_MSETTINGS),1)
CFLAGS += -I../../$(PLATFORM)/libmsettings
LDFLAGS += -L../../$(PLATFORM)/libmsettings -lmsettings
APP_PREREQS += $(PREFIX_LOCAL)/include/msettings.h
endif

CFLAGS += $(OPT) -I. -I../common/ -I../../$(PLATFORM)/platform/ $(INCDIR) -DPLATFORM=\"$(PLATFORM)\" -std=gnu99 $(EXTRA_CFLAGS)
LDFLAGS += $(EXTRA_LDFLAGS)

.PHONY: all clean

all: $(APP_PREREQS)
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)

clean:
	rm -rf build/$(PLATFORM)

ifeq ($(USE_MSETTINGS),1)
$(PREFIX_LOCAL)/include/msettings.h:
	$(MAKE) -C ../../$(PLATFORM)/libmsettings
endif

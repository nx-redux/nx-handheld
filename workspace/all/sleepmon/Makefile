ifeq (,$(PLATFORM))
PLATFORM = $(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

TARGET = sleepmon
SOURCE = $(TARGET).c ../common/proc_spawn.c
PRODUCT = build/$(PLATFORM)/$(TARGET).elf

CC = $(CROSS_COMPILE)gcc
CFLAGS = -Os -I. -I../common -I../../$(PLATFORM)/platform -I$(PREFIX_LOCAL)/include -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\"
LDFLAGS = -L$(PREFIX_LOCAL)/lib -L../../$(PLATFORM)/libmsettings -Wl,--as-needed -lmsettings -lpthread -lrt -ldl -Wl,--gc-sections -s

.PHONY: all clean

all: $(PREFIX_LOCAL)/include/msettings.h
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)

clean:
	rm -rf build/$(PLATFORM)

$(PREFIX_LOCAL)/include/msettings.h:
	$(MAKE) -C ../../$(PLATFORM)/libmsettings

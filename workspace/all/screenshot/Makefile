ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

TARGET = screenshot
PRODUCT = build/$(PLATFORM)/$(TARGET).elf

CC = $(CROSS_COMPILE)gcc
CFLAGS = -Os -s -Wl,--gc-sections -DPLATFORM=\"$(PLATFORM)\"

all:
	mkdir -p build/$(PLATFORM)
	$(CC) $(TARGET).c ../common/drm_scanout.c ../common/proc_spawn.c ../common/shot_link.c -o $(PRODUCT) $(CFLAGS)
clean:
	rm -f $(PRODUCT)

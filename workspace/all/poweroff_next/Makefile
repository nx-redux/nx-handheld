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

TARGET = poweroff_next
INCDIR = -I. -I../common -I../../$(PLATFORM)/platform
SOURCE = $(TARGET).c ../common/utils.c ../common/config.c ../common/config_io.c

CC = $(CROSS_COMPILE)gcc
CFLAGS = $(OPT) -g -std=gnu11 -Wall -Wextra -ffunction-sections -fdata-sections
CFLAGS += $(INCDIR) -DPLATFORM=\"$(PLATFORM)\"
ifeq ($(PLATFORM),tg5040)
# tg5040 cuts power at the AXP2202 PMIC over I2C (limbo-bug workaround)
CFLAGS += -DHAS_AXP2202_POWEROFF
else ifeq ($(PLATFORM),tg5050)
# tg5050 layout of the libmsettings mirror (see all/common/msettings_shm.h)
CFLAGS += -DHAS_FAN
endif
LDFLAGS = -Wl,--as-needed -Wl,--gc-sections -lpthread -ldl

PRODUCT = build/$(PLATFORM)/$(TARGET).elf

.PHONY: all clean

all:
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)

clean:
	rm -rf build/$(PLATFORM)

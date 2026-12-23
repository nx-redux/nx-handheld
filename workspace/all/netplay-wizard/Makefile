###########################################################

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
	$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
	$(error missing CROSS_COMPILE for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

SDL?=SDL

###########################################################

TARGET = netplay
INCDIR = -I. -I../common/ -I../netplay/ -I../usblink/ -I../cores/gba_wifi_link/ -I../sync/ -I../../$(PLATFORM)/platform/
include ../common/ui/ui.mk
SOURCE = wizard.c wizard_wifi.c wizard_net.c wizard_sync.c wizard_usb.c wiz_caps.c ../cores/gba_wifi_link/gwl_mode.c wiz_modes.c wiz_proto.c wiz_sync_util.c \
         ../netplay/network_common.c ../netplay/wifi_direct.c ../usblink/usblink_state.c ../sync/sync_rsyncd.c $(UI_DIR)/ui_keyboard.c \
         ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) \
         ../../$(PLATFORM)/platform/platform.c

CC = $(CROSS_COMPILE)gcc
CFLAGS  += $(OPT)
CFLAGS  += $(INCDIR) -I../../$(PLATFORM)/libmsettings -DPLATFORM=\"$(PLATFORM)\" -std=gnu99

LDFLAGS	 += -L../../$(PLATFORM)/libmsettings -lmsettings -lSDL2_image -lSDL2_ttf -lm -ldl -lz -lpthread

PRODUCT= build/$(PLATFORM)/$(TARGET).elf

all:
	mkdir -p build/$(PLATFORM)
	$(CC) $(SOURCE) -o $(PRODUCT) $(CFLAGS) $(LDFLAGS)
clean:
	rm -rf build/

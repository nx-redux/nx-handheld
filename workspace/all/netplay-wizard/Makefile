TARGET = netplay
USE_UI = 1
INCDIR = -I../netplay/ -I../usblink/ -I../cores/gba_wifi_link/ -I../sync/

include ../common/app.mk

SOURCE = wizard.c wizard_wifi.c wizard_net.c wizard_sync.c wizard_usb.c wiz_caps.c ../cores/gba_wifi_link/gwl_mode.c wiz_modes.c wiz_proto.c wiz_sync_util.c \
         ../netplay/network_common.c ../netplay/wifi_direct.c ../usblink/usblink_state.c ../sync/sync_rsyncd.c \
         ../common/utils.c ../common/proc_spawn.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c \
         $(UI_COMPONENT_SRCS) \
         ../../$(PLATFORM)/platform/platform.c

TARGET = netplay
USE_UI = 1
INCDIR = -I../netplay/ -I../usblink/ -I../cores/gba_wifi_link/ -I../sync/

include ../common/app.mk

SOURCE = wizard.c wizard_session.c wizard_teardown.c wizard_wifi.c wizard_net_io.c wizard_net_host.c wizard_net_client.c wizard_sync.c wizard_usb.c wiz_caps.c wiz_game_check.c ../cores/gba_wifi_link/gwl_mode.c wiz_modes.c wiz_proto.c wiz_sync_util.c \
         ../netplay/network_common.c ../netplay/wifi_direct.c ../usblink/usblink_state.c ../sync/sync_rsyncd.c \
         ../common/utils.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) \
         $(UI_COMPONENT_SRCS) \
         $(PLATFORM_SRCS)

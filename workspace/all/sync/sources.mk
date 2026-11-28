# sync's (Device Sync) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/sync; needs TARGET, PLATFORM, ui.mk's UI_* variables.
SOURCE = $(TARGET).c sync_proto.c sync_rsyncd.c ../usblink/usblink_state.c ../netplay/network_common.c ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c ../common/scaler.c $(UI_COMPONENT_SRCS) \
         $(UI_DIR)/ui_list.c \
         ../../$(PLATFORM)/platform/platform.c

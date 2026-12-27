# sync's (Device Sync) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/sync; needs TARGET, PLATFORM, ui.mk's UI_* variables.
SOURCE = $(TARGET).c sync_net.c sync_engine.c sync_client.c sync_collections.c sync_maps.c sync_backup.c sync_proto.c sync_rsyncd.c ../usblink/usblink_state.c ../netplay/network_common.c ../common/utils.c ../common/file_ops.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) $(UI_COMPONENT_SRCS) \
         $(PLATFORM_SRCS)

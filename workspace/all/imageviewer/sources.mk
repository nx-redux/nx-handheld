# imageviewer's source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/imageviewer; needs TARGET, PLATFORM and ui.mk's UI_* variables.
SOURCE = $(TARGET).c iv_browser.c ../common/dir_list.c ../common/image_probe.c iv_loader.c iv_viewer.c iv_cache.c ../common/file_ops.c ../common/map_alias.c iv_rotate.c iv_gameart.c iv_picker.c ../common/arcade_names.c ../common/shot_link.c ../common/proc_spawn.c \
         $(IMAGE_LOAD_SRCS) \
         ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c \
         ../common/config.c \
         $(UI_COMPONENT_SRCS) \
         ../../$(PLATFORM)/platform/platform.c

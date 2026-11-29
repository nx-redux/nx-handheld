# extras' (Xtras) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/extras; needs PLATFORM, ui.mk's UI_* variables.
SOURCE = extras.c xtras_compat.c xtras_meta.c \
         ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c \
         ../common/config.c ../common/scaler.c ../common/wget_fetch.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) \
         ../../$(PLATFORM)/platform/platform.c

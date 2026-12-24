# extras' (Xtras) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/extras; needs PLATFORM, ui.mk's UI_* variables.
SOURCE = extras.c xtras_catalog.c xtras_runner.c xtras_compat.c xtras_meta.c \
         ../common/utils.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c \
         $(CONFIG_SRCS) ../common/wget_fetch.c \
         $(UI_COMPONENT_SRCS) \
         $(PLATFORM_SRCS)

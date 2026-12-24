# gametime's source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/gametime; needs TARGET, PLATFORM and ui.mk's UI_* variables.
SOURCE = $(TARGET).c ../common/utils.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) $(UI_COMPONENT_SRCS) $(IMAGE_LOAD_SRCS) $(PLATFORM_SRCS)

# gametime's source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/gametime; needs TARGET, PLATFORM and ui.mk's UI_* variables.
SOURCE = $(TARGET).c ../common/utils.c ../common/proc_spawn.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c $(UI_COMPONENT_SRCS) $(IMAGE_LOAD_SRCS) ../../$(PLATFORM)/platform/platform.c

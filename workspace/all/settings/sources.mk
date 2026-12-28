# settings' source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/settings; needs COMMON_PATH, PLATFORM_PATH and ui.mk's UI_* variables.
SOURCE = settings.c settings_layouts.c settings_appearance_display.c settings_shortcuts_fn.c settings_system_about.c settings_wifi.c settings_bt.c settings_led.c settings_developer.c settings_updater.c updater_url.c ssh_desc.c settings_input.c settings_clock.c settings_bootlogo.c settings_audio.c \
         $(COMMON_PATH)/utils.c $(COMMON_PATH)/proc_spawn.c $(API_SRCS) $(COMMON_PATH)/text_shape.c $(COMMON_PATH)/audio_manager.c \
         $(CONFIG_SRCS) $(COMMON_PATH)/emu_shortcuts.c $(COMMON_PATH)/image_probe.c \
         $(UI_COMPONENT_SRCS) \
         $(COMMON_PATH)/wget_fetch.c $(COMMON_PATH)/wifi.c \
         $(PLATFORM_SRCS)

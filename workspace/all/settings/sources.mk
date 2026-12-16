# settings' source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/settings; needs COMMON_PATH, PLATFORM_PATH and ui.mk's UI_* variables.
SOURCE = settings.c settings_menu.c settings_page.c settings_rows_model.c settings_rows.c settings_wifi.c settings_bt.c settings_led.c settings_developer.c settings_updater.c updater_url.c ssh_desc.c settings_input.c settings_clock.c settings_bootlogo.c settings_audio.c \
         $(COMMON_PATH)/utils.c $(COMMON_PATH)/api.c $(COMMON_PATH)/text_shape.c $(COMMON_PATH)/audio_manager.c \
         $(COMMON_PATH)/config.c $(COMMON_PATH)/scaler.c $(COMMON_PATH)/emu_shortcuts.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) \
         $(UI_DIR)/ui_keyboard.c \
         $(COMMON_PATH)/wget_fetch.c $(COMMON_PATH)/wifi.c \
         $(COMMON_PATH)/display_helper.c \
         $(PLATFORM_PATH)/platform/platform.c

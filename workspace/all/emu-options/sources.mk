# emu-options' (options.elf) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/emu-options; needs TARGET, PLATFORM and ui.mk's UI_* variables.
SOURCE = options.c opts_override.c opts_minarch.c opts_launch.c opts_rows.c \
         ../minarch/ma_game_preset.c \
         ../settings/settings_menu.c ../settings/settings_page.c ../settings/settings_rows_model.c ../settings/settings_rows.c \
         ../common/emu_overlay_cfg.c ../common/cjson/cJSON.c \
         ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c ../common/scaler.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_DIR)/ui_keyboard.c ../common/display_helper.c \
         ../../$(PLATFORM)/platform/platform.c

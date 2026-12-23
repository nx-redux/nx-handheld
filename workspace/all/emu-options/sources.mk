# emu-options' (options.elf) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/emu-options; needs TARGET, PLATFORM and ui.mk's UI_* variables.
SOURCE = options.c opts_override.c opts_minarch.c opts_launch.c opts_rows.c \
         ../common/game_preset.c ../common/minarch_cfg.c \
         ../settings/settings_menu.c ../settings/settings_page.c ../settings/settings_rows_model.c ../settings/settings_rows.c \
         ../common/emu_overlay_schema.c ../common/emu_overlay_ini.c ../common/cjson/cJSON.c \
         ../common/utils.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) \
         $(UI_COMPONENT_SRCS) \
         $(PLATFORM_SRCS)

# scraper's (Artwork Manager) source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/scraper; needs COMMON_PATH, PLATFORM_PATH, ui.mk's UI_* variables.
SOURCE = scraper.c scrape_queue.c scraper_api.c scraper_parse.c scraper_names.c scraper_compositor.c scraper_systems.c \
         scraper_core.c scraper_paths.c scraper_creds.c scraper_title.c scraper_libretro.c scraper_sgdb.c \
         scraper_sources.c scraper_info.c \
         scraper_optimize.c scraper_prefs.c $(COMMON_PATH)/png_palette.c $(COMMON_PATH)/image_probe.c ../nextui/area_scale.c \
         scraper_fetch.c scraper_scan.c \
         ../settings/settings_menu.c ../settings/settings_page.c ../settings/settings_rows_model.c ../settings/settings_rows.c \
         $(COMMON_PATH)/utils.c $(COMMON_PATH)/api.c $(COMMON_PATH)/text_shape.c $(COMMON_PATH)/audio_manager.c \
         $(COMMON_PATH)/config.c $(COMMON_PATH)/scaler.c \
         $(COMMON_PATH)/http.c $(COMMON_PATH)/wifi.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) \
         $(UI_DIR)/ui_keyboard.c \
         $(COMMON_PATH)/display_helper.c \
         $(COMMON_PATH)/cjson/cJSON.c \
         $(PLATFORM_PATH)/platform/platform.c

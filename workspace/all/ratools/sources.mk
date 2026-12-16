# ratools' source list, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/ratools; needs COMMON_PATH, PLATFORM, ui.mk's UI_* variables.
SOURCE = ratools.c ratools_data.c ratools_browser.c ratools_sync.c ratools_prefetch.c ratools_scan.c ratools_logic.c ratools_reset.c \
         ../settings/settings_menu.c ../settings/settings_page.c ../settings/settings_rows_model.c ../settings/settings_rows.c \
         $(COMMON_PATH)/utils.c $(COMMON_PATH)/api.c $(COMMON_PATH)/text_shape.c $(COMMON_PATH)/audio_manager.c \
         $(COMMON_PATH)/config.c $(COMMON_PATH)/scaler.c \
         $(COMMON_PATH)/http.c $(COMMON_PATH)/ra_auth.c $(COMMON_PATH)/wifi.c \
         $(COMMON_PATH)/ra_offline.c $(COMMON_PATH)/ra_offline_net.c $(COMMON_PATH)/ra_badge_path.c \
         $(COMMON_PATH)/ra_hash_cache.c $(COMMON_PATH)/cjson/cJSON.c \
         $(COMMON_PATH)/ra_hash_cdreader.c ../minarch/chd_reader.c ../minarch/chd_tracks.c \
         $(COMMON_PATH)/display_helper.c \
         $(COMMON_PATH)/image_load.c ../minarch/libretro-common/formats/webp/rwebp.c ../minarch/libretro-common/formats/vp8/rvp8.c \
         $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) \
         $(UI_DIR)/ui_keyboard.c \
         ../../$(PLATFORM)/platform/platform.c

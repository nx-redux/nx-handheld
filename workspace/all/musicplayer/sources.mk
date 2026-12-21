# Music Player's source lists, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/musicplayer; needs PLATFORM, TARGET, MBEDTLS_SRC and ui.mk's UI_*
# variables. SOURCE = the UI (musicplayer.elf), DAEMON_SOURCE = the playback owner
# (musicplayerd.elf). OPUS_ALL_SRC = the Opus/OGG library sources (compiled separately
# to avoid header conflicts); NXD_OPUS_ROOT is empty for the device build (its Makefile
# clears it: wildcards relative to this dir) and set by the desktop Makefile, which runs
# make from elsewhere.
SOURCE = $(TARGET).c music_client.c music_balance.c music_service_client.c music_format.c playlist.c playlist_m3u.c radio.c radio_catalog_parse.c radio_catalog.c radio_net.c album_art.c disk_cache.c lyrics.c lrc_parse.c embedded_lyrics.c radio_hls.c tag_meta.c \
         podcast.c podcast_path.c podcast_rss.c podcast_search.c settings.c resume.c add_to_playlist.c background.c \
         module_common.c module_menu.c module_library.c module_player.c module_playlist.c module_radio.c module_podcast.c module_settings.c \
         ui_icons.c ui_utils.c browser.c ui_album_art.c ui_main.c ui_music.c ui_radio.c ui_podcast.c ui_playlist.c \
         ../settings/settings_menu.c ../settings/settings_page.c ../settings/settings_rows_model.c ../settings/settings_rows.c \
         spectrum.c audio/kiss_fft.c audio/kiss_fftr.c \
         include/yxml/yxml.c \
         ../include/parson/parson.c \
         ../include/mbedtls_entropy_alt.c \
         $(MBEDTLS_SRC) \
         ../common/utils.c ../common/api.c ../common/text_shape.c ../common/audio_manager.c ../common/config.c ../common/scaler.c ../common/display_helper.c ../common/wifi.c ../common/indicator_autohide.c $(UI_COMPONENT_SRCS) $(UI_DIR)/ui_toast.c $(UI_DIR)/ui_list.c $(UI_LISTVIEW_SRCS) $(UI_DIR)/ui_listdialog.c $(UI_DIR)/ui_keyboard.c $(UI_DIR)/ui_contextmenu.c $(UI_DIR)/contextmenu_layout.c ../common/wget_fetch.c ../common/net_cache.c ../common/tz_country.c ../common/stream_probe.c \
         ../../$(PLATFORM)/platform/platform.c

DAEMON_SOURCE = musicplayerd.c music_request_validation.c music_service_server.c music_format.c player.c tag_meta.c playlist.c playlist_m3u.c radio.c radio_catalog_parse.c radio_catalog.c radio_net.c radio_hls.c album_art.c disk_cache.c resume.c podcast.c podcast_path.c podcast_rss.c podcast_search.c settings.c \
                ../common/utils.c ../common/api.c ../common/text_shape.c ../common/scaler.c ../common/audio_manager.c ../common/config.c ../common/wifi.c ../common/stream_probe.c \
                ../common/wget_fetch.c ../common/net_cache.c ../common/tz_country.c ../../$(PLATFORM)/platform/platform.c \
                ../include/parson/parson.c include/yxml/yxml.c ../include/mbedtls_entropy_alt.c ../common/ui/ui_image.c $(MBEDTLS_SRC)

LIBOGG_SRC = $(NXD_OPUS_ROOT)include/libogg/src/bitwise.c $(NXD_OPUS_ROOT)include/libogg/src/framing.c
LIBOPUS_SRC = $(filter-out %/opus_custom_demo.c %/opus_demo.c %/opus_compare.c %/qext_compare.c %/repacketizer_demo.c %/mini_kfft.c, \
              $(wildcard $(NXD_OPUS_ROOT)include/libopus/src/*.c) \
              $(wildcard $(NXD_OPUS_ROOT)include/libopus/celt/*.c) \
              $(wildcard $(NXD_OPUS_ROOT)include/libopus/silk/*.c) \
              $(wildcard $(NXD_OPUS_ROOT)include/libopus/silk/float/*.c))
OPUSFILE_SRC = $(NXD_OPUS_ROOT)include/opusfile/src/info.c $(NXD_OPUS_ROOT)include/opusfile/src/internal.c \
               $(NXD_OPUS_ROOT)include/opusfile/src/opusfile.c $(NXD_OPUS_ROOT)include/opusfile/src/stream.c
OPUS_ALL_SRC = $(LIBOGG_SRC) $(LIBOPUS_SRC) $(OPUSFILE_SRC)

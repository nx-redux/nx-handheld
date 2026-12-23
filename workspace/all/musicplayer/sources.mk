# Music Player's source lists, shared by this Makefile (device build) and
# workspace/desktop/Makefile (macOS desktop build). Paths are relative to
# workspace/all/musicplayer; needs PLATFORM, TARGET, MBEDTLS_SRC and ui.mk's UI_*
# variables. SOURCE = the UI (musicplayer.elf), DAEMON_SOURCE = the playback owner
# (musicplayerd.elf). OPUS_ALL_SRC = the Opus/OGG library sources (compiled separately
# to avoid header conflicts); NXD_OPUS_ROOT is empty for the device build (its Makefile
# clears it: wildcards relative to this dir) and set by the desktop Makefile, which runs
# make from elsewhere.
SOURCE = $(TARGET).c music_client.c music_balance.c ../common/ipc_unix.c ../common/music_service_client.c music_format.c playlist.c playlist_m3u.c ../common/m3u_ext.c radio.c radio_stations.c radio_catalog_parse.c radio_catalog.c radio_net.c album_art.c ../common/disk_cache.c lyrics.c lrc_parse.c embedded_lyrics.c tag_meta.c \
         podcast.c podcast_store.c podcast_subscriptions.c podcast_discovery.c podcast_progress.c podcast_downloads.c podcast_path.c podcast_rss.c podcast_search.c settings.c resume.c add_to_playlist.c background.c \
         module_common.c module_menu.c module_library.c module_player.c module_playlist.c module_radio.c module_podcast.c module_settings.c \
         mp_icons.c ui_utils.c browser.c ../common/dir_list.c ui_main.c ui_music.c ui_radio.c ui_podcast.c ui_podcast_art.c ui_podcast_lists.c ui_podcast_episodes.c ui_podcast_playing.c ui_playlist.c \
         spectrum.c audio/kiss_fft.c audio/kiss_fftr.c \
         include/yxml/yxml.c \
         ../include/parson/parson.c \
         ../include/mbedtls_entropy_alt.c \
         $(MBEDTLS_SRC) \
         ../common/utils.c ../common/file_ops.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) ../common/wifi.c ../common/indicator_autohide.c $(UI_COMPONENT_SRCS) ../common/wget_fetch.c ../common/net_cache.c ../common/tz_country.c ../common/stream_probe.c \
         $(PLATFORM_SRCS)

DAEMON_SOURCE = musicplayerd.c daemon_artwork.c daemon_queue_resume.c daemon_power.c music_request_validation.c music_service_server.c ../common/ipc_unix.c music_format.c player.c player_ringbuf.c player_decoders.c player_resample_thread.c player_device.c player_metadata.c tag_meta.c playlist.c playlist_m3u.c ../common/m3u_ext.c radio.c radio_stations.c radio_resample.c radio_icy.c radio_hls_stream.c radio_catalog_parse.c radio_catalog.c radio_net.c radio_hls.c album_art.c ../common/disk_cache.c resume.c podcast.c podcast_store.c podcast_subscriptions.c podcast_discovery.c podcast_playback.c podcast_progress.c podcast_downloads.c podcast_path.c podcast_rss.c podcast_search.c settings.c \
                ../common/utils.c ../common/file_ops.c ../common/proc_spawn.c $(API_SRCS) ../common/text_shape.c ../common/audio_manager.c $(CONFIG_SRCS) ../common/wifi.c ../common/stream_probe.c \
                ../common/wget_fetch.c ../common/net_cache.c ../common/tz_country.c $(PLATFORM_SRCS) \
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

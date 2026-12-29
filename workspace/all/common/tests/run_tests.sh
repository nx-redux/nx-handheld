#!/bin/sh
# Host-side unit tests for common/. No SDL, no cross toolchain.
set -eu
cd "$(dirname "$0")"
# Compile and run on separate lines: set -e ignores a failure on the left of &&, so a test that
# fails to compile would otherwise be skipped silently.
cc -std=gnu99 -Wall -Werror -o /tmp/nx_test_xtras_compat ../../extras/xtras_compat.c test_xtras_compat.c
/tmp/nx_test_xtras_compat
# -Wno-format-truncation: GCC flags the test's own /tmp path snprintfs, which cannot overflow
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -Wno-format-truncation -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_art_path ../utils.c test_art_path.c
/tmp/nx_test_art_path
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -DCART_LABEL_NO_SDL -o /tmp/nx_test_cart_label ../cart_label.c test_cart_label.c
/tmp/nx_test_cart_label
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_pico8_runtime ../utils.c test_pico8_runtime.c
/tmp/nx_test_pico8_runtime
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_cfg_sync ../config.c ../config_io.c ../utils.c test_cfg_sync.c
/tmp/nx_test_cfg_sync
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_text_wrap test_text_wrap.c
/tmp/nx_test_text_wrap
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_text_shape ../text_shape.c test_text_shape.c
/tmp/nx_test_text_shape
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_title_fit test_title_fit.c
/tmp/nx_test_title_fit
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_list_layout test_list_layout.c
/tmp/nx_test_list_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_initial_jump test_initial_jump.c
/tmp/nx_test_initial_jump
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_scraper_scan ../../scraper/scraper_scan.c test_scraper_scan.c
/tmp/nx_test_scraper_scan
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_scraper_systems ../../scraper/scraper_systems.c test_scraper_systems.c
/tmp/nx_test_scraper_systems
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_scrape_queue ../../scraper/scrape_queue.c test_scrape_queue.c
/tmp/nx_test_scrape_queue
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_arcade_names ../arcade_names.c test_arcade_names.c
/tmp/nx_test_arcade_names
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_png_palette ../png_palette.c ../png_write.c test_png_palette.c -lz
/tmp/nx_test_png_palette
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_button_layout test_button_layout.c
/tmp/nx_test_button_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_next_cmd test_next_cmd.c
/tmp/nx_test_next_cmd
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_gpu_governor_hold test_gpu_governor_hold.c
/tmp/nx_test_gpu_governor_hold
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_ui_scale test_ui_scale.c -lm
/tmp/nx_test_ui_scale
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_layout_profile test_layout_profile.c -lm
/tmp/nx_test_layout_profile
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -o /tmp/nx_test_contextmenu_layout test_contextmenu_layout.c
/tmp/nx_test_contextmenu_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_pill_cap test_pill_cap.c -lm
/tmp/nx_test_pill_cap
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I../../cores/gba_wifi_link -o /tmp/nx_test_wiz_caps ../../netplay-wizard/wiz_caps.c ../../cores/gba_wifi_link/gwl_mode.c test_wiz_caps.c
/tmp/nx_test_wiz_caps
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_wiz_modes ../../netplay-wizard/wiz_modes.c test_wiz_modes.c
/tmp/nx_test_wiz_modes
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_core_netplay ../../netplay/core_netplay.c test_core_netplay.c
/tmp/nx_test_core_netplay
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_menutabs_model ../../nextui/menutabs_model.c test_menutabs_model.c
/tmp/nx_test_menutabs_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_games_sort ../../nextui/games_sort.c test_games_sort.c
/tmp/nx_test_games_sort
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_artbg_fit test_artbg_fit.c -lm
/tmp/nx_test_artbg_fit
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -o /tmp/nx_test_list_title ../../nextui/list_title.c test_list_title.c
/tmp/nx_test_list_title
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -o /tmp/nx_test_menu_items_model ../../nextui/menu_items_model.c test_menu_items_model.c
/tmp/nx_test_menu_items_model
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_layoutpanel_model ../../nextui/layoutpanel_model.c test_layoutpanel_model.c
/tmp/nx_test_layoutpanel_model
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_nextui_types ../../nextui/types.c ../utils.c test_nextui_types.c
/tmp/nx_test_nextui_types
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_list_window ../../nextui/list_window.c test_list_window.c
/tmp/nx_test_list_window
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_list_body ../../nextui/list_body.c test_list_body.c
/tmp/nx_test_list_body
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_minimal_body ../../nextui/minimal_body.c test_minimal_body.c -lm
/tmp/nx_test_minimal_body
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_carousel_place ../../nextui/carousel_place.c test_carousel_place.c -lm
/tmp/nx_test_carousel_place
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_cutout_place ../../nextui/cutout_place.c ../../nextui/carousel_place.c test_cutout_place.c -lm
/tmp/nx_test_cutout_place
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_carousel_row ../../nextui/carousel_row.c ../../nextui/carousel_place.c ../../nextui/cutout_place.c test_carousel_row.c -lm
/tmp/nx_test_carousel_row
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_carousel_caption ../../nextui/carousel_caption.c ../../nextui/gameinfo_text.c test_carousel_caption.c
/tmp/nx_test_carousel_caption
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_trigger_jump test_trigger_jump.c
/tmp/nx_test_trigger_jump
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_scroll_fade test_scroll_fade.c
/tmp/nx_test_scroll_fade
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_emulist_model ../../nextui/emulist_model.c test_emulist_model.c
/tmp/nx_test_emulist_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_gameinfo_text ../../nextui/gameinfo_text.c test_gameinfo_text.c
/tmp/nx_test_gameinfo_text
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_menulogo ../../nextui/menulogo.c test_menulogo.c
/tmp/nx_test_menulogo
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_toolicon ../../nextui/toolicon.c ../image_probe.c test_toolicon.c
/tmp/nx_test_toolicon
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_controller_art_model ../../nextui/controller_art_model.c ../../nextui/menulogo.c test_controller_art_model.c -lm
/tmp/nx_test_controller_art_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_ui_ease ../ui/ui_ease.c test_ui_ease.c -lm
/tmp/nx_test_ui_ease
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -DUI_ACCENT_NO_SDL -o /tmp/nx_test_accent ../ui/ui_accent.c test_accent.c -lm
/tmp/nx_test_accent
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I../ui -o /tmp/nx_test_infoband_layout ../../nextui/infoband_layout.c test_infoband_layout.c
/tmp/nx_test_infoband_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_collcount_model ../../nextui/collcount_model.c test_collcount_model.c
/tmp/nx_test_collcount_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_tabbg_model ../../nextui/tabbg_model.c test_tabbg_model.c
/tmp/nx_test_tabbg_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_collname ../../nextui/collname.c test_collname.c
/tmp/nx_test_collname
sh test_launcher_logs_path.sh
sh test_nx_launch_opts.sh
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_home_carousel_layout ../../nextui/home_carousel_layout.c test_home_carousel_layout.c
/tmp/nx_test_home_carousel_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_home_list_layout ../../nextui/home_list_layout.c test_home_list_layout.c
/tmp/nx_test_home_list_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_home_bar ../../nextui/home_bar.c test_home_bar.c
/tmp/nx_test_home_bar
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_home_grid ../../nextui/home_grid.c test_home_grid.c -lm
/tmp/nx_test_home_grid
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_game_grid ../../nextui/game_grid.c ../../nextui/grid_step.c ../../nextui/home_grid.c ../../nextui/gameinfo_text.c test_game_grid.c -lm
/tmp/nx_test_game_grid
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_home_name ../../nextui/home_name.c ../../nextui/gameinfo_text.c test_home_name.c
/tmp/nx_test_home_name
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_homeart_model ../../nextui/homeart_model.c test_homeart_model.c
/tmp/nx_test_homeart_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_home_stats_model ../../nextui/home_stats_model.c test_home_stats_model.c
/tmp/nx_test_home_stats_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_home_shelves_model ../../nextui/home_shelves_model.c test_home_shelves_model.c
/tmp/nx_test_home_shelves_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_play_cands ../../nextui/play_cands.c test_play_cands.c
/tmp/nx_test_play_cands
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_home_strip ../../nextui/home_strip.c test_home_strip.c
/tmp/nx_test_home_strip
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_grid_layout ../../nextui/grid_layout.c ../../nextui/row_model.c test_grid_layout.c -lm
/tmp/nx_test_grid_layout
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_row_model ../../nextui/row_model.c test_row_model.c -lm
/tmp/nx_test_row_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_area_scale ../../nextui/area_scale.c test_area_scale.c -lm
/tmp/nx_test_area_scale
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_placeholder_art ../../nextui/placeholder_art.c test_placeholder_art.c -lm
/tmp/nx_test_placeholder_art
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_stack_model ../../nextui/stack_model.c ../../nextui/carousel_place.c ../../nextui/cutout_place.c test_stack_model.c -lm
/tmp/nx_test_stack_model
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_menustyle test_menustyle.c
/tmp/nx_test_menustyle
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I../ui -o /tmp/nx_test_menu_transition ../../nextui/menu_transition.c ../ui/ui_ease.c test_menu_transition.c -lm
/tmp/nx_test_menu_transition
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_romkey ../../nextui/romkey.c test_romkey.c
/tmp/nx_test_romkey
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_line_rewrite ../map_alias.c test_line_rewrite.c
/tmp/nx_test_line_rewrite
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -o /tmp/nx_test_ra_offline test_ra_offline.c ../ra_offline.c
(cd /tmp && mkdir -p build && /tmp/nx_test_ra_offline)
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -o /tmp/nx_test_ra_hash_cache test_ra_hash_cache.c ../ra_hash_cache.c ../cjson/cJSON.c
/tmp/nx_test_ra_hash_cache
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -Wno-deprecated-declarations -o /tmp/nx_test_ra_badge_path test_ra_badge_path.c ../ra_badge_path.c ../ra_hash_cache.c ../cjson/cJSON.c
/tmp/nx_test_ra_badge_path
# ra_offline_net.c links rcheevos, whose source the minarch build fetches
RC=../../minarch/rcheevos/src
if [ -d "$RC/src/rapi" ]; then
	RC=$(cd "$RC" && pwd)
	mkdir -p /tmp/nx_rcinc && ln -sfn "$RC/include" /tmp/nx_rcinc/rcheevos
	cc -std=gnu99 -w -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" \
		-I/tmp/nx_rcinc -I"$RC/include" -I"$RC/src" \
		-o /tmp/nx_test_ra_offline_net test_ra_offline_net.c ../ra_offline_net.c ../ra_offline.c ../utils.c \
		"$RC"/src/rapi/*.c "$RC"/src/rcheevos/*.c "$RC/src/rc_util.c" "$RC/src/rc_compat.c" \
		"$RC/src/rc_version.c" "$RC/src/rhash/md5.c" -lm
	/tmp/nx_test_ra_offline_net
else
	echo "SKIP: test_ra_offline_net (rcheevos source not fetched)"
fi
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_emu_shortcuts ../emu_shortcuts.c test_emu_shortcuts.c
/tmp/nx_test_emu_shortcuts
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_utils_strings ../utils.c test_utils_strings.c
/tmp/nx_test_utils_strings
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_wifi_scan_line test_wifi_scan_line.c
/tmp/nx_test_wifi_scan_line
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_shader_strip test_shader_strip.c
/tmp/nx_test_shader_strip
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_bt_addr test_bt_addr.c
/tmp/nx_test_bt_addr
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_image_probe ../image_probe.c test_image_probe.c
/tmp/nx_test_image_probe
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_http_parse test_http_parse.c
/tmp/nx_test_http_parse
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_ui_image_check test_ui_image_check.c
/tmp/nx_test_ui_image_check
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_ra_badge_policy test_ra_badge_policy.c
/tmp/nx_test_ra_badge_policy
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -o /tmp/nx_test_scraper_parse ../../scraper/scraper_parse.c ../../scraper/scraper_title.c ../cjson/cJSON.c test_scraper_parse.c
/tmp/nx_test_scraper_parse
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_scraper_sources ../../scraper/scraper_creds.c ../../scraper/scraper_title.c ../../scraper/scraper_libretro.c ../../scraper/scraper_sgdb.c ../../scraper/scraper_systems.c ../../scraper/scraper_info.c ../cjson/cJSON.c ../utils.c test_scraper_sources.c
/tmp/nx_test_scraper_sources
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\" -o /tmp/nx_test_scraper_names ../../scraper/scraper_names.c ../utils.c test_scraper_names.c
/tmp/nx_test_scraper_names
# common/ and nextui/ coverage (names, radios, wpa escape, BT lines, shader pragmas, RA login, keyboard, list nav)
SDROOT="-Wno-deprecated-declarations -Isdroot -I.. -DPLATFORM=\"tg5040\""
PLAT="-Wno-deprecated-declarations -I.. -I../../../tg5040/platform -DPLATFORM=\"tg5040\""
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $SDROOT -o /tmp/nx_test_utils_names ../utils.c test_utils_names.c
/tmp/nx_test_utils_names
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_wifi_escape ../utils.c test_wifi_escape.c
/tmp/nx_test_wifi_escape
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_ra_auth_parse ../utils.c test_ra_auth_parse.c
/tmp/nx_test_ra_auth_parse
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_kb_utf8 test_kb_utf8.c
/tmp/nx_test_kb_utf8
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_kb_keys test_kb_keys.c
/tmp/nx_test_kb_keys
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_list_nav test_list_nav.c
/tmp/nx_test_list_nav
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_confirm_wrap test_confirm_wrap.c
/tmp/nx_test_confirm_wrap
cc -std=gnu99 -Wall -Werror -Wno-deprecated-declarations -fsanitize=address -g -I.. -o /tmp/nx_test_emu_ovl_write_ini ../emu_overlay_schema.c ../emu_overlay_ini.c ../cjson/cJSON.c test_emu_ovl_write_ini.c
/tmp/nx_test_emu_ovl_write_ini
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -o /tmp/nx_test_path_stack ../../nextui/path_stack.c test_path_stack.c
/tmp/nx_test_path_stack
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_gamelist_text ../../nextui/gamelist_text.c ../utils.c test_gamelist_text.c
/tmp/nx_test_gamelist_text
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_entry_names ../../nextui/entry_names.c ../../nextui/types.c ../map_alias.c ../utils.c test_entry_names.c
/tmp/nx_test_entry_names
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_entry_cache ../../nextui/entry_cache.c ../../nextui/emulist_model.c ../utils.c test_entry_cache.c
/tmp/nx_test_entry_cache
# recents.c/shortcuts.c as built, on a fixture card (-Isdroot) with api.h's logging stubbed (-Istubs)
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -Istubs $SDROOT -o /tmp/nx_test_recents_shortcuts ../../nextui/recents.c ../../nextui/shortcuts.c ../../nextui/path_list.c ../../nextui/types.c ../../nextui/menutabs_model.c ../utils.c test_recents_shortcuts.c
/tmp/nx_test_recents_shortcuts
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_thumbcache_model ../../nextui/thumbcache_model.c test_thumbcache_model.c
/tmp/nx_test_thumbcache_model
# shared helpers (dependency-free headers and small modules)
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_dir_list ../dir_list.c test_dir_list.c
/tmp/nx_test_dir_list
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_toast_tick test_toast_tick.c
/tmp/nx_test_toast_tick
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_select_combo test_select_combo.c
/tmp/nx_test_select_combo
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_indicator_autohide test_indicator_autohide.c
/tmp/nx_test_indicator_autohide
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_proc_spawn ../proc_spawn.c test_proc_spawn.c
/tmp/nx_test_proc_spawn
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_settings_kv test_settings_kv.c
/tmp/nx_test_settings_kv
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I../ui -o /tmp/nx_test_settings_nav ../ui/ui_settings_page.c test_settings_nav.c
/tmp/nx_test_settings_nav
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I../ui -o /tmp/nx_test_settings_rows ../ui/ui_settings_rows_model.c test_settings_rows.c
/tmp/nx_test_settings_rows
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_proc_util test_proc_util.c
/tmp/nx_test_proc_util
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_wget_format test_wget_format.c
/tmp/nx_test_wget_format
# -Wno-format-truncation: GCC sizes the download command by its buffers; a cut one fails in the shell
cc -std=gnu99 -Wall -Werror -Wno-unused-result -Wno-format-truncation -fsanitize=address -g $SDROOT -pthread -o /tmp/nx_test_wget_fetch ../utils.c test_wget_fetch.c
/tmp/nx_test_wget_fetch
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_folder_tag test_folder_tag.c
/tmp/nx_test_folder_tag
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_file_util test_file_util.c
/tmp/nx_test_file_util
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_card_space test_card_space.c
/tmp/nx_test_card_space
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_str_trim test_str_trim.c
/tmp/nx_test_str_trim
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I.. -I../../nextui -o /tmp/nx_test_autoart_model ../../nextui/autoart_model.c test_autoart_model.c
/tmp/nx_test_autoart_model
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_shot_link ../shot_link.c test_shot_link.c
/tmp/nx_test_shot_link
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address -g -o /tmp/nx_test_uci_config test_uci_config.c
/tmp/nx_test_uci_config
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_file_ops ../file_ops.c test_file_ops.c
/tmp/nx_test_file_ops
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_pidfile test_pidfile.c
/tmp/nx_test_pidfile
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_sig_util test_sig_util.c
/tmp/nx_test_sig_util
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_msettings_shm test_msettings_shm.c
/tmp/nx_test_msettings_shm
cc -std=gnu99 -Wall -Werror -fsanitize=address -g $PLAT -o /tmp/nx_test_leds_ambient ../utils.c test_leds_ambient.c -lpthread
/tmp/nx_test_leds_ambient
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_archive_util ../archive_util.c ../proc_spawn.c test_archive_util.c
/tmp/nx_test_archive_util
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_amixer_name test_amixer_name.c
/tmp/nx_test_amixer_name
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_png_write ../png_write.c test_png_write.c -lz
/tmp/nx_test_png_write
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_minarch_cfg ../minarch_cfg.c ../game_preset.c test_minarch_cfg.c -lz
/tmp/nx_test_minarch_cfg
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_game_preset ../game_preset.c ../minarch_cfg.c test_game_preset.c -lz
/tmp/nx_test_game_preset
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_map_alias ../map_alias.c test_map_alias.c
/tmp/nx_test_map_alias
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_ipc_unix ../ipc_unix.c test_ipc_unix.c
/tmp/nx_test_ipc_unix
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_m3u_ext ../m3u_ext.c test_m3u_ext.c
/tmp/nx_test_m3u_ext
cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -o /tmp/nx_test_pos_store ../pos_store.c test_pos_store.c
/tmp/nx_test_pos_store
cc -std=gnu99 -Wall -Werror -D_GNU_SOURCE -fsanitize=address -g -I.. -o /tmp/nx_test_disk_cache ../disk_cache.c test_disk_cache.c
/tmp/nx_test_disk_cache
if [ -d ../../minarch/libchdr/include ]; then
	cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -I../../minarch/libchdr/include -o /tmp/nx_test_chd_tracks ../chd_tracks.c test_chd_tracks.c
	/tmp/nx_test_chd_tracks
else
	echo "SKIP: test_chd_tracks (libchdr headers not fetched)"
fi
if [ -d ../../minarch/rcheevos/src/include ]; then
	mkdir -p /tmp/nx_rcinc && ln -sfn "$(cd ../../minarch/rcheevos/src/include && pwd)" /tmp/nx_rcinc/rcheevos
	cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I.. -I/tmp/nx_rcinc -o /tmp/nx_test_ra_consoles test_ra_consoles.c
	/tmp/nx_test_ra_consoles
else
	echo "SKIP: test_ra_consoles (rcheevos headers not fetched)"
fi

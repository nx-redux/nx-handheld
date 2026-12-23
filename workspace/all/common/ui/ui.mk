# Shared UI component sources (one component per file).
#
# Usage from an app makefile (all apps live in workspace/all/<app>):
#   include ../common/ui/ui.mk
#   SOURCE += $(UI_COMPONENT_SRCS)
#
# Adds the ui include dir to CFLAGS so "ui_*.h" resolve everywhere.
# UI_DIR may be overridden before including if the app lives elsewhere.
# Every widget is registered here; -ffunction-sections -fdata-sections and
# -Wl,--gc-sections ensure unused widgets add zero bytes to app binaries.
UI_DIR ?= ../common/ui

UI_INCDIR = -I$(UI_DIR)
CFLAGS += $(UI_INCDIR)

UI_COMPONENT_SRCS = \
	$(UI_DIR)/ui_draw.c \
	$(UI_DIR)/ui_font.c \
	$(UI_DIR)/ui_icons.c \
	$(UI_DIR)/ui_image.c \
	$(UI_DIR)/ui_message.c \
	$(UI_DIR)/ui_modal.c \
	$(UI_DIR)/ui_confirmdialog.c \
	$(UI_DIR)/ui_quitrequest.c \
	$(UI_DIR)/ui_controlshelp.c \
	$(UI_DIR)/ui_menubar.c \
	$(UI_DIR)/ui_buttonhintbar.c \
	$(UI_DIR)/ui_loadingoverlay.c \
	$(UI_DIR)/ui_splash.c \
	$(UI_DIR)/ui_downloadprogress.c \
	$(UI_DIR)/ui_emptystate.c \
	$(UI_DIR)/ui_pindialog.c \
	$(UI_DIR)/ui_ease.c \
	$(UI_DIR)/ui_accent.c \
	$(UI_DIR)/ui_fade.c \
	$(UI_DIR)/ui_list.c \
	$(UI_DIR)/ui_scrolltext.c \
	$(UI_DIR)/ui_list_glide.c \
	$(UI_DIR)/ui_list_rich.c \
	$(UI_DIR)/ui_listview.c \
	$(UI_DIR)/ui_listdialog.c \
	$(UI_DIR)/ui_keyboard.c \
	$(UI_DIR)/ui_contextmenu.c \
	$(UI_DIR)/ui_toast.c \
	$(UI_DIR)/ui_settings_page.c \
	$(UI_DIR)/ui_settings_rows_model.c \
	$(UI_DIR)/ui_settings_rows.c \
	$(UI_DIR)/ui_settings_rows_modals.c \
	$(UI_DIR)/ui_settings_menu.c \
	$(UI_DIR)/ui_notice.c \
	$(UI_DIR)/ui_waiting.c \
	$(UI_DIR)/ui_tabbar.c \
	$(UI_DIR)/ui_progressmodal.c \
	$(UI_DIR)/ui_nowplaying.c \
	$(UI_DIR)/ui_richlistview.c \
	$(UI_DIR)/ui_detailcard.c

COMMON_PATH ?= ../common
UI_LRC_DIR ?= ../minarch/libretro-common
IMAGE_LOAD_SRCS = \
	$(COMMON_PATH)/image_load.c \
	$(UI_LRC_DIR)/formats/webp/rwebp.c \
	$(UI_LRC_DIR)/formats/vp8/rvp8.c

# Recursive '=' (not ':='): desktop/Makefile overrides PLATFORM and COMMON_PATH
# per DESKTOP_TOOL after including ui.mk once.
CONFIG_SRCS = \
	$(COMMON_PATH)/config.c \
	$(COMMON_PATH)/config_io.c

API_SRCS = \
	$(COMMON_PATH)/gfx_core.c \
	$(COMMON_PATH)/gfx_text.c \
	$(COMMON_PATH)/gfx_assets.c \
	$(COMMON_PATH)/gfx_hud.c \
	$(COMMON_PATH)/snd.c \
	$(COMMON_PATH)/pad.c \
	$(COMMON_PATH)/pwr_vib.c \
	$(COMMON_PATH)/leds.c \
	$(COMMON_PATH)/plat_fallbacks.c

VIDEO_SRCS = \
	$(COMMON_PATH)/video/vid_core.c \
	$(COMMON_PATH)/video/vid_compositor.c \
	$(COMMON_PATH)/video/vid_shaders.c \
	$(COMMON_PATH)/video/vid_hwr.c \
	$(COMMON_PATH)/video/vid_capture.c

PLATFORM_LINUX_SRCS = \
	$(COMMON_PATH)/platform_common.c \
	$(COMMON_PATH)/wifi_wpa.c \
	$(COMMON_PATH)/bt_linux.c \
	$(COMMON_PATH)/alsa_config_watcher.c

PLATFORM_SRCS = \
	../../$(PLATFORM)/platform/platform.c \
	$(PLATFORM_LINUX_SRCS) \
	$(VIDEO_SRCS)

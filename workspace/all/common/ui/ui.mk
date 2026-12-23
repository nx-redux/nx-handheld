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
	$(UI_DIR)/ui_listview.c \
	$(UI_DIR)/ui_listdialog.c \
	$(UI_DIR)/ui_keyboard.c \
	$(UI_DIR)/ui_contextmenu.c \
	$(UI_DIR)/ui_toast.c

COMMON_PATH ?= ../common
UI_LRC_DIR ?= ../minarch/libretro-common
IMAGE_LOAD_SRCS = \
	$(COMMON_PATH)/image_load.c \
	$(UI_LRC_DIR)/formats/webp/rwebp.c \
	$(UI_LRC_DIR)/formats/vp8/rvp8.c

TARGET = imageviewer
USE_UI = 1
# image_load.c: libretro-common's WebP decoder (the minarch checkout)
INCDIR = -I../minarch/libretro-common/include
APP_PREREQS = ../minarch/libretro-common

include ../common/app.mk
include sources.mk

../minarch/libretro-common:
	$(MAKE) -C ../minarch libretro-common

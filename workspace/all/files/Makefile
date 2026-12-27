# Files tool (Files.pak): our copy of OD Commander, see README.md.

ifeq (,$(PLATFORM))
PLATFORM = $(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

include ../../$(PLATFORM)/platform/Makefile.env

CXX = $(CROSS_COMPILE)g++
CC = $(CROSS_COMPILE)gcc

BUILD_DIR = build/$(PLATFORM)
PRODUCT = $(BUILD_DIR)/files.elf

SDCARD_ROOT = /mnt/SDCARD
SYSTEM_RES = $(SDCARD_ROOT)/.system/res
GFX_DIR = third_party/SDL2_gfx-1.0.4

DEFS = -DUSE_SDL2
DEFS += -DPATH_DEFAULT=\"$(SDCARD_ROOT)\"
DEFS += -DPATH_DEFAULT_RIGHT=\"$(SDCARD_ROOT)\"
DEFS += -DFILE_SYSTEM=\"/dev/mmcblk1p1\"

# Joystick button numbers of the built-in pad (Brick, Brick Pro, Smart Pro S),
# Nintendo layout: A=1 B=0 X=3 Y=2 L1=4 R1=5 SELECT=6 START=7 MENU=8.
# Files.pak/launch.sh overrides the face buttons through the cfg file when
# Settings > System > Button layout is Xbox.
# On the keyboard B cancels and Y (or MENU) deletes, as its hint line says.
DEFS += -DOSK_KEY_SYSTEM_IS_BACKSPACE
DEFS += -DCMDR_KEY_OPEN=1
DEFS += -DCMDR_KEY_PARENT=0
DEFS += -DCMDR_KEY_OPERATION=3
DEFS += -DCMDR_KEY_SYSTEM=2
DEFS += -DCMDR_KEY_PAGEUP=4
DEFS += -DCMDR_KEY_PAGEDOWN=5
DEFS += -DCMDR_KEY_SELECT=6
DEFS += -DCMDR_KEY_TRANSFER=7
DEFS += -DCMDR_KEY_MENU=8

# Screen defaults; Files.pak's cfg files set the real size and scale per device.
DEFS += -DAUTOSCALE=1 -DAUTOSCALE_DPI=1 -DPPU_X=3 -DPPU_Y=3 -DSCREEN_BPP=32

# The interface font first, then Source Code Pro from Files.pak/res.
FONT_LIST = '{"$(SYSTEM_RES)/font1.ttf",8},{"SourceCodePro-Semibold.ttf",8},{"SourceCodePro-Regular.ttf",8}'
DEFS += -DFONTS=$(FONT_LIST) -DLOW_DPI_FONTS=$(FONT_LIST)

FLAGS = -Os $(CFLAGS) $$(pkg-config --cflags sdl2) -I. -I$(GFX_DIR) $(DEFS)
CXXFLAGS = $(FLAGS) -std=c++17
LIBS = $(LDFLAGS) -s $$(pkg-config --libs sdl2) -lSDL2_image -lSDL2_ttf

SOURCES = $(wildcard *.cpp)
OBJECTS = $(SOURCES:%.cpp=$(BUILD_DIR)/%.o) $(BUILD_DIR)/SDL2_rotozoom.o

.PHONY: all clean

all: $(PRODUCT)

$(PRODUCT): $(OBJECTS)
	$(CXX) $(CXXFLAGS) $(OBJECTS) -o $@ $(LIBS)

$(BUILD_DIR)/%.o: %.cpp $(wildcard *.h) Makefile
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/SDL2_rotozoom.o: $(GFX_DIR)/SDL2_rotozoom.c Makefile
	@mkdir -p $(BUILD_DIR)
	$(CC) $(FLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR)

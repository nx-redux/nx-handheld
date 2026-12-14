ifeq (,$(CROSS_COMPILE))
$(error missing CROSS_COMPILE for this toolchain)
endif

TARGET = nxlayer
PRODUCT = $(TARGET).elf

CC = $(CROSS_COMPILE)gcc
FLAGS = -Os -Wall -Wl,--gc-sections -s

all:
	$(CC) $(TARGET).c -o $(PRODUCT) $(FLAGS)
clean:
	rm -rf $(PRODUCT)

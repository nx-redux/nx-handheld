###########################################################

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
	$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

ifeq (,$(CROSS_COMPILE))
	$(error missing CROSS_COMPILE for this toolchain)
endif

ifeq (,$(PREFIX))
	$(error missing PREFIX for this toolchain)
endif

###########################################################

include ../../$(PLATFORM)/platform/Makefile.env

###########################################################

TARGET=gametimedb

.PHONY: build clean

CC = $(CROSS_COMPILE)gcc

INCDIR = -I. -I../common/ -I../../$(PLATFORM)/platform/

CFLAGS  += $(OPT) $(INCDIR) -DPLATFORM=\"$(PLATFORM)\" -std=gnu99
LDFLAGS += -s -lsqlite3

PRODUCT= build/$(PLATFORM)/lib$(TARGET).so
OBJDIR = build/$(PLATFORM)

# Objects go under $(OBJDIR), not the source dir. Only the objects the .so
# actually links are compiled.
build:
	mkdir -p $(OBJDIR)
	$(CC) -c -Werror -fpic $(TARGET).c -o $(OBJDIR)/$(TARGET).o $(CFLAGS)
	$(CC) -c -Werror -fpic ../common/utils.c -o $(OBJDIR)/utils.o $(CFLAGS)
	$(CC) -shared -o $(PRODUCT) $(OBJDIR)/$(TARGET).o $(OBJDIR)/utils.o $(LDFLAGS)
	cp "$(TARGET).h" "$(PREFIX_LOCAL)/include"
	cp $(PRODUCT) "$(PREFIX_LOCAL)/lib"

clean:
	rm -f *.o
	rm -rf build
	rm -f $(PREFIX_LOCAL)/include/$(TARGET).h
	rm -f $(PREFIX_LOCAL)/lib/lib$(TARGET).so

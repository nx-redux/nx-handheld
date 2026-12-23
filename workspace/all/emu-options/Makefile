TARGET = options
USE_UI = 1
INCDIR = -I../minarch/ -I../settings/
# Raised emu_overlay_cfg limits so a minarch options.json always fits.
# MUST stay in lockstep with OPTS_SCHEMA_MAX_SECTIONS/_ITEMS_PER_SECTION in
# ../minarch/ma_opts_schema.h (and with the -D line in
# tests/test_opts_minarch.c's build command). Value lists have no limit —
# they are heap-allocated per item.
EXTRA_CFLAGS = -DEMU_OVL_MAX_SECTIONS=32 -DEMU_OVL_MAX_ITEMS=64 -DEMU_OVL_MAX_DESC=512

include ../common/app.mk
include sources.mk

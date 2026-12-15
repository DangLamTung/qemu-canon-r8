MODULE_NAME = ogate
# make OGATE_DIAG=1 adds the diagnostics (DebugMsg capture, LCD HUD, watchdog,
# heap snapshots, Verify). Release builds leave them out.
OGATE_DIAG ?= 0
OG_SRCS = og_core.c og_sensor.c og_rawfe.c og_develop.c og_orca.c og_encoder.c og_memory.c og_presets.c og_revert.c og_6k.c og_menu.c
ifeq ($(OGATE_DIAG),1)
OG_SRCS += og_diag.c
endif
MODULE_CFLAGS += -DOGATE_DIAG=$(OGATE_DIAG)
# Thumb-2 like the R8 core (platform/R8.150: -mthumb, armv7-a): ~25% smaller
# code. Other modules stay armv5te ARM. OGATE_ARM=1 builds the old way.
OGATE_ARM ?= 0
ifneq ($(OGATE_ARM),1)
override MODULE_ARCH = armv7-a
MODULE_CFLAGS += -mthumb
endif
OG_OBJS = $(addprefix $(BUILD_DIR)/,$(OG_SRCS:.c=.o))
# The pieces are linked into one object whose og*/ogate* symbols are made local
# again, so the module exports exactly what the single-file ogate.c exported.
MODULE_OBJS = $(BUILD_DIR)/ogate_all.o
TOP_DIR = ../..

include $(TOP_DIR)/modules/Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/module_complete

$(OG_OBJS): $(BUILD_DIR)/module_strings.h | $(BUILD_DIR)

$(BUILD_DIR)/ogate_all.o: $(OG_OBJS)
	$(LD) -r -o $@.tmp $(OG_OBJS)
	$(OBJCOPY) -w --localize-symbol='og*' $@.tmp $@
	rm -f $@.tmp
	@if $(CROSS_COMPILE)nm -u $@ | grep -E ' og'; then echo 'ogate: undefined og* symbols (see above)'; rm -f $@; exit 1; fi

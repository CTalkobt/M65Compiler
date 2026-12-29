# Makefile for cc45 standard library and runtime
#
# Builds:
#   build/c45.lib        — combined CRT + stdlib archive (ZP calling, cc45's default)
#   build/c45_zp.lib     — same archive under its earlier name
#   build/c45_stack.lib  — combined CRT + stdlib archive (stack calling, -fno-zpcall)
#   build/fonts/*.vfn    — TGI vector fonts from the Hershey fonts (#1286)

CC45 = ../bin/cc45
CA45 = ../bin/ca45
AR45 = ../bin/ar45
FONT45 = ../bin/font45
BUILD = build

# CRT0 modules (stack convention)
CRT_SOURCES = crt0.s45 crt0_mega65.s45 crt_heap.s45 crt_bssinit.s45 sac_debug.s45
CRT_OBJECTS = $(patsubst %.s45,$(BUILD)/%.o45,$(CRT_SOURCES))

# CRT0 modules (ZP convention)
CRT_ZP_SOURCES = crt0_zp.s45 crt0_mega65_zp.s45 crt_heap_zp.s45 crt_bssinit_zp.s45 sac_debug.s45
CRT_ZP_OBJECTS = $(patsubst %.s45,$(BUILD)/%.o45,$(CRT_ZP_SOURCES))

# Stdlib modules. The C sources (stdlib/) are compiled once per calling
# convention; the hand-written assembly (stdlib_asm/) uses the ZP convention
# and is shared by both libraries — stack-convention callers reach it through
# ln45's stack→ZP bridge thunks. A C file with an assembly version is skipped.
STDLIB_ASM_SOURCES = $(sort $(wildcard stdlib_asm/*.s45))
STDLIB_ASM_NAMES = $(basename $(notdir $(STDLIB_ASM_SOURCES)))
STDLIB_C_SOURCES = $(filter-out $(addprefix stdlib/,$(addsuffix .c,$(STDLIB_ASM_NAMES))),$(sort $(wildcard stdlib/*.c)))
STDLIB_ASM_OBJECTS = $(patsubst stdlib_asm/%.s45,$(BUILD)/asm_%.o45,$(STDLIB_ASM_SOURCES))
STDLIB_OBJECTS = $(patsubst stdlib/%.c,$(BUILD)/%.o45,$(STDLIB_C_SOURCES)) \
                 $(STDLIB_ASM_OBJECTS)
STDLIB_ZP_OBJECTS = $(patsubst stdlib/%.c,$(BUILD)/zp_%.o45,$(STDLIB_C_SOURCES)) \
                    $(STDLIB_ASM_OBJECTS)

# Library C sources are written as standard C (signed int/long) with unsigned
# char for PETSCII; cc45's own default makes int/long unsigned too.
# (base-page blocks of 8 bytes: deep stdio call chains overflow $80-$E9 with more)
# (-fno-lto: the library stays machine code, its blocks fixed sizes in the link's choice; #1052)
LIB_CFLAGS = -O2 -fimplicit-function-declaration -fsigned-default -funsigned-char -ffunction-sections -fzp-locals-max=8 -fno-lto

# Rebuild objects when the tools change what they do, or a file they read
# changes. The tools: a hash of each binary ($(BUILD)/<tool>.sum, rewritten
# only when it differs, so a tool relinked unchanged rebuilds nothing). The
# files: each object's own dependency file (-MD: the headers and .include's
# it read), not every header.
C_TOOL_DEPS = $(BUILD)/cc45.sum $(BUILD)/ca45.sum
ASM_TOOL_DEPS = $(BUILD)/ca45.sum

$(BUILD)/%.sum: ../bin/% | $(BUILD)
	@s=$$(sha256sum $< | cut -d' ' -f1); [ -f $@ ] && [ "$$(cat $@)" = "$$s" ] || echo "$$s" > $@

# (the objects' dependency files are read at the end: their rules must not
# become the default goal)
.DEFAULT_GOAL := all

.PHONY: lint
.PHONY: all clean

# <tgi.h>'s vector fonts: the Hershey fonts (third_party/hershey-fonts) as .vfn files (#1286)
HERSHEY_DIR = ../third_party/hershey-fonts
VFN_FONTS = $(patsubst $(HERSHEY_DIR)/%.jhf,$(BUILD)/fonts/%.vfn,$(sort $(wildcard $(HERSHEY_DIR)/*.jhf)))

all: $(BUILD)/c45.lib $(BUILD)/c45_zp.lib $(BUILD)/c45_stack.lib $(BUILD)/tuneplay.o45 $(VFN_FONTS) $(BUILD)/fonts/COPYING

# --- Rules ---

$(BUILD)/%.o45: %.s45 $(ASM_TOOL_DEPS) | $(BUILD)
	$(CA45) -c -MD $< -o $@

# a section per proc / .split: ln45 drops the routines a program does not reach
$(BUILD)/asm_%.o45: stdlib_asm/%.s45 $(ASM_TOOL_DEPS) | $(BUILD)
	$(CA45) -c -MD -ffunction-sections $< -o $@

$(BUILD)/%.o45: stdlib/%.c $(C_TOOL_DEPS) | $(BUILD)
	$(CC45) -c -MD -fno-zpcall $(LIB_CFLAGS) $< -o $@

$(BUILD)/zp_%.o45: stdlib/%.c $(C_TOOL_DEPS) | $(BUILD)
	$(CC45) -c -MD -fzpcall $(LIB_CFLAGS) $< -o $@

$(BUILD)/c45_stack.lib: $(CRT_OBJECTS) $(STDLIB_OBJECTS) | $(BUILD)
	rm -f $@
	$(AR45) c $@ $(CRT_OBJECTS) $(STDLIB_OBJECTS)

$(BUILD)/c45.lib: $(CRT_ZP_OBJECTS) $(STDLIB_ZP_OBJECTS) | $(BUILD)
	rm -f $@
	$(AR45) c $@ $(CRT_ZP_OBJECTS) $(STDLIB_ZP_OBJECTS)

$(BUILD)/c45_zp.lib: $(BUILD)/c45.lib
	cp $< $@

# tune45 play --emulator / --send: the player program (linked with the tunes)
$(BUILD)/tuneplay.o45: tools/tuneplay.c $(C_TOOL_DEPS) | $(BUILD)
	$(CC45) -c -MD -O2 -fno-lto $< -o $@

$(BUILD)/fonts/%.vfn: $(HERSHEY_DIR)/%.jhf $(FONT45)
	@mkdir -p $(BUILD)/fonts
	$(FONT45) convert $< --vfn -o $@

# (the acknowledgements the fonts' licence wants beside them)
$(BUILD)/fonts/COPYING: $(HERSHEY_DIR)/COPYING
	@mkdir -p $(BUILD)/fonts
	cp $< $@

$(BUILD):
	mkdir -p $(BUILD)

# The library through the linters (#199): its C with cl45, in both calling
# conventions and with the options it is compiled with, its assembly with
# al45, with its style rules (#611: the layout af45 gives it). Prints the
# findings (none: the library is kept clean; a suppression in it has its
# reason beside it). cc45's own warnings are the build's.
lint:
	@{ for f in $(STDLIB_C_SOURCES); do \
	       ../bin/cl45 -fzpcall $(LIB_CFLAGS) $$f 2>/dev/null; \
	       ../bin/cl45 -fno-zpcall $(LIB_CFLAGS) $$f 2>/dev/null; \
	   done; \
	   for f in $(STDLIB_ASM_SOURCES) $(sort $(wildcard crt0*.s45)); do \
	       ../bin/al45 -c --checks='mega65-style-*' -Istdlib_asm -Iinclude $$f 2>&1; \
	   done; } | sort -u

clean:
	rm -rf $(BUILD)

# each object's dependency file (cc45 / ca45 -MD): the headers and includes it read
-include $(wildcard $(BUILD)/*.d)

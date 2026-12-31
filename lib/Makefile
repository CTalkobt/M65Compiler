# Makefile for cc45 standard library and runtime
#
# Builds:
#   build/c45.lib        — combined CRT + stdlib archive (ZP calling, cc45's default)
#   build/c45_zp.lib     — same archive under its earlier name
#   build/c45_stack.lib  — combined CRT + stdlib archive (stack calling, -fno-zpcall)
#   build/fonts/*.vfn    — TGI vector fonts from the Hershey fonts (#1286)
#   build/c64/c64.lib    — the C64's (cc45 --target=c64, the ZP convention; phase 1:
#                          a part of the library)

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

all: $(BUILD)/c45.lib $(BUILD)/c45_zp.lib $(BUILD)/c45_stack.lib $(BUILD)/tuneplay.o45 $(VFN_FONTS) $(BUILD)/fonts/COPYING \
     $(BUILD)/c64/c64.lib $(BUILD)/c64/c64_stack.lib $(BUILD)/c64/psid_c64.o45

# --- The C64's library (cc45 --target=c64): build/c64/c64.lib ---
# crt0_c64.s45, the C64's own routines (c64/: no hardware multiplier, the
# KERNAL's CHROUT ...) and the library's files that build for the 6502 (ca45
# --target=c64 lowers their 45GS02 instructions); the list grows as the C64
# work goes on (C64_PLAN.md)
C64_BUILD = $(BUILD)/c64
C64_OWN = $(sort $(wildcard c64/*.s45))
# (c64/asm.list: stdlib_asm files with no MEGA65 hardware; c64/c.list: stdlib C
# files that compile for the 6502)
C64_ASM = $(shell cat c64/asm.list)
C64_C = $(shell cat c64/c.list)
C64_OBJECTS = $(C64_BUILD)/crt0_c64.o45 \
              $(patsubst c64/%.s45,$(C64_BUILD)/c64_%.o45,$(C64_OWN)) \
              $(patsubst %,$(C64_BUILD)/asm_%.o45,$(C64_ASM)) \
              $(patsubst %,$(C64_BUILD)/%.o45,$(C64_C))
# c64_stack.lib (-fno-zpcall): the C files compiled for the stack convention,
# the rest shared (as c45_stack.lib's: a pointer to a library function is then
# one of the stack convention, which ln45's thunks do not bridge)
C64_STACK_OBJECTS = $(filter-out $(patsubst %,$(C64_BUILD)/%.o45,$(C64_C)),$(C64_OBJECTS)) \
                    $(patsubst %,$(C64_BUILD)/stack_%.o45,$(C64_C))

.PHONY: c64
c64: $(C64_BUILD)/c64.lib $(C64_BUILD)/c64_stack.lib $(C64_BUILD)/psid_c64.o45

# tune45 convert --sid: a PSID file's init and play around the tune player
$(C64_BUILD)/psid_c64.o45: tools/psid_c64.s45 $(ASM_TOOL_DEPS) | $(C64_BUILD)
	$(CA45) --target=c64 -c $< -o $@

$(C64_BUILD)/crt0_c64.o45: crt0_c64.s45 $(ASM_TOOL_DEPS) | $(C64_BUILD)
	$(CA45) --target=c64 -c -MD $< -o $@

$(C64_BUILD)/c64_%.o45: c64/%.s45 $(ASM_TOOL_DEPS) | $(C64_BUILD)
	$(CA45) --target=c64 -c -MD -ffunction-sections $< -o $@

$(C64_BUILD)/asm_%.o45: stdlib_asm/%.s45 $(ASM_TOOL_DEPS) | $(C64_BUILD)
	$(CA45) --target=c64 -c -MD -ffunction-sections $< -o $@

$(C64_BUILD)/%.o45: stdlib/%.c $(C_TOOL_DEPS) | $(C64_BUILD)
	$(CC45) --target=c64 -c -MD -fzpcall $(LIB_CFLAGS) $< -o $@

$(C64_BUILD)/stack_%.o45: stdlib/%.c $(C_TOOL_DEPS) | $(C64_BUILD)
	$(CC45) --target=c64 -c -MD -fno-zpcall $(LIB_CFLAGS) $< -o $@

$(C64_BUILD)/c64.lib: $(C64_OBJECTS) | $(C64_BUILD)
	$(AR45) c $@ $(C64_OBJECTS)

$(C64_BUILD)/c64_stack.lib: $(C64_STACK_OBJECTS) | $(C64_BUILD)
	$(AR45) c $@ $(C64_STACK_OBJECTS)

$(C64_BUILD):
	mkdir -p $(C64_BUILD)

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
	$(AR45) c $@ $(CRT_OBJECTS) $(STDLIB_OBJECTS)

$(BUILD)/c45.lib: $(CRT_ZP_OBJECTS) $(STDLIB_ZP_OBJECTS) | $(BUILD)
	$(AR45) c $@ $(CRT_ZP_OBJECTS) $(STDLIB_ZP_OBJECTS)

# (copied beside it and renamed into place, as ar45 writes a library: #1356)
$(BUILD)/c45_zp.lib: $(BUILD)/c45.lib
	cp $< $@.tmp && mv -f $@.tmp $@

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
-include $(wildcard $(BUILD)/*.d) $(wildcard $(C64_BUILD)/*.d)

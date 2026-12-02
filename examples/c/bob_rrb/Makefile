# bob_rrb — <bob.h>'s software sprites on the raster rewrite buffer:
# balls as GOTOX tokens and characters after the TGI screen's rows
#
# Usage:
#   make              Build bob_rrb.prg
#   make check        Build rrbcheck.prg (150 frames, then reports)
#   make clean        Remove build artifacts
#   make run          Build and run in xemu (if available)

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include
XEMU = xemu-xmega65

TARGET = bob_rrb.prg

.PHONY: all clean run check

all: $(TARGET)

main.o45: main.c
	$(CC45) -O2 $(INCLUDES) -c main.c -o main.o45

$(TARGET): main.o45 $(STDLIB)
	$(LN45) -basic -M bob_rrb.map -o $(TARGET) main.o45 $(STDLIB)

check: main.c $(STDLIB)
	$(CC45) -O2 -DBOB_CHECK $(INCLUDES) main.c -o rrbcheck.prg

clean:
	rm -f main.o45 main.o45.s45 $(TARGET) bob_rrb.map rrbcheck.prg

run: $(TARGET)
	$(XEMU) -prgmode 65 -prg $(TARGET)

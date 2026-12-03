# comets — <particle.h>'s emitters with <bob.h>'s software sprites: balls
# with fiery tails, blowing up when they touch
#
# Usage:
#   make              Build comets.prg
#   make check        Build ccheck.prg (300 frames, then reports)
#   make clean        Remove build artifacts
#   make run          Build and run in xemu (if available)

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include
XEMU = xemu-xmega65

TARGET = comets.prg

.PHONY: all clean run check

all: $(TARGET)

main.o45: main.c
	$(CC45) -O2 $(INCLUDES) -c main.c -o main.o45

$(TARGET): main.o45 $(STDLIB)
	$(LN45) -basic -M comets.map -o $(TARGET) main.o45 $(STDLIB)

check: main.c $(STDLIB)
	$(CC45) -O2 -DCOMETS_CHECK $(INCLUDES) main.c -o ccheck.prg

clean:
	rm -f main.o45 main.o45.s45 $(TARGET) comets.map ccheck.prg

run: $(TARGET)
	$(XEMU) -prgmode 65 -prg $(TARGET)

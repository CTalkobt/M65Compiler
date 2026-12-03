# particles — <particle.h>'s emitters: a fire, two torches and random
# fireworks on the 320x200 full-colour TGI screen
#
# Usage:
#   make              Build particles.prg
#   make check        Build pcheck.prg (300 frames, then reports)
#   make clean        Remove build artifacts
#   make run          Build and run in xemu (if available)

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include
XEMU = xemu-xmega65

TARGET = particles.prg

.PHONY: all clean run check

all: $(TARGET)

main.o45: main.c
	$(CC45) -O2 $(INCLUDES) -c main.c -o main.o45

$(TARGET): main.o45 $(STDLIB)
	$(LN45) -basic -M particles.map -o $(TARGET) main.o45 $(STDLIB)

check: main.c $(STDLIB)
	$(CC45) -O2 -DPARTICLE_CHECK $(INCLUDES) main.c -o pcheck.prg

clean:
	rm -f main.o45 main.o45.s45 $(TARGET) particles.map pcheck.prg

run: $(TARGET)
	$(XEMU) -prgmode 65 -prg $(TARGET)

# fortune — a small TCP server: a fortune, then an echo (<net.h>)
#
# Usage:
#   make              Build fortune.prg and fortune.d81 (FORTUNE on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "FORTUNE"

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = fortune.prg

.PHONY: all clean demo demo-prg

all: $(TARGET) fortune.d81

fortune.o45: fortune.c
	$(CC45) -O2 $(INCLUDES) -c fortune.c -o fortune.o45

$(TARGET): fortune.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) fortune.o45 $(STDLIB)

fortune.d81: $(TARGET)
	rm -f fortune.d81
	$(DISK45) create fortune.d81 -n "FORTUNE" -i "45"
	$(DISK45) add fortune.d81 $(TARGET) "FORTUNE"

clean:
	rm -f fortune.o45 fortune.o45.s45 fortune_demo.o45 fortune_demo.prg $(TARGET) fortune.d81

# the unattended check on a MEGA65 (demo.sh): PC_IP is compiled in
PC_IP ?= 192.168.1.96
demo-prg:
	rm -f fortune_demo.o45 fortune_demo.prg
	$(CC45) -O2 $(INCLUDES) -DDEMO '-DPC_IP="$(PC_IP)"' -c fortune.c -o fortune_demo.o45
	$(LN45) -basic -o fortune_demo.prg fortune_demo.o45 $(STDLIB)

demo:
	./demo.sh

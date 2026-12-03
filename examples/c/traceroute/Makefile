# traceroute — the routers on the way to a host (<net.h>, #881), as the traceroute command
#
# Usage:
#   make              Build traceroute.prg and traceroute.d81 (TRACEROUTE on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "TRACEROUTE" : REM WWW.CNN.COM
# Or send it with etherload (no RUN line: no host) and type
#   RUN : REM WWW.CNN.COM

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = traceroute.prg

.PHONY: all clean

all: $(TARGET) traceroute.d81

traceroute.o45: traceroute.c
	$(CC45) -O2 $(INCLUDES) -c traceroute.c -o traceroute.o45

$(TARGET): traceroute.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) traceroute.o45 $(STDLIB)

traceroute.d81: $(TARGET)
	rm -f traceroute.d81
	$(DISK45) create traceroute.d81 -n "TRACEROUTE" -i "45"
	$(DISK45) add traceroute.d81 $(TARGET) "TRACEROUTE"

clean:
	rm -f traceroute.o45 traceroute.o45.s45 $(TARGET) traceroute.d81

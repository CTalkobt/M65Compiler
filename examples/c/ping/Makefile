# ping — ICMP echo over the Ethernet port (<net.h>), as the ping command
#
# Usage:
#   make              Build ping.prg and ping.d81 (PING on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "PING" : REM WWW.CNN.COM
# Or send it with etherload (no RUN line: no host) and type
#   RUN : REM WWW.CNN.COM

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = ping.prg

.PHONY: all clean

all: $(TARGET) ping.d81

ping.o45: ping.c
	$(CC45) -O2 $(INCLUDES) -c ping.c -o ping.o45

$(TARGET): ping.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) ping.o45 $(STDLIB)

ping.d81: $(TARGET)
	rm -f ping.d81
	$(DISK45) create ping.d81 -n "PING" -i "45"
	$(DISK45) add ping.d81 $(TARGET) "PING"

clean:
	rm -f ping.o45 ping.o45.s45 $(TARGET) ping.d81

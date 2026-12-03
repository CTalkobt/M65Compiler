# ntptime — the network's time (SNTP, <net.h>'s net_sntp) beside the RTC's,
# and the RTC set from it
#
# Usage:
#   make              Build ntptime.prg and ntptime.d81 (NTPTIME on it)
#   make check        Build ntpcheck.prg (a fixed time formatted, no network)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "NTPTIME" : REM POOL.NTP.ORG, -5
# Or send it with etherload (no RUN line) and type
#   RUN : REM POOL.NTP.ORG, -5

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = ntptime.prg

.PHONY: all clean check

all: $(TARGET) ntptime.d81

ntptime.o45: ntptime.c
	$(CC45) -O2 $(INCLUDES) -c ntptime.c -o ntptime.o45

$(TARGET): ntptime.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) ntptime.o45 $(STDLIB)

ntptime.d81: $(TARGET)
	rm -f ntptime.d81
	$(DISK45) create ntptime.d81 -n "NTPTIME" -i "45"
	$(DISK45) add ntptime.d81 $(TARGET) "NTPTIME"

check: ntptime.c $(STDLIB)
	$(CC45) -O2 -DNTPTIME_CHECK $(INCLUDES) ntptime.c -o ntpcheck.prg

clean:
	rm -f ntptime.o45 ntptime.o45.s45 $(TARGET) ntptime.d81 ntpcheck.prg

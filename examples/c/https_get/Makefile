# https_get — a page over HTTPS (<tls.h> over <net.h>)
#
# Usage:
#   make              Build https_get.prg and https_get.d81 (HTTPSGET on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "HTTPSGET" : REM EXAMPLE.COM/

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = https_get.prg

.PHONY: all clean

all: $(TARGET) https_get.d81

https_get.o45: https_get.c
	$(CC45) -O2 $(INCLUDES) -c https_get.c -o https_get.o45

$(TARGET): https_get.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) https_get.o45 $(STDLIB)

https_get.d81: $(TARGET)
	rm -f https_get.d81
	$(DISK45) create https_get.d81 -n "HTTPS GET" -i "45"
	$(DISK45) add https_get.d81 $(TARGET) "HTTPSGET"

clean:
	rm -f https_get.o45 https_get.o45.s45 $(TARGET) https_get.d81

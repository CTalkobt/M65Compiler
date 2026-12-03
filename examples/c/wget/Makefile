# wget — a page over HTTP or HTTPS (<http.h>), shown or saved
#
# Usage:
#   make              Build wget.prg and wget.d81 (WGET on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "WGET" : REM EXAMPLE.COM/

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = wget.prg

.PHONY: all clean

all: $(TARGET) wget.d81

wget.o45: wget.c
	$(CC45) -O2 $(INCLUDES) -c wget.c -o wget.o45

$(TARGET): wget.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) wget.o45 $(STDLIB)

wget.d81: $(TARGET)
	rm -f wget.d81
	$(DISK45) create wget.d81 -n "WGET" -i "45"
	$(DISK45) add wget.d81 $(TARGET) "WGET"

clean:
	rm -f wget.o45 wget.o45.s45 $(TARGET) wget.d81

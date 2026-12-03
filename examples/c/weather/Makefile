# weather — the weather in a line from wttr.in (<http.h>, plain HTTP)
#
# Usage:
#   make              Build weather.prg and weather.d81 (WEATHER on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "WEATHER" : REM LONDON

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = weather.prg

.PHONY: all clean

all: $(TARGET) weather.d81

weather.o45: weather.c
	$(CC45) -O2 $(INCLUDES) -c weather.c -o weather.o45

$(TARGET): weather.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) weather.o45 $(STDLIB)

weather.d81: $(TARGET)
	rm -f weather.d81
	$(DISK45) create weather.d81 -n "WEATHER" -i "45"
	$(DISK45) add weather.d81 $(TARGET) "WEATHER"

clean:
	rm -f weather.o45 weather.o45.s45 $(TARGET) weather.d81

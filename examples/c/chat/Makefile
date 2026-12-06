# chat — UDP messages between the MEGA65 and a PC (<net.h>)
#
# Usage:
#   make              Build chat.prg and chat.d81 (CHAT on it)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "CHAT" : REM 192.168.1.96

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include

TARGET = chat.prg

.PHONY: all clean demo demo-prg

all: $(TARGET) chat.d81

chat.o45: chat.c
	$(CC45) -O2 $(INCLUDES) -c chat.c -o chat.o45

$(TARGET): chat.o45 $(STDLIB)
	$(LN45) -basic -o $(TARGET) chat.o45 $(STDLIB)

chat.d81: $(TARGET)
	rm -f chat.d81
	$(DISK45) create chat.d81 -n "CHAT" -i "45"
	$(DISK45) add chat.d81 $(TARGET) "CHAT"

clean:
	rm -f chat.o45 chat.o45.s45 chat_demo.o45 chat_demo.prg $(TARGET) chat.d81

# the unattended check on a MEGA65 (demo.sh): PC_IP is compiled in
PC_IP ?= 192.168.1.96
demo-prg:
	rm -f chat_demo.o45 chat_demo.prg
	$(CC45) -O2 $(INCLUDES) -DDEMO '-DPC_IP="$(PC_IP)"' -c chat.c -o chat_demo.o45
	$(LN45) -basic -o chat_demo.prg chat_demo.o45 $(STDLIB)

demo:
	./demo.sh

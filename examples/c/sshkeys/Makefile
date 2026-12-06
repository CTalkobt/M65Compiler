# sshkeys — SSH keys on the MEGA65: sshkeygen (a key pair, OpenSSH's files)
# and sshcopyid (a public key into a server's authorized_keys)
#
# Usage:
#   make              Build sshkeygen.prg, sshcopyid.prg and sshkeys.d81 (both on it)
#   make keygen-demo  Build sshkeygen_demo.prg (no keyboard: makes "demokey"; make test runs it in xemu)
#   make demo-prg     Build sshcopyid_demo.prg, the automatic run (PC_IP=a.b.c.d: the PC with the
#                     OpenSSH container of examples/c/sshterm, given the results)
#   make demo         Run the sshcopyid demo on a MEGA65 (demo.sh)
#   make clean        Remove build artifacts
#
# On a MEGA65 with the disk mounted:  RUN "SSHKEYGEN"  /  RUN "SSHCOPYID"

ROOT = ../../..
CC45 = $(ROOT)/bin/cc45
LN45 = $(ROOT)/bin/ln45
DISK45 = $(ROOT)/bin/disk45
STDLIB = $(ROOT)/lib/build/c45.lib
INCLUDES = -I$(ROOT)/lib/include
PC_IP ?= 192.168.1.96

.PHONY: all clean demo demo-prg keygen-demo

all: sshkeygen.prg sshcopyid.prg sshkeys.d81

%.o45: %.c
	$(CC45) -O2 $(INCLUDES) -c $< -o $@

%.prg: %.o45 $(STDLIB)
	$(LN45) -basic -o $@ $< $(STDLIB)

sshkeys.d81: sshkeygen.prg sshcopyid.prg
	rm -f sshkeys.d81
	$(DISK45) create sshkeys.d81 -n "SSH KEYS" -i "45"
	$(DISK45) add sshkeys.d81 sshkeygen.prg "SSHKEYGEN"
	$(DISK45) add sshkeys.d81 sshcopyid.prg "SSHCOPYID"

keygen-demo:
	rm -f sshkeygen_demo.o45 sshkeygen_demo.prg
	$(CC45) -O2 $(INCLUDES) -DDEMO -c sshkeygen.c -o sshkeygen_demo.o45
	$(LN45) -basic -o sshkeygen_demo.prg sshkeygen_demo.o45 $(STDLIB)

# (always rebuilt: PC_IP is compiled in)
demo-prg:
	rm -f sshcopyid_demo.o45 sshcopyid_demo.prg
	$(CC45) -O2 $(INCLUDES) -DDEMO '-DPC_IP="$(PC_IP)"' -c sshcopyid.c -o sshcopyid_demo.o45
	$(LN45) -basic -o sshcopyid_demo.prg sshcopyid_demo.o45 $(STDLIB)

demo:
	./demo.sh

clean:
	rm -f *.o45 *.o45.s45 sshkeygen.prg sshcopyid.prg sshkeygen_demo.prg sshcopyid_demo.prg sshkeys.d81

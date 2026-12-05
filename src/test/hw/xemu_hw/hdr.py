# hdr.py — run_xemu_hw.sh's (#782): hdr.inc, the Ethernet, IP and UDP headers
# of the datagram hw_save.s45 sends (42 bytes), for its payload's length
#     python3 hdr.py OUT PC_MAC PC_IP SRC_IP PAYLOAD_LEN
# Our MAC (bytes 6-11) is 0 here: hw_save.s45 copies it at run time. UDP
# 4591 -> 4590, its checksum 0 (none, as IPv4 allows); the IP header's
# checksum computed here.
import sys

out, pc_mac, pc_ip, src_ip, pl = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5])
mac = [int(b, 16) for b in pc_mac.split(":")]
dst = [int(b) for b in pc_ip.split(".")]
src = [int(b) for b in src_ip.split(".")]
ulen = 8 + pl
tlen = 20 + ulen
ip = [0x45, 0, tlen >> 8, tlen & 255, 0, 0, 0, 0, 64, 17, 0, 0] + src + dst
s = sum((ip[i] << 8) | ip[i + 1] for i in range(0, 20, 2))
while s >> 16:
    s = (s & 0xFFFF) + (s >> 16)
s = ~s & 0xFFFF
ip[10], ip[11] = s >> 8, s & 255
udp = [4591 >> 8, 4591 & 255, 4590 >> 8, 4590 & 255, ulen >> 8, ulen & 255, 0, 0]
lines = [mac, [0] * 6, [8, 0], ip, udp]
with open(out, "w") as f:
    f.write("; hdr.inc — run_xemu_hw.sh's hdr.py: the datagram's headers\n")
    for l in lines:
        f.write("    .byte " + ", ".join("$%02X" % b for b in l) + "\n")

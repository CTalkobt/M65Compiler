#!/usr/bin/env python3
"""check_reg_bits.py — mega65.h's VIC register bits against the MEGA65 register map (#842)

Every single-bit macro (#define NAME 0xMASK) under a "/* ===== $Dxxx (...) bits"
heading of lib/include/mega65.h must be the bit iomap.txt describes for that
register under the same name (or a name ALIASES gives). The lines of iomap.txt
are below as they are in mega65-core (3c0c27feb, iomap.txt), which is not part
of this repository; a new register's bits get its lines added here.

Exit 0 when every macro matches, 1 otherwise (each difference printed).
"""
import os
import re
import sys

IOMAP = """
C64 $D011.3 VIC-II:RSEL 24/25 row select
C64 $D011.4 VIC-II:BLNK Enable display: 0 = blank the display, 1 = show the display
C64 $D011.5 VIC-II:BMM bitmap mode
C64 $D011.6 VIC-II:ECM extended background mode
C64 $D011.7 VIC-II:RC8 raster compare bit 8
C64 $D016.3 VIC-II:CSEL 38/40 column select
C64 $D016.4 VIC-II:MCM Multi-colour mode
C64 $D016.5 VIC-II:RST Disables video output on MAX Machine(tm) VIC-II 6566.  Ignored on normal C64s and the MEGA65
C64 $D019.0 VIC-II:RIRQ raster compare indicate or acknowledge
C64 $D019.1 VIC-II:ISBC sprite:bitmap collision indicate or acknowledge
C64 $D019.2 VIC-II:ISSC sprite:sprite collision indicate or acknowledge
C64 $D019.3 VIC-II:ILP light pen indicate or acknowledge
C65 $D030.0 VIC-III:CRAM2K Map 2nd KB of colour RAM @ $DC00-$DFFF
C65 $D030.1 VIC-III:EXTSYNC Enable external video sync (genlock input)
C65 $D030.2 VIC-III:PAL Use PALETTE ROM (0) or RAM (1) entries for colours 0 - 15
C65 $D030.3 VIC-III:ROM8 Map C65 ROM @ $8000
C65 $D030.4 VIC-III:ROMA Map C65 ROM @ $A000
C65 $D030.5 VIC-III:ROMC Map C65 ROM @ $C000
C65 $D030.6 VIC-III:CROM9 Select between C64 and C65 charset (not implemented)
C65 $D030.7 VIC-III:ROME Map C65 ROM @ $E000
C65 $D031.0 VIC-III:INT Enable VIC-III interlaced mode
C65 $D031.1 VIC-III:MONO Enable VIC-III MONO composite video output (colour if disabled)
C65 $D031.2 VIC-III:H1280 Enable 1280 horizontal pixels (not implemented, disables PALEMU)
C65 $D031.3 VIC-III:V400 Enable 400 vertical pixels (disables PALEMU)
C65 $D031.4 VIC-III:BPM Bit-Plane Mode
C65 $D031.5 VIC-III:ATTR Enable extended attributes and 8 bit colour entries
C65 $D031.6 VIC-III:FAST Enable C65 FAST mode (~3.5MHz)
C65 $D031.7 VIC-III:H640 Enable C64 640 horizontal pixels / 80 column mode
GS $D054.0 VIC-IV:CHR16 enable 16-bit character numbers (two screen bytes per character)
GS $D054.1 VIC-IV:FCLRLO enable full-colour mode for character numbers <=$FF
GS $D054.2 VIC-IV:FCLRHI enable full-colour mode for character numbers >$FF
GS $D054.3 VIC-IV:SMTH video output horizontal smoothing enable
GS $D054.4 VIC-IV:SPR!H640 Sprite H640 enable
GS $D054.5 VIC-IV:PALEMU Enable PAL CRT-like scan-line emulation (disabled by V400 or H1280)
GS $D054.6 VIC-IV:VFAST MEGA65 FAST mode (40.5MHz)
GS $D054.7 VIC-IV:ALPHEN Alpha compositor enable
"""

# the header's name (its prefix off) for a field iomap.txt names otherwise
ALIASES = {
    "RST8": "RC8",
    "DEN": "BLNK",
    "ALPHAEN": "ALPHEN",
    "IRQ_RASTER": "RIRQ",
    "IRQ_SPRITE": "ISBC",
    "IRQ_SCOLL": "ISSC",
    "IRQ_LP": "ILP",
}


def fields():
    out = {}
    for line in IOMAP.strip().splitlines():
        m = re.match(r"\S+ \$(D[0-9A-F]{3})\.(\d) [^:]+:(\S+)", line)
        if m:
            out[(m.group(1), int(m.group(2)))] = m.group(3).replace("!", "")
    return out


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
    header = os.path.join(root, "lib", "include", "mega65.h")
    regs = fields()
    errors, checked = [], 0
    addr = None
    with open(header) as f:
        for n, line in enumerate(f, 1):
            h = re.match(r"/\* =+ \$(D[0-9A-F]{3})\b.*\bbits\b", line)
            if h:
                addr = h.group(1)
                continue
            if line.startswith("/* ====="):
                addr = None
                continue
            m = re.match(r"#define\s+(VIC[34]_\w+)\s+0x([0-9A-Fa-f]+)\b", line)
            if not (m and addr):
                continue
            name, mask = m.group(1), int(m.group(2), 16)
            if mask == 0 or mask & (mask - 1):
                continue                       # (not a single bit)
            bit = mask.bit_length() - 1
            short = re.sub(r"^VIC[34]_", "", name)
            want = regs.get((addr, bit))
            checked += 1
            if want is None:
                errors.append(f"mega65.h:{n}: {name} is ${addr} bit {bit}, which the register map here does not list")
            elif ALIASES.get(short, short) != want:
                errors.append(f"mega65.h:{n}: {name} is ${addr} bit {bit}, which is {want} in iomap.txt")
    for e in errors:
        print(e)
    if checked == 0:
        print("check_reg_bits: no register bits found in mega65.h")
        return 1
    print(f"Register bit checks: {checked - len(errors)} passed, {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

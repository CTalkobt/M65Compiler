/* test_romram_xemu.c — <rom_ram.h> (#339): the C64 ROM space as RAM
 *
 * Results at $C0C0 (01 = pass):
 *   [0] romram_ranges: ROMRAM_C64's two ranges; NULL for an unknown
 *       region; romram_enable of no region or an unknown one is 0
 *   [1] protected (C65 mode's default): DMA writes to $2A000 and $2FFF0
 *       are ignored
 *   [2] romram_enable(ROMRAM_C64) is 1; DMA writes to the ends of both
 *       ranges read back
 *   [3] romram_protect: writes ignored again, the contents kept
 *   [4] __romram_exit (crt0's __exit calls it) protects what was left
 *       writable; writes left on at the end: the program still returns
 * The protection is checked by what it does (a write taking or not), not by
 * $D67D bit 2: a MEGA65 reads that register as $00 outside the hypervisor
 * (xemu shows the bit; #951)
 *   [5] $AA sentinel
 */
#include <rom_ram.h>
#include <dma.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char buf[16], back[16];

asm(".extern __romram_exit");

static void put(unsigned long at, unsigned char v) {
    memset(buf, v, 16);
    dma_copy_far(at, (unsigned long)(unsigned)buf, 16);
}

/* 1 when a DMA write to at takes: its 16 bytes' complement written, read
   back, the bytes put back. (The protection checked by what it does, as
   romram_enable does: on a MEGA65 $D67D reads $00 outside the hypervisor,
   whatever the protection; xemu shows bit 2, #951.) */
static unsigned char takes(unsigned long at) {
    static unsigned char was[16];
    unsigned char i, t;
    dma_copy_far((unsigned long)(unsigned)was, at, 16);
    for (i = 0; i < 16; i++) buf[i] = (unsigned char)~was[i];
    dma_copy_far(at, (unsigned long)(unsigned)buf, 16);
    dma_copy_far((unsigned long)(unsigned)back, at, 16);
    t = memcmp(back, was, 16) != 0;
    if (t) dma_copy_far(at, (unsigned long)(unsigned)was, 16);
    return t;
}

static unsigned char is(unsigned long at, unsigned char v) {
    unsigned char i;
    memset(back, (unsigned char)~v, 16);
    dma_copy_far((unsigned long)(unsigned)back, at, 16);
    for (i = 0; i < 16; i++) if (back[i] != v) return 0;
    return 1;
}

int main(void) {
    const unsigned long *r = romram_ranges(ROMRAM_C64);
    unsigned char ok;

    OUT[0] = r && r[0] == 2 && r[1] == 0x2A000UL && r[2] == 0x2BFFFUL && r[3] == 0x2E000UL && r[4] == 0x2FFFFUL &&
             romram_ranges(2) == 0 && romram_enable(0) == 0 && romram_enable(2) == 0;

    /* the ROM's bytes there, a write of their complement, the same bytes */
    OUT[1] = !takes(0x2A000UL) && !takes(0x2FFF0UL);

    ok = romram_enable(ROMRAM_C64) == 1;
    put(0x2A000UL, 0x5A);
    put(0x2BFF0UL, 0x5B);
    put(0x2E000UL, 0x5C);
    put(0x2FFF0UL, 0x5D);
    if (!is(0x2A000UL, 0x5A) || !is(0x2BFF0UL, 0x5B) || !is(0x2E000UL, 0x5C) || !is(0x2FFF0UL, 0x5D)) ok = 0;
    OUT[2] = ok;

    romram_protect();
    ok = 1;
    put(0x2A000UL, 0xA5);
    put(0x2FFF0UL, 0xA5);
    if (!is(0x2A000UL, 0x5A) || !is(0x2FFF0UL, 0x5D)) ok = 0;
    OUT[3] = ok;

    /* crt0's exit hook: protects what was left writable */
    ok = romram_enable(ROMRAM_C64) == 1 && takes(0x2E000UL);
    asm("jsr __romram_exit");
    if (takes(0x2E000UL) || takes(0x2A000UL)) ok = 0;
    OUT[4] = ok && romram_enable(ROMRAM_C64);   /* (left on: __exit protects it) */
    OUT[5] = 0xAA;
    return 0;
}

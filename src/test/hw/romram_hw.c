/* romram_hw.c — what the ROM area's write protection does on a MEGA65 (#951):
 * at the start, after romram_enable and after romram_protect: $D67D, and
 * whether a DMA write and a CPU write (a 28-bit pointer) to the C64 ROM area
 * take. Each write is undone (the area's bytes put back) when it took.
 * Logged with net_log (UDP 6666).
 *
 *     src/test/hw/run_hw.sh src/test/hw/romram_hw.c
 */
#include <net.h>
#include <rom_ram.h>
#include <dma.h>
#include <string.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define HCPU (*(volatile unsigned char *)0xD67D)

static unsigned char orig[16], buf[16], back[16];

/* a DMA write of the complement to at: 1 when it took (then undone) */
static unsigned char dma_takes(unsigned long at) {
    unsigned char i, took;
    dma_copy_far((unsigned long)(unsigned)orig, at, 16);
    for (i = 0; i < 16; i++) buf[i] = (unsigned char)~orig[i];
    dma_copy_far(at, (unsigned long)(unsigned)buf, 16);
    dma_copy_far((unsigned long)(unsigned)back, at, 16);
    took = memcmp(back, buf, 16) == 0;
    if (memcmp(back, orig, 16)) dma_copy_far(at, (unsigned long)(unsigned)orig, 16);   /* (undone) */
    return took;
}

/* a CPU write of the complement through a 28-bit pointer: 1 when it took (then undone) */
static unsigned char cpu_takes(unsigned long at) {
    unsigned char __far *p = (unsigned char __far *)at;
    unsigned char o = *p, took;
    *p = (unsigned char)~o;
    took = *p == (unsigned char)~o;
    if (*p != o) *p = o;
    return took;
}

static void state(const char *when) {
    net_log("%s: $D67D=$%02X, DMA WRITE TAKES %u, CPU WRITE TAKES %u", when, HCPU, dma_takes(0x2A000UL),
            cpu_takes(0x2A020UL));
}

int main(void) {
    unsigned char r;
    if (net_init() || net_dhcp()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- ROMRAM_HW");
    state("START");
    r = romram_enable(ROMRAM_C64);
    net_log("ROMRAM_ENABLE: %u", r);
    state("ENABLED");
    romram_protect();
    state("PROTECTED");
    net_log("--END--");
    return 0;
}

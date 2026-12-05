/* wide64_hw.c — #960's check on a MEGA65: test_wide_shiftdiv_xemu.c run as
 * it is (its main renamed), its result bytes logged (net_log, UDP 6666)
 *
 *     src/test/hw/run_hw.sh src/test/hw/wide64_hw.c [-fno-zpcall | -fsigned-default]
 */
#include <intwide.h>
#define main wide_main
#include "../../test-resources/test_wide_shiftdiv_xemu.c"
#undef main
#include <net.h>
#include <dma.h>
#include <stdio.h>

int main(void) {
    static unsigned char r[6];
    wide_main();
    /* (by DMA: the CPU reads ROM at $C000-$CFFF, the results are in the RAM under it) */
    dma_copy_far((unsigned long)(unsigned)r, 0xC0C0UL, 6);
    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- WIDE64_HW");
    net_log("RESULTS %02X %02X %02X %02X %02X %02X (WANT 01 01 01 01 01 AA)", r[0], r[1], r[2], r[3], r[4], r[5]);
    net_log("--END--");
    return 0;
}

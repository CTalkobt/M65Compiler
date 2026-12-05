/* raster_hw.c — #955's diagnostic: test_hw_raster_xemu.c's check [0] on a
 * MEGA65, each value logged (net_log, UDP 6666)
 *
 *     src/test/hw/run_hw.sh src/test/hw/raster_hw.c
 */
#include <hw_raster.h>
#include <net.h>
#include <stdio.h>

#define REG(a) (*(volatile unsigned char *)(a))

int main(void) {
    unsigned int lo = 999, hi = 0, l, i, l2, x, xmin = 65535u, xmax = 0;
    unsigned char vb100, vbv;
    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- RASTER_HW");
    net_log("$D06F=$%02X $D011=$%02X $D031=$%02X $D054=$%02X", REG(0xD06F), REG(0xD011), REG(0xD031), REG(0xD054));
    for (i = 0; i < 40000u; i++) {
        l = hw_raster_get_line();
        if (l < lo) lo = l;
        if (l > hi) hi = l;
    }
    net_log("LINES %u-%u", lo, hi);
    hw_raster_wait_line(100);
    l = hw_raster_get_line();
    vb100 = hw_raster_in_vblank();
    hw_raster_wait_vblank();
    l2 = hw_raster_get_line();
    vbv = hw_raster_in_vblank();
    for (i = 0; i < 2000u; i++) {
        x = hw_raster_get_x();
        if (x < xmin) xmin = x;
        if (x > xmax) xmax = x;
    }
    net_log("AFTER WAIT 100: LINE %u VBLANK %u; AFTER WAIT_VBLANK: LINE %u VBLANK %u", l, vb100, l2, vbv);
    net_log("X %u-%u", xmin, xmax);
    {   /* the other standard: its range */
        unsigned char pal = REG(0xD06F), f;
        REG(0xD06F) = pal ^ 0x80;
        for (f = 0; f < 10; f++) hw_raster_wait_vblank(), hw_raster_wait_line(100);
        lo = 999; hi = 0;
        for (i = 0; i < 40000u; i++) {
            l = hw_raster_get_line();
            if (l < lo) lo = l;
            if (l > hi) hi = l;
        }
        REG(0xD06F) = pal;
        for (f = 0; f < 10; f++) hw_raster_wait_vblank(), hw_raster_wait_line(100);
        net_log("OTHER STANDARD ($D06F=$%02X): LINES %u-%u", pal ^ 0x80, lo, hi);
    }
    net_log("--END--");
    return 0;
}

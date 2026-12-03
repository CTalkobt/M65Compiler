/* test_net_irq_xemu.c — <net.h>'s net_irq (#882) as far as xemu goes: it
 * raises no Ethernet interrupt, so the frames are a MEGA65's
 * (src/test/hw/net_irq_hw.c); here the handler going into the KERNAL's IRQ
 * vector and out again, beside <hw_raster.h>'s, the ring from the far heap
 * (NET_IRQ_RING's size) and back, net_poll on the empty ring.
 *   1 net_irq(1): 0, the vector ours, the ring's 4096 bytes taken
 *   2 net_irq(1) again: nothing changes
 *   3 net_poll with the ring empty: no frame, nothing lost
 *   4 net_irq(0): the vector and the far memory back
 *   5 hw_raster's handler put in after ours: net_irq(0) leaves the vector
 *     (ours passes the interrupt on), net_irq(1) does not put it in again,
 *     hw_raster_done gives ours back, net_irq(0) the KERNAL's
 *   6 the KERNAL's interrupts go on through the chain (the jiffy clock runs)
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#include <net.h>
#include <far_ptr.h>
#include <hw_raster.h>
#include <time.h>

NET_IRQ_RING(4096);

#define R ((volatile unsigned char *)0xC0C0)
#define VEC (*(volatile unsigned int *)0x0314)

static void wait_frames(unsigned char n) {
    clock_t t = clock();
    while (clock() - t < n) {
    }
}

int main(void) {
    unsigned int kernal = VEC, ours, raster;
    size_t a5 = bank_available(BANK5);
    unsigned char i;
    for (i = 0; i < 8; i++) R[i] = 0;

    R[0] = net_irq(1) == 0 && VEC != kernal && a5 - bank_available(BANK5) == 4096;
    ours = VEC;

    R[1] = net_irq(1) == 0 && VEC == ours && a5 - bank_available(BANK5) == 4096;

    net_poll();
    R[2] = net_stats()->rx_lost == 0;

    R[3] = net_irq(0) == 0 && VEC == kernal && bank_available(BANK5) == a5;

    net_irq(1);
    hw_raster_init();
    raster = VEC;
    i = raster != ours;
    net_irq(0);
    i = i && VEC == raster && bank_available(BANK5) == a5;
    net_irq(1);
    i = i && VEC == raster;
    hw_raster_done();
    i = i && VEC == ours;
    net_irq(0);
    R[4] = i && VEC == kernal && bank_available(BANK5) == a5;

    net_irq(1);
    {
        clock_t t = clock();
        wait_frames(5);
        R[5] = clock() - t >= 5;
    }
    R[6] = 0xAA;
    return 0;                           /* (net_irq still on: atexit turns it off) */
}

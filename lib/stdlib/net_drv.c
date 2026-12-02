/* net_drv.c — <net.h>'s Ethernet controller (#855): reset, a frame in, a
 * frame out (mega65-core ethernet.vhdl; the driver brief of #855)
 *
 *   $D6E0  bit 0: 0 holds the controller and the PHY in reset; bit 1: 0
 *          the state machines and the receive ring; bit 7 (read): the
 *          transmitter idle. Running: $03
 *   $D6E1  bit 5 (read): a frame waits in the buffer after the CPU's; a 0->1
 *          edge of bit 1 rotates the CPU's view to it ($01 then $03; the
 *          write also sets the interrupt enables, bits 7/6: off here)
 *   $D6E2/3 the frame's length to send; $D6E4 = $01 sends it (the CRC added,
 *          a frame under 60 bytes padded by the hardware)
 *   $D6E5  filters: bit 0 drop unicast not for us, bit 1 deliver bad CRCs
 *          (and the MAC registers then read debug values), bit 4 broadcast,
 *          bit 5 multicast; bits 3-2 / 7-6 the clock phases
 *   $D6E9-$D6EE the MAC address (the hypervisor sets it from the config)
 *   $FFDE800 the frame window: reads the CPU's receive buffer (+0/+1 the
 *          length, 11 bits, the flags in +1's bits 4-7: bit 7 a bad CRC;
 *          the frame from +2, its 4 CRC bytes counted on hardware, not on
 *          xemu), writes the transmit buffer
 *
 * The rest of the stack calls only these three; a test defines them itself
 * (frames from a simulated network) and this member is not linked.
 */

#include <net.h>
#include <dma.h>
#include <time.h>

#define REG(a) (*(volatile unsigned char *)(a))
#define ETH_CTRL 0xD6E0
#define ETH_IRQ  0xD6E1
#define ETH_TXLO 0xD6E2
#define ETH_TXHI 0xD6E3
#define ETH_CMD  0xD6E4
#define ETH_FILT 0xD6E5
#define ETH_MAC  0xD6E9
#define ETH_BUF  0xFFDE800UL

#define FRAME_MAX 1514

/* (the three are weak: a test defines its own, frames from a simulated network) */

/* MII management: PHY register r of the PHY at address a; no busy flag, so
 * a wait as mega-ip's / mega65-core's tests do */
static unsigned int mii_read(unsigned char a, unsigned char r) {
    volatile unsigned int i;
    REG(0xD6E6) = (unsigned char)((a << 5) | r);
    for (i = 0; i < 2000; i++) { }
    return REG(0xD6E7) | ((unsigned int)REG(0xD6E8) << 8);
}

static void wait_frames(unsigned int n) {
    clock_t t = clock();
    while (clock() - t < n) { }
}

/* The controller reset and set up; the MAC into mac: 0, 1 when there is
 * no controller (the registers read back nothing) */
#pragma weak __net_drv_init
unsigned char __net_drv_init(unsigned char *mac) {
    unsigned char i, phy;
    unsigned int hz = (unsigned int)CLOCKS_PER_SEC, w;
    REG(ETH_CTRL) = 0x00;                       /* controller and PHY in reset */
    wait_frames(hz / 10 + 1);
    REG(ETH_CTRL) = 0x03;
    wait_frames(hz / 10 + 1);
    REG(ETH_IRQ) = 0x00;                        /* interrupts off */
    /* our address and broadcast, no bad CRCs, no multicast; TX phase kept,
       RX phase 1 (as WeeIP); after the reset: xemu's rewrites $D6E5 */
    REG(ETH_FILT) = (unsigned char)((REG(ETH_FILT) & 0x0C) | 0x11 | 0x40);
    for (i = 0; i < 6; i++) mac[i] = REG(ETH_MAC + i);
    /* the link: PHY register 1 bit 2, at the first PHY address that answers;
       none (xemu): about 4 s, as the other stacks wait */
    for (phy = 0; phy < 32; phy++)
        if (mii_read(phy, 1) != 0xFFFF && mii_read(phy, 1) != 0) break;
    for (w = 0; w < 4 * hz; w += 5) {
        if (phy < 32 && (mii_read(phy, 1) & 0x04)) break;
        wait_frames(5);
    }
    return 0;
}

/* The next frame waiting into buf (FRAME_MAX bytes): its length, 0 when
 * none (or one with a bad CRC, dropped) */
#pragma weak __net_drv_recv
unsigned int __net_drv_recv(unsigned char *buf) {
    unsigned char hdr[2];
    unsigned int len;
    if (!(REG(ETH_IRQ) & 0x20)) return 0;
    REG(ETH_IRQ) = 0x01;                        /* rotate first: the frame is in the next buffer */
    REG(ETH_IRQ) = 0x03;
    dma_copy_far((unsigned long)(unsigned int)hdr, ETH_BUF, 2);
    if (hdr[1] & 0x80) return 0;                /* a bad CRC */
    len = (hdr[0] | ((unsigned int)hdr[1] << 8)) & 0x7FF;
    if (len > FRAME_MAX + 4) return 0;          /* (too long for us: dropped) */
    if (len > FRAME_MAX) len = FRAME_MAX;       /* (the CRC: the protocols' lengths say what is data) */
    if (len < 14) return 0;
    dma_copy_far((unsigned long)(unsigned int)buf, ETH_BUF + 2, len);
    return len;
}

/* A frame sent (14-1514 bytes, an odd length padded: mega-ip's field
 * fix): 1, 0 when the transmitter stayed busy */
#pragma weak __net_drv_send
unsigned char __net_drv_send(const unsigned char *buf, unsigned int len) {
    clock_t t = clock();
    if (len < 14 || len > FRAME_MAX) return 0;
    while (!(REG(ETH_CTRL) & 0x80))
        if (clock() - t > 10) return 0;
    if (len & 1) {
        ((unsigned char *)buf)[len] = 0;        /* (the buffers have room) */
        len++;
    }
    REG(ETH_CTRL) = 0x03;
    dma_copy_far(ETH_BUF, (unsigned long)(unsigned int)buf, len);
    REG(ETH_TXLO) = (unsigned char)len;
    REG(ETH_TXHI) = (unsigned char)(len >> 8);
    REG(ETH_CMD) = 0x01;
    return 1;
}

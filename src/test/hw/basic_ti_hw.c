/* basic_ti_hw.c — #957's diagnostic: test_basic_ti_xemu.c's check [0] on a
 * MEGA65, each count whose two conversions differ logged with both 5-byte
 * results, the pass and $D06F (net_log, UDP 6666)
 *
 *     src/test/hw/run_hw.sh src/test/hw/basic_ti_hw.c
 */
#include <net.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>

extern unsigned char *_bas_sr;
extern int _bas_n;
extern unsigned char _float_a[5];
extern unsigned char _bas_tcnt[4];
extern void _bas_ti(void), _bas_ticlr(void), _bas_tis(void), _bas_sleep(void), _bas_tconv(void);


static jmp_buf back;
static int raised;
void _bas_error(void) { raised = _bas_n; longjmp(back, 1); }

/* --- the reference: basic_in.c / basic_fn.c as they were --- */
#define CIA2 ((volatile unsigned char *)0xDD00)
#define VIC_PAL (*(volatile unsigned char *)0xD06F)     /* bit 7: NTSC */

static float geta(void) {
    float f;
    unsigned char k;
    for (k = 0; k < 5; k++) ((unsigned char *)&f)[k] = _float_a[k];
    return f;
}
static void seta(float f) {
    unsigned char k;
    for (k = 0; k < 5; k++) _float_a[k] = ((unsigned char *)&f)[k];
}

/* (_bas_ti's conversion of n, as it was) */
static void ref_conv(unsigned long n) {
    float f;
    f = (float)n / 1048576.0;
    f = f * (VIC_PAL & 0x80 ? 1.057777 : 1.066890);
    seta(f);
}

#define RASTER (*(volatile unsigned char *)0xD012)
static void a_frame(void) { while (RASTER == 0) {} while (RASTER != 0) {} }

int main(void) {
    static const unsigned long fixed[] = {
        0, 1, 2, 3, 255, 256, 65535, 65536, 0x7FFFF, 0x80000, 0xFFFFF, 0x100000, 0x100001,
        1000000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF,
    };
    unsigned long seed = 12345, n;
    unsigned char i, k, pal, x[5], f, bad[2] = {0, 0};
    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- BASIC_TI_HW");
    pal = VIC_PAL;
    net_log("$D06F AT START: $%02X", pal);
    for (k = 0; k < 2; k++) {
        if (k) {
            VIC_PAL = pal ^ 0x80;
            for (f = 0; f < 5 && (VIC_PAL & 0x80) == (pal & 0x80); f++) a_frame();
            a_frame();
            net_log("PASS 2: $D06F NOW $%02X", VIC_PAL);
        }
        for (i = 0; i < sizeof fixed / sizeof fixed[0] + 40; i++) {
            if (i < sizeof fixed / sizeof fixed[0]) n = fixed[i];
            else { seed = seed * 1103515245UL + 12345; n = seed >> (i & 15); }
            memcpy(_bas_tcnt, &n, 4);
            memset(_float_a, 0xEE, 5);
            _bas_tconv();
            memcpy(x, _float_a, 5);
            memset(_float_a, 0xEE, 5);
            ref_conv(n);
            if (memcmp(x, _float_a, 5)) {
                bad[k]++;
                net_log("P%u D06F=%02X N=%08lX ASM %02X %02X %02X %02X %02X REF %02X %02X %02X %02X %02X", k + 1, VIC_PAL, n,
                        x[0], x[1], x[2], x[3], x[4], _float_a[0], _float_a[1], _float_a[2], _float_a[3], _float_a[4]);
            }
        }
    }
    VIC_PAL = pal;
    net_log("DIFFERENCES: PASS 1 %u, PASS 2 %u", bad[0], bad[1]);
    net_log("--END--");
    return 0;
}

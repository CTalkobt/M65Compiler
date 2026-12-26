/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* vspr_list.c — <sprites.h>'s multiplexer (#849): vspr_init, vspr_sort and
 * vspr_update; the raster interrupt that loads the hardware sprites, and
 * vspr_done, are stdlib_asm/vspr.s45. */

#include <sprites.h>
#include <hw_raster.h>

#define REG(a) (*(volatile unsigned char *)(a))

/* vspr.s45's pending list: VSPR_MAX entries of each field */
enum { FJ, FXL, FXH, FYL, FYH, FPL, FPH, FCO, FFL, FRL, FRH };
#define PEND(f, i) __vspr_pend[(f) * VSPR_MAX + (i)]
extern unsigned char __vspr_pend[11 * VSPR_MAX];
extern volatile unsigned char __vspr_pn, __vspr_pmask, __vspr_ready;
extern volatile unsigned char __vspr_i, __vspr_ln, __vspr_rmask;
__interrupt void __vspr_isr(void);

static vspr_t *tab;
static unsigned char cnt, hw0, hwn;
static unsigned char order[VSPR_MAX];

unsigned char vspr_init(vspr_t *v, unsigned char n, unsigned char first, unsigned char count) {
    unsigned char i;
    vspr_done();
    if (!v || n > VSPR_MAX || !count || first > 7 || first + count > SPRITE_COUNT) return 0;
    tab = v;
    cnt = n;
    hw0 = first;
    hwn = count;
    for (i = 0; i < n; i++) order[i] = i;
    __vspr_ready = 0;
    __vspr_ln = 0;
    __vspr_i = 0xFF;
    hw_raster_init();
    if (!hw_raster_set_isr(VSPR_TOP_LINE, __vspr_isr)) return 0;
    __vspr_rmask = (unsigned char)(((1u << count) - 1) << first);
    return 1;
}

/* hidden ones last */
static signed int key(unsigned char i) {
    vspr_t *p = &tab[i];
    return (p->flags & VSPR_VISIBLE) ? p->y : 0x7FFF;
}

void vspr_sort(void) {
    unsigned char i, j, t;
    signed int k;
    for (i = 1; i < cnt; i++) {
        t = order[i];
        k = key(t);
        for (j = i; j && key(order[j - 1]) > k; j--) order[j] = order[j - 1];
        order[j] = t;
    }
}

unsigned char vspr_update(void) {
    unsigned int fr[SPRITE_COUNT];      /* the line each one's last image ended (0: unused) */
    unsigned int r, h;
    unsigned char i, s, b, n = 0, used = 0, drop = 0;
    vspr_t *p;
    if (!tab) return 0;
    for (s = 0; s < hwn; s++) fr[s] = 0;
    __vspr_ready = 0;                   /* (the interrupt leaves the list alone) */
    for (i = 0; i < cnt; i++) {
        p = &tab[order[i]];
        if (!(p->flags & VSPR_VISIBLE) || p->x < 0 || p->y < 0 || p->x > 1023 || p->y > 1023) continue;
        b = 0;
        for (s = 1; s < hwn; s++)
            if (fr[s] < fr[b]) b = s;
        r = fr[b];
        if (r) {
            if ((unsigned int)p->y <= r || r > VSPR_LAST_LINE) {
                drop++;
                continue;
            }
        } else {
            r = VSPR_TOP_LINE;
        }
        h = (p->flags & VSPR_TALL) ? REG(0xD056) : 21;
        if (p->flags & VSPR_EXPAND_Y) h <<= 1;
        fr[b] = (unsigned int)p->y + h + 1;
        s = hw0 + b;
        used |= (unsigned char)(1u << s);
        PEND(FJ, n) = s;
        PEND(FXL, n) = (unsigned char)p->x;
        PEND(FXH, n) = (unsigned char)((unsigned int)p->x >> 8);
        PEND(FYL, n) = (unsigned char)p->y;
        PEND(FYH, n) = (unsigned char)((unsigned int)p->y >> 8);
        PEND(FPL, n) = (unsigned char)p->image;
        PEND(FPH, n) = (unsigned char)(p->image >> 8);
        PEND(FCO, n) = p->color;
        PEND(FFL, n) = p->flags;
        PEND(FRL, n) = (unsigned char)r;
        PEND(FRH, n) = (unsigned char)(r >> 8);
        n++;
    }
    __vspr_pn = n;
    __vspr_pmask = used;
    __vspr_ready = 1;
    return drop;
}

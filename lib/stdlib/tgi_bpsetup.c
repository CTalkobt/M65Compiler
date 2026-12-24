/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi_bpsetup.c — <tgi.h>'s bitplane drivers' install, uninstall, init,
 * done, clear and their tgi_ioctl codes (#656; stdlib_asm/tgi_bp.s45 has
 * their descriptions and pixels)
 *
 * The VIC-III's bitplanes as BASIC 65 lays them out (basic_gfx.c, its
 * graphics kernel): a plane in 8 KB segments, even planes in bank 4, odd ones
 * in bank 5; 640 wide two segments, 400 lines (interlaced) a segment for the
 * even lines and one for the odd. install takes the planes' segments, one run
 * of them in each bank, from the far heap (far_reserve; far_unreserve at
 * uninstall) and enters the screen in BASIC's graphics kernel's screen table
 * at $1F00 (as SCREEN OPEN and SCREEN SET do), so a program part BASIC and
 * part C sees one screen. Planes 0 .. n-1: a colour is its palette entry.
 */

#include <tgi.h>
#include <tgi/tgi-kernel.h>
#include <tgi/tgi-error.h>
#include <far_ptr.h>
#include <dma.h>
#include <stdio.h>

#define REG(a) (*(volatile unsigned char *)(a))

/* BASIC 65's graphics kernel's variables (kg65vars.src; basic_gfx.c's) */
struct kg65 {
    unsigned char parm[17], subparm[5], temp[9], bpa[4], bpb[4];
    unsigned int vpwx, vphy;
    unsigned char scrtabidx;
    unsigned char scrtab[16];        /* $2C: mode, planes, bank A, bank B segments */
    unsigned char bankablks, bankbblks, banka, bankb;
    unsigned char drawscrbyte, drawpens[3], drawmode, dpatype, dpattern[4], patrbitnum;
    unsigned char drawscreen;        /* $4B: 0, 4, 8, 12; $FF none */
    unsigned char drawscrwidth, drawscrheight, drawscrdepth, drawscrcols;
    unsigned char drawscrbp, drawscrablks, drawscrbblks;
    int vpminx, vpminy;
    unsigned int vpmaxx, vpmaxy, drawscrinc;
    unsigned char scanlineflag, controb, free5f[2];
    unsigned char dsbp0adr[8];       /* $61 */
    unsigned char viewscreen, viewscrwidth, viewscrheight, viewscrdepth;
};
#define KG (*(struct kg65 *)0x1F00)

/* tgi_bp.s45's pixels read these */
unsigned char __tgi_bp_wide, __tgi_bp_tall, __tgi_bp_planes;
unsigned char __tgi_bp_hi0[8], __tgi_bp_hi1[8];   /* a plane's segment, even / odd lines: address bits 8-15 */

static unsigned char kind;           /* the driver: bit 0 640 wide, bit 1 400 lines */
static unsigned char idx = 0xFF;     /* the screen's entry in the table (0, 4, 8, 12) */
static unsigned char run[2], len[2]; /* the reserved segments, bank 4 and 5: first, count */
static unsigned char shown;
static unsigned char old_d031, old_d016, old_d032, old_bp[8], old_size, old_hot;

static unsigned long seg_at(unsigned char b, unsigned char s) {
    return ((unsigned long)(4 + b) << 16) | ((unsigned long)s << 13);
}

/* The planes' segments given back, the table entry closed */
static void release(void) {
    unsigned char b;
    for (b = 0; b < 2; b++)
        if (len[b]) {
            far_unreserve(seg_at(b, run[b]), seg_at(b, (unsigned char)(run[b] + len[b])) - 1);
            len[b] = 0;
        }
    if (idx != 0xFF) {
        KG.bankablks &= (unsigned char)~KG.scrtab[idx + 2];
        KG.bankbblks &= (unsigned char)~KG.scrtab[idx + 3];
        KG.scrtab[idx] &= 0xBF;
        if (KG.drawscreen == idx) KG.drawscreen = 0xFF;
        if (KG.viewscreen == idx) KG.viewscreen = 0xFF;
        idx = 0xFF;
    }
}

/* The planes' segment registers from the table entry as BASIC's
 * set_bp_register gives them (basic_gfx.c's bp_regs): for each plane from 7
 * down the next segment of its bank's mask; 640 takes a second, 400 an odd
 * lines' one (high nybble) */
static void bp_regs(unsigned char *r) {
    unsigned char mode = KG.scrtab[idx], planes = KG.scrtab[idx + 1];
    unsigned char mask[2], seg[2];
    signed char y;
    mask[0] = KG.scrtab[idx + 2];
    mask[1] = KG.scrtab[idx + 3];
    seg[0] = seg[1] = 0;
    for (y = 7; y >= 0; y--) {
        unsigned char z = (unsigned char)(y & 1), s, i, k;
        r[y] = 0;
        if (!(planes & (1 << y))) continue;
        for (i = 0; i < ((mode & 0x08) ? 2 : 1); i++) {
            for (;;) {
                s = seg[z]++;
                k = mask[z] & 1;
                mask[z] >>= 1;
                if (k || s >= 8) break;
            }
            s <<= 1;
            if (i == 0) r[y] = s;
            else r[y] = (unsigned char)(r[y] | (s << 4));
            if (mode & 0x10) {
                for (;;) {
                    k = mask[z] & 1;
                    mask[z] >>= 1;
                    if (k || ++seg[z] > 8) {
                        if (k) seg[z]++;
                        break;
                    }
                }
            }
        }
    }
}

/* n planes: their segments reserved, the screen in the table; a TGI error */
static unsigned char take(unsigned char n) {
    unsigned char per = (unsigned char)(((kind & 1) ? 2 : 1) * ((kind & 2) ? 2 : 1));
    unsigned char b, e, s, step = (kind & 1) ? 2 : 1, need, used, m, mode;
    if (n < 1 || n > ((kind & 1) ? 4 : 8)) return TGI_ERR_INV_ARG;
    /* a free entry of the table */
    for (e = 0; e < 16; e += 4)
        if (!(KG.scrtab[e] & 0x40)) break;
    if (e == 16) return TGI_ERR_NO_RES;
    for (b = 0; b < 2; b++) {
        need = (unsigned char)(((n + 1 - b) >> 1) * per);
        len[b] = 0;
        if (!need) continue;
        used = b ? KG.bankbblks : KG.bankablks;
        /* a run of free segments (from 1: segment 0's first page is not the
         * heap's; 640's pairs at even segments, as BASIC takes them) */
        for (s = step; s + need <= 8; s += step) {
            m = (unsigned char)(((1u << need) - 1) << s);
            if (used & m) continue;
            if (far_reserve(seg_at(b, s), seg_at(b, (unsigned char)(s + need)) - 1) == 1) break;
            far_unreserve(seg_at(b, s), seg_at(b, (unsigned char)(s + need)) - 1);
        }
        if (s + need > 8) {
            release();
            return TGI_ERR_NO_RES;
        }
        run[b] = s;
        len[b] = need;
    }
    mode = (unsigned char)(0xC0 | ((kind & 1) << 4) | ((kind & 2) << 2) | (n - 1));
    idx = e;
    KG.scrtab[e] = mode;
    KG.scrtab[e + 1] = (unsigned char)((1u << n) - 1);
    KG.scrtab[e + 2] = len[0] ? (unsigned char)(((1u << len[0]) - 1) << run[0]) : 0;
    KG.scrtab[e + 3] = len[1] ? (unsigned char)(((1u << len[1]) - 1) << run[1]) : 0;
    KG.bankablks |= KG.scrtab[e + 2];
    KG.bankbblks |= KG.scrtab[e + 3];
    KG.banka = 4;
    KG.bankb = 5;
    {
        unsigned char r[8], p;
        bp_regs(r);
        for (p = 0; p < 8; p++) {
            __tgi_bp_hi0[p] = (unsigned char)((r[p] & 0x0E) << 4);   /* segment * $20 */
            __tgi_bp_hi1[p] = (unsigned char)(r[p] & 0xE0);
        }
    }
    __tgi_bp_planes = n;
    __tgi_bp_wide = kind & 1;
    __tgi_bp_tall = (unsigned char)((kind >> 1) & 1);
    tgi_colorcount = n == 8 ? 0 : (unsigned char)(1u << n);
    return TGI_ERR_OK;
}

/* install: the driver's kind and its default planes (all that fit). The
 * drivers' tables (tgi_bp.s45) take these C functions' addresses, so ln45
 * counts the jumps through them as calls of them (the callers' static locals
 * kept out of their storage: tgi_gen.s45) */
static const unsigned char defplanes[4] = {8, 4, 4, 2};
static unsigned char install(unsigned char k) {
    kind = k;
    return take(defplanes[k]);
}
__fastcall__ unsigned char __tgi_bp_install0(void) { return install(0); }
__fastcall__ unsigned char __tgi_bp_install1(void) { return install(1); }
__fastcall__ unsigned char __tgi_bp_install2(void) { return install(2); }
__fastcall__ unsigned char __tgi_bp_install3(void) { return install(3); }

__fastcall__ void __tgi_bp_uninstall(void) {
    release();
}

/* tgi_ioctl(TGI_IOCTL_PLANES, &n) between tgi_install and tgi_init: n planes
 * (1-8; 640 wide 1-4), 2^n colours; tgi_ioctl(TGI_IOCTL_BASIC_SCREEN, &s):
 * s := the screen's number in BASIC's screen table (0-3) */

__fastcall__ unsigned __tgi_bp_ioctl(unsigned char code, void *data) {
    const void *d = tgi_drv;
    if (d != tgi_static_bp320 && d != tgi_static_bp640 && d != tgi_static_bp320i && d != tgi_static_bp640i)
        return TGI_ERR_INV_FUNC;    /* (another generic driver) */
    if (code == TGI_IOCTL_BASIC_SCREEN) {
        if (idx == 0xFF) return TGI_ERR_INV_FUNC;
        *(unsigned char *)data = (unsigned char)(idx >> 2);
        return TGI_ERR_OK;
    }
    if (code == TGI_IOCTL_PLANES) {
        unsigned char n = *(unsigned char *)data, e, was = __tgi_bp_planes;
        if (shown) return TGI_ERR_INV_FUNC;
        if (n < 1 || n > ((kind & 1) ? 4 : 8)) return TGI_ERR_INV_ARG;
        release();
        if ((e = take(n)) != TGI_ERR_OK) {
            take(was);              /* (what it had fits again) */
            return e;
        }
        return TGI_ERR_OK;
    }
    return TGI_ERR_INV_FUNC;
}

/* The planes' segments filled (0: every pixel colour 0) */
__fastcall__ void __tgi_bp_clear(void) {
    unsigned char b;
    for (b = 0; b < 2; b++)
        if (len[b]) dma_fill_far(seg_at(b, run[b]), (unsigned int)len[b] << 13, 0);
}

/* ===== Bars (tgi_bar; tgi_line along an axis): tgi_gendraw.c's hook ===== */

static unsigned char mine(void) {
    const void *d = tgi_drv;
    return d == tgi_static_bp320 || d == tgi_static_bp640 || d == tgi_static_bp320i || d == tgi_static_bp640i;
}

/* plane p's segment (odd: the odd lines' at 400) */
static unsigned long plane_at(unsigned char p, unsigned char odd) {
    return ((unsigned long)(4 + (p & 1)) << 16) | ((unsigned int)(odd ? __tgi_bp_hi1[p] : __tgi_bp_hi0[p]) << 8);
}

/* the bar's bits m of byte a := v's */
static void edge(unsigned long a, unsigned char m, unsigned char v) {
    volatile unsigned char __far *q = (volatile unsigned char __far *)a;
    *q = (unsigned char)((*q & (unsigned char)~m) | (v & m));
}

/* (x1, y1)-(x2, y2), clipped, x1 <= x2, y1 <= y2, in tgi_color: for each
 * plane its bits of the colour; a line's bytes the bar covers whole filled by
 * DMA (every 8th byte: a plane's line), whole character rows (8 lines) as one
 * run of bytes, the full width's rows together; the bytes at the ends read
 * and written. 1; 0 with another driver (drawn a pixel at a time) */
__fastcall__ unsigned char __tgi_bp_bar(int ix1, int iy1, int ix2, int iy2) {
    unsigned int x1 = (unsigned int)ix1, x2 = (unsigned int)ix2, y, y2 = (unsigned int)iy2;
    unsigned int rowb = __tgi_bp_wide ? 640 : 320, line, off, n, k;
    unsigned char b1 = (unsigned char)(x1 >> 3), b2 = (unsigned char)(x2 >> 3), f1, nf;
    unsigned char lm = (unsigned char)(0xFF >> (x1 & 7)), rm = (unsigned char)(0xFF00u >> ((x2 & 7) + 1));
    unsigned char p, col = tgi_color, par, step = __tgi_bp_tall ? 2 : 1, rows, odd, l, v;
    unsigned long base;
    if (!mine()) return 0;
    if (b1 == b2) {                 /* one byte: an end or whole */
        lm &= rm;
        rm = 0;
        if (lm == 0xFF) lm = 0;
        f1 = b1;
        nf = lm ? 0 : 1;
    } else {
        if (rm == 0xFF) rm = 0;
        if (lm == 0xFF) lm = 0;
        f1 = (unsigned char)(lm ? b1 + 1 : b1);
        nf = (unsigned char)((rm ? b2 - 1 : b2) - f1 + 1);
    }
    for (par = 0; par < step; par++) {
        y = (unsigned int)iy1;
        if (step == 2 && (y & 1) != par) y++;
        while (y <= y2) {
            line = step == 2 ? y >> 1 : y;
            odd = step == 2 ? par : 0;
            off = (line >> 3) * rowb + (line & 7);
            /* whole character rows from here: rows of 8 lines */
            rows = 0;
            if (!(line & 7))
                while (y + (unsigned int)(rows + 1) * 8 * step - step <= y2 && (line >> 3) + rows < 50) rows++;
            for (p = 0; p < __tgi_bp_planes; p++) {
                base = plane_at(p, odd);
                v = (col >> p) & 1 ? 0xFF : 0;
                l = rows ? 8 * rows : 1;
                if (nf) {
                    if (!rows) dma_fill_far_step(base + off + (unsigned int)f1 * 8, 8, nf, v);
                    else if (nf * 8u == rowb) dma_fill_far(base + off, rows * rowb, v);
                    else
                        for (k = 0; k < rows; k++)
                            dma_fill_far(base + off + k * rowb + (unsigned int)f1 * 8, (unsigned int)nf * 8, v);
                }
                if (lm || rm)
                    for (k = 0; k < l; k++) {
                        n = off + (k >> 3) * rowb + (k & 7);
                        if (lm) edge(base + n + (unsigned int)b1 * 8, lm, v);
                        if (rm) edge(base + n + (unsigned int)b2 * 8, rm, v);
                    }
            }
            y += rows ? (unsigned int)rows * 8 * step : step;
        }
    }
    return 1;
}

static void esc(unsigned char c) {
    putchar(27);
    putchar(c);
}

/* init: shown and cleared (the table's draw and view screen, as SCREEN SET) */
__fastcall__ void __tgi_bp_init(void) {
    unsigned char k, r[8];
    old_size = REG(0xD031) & 0x88;
    esc('4');                        /* (the text screen: 40x25 under it) */
    old_hot = REG(0xD05D) & 0x80;
    old_d031 = REG(0xD031);
    old_d016 = REG(0xD016);
    old_d032 = REG(0xD032);
    for (k = 0; k < 8; k++) old_bp[k] = REG(0xD033 + k);
    shown = 1;
    __tgi_bp_clear();
    bp_regs(r);
    KG.drawscreen = KG.viewscreen = idx;
    KG.drawscrwidth = KG.viewscrwidth = __tgi_bp_wide;
    KG.drawscrheight = KG.viewscrheight = __tgi_bp_tall;
    KG.drawscrdepth = KG.viewscrdepth = (unsigned char)(__tgi_bp_planes - 1);
    KG.drawscrcols = __tgi_bp_wide ? 80 : 40;
    KG.vpwx = KG.vpmaxx = __tgi_bp_wide ? 640 : 320;
    KG.drawscrinc = KG.vpmaxx - 8;
    KG.vphy = KG.vpmaxy = __tgi_bp_tall ? 400 : 200;
    KG.vpminx = KG.vpminy = 0;
    KG.drawscrbp = KG.scrtab[idx + 1];
    KG.drawscrablks = KG.scrtab[idx + 2];
    KG.drawscrbblks = KG.scrtab[idx + 3];
    for (k = 0; k < 8; k++) KG.dsbp0adr[k] = r[k];
    KG.controb = old_d031;
    REG(0xD07C) = (unsigned char)((REG(0xD07C) & 0xF8) | 2);   /* banks 4-5 */
    for (k = 0; k < 8; k++) REG(0xD033 + k) = r[k];
    k = (unsigned char)((old_d031 & 0x60) | 0x10);             /* BPM */
    if (__tgi_bp_wide) k |= 0x80;
    if (__tgi_bp_tall) k |= 0x09;                               /* V400, interlaced */
    REG(0xD031) = k;
    REG(0xD016) = (k & 0x80) ? 0x29 : 0x28;
    REG(0xD032) = KG.scrtab[idx + 1];
}

__fastcall__ void __tgi_bp_done(void) {
    unsigned char k;
    if (!shown) return;
    shown = 0;
    REG(0xD032) = old_d032;
    for (k = 0; k < 8; k++) REG(0xD033 + k) = old_bp[k];
    REG(0xD031) = (unsigned char)(old_d031 & 0xEF);
    REG(0xD016) = old_d016;
    REG(0xD05D) |= old_hot;
    if (KG.viewscreen == idx) KG.viewscreen = 0xFF;
    esc(old_size == 0x88 ? '5' : old_size == 0x80 ? '8' : '4');
}

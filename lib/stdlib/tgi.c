/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi.c — <tgi.h>'s kernel and its VIC-IV full-colour screen
 *
 * The screen is 40x25 full-colour characters (CHR16, FCLRHI): a character
 * is 64 bytes, a byte a pixel, at its number * 64. A page's 1000 characters
 * are in one block, a column of 25 after another, so pixel (x, y) is at
 *   page + (x >> 3) * 1600 + y * 8 + (x & 7)
 * and a column of a character column (x fixed) is every 8th byte. Pixel
 * $00 shows $D021 and $FF the colour RAM's colour (multicolour mode on: all
 * 8 bits), so with $D021 0 and the colour RAM $FF a pixel's byte is its
 * palette entry.
 *
 * tgi_install, tgi_uninstall, tgi_init, tgi_done, tgi_setviewpage and
 * tgi_setdrawpage, with the memory they take, are stdlib_asm/tgi_setup.s45;
 * the pixels, lines and ellipses tgi_pixel.s45, the arcs tgi_arc.s45.
 */
#include <tgi.h>
#include <tgi/tgi-kernel.h>
#ifndef __C64__
#include <dma.h>
#endif
#include "tgi_drv.h"

#define REG(a) (*(volatile unsigned char *)(a))
#define PIXP(a) ((unsigned char __far *)(a))
#define PAGE_SIZE 64000u

/* tgi_setup.s45's */
extern unsigned long __tgi_draw;        /* the draw page */
extern unsigned char __tgi_view;        /* the view page */
extern unsigned long __tgi_page[2];     /* the pages */
extern unsigned long __tgi_palsave;     /* the palette at tgi_install: R, G, B (768 bytes) */
extern unsigned char __tgi_palset;      /* tgi_setpalette changed the palette */
extern unsigned char __tgi_mode;        /* tgi_vars.s45's: $80, the 640x200 driver; $40 a generic one ($20 a text one) */
extern unsigned long __tgi_scr[2];      /* tgi_setup.s45's: the pages' screens */
extern unsigned char __tgi_rrbn;        /* TGI_IOCTL_RRB's cells a row */
extern unsigned int  __tgi_ls;          /* a row's bytes (LINESTEP) */
extern unsigned int  __tgi_ssz;         /* a screen's bytes, and a page's colour RAM's */
__fastcall__ unsigned char __tgi_rrb_set(unsigned char n);

/* The drivers' bars (tgi_fcm.s45, tgi_ncm.s45, each linked with its
 * drivers; without one, nothing) */
#pragma weak __tgi_f_bar
__fastcall__ void __tgi_f_bar(int x1, int y1, int x2, int y2) { (void)x1; (void)y1; (void)x2; (void)y2; }
#pragma weak __tgi_n_bar
__fastcall__ void __tgi_n_bar(int x1, int y1, int x2, int y2) { (void)x1; (void)y1; (void)x2; (void)y2; }
/* The patterned fill (tgi_pattern.s45, linked with tgi_setpattern /
 * tgi_setpattern_mono): 1 when it filled the bar; without it, 0 */
/* The generic drivers' (tgi_gendraw.c / tgi_gen.s45, linked with them;
 * __tgi_mode bit 6: the text and bitmap screens) */
#pragma weak __tgi_g_bar
__fastcall__ void __tgi_g_bar(int x1, int y1, int x2, int y2) { (void)x1; (void)y1; (void)x2; (void)y2; }
#pragma weak __tgi_g_clear
__fastcall__ void __tgi_g_clear(void) { }
/* The bitplane drivers' tgi_ioctl codes (tgi_bpsetup.c, linked with them) */
#pragma weak __tgi_bp_ioctl
__fastcall__ unsigned __tgi_bp_ioctl(unsigned char code, void *data) { (void)code; (void)data; return TGI_ERR_INV_FUNC; }
#pragma weak __tgi_pbar
__fastcall__ int __tgi_pbar(int x1, int y1, int x2, int y2) { (void)x1; (void)y1; (void)x2; (void)y2; return 0; }
static unsigned char pal[256];          /* tgi_getpalette (after tgi_setpalette) */
static unsigned char defpal[256];       /* tgi_getdefpalette's */

static const char *const msgs[] = {
    "No error",
    "No driver available",
    "Cannot load driver",
    "Invalid driver",
    "Mode not supported by driver",
    "Invalid function argument",
    "Function not supported",
    "Invalid font file",
    "Out of resources",
    "A driver is already installed",
    "Unknown error"
};

/* ============================================================================
 * Driver lifecycle
 * ========================================================================== */

void tgi_unload(void) {
    if (!tgi_drv) {
        tgi_error = TGI_ERR_NO_DRIVER;
        return;
    }
    tgi_uninstall();
}

/* ============================================================================
 * Errors, control
 * ========================================================================== */

unsigned char tgi_geterror(void) {
    unsigned char e = tgi_error;
    tgi_error = TGI_ERR_OK;
    return e;
}

const char *tgi_geterrormsg(unsigned char code) {
    if (code > TGI_ERR_INSTALLED) code = TGI_ERR_INSTALLED + 1;
    return msgs[code];
}

unsigned tgi_ioctl(unsigned char code, void *data) {
    if (tgi_drv) {
        /* (a generic driver's screen has no page of tgi.c's layout) */
        if (__tgi_mode & 0x40) {
            unsigned r = TGI_ERR_INV_FUNC;
            if (code == TGI_IOCTL_PLANES || code == TGI_IOCTL_BASIC_SCREEN) r = __tgi_bp_ioctl(code, data);
            if (r != TGI_ERR_OK) tgi_error = (unsigned char)r;
            return r;
        }
        if (code == TGI_IOCTL_DRAWPAGE_ADDR) {
            *(unsigned long *)data = __tgi_draw;
            return TGI_ERR_OK;
        }
        if (code == TGI_IOCTL_VIEWPAGE_ADDR) {
            *(unsigned long *)data = __tgi_page[__tgi_view];
            return TGI_ERR_OK;
        }
        if (code == TGI_IOCTL_LAYOUT) {
            tgi_layout_t *l = (tgi_layout_t *)data;
            l->page = __tgi_draw;
            l->col_bytes = 1600;
            l->row_bytes = 8;
            if (__tgi_mode & 0x80) {        /* 640x200: 16 pixels a column, a nibble each */
                l->col_px = 16;
                l->bpp = 4;
            } else {
                l->col_px = 8;
                l->bpp = 8;
            }
            return TGI_ERR_OK;
        }
        if (code == TGI_IOCTL_RRB) {
            unsigned char r = __tgi_rrb_set(*(unsigned char *)data);
            if (r != TGI_ERR_OK) tgi_error = r;
            return r;
        }
        if (code == TGI_IOCTL_SCREEN) {
            tgi_screen_t *t = (tgi_screen_t *)data;
            unsigned char k = (tgi_pagecount > 1 && __tgi_draw == __tgi_page[1]) ? 1 : 0;
            t->screen = __tgi_scr[k];
            t->colour = 0xFF83000ul + (k ? __tgi_ssz : 0);
            t->linestep = __tgi_ls;
            t->first_free_cell = 40;
            t->cells = __tgi_rrbn;
            return TGI_ERR_OK;
        }
    }
    tgi_error = TGI_ERR_INV_FUNC;
    return TGI_ERR_INV_FUNC;
}

/* ============================================================================
 * Pages, colours, the palette
 * ========================================================================== */

unsigned tgi_getpagecount(void) {
    return tgi_pagecount;
}

unsigned char tgi_getcolorcount(void) {
    return tgi_colorcount;
}

unsigned char tgi_getmaxcolor(void) {
    return (unsigned char)(tgi_colorcount - 1);
}

void tgi_setcolor(unsigned char c) {
    if (tgi_colorcount && c >= tgi_colorcount) {
        tgi_error = TGI_ERR_INV_ARG;
        return;
    }
    tgi_color = c;
}

unsigned char tgi_getcolor(void) {
    return tgi_color;
}

void tgi_setpalette(const unsigned char *p) {
    unsigned int i, n = tgi_colorcount ? tgi_colorcount : 256;   /* (its entries) */
    unsigned char c;
#ifndef __C64__
    unsigned char k;
    unsigned char __far *s = PIXP(__tgi_palsave);
#endif
    if (!tgi_drv) return;
    for (i = 0; i < 256; i++) {
        c = i < n ? p[i] : (unsigned char)i;
        pal[i] = c;
        if (c != (unsigned char)i) __tgi_palset = 1;
    }
#ifndef __C64__     /* (the C64's 16 colours are fixed: tgi_getpalette only) */
    /* (all entries: back to the default one too) */
    for (i = 0; i < 256; i++) {
        c = pal[i];
        for (k = 0; k < 3; k++) REG(0xD100 + ((unsigned int)k << 8) + i) = s[((unsigned int)k << 8) + c];
    }
#endif
}

const unsigned char *tgi_getpalette(void) {
    return __tgi_palset ? pal : tgi_getdefpalette();
}

/* The default palette: each entry its own colour (made here: no 256-byte
 * table in the program) */
const unsigned char *tgi_getdefpalette(void) {
    unsigned int i;
    for (i = 0; i < 256; i++) defpal[i] = (unsigned char)i;
    return defpal;
}

unsigned tgi_getxres(void) {
    return tgi_xres;
}

unsigned tgi_getmaxx(void) {
    return tgi_xmax;
}

unsigned tgi_getyres(void) {
    return tgi_yres;
}

unsigned tgi_getmaxy(void) {
    return tgi_ymax;
}

unsigned tgi_getaspectratio(void) {
    return tgi_aspectratio;
}

void tgi_setaspectratio(unsigned r) {
    tgi_aspectratio = r;
}

/* ============================================================================
 * Drawing
 * ========================================================================== */

void tgi_clear(void) {
    if (!tgi_drv) return;
#ifdef __C64__
    __tgi_g_clear();    /* (all the C64's drivers are generic) */
#else
    if (__tgi_mode & 0x40) __tgi_g_clear();
    else dma_fill_far(__tgi_draw, PAGE_SIZE, 0);
#endif
}

void tgi_gotoxy(int x, int y) {
    tgi_curx = x;
    tgi_cury = y;
}

/* tgi_setpixel, tgi_getpixel, tgi_line and tgi_lineto (with the clipping)
 * are assembly (stdlib_asm/tgi_pixel.s45) */

__fastcall__ void tgi_bar(int x1, int y1, int x2, int y2) {
    int t;
    if (!tgi_drv) return;
    if (x1 > x2) { t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { t = y1; y1 = y2; y2 = t; }
    if (x2 < 0 || y2 < 0 || x1 > (int)tgi_xmax || y1 > (int)tgi_ymax) return;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > (int)tgi_xmax) x2 = (int)tgi_xmax;
    if (y2 > (int)tgi_ymax) y2 = (int)tgi_ymax;
    if (__tgi_pbar(x1, y1, x2, y2)) return;
    if (__tgi_mode & 0x40) __tgi_g_bar(x1, y1, x2, y2);
    else if (__tgi_mode & 0x80) __tgi_n_bar(x1, y1, x2, y2);
    else __tgi_f_bar(x1, y1, x2, y2);
}

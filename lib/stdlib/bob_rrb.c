/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob_rrb.c — <bob.h>'s back-end on the raster rewrite buffer (#756)
 *
 * The bobs are GOTOX tokens and characters in the RRB cells after each row
 * of the TGI screen (tgi_ioctl TGI_IOCTL_RRB; bob_init asks for them when
 * the screen has none): nothing is drawn into the page, so nothing is
 * erased. Each set takes its own run of a row's cells at bob_init (enough
 * for max bobs of its widest image, or what is left), after the sets before
 * it, so a set made later is in front of one made earlier; in a set, depth
 * order (the cells written later are drawn over the earlier ones).
 *
 * An image (BOB_FMT_CHARS, bob_chars_from_rows) is columns of characters:
 * a blank one, the image's, another blank. In each text row a bob covers,
 * its cells are a GOTOX to its x (transparent: colour 0 not drawn) with a Y
 * offset, then one character of each column. With R the row and q = 8 R - y
 * (y the image's top), the characters are those q / 8 rows down the column
 * (rounded down: -1, the blank above, in the top row) and the offset q & 7
 * shows each that many pixel rows higher (Programming the MEGA65, ch. 12,
 * "Vertical positioning": the upward offset, which every core has). The clip
 * rectangle is kept by rows (the GOTOX's row mask) and by columns (a column
 * wholly outside it left out; the right-most one trimmed). */
#include <bob.h>
#include <tgi.h>
#include <tgi/tgi-kernel.h>

#define BOB_VISIBLE_ 0x01
#define ROWS 25

extern unsigned char __tgi_mode;          /* $80 640x200 (nibble colour), $40 generic */
extern unsigned long __tgi_draw;          /* tgi_setup.s45's: the draw page */
extern unsigned long __tgi_page[2];       /*   the pages */
extern unsigned long __tgi_scr[2];        /*   their screens */
extern unsigned int  __tgi_ls;            /*   a row's bytes */
extern unsigned int  __tgi_ssz;           /*   a screen's bytes, a page's colour RAM's */
extern unsigned char __tgi_rrbn;          /*   RRB cells a row */

const bob_driver_t bob_rrb = { 1 };

static unsigned char next_cell;           /* the cells the sets have taken */
static unsigned char used[ROWS];          /* bob_draw: the set's cells written in each row */

typedef unsigned char __far *fptr;

/* v / 8 rounded down */
static signed int fdiv8(signed int v) {
    if (v >= 0) return (signed int)((unsigned int)v >> 3);
    return -(signed int)(((unsigned int)(-v) + 7) >> 3);
}

/* Page k's row r, the set's cell c: the screen's and colour RAM's offset */
static unsigned int cell_at(const bob_set_t *s, unsigned char r, unsigned char c) {
    return r * __tgi_ls + (40 + s->cell + c) * 2;
}

/* Page k's row r: the set's cells from `from` back to GOTOX tokens to the right edge */
static void clear_row(const bob_set_t *s, unsigned char k, unsigned char r, unsigned char from) {
    unsigned int o = cell_at(s, r, from);
    fptr sp = (fptr)(__tgi_scr[k] + o);
    fptr cp = (fptr)(0xFF83000ul + (k ? __tgi_ssz : 0) + o);
    unsigned char lo = 320 & 255, hi = 320 >> 8;
    if (__tgi_mode & 0x80) {
        lo = 640 & 255;
        hi = 640 >> 8;
    }
    for (; from < s->ncell; from++) {
        *sp++ = lo;
        *sp++ = hi;
        *cp++ = 0x10;
        *cp++ = 0;
    }
}

__fastcall__ unsigned char __bob_rrb_init(bob_set_t *s) {
    unsigned char i, cols, maxc = 1, n, cw = (__tgi_mode & 0x80) ? 16 : 8, bpp = (__tgi_mode & 0x80) ? 4 : 8;
    unsigned int want;
    const bob_image_t *im;
    if (!tgi_drv || (__tgi_mode & 0x40)) return BOB_ERR_DRIVER;
    for (i = 0; i < s->nimages; i++) {
        im = &s->images[i];
        /* characters above 255 (FCLRHI: full colour), below 512 KB */
        if (im->fmt != BOB_FMT_CHARS || im->img.bpp != bpp || (im->img.data & 63) ||
            im->img.data < 0x4000ul || im->img.data >= 0x80000ul)
            return BOB_ERR_FORMAT;
        cols = (unsigned char)((im->img.w + cw - 1) / cw);
        if (cols > maxc) maxc = cols;
    }
    s->cx1 = 0;
    s->cy1 = 0;
    s->cx2 = (signed int)tgi_getmaxx();
    s->cy2 = (signed int)tgi_getmaxy();
    want = (unsigned int)s->max * (maxc + 1);
    if (want > 120) want = 120;
    if (!__tgi_rrbn) {
        n = (unsigned char)want;
        if (tgi_ioctl(TGI_IOCTL_RRB, &n) != TGI_ERR_OK) {
            tgi_geterror();
            return BOB_ERR_FULL;
        }
        next_cell = 0;
    }
    if (next_cell + maxc + 1 > __tgi_rrbn) return BOB_ERR_FULL;
    if (want > (unsigned int)(__tgi_rrbn - next_cell)) want = __tgi_rrbn - next_cell;
    s->cell = next_cell;
    s->ncell = (unsigned char)want;
    next_cell += s->ncell;
    for (i = 0; i < 8; i++) s->rows[i] = 0;
    return BOB_OK;
}

__fastcall__ void __bob_rrb_done(bob_set_t *s) {
    unsigned char k, r;
    for (k = 0; k < 2; k++)
        for (r = 0; r < ROWS; r++)
            if (s->rows[k * 4 + (r >> 3)] & (1 << (r & 7))) clear_row(s, k, r, 0);
    for (k = 0; k < 8; k++) s->rows[k] = 0;
    if (s->cell + s->ncell == next_cell) next_cell = s->cell;
    s->ncell = 0;
}

__fastcall__ void __bob_rrb_draw(bob_set_t *s) {
    unsigned char k, i, c, c0, c1, ncol, need, g, cw, ncm, mask, trim, off, lo, hi, last, r;
    unsigned char *rows;
    bob_t *b;
    const bob_image_t *im;
    signed int ix, iy, R, R0, R1, q, gi, over, top;
    unsigned int gx, ch, glyph0, o;
    fptr sp, cp;
    unsigned long col;
    if (!s->ncell) return;
    ncm = (__tgi_mode & 0x80) != 0;
    cw = ncm ? 16 : 8;
    k = (tgi_pagecount > 1 && __tgi_draw == __tgi_page[1]) ? 1 : 0;
    col = 0xFF83000ul + (k ? __tgi_ssz : 0);
    rows = &s->rows[k * 4];
    for (r = 0; r < ROWS; r++) used[r] = 0;
    for (i = 0; i < s->count; i++) {
        b = &s->bobs[s->order[i]];
        if (!(b->flags & BOB_VISIBLE_) || b->image >= s->nimages) continue;
        im = &s->images[b->image];
        if (!im->img.w || !im->img.h) continue;
        ix = b->x - im->hot_x;
        iy = b->y - im->hot_y;
        g = (unsigned char)((im->img.h + 7) >> 3);
        ncol = (unsigned char)((im->img.w + cw - 1) / cw);
        /* the columns inside the clip rectangle */
        c0 = 0;
        while (c0 < ncol && ix + (signed int)((c0 + 1) * cw) - 1 < s->cx1) c0++;
        if (c0 == ncol || ix + (signed int)(c0 * cw) > s->cx2) continue;
        c1 = c0;
        while (c1 + 1 < ncol && ix + (signed int)((c1 + 1) * cw) <= s->cx2) c1++;
        over = ix + (signed int)((c1 + 1) * cw) - 1 - s->cx2;
        trim = over > 0 ? (unsigned char)over : 0;
        gx = (unsigned int)(ix + (signed int)(c0 * cw)) & 0x3FF;   /* negative: 1024 + x, from the left edge */
        glyph0 = (unsigned int)(im->img.data >> 6) + 1 + c0 * (g + 2);
        need = (unsigned char)(c1 - c0 + 2);
        /* the rows it covers, inside the clip rectangle */
        R0 = fdiv8(iy);
        R1 = fdiv8(iy + 8 * (signed int)g - 1);
        if (R0 < (s->cy1 >> 3)) R0 = s->cy1 >> 3;
        if (R1 > (s->cy2 >> 3)) R1 = s->cy2 >> 3;
        if (R1 >= ROWS) R1 = ROWS - 1;
        for (R = R0; R <= R1; R++) {
            r = (unsigned char)R;
            if (used[r] + need > s->ncell) continue;
            q = 8 * R - iy;
            gi = fdiv8(q);
            off = (unsigned char)(q & 7);
            top = 8 * R;
            mask = 0;
            if (s->cy1 > top || s->cy2 < top + 7) {
                for (c = 0; c < 8; c++)
                    if (top + c >= s->cy1 && top + c <= s->cy2) mask |= (unsigned char)(1 << c);
            }
            o = cell_at(s, r, used[r]);
            sp = (fptr)(__tgi_scr[k] + o);
            cp = (fptr)(col + o);
            *sp++ = (unsigned char)gx;
            *sp++ = (unsigned char)((gx >> 8) | (off << 5));
            *cp++ = mask ? 0x98 : 0x90;     /* GOTOX, transparent (, row mask) */
            *cp++ = mask;
            for (c = c0; c <= c1; c++) {
                last = c == c1 && trim;
                ch = glyph0 + (c - c0) * (g + 2) + (unsigned int)gi;
                lo = (unsigned char)ch;
                hi = (unsigned char)((ch >> 8) & 0x1F);
                if (last) hi |= (unsigned char)((trim & 7) << 5);
                *sp++ = lo;
                *sp++ = hi;
                if (ncm) {
                    *cp++ = (last && (trim & 8)) ? 0x0C : 0x08;
                    *cp++ = 0x0F;
                } else {
                    *cp++ = 0;
                    *cp++ = 0xFF;
                }
            }
            used[r] += need;
        }
        b->dx = ix;
        b->dy = iy;
        b->dimage = b->image;
    }
    /* what the last frame on this page left beyond them, back to tokens */
    for (r = 0; r < ROWS; r++) {
        if (rows[r >> 3] & (1 << (r & 7))) {
            if (used[r] < s->ncell) clear_row(s, k, r, used[r]);
        }
        if (used[r])
            rows[r >> 3] |= (unsigned char)(1 << (r & 7));
        else
            rows[r >> 3] &= (unsigned char)~(1 << (r & 7));
    }
}

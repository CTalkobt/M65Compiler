/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob.h — software sprites ("bobs", blitter objects; #756)
 *
 * A set has the program's array of bobs, a table of images and a back-end,
 * chosen as a TGI driver is:
 *
 *   bob_blit  drawn into the TGI draw page with tgi_putimage (any driver:
 *             a DMA job a column on the 320x200 / 640x200 ones), what they
 *             covered put back by bob_erase
 *   bob_rrb   GOTOX tokens and characters after each row of the TGI
 *             screen (the raster rewrite buffer; the 320x200 and 640x200
 *             drivers): nothing drawn into the page, nothing to erase
 *   bob_hw    up to 8 bobs on the hardware sprites (<sprites.h>); needs no
 *             TGI driver
 *
 * Every frame:
 *
 *   bob_erase(&s);              what the bobs covered back (bob_blit)
 *   ...move them (bob_pos, bob_move), bob_anim, bob_hit...
 *   bob_animate(&s);            each animated bob one tick
 *   bob_draw(&s);               in depth order: higher depth in front
 *
 * or bob_update(&s) for the three. The program gives the memory (no heap):
 * the bobs, an order array of max bytes and, with BOB_ERASE_SAVE, a buffer
 * of bob_save_size(&s) bytes for each bob (b->save: any 28-bit address).
 *
 * bob_blit's ways of erasing (bob_init's erase):
 *   BOB_ERASE_NONE     nothing: the program redraws the picture (a full
 *                      redraw, or two pages: tgi_setdrawpage)
 *   BOB_ERASE_SAVE     each bob's rectangle saved before it is drawn
 *                      (tgi_getimage), put back in reverse order
 *   BOB_ERASE_RESTORE  copied back from a clean copy of the draw page at
 *                      s.background (laid out as the page: 64000 bytes, e.g.
 *                      in the other bank or attic RAM); the 320x200 and
 *                      640x200 drivers only
 *
 * Images: bob_blit's are tgi_image_t's (vertical stripes; BOB_FMT_FCM 8
 * bpp, BOB_FMT_NCM 4 bpp; bob_image_from_rows converts a picture's rows),
 * drawn with TGI_PUT_MASK (img.transparent not drawn). bob_hw's are sprite
 * data (BOB_FMT_HW, at a multiple of 64 below 4 MB): bpp 1 hi-res (w 24, or
 * 64: SPRITE_WIDE; the colour bob_image_t's color), 2 multicolour (w 12 or
 * 32; sprite_multicolors' colours and color), 4 sixteen colours (w 16;
 * img.transparent the transparent colour, the others palette entries
 * sprite * 16 + c); h 21, else SPRITE_TALL (one height for all,
 * sprite_height). bob_hw gives the sprites out in depth order each
 * bob_draw (the front-most bob sprite 0, the VIC's front), so a 16-colour
 * image's colours are those of the sprite it gets: give the 8 the same 16.
 * Its coordinates are the screen's at 320 x 200 (SPRITE_X0, SPRITE_Y0 added).
 *
 * bob_rrb's images are BOB_FMT_CHARS (bob_chars_from_rows): columns of
 * full-colour characters (8 pixels wide, bpp 8, on the 320x200 driver; 16,
 * bpp 4, on the 640x200 one), each a blank character, the image's top to
 * bottom, another blank; at a multiple of 64 from $4000 to $7FFFF; colour 0
 * transparent. bob_init takes the screen's RRB cells (tgi_ioctl
 * TGI_IOCTL_RRB: max times the widest image's columns + 1, up to 120, when
 * the screen has none) and a run of them for the set; a set made later is
 * in front of one made earlier. A row of the screen holds what fits of a
 * set's run (a column of an image a cell, and one more for each bob); what
 * does not fit is not shown. The VIC-IV draws a row's cells in the time of
 * a raster line: many bobs on one row can run out of it (the row garbled).
 * With two pages bob_draw writes the draw page's screen.
 *
 * Coordinates are signed (plain int is unsigned in cc45): a bob's (x, y)
 * is where its image's hot spot (hot_x, hot_y) goes. Collisions are by hit
 * box (box_*: in image pixels; all 0: the whole image), visible bobs only.
 */
#pragma once

#include <tgi.h>

typedef struct bob_driver {
    unsigned char kind;               /* 0 blit, 1 rrb, 2 hw */
} bob_driver_t;
extern const bob_driver_t bob_blit;   /* into the TGI draw page (tgi_putimage) */
extern const bob_driver_t bob_rrb;    /* on the raster rewrite buffer, after the TGI screen's rows */
extern const bob_driver_t bob_hw;     /* up to 8 bobs on the hardware sprites */

#define BOB_FMT_FCM    0              /* tgi_image_t stripes, 8 bpp (bob_blit) */
#define BOB_FMT_NCM    1              /* stripes, 4 bpp (bob_blit) */
#define BOB_FMT_CHARS  2              /* characters, column by column (bob_rrb) */
#define BOB_FMT_HW     3              /* hardware sprite data (bob_hw) */

typedef struct {
    tgi_image_t   img;
    unsigned char fmt;                /* BOB_FMT_* */
    signed char   hot_x, hot_y;       /* the bob's (x, y) is this pixel of the image */
    unsigned char box_x, box_y, box_w, box_h;   /* hit box in image pixels (all 0: the whole image) */
    unsigned char color;              /* bob_hw: a 1 or 2 bpp sprite's colour */
} bob_image_t;

typedef struct { unsigned char image, ticks; } bob_frame_t;   /* an image of the set, shown `ticks` frames */
typedef struct {
    const bob_frame_t *frames;
    unsigned char      count;
    unsigned char      flags;         /* BOB_ANIM_LOOP, BOB_ANIM_PINGPONG; neither: stops on the last */
} bob_anim_t;
#define BOB_ANIM_LOOP      1
#define BOB_ANIM_PINGPONG  2

typedef struct bob {
    signed int    x, y;               /* pixels (the image's hot spot) */
    unsigned char image;              /* index into the set's images */
    unsigned char depth;              /* drawn in increasing depth: higher is in front */
    unsigned char flags;              /* BOB_VISIBLE, BOB_ANIM_DONE (set by bob_animate) */
    unsigned char groups;             /* collision group bits (bob_hit) */
    const bob_anim_t *anim;           /* NULL: a still image */
    unsigned char frame, timer;
    signed int    dx, dy;             /* the back-end's: where it was drawn */
    unsigned char dimage, slot;       /* the back-end's: image drawn, the one drawn before it */
    unsigned long save;               /* BOB_ERASE_SAVE: this bob's save-under buffer (bob_save_size bytes) */
    void         *user;
} bob_t;
#define BOB_VISIBLE    0x01
#define BOB_ANIM_DONE  0x02
/* (the library's: 0x04 ping-pong going back, 0x20 removed, not yet erased,
 * 0x40 drawn, 0x80 in use) */

#define BOB_ERASE_NONE     0
#define BOB_ERASE_SAVE     1
#define BOB_ERASE_RESTORE  2

typedef struct {
    const bob_driver_t *drv;
    bob_t             *bobs;          /* the program's array */
    const bob_image_t *images;
    unsigned char      max, nimages;
    unsigned char      erase;         /* BOB_ERASE_* */
    unsigned long      background;    /* BOB_ERASE_RESTORE */
    signed int         cx1, cy1, cx2, cy2;   /* clip (bob_init: the screen; bob_clip) */
    unsigned char     *order;         /* max bytes from the program: bob indices in depth order */
    unsigned char      count;         /* the library's: bobs in use (in order) */
    unsigned char      last;          /* the library's: the bob drawn last ($FF: none) */
    unsigned char      cell, ncell;   /* bob_rrb's: the set's run of a row's RRB cells */
    unsigned char      rows[8];       /* bob_rrb's: the rows each page's run is in use in */
} bob_set_t;

#define BOB_OK          0
#define BOB_ERR_DRIVER  1             /* the back-end doesn't work with the installed TGI driver */
#define BOB_ERR_FORMAT  2             /* an image's format is not the back-end's */
#define BOB_ERR_FULL    3             /* no free bob / hardware sprite / RRB cells */

unsigned char bob_init(bob_set_t *s, const bob_driver_t *drv, bob_t *bobs, unsigned char *order, unsigned char max,
                       const bob_image_t *images, unsigned char nimages, unsigned char erase);
void          bob_done(bob_set_t *s);                 /* every bob erased; the sprites given back */
unsigned int  bob_save_size(const bob_set_t *s);      /* BOB_ERASE_SAVE: bytes one bob's buffer needs */
/* bob_blit: draw only inside (x1, y1)-(x2, y2) (kept to the screen); change it between bob_erase and bob_draw */
void          bob_clip(bob_set_t *s, signed int x1, signed int y1, signed int x2, signed int y2);

bob_t *bob_add(bob_set_t *s, unsigned char image, signed int x, signed int y, unsigned char depth);  /* NULL: full */
void   bob_remove(bob_set_t *s, bob_t *b);           /* (still erased by the next bob_erase) */
#define bob_pos(b, X, Y)    ((b)->x = (X), (b)->y = (Y))
#define bob_move(b, DX, DY) ((b)->x += (DX), (b)->y += (DY))
#define bob_show(b)         ((b)->flags |= BOB_VISIBLE)
#define bob_hide(b)         ((b)->flags &= ~BOB_VISIBLE)
#define bob_setimage(b, i)  ((b)->image = (i), (b)->anim = 0)
__fastcall__ void bob_depth(bob_set_t *s, bob_t *b, unsigned char depth);

__fastcall__ void bob_anim(bob_t *b, const bob_anim_t *a);   /* from frame 0; BOB_ANIM_DONE cleared */
#define bob_anim_done(b)    ((b)->flags & BOB_ANIM_DONE)
__fastcall__ void bob_animate(bob_set_t *s);                  /* every animated bob one tick */

__fastcall__ void bob_erase(bob_set_t *s);    /* bob_blit: what drawing covered, back (reverse order); bob_hw: nothing */
__fastcall__ void bob_draw(bob_set_t *s);     /* depth order; bob_hw: the sprites' registers */
__fastcall__ void bob_update(bob_set_t *s);   /* bob_erase, bob_animate, bob_draw */

__fastcall__ unsigned char bob_overlap(const bob_set_t *s, const bob_t *a, const bob_t *b);
__fastcall__ bob_t *bob_hit(const bob_set_t *s, const bob_t *b, unsigned char groups);  /* first other overlapping bob in groups */
__fastcall__ bob_t *bob_at(const bob_set_t *s, signed int x, signed int y);            /* front-most bob whose box holds (x, y) */

/* row-major 8-bit pixels (a C array from a picture) to the stripe layout at
 * dst (bpp 8 or 4: two pixels a byte); img's tgi_image_t and fmt filled
 * (hot spot and box 0); returns the address after it */
unsigned long bob_image_from_rows(bob_image_t *img, const unsigned char *rows, unsigned int w, unsigned int h,
                                  unsigned char bpp, signed int transparent, unsigned long dst);
/* the same to bob_rrb's layout (BOB_FMT_CHARS) from dst rounded up to a
 * multiple of 64 (bpp 8 or 4; colour 0 transparent); returns the address
 * after it */
unsigned long bob_chars_from_rows(bob_image_t *img, const unsigned char *rows, unsigned int w, unsigned int h,
                                  unsigned char bpp, unsigned long dst);

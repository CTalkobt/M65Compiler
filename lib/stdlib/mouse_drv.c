/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* mouse_drv.c — <mouse.h>'s driver set-up, the pointer and mouse_poll (#851;
 * stdlib_asm/mouse.s45 has the update, the interrupt hook and the position
 * functions)
 */

#include <mouse.h>
#include <sprites.h>
#include <stdlib.h>

/* mouse.s45's */
extern struct mouse_pos __mouse_xy;
extern struct mouse_box __mouse_box;
extern unsigned char __mouse_btn, __mouse_port, __mouse_spr, __mouse_ox[2];
extern volatile unsigned char __mouse_pots[4];
__fastcall__ void __mouse_update(void);
__fastcall__ void __mouse_place(void);
__fastcall__ void __mouse_irq_set(unsigned char on);

static const struct mouse_callbacks *cb;
static unsigned char installed, hidden, poll_only, exit_set;
static signed int seen_x, seen_y;      /* the position the program's callbacks have */

/* The arrow: 24 x 21, a bit a pixel (sprite images are 64-byte aligned) */
_Alignas(64) static const unsigned char arrow[64] = {
    0xC0, 0, 0,  0xE0, 0, 0,  0xF0, 0, 0,  0xF8, 0, 0,  0xFC, 0, 0,  0xFE, 0, 0,
    0xFF, 0, 0,  0xFF, 0x80, 0,  0xF8, 0, 0,  0xD8, 0, 0,  0x8C, 0, 0,  0x0C, 0, 0,
    0x06, 0, 0,  0x06, 0, 0,
};

static void def_hide(void) { sprite_hide(MOUSE_SPRITE); }
static void def_show(void) { sprite_show(MOUSE_SPRITE); }
static void def_none(void) { }
static void def_move(signed int v) { (void)v; }

const struct mouse_callbacks mouse_def_callbacks = {
    def_hide, def_show, def_none, def_none, def_move, def_move
};

static unsigned char is_default(void) {
    return cb == &mouse_def_callbacks;
}

/* The paddle lines as they are now (no move at the next update) */
static void reset_lines(void) {
    unsigned char i = (unsigned char)((__mouse_port - 1) << 1);
    __asm__("php\n sei");
    __mouse_ox[0] = __mouse_pots[i];
    __mouse_ox[1] = __mouse_pots[i + 1];
    __asm__("plp");
}

static void at_exit(void) {
    mouse_uninstall();
}

unsigned char mouse_install(const struct mouse_callbacks *c, const void *driver) {
    struct mouse_box b;
    if (driver != mouse_static_stddrv) return MOUSE_ERR_INV_DRIVER;
    if (installed) mouse_uninstall();
    cb = c ? c : &mouse_def_callbacks;
    hidden = 1;
    __mouse_spr = 0;
    b.minx = 0;
    b.miny = 0;
    b.maxx = 319;
    b.maxy = 199;
    mouse_setbox(&b);
    mouse_move(160, 100);
    seen_x = seen_y = -32768;
    __mouse_btn = 0;
    reset_lines();
    if (is_default()) {
        sprite_init();
        sprite_image(MOUSE_SPRITE, (unsigned long)(unsigned int)arrow);
        sprite_mode(MOUSE_SPRITE, SPRITE_HIRES);
        sprite_color(MOUSE_SPRITE, 1);
        sprite_hide(MOUSE_SPRITE);
    }
    installed = 1;
    if (!poll_only) __mouse_irq_set(1);
    if (!exit_set) {
        exit_set = 1;
        atexit(at_exit);
    }
    return MOUSE_ERR_OK;
}

unsigned char mouse_uninstall(void) {
    if (!installed) return MOUSE_ERR_OK;
    __mouse_irq_set(0);
    __mouse_spr = 0;
    if (is_default()) {
        sprite_hide(MOUSE_SPRITE);
        sprite_done();
    }
    installed = 0;
    return MOUSE_ERR_OK;
}

unsigned char mouse_load_driver(const struct mouse_callbacks *c, const char *driver) {
    (void)driver;
    return mouse_install(c, mouse_static_stddrv);
}

unsigned char mouse_unload(void) {
    return mouse_uninstall();
}

static const char *const msgs[] = {
    "No error",
    "No driver available",
    "Cannot load driver",
    "Invalid driver",
    "Mouse hardware not found",
    "Invalid ioctl code",
    "Unknown error",
};

const char *mouse_geterrormsg(unsigned char code) {
    return msgs[code > MOUSE_ERR_INV_IOCTL ? MOUSE_ERR_INV_IOCTL + 1 : code];
}

void mouse_hide(void) {
    if (!installed) return;
    if (hidden++ == 0) {
        __mouse_spr = 0;
        cb->hide();
    }
}

void mouse_show(void) {
    if (!installed || !hidden) return;
    if (--hidden == 0) {
        if (is_default()) {
            __mouse_spr = 1;
            __asm__("php\n sei");
            __mouse_place();
            __asm__("plp");
        }
        cb->show();
    }
}

void mouse_poll(void) {
    struct mouse_pos p;
    if (!installed) return;
    if (poll_only) {
        __asm__("php\n sei");
        __mouse_update();
        __asm__("plp");
    }
    if (is_default()) return;
    mouse_pos(&p);
    if (p.x == seen_x && p.y == seen_y) return;
    seen_x = p.x;
    seen_y = p.y;
    cb->prep();
    cb->movex(p.x);
    cb->movey(p.y);
    cb->draw();
}

unsigned char mouse_ioctl(unsigned char code, void *data) {
    unsigned char v = *(unsigned char *)data;
    if (code == MOUSE_IOCTL_PORT) {
        if (v != 1 && v != 2) return MOUSE_ERR_INV_IOCTL;
        __mouse_port = v;
        reset_lines();
        return MOUSE_ERR_OK;
    }
    if (code == MOUSE_IOCTL_POLL) {
        poll_only = v ? 1 : 0;
        if (installed) {
            if (!poll_only) reset_lines();
            __mouse_irq_set(!poll_only);
        }
        return MOUSE_ERR_OK;
    }
    return MOUSE_ERR_INV_IOCTL;
}

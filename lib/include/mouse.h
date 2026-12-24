/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* mouse.h — cc65's mouse API on the MEGA65's joystick ports (#851;
 * lib/stdlib_asm/mouse.s45, lib/stdlib/mouse_drv.c)
 *
 * The driver is built in, as joystick.h's and serial.h's: mouse_install(
 * &mouse_def_callbacks, mouse_static_stddrv), or mouse_load_driver(any name).
 * A 1351 mouse on port 1 (MOUSE_IOCTL_PORT: port 2), or an Amiga mouse: the
 * MEGA65 reads one as a 1351 once input_set_mouse_mode(port,
 * INPUT_MOUSE_AMIGA / _AUTO) of <input.h> says so. The position moves by the
 * paddle lines' changes ($D620/$D621, port 2 $D622/$D623: the 1351's position
 * modulo 64, times 2), y upwards as the mouse moves away; the buttons are the
 * joystick lines (left: fire, right: up).
 *
 * The position is updated once an interrupt from the KERNAL's IRQ vector
 * ($0314: mouse_install chains a handler in, below $4000 as <hw_raster.h>'s;
 * mouse_uninstall, and exit through atexit, put the vector back), or, after
 * mouse_ioctl(MOUSE_IOCTL_POLL, &on) with on 1, only when the program calls
 * mouse_poll() (at least once a frame: a 1351 moved more than 63 units between
 * two reads is read wrong).
 *
 * The pointer: with mouse_def_callbacks, hardware sprite MOUSE_SPRITE (0) shows
 * an arrow (<sprites.h>: mouse_install calls sprite_init, mouse_uninstall
 * sprite_done), its top left the mouse's position, moved by the update itself.
 * With callbacks of the program's: hide and show are called by mouse_hide /
 * mouse_show; prep, movex, movey and draw by mouse_poll when the position has
 * changed (not from the interrupt: a C function called from an interrupt
 * must not use static storage). The pointer starts hidden (mouse_show).
 *
 * Coordinates are signed; the box is (0, 0)-(319, 199) at first, the position
 * its middle. mouse_move does not clip; the next update clips to the box.
 */
#ifndef _MOUSE_H
#define _MOUSE_H

#define MOUSE_BTN_LEFT   0x10
#define MOUSE_BTN_RIGHT  0x01

#define MOUSE_ERR_OK          0
#define MOUSE_ERR_NO_DRIVER   1
#define MOUSE_ERR_CANNOT_LOAD 2
#define MOUSE_ERR_INV_DRIVER  3
#define MOUSE_ERR_NO_DEVICE   4
#define MOUSE_ERR_INV_IOCTL   5

/* mouse_ioctl codes of the MEGA65's driver */
#define MOUSE_IOCTL_PORT  0x80   /* *(unsigned char *)data: the port, 1 or 2 */
#define MOUSE_IOCTL_POLL  0x81   /* *(unsigned char *)data: 1 updated by mouse_poll only, 0 by the interrupt */

#define MOUSE_SPRITE 0           /* mouse_def_callbacks' pointer */

struct mouse_pos {
    signed int x;
    signed int y;
};

struct mouse_info {
    struct mouse_pos pos;
    unsigned char buttons;
};

struct mouse_box {
    signed int minx;
    signed int miny;
    signed int maxx;
    signed int maxy;
};

struct mouse_callbacks {
    void (*hide)(void);          /* the pointer hidden */
    void (*show)(void);          /* shown */
    void (*prep)(void);          /* before movex / movey */
    void (*draw)(void);          /* after them */
    void (*movex)(signed int x); /* the pointer to x */
    void (*movey)(signed int y);
};

/* The arrow on hardware sprite MOUSE_SPRITE */
extern const struct mouse_callbacks mouse_def_callbacks;

/* The driver (built in) and its name */
extern const void mouse_static_stddrv[];
extern const char mouse_stddrv[];

/* mouse_install(c, mouse_static_stddrv) whatever the name (no files to load) */
unsigned char mouse_load_driver(const struct mouse_callbacks *c, const char *driver);
unsigned char mouse_unload(void);
/* MOUSE_ERR_OK; MOUSE_ERR_INV_DRIVER for another driver */
unsigned char mouse_install(const struct mouse_callbacks *c, const void *driver);
unsigned char mouse_uninstall(void);
const char *mouse_geterrormsg(unsigned char code);

/* Hide / show the pointer (counted: as many shows as hides) */
void mouse_hide(void);
void mouse_show(void);

__fastcall__ void mouse_setbox(const struct mouse_box *box);
__fastcall__ void mouse_getbox(struct mouse_box *box);
__fastcall__ void mouse_move(signed int x, signed int y);
__fastcall__ unsigned char mouse_buttons(void);
__fastcall__ void mouse_pos(struct mouse_pos *pos);
__fastcall__ void mouse_info(struct mouse_info *info);
unsigned char mouse_ioctl(unsigned char code, void *data);

/* (MEGA65) the update (MOUSE_IOCTL_POLL) and the program's callbacks */
void mouse_poll(void);

#endif

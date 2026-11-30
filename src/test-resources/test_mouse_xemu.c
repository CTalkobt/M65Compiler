/* test_mouse_xemu.c — <mouse.h> (cc65's mouse API) and input_paddle (#851)
 *
 * The driver's paddle and joystick registers (mouse.s45's weak ___mouse_pots,
 * ___mouse_cia) are this program's RAM, so a 1351's moves and buttons are
 * made here: a paddle line's change d (mod 128) moves by d / 2, below $40
 * right / up, else left / down.
 *   [0] mouse_install: another driver refused; mouse_geterrormsg
 *   [1] at first: (160, 100), the box (0, 0)-(319, 199), no buttons
 *   [2] moves right and up, left and down (mouse_poll with MOUSE_IOCTL_POLL)
 *   [3] clipped to the box at the next update; mouse_setbox / mouse_getbox;
 *       mouse_move not clipped
 *   [4] the buttons: left (the fire line), right (the up line); mouse_info
 *   [5] the program's callbacks: hide / show counted; prep, movex, movey,
 *       draw from mouse_poll when the position changed
 *   [6] port 2 (MOUSE_IOCTL_PORT); an unknown ioctl refused
 *   [7] the interrupt (MOUSE_IOCTL_POLL 0): moves without mouse_poll; the
 *       KERNAL's IRQ vector back after mouse_uninstall
 *   [8] mouse_def_callbacks: the arrow on sprite 0 at (x + 24, y + 50) when
 *       shown, off when hidden
 *   [9] input_paddle: the registers $D620-$D623; 0 for another port
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A AA
 */
#include <mouse.h>
#include <input.h>
#include <time.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
#define REG(a) (*(volatile unsigned char *)(a))

/* the driver's registers, here */
volatile unsigned char __mouse_pots[4];
volatile unsigned char __mouse_cia[2];

static struct mouse_pos p;
static struct mouse_info inf;
static struct mouse_box box;

static unsigned char n_hide, n_show, n_prep, n_draw;
static signed int last_x, last_y;
static void my_hide(void) { n_hide++; }
static void my_show(void) { n_show++; }
static void my_prep(void) { n_prep++; }
static void my_draw(void) { n_draw++; }
static void my_movex(signed int x) { last_x = x; }
static void my_movey(signed int y) { last_y = y; }
static const struct mouse_callbacks mine = { my_hide, my_show, my_prep, my_draw, my_movex, my_movey };

static unsigned char at(signed int x, signed int y) {
    mouse_pos(&p);
    return p.x == x && p.y == y;
}

int main(void) {
    unsigned char i, ok, v;
    unsigned int vec;
    for (i = 0; i < 11; i++) RESULT(i) = 0;
    __mouse_pots[0] = 0x40;
    __mouse_pots[1] = 0x40;
    __mouse_cia[0] = 0xFF;
    __mouse_cia[1] = 0xFF;
    vec = *(volatile unsigned int *)0x0314;

    /* [0] */
    v = 1;
    ok = mouse_ioctl(MOUSE_IOCTL_POLL, &v) == MOUSE_ERR_OK;
    ok = ok && mouse_install(&mine, &mine) == MOUSE_ERR_INV_DRIVER;
    ok = ok && mouse_install(&mine, mouse_static_stddrv) == MOUSE_ERR_OK;
    ok = ok && mouse_geterrormsg(MOUSE_ERR_INV_DRIVER)[0] == 'I' && mouse_geterrormsg(99)[0] == 'U';
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    mouse_getbox(&box);
    mouse_poll();
    ok = at(160, 100) && box.minx == 0 && box.miny == 0 && box.maxx == 319 && box.maxy == 199 &&
         mouse_buttons() == 0;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    __mouse_pots[0] = 0x40 + 20;           /* right 10 */
    __mouse_pots[1] = 0x40 + 10;           /* up 5 */
    mouse_poll();
    ok = at(170, 95);
    __mouse_pots[0] = 0x40;                /* left 10 */
    __mouse_pots[1] = 0x40 + 4;            /* down 3 ($4A -> $44) */
    mouse_poll();
    ok = ok && at(160, 98);
    __mouse_pots[0] = 0x7E;                /* (wraps: $40 -> $7E right 31) */
    mouse_poll();
    ok = ok && at(191, 98);
    __mouse_pots[0] = 0x00;                /* $7E -> $00: +2 (mod 128), right 1 */
    mouse_poll();
    ok = ok && at(192, 98);
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    for (i = 0; i < 6; i++) {              /* right 30 a time: to the box's edge */
        __mouse_pots[0] = (unsigned char)(__mouse_pots[0] + 60);
        mouse_poll();
    }
    ok = at(319, 98);
    box.minx = 10; box.miny = 20; box.maxx = 100; box.maxy = 50;
    mouse_setbox(&box);
    box.minx = box.miny = box.maxx = box.maxy = 0;
    mouse_getbox(&box);
    ok = ok && box.minx == 10 && box.maxy == 50;
    mouse_poll();
    ok = ok && at(100, 50);
    mouse_move(-5, 7);                     /* not clipped by mouse_move */
    ok = ok && at(-5, 7);
    mouse_poll();
    ok = ok && at(10, 20);
    box.minx = 0; box.miny = 0; box.maxx = 319; box.maxy = 199;
    mouse_setbox(&box);
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    __mouse_cia[1] = 0xEF;                 /* fire low: left */
    mouse_poll();
    ok = mouse_buttons() == MOUSE_BTN_LEFT;
    __mouse_cia[1] = 0xFE;                 /* up low: right */
    mouse_poll();
    ok = ok && mouse_buttons() == MOUSE_BTN_RIGHT;
    __mouse_cia[1] = 0xEE;
    mouse_poll();
    mouse_info(&inf);
    ok = ok && inf.buttons == (MOUSE_BTN_LEFT | MOUSE_BTN_RIGHT) && inf.pos.x == 10 && inf.pos.y == 20;
    __mouse_cia[1] = 0xFF;
    mouse_poll();
    ok = ok && mouse_buttons() == 0 && __mouse_cia[0] == 0xFF;
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    n_prep = n_draw = 0;
    mouse_show();                          /* hidden once: shown */
    mouse_show();                          /* (shown already: nothing) */
    mouse_hide();
    mouse_hide();                          /* hidden twice */
    mouse_show();                          /* still hidden */
    ok = n_show == 1 && n_hide == 1;
    mouse_show();
    ok = ok && n_show == 2;
    mouse_poll();                          /* not moved: no callbacks */
    ok = ok && n_prep == 0;
    __mouse_pots[1] = (unsigned char)(__mouse_pots[1] - 8);   /* down 4 */
    mouse_poll();
    ok = ok && n_prep == 1 && n_draw == 1 && last_x == 10 && last_y == 24;
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    v = 2;
    ok = mouse_ioctl(MOUSE_IOCTL_PORT, &v) == MOUSE_ERR_OK;
    __mouse_pots[0] = (unsigned char)(__mouse_pots[0] + 40);  /* port 1: ignored */
    __mouse_pots[2] = (unsigned char)(__mouse_pots[2] + 8);   /* port 2: right 4 */
    mouse_poll();
    ok = ok && at(14, 24);
    v = 3;
    ok = ok && mouse_ioctl(MOUSE_IOCTL_PORT, &v) == MOUSE_ERR_INV_IOCTL && mouse_ioctl(0x7F, &v) == MOUSE_ERR_INV_IOCTL;
    v = 1;
    mouse_ioctl(MOUSE_IOCTL_PORT, &v);
    RESULT(6) = ok ? 7 : 0;

    /* [7] */
    v = 0;
    ok = mouse_ioctl(MOUSE_IOCTL_POLL, &v) == MOUSE_ERR_OK && *(volatile unsigned int *)0x0314 != vec;
    __mouse_pots[0] = (unsigned char)(__mouse_pots[0] + 20);  /* right 10, by the interrupt */
    {
        clock_t t = clock();
        while (clock() - t < 3) { }
    }
    ok = ok && at(24, 24);
    mouse_uninstall();
    ok = ok && *(volatile unsigned int *)0x0314 == vec;
    RESULT(7) = ok ? 8 : 0;

    /* [8] */
    v = 1;
    mouse_ioctl(MOUSE_IOCTL_POLL, &v);
    ok = mouse_install(&mouse_def_callbacks, mouse_static_stddrv) == MOUSE_ERR_OK && !(REG(0xD015) & 1);
    mouse_show();
    ok = ok && (REG(0xD015) & 1) && REG(0xD000) == 160 + 24 && REG(0xD001) == 100 + 50;
    __mouse_pots[0] = (unsigned char)(__mouse_pots[0] + 8);   /* right 4: the sprite follows */
    mouse_poll();
    ok = ok && REG(0xD000) == 164 + 24;
    mouse_move(300, 10);
    ok = ok && REG(0xD000) == (unsigned char)(300 + 24) && (REG(0xD010) & 1) && REG(0xD001) == 60;
    mouse_hide();
    ok = ok && !(REG(0xD015) & 1);
    mouse_uninstall();
    RESULT(8) = ok ? 9 : 0;

    /* [9] */
    ok = input_paddle(1, 0) == REG(0xD620) && input_paddle(1, 1) == REG(0xD621) &&
         input_paddle(2, 0) == REG(0xD622) && input_paddle(2, 1) == REG(0xD623) &&
         input_paddle(3, 0) == 0 && input_paddle(1, 2) == 0;
    RESULT(9) = ok ? 10 : 0;

    RESULT(10) = 0xAA;
    return 0;
}

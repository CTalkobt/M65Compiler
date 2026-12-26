/* test_tgi3d_xemu.c — <tgi3d.h> (#848): a cube on the 320x200 screen
 *
 * The cube: vertices at +-50 model units, scale 2 (+-200 world units),
 * 1000 units ahead, focal length 256, the view's centre (160, 100). Its
 * front face (z 800) then projects to x 96..224, y 36..164.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] tgi3d_orient: yaw 0 the identity; yaw 64 and pitch 64, and yaw 10,
 *       pitch 20, roll 30, as computed on the PC (within 3 in 32767)
 *   [1] TGI3D_WIRE: 12 edges; the front face's corners in scratch; the box
 *       drawn; pixels on the front face's top edge and the back face's
 *   [2] TGI3D_HIDDEN: square on, the front face's 4 edges (the back
 *       face's not drawn); turned 45 degrees (yaw 32), 7 (front and right)
 *   [3] TGI3D_FLAT: 1 face, lit from the eye: colour + 3 of 4 shades at
 *       the centre and its corner; the TGI colour kept; outside it nothing
 *       drawn
 *   [4] too near: the cube 100 units ahead (its front face behind the
 *       eye): only the back face's 4 edges (the others reach behind it)
 *   [5] behind the eye: nothing drawn, the box empty (x2 < x1); bbox NULL
 *   [6] $AA sentinel
 */
#pragma cc45 signed_default

#include <tgi3d.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static const tgi3d_vtx_t cv[8] = {
    { -50, -50, -50 }, { 50, -50, -50 }, { 50, 50, -50 }, { -50, 50, -50 },
    { -50, -50, 50 },  { 50, -50, 50 },  { 50, 50, 50 },  { -50, 50, 50 },
};
static const unsigned char f0[] = { 0, 1, 2, 3 }, f1[] = { 4, 7, 6, 5 }, f2[] = { 1, 5, 6, 2 };
static const unsigned char f3[] = { 0, 3, 7, 4 }, f4[] = { 3, 2, 6, 7 }, f5[] = { 0, 4, 5, 1 };
enum { FRONT, BACK, RIGHT, LEFT, TOP, BOTTOM };
static const tgi3d_face_t cf[6] = {
    { 0, 0, -127, 16, 4, f0 }, { 0, 0, 127, 16, 4, f1 },  { 127, 0, 0, 16, 4, f2 },
    { -127, 0, 0, 16, 4, f3 }, { 0, 127, 0, 16, 4, f4 },  { 0, -127, 0, 16, 4, f5 },
};
static const tgi3d_edge_t ce[12] = {
    { 0, 1, FRONT, BOTTOM }, { 1, 2, FRONT, RIGHT }, { 2, 3, FRONT, TOP }, { 3, 0, FRONT, LEFT },
    { 4, 5, BACK, BOTTOM },  { 5, 6, BACK, RIGHT },  { 6, 7, BACK, TOP },  { 7, 4, BACK, LEFT },
    { 0, 4, LEFT, BOTTOM },  { 1, 5, RIGHT, BOTTOM }, { 2, 6, RIGHT, TOP }, { 3, 7, LEFT, TOP },
};
static const tgi3d_mesh_t cube = { cv, ce, cf, 8, 12, 6, 2 };

static tgi3d_obj_t ob;
static tgi3d_view_t vw = { 160, 100, 256, 0, 0, -127, 4 };
static signed int sc[16], box[4];

static int near(int a, int b, unsigned char d) { return a - b <= d && b - a <= d; }

static int mat(const signed int *want) {
    unsigned char i;
    for (i = 0; i < 9; i++)
        if (!near(ob.m[i], want[i], 3)) return 0;
    return 1;
}

static void clear(void) {
    tgi_setcolor(0);
    tgi_bar(0, 0, 319, 199);
    tgi_setcolor(1);
}

static void place(unsigned char yaw, signed long z) {
    ob.yaw = yaw;
    ob.pitch = ob.roll = 0;
    ob.x = ob.y = 0;
    ob.z = z * 256;
    tgi3d_orient(&ob);
}

int main(void) {
    static const signed int id[9] = { 32767, 0, 0, 0, 32767, 0, 0, 0, 32767 };
    static const signed int m1[9] = { 0, 32767, 0, 0, 0, -32767, -32767, 0, 0 };
    static const signed int m2[9] = { 26072, -18565, 7022, 19407, 21412, -15446, 4163, 16449, 28032 };
    unsigned char n;
    int ok;
    OUT[6] = 0;

    /* [0] */
    place(0, 1000);
    ok = mat(id);
    ob.yaw = 64; ob.pitch = 64; ob.roll = 0;
    tgi3d_orient(&ob);
    ok = ok && mat(m1);
    ob.yaw = 10; ob.pitch = 20; ob.roll = 30;
    tgi3d_orient(&ob);
    OUT[0] = ok && mat(m2);

    ok = tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();

    /* [1] */
    clear();
    place(0, 1000);
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_WIRE, sc, box);
    ok = ok && n == 12 && near(sc[0], 96, 1) && near(sc[1], 164, 1) && near(sc[4], 224, 1) && near(sc[5], 36, 1);
    ok = ok && near(box[0], 96, 1) && near(box[1], 36, 1) && near(box[2], 224, 1) && near(box[3], 164, 1);
    ok = ok && tgi_getpixel(160, sc[5]) == 1 && tgi_getpixel(160, sc[13]) == 1 && tgi_getpixel(160, 100) == 0;
    OUT[1] = (unsigned char)ok;

    /* [2] */
    clear();
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_HIDDEN, sc, box);
    ok = n == 4 && tgi_getpixel(160, sc[5]) == 1 && tgi_getpixel(160, sc[13]) == 0;
    clear();
    place(32, 1000);
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_HIDDEN, sc, box);
    OUT[2] = ok && n == 7;

    /* [3] */
    clear();
    place(0, 1000);
    tgi_setcolor(9);
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_FLAT, sc, box);
    OUT[3] = n == 1 && tgi_getpixel(160, 100) == 16 + 3 && tgi_getpixel(sc[0], sc[1]) == 19 &&
             tgi_getpixel(sc[0] - 2, 100) == 0 && tgi_getpixel(10, 10) == 0 && tgi_getcolor() == 9;

    /* [4] */
    clear();
    place(0, 100);
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_WIRE, sc, box);
    OUT[4] = n == 4;

    /* [5] */
    clear();
    place(0, -1000);
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_WIRE, sc, box);
    ok = n == 0 && box[2] < box[0];
    n = tgi3d_draw(&cube, &ob, &vw, TGI3D_HIDDEN, sc, 0);
    OUT[5] = ok && n == 0;

    tgi_done();
    tgi_uninstall();
    OUT[6] = 0xAA;
    return 0;
}

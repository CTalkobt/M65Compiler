/* tgi3d_hw.c — tgi_polygon and <tgi3d.h> timed on a MEGA65 (#848)
 *
 * Polygons 32 times each (a 151x151 square, tgi_bar's rectangle of the same
 * size, a triangle, a 2x151 sliver), then a turning cube 64 frames in each
 * mode (its box cleared before each frame, that time given apart); in
 * clock() ticks, logged with net_log to the PC (-DPC_IP).
 *
 *   OUT=build/hw/tgi3d src/test/hw/run_hw.sh src/test/hw/tgi3d_hw.c
 */
#pragma cc45 signed_default
#include <tgi3d.h>
#include <net.h>
#include <time.h>

#ifndef PC_IP
#error "build with -DPC_IP='\"a.b.c.d\"' (run_hw.sh does)"
#endif

enum { FRONT, BACK, RIGHT, LEFT, TOP, BOTTOM };
static const tgi3d_vtx_t cv[8] = {
    { -50, -50, -50 }, { 50, -50, -50 }, { 50, 50, -50 }, { -50, 50, -50 },
    { -50, -50, 50 },  { 50, -50, 50 },  { 50, 50, 50 },  { -50, 50, 50 },
};
static const unsigned char f0[] = { 0, 1, 2, 3 }, f1[] = { 4, 7, 6, 5 }, f2[] = { 1, 5, 6, 2 };
static const unsigned char f3[] = { 0, 3, 7, 4 }, f4[] = { 3, 2, 6, 7 }, f5[] = { 0, 4, 5, 1 };
static const tgi3d_face_t cf[6] = {
    { 0, 0, -127, 16, 4, f0 }, { 0, 0, 127, 16, 4, f1 },  { 127, 0, 0, 16, 4, f2 },
    { -127, 0, 0, 16, 4, f3 }, { 0, 127, 0, 16, 4, f4 },  { 0, -127, 0, 16, 4, f5 },
};
static const tgi3d_edge_t ce[12] = {
    { 0, 1, FRONT, BOTTOM }, { 1, 2, FRONT, RIGHT }, { 2, 3, FRONT, TOP }, { 3, 0, FRONT, LEFT },
    { 4, 5, BACK, BOTTOM },  { 5, 6, BACK, RIGHT },  { 6, 7, BACK, TOP },  { 7, 4, BACK, LEFT },
    { 0, 4, LEFT, BOTTOM },  { 1, 5, RIGHT, BOTTOM }, { 2, 6, RIGHT, TOP }, { 3, 7, LEFT, TOP },
};
static const tgi3d_mesh_t cube = { cv, ce, cf, 8, 12, 6, 2 };   /* 400 units across */

static tgi3d_obj_t ob;
static tgi3d_view_t vw = { 160, 100, 256, 0, 0, -127, 4 };
static signed int sc[16], box[4];
static const char *const names[3] = { "WIRE", "HIDDEN", "FLAT" };

static const signed int sq[] = { 80, 20, 230, 20, 230, 170, 80, 170 };
static const signed int tri[] = { 155, 20, 230, 170, 80, 170 };
static const signed int thin[] = { 155, 20, 156, 20, 156, 170, 155, 170 };

int main(void) {
    unsigned char mode, i;
    clock_t t0, t1, tc;
    if (net_init() || net_dhcp()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- TGI3D_HW (clock %u/s)", (unsigned)CLOCKS_PER_SEC);
    tgi_install(tgi_static_stddrv);
    tgi_init();

    tgi_setcolor(3);
    t0 = clock();
    for (i = 0; i < 32; i++) tgi_polygon(sq, 4);
    net_log("POLYGON 151X151 X32: %lu", (unsigned long)(clock() - t0));
    t0 = clock();
    for (i = 0; i < 32; i++) tgi_bar(80, 20, 230, 170);
    net_log("BAR 151X151 X32: %lu", (unsigned long)(clock() - t0));
    t0 = clock();
    for (i = 0; i < 32; i++) tgi_polygon(tri, 3);
    net_log("TRIANGLE X32: %lu", (unsigned long)(clock() - t0));
    t0 = clock();
    for (i = 0; i < 32; i++) tgi_polygon(thin, 4);
    net_log("POLYGON 2X151 X32: %lu", (unsigned long)(clock() - t0));
    tgi_clear();

    ob.z = 600L * 256;
    for (mode = 0; mode < 3; mode++) {
        t0 = clock();
        tc = 0;
        for (i = 0; i < 64; i++) {
            ob.yaw = i * 4;
            ob.pitch = i * 3;
            ob.roll = i;
            t1 = clock();
            tgi_setcolor(0);
            tgi_bar(box[0], box[1], box[2], box[3]);
            tc += clock() - t1;
            tgi_setcolor(1);
            tgi3d_orient(&ob);
            tgi3d_draw(&cube, &ob, &vw, mode, sc, box);
        }
        net_log("%s: 64 FRAMES %lu TICKS (CLEAR %lu)", names[mode], (unsigned long)(clock() - t0), (unsigned long)tc);
    }
    tgi_done();
    tgi_uninstall();
    net_log("--END--");
    return 0;
}

/* path_hw.c — <path.h>'s speed on a MEGA65 (#847): each bake ten times
 * (a Catmull-Rom curve through 5 points, a Bezier segment, a closed square
 * of lines, a point every 2 pixels), then 10000 path_step and path_heading
 * calls; the clock's ticks logged with net_log (to -DPC_IP='"a.b.c.d"',
 * else broadcast).
 *   src/test/hw/run_hw.sh src/test/hw/path_hw.c */
#pragma cc45 signed_default
#include <path.h>
#include <net.h>
#include <time.h>

static path_pt_t buf[600];
static path_t p;
static path_follow_t f;

int main(void) {
    static const path_pt_t cr[] = { { -16, 100 }, { 60, 20 }, { 140, 150 }, { 220, 40 }, { 336, 120 } };
    static const path_pt_t sq[] = { { 0, 0 }, { 300, 0 }, { 300, 180 }, { 0, 180 } };
    unsigned int i, n = 0;
    clock_t t0;
    signed int x, y;
    unsigned char h = 0;
    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- PATH (clock %u/s)", (unsigned)CLOCKS_PER_SEC);
    t0 = clock();
    for (i = 0; i < 10; i++) n = path_catmull(&p, cr, 5, 2, buf, 600);
    net_log("CATMULL 5 PTS STEP 2 X10: %u POINTS, %lu TICKS", n, (unsigned long)(clock() - t0));
    t0 = clock();
    for (i = 0; i < 10; i++) n = path_bezier(&p, cr, 4, 2, buf, 600);
    net_log("BEZIER 1 SEG STEP 2 X10: %u POINTS, %lu TICKS", n, (unsigned long)(clock() - t0));
    p.flags = PATH_LOOP;
    t0 = clock();
    for (i = 0; i < 10; i++) n = path_lines(&p, sq, 4, 2, buf, 600);
    net_log("LINES SQUARE STEP 2 X10: %u POINTS, %lu TICKS", n, (unsigned long)(clock() - t0));
    path_start(&f, &p, 0x0180, 10, 10);
    t0 = clock();
    for (i = 0; i < 10000; i++) path_step(&f, &x, &y);
    net_log("PATH_STEP X10000: %lu TICKS", (unsigned long)(clock() - t0));
    t0 = clock();
    for (i = 0; i < 10000; i++) h += path_heading(&f);
    net_log("PATH_HEADING X10000: %lu TICKS (%u)", (unsigned long)(clock() - t0), h);
    net_log("--END--");
    return 0;
}

/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi3d.c — <tgi3d.h> (#848): tgi3d_orient and tgi3d_draw
 *
 * A vertex is put in camera space when first needed (m . v, then scaled to
 * 16.8 world units and the position added) and projected with one
 * division (x / z as 16.16, times the focal length); scratch keeps the
 * point, NOPT until then, BEHIND when it is too near (or behind) the eye.
 * A face is turned to the eye when n' . P < 0: n' its normal turned
 * (m . n, 1.15 dropped: -127..127), P its first vertex in camera space. */

#include <tgi3d.h>
#include <fixed.h>
#include <string.h>

#define NOPT    ((signed int)0x8000)
#define BEHIND  ((signed int)0x8001)
#define LIM     16000                   /* (projected points clamped: tgi_line's range) */

/* sin of 0..64 (a quarter turn), 1.15: sincos16.h's */
static const signed int qsin[65] = { 0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767 };

static signed int isin(unsigned char a) {
    unsigned char q = a & 63;
    signed int s;
    if (a & 64) q = 64 - q;
    s = qsin[q];
    return (a & 128) ? -s : s;
}
#define icos(a) isin((unsigned char)((a) + 64))

static signed int mul15(signed int a, signed int b) {
    return (signed int)(((signed long)a * b) >> 15);
}

void tgi3d_orient(tgi3d_obj_t *o) {
    signed int sy = isin(o->yaw), cy = icos(o->yaw);
    signed int sx = isin(o->pitch), cx = icos(o->pitch);
    signed int sz = isin(o->roll), cz = icos(o->roll);
    signed int a00 = cy, a01 = mul15(sy, sx), a02 = mul15(sy, cx);
    signed int a10 = 0, a11 = cx, a12 = -sx;
    signed int a20 = -sy, a21 = mul15(cy, sx), a22 = mul15(cy, cx);
    signed int *m = o->m;
    m[0] = mul15(a00, cz) + mul15(a01, sz);
    m[1] = mul15(a01, cz) - mul15(a00, sz);
    m[2] = a02;
    m[3] = mul15(a10, cz) + mul15(a11, sz);
    m[4] = mul15(a11, cz) - mul15(a10, sz);
    m[5] = a12;
    m[6] = mul15(a20, cz) + mul15(a21, sz);
    m[7] = mul15(a21, cz) - mul15(a20, sz);
    m[8] = a22;
}

static const tgi3d_mesh_t *ms;
static const tgi3d_obj_t *ob;
static const tgi3d_view_t *vw;
static signed int *pts;
static signed int bx1, by1, bx2, by2;
static signed long P[3];
static unsigned char vis[32];           /* the faces turned to the eye */

/* m . (x, y, z): 1.15 times the vector */
static signed long rot(unsigned char r, signed char x, signed char y, signed char z) {
    const signed int *m = ob->m + r * 3;
    return (signed long)m[0] * x + (signed long)m[1] * y + (signed long)m[2] * z;
}

/* vertex i in camera space, into P */
static void xform(unsigned char i) {
    const tgi3d_vtx_t *p = &ms->v[i];
    unsigned char r, sh = ms->scale;
    signed long t;
    for (r = 0; r < 3; r++) {
        t = rot(r, p->x, p->y, p->z);   /* model units * 2^15 */
        t = sh >= 7 ? t << (sh - 7) : t >> (7 - sh);    /* world 16.8 */
        P[r] = t + (&ob->x)[r];
    }
}

static signed int clampi(signed long v) {
    return v > LIM ? LIM : v < -LIM ? -LIM : (signed int)v;
}

/* vertex i projected (scratch): 0 when it is too near */
static unsigned char proj(unsigned char i) {
    signed int *q = pts + 2 * i;
    signed long r;
    if (q[0] == NOPT) {
        xform(i);
        if (P[2] < TGI3D_NEAR) {
            q[0] = BEHIND;
            return 0;
        }
        r = __fx32_div(P[0], P[2], 16);
        q[0] = clampi(vw->cx + __fx32_mul(r, (signed long)vw->focal, 16));
        r = __fx32_div(P[1], P[2], 16);
        q[1] = clampi(vw->cy - __fx32_mul(r, (signed long)vw->focal, 16));
    }
    return q[0] != BEHIND;
}

static void grow(signed int x, signed int y) {
    if (x < bx1) bx1 = x;
    if (x > bx2) bx2 = x;
    if (y < by1) by1 = y;
    if (y > by2) by2 = y;
}

#define VIS(f) (vis[(f) >> 3] & (unsigned char)(1 << ((f) & 7)))

unsigned char tgi3d_draw(const tgi3d_mesh_t *mesh, const tgi3d_obj_t *o, const tgi3d_view_t *v,
                         unsigned char mode, signed int *scratch, signed int *bbox) {
    static signed int poly[2 * TGI_POLYGON_MAX];
    const tgi3d_face_t *f;
    const tgi3d_edge_t *e;
    unsigned char i, k, ok, drawn = 0, col;
    signed long n0, n1, n2, d;
    ms = mesh;
    ob = o;
    vw = v;
    pts = scratch;
    bx1 = by1 = 0x7FFF;
    bx2 = by2 = -0x7FFF;
    for (i = 0; i < mesh->nv; i++) scratch[2 * i] = NOPT;
    memset(vis, 0, sizeof vis);
    if (mode != TGI3D_WIRE)
        for (i = 0; i < mesh->nf; i++) {
            f = &mesh->f[i];
            if (f->n < 3) continue;
            n0 = rot(0, f->nx, f->ny, f->nz) >> 15;
            n1 = rot(1, f->nx, f->ny, f->nz) >> 15;
            n2 = rot(2, f->nx, f->ny, f->nz) >> 15;
            xform(f->v[0]);
            d = n0 * (P[0] >> 2) + n1 * (P[1] >> 2) + n2 * (P[2] >> 2);
            if (d < 0) vis[i >> 3] |= (unsigned char)(1 << (i & 7));
        }
    if (mode == TGI3D_FLAT) {
        col = tgi_getcolor();
        for (i = 0; i < mesh->nf; i++) {
            if (!VIS(i)) continue;
            f = &mesh->f[i];
            if (f->n > TGI_POLYGON_MAX) continue;
            for (k = 0, ok = 1; k < f->n && ok; k++) {
                ok = proj(f->v[k]);
                poly[2 * k] = scratch[2 * f->v[k]];
                poly[2 * k + 1] = scratch[2 * f->v[k] + 1];
            }
            if (!ok) continue;
            for (k = 0; k < f->n; k++) grow(poly[2 * k], poly[2 * k + 1]);
            k = 0;
            if (v->shades > 1) {
                n0 = rot(0, f->nx, f->ny, f->nz) >> 15;
                n1 = rot(1, f->nx, f->ny, f->nz) >> 15;
                n2 = rot(2, f->nx, f->ny, f->nz) >> 15;
                d = n0 * v->lx + n1 * v->ly + n2 * v->lz;   /* 127 * 127 facing it */
                if (d > 0) {
                    d = d * v->shades / 16130;
                    k = d >= v->shades ? v->shades - 1 : (unsigned char)d;
                }
            }
            tgi_setcolor((unsigned char)(f->color + k));
            tgi_polygon(poly, f->n);
            drawn++;
        }
        tgi_setcolor(col);
    } else {
        for (i = 0; i < mesh->ne; i++) {
            e = &mesh->e[i];
            if (mode == TGI3D_HIDDEN && !VIS(e->f1) && (e->f2 == TGI3D_NOFACE || !VIS(e->f2))) continue;
            if (!proj(e->a) || !proj(e->b)) continue;
            tgi_line(scratch[2 * e->a], scratch[2 * e->a + 1], scratch[2 * e->b], scratch[2 * e->b + 1]);
            grow(scratch[2 * e->a], scratch[2 * e->a + 1]);
            grow(scratch[2 * e->b], scratch[2 * e->b + 1]);
            drawn++;
        }
    }
    if (bbox) {
        if (!drawn) bx1 = by1 = 0, bx2 = by2 = -1;
        bbox[0] = bx1;
        bbox[1] = by1;
        bbox[2] = bx2;
        bbox[3] = by2;
    }
    return drawn;
}

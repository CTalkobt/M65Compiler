/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi3d.h — simple 3D objects drawn through TGI (#848)
 *
 * A mesh (the program's constant data: vertices, edges, faces) placed and
 * turned by an object, drawn through a view onto the installed <tgi.h>
 * screen, any driver:
 *
 *   TGI3D_WIRE    every edge                         (tgi_line, the colour)
 *   TGI3D_HIDDEN  the edges of the faces turned to    (as Elite: a convex
 *                 the eye                             object's hidden lines)
 *   TGI3D_FLAT    those faces filled (tgi_polygon),   face colour + a shade
 *                 painter's order needs none for one  from its normal and the
 *                 convex object                       view's light
 *
 *   static tgi3d_obj_t ship;
 *   ship.z = 400L * 256; ship.yaw = 10; tgi3d_orient(&ship);
 *   tgi3d_draw(&cube, &ship, &view, TGI3D_HIDDEN, scratch, box);
 *
 * Space: x right, y up, z away from the eye, which is at the origin. A
 * vertex is in model units (-127..127), a model unit 2^scale world units
 * (scale 0-8); an object's position is in world units, 16.8 (signed long:
 * 256 a unit); its matrix 1.15 (tgi3d_orient, or the program's own). A
 * point at (x, y, z) shows at (cx + x * focal / z, cy - y * focal / z);
 * one less than a world unit in front of the eye (z < 256) is not drawn,
 * nor the edges and faces that use it.
 *
 * Faces: a normal pointing out (length 127: TGI3D_NORMAL scales one), the
 * vertices in order around it; a face is turned to the eye when its normal
 * and the eye-to-vertex vector point opposite ways (the dot product). An
 * edge names its two faces (f2 TGI3D_NOFACE for an edge of one: an open
 * mesh); TGI3D_HIDDEN draws an edge when one of them is turned to the eye.
 *
 * Flat shading: a face's colour is color + its shade, 0 to shades - 1: the
 * light (lx, ly, lz, towards it, length 127) along its normal, 0 for a
 * face lit from behind or edge-on; shades 0 or 1: color alone. The program
 * fills color .. color + shades - 1 with the ramp (tgi_setpalette,
 * <palette.h>).
 *
 * No heap: scratch is the program's, 2 signed ints a vertex (the projected
 * points); bbox (or NULL) gets the box of what was drawn, x1, y1, x2, y2
 * (x2 < x1 when nothing was): with two pages (mega65-fcm2), the area to
 * clear on the page before drawing on it again. Arithmetic: the hardware
 * multiplier and divider (fixed.h's __fx32_mul / __fx32_div), one division
 * a vertex drawn. Library: stdlib/tgi3d.c; test: test_tgi3d_xemu.c.
 */
#ifndef _TGI3D_H
#define _TGI3D_H

#include <tgi.h>

typedef struct { signed char x, y, z; } tgi3d_vtx_t;           /* model units */
typedef struct { unsigned char a, b, f1, f2; } tgi3d_edge_t;   /* its vertices, its faces */
typedef struct {
    signed char nx, ny, nz;             /* the normal, out, length 127 */
    unsigned char color;                /* TGI3D_FLAT's (the ramp's first) */
    unsigned char n;                    /* vertices (3 .. TGI_POLYGON_MAX) */
    const unsigned char *v;             /* their indices, in order around it */
} tgi3d_face_t;
typedef struct {
    const tgi3d_vtx_t *v;
    const tgi3d_edge_t *e;
    const tgi3d_face_t *f;
    unsigned char nv, ne, nf;
    unsigned char scale;                /* a model unit: 2^scale world units (0-8) */
} tgi3d_mesh_t;
typedef struct {
    unsigned char yaw, pitch, roll;     /* 256 a turn: about y, x, z (tgi3d_orient) */
    signed long x, y, z;                /* position, world units 16.8 */
    signed int m[9];                    /* rotation, 1.15, rows: camera = m . model */
} tgi3d_obj_t;
typedef struct {
    signed int cx, cy;                  /* the screen's point straight ahead */
    unsigned int focal;                 /* pixels a unit of x / z */
    signed char lx, ly, lz;             /* towards the light, length 127 */
    unsigned char shades;               /* TGI3D_FLAT's ramp: colours a face's colour on */
} tgi3d_view_t;

#define TGI3D_WIRE      0
#define TGI3D_HIDDEN    1
#define TGI3D_FLAT      2

#define TGI3D_NOFACE    255             /* tgi3d_edge_t.f2: the edge of one face */
#define TGI3D_NEAR      256L            /* z (16.8) a point must be beyond */
/* A unit vector's component (a float, -1 .. 1) as a normal's or the light's */
#define TGI3D_NORMAL(f) ((signed char)((f) * 127))

/* m from yaw, pitch and roll: m = Ry(yaw) . Rx(pitch) . Rz(roll) (roll
 * first, then pitch, then yaw; positive yaw turns +z towards +x) */
void tgi3d_orient(tgi3d_obj_t *o);

/* Draws the mesh: the edges drawn (WIRE, HIDDEN) or faces filled (FLAT).
 * scratch: mesh->nv * 2 signed ints; bbox: 4 signed ints, or NULL. The
 * TGI colour is kept (FLAT sets each face's, then puts it back). */
unsigned char tgi3d_draw(const tgi3d_mesh_t *mesh, const tgi3d_obj_t *o, const tgi3d_view_t *v,
                         unsigned char mode, signed int *scratch, signed int *bbox);

#endif

/* compose.h - one ARGB picture made of a base picture and the overlays drawn over it (docs/ARCHITECTURE.md "Overlays",
 * docs/COMPOSITING_PLAN.md section 5).
 *
 * Pure: no clock, no I/O, no state, no C library, no division, no floating point. The caller owns the output buffer (the core's
 * g_comp, allocated once at start).
 */
#ifndef CHS_COMPOSE_H
#define CHS_COMPOSE_H

#include "clusterhud.h"
#include "backend.h"

/* An overlay picture placed on the canvas: x, y are where its top left corner goes, in the area's coordinates. */
struct comp_src {
  const struct chs_picture *p;
  int16_t x, y;
};

/* Where a picture with the flags CHS_BMP_FROM_RIGHT / CHS_BMP_FROM_BOTTOM goes in the box ref: with FROM_RIGHT its x is the distance
 * from ref's right edge to the picture's right edge, with FROM_BOTTOM its y the distance from ref's bottom edge to its bottom edge;
 * without them x, y are kept. */
void comp_place(const struct chs_picture *p, struct chs_box ref, int16_t *x, int16_t *y);

/* The smallest box round the placed overlays, cut to clip; w = h = 0 when none of them reaches into clip. */
struct chs_box comp_bounds(const struct comp_src *ov, unsigned n, struct chs_box clip);

/* Makes the picture of the box canvas into out (canvas.w x canvas.h words, rows canvas.w apart): base (may be NULL: transparent black)
 * at its own x, y, then ov[0] .. ov[n - 1], each with its alpha (the "over" operator; ov[n - 1] lands on top), everything cut to the
 * canvas. Pixels nobody draws are 0 (transparent black). Returns 0, or -1 (out untouched) when the canvas is empty or larger than
 * max_pix. */
int comp_make(const struct chs_picture *base, const struct comp_src *ov, unsigned n, struct chs_box canvas, uint32_t *out,
              uint32_t max_pix);

#endif

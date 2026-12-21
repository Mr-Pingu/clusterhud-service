/* compose.c - the composite of a base picture and its overlays (compose.h).
 *
 * Ships to the unit: C99, no floating point, no division, no library calls (BUILD_RULES rules 2, 3 and 10). Pixels are the
 * words 0xAARRGGBB of chs_picture; the "over" operator per pixel, with a = the overlay pixel's alpha and da the pixel under it:
 *   a == 0     the pixel under it stays;
 *   a == 255   the overlay pixel replaces it;
 *   da == 0    the overlay pixel with its own alpha (nothing under it to mix with);
 *   else       each channel c = (s * a + d * (255 - a)) / 255 and alpha a + da * (255 - a) / 255, the division by 255 done as
 *              (v + 128 + ((v + 128) >> 8)) >> 8, exact for every v up to 255 * 255. The colour mix takes the pixel under it as
 *              opaque, which every base is on the units that draw pictures (video, the junction view, the map); a half-transparent
 *              pixel under a half-transparent overlay comes out slightly dark.
 */
#include "compose.h"

static uint32_t div255(uint32_t v)
{
  v += 128u;
  return (v + (v >> 8)) >> 8;
}

static uint32_t over(uint32_t s, uint32_t d)
{
  uint32_t a = s >> 24, da = d >> 24, na, r, g, b, o;
  if (a == 0) return d;
  if (a == 255u || da == 0) return s;
  na = 255u - a;
  r = div255(((s >> 16) & 0xFFu) * a + ((d >> 16) & 0xFFu) * na);
  g = div255(((s >> 8) & 0xFFu) * a + ((d >> 8) & 0xFFu) * na);
  b = div255((s & 0xFFu) * a + (d & 0xFFu) * na);
  o = a + div255(da * na);
  return (o << 24) | (r << 16) | (g << 8) | b;
}

void comp_place(const struct chs_picture *p, struct chs_box ref, int16_t *x, int16_t *y)
{
  int32_t px = p->x, py = p->y;
  if (p->flags & CHS_BMP_FROM_RIGHT) px = (int32_t)ref.x + (int32_t)ref.w - px - (int32_t)p->w;
  if (p->flags & CHS_BMP_FROM_BOTTOM) py = (int32_t)ref.y + (int32_t)ref.h - py - (int32_t)p->h;
  if (px < -32768) px = -32768;
  if (px > 32767) px = 32767;
  if (py < -32768) py = -32768;
  if (py > 32767) py = 32767;
  *x = (int16_t)px;
  *y = (int16_t)py;
}

/* the overlap of [x0, x0 + w0) and [x1, x1 + w1) as start and length; length 0 when none */
static void cut(int32_t x0, int32_t w0, int32_t x1, int32_t w1, int32_t *s, int32_t *n)
{
  int32_t a = x0 > x1 ? x0 : x1, b = (x0 + w0) < (x1 + w1) ? (x0 + w0) : (x1 + w1);
  *s = a;
  *n = b > a ? b - a : 0;
}

struct chs_box comp_bounds(const struct comp_src *ov, unsigned n, struct chs_box clip)
{
  struct chs_box r;
  int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0, sx, nx, sy, ny;
  unsigned i, any = 0;
  r.x = r.y = 0;
  r.w = r.h = 0;
  for (i = 0; i < n; i++) {
    if (!ov[i].p) continue;
    cut(ov[i].x, ov[i].p->w, clip.x, clip.w, &sx, &nx);
    cut(ov[i].y, ov[i].p->h, clip.y, clip.h, &sy, &ny);
    if (!nx || !ny) continue;
    if (!any || sx < x0) x0 = sx;
    if (!any || sy < y0) y0 = sy;
    if (!any || sx + nx > x1) x1 = sx + nx;
    if (!any || sy + ny > y1) y1 = sy + ny;
    any = 1;
  }
  if (any) {
    r.x = (int16_t)x0;
    r.y = (int16_t)y0;
    r.w = (uint16_t)(x1 - x0);
    r.h = (uint16_t)(y1 - y0);
  }
  return r;
}

/* the picture p placed at (px, py) onto out, either copied (blend 0) or blended */
static void put(const struct chs_picture *p, int32_t px, int32_t py, struct chs_box cv, uint32_t *out, int blend)
{
  int32_t sx, nx, sy, ny, row, k;
  const uint8_t *base;
  if (!p || !p->argb) return;
  cut(px, p->w, cv.x, cv.w, &sx, &nx);
  cut(py, p->h, cv.y, cv.h, &sy, &ny);
  if (!nx || !ny) return;
  base = (const uint8_t *)p->argb;
  for (row = 0; row < ny; row++) {
    const uint32_t *s = (const uint32_t *)(const void *)(base + (uint32_t)(sy + row - py) * p->stride) + (sx - px);
    uint32_t *d = out + (uint32_t)(sy + row - cv.y) * cv.w + (uint32_t)(sx - cv.x);
    if (blend)
      for (k = 0; k < nx; k++) d[k] = over(s[k], d[k]);
    else
      for (k = 0; k < nx; k++) d[k] = s[k];
  }
}

int comp_make(const struct chs_picture *base, const struct comp_src *ov, unsigned n, struct chs_box canvas, uint32_t *out,
              uint32_t max_pix)
{
  uint32_t pix = (uint32_t)canvas.w * canvas.h, k;
  unsigned i;
  if (!out || !pix || pix > max_pix) return -1;
  for (k = 0; k < pix; k++) out[k] = 0;
  if (base) put(base, base->x, base->y, canvas, out, 0);
  for (i = 0; i < n; i++) put(ov[i].p, ov[i].x, ov[i].y, canvas, out, 1);
  return 0;
}

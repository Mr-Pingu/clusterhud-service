/* test_compose.c - src/svc/compose.c: the blend against plain division for every alpha and channel pair, placement from the right and
 * bottom edges, the overlays' bounding box, and comp_make's copying, clipping, order, strides and refusals. Pictures are made up here. */
#include <stdio.h>
#include <string.h>
#include "compose.h"

static int g_checks, g_fail;
#define CHECK(x) do { g_checks++; if (!(x)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); g_checks++; \
    if (a_ != b_) { g_fail++; printf("FAIL %s:%d: %s == %lld (0x%llx), want %lld (0x%llx)\n", __FILE__, __LINE__, #a, a_, a_, b_, b_); } } while (0)

static struct chs_picture pic(int x, int y, int w, int h, const uint32_t *px, uint32_t stride_words)
{
  struct chs_picture p;
  memset(&p, 0, sizeof p);
  p.x = (int16_t)x;
  p.y = (int16_t)y;
  p.w = (uint16_t)w;
  p.h = (uint16_t)h;
  p.stride = stride_words * 4u;
  p.argb = px;
  return p;
}

static struct chs_box box(int x, int y, int w, int h)
{
  struct chs_box b;
  b.x = (int16_t)x;
  b.y = (int16_t)y;
  b.w = (uint16_t)w;
  b.h = (uint16_t)h;
  return b;
}

/* one pixel s over one pixel d through comp_make */
static uint32_t blend1(uint32_t s, uint32_t d)
{
  struct chs_picture b = pic(0, 0, 1, 1, &d, 1), o = pic(0, 0, 1, 1, &s, 1);
  struct comp_src src = { &o, 0, 0 };
  uint32_t out = 0xDEADBEEFu;
  comp_make(&b, &src, 1, box(0, 0, 1, 1), &out, 1);
  return out;
}

static void t_blend_exhaustive(void)
{
  unsigned a, s, d, bad = 0;
  /* opaque pixel under it: every alpha, every pair of channel values, one channel at a time in each position */
  for (a = 1; a < 255; a++)
    for (s = 0; s < 256; s++)
      for (d = 0; d < 256; d++) {
        uint32_t want = (s * a + d * (255u - a) + 127u) / 255u; /* round half up, as (v + 128 + ((v + 128) >> 8)) >> 8 does */
        uint32_t got = blend1((a << 24) | (s << 16) | (s << 8) | s, 0xFF000000u | (d << 16) | (d << 8) | d);
        if (got != (0xFF000000u | (want << 16) | (want << 8) | want)) {
          if (!bad) printf("blend a=%u s=%u d=%u: 0x%08x, want channel %u\n", a, s, d, (unsigned)got, (unsigned)want);
          bad++;
        }
      }
  CHECK_EQ(bad, 0);
  /* the alpha that comes out over a half-transparent pixel */
  bad = 0;
  for (a = 1; a < 255; a++)
    for (d = 1; d < 256; d++) {
      uint32_t got = blend1(a << 24, d << 24) >> 24, want = a + (d * (255u - a) + 127u) / 255u;
      if (got != want) bad++;
    }
  CHECK_EQ(bad, 0);
  CHECK_EQ(blend1(0x00FFFFFFu, 0xFF102030u), 0xFF102030u);  /* alpha 0: what is under it */
  CHECK_EQ(blend1(0xFFABCDEFu, 0xFF102030u), 0xFFABCDEFu);  /* opaque: replaces */
  CHECK_EQ(blend1(0x80ABCDEFu, 0x00000000u), 0x80ABCDEFu);  /* nothing under it: kept with its alpha */
  CHECK_EQ(blend1(0x80ABCDEFu, 0x00123456u), 0x80ABCDEFu);  /* alpha 0 under it counts as nothing, whatever its colour */
  CHECK_EQ(blend1(0x00000000u, 0x00000000u), 0x00000000u);  /* transparency of the base reaches the unit */
}

static void t_place(void)
{
  uint32_t px[4] = { 0 };
  struct chs_picture p = pic(5, 7, 20, 10, px, 20);
  int16_t x, y;
  comp_place(&p, box(-158, 0, 410, 119), &x, &y);
  CHECK(x == 5 && y == 7); /* no flags: kept */
  p.flags = CHS_BMP_FROM_RIGHT;
  comp_place(&p, box(-158, 0, 410, 119), &x, &y);
  CHECK_EQ(x, -158 + 410 - 5 - 20);
  CHECK_EQ(y, 7);
  comp_place(&p, box(0, 0, 250, 116), &x, &y); /* the same corner on the nominal map */
  CHECK_EQ(x, 250 - 5 - 20);
  p.flags = CHS_BMP_FROM_RIGHT | CHS_BMP_FROM_BOTTOM | CHS_BMP_EXTENDED;
  comp_place(&p, box(0, 0, 250, 116), &x, &y);
  CHECK(x == 225 && y == 116 - 7 - 10);
  p.x = -32000; /* far off: held to 16 bits, never wrapped */
  comp_place(&p, box(30000, 0, 30000, 10), &x, &y);
  CHECK_EQ(x, 32767);
}

static void t_bounds(void)
{
  uint32_t px[1] = { 0 };
  struct chs_picture a = pic(0, 0, 10, 10, px, 10), b = pic(0, 0, 4, 4, px, 4);
  struct comp_src s[3] = { { &a, 5, 5 }, { &b, 30, 2 }, { 0, 0, 0 } };
  struct chs_box r = comp_bounds(s, 3, box(0, 0, 100, 100));
  CHECK(r.x == 2 + 3 && r.y == 2 && r.w == 34 - 5 && r.h == 15 - 2);
  r = comp_bounds(s, 2, box(8, 0, 24, 100)); /* cut to the clip */
  CHECK(r.x == 8 && r.y == 2 && r.w == 24 && r.h == 13);
  r = comp_bounds(s, 2, box(200, 200, 10, 10)); /* none inside */
  CHECK(r.w == 0 && r.h == 0);
  r = comp_bounds(s, 0, box(0, 0, 100, 100));
  CHECK(r.w == 0 && r.h == 0);
  s[0].x = -6; /* negative places */
  r = comp_bounds(s, 1, box(-10, -10, 100, 100));
  CHECK(r.x == -6 && r.w == 10);
}

static void t_make(void)
{
  static uint32_t base[6 * 4], ov1[3 * 2], ov2[2 * 2], out[64];
  struct chs_picture b, o1, o2;
  struct comp_src s[2];
  unsigned i;
  for (i = 0; i < 24; i++) base[i] = 0xFF000000u | i;           /* 6 x 4, opaque, value = index */
  for (i = 0; i < 6; i++) ov1[i] = 0xFF110000u | i;             /* 3 x 2, opaque */
  ov1[4] = 0x00000000u;                                         /* one hole: the base shows through */
  for (i = 0; i < 4; i++) ov2[i] = 0xFF220000u | i;             /* 2 x 2, opaque */
  b = pic(10, 20, 6, 4, base, 6);
  o1 = pic(0, 0, 3, 2, ov1, 3);
  o2 = pic(0, 0, 2, 2, ov2, 2);
  /* canvas = the base's box: the base copied whole, the first overlay at (11, 21) */
  s[0].p = &o1; s[0].x = 11; s[0].y = 21;
  memset(out, 0xEE, sizeof out);
  CHECK_EQ(comp_make(&b, s, 1, box(10, 20, 6, 4), out, 64), 0);
  CHECK_EQ(out[0], 0xFF000000u);
  CHECK_EQ(out[6 + 1], 0xFF110000u);       /* row 1, col 1 = overlay (0, 0) */
  CHECK_EQ(out[6 + 3], 0xFF110002u);
  CHECK_EQ(out[12 + 2], 0xFF000000u | 14u); /* the hole at overlay (1, 1): the base's pixel 14 */
  CHECK_EQ(out[12 + 4], 0xFF000000u | 16u); /* right of the overlay: base */
  CHECK_EQ(out[23], 0xFF000000u | 23u);
  /* order: the second overlay on top where they meet */
  s[1].p = &o2; s[1].x = 13; s[1].y = 21;
  CHECK_EQ(comp_make(&b, s, 2, box(10, 20, 6, 4), out, 64), 0);
  CHECK_EQ(out[6 + 3], 0xFF220000u);
  CHECK_EQ(out[6 + 2], 0xFF110001u);
  s[0].p = &o2; s[0].x = 13; s[0].y = 21; s[1].p = &o1; s[1].x = 11; s[1].y = 21;
  CHECK_EQ(comp_make(&b, s, 2, box(10, 20, 6, 4), out, 64), 0);
  CHECK_EQ(out[6 + 3], 0xFF110002u);
  /* overlays cut at the canvas' edges, on every side */
  s[0].p = &o1; s[0].x = 8; s[0].y = 19; /* top left: only overlay (2, 1) reaches in */
  s[1].p = &o2; s[1].x = 15; s[1].y = 23; /* bottom right: only overlay (0, 0) */
  CHECK_EQ(comp_make(&b, s, 2, box(10, 20, 6, 4), out, 64), 0);
  CHECK_EQ(out[0], 0xFF110005u);
  CHECK_EQ(out[1], 0xFF000001u);
  CHECK_EQ(out[23], 0xFF220000u);
  CHECK_EQ(out[22], 0xFF000016u);
  /* no base: transparent black, the overlays alone in their bounding box */
  s[0].p = &o1; s[0].x = 100; s[0].y = 50;
  memset(out, 0xEE, sizeof out);
  CHECK_EQ(comp_make(0, s, 1, box(100, 50, 3, 2), out, 64), 0);
  CHECK_EQ(out[0], 0xFF110000u);
  CHECK_EQ(out[4], 0u);
  /* a canvas larger than the base: the rest transparent black */
  CHECK_EQ(comp_make(&b, 0, 0, box(9, 20, 8, 4), out, 64), 0);
  CHECK_EQ(out[0], 0u);
  CHECK_EQ(out[1], 0xFF000000u);
  CHECK_EQ(out[7], 0u);
  /* a base cut by a canvas that starts inside it */
  CHECK_EQ(comp_make(&b, 0, 0, box(12, 21, 2, 2), out, 64), 0);
  CHECK(out[0] == (0xFF000000u | 8u) && out[1] == (0xFF000000u | 9u) && out[2] == (0xFF000000u | 14u));
  /* refusals: empty canvas, larger than the buffer, no buffer */
  out[0] = 0x12345678u;
  CHECK_EQ(comp_make(&b, 0, 0, box(0, 0, 0, 4), out, 64), -1);
  CHECK_EQ(comp_make(&b, 0, 0, box(0, 0, 9, 8), out, 64), -1);
  CHECK_EQ(comp_make(&b, 0, 0, box(0, 0, 1, 1), 0, 64), -1);
  CHECK_EQ(out[0], 0x12345678u);
}

static void t_stride(void)
{
  static uint32_t padded[4 * 8], out[16];
  struct chs_picture b;
  unsigned r, c;
  for (r = 0; r < 4; r++)
    for (c = 0; c < 8; c++) padded[r * 8 + c] = c < 3 ? (0xFF000000u | (r << 4) | c) : 0xBADBADu; /* 3 wide, 8 words a row */
  b = pic(0, 0, 3, 4, padded, 8);
  CHECK_EQ(comp_make(&b, 0, 0, box(0, 0, 3, 4), out, 16), 0);
  CHECK_EQ(out[3 * 3 + 2], 0xFF000032u);
  for (r = 0; r < 12; r++) CHECK(out[r] != 0xBADBADu);
}

int main(void)
{
  t_blend_exhaustive();
  t_place();
  t_bounds();
  t_make();
  t_stride();
  printf("compose: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}

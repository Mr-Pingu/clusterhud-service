/* overlay.c - rule 10 (docs/ARCHITECTURE.md, "Priority rule"): which overlays are drawn, over what, in which order.
 *
 * A pure function of (claims, flags, env, the arbiter's result): no clock, no I/O, no state. Ships to the unit: C99, no floating
 * point, no division, no allocation, no libc at all (names are compared by hand), like arbiter.c.
 *
 * Per display, for each overlay claim, the first reason that applies hides it:
 *   standalone, off_<display>, off_<app>         USER       (the user's switches)
 *   factory output                               FACTORY
 *   no picture stored                            NONE       (nothing to draw yet)
 *   the surface has a base (an owner in one of its areas):
 *     the base is no picture                     NOT_PICTURE (a drawing or guidance, or video into a real sink)
 *     claimed with CHS_CLAIM_NO_OVERLAY          BASE_REFUSES
 *     its app in overlay_off_<app>               USER
 *     lifted above the overlay's level           URGENT
 *     overlay_near_off and its session near      USER
 *   the surface has no base:
 *     an area of it is covered by another
 *     picture (why COVERED)                      NO_BASE    (something else lies over that place)
 *     not CHS_CLAIM_ALONE, or pictures are not
 *     usable in its own area now                 NO_BASE
 * What is left is stacked per surface (top first: level, user order, z, most recent, lower session id, lower area) and the first
 * OVL_MAX are drawn; the others are hidden with TOO_MANY.
 *
 * Readings where the rule text leaves a choice:
 *  - Levels as in the arbiter: CRITICAL 3, HIGH 2, normal 1, urgent_off_<app> makes an app normal, values above CRITICAL are normal.
 *    Near-turn guidance does not lift a base (rule 6 is about GUIDANCE); only overlay_near_off looks at it.
 *  - An overlay at the base's level stays ("lifted above the overlay's own level" is strict).
 *  - The surface's base is the owner of the lowest of its areas that has one (the arbiter leaves at most one, the areas exclude each
 *    other). A base of the overlay's own session is a base like any other.
 *  - Alone, the composite goes to the area the top overlay claimed, so the place is the top app's choice.
 */
#include "overlay.h"
#include "clusterhud.h"

#define NAME_LEN 16
#define KB CHS_KIND_BITMAP
#define KV CHS_KIND_VIDEO

enum { LV_NORMAL = 1, LV_HIGH = 2, LV_CRITICAL = 3 };

static int name_eq(const char *x, const char *y)
{
  unsigned i;
  for (i = 0; i < NAME_LEN; i++) {
    if (x[i] != y[i]) return 0;
    if (!x[i]) return 1;
  }
  return 1;
}

static int in_set(const char (*l)[NAME_LEN], const char *app)
{
  unsigned i;
  for (i = 0; i < ARB_ORDER_MAX; i++)
    if (l[i][0] && name_eq(l[i], app)) return 1;
  return 0;
}

static unsigned order_pos(const char (*l)[NAME_LEN], const char *app)
{
  unsigned i;
  for (i = 0; i < ARB_ORDER_MAX && l[i][0]; i++)
    if (name_eq(l[i], app)) return i;
  return ARB_ORDER_MAX;
}

static uint8_t level_of(const struct arb_env *e, const struct arb_claim *c)
{
  if (c->urgent == CHS_URGENT_NORMAL || c->urgent > CHS_URGENT_CRITICAL || in_set(e->urgent_off, c->app)) return LV_NORMAL;
  return c->urgent == CHS_URGENT_CRITICAL ? LV_CRITICAL : LV_HIGH;
}

static int excludes(const struct arb_display *dp, unsigned a, unsigned b)
{
  return a != b && (((dp->shares[a] >> b) & 1u) || ((dp->shares[b] >> a) & 1u));
}

/* The surface of area a: a and every area that excludes it, closed over (three areas: at most two rounds add anything). */
static uint8_t surface_of(const struct arb_display *dp, unsigned a)
{
  uint8_t m = (uint8_t)(1u << a), was;
  unsigned x, y;
  do {
    was = m;
    for (x = 0; x < CHS_AREAS; x++)
      if ((m >> x) & 1u)
        for (y = 0; y < CHS_AREAS; y++)
          if (excludes(dp, x, y)) m |= (uint8_t)(1u << y);
  } while (m != was);
  return m;
}

static unsigned lowest(uint8_t m)
{
  unsigned a;
  for (a = 0; a < CHS_AREAS; a++)
    if ((m >> a) & 1u) return a;
  return 0;
}

/* The ordinary claim behind an owner: index, or -1. */
static int claim_of(const struct arb_claim *cl, unsigned n, uint32_t session, unsigned d, unsigned a)
{
  unsigned i;
  for (i = 0; i < n; i++)
    if (!cl[i].overlay && cl[i].session == session && cl[i].display == d && cl[i].area == a) return (int)i;
  return -1;
}

static int session_near(const struct arb_claim *cl, unsigned n, uint32_t session, unsigned d)
{
  unsigned i;
  for (i = 0; i < n; i++)
    if (!cl[i].overlay && cl[i].session == session && cl[i].display == d && cl[i].area == CHS_AREA_GUIDANCE && cl[i].near) return 1;
  return 0;
}

/* >0 when overlay x is drawn above overlay y (the stack's total order; claims are unique per session, display and area). */
static int above(const struct arb_env *e, const struct ovl_env *o, const struct ovl_flags *fl, const struct arb_claim *cl,
                 unsigned xi, unsigned yi)
{
  const struct arb_claim *x = &cl[xi], *y = &cl[yi];
  uint8_t lx = level_of(e, x), ly = level_of(e, y), zx = fl ? fl[xi].z : 0, zy = fl ? fl[yi].z : 0;
  unsigned px = order_pos(o->order[x->display], x->app), py = order_pos(o->order[y->display], y->app);
  int32_t dt;
  if (lx != ly) return lx > ly ? 1 : -1;
  if (px != py) return px < py ? 1 : -1;
  if (zx != zy) return zx > zy ? 1 : -1;
  dt = (int32_t)(x->active_since - y->active_since);
  if (dt) return dt > 0 ? 1 : -1;
  if (x->session != y->session) return x->session < y->session ? 1 : -1;
  if (x->area != y->area) return x->area < y->area ? 1 : -1;
  return 0;
}

static void hide(struct ovl_state *s, uint8_t why)
{
  s->shown = CHS_OVL_HIDDEN;
  s->why = why;
}

void ovl_decide(const struct arb_claim *claims, const struct ovl_flags *flags, unsigned n, const struct arb_env *aenv,
                const struct ovl_env *oenv, const struct arb_result *res, struct ovl_result *out)
{
  uint8_t cand[ARB_MAX_CLAIMS];  /* 1: may be drawn, waiting for the stack */
  uint8_t surf[ARB_MAX_CLAIMS];  /* the claim's surface (bit set) */
  uint8_t top[ARB_MAX_CLAIMS];   /* one surface's candidates, top first */
  unsigned i, j, k, d, a, nt;
  uint8_t *p = (uint8_t *)out;
  for (i = 0; i < sizeof *out; i++) p[i] = 0;
  if (!claims) n = 0;
  if (n > ARB_MAX_CLAIMS) n = ARB_MAX_CLAIMS;
  for (i = 0; i < ARB_MAX_CLAIMS; i++) out->claim[i].base_area = 0xFF;
  for (d = 0; d < CHS_DISPLAYS; d++)
    for (a = 0; a < CHS_AREAS; a++) out->group[d][a].base_area = 0xFF;

  for (i = 0; i < n; i++) {
    const struct arb_claim *c = &claims[i];
    const struct arb_display *dp;
    struct ovl_state *s = &out->claim[i];
    uint8_t m;
    unsigned b, base_a = CHS_AREAS;
    cand[i] = 0;
    surf[i] = 0;
    if (!c->overlay || c->display >= CHS_DISPLAYS || c->area >= CHS_AREAS) continue;
    d = c->display;
    dp = &aenv->display[d];
    m = surface_of(dp, c->area);
    surf[i] = m;
    if (aenv->standalone || dp->off || in_set(aenv->off_app, c->app)) { hide(s, CHS_OVL_WHY_USER); continue; }
    if (dp->factory) { hide(s, CHS_OVL_WHY_FACTORY); continue; }
    if (!(c->kinds & c->fresh & KB)) { hide(s, CHS_OVL_WHY_NONE); continue; }
    for (b = 0; b < CHS_AREAS && base_a == CHS_AREAS; b++)
      if (((m >> b) & 1u) && res->owner[d][b].session) base_a = b;
    if (base_a < CHS_AREAS) {
      const struct arb_owner *o = &res->owner[d][base_a];
      int bi = claim_of(claims, n, o->session, d, base_a);
      int picture = (o->kinds & KB) || ((o->kinds & KV) && !oenv->video_sink[d][base_a]);
      s->base = o->session;
      s->base_area = (uint8_t)base_a;
      if (!picture) hide(s, CHS_OVL_WHY_NOT_PICTURE);
      else if (bi >= 0 && flags && flags[bi].no_overlay) hide(s, CHS_OVL_WHY_BASE_REFUSES);
      else if (bi >= 0 && in_set(oenv->base_off, claims[bi].app)) hide(s, CHS_OVL_WHY_USER);
      else if (bi >= 0 && level_of(aenv, &claims[bi]) > level_of(aenv, c)) hide(s, CHS_OVL_WHY_URGENT);
      else if (oenv->near_off && session_near(claims, n, o->session, d)) hide(s, CHS_OVL_WHY_USER);
      else {
        s->shown = CHS_OVL_SHOWN_OVER;
        cand[i] = 1;
      }
    } else {
      int covered = 0;
      for (b = 0; b < CHS_AREAS; b++)
        if (((m >> b) & 1u) && res->owner[d][b].why == ARB_WHY_COVERED) covered = 1;
      if (!covered && flags && flags[i].alone && (dp->usable[c->area] & KB)) {
        s->shown = CHS_OVL_SHOWN_ALONE;
        cand[i] = 1;
      } else
        hide(s, CHS_OVL_WHY_NO_BASE);
    }
  }

  /* the stack of each surface */
  for (d = 0; d < CHS_DISPLAYS; d++)
    for (a = 0; a < CHS_AREAS; a++) {
      struct ovl_group *g = &out->group[d][a];
      uint8_t m = surface_of(&aenv->display[d], a);
      unsigned show;
      if (lowest(m) != a) continue;
      g->areas = m;
      nt = 0;
      for (i = 0; i < n; i++) { /* insertion, top first */
        if (!cand[i] || claims[i].display != d || surf[i] != m) continue;
        for (j = nt; j > 0 && above(aenv, oenv, flags, claims, i, top[j - 1]) > 0; j--) top[j] = top[j - 1];
        top[j] = (uint8_t)i;
        nt++;
      }
      if (!nt) continue;
      show = nt < OVL_MAX ? nt : OVL_MAX;
      for (k = show; k < nt; k++) { /* beyond the limit: hidden, the base stays named */
        out->claim[top[k]].shown = CHS_OVL_HIDDEN;
        out->claim[top[k]].why = CHS_OVL_WHY_TOO_MANY;
      }
      g->n = (uint8_t)show;
      for (k = 0; k < show; k++) {
        struct ovl_item *it = &g->item[show - 1 - k];
        it->session = claims[top[k]].session;
        it->area = claims[top[k]].area;
        it->claim = top[k];
        out->claim[top[k]].rank = (uint8_t)k;
      }
      if (out->claim[top[0]].shown == CHS_OVL_SHOWN_OVER) {
        g->base_area = out->claim[top[0]].base_area;
        g->base = out->claim[top[0]].base;
        g->show_area = g->base_area;
      } else
        g->show_area = claims[top[0]].area;
    }
}

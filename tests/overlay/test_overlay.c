/* test_overlay.c - rule 10 (src/svc/overlay.c, docs/ARCHITECTURE.md "Priority rule"): every reason an overlay is hidden, the base and
 * where the composite goes, the stack order and its limit, and properties over generated claims (each overlay in one stack at most,
 * the result does not depend on the order of the claims). The arbiter's result is built by hand: these tests do not run arb_decide.
 */
#include <stdio.h>
#include <string.h>
#include "overlay.h"
#include "clusterhud.h"

static int g_checks, g_fail;
#define CHECK(x) do { g_checks++; if (!(x)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); g_checks++; \
    if (a_ != b_) { g_fail++; printf("FAIL %s:%d: %s == %lld, want %lld\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)

enum { CL = CHS_DISPLAY_CLUSTER, HU = CHS_DISPLAY_HUD, G = CHS_AREA_GUIDANCE, S = CHS_AREA_SIDE, M = CHS_AREA_MAP };
#define KB CHS_KIND_BITMAP
#define KD CHS_KIND_DRAWING
#define KV CHS_KIND_VIDEO
#define KG CHS_KIND_GUIDANCE

static struct arb_claim g_cl[ARB_MAX_CLAIMS];
static struct ovl_flags g_fl[ARB_MAX_CLAIMS];
static unsigned g_n;
static struct arb_env g_aenv;
static struct ovl_env g_oenv;
static struct arb_result g_res;
static struct ovl_result g_out;

static void reset(void)
{
  unsigned d, a;
  memset(g_cl, 0, sizeof g_cl);
  memset(g_fl, 0, sizeof g_fl);
  g_n = 0;
  memset(&g_aenv, 0, sizeof g_aenv);
  memset(&g_oenv, 0, sizeof g_oenv);
  memset(&g_res, 0, sizeof g_res);
  for (d = 0; d < CHS_DISPLAYS; d++)
    for (a = 0; a < CHS_AREAS; a++) {
      g_aenv.display[d].usable[a] = KB | KD | KV | KG;
      g_res.owner[d][a].level = 255;
    }
}

/* the MINI F5x HUD: SIDE and MAP share the junction-view surface, an extended MAP picture covers GUIDANCE */
static void f5x(void)
{
  g_aenv.display[HU].shares[S] = 1u << M;
  g_aenv.display[HU].shares[M] = 1u << S;
  g_aenv.display[HU].extended_covers[M] = 1u << G;
}

static unsigned claim(uint32_t s, const char *app, int d, int a, uint8_t kinds, uint8_t fresh, int overlay, uint32_t since)
{
  unsigned i = g_n++;
  g_cl[i].session = s;
  snprintf(g_cl[i].app, sizeof g_cl[i].app, "%s", app);
  g_cl[i].display = (uint8_t)d;
  g_cl[i].area = (uint8_t)a;
  g_cl[i].kinds = kinds;
  g_cl[i].fresh = fresh;
  g_cl[i].overlay = (uint8_t)overlay;
  g_cl[i].active_since = since;
  return i;
}

static unsigned ovl(uint32_t s, const char *app, int d, int a, uint32_t since) { return claim(s, app, d, a, KB, KB, 1, since); }

static void own(int d, int a, uint32_t s, uint8_t kinds)
{
  g_res.owner[d][a].session = s;
  g_res.owner[d][a].kinds = kinds;
  g_res.owner[d][a].level = 1;
  g_res.owner[d][a].why = ARB_WHY_RECENT;
}

static void run(void) { ovl_decide(g_cl, g_fl, g_n, &g_aenv, &g_oenv, &g_res, &g_out); }

static const struct ovl_state *st(unsigned i) { return &g_out.claim[i]; }

static void t_pet_over_map(void)
{
  unsigned m, p;
  const struct ovl_group *g;
  reset();
  f5x();
  m = claim(1, "carplay", HU, M, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KB);
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NONE);
  CHECK_EQ(st(p)->base, 1);
  CHECK_EQ(st(p)->base_area, M);
  CHECK_EQ(st(p)->rank, 0);
  CHECK_EQ(st(m)->shown, CHS_OVL_HIDDEN); /* not an overlay: untouched */
  CHECK_EQ(st(m)->base_area, 0xFF);
  g = &g_out.group[HU][S]; /* kept at the lowest area of the surface SIDE + MAP */
  CHECK_EQ(g->areas, (1u << S) | (1u << M));
  CHECK_EQ(g->n, 1);
  CHECK_EQ(g->base, 1);
  CHECK_EQ(g->base_area, M);
  CHECK_EQ(g->show_area, M);
  CHECK_EQ(g->item[0].session, 2);
  CHECK_EQ(g->item[0].area, M);
  CHECK_EQ(g->item[0].claim, p);
  CHECK_EQ(g_out.group[HU][M].areas, 0);
  CHECK_EQ(g_out.group[HU][M].n, 0);
  CHECK_EQ(g_out.group[HU][G].areas, 1u << G); /* a surface of its own, nothing on it */
  CHECK_EQ(g_out.group[HU][G].n, 0);
  CHECK_EQ(g_out.group[HU][G].base_area, 0xFF);
}

static void t_pet_over_junction_view(void)
{
  unsigned p;
  reset();
  f5x();
  claim(3, "rgchs", HU, S, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50); /* claimed MAP; the junction view in SIDE holds the shared surface */
  own(HU, S, 3, KB);
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  CHECK_EQ(st(p)->base, 3);
  CHECK_EQ(st(p)->base_area, S);
  CHECK_EQ(g_out.group[HU][S].show_area, S);
  CHECK_EQ(g_out.group[HU][S].n, 1);
  /* without the shared surface the junction view is no base for a MAP overlay */
  g_aenv.display[HU].shares[S] = g_aenv.display[HU].shares[M] = 0;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NO_BASE);
  CHECK_EQ(st(p)->base_area, 0xFF);
  CHECK_EQ(g_out.group[HU][S].n, 0);
  CHECK_EQ(g_out.group[HU][M].areas, 1u << M);
}

static void t_shares_one_way(void)
{
  unsigned p;
  reset();
  g_aenv.display[HU].shares[S] = 1u << M; /* written on one side only: taken as symmetric */
  claim(3, "rgchs", HU, S, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, S, 3, KB);
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  CHECK_EQ(st(p)->base_area, S);
}

static void t_base_kinds(void)
{
  unsigned p;
  reset();
  claim(1, "nav", HU, M, KD, KD, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KD);
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NOT_PICTURE);
  CHECK_EQ(st(p)->base, 1); /* the base is named while hidden */
  CHECK_EQ(st(p)->base_area, M);
  /* video the service decodes to pictures is a picture base; video into a real sink is not */
  g_cl[0].kinds = g_cl[0].fresh = KV;
  g_res.owner[HU][M].kinds = KV;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  g_oenv.video_sink[HU][M] = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NOT_PICTURE);
  /* a picture and a drawing shown together: a picture base */
  g_cl[0].kinds = g_cl[0].fresh = KB | KD;
  g_res.owner[HU][M].kinds = KB | KD;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
}

static void t_base_refuses(void)
{
  unsigned b, p;
  reset();
  b = claim(1, "carplay", HU, M, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KB);
  g_fl[b].no_overlay = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_BASE_REFUSES);
  g_fl[b].no_overlay = 0;
  g_fl[p].no_overlay = 1; /* on the overlay's own entry it means nothing */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  /* overlay_off_<app> of the base */
  snprintf(g_oenv.base_off[3], 16, "carplay");
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_USER);
  snprintf(g_oenv.base_off[3], 16, "badge"); /* names the base app, not the overlay */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
}

static void t_urgency(void)
{
  unsigned b, p;
  reset();
  b = claim(1, "carplay", HU, M, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KB);
  g_cl[b].urgent = CHS_URGENT_HIGH;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_URGENT);
  g_cl[p].urgent = CHS_URGENT_HIGH; /* the same level: stays */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  g_cl[b].urgent = CHS_URGENT_CRITICAL;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_URGENT);
  snprintf(g_aenv.urgent_off[0], 16, "carplay"); /* urgent_off_<app>: the base counts as normal */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  g_cl[b].urgent = 7; /* not a level: normal */
  g_cl[p].urgent = CHS_URGENT_NORMAL;
  g_aenv.urgent_off[0][0] = 0;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
}

static void t_near(void)
{
  unsigned gi, p;
  reset();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  gi = claim(1, "carplay", HU, G, KG, KG, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KB);
  own(HU, G, 1, KG);
  g_cl[gi].near = 1;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER); /* a near turn alone changes nothing */
  g_oenv.near_off = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_USER);
  g_cl[gi].display = CL; /* the near turn on the other display does not count */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  g_cl[gi].display = HU;
  g_cl[gi].session = 9; /* another session's near turn does not count */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
}

static void t_alone(void)
{
  unsigned p;
  reset();
  f5x();
  p = ovl(2, "badge", HU, M, 50);
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NO_BASE);
  g_fl[p].alone = 1;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_ALONE);
  CHECK_EQ(st(p)->base, 0);
  CHECK_EQ(st(p)->base_area, 0xFF);
  CHECK_EQ(g_out.group[HU][S].n, 1);
  CHECK_EQ(g_out.group[HU][S].base, 0);
  CHECK_EQ(g_out.group[HU][S].base_area, 0xFF);
  CHECK_EQ(g_out.group[HU][S].show_area, M); /* the area the top overlay claimed */
  /* pictures not usable in its area now */
  g_aenv.display[HU].usable[M] = KD;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NO_BASE);
  g_aenv.display[HU].usable[M] = KB;
  /* an area of the surface is covered by another app's extended picture: something lies over that place */
  g_res.owner[HU][S].why = ARB_WHY_COVERED;
  g_res.owner[HU][S].by = 7;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NO_BASE);
  g_res.owner[HU][S].why = ARB_WHY_OFF; /* empty for another reason: alone is fine */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_ALONE);
}

static void t_user_and_factory(void)
{
  unsigned p;
  reset();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  p = ovl(2, "badge", HU, M, 50);
  own(HU, M, 1, KB);
  g_aenv.standalone = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_USER);
  CHECK_EQ(st(p)->base_area, 0xFF); /* decided before the base is looked for */
  g_aenv.standalone = 0;
  g_aenv.display[HU].off = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_USER);
  g_aenv.display[HU].off = 0;
  snprintf(g_aenv.off_app[7], 16, "badge");
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_USER);
  g_aenv.off_app[7][0] = 0;
  g_aenv.display[HU].factory = 1;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_FACTORY);
  g_aenv.display[HU].factory = 0;
  g_aenv.display[CL].factory = 1; /* the other display's factory output changes nothing here */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  /* no picture yet: nothing to draw, no reason to tell */
  g_cl[p].fresh = 0;
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NONE);
  CHECK_EQ(g_out.group[HU][M].n, 0);
}

static void t_stack(void)
{
  unsigned a, b, c, d, e;
  const struct ovl_group *g;
  reset();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  own(HU, M, 1, KB);
  a = ovl(10, "a", HU, M, 100); /* newest of the plain ones */
  b = ovl(11, "b", HU, M, 50);
  c = ovl(12, "c", HU, M, 50);  /* as b, higher session id: under b */
  d = ovl(13, "d", HU, M, 10);
  run();
  g = &g_out.group[HU][M];
  CHECK_EQ(g->n, OVL_MAX);
  CHECK_EQ(st(a)->rank, 0);
  CHECK_EQ(st(b)->rank, 1);
  CHECK_EQ(st(c)->rank, 2);
  CHECK_EQ(st(d)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(d)->why, CHS_OVL_WHY_TOO_MANY);
  CHECK_EQ(st(d)->base, 1); /* the base stays named */
  CHECK_EQ(g->item[0].session, 12); /* bottom first */
  CHECK_EQ(g->item[1].session, 11);
  CHECK_EQ(g->item[2].session, 10);
  /* z beats recency */
  g_fl[d].z = 5;
  run();
  CHECK_EQ(st(d)->rank, 0);
  CHECK_EQ(st(c)->why, CHS_OVL_WHY_TOO_MANY);
  /* the user's order beats z; listed apps above unlisted ones */
  snprintf(g_oenv.order[HU][0], 16, "c");
  run();
  CHECK_EQ(st(c)->rank, 0);
  CHECK_EQ(st(d)->rank, 1);
  CHECK_EQ(st(b)->why, CHS_OVL_WHY_TOO_MANY);
  /* the order of the other display does not apply */
  g_oenv.order[HU][0][0] = 0;
  snprintf(g_oenv.order[CL][0], 16, "c");
  run();
  CHECK_EQ(st(d)->rank, 0);
  /* a higher level beats the order */
  snprintf(g_oenv.order[HU][0], 16, "c");
  g_cl[b].urgent = CHS_URGENT_HIGH;
  run();
  CHECK_EQ(st(b)->rank, 0);
  CHECK_EQ(st(c)->rank, 1);
  /* one session with overlays in two areas of one surface: both stacked, the lower area on top when all else is equal */
  reset();
  f5x();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  own(HU, M, 1, KB);
  a = ovl(10, "badge", HU, M, 50);
  e = ovl(10, "badge", HU, S, 50);
  run();
  CHECK_EQ(g_out.group[HU][S].n, 2);
  CHECK_EQ(st(e)->rank, 0);
  CHECK_EQ(st(a)->rank, 1);
  CHECK_EQ(g_out.group[HU][S].show_area, M); /* the base's area */
}

static void t_two_displays(void)
{
  unsigned p, q;
  reset();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  own(HU, M, 1, KB);
  p = ovl(2, "badge", HU, M, 50);
  q = ovl(2, "badge", CL, M, 50); /* nothing on the cluster's map area */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  CHECK_EQ(st(q)->why, CHS_OVL_WHY_NO_BASE);
  CHECK_EQ(g_out.group[CL][M].n, 0);
  CHECK_EQ(g_out.group[HU][M].n, 1);
}

static void t_odd_input(void)
{
  unsigned p, i;
  reset();
  claim(1, "carplay", HU, M, KB, KB, 0, 10);
  own(HU, M, 1, KB);
  p = ovl(2, "badge", HU, M, 50);
  ovl_decide(g_cl, 0, g_n, &g_aenv, &g_oenv, &g_res, &g_out); /* no flags: all zero */
  CHECK_EQ(st(p)->shown, CHS_OVL_SHOWN_OVER);
  ovl_decide(0, 0, 5, &g_aenv, &g_oenv, &g_res, &g_out); /* no claims */
  CHECK_EQ(g_out.group[HU][M].n, 0);
  for (i = 0; i < ARB_MAX_CLAIMS; i++) CHECK_EQ(g_out.claim[i].base_area, 0xFF);
  g_cl[p].display = 9; /* out of range: ignored */
  run();
  CHECK_EQ(st(p)->shown, CHS_OVL_HIDDEN);
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NONE);
  g_cl[p].display = HU;
  g_cl[p].kinds = KD | KB; /* the core never stores this; the picture still decides */
  g_cl[p].fresh = KD;
  run();
  CHECK_EQ(st(p)->why, CHS_OVL_WHY_NONE);
}

/* ---- generated cases -------------------------------------------------------------------------------------------------------- */

static uint32_t g_rnd = 12345u;
static unsigned rnd(unsigned n) { g_rnd = g_rnd * 1103515245u + 12345u; return (g_rnd >> 16) % n; }

static void gen(void)
{
  unsigned i, d, a, n = 1 + rnd(20);
  static const char *apps[] = { "a", "b", "c", "d", "e", "f" };
  reset();
  if (rnd(2)) f5x();
  if (rnd(4) == 0) g_aenv.display[HU].shares[G] = 1u << S; /* a three-area surface */
  if (rnd(8) == 0) g_aenv.display[rnd(2)].factory = 1;
  if (rnd(8) == 0) snprintf(g_aenv.off_app[0], 16, "%s", apps[rnd(6)]);
  if (rnd(4) == 0) snprintf(g_oenv.order[rnd(2)][0], 16, "%s", apps[rnd(6)]);
  if (rnd(6) == 0) snprintf(g_oenv.base_off[0], 16, "%s", apps[rnd(6)]);
  g_oenv.near_off = (uint8_t)(rnd(4) == 0);
  for (i = 0; i < n; i++) {
    unsigned k = claim(1 + rnd(8), apps[rnd(6)], rnd(2), rnd(3), (uint8_t)(1u << rnd(4)), 0, rnd(2), rnd(4) * 10);
    unsigned j;
    for (j = 0; j < k; j++) /* one claim per session, display and area, as the core keeps them */
      if (g_cl[j].session == g_cl[k].session && g_cl[j].display == g_cl[k].display && g_cl[j].area == g_cl[k].area) break;
    if (j < k) { g_n--; continue; }
    if (g_cl[k].overlay) g_cl[k].kinds = KB;
    g_cl[k].fresh = rnd(5) ? g_cl[k].kinds : 0;
    g_cl[k].urgent = (uint8_t)(rnd(5) == 0 ? 1 + rnd(2) : 0);
    g_cl[k].near = (uint8_t)(g_cl[k].area == G && rnd(2));
    g_fl[k].z = (uint8_t)rnd(3);
    g_fl[k].alone = (uint8_t)rnd(2);
    g_fl[k].no_overlay = (uint8_t)(rnd(6) == 0);
  }
  /* an owner per surface at most, from the ordinary claims (what the arbiter's either-or leaves) */
  for (d = 0; d < CHS_DISPLAYS; d++)
    for (a = 0; a < CHS_AREAS; a++) {
      unsigned b, taken = 0;
      for (b = 0; b < a; b++)
        if (g_res.owner[d][b].session && (((g_aenv.display[d].shares[a] >> b) & 1u) || ((g_aenv.display[d].shares[b] >> a) & 1u)))
          taken = 1;
      if (taken) { if (rnd(3) == 0) g_res.owner[d][a].why = ARB_WHY_COVERED; continue; }
      for (i = 0; i < g_n; i++)
        if (!g_cl[i].overlay && g_cl[i].display == d && g_cl[i].area == a && g_cl[i].fresh && rnd(3)) {
          own((int)d, (int)a, g_cl[i].session, g_cl[i].fresh);
          break;
        }
    }
}

static void t_generated(void)
{
  static struct ovl_result first;
  static struct arb_claim cl2[ARB_MAX_CLAIMS];
  static struct ovl_flags fl2[ARB_MAX_CLAIMS];
  unsigned round, i, d, a, k, perm[ARB_MAX_CLAIMS];
  int bad_once = 0, bad_perm = 0, bad_limit = 0, bad_place = 0;
  for (round = 0; round < 3000; round++) {
    gen();
    run();
    /* each shown overlay in exactly one stack, at its rank; no hidden one in any */
    for (i = 0; i < g_n; i++) {
      unsigned seen = 0;
      for (d = 0; d < CHS_DISPLAYS; d++)
        for (a = 0; a < CHS_AREAS; a++)
          for (k = 0; k < g_out.group[d][a].n; k++)
            if (g_out.group[d][a].item[k].claim == i) {
              seen++;
              if (g_out.group[d][a].n - 1 - k != g_out.claim[i].rank || d != g_cl[i].display) bad_place = 1;
              if (!((g_out.group[d][a].areas >> g_cl[i].area) & 1u)) bad_place = 1;
            }
      if (seen != (g_out.claim[i].shown != CHS_OVL_HIDDEN ? 1u : 0u)) bad_once = 1;
      if (!g_cl[i].overlay && (g_out.claim[i].shown || g_out.claim[i].why)) bad_once = 1;
    }
    for (d = 0; d < CHS_DISPLAYS; d++)
      for (a = 0; a < CHS_AREAS; a++) {
        const struct ovl_group *g = &g_out.group[d][a];
        if (g->n > OVL_MAX) bad_limit = 1;
        if (g->n && g->base && !g_res.owner[d][g->base_area].session) bad_place = 1;
        if (g->n && !((g->areas >> g->show_area) & 1u)) bad_place = 1;
      }
    /* the same claims in reverse order give the same decisions */
    first = g_out;
    for (i = 0; i < g_n; i++) {
      perm[i] = g_n - 1 - i;
      cl2[i] = g_cl[perm[i]];
      fl2[i] = g_fl[perm[i]];
    }
    ovl_decide(cl2, fl2, g_n, &g_aenv, &g_oenv, &g_res, &g_out);
    for (i = 0; i < g_n; i++)
      if (memcmp(&g_out.claim[i], &first.claim[perm[i]], sizeof g_out.claim[i])) bad_perm = 1;
    for (d = 0; d < CHS_DISPLAYS; d++)
      for (a = 0; a < CHS_AREAS; a++) {
        const struct ovl_group *x = &g_out.group[d][a], *y = &first.group[d][a];
        if (x->n != y->n || x->base != y->base || x->base_area != y->base_area || x->show_area != y->show_area) bad_perm = 1;
        for (k = 0; k < x->n && k < OVL_MAX; k++)
          if (x->item[k].session != y->item[k].session || x->item[k].area != y->item[k].area) bad_perm = 1;
      }
  }
  CHECK(!bad_once);
  CHECK(!bad_place);
  CHECK(!bad_limit);
  CHECK(!bad_perm);
}

int main(void)
{
  t_pet_over_map();
  t_pet_over_junction_view();
  t_shares_one_way();
  t_base_kinds();
  t_base_refuses();
  t_urgency();
  t_near();
  t_alone();
  t_user_and_factory();
  t_stack();
  t_two_displays();
  t_odd_input();
  t_generated();
  printf("overlay: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}

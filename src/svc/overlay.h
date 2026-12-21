/* overlay.h - which overlays are drawn, over what, in which order (docs/ARCHITECTURE.md, "Priority rule", rule 10).
 *
 * A pure function like the arbiter: no clock, no I/O, no state, no C library, so every case can be tested on the host. It runs after
 * arb_decide() on the same claims and on its result: overlay claims (arb_claim.overlay) own no area and are decided here, per surface
 * (an area and the areas it shares a surface with, arb_display.shares, taken as symmetric and closed).
 */
#ifndef CHS_OVERLAY_H
#define CHS_OVERLAY_H

#include "arbiter.h"

#define OVL_MAX 3 /* overlays drawn on one surface at once; the lowest ranked beyond that are hidden (CHS_OVL_WHY_TOO_MANY) */

/* What arb_claim has no room for, per claim, in the same order as the claims (NULL: all zero). */
struct ovl_flags {
  uint8_t z;          /* overlay: CHS_CLAIM_Z_OF(flags) */
  uint8_t alone;      /* overlay: CHS_CLAIM_ALONE */
  uint8_t no_overlay; /* ordinary claim: CHS_CLAIM_NO_OVERLAY */
  uint8_t reserved;
};

struct ovl_env {
  /* order_<display>_overlay: app ids, the first is drawn on top, "" ends the list; listed apps above unlisted ones */
  char    order[CHS_DISPLAYS][ARB_ORDER_MAX][16];
  char    base_off[ARB_ORDER_MAX][16];          /* switches overlay_off_<app>: nothing is drawn over that app's pictures */
  uint8_t near_off;                             /* switch overlay_near_off: none over a base whose session has a near turn */
  uint8_t video_sink[CHS_DISPLAYS][CHS_AREAS];  /* 1: video in that area goes to a real sink (not a picture the service has) */
  uint8_t reserved[1];
};

/* One overlay drawn on a surface. */
struct ovl_item {
  uint32_t session;
  uint8_t  area;      /* the area it claimed */
  uint8_t  claim;     /* index into the claims given */
  uint8_t  reserved[2];
};

/* A surface with overlays to draw. Kept at group[d][lowest area of the surface]; areas == 0 everywhere else. */
struct ovl_group {
  uint8_t  areas;      /* bit set (1 << area) of the surface's areas */
  uint8_t  base_area;  /* the base's area, 0xFF: shown alone */
  uint8_t  show_area;  /* where the composite goes: the base's area, or alone the area the top overlay claimed */
  uint8_t  n;          /* items used, 0: nothing to draw */
  uint32_t base;       /* the base's session, 0 alone */
  struct ovl_item item[OVL_MAX]; /* bottom first: item[n - 1] is drawn last, on top */
};

/* Per claim, in the order given; meaningful for overlay claims only (others stay CHS_OVL_HIDDEN, CHS_OVL_WHY_NONE). */
struct ovl_state {
  uint8_t  shown;      /* CHS_OVL_HIDDEN / SHOWN_OVER / SHOWN_ALONE */
  uint8_t  why;        /* CHS_OVL_WHY_* while hidden; NONE also for an overlay with no picture yet */
  uint8_t  base_area;  /* 0xFF none */
  uint8_t  rank;       /* while shown: 0 = top of the stack */
  uint32_t base;       /* the base's session, 0 none */
};

struct ovl_result {
  struct ovl_group group[CHS_DISPLAYS][CHS_AREAS];
  struct ovl_state claim[ARB_MAX_CLAIMS];
};

void ovl_decide(const struct arb_claim *claims, const struct ovl_flags *flags, unsigned n, const struct arb_env *aenv,
                const struct ovl_env *oenv, const struct arb_result *res, struct ovl_result *out);

#endif

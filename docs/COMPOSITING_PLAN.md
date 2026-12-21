# Compositing plan: several apps' pictures in one display area

Status: steps 1 to 5 and 8 are built in the service and tested on the host; step 9 has its log line and a host figure; step 10 is a patch
for the badge, not applied; steps 6 and 7 are not done (section 12). Contract files named below (`ARCHITECTURE.md`, `include/clusterhud.h`, `src/proto/chs_wire.h`,
`src/backend/backend.h`, `src/svc/arbiter.h`) are changed by the maintainer, in that order, before the code.

## 1. The problem

The service gives each display area to one owner (`arb_decide()`, `src/svc/arbiter.c`). On the MINI F5x HUD the areas SIDE and MAP are
the same picture surface (junction view 0x13, `src/profile/mini_f5x_hud.c`, `.shares`), so they exclude each other as well. The result,
with today's clients of nbtevo-carplay-advanced:

| Client | Claim | Picture |
|---|---|---|
| Badge (an example overlay app) | `CHS_AREA_MAP`, bitmap, no flags | a 128 x 116 window, alpha 0 outside the badge, x follows the badge |
| CarPlay map player (`pipplayer.cpp`, app `carplay-video`) | `CHS_AREA_MAP`, bitmap, `CHS_CLAIM_EXTENDED` when x < 0 | the whole map box, opaque except rounded corners (alpha 0) |
| Junction picture (`rgchs.c`) | `CHS_AREA_SIDE`, bitmap | the junction picture, centred at the bottom of the nominal box |

The badge and the map compete for MAP: one of them is PREEMPTED. The badge and the junction view are on surfaces that share: one of them is
COVERED. The user wants the badge drawn on top of the map or of the junction view, in one picture.

The service already has everything needed to make that picture: it holds every client's last ARGB picture (`sessions.c`, picture pool),
it decides what is shown (`core.c`, `area_draw()`), and every back end converts an ARGB picture itself (`show_bitmap`). What is missing is
a kind of claim that owns nothing and is drawn over whatever owns the surface.

## 2. Model: one base, several overlays

- **Surface group.** The areas of a display whose pictures go to the same surface: an area plus every area in its `shares` set (profile
  data, treated as symmetric, as the arbiter already does). On the MINI F5x HUD and MINI digital: {SIDE, MAP}. On the 6WB HUD, 6WA and
  G-series: each bitmap area alone. GUIDANCE is never part of a group for compositing: it is a drawing (polygons and texts on the guidance
  frame), not a picture.
- **Base.** The owner the arbiter chose for an area of the group, showing a bitmap (or video shown as paced bitmaps). At most one per group,
  because the areas of a group exclude each other. The base keeps every rule it has today, rule 9 (extended covers) included.
- **Overlay.** A claim with the new flag `CHS_CLAIM_OVERLAY`. It owns no area and is never passed to `arb_decide()`. Its picture is drawn
  over the base of its group, in its own place, with its alpha. Several overlays may be up in one group, in z order.
- **Composite.** The one ARGB picture the service makes from the base and the overlays, and hands to the back end as if it were the base's
  picture. The back end does not know it is a composite (except for an optional hint, step 7).

Why the service and not the unit: the units cannot layer pictures with transparency in a usable way.

| Unit | Native second layer | Usable for a non-rectangular overlay |
|---|---|---|
| MINI F5x HUD | surface 0x14 over 0x13 (car) | no: every pixel of 0x14 is opaque, alpha 0 draws black, so the badge's window would black out the map around the badge (car) |
| MINI digital | none (frame 3, one junction surface) | no |
| 6WB HUD | 0x2C / 0x2D with alpha in 0x81 (emulated) | no: the swap mode uses both surfaces for whole pictures, and a base in 0x2C with layers in 0x2D showed nothing in a car |
| G-series picture-in-picture | one frame stream | no |

So the composite is made in the service, in ARGB, before any conversion, everywhere. One code path for every family.

## 3. API changes (`include/clusterhud.h`)

All additions; `CHS_ABI` stays 1, no message changes size.

```c
/* chs_claim() flags (the u32 already on the wire in chs_m_where.flags) */
#define CHS_CLAIM_EXTENDED   0x01u            /* as today */
#define CHS_CLAIM_OVERLAY    0x02u            /* owns nothing: drawn over the base of the area's surface group */
#define CHS_CLAIM_ALONE      0x04u            /* with OVERLAY: shown also when the group has no base */
#define CHS_CLAIM_NO_OVERLAY 0x08u            /* on a base claim: no overlay is drawn over this app's picture */
#define CHS_CLAIM_Z(n)       ((uint32_t)((n) & 0xFFu) << 8) /* with OVERLAY: the app's z wish, 0 lowest .. 255 highest */

/* chs_bitmap.flags (one byte; 0x01 is CHS_BMP_EXTENDED) */
#define CHS_BMP_FROM_RIGHT   0x02u            /* overlay: x counts from the right edge of the canvas to the picture's right edge */
#define CHS_BMP_FROM_BOTTOM  0x04u            /* overlay: y counts from the bottom edge of the canvas to the picture's bottom edge */

/* chs_caps.reserved[0] becomes `features` */
#define CHS_FEAT_OVERLAY     0x01u            /* this service composites overlays; older ones leave the byte 0 */

struct chs_overlay_info {
  uint8_t  shown;        /* 0 hidden, 1 over a base, 2 alone */
  uint8_t  why;          /* when hidden: CHS_OVL_WHY_* */
  uint8_t  base_area;    /* area of the base, 0xFF none */
  uint8_t  rank;         /* 0 = top of the stack */
  struct chs_box canvas; /* the picture overlays are clipped to, in the area's coordinates (base's box, or the box used alone) */
  char     base_app[16]; /* "" none */
};
enum { CHS_OVL_WHY_NONE = 0, CHS_OVL_WHY_NO_BASE, CHS_OVL_WHY_BASE_REFUSES, CHS_OVL_WHY_URGENT, CHS_OVL_WHY_USER,
       CHS_OVL_WHY_FACTORY, CHS_OVL_WHY_TOO_MANY, CHS_OVL_WHY_NOT_PICTURE };
int chs_overlay_info(chs_t *c, uint8_t display, uint8_t area, struct chs_overlay_info *out); /* from the library's copy */
```

- **Kinds.** An overlay claims `CHS_KIND_BITMAP` only. Overlays of drawings or video are refused (`CHS_E_UNSUPPORTED`): a drawing goes on
  another surface than the picture, and a second video stream has no decoder (the service has one, `g_h264`).
- **Content.** The overlay's picture is sent with `chs_bitmap()` into the area it claimed, as today. Its x, y are in the area's
  coordinates (the same as the base's: every area of a group has the same coordinates in today's profiles; a profile where they differ is
  refused for overlays until a mapping is written). With `CHS_BMP_FROM_RIGHT` / `FROM_BOTTOM` the offsets are measured from the canvas'
  edges, so the badge stands at the bottom right of the map whether the map is nominal (250 wide) or extended (410 wide from x = -158)
  without knowing which.
- **Clipping.** An overlay is clipped to the canvas. This is the one place where the service crops a picture, so it is stated in the
  header: "an overlay is clipped to the canvas `chs_overlay_info` names". A picture outside the extended box is still `CHS_E_TOO_BIG`.
- **Alpha.** The overlay's alpha is used per pixel (ARGB8888, `over` operator). Alpha 0 shows the base, 255 replaces it, values between
  blend. No colour key: every client already sends alpha (the badge clears its window to 0).
- **One session, one role per area.** A session's claim of an area is either a base claim or an overlay claim. An app that wants both
  opens a second session (the library already allows several sessions per app).
- **Old services.** An older service stores the flags and ignores the unknown bits, so an overlay claim there is an ordinary claim and
  competes as today. A client checks `chs_caps().features & CHS_FEAT_OVERLAY` and, without it, keeps its present behaviour.

## 4. Who is shown: the overlay rule

A new rule 10 in `ARCHITECTURE.md` "Priority rule", decided by a new pure function `ovl_decide()` (new files `src/svc/overlay.h`,
`src/svc/overlay.c`: no clock, no I/O, testable on the host like the arbiter) that runs after `arb_decide()` on its result.

`arb_decide()` changes in one place: `arb_claim.reserved` becomes `overlay` (same size), and claims with `overlay = 1` are skipped. Rules
1–9 then give exactly today's owners.

For each display and surface group, in this order:

1. **Display.** Standalone, `off_<display>`, factory output: no overlay (the core sends nothing to a display held by the factory, rule 2).
   `off_<app>` hides that app's overlays (rule 1).
2. **Fresh.** An overlay counts only with a stored picture (as a bitmap today: until replaced or released).
3. **Base.** The group's base is the owner of one of its areas whose shown kinds include `CHS_KIND_BITMAP` (or video shown as paced
   bitmaps). If the group's areas are owned by a drawing only (frame 3 texts on the MINI SIDE), the overlays are hidden with
   `NOT_PICTURE`: a picture on 0x13 would hide that drawing. If nobody owns the group and no area of it is COVERED by another area's
   extended bitmap, the group is empty.
4. **Base refuses.** No overlay over a base claimed with `CHS_CLAIM_NO_OVERLAY`, or whose app is listed in the switch
   `overlay_off_<app>` (the user's "show this app's picture plain"). Why `BASE_REFUSES` / `USER`.
5. **Urgency.** A base whose level is HIGH or CRITICAL (`chs_urgent`, or the `urgent` field) hides every overlay whose own level is lower
   (why `URGENT`). An overlay's level comes from `chs_urgent()` on its own claim, with the same 15 s limit, cool-down and `urgent_off_<app>`.
   Near-turn guidance does not lift a picture base (rule 6 is about GUIDANCE), so the badge stays on the junction view by default; the switch
   `overlay_near_off` hides overlays while the base's session has a near turn, for users who want the junction view clear.
6. **Empty group.** Overlays with `CHS_CLAIM_ALONE` are shown alone (section 8); the others are hidden with `NO_BASE`.
7. **Stack order**, top first: level (an urgent overlay goes on top), then the user's order `order_<display>_overlay` (listed apps
   above unlisted, the first listed on top), then the app's `CHS_CLAIM_Z` wish, then the most recent, then the lower session id, then
   the lower area (one session with overlays in two areas of one surface).
8. **How many.** At most `OVL_MAX` overlays per group (proposed 3). The lowest ones beyond that are hidden with `TOO_MANY`.

What an overlay never does: take an area, pre-empt a base, change rule 9 (an extended base still covers GUIDANCE whether or not a badge is on
it), or hold a display against the factory.

The state file (`clusterhud-state`) lists overlays per area after the owner (new array in `chs_caps` tail space or a second file; the
maintainer picks, since `struct chs_caps` is a contract struct).

## 5. Where and how the composite is made

### Place in the core

In `core.c`, `area_draw()` builds a `struct chs_picture` from the owner's stored picture and calls `show_bitmap()`. The composite goes
between the two:

```
base picture (session pool or g_vbox)  ─┐
overlay pictures (session pool), z order ├─► comp_make() ─► g_comp (ARGB) ─► be->show_bitmap() ─► fit, colour cut, C05 RLE / delta / sink
canvas box and overlay places         ─┘
```

- `src/svc/compose.c`, pure: `comp_make(const struct chs_picture *base, const struct comp_src *ov, unsigned n, struct chs_box canvas,
  uint32_t *out, uint32_t max_pix)`, each `comp_src` a picture and its place; `comp_place()` turns a picture's x, y and its FROM_RIGHT /
  FROM_BOTTOM flags into display coordinates against a box; `comp_bounds()` is the smallest box round the overlays inside a clip box.
- The area's `b_rev` holds, while overlays are shown over the base, a hash of the base's `b_rev`, `nominal_only` and each overlay's session,
  area and `b_rev` in stack order. `area_draw()` re-sends when it changes, as it does with the plain `b_rev`.
- The core always builds the composite from the **latest** base and overlay pictures at the moment the back end is free (`busy()` false).
  Changes that arrive while a picture is going out are merged into the next one. The unit's rate is the limit, never the sum of the
  clients' rates.
- With no overlay shown, nothing changes: `area_draw()` passes the base's own picture, no copy. The composite costs only when it is used.

### The canvas

- Over a base: the base picture's own rectangle (x, y, w, h as the base sent it; held to the nominal box when `nominal_only`). The C05
  picture keeps the base's origin, so the base's look and its covering of GUIDANCE (rule 9) do not change.
- Alone: the overlays are placed against the area's nominal box and cut to it, and the picture is the smallest box round them, without
  `CHS_BMP_EXTENDED` (an alone picture in the extended box would cover areas the arbiter gave to others). The badge alone costs what it
  costs today. On units that ignore x, y (MINI digital: every picture at the fixed origin) it stands at the origin, as today. The
  profile field `bmp.origin_fixed` (whole nominal box there, so the badge moves across the area) is not built: it needs `backend.h`.

### The pixels

- Copy the base's rows into `g_comp` (stride removed).
- For each overlay, bottom to top, over the intersection of its rectangle and the canvas, per pixel with `a = src >> 24`:
  - `a == 0`: nothing;
  - `a == 255`: store the source;
  - else, per channel, `t = a * (s - d) + 128; d += (t + (t >> 8)) >> 8` and out alpha `a + da * (255 - a) / 255` done the same way. No
    division, no floating point, no table (BUILD_RULES rules 2 and 3).
- Pixels with alpha 0 in both stay alpha 0, so the base's transparency still reaches a unit that shows it (6WB 0x81); on 0x83 units they
  are black as today.
- No dirty box is computed: it would serve only the optional hint of step 7, which is not built.
- Colour cut: the composite is cut with the base's `colours` request (the overlay's is ignored); the back end's fallback cuts (64, 32, 16,
  8 colours when over `max_picture_bytes`) apply to the whole composite, the badge's colours included. A badge over a busy map may lose
  colours where today it had all of them. Unverified how it looks.

### Memory

Allocated once in `chs_core_init` (BUILD_RULES rule 7), nothing per frame:

| Buffer | Size | Note |
|---|---|---|
| `g_comp` | `SVC_VID_BOX_PIX` x 4 = 640 x 320 x 4 = 800 KB | covers the largest box of every profile (G30 High 620 x 313, MINI digital 356 x 144, MINI F5x extended 410 x 119, 6WB 288 x 178) |
| overlay pictures | none new | stored in the existing session picture pool (`SVC_PIC_SLOTS` 6, 2 MB each); clients use up to 4 slots (junction view, map, an overlay, ShiftDeck). Raise the count only if a fifth picture client appears |

The back ends copy the picture during `show_bitmap()` (most-hudterm compresses into `c->comp` and copies the delta base; someip-pip
composes into its frame), so one `g_comp` is enough: it is free again when `show_bitmap()` returns. This must stay true; the rule ("the
picture is valid only during the call") is to be written into `backend.h`, which this work did not change. Without `g_comp` (the
allocation failed) the service does not offer `CHS_FEAT_OVERLAY` and decides every overlay hidden.

### Cost on the head unit

Estimates for ARMv7 without FPU at `-Os`; to be measured on the unit (the service logs each composite's time in microseconds and its size
at log level 2). On the development computer (a current 64-bit desktop processor, `-Os`, 2000 runs each) a 410 x 119 composite took 19 µs
for the base copy alone, 28 µs with a 64 x 64 badge, 99 µs with one overlay of the whole size at half alpha, 124 µs with three overlays (two
badges and the whole-size one). A Cortex-A8 is many times slower; even at fifty times, the worst case stays far below the 100 ms a picture
takes on the F54's bus.

| Case | Pixels copied | Pixels blended | Estimate |
|---|---|---|---|
| Badge 128 x 116 over the F54 map, extended 410 x 119 | 48,790 (195 KB) | 14,848, most of them alpha 0 or 255 | under 1 ms |
| Badge over the junction view 250 x 116 | 29,000 | 14,848 | under 1 ms |
| Badge over the 6WB picture 256 x 116 | 29,696 | 14,848 | under 1 ms |
| A G30 picture-in-picture frame 620 x 313 with one overlay | 194,060 (776 KB) | the overlay's | a few ms a frame; at 25 frames a second about 20 MB/s of copying (step 8 decides whether it is worth it) |

The F54 takes about one picture every 100 ms (340 ms for 50 KB), so compositing adds a few per cent of the time a picture already spends.
The larger cost is on the bus, not the CPU: section 6.

## 6. The back ends

### most-hudterm, MINI F5x HUD (0x83, surface 0x13, layer 0x14, at most 65,535 bytes a picture)

- **Without `bmp_delta16`** (today's default): every composite goes whole. A badge frame over a static map then costs a whole map picture
  (about 11 KB for a 248 x 116 map, up to the 65,535-byte limit for a busy extended one) instead of the badge's own 4.4 KB at most. The badge
  animates at the unit's rate (roughly 3–9 pictures a second instead of its own pace). Correct, but slower.
- **With `bmp_delta16`**: the delta layer works on the composite as it works on any picture: the new composite is compared with the last
  whole one (the base on 0x13), and only the box round the differing pixels goes as a layer on 0x14. For the badge moving over a static map
  that box is the badge's old and new places (each layer replaces the previous one on 0x14, so it is always the difference from the whole
  picture, not from the last layer). A test map's car-marker move coded to 136 bytes; a badge step should code to a few hundred bytes to a
  few KB. So compositing makes `bmp_delta16` worth verifying on a car first (step 6): it is what keeps a moving badge fast.
- A change of the canvas (base appears or goes, nominal to extended) changes the picture's place or size: the delta takes a new whole base,
  as it does today.
- `CHS_QUIRK_PIC_HIDES_GUIDANCE`: any picture on 0x13 hides the guidance frame. A badge alone hides it as any picture on 0x13 does today; nothing new.
- No SetText while a picture is up (0.5.14 rule): unchanged.

### most-hudterm, MINI digital (0x83, frame 3, origin fixed, no usable layer)

- Every composite goes whole (no `layer16`). The canvas is the base's picture, or the whole nominal box alone (section 5).
- `CHS_QUIRK_KOMBI_NAV` and frame handling unchanged: the composite is one picture in MAP or SIDE.
- Gain: the badge's x is honoured inside the composite.

### most-hudterm, 6WB swap mode (0x81, 0x2C / 0x2D, alpha works)

- Every picture already goes whole into the hidden surface and is swapped in. A composite is just another whole picture. Cost per badge frame
  = one whole 256 x 116 picture in 0x81 (4096 colours by default); on that car type 2 took 10 KB in 150–174 ms.
- Base alpha 0 stays alpha 0 in the composite, so the 6WB still shows nothing there.
- `bmp_delta` (0x81 layers) is off while swap is on: no change.

### most-hudterm, 6WA

The 6WA profile has no bitmap area today; nothing to do.

### someip-pip (G30 Mid / High, Supra, Rolls-Royce)

- Stills: `pip_show_bitmap()` takes the composite like any picture (`pip_compose` copies it into the frame).
- Raw frames (`CHS_CODEC_RAW_BGRA` into `pip_video`): to composite, the core copies each frame into `g_comp`, blends, and passes
  `g_comp`. That is a copy of every frame (section 5 table). Done only while an overlay is shown in that area.
- H.264 into a real sink: compressed, cannot be composited in the service. Overlays are hidden there (why `NOT_PICTURE`) until a sink that
  takes decoded frames exists.
- `docs/PIP_MODELS.md` section 6 shows frames through a QNX Screen window of the service's own. A second Screen window over it could carry
  an overlay with the compositor of the head unit's graphics instead; noted as an alternative, not planned.

### someip-ric

Guidance data only, no pictures. Not affected.

### null

Records the composite's size and a hash of its pixels, so host tests can check what was sent.

## 7. Video (MAP video as paced bitmaps)

Today `video_as_bitmap()` (core.c) decodes or takes a raw frame, scales it into `g_vbox` and calls `show_bitmap()` directly, outside
`area_draw()`. With overlays:

- `g_vbox` is the base picture of the area: the last scaled frame stays there (`g_vbox_area` names the area, `g_vbox_pic` its box).
- `video_as_bitmap()` with no overlay in the group: unchanged.
- With overlays: it fills `g_vbox` and composes `g_vbox` + overlays into `g_comp`, then `show_bitmap(g_comp)`. A frame that arrives while
  the back end is busy is dropped as today; an overlay change while video plays is drawn with the last frame in `g_vbox` on the next
  pass (`area_draw()` keeps `o_rev`, the hash of the overlays last drawn over the video, and redraws when it changes).
- Video into a real sink (someip-pip with H.264, `video_start`) is not a picture: overlays over it are hidden with `NOT_PICTURE`. Raw
  frames composed into someip-pip's own frame are not built (they need `pip_out.c`).
- The H.264 decoder is still for one stream; overlays never take it.
- CarPlay's map via the player arrives as bitmaps (`pipplayer.cpp`, `chs_bitmap` at its own pace), not as `chs_video`. It is a picture
  base like any other.

## 8. When the base goes away

- The base released, stale, pre-empted to another area's owner, or covered: the core recomputes the composite on the next pass.
- **Overlay with `CHS_CLAIM_ALONE`** (the badge): shown alone. The core is the owner of the area: `area_st` has `alone = 1` with
  `sess = 0`. On each pass, before any owner is applied on that display, areas whose alone pictures ended are cleared (on a shared
  surface a clear after the base's picture would take the base away); then the owners; then the alone pictures. The canvas changes
  (section 5), so the badge's picture appears at the same place without the map round it.
- **Overlay without it** (for example a badge that only means something on the map): hidden with `NO_BASE`; the area is cleared if nobody
  else shows anything in it.
- **Base comes back**: the overlay goes over it again in the next composite; the area's owner becomes the base session again (OWNED /
  RESUMED to the base as today).
- **Overlay goes away**: the next composite is the base alone. Where it was the last overlay, the base's own picture is passed again
  (no copy). On the F54 with `bmp_delta16`, that is a layer of the badge's last box, or a new whole base.
- **Factory output**: as today, nothing is sent; overlays get `CHS_EV_FACTORY` like every claimant and are composited again when it ends.

## 9. Events

The existing events are reused, so a client written for them (one that stops drawing while PREEMPTED) works unchanged. An overlay's events
carry `CHS_EVD_OVERLAY` (0x80) in `detail`:

| Event | To | When |
|---|---|---|
| `CHS_EV_OWNED` (`detail` = 0x80 + 1 over a base, 0x80 + 2 alone) | overlay | first shown |
| `CHS_EV_PREEMPTED` (`detail` = 0x80 + `CHS_OVL_WHY_*`, `app` = the base app, or for `TOO_MANY` the lowest overlay shown) | overlay | hidden by someone; not when its own picture went (`WHY_NONE`) and not for factory output (`CHS_EV_FACTORY` says that) |
| `CHS_EV_RESUMED` (as OWNED) | overlay | shown again after a PREEMPTED or FACTORY |
| `CHS_EV_CAPS_CHANGED` (`detail` = 0x80) | overlay | the box it is placed against changed, or it went from over a base to alone or back: ask `chs_overlay_info` again |
| `CHS_EV_BITMAP_FREE` (`detail` 0 to the base, 0x80 to overlays) | base and every overlay drawn | the composite was taken by the unit; anyone may send the next picture |
| `CHS_EV_REFUSED` | the top overlay | an alone picture the back end refused |

The base is not told it is overlaid (nothing for it to do), but `chs_area_caps` gains `overlays` (count, from a reserved byte) so a menu
can show it. A new event is not needed; if apps ask for one later, `CHS_EV_OVERLAID` can be added without breaking anyone.

## 10. The clients (nbtevo-carplay-advanced, for when the service has it)

- **Badge** (an example overlay app): with `CHS_FEAT_OVERLAY`, claim `CHS_AREA_MAP` with `CHS_KIND_BITMAP`, `CHS_CLAIM_OVERLAY | CHS_CLAIM_ALONE |
  CHS_CLAIM_Z(1)`; walk in `chs_overlay_info().canvas` (its width instead of the probe's nominal box) and send x in display coordinates
  (canvas x + the window's place); read the canvas again on `CHS_EV_CAPS_CHANGED` (the badge already probes again on it). A PREEMPTED with
  `CHS_EVD_OVERLAY` does not stop it sending: the service keeps the newest picture and shows it again by itself. Without the feature: as
  today. Written as a patch against that app's source and compiled against this service's header; not applied, not run.
- **Map player** (`pipplayer.cpp`): no change. Optional: `CHS_CLAIM_NO_OVERLAY` behind a menu switch for users who want the map plain
  (the user's switch `overlay_off_carplay-video` does the same without a client change).
- **Junction view** (`rgchs.c`): no change. It may lift itself (`chs_urgent` HIGH) for the last metres before the turn if overlays must
  not cover it then; a decision for that app.
- **ShiftDeck**: unaffected unless it chooses to become an overlay.

## 11. Tests (host, `make test`; no firmware, no car)

| Suite | What |
|---|---|
| `tests/overlay/test_overlay.c` (new, like `tests/arbiter`) | `ovl_decide()`: overlay over each base kind; over a drawing base (hidden, NOT_PICTURE); surface groups from `shares` on one side only; NO_OVERLAY claim; `overlay_off_<app>`; base urgent HIGH / CRITICAL against overlay levels; `overlay_near_off`; ALONE with an empty group, with a COVERED group (not alone: the extended map's area is not empty); stack order by level, user order, z, recency, session id; `OVL_MAX`; factory, standalone, `off_<display>`, `off_<app>`; the result independent of claim order |
| `tests/arbiter/test_arbiter.c` | claims with `overlay = 1` change no owner (every existing case run again with an overlay claim added) |
| `tests/compose/test_compose.c` | `comp_make()`: every alpha against every pair of channel values, against a reference written in the test; clipping at each edge and negative origins; FROM_RIGHT / FROM_BOTTOM; base alpha 0 kept; stride; no write outside the canvas (guard words) |
| `tests/svc/test_core.c` (fake back end that keeps the last picture) | `t_overlay_claims`: the composite's pixels, placement in display coordinates and from the right, blending, a base box change (CAPS_CHANGED), the base refusing and allowing overlays (PREEMPTED, RESUMED), alone after the base goes (the clear first, the box cut to the nominal box), a base coming back (the alone picture cleared first), BITMAP_FREE, `features`, `overlays` in the caps, every `OVERLAY_REQ` answer; `t_overlay_busy` (latest wins, one composite); `t_overlay_stack` (z, user order, urgency); `t_overlay_factory`; `t_overlay_switches` (`overlay_off_<app>`, `overlay_near_off`); `t_overlay_video` (raw frames as base, an overlay change drawn with the last frame) |
| `tests/most/test_most.c` (link fake) | F54 profile: composite whole without `bmp_delta16`; with it, a badge moving over a static map gives layers on 0x14 only over the badge's old and new places, and the base on 0x13 is not re-sent; a canvas change gives a new whole base; MINI digital: alone canvas is the whole nominal box; 6WB swap: every composite whole into the hidden surface |
| `tests/e2e` | two client processes (base and overlay) through the real UDP protocol and the null back end; an old-service run (feature byte 0) where the overlay client falls back to a plain claim |
| `tests/client` | `chs_overlay_info`: unsupported without the feature, then pending, the answer cached, asked again after an event with `CHS_EVD_OVERLAY` and after a new claim; flags passed unchanged |
| HMIEmu (emulated MINI F5x HUD with the old units, 6WB, MINI digital) | the badge over the CarPlay map recording and over the junction loop, pictures compared pixel for pixel with the composite the null back end records; bytes per picture with and without `bmp_delta16` |

## 12. Steps, in order

Each step builds and passes `make test` on its own; the feature is off for apps until step 5.

1. **Contract text.** `ARCHITECTURE.md`: content model (overlay), rule 10, switches `order_<display>_overlay`, `overlay_off_<app>`,
   `overlay_near_off`; "the picture is valid only during `show_bitmap()`" in `backend.h`. `clusterhud.h`: flags, `features`,
   `chs_overlay_info`, `CHS_EVD_OVERLAY`, `overlays` in `chs_area_caps`. `PROTOCOL.md`: the flag bits and the info request (a
   `CHS_M_AREA_REQ` answer field or a new request type; the maintainer decides). `arbiter.h`: `reserved` → `overlay`.
   **Built**, except the `backend.h` line (that file carries other uncommitted work; it goes in with step 5). The flag combinations are
   one function both sides use, `chs_claim_flags_ok()` in `chs_wire.h`; the request is `OVERLAY_REQ` (step 5).
2. **Arbiter skip.** `arbiter.c` skips overlay claims; `sessions.c` fills `overlay` from the claim flags and refuses overlay claims of
   kinds other than bitmap and of areas without bitmap support. Tests: `test_arb.c`.
   **Built**: `arbiter.c` skips overlay claims before rule 1 (no trace in an area's why); `sessions.c` and `ipc.c` refuse bad
   combinations with `CHS_E_ARG`, an area without bitmaps with `CHS_E_UNSUPPORTED` (the ordinary claim check), and record `overlay` with
   `extended` 0. Tests: `tests/arbiter` (seven rule 10 cases, and every case again with a CRITICAL extended overlay twin of each claim:
   the result must not change), `tests/svc/test_core.c` `t_overlay_claims`, `tests/client/test_client.c` `t_overlay` and the struct
   sizes. Overlay claims are taken and own nothing.
3. **`ovl_decide()`** in `src/svc/overlay.c`, with `test_overlay.c`. Pure; the core calls it after `arb_decide()` (step 5).
   **Built**: `src/svc/overlay.h` / `overlay.c` (no libc, no division; the ARM object imports nothing), rule 10 rewritten in
   `ARCHITECTURE.md` to what it does. Input beyond the arbiter's: `struct ovl_flags` per claim (z, alone, no_overlay: the core fills
   it from the claim flags) and `struct ovl_env` (the three switches, and per area whether video goes into a real sink). Output: per
   surface a group kept at its lowest area (base, the area the composite goes to, up to 3 items bottom first), per claim the state that
   `chs_overlay_info` reports. Readings the text left open: the same level as the base keeps an overlay; alone needs pictures usable
   in the overlay's own area; alone, the composite goes to the area the top overlay claimed; a base's own session may also have overlays
   on it. Tests: `tests/overlay` (every reason, the stack and its limit, and 3000 generated cases for the invariants: each shown overlay
   in exactly one stack at its rank, at most 3, the same result with the claims in reverse order).
4. **`comp_make()`** in `src/svc/compose.c`, with `test_compose.c`. Pure.
   **Built**: `comp_place()`, `comp_bounds()`, `comp_make()` (no libc, no division; the ARM object imports nothing). Tests:
   `tests/compose` (the blend for every alpha and channel pair against a reference, placement, bounds, clipping, stride, guard words).
5. **Core.** `g_comp` allocated at start; `area_st` gets `c_rev`, `alone`; `area_draw()` composes when the group has shown overlays and
   passes the base's own picture otherwise; virtual owner for alone; events with `CHS_EVD_OVERLAY`; `chs_overlay_info` answers; state
   file; `features` set. Tests: `test_core.c`, e2e, client.
   **Built**, with these differences: no `c_rev` (the area's `b_rev` takes the composite's hash), no state-file field, no `backend.h`
   line (that file carries other uncommitted work). The wire messages are `CHS_M_OVERLAY_REQ` (17, a `chs_m_where`, sent with the
   session) and `CHS_M_OVERLAY` (71, `struct chs_m_overlay`, 32 bytes); the library caches the answer and asks again after an event with
   `CHS_EVD_OVERLAY`, a `CHS_EV_CAPS_CHANGED` or a new claim. Switches are read with the other preferences (`prefs_load_overlay`). Tests:
   `tests/svc` (six overlay tests, section 11), `tests/client`; e2e not run (it builds into the shared `out/host`).
6. **Car check of `bmp_delta16`** on the MINI F5x HUD, before overlays are offered there by default: the layer over a static picture, a
   new base, the small picture that takes a layer away, the HUD off and on. If it fails, overlays still work there, with whole pictures.
   **Not done** (needs the car). The service offers overlays on every unit as soon as it is built; there is no per-profile switch yet.
7. **Optional dirty hint.** `chs_picture` gets `struct chs_box dirty` (contract `backend.h`): most-hudterm's delta compares only that box
   instead of the whole picture. Only if step 9 shows the compare matters.
   **Not done**: it needs `backend.h` and a measurement on the unit first.
8. **Video bases.** `video_as_bitmap()` keeps `g_vbox` and composes; someip-pip raw frames composed with a per-frame copy, H.264 sinks
   refuse overlays. Tests with raw frames.
   **Built** for `video_as_bitmap()` (each frame composed; an overlay change drawn with the last frame), tested with raw frames
   (`t_overlay_video`). Video into a real sink hides overlays with `NOT_PICTURE` (step 3). someip-pip's own raw-frame composition is not
   built: it needs `pip_out.c`, which carries other uncommitted work.
9. **Measure.** Log level 2: composite time in microseconds, bytes before and after, per picture. Run in HMIEmu, then on the car.
   **Built** on the service side: one log line at level 2 per composite with its size, place, overlay count and time in microseconds
   (CLOCK_MONOTONIC). The host figure is in section 5. Bytes per picture are not logged (they are the back end's, and the back ends'
   files carry other uncommitted work). Not run in HMIEmu or on the car.
10. **Clients.** Badge with the overlay claim and the canvas placement, behind `CHS_FEAT_OVERLAY`; the menu row for the user's
    `overlay_off_<app>` / `order_<display>_overlay` if wanted. A release of the service before the clients that need it.
    **Written** for the badge as a patch (section 10), kept outside this repository until a service with the feature is released; no menu
    row.
11. **Docs.** `FAMILIES.md` per family: whether overlays go whole or as layers there, measured cost; `INTEGRATION.md`: how an app becomes
    an overlay.
    **Built**: `INTEGRATION.md` "Overlays"; `FAMILIES.md` says per family how a composite goes out (whole pictures everywhere; layers only
    with `bmp_delta16` on the MINI F5x HUD, unmeasured); `PROTOCOL.md` and `ARCHITECTURE.md` describe what the service does.

## 13. Not verified, and open

Not verified on a car (each says what would verify it):

- `bmp_delta16` on the MINI F5x HUD as a whole (emulated only): step 6 on the car.
- How fast the badge moves over the map with and without `bmp_delta16`: pictures a second in the service log, step 9.
- The composite's colour cut over a busy map (the badge's colours shared with the map's): a look at the HUD.
- The 6WB HUD showing whole composites at the badge's rate in swap mode (swap mode runs on one car with a fork's sender; the rate it holds
  with a moving overlay is not known): a 6WB car.
- MINI digital: the badge alone stands at the fixed origin, as today (no `bmp.origin_fixed`); whether a whole-box canvas there is worth
  its bytes: HMIEmu first, then a car.
- Any composite through a real back end: the host tests use a fake back end; the e2e suite, HMIEmu and the car were not run.
- The CPU estimates of section 5: step 9's timings on the unit.
- G-series picture-in-picture with an overlay on raw frames: not tried anywhere; the sink itself is not tried in a car.

Open decisions for the maintainer:

- Whether alone mode on the F54 should keep the bounding box (built, cheapest) or always use the nominal box (steadier picture place, more
  bytes).
- Whether overlays should be offered per profile only after step 6 (a profile flag in `backend.h`), rather than everywhere at once.
- Whether `overlay_near_off` should be the default (junction view kept clear near the turn) rather than an opt-in switch. The badge only shows
  while the car stands, so the default above leaves it on.
- Where the state file lists overlays (`struct chs_caps` has no room without a size change).
- Whether a base app should be able to list which apps may overlay it, instead of all or none.

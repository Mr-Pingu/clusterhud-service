# Navigation layouts

Frame and buffer assignments for native navigation layouts. See [FAMILIES.md](FAMILIES.md) for transport, firmware capabilities and hardware-specific limitations, and [HUD_COLOURS.md](HUD_COLOURS.md) for the colour tables.

## BMW F48 Continental 6WA, L7 HUD (KOMBI-CT_M_01)

Based on `KOMBI-CT_M_01-KOMBI` SWFL `0000110C_002_109_197` (identified in the BMW F056 KIS database), native NBT Evo navigation and MOST captures from 21 December 2026. The terminal is `82/00` at address `0x0101`. All handles below are decimal. Runtime handles should be learned from the terminal where available.

### Top frames and buffers

| Layout | TopFrame handle | Street | Distance | Unit | Main picture | Route overlay | Lanes | Bar |
|---|---:|---:|---:|---:|---|---|---|---:|
| TopFrame1 (normal guidance) | 1 | 2 | 3 | 4 | 5/6 | 7/8 | 9/10 | 22 |
| TopFrame2 (far guidance) | 11 | | 12 | 13 | 14/15 | | | |
| TopFrame3 (bitmap junction view) | 16 | | 17 | 18 | 19/20 | | | 21 |

TopFrame1 also has optional CCP handle 23. Picture, route overlay and lane pairs are double-buffered independently. The native sender stages the hidden buffer, swaps visibility using `0x20E` and clears the old buffer using `0x220`.

### Native navigation presentations

| Presentation | Active frame | Picture buffers | Distance/unit | Bar | Lane guidance |
|---|---:|---|---|---|---|
| Far view (hollow direction arrow, right-hand maneuver inset) | 11 | 14/15 | 12/13 | Hidden | None |
| Intermediate approach (hollow arrow, inset closer to arrow tip) | 1 | 5/6 | 3/4 | Hidden | 9/10 when available |
| Close-up polygonal junction | 1 | 5/6 + 7/8 | 3/4 | 22 | 9/10 when available |
| Roundabout | 1 | 5/6 + 7/8 | 3/4 | 22 | 9/10 when available |
| Bitmap exit view | 16 | 19/20 | 17/18 | 21 | None |

The far inset depicts the maneuver whose distance is displayed. The intermediate approach can appear with or without lanes. Bar visibility is independently controlled; the bar column lists typical observed states. The bar replaces the vehicle speed-unit label while the numerical vehicle speed and maneuver distance/unit remain visible. The native distance thresholds are unresolved.

### Placement and object dimensions

The coded L7 HUD resolution is 184x89; the firmware advertises terminal dimensions of 184x94. The following scene coordinates belong to the decoded KOMBI layout. They are in the firmware scene coordinate space, which differs from the local drawing coordinates sent over MOST. The captures contain no size replies, so the candidate scene-object bindings still need runtime verification.

| Object | Handle | Scene position (x,y) | Size (w x h) | Evidence |
|---|---|---|---|---|
| TopFrame1 | 1 | (158,0); lower region (158,22) | 250x116; lower region 250x94 | Decoded containers, frame binding unverified |
| ComingStreet | 2 | (158,0) | 250x22 | Reconstructed street band; text bounds unknown |
| Distance / Unit | 3/4 | Left of maneuver with bar shown | Unknown | Routing confirmed; visual observation |
| GuidingIcon | 5/6 | (250,22) | 126x77 | Candidate; scene records 85/86 |
| DecreasingArrow | 7/8 | (250,22) | 126x77 | Candidate; scene records 82/83 |
| LaneGuidance | 9/10 | (224,99) | 184x17 | Candidate; scene records 88/89 in container 87 |
| TopFrame2 | 11 | Unknown | Unknown | Parent handle confirmed |
| Distance2 / Unit2 | 12/13 | Unknown | Unknown | Routing confirmed; scene 101 record 112 at (152,30), 107x30 remains unbound |
| GuidingIcon2 | 14/15 | Unknown | Unknown | Shared 126x77 size is a trial assumption |
| TopFrame3 | 16 | Unknown | Unknown | Bitmap frame confirmed |
| Distance3 / Unit3 | 17/18 | Visually same position as TopFrame1 distance | Unknown | Handles acknowledged; rendering path and bounds unresolved |
| JunctionView | 19/20 | (250,22) | 126x77 | Candidate; scene records 91/92 in container 90 |
| Bargraph3 | 21 | (158,62) | 14x54 | Candidate; bars overlap in scene records 80/94 |
| Bargraph | 22 | (158,62) | 14x54 | Candidate; normal bar photo consistent |
| CCP | 23 | Unknown | Unknown | Scene record 81 (297,77), 39x39 remains unassigned |

The F48 captures confirm the handle roles and presentation transitions. Exact placement needs runtime object binding or a size/placement probe. Other 6WA models and L6 HUDs may use different layouts.

/* rr_nbt.c - Rolls-Royce with NBT Evo, MOST cluster (6WA numbering) and HUD (Wraith, Ghost, Dawn of the F-series era).
 * Facts from clusterhud-service issue 4 (a Wraith with head unit NBTevo_Y22292I, its HUD photographed):
 *  - guidance as the 6WA: frame 1, texts 2/3/4, pictures 5/6;
 *  - pictures go to the pair 0x15 / 0x16, frame 3 = 0x03; both answer ImageGetSize with 286 x 150;
 *  - C05 format 0x01 is format 0x81 (A, B, G, R; alpha 0 = nothing drawn) without the [width][height] header, rows always 286 wide;
 *  - frame 3 shows only when frame 1 is switched to it (20E 0001 0003) and is hidden by switching back (20E 0003 0001). Frame 1 is
 *    the cluster's guidance too, so the cluster's arrow is gone while a picture is up;
 *  - one picture is drawn whole into the hidden surface and the pair swapped (as the 6WB HUD, bmp_swap).
 * The instance the user drew on is taken as 82/00 (unverified: the report names no instance). Pictures go as MOST High (type 2),
 * each in as few calls as the back end allows (57344 bytes a segment, one call for most pictures); the report sent 390 bytes a call
 * in the type 4 batch, so type 2 and the large segments are untried on this car. Colour table not known: the tones 1.5.2 sends.
 * Select with the switch `family` = rr-nbt (no automatic detection: the handles are the 6WA's).
 */
#include "profile_internal.h"

#define RR_NBT_BMP                                                                                                                    \
  {                                                                                                                                   \
    .supported = 1, .native_format = CHS_PIX_ABGR8888, .c05_format = 0x01, .rgb_bits = 0x444, .nominal = {0, 0, 286, 150},          \
    .nominal_fixed = 1, .most_tx = 2, .max_segment_high_bytes = 57344, .max_picture_bytes = 135540,                                                       \
  }

const struct chs_profile chs_profile_rr_nbt = {
  .family = "rr-nbt",
  .quirks = CHS_QUIRK_BMP_SWAP | CHS_QUIRK_FRAME_SWITCH | CHS_QUIRK_BATCH_NO_C05, /* pictures never in the type 4 batch */
  .display = {
    [CHS_DISPLAY_HUD] = { /* 82/00 draws on the HUD (photos); its frame 1 is also the cluster's guidance */
      .transport = CHS_TRANSPORT_MOST,
      .most_inst = 0x00,
      .most_tx = 4,
      .most_tx_fallback = 2,
      .pace_ms = 100,
      .width = 286, /* the picture plane 0x15 / 0x16; the HUD's whole size is not known */
      .height = 150,
      .text_coding = 0,
      .tone_day = CHS_PROFILE_TONES_152,
      .tone_night = CHS_PROFILE_TONES_152,
      .near_m_div10 = 30,
      .handles = { .frame = 1, .street = 2, .dist = 3, .unit = 4, .buf_a = 5, .buf_b = 6,
                   .frame3 = 0x03, .junction = { 0x15, 0x16 } },
      .area = {
        [CHS_AREA_GUIDANCE] = {
          .kinds = CHS_KIND_DRAWING,
          .text_roles = CHS_PROFILE_ROLES_GUIDANCE,
          .poly_flags = CHS_POLY_FILLED | CHS_POLY_CONCAVE,
          .poly_points_batch = 40,
          .poly_points_ctrl = 96,
          .box = CHS_PROFILE_BOX(70, 20, 170, 120),
        },
        [CHS_AREA_SIDE] = { .kinds = CHS_KIND_BITMAP, .bmp = RR_NBT_BMP },
        [CHS_AREA_MAP] = {
          .kinds = CHS_KIND_BITMAP | CHS_KIND_VIDEO,
          .bmp = {
            .supported = 1, .native_format = CHS_PIX_ABGR8888, .video = 2, .c05_format = 0x01, .rgb_bits = 0x444,
            .nominal = {0, 0, 286, 150}, .nominal_fixed = 1, .most_tx = 2, .max_segment_high_bytes = 57344, .max_picture_bytes = 135540,
          },
        },
      },
    },
    [CHS_DISPLAY_CLUSTER] = {
      .transport = CHS_TRANSPORT_NONE, /* the guidance and the pictures go to 82/00 (the HUD display above) */
      .most_inst = 0xFF,
      .most_tx = 0xFF,
      .near_m_div10 = 30,
    },
  },
};

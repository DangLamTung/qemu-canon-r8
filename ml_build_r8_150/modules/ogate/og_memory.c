/* ogate: memory layout patches: encoder buffer pools (encpool) and
 * MemoryNavigator region sizes (mnav). */

#include "ogate.h"

static int ogate_mnav_patch_sub(uint32_t m, int s);

int og_encpool_applied = 0;
int og_mnav_applied = 0;
static uint32_t og_mnav_obj;

/* Patch #22 (Dot 2 — R6 og_enc_words: CodecMgr M1..M4/S8..R1 + MovRecState R2
 * + B1/B2/Pool11 + H264 & HEVC UHD): Applied for Open Gate (og_th > 2160)
 * using 8 merged ROM patch slots. */
static const struct og_ae_cell og_r8_enc_m23_cells[2] = {
    {0xE0902C80u, 0xF8DF082Au, 0xF8DF0850u}, /* M2 CME: 0xAA0000 -> 0xD00000 */
    {0xE0902C88u, 0x280209B4u,
     0x280209D8u}, /* M3 redimg: 0x5A0000 -> 0x6C0000 */
};

static const struct og_ae_cell og_r8_enc_ring_cells[4] = {
    {0xE0902D1Cu, 0x1A16130Eu, 0x2116130Eu}, /* S8 ring TBB idx3 -> 8K slot */
    {0xE0902D60u, 0xF44F5600u, 0xF44F6670u}, /* S9 ring width 8192 -> 3840 */
    {0xE0902D64u, 0xE0075787u, 0xE0076720u}, /* S10 ring height 4320 -> 2560 */
    {0xE0902D7Cu, 0x2A072107u, 0x2A072105u}, /* R1 ring depth 7 -> 5 (proven 24/25/30p) */
};

static const struct og_ae_cell og_r8_enc_r2_cells[1] = {
    {0xE053BBB4u, 0xF8C42107u,
     0xF8C42105u}, /* R2 MovRecState: enc ring 7 -> 5 (matches R1) */
};

/* 6K experiment (og_tw == OG_6K_W, 24-30p only). Sizes are the 4K ogate layout
 * scaled by 5952/3840 = 1.55; INFERRED, not measured. Per frame 5952 x 2560 x
 * 1.6 B = 23.25 MiB (3840 x 2560 is 15.00 MiB). */
static const struct og_ae_cell og_r8_enc_m23_6k_cells[3] = {
    {OG6K_M2_HW1, OG6K_M2_HW1_OLD, 0xF04F68C8u}, /* M2 mov.w r8 hw1: i=1 -> 0 */
    {0xE0902C80u, 0xF8DF082Au, 0xF8DF78B0u},     /* M2 CME: 0xAA0000 -> 0x1600000 (22 MiB) */
    {0xE0902C88u, 0x280209B4u, 0x280209D8u},     /* M3 redimg: as 4K, 6.75 MiB >= 5 x 0.97 */
};

static const struct og_ae_cell og_r8_enc_ring_6k_cells[4] = {
    {0xE0902D1Cu, 0x1A16130Eu, 0x2116130Eu}, /* S8 ring TBB idx3 -> 8K slot */
    {0xE0902D60u, 0xF44F5600u, 0xF44F56BAu}, /* S9 ring width 8192 -> 5952 */
    {0xE0902D64u, 0xE0075787u, 0xE0076720u}, /* S10 ring height 4320 -> 2560 (>= 2496) */
    {0xE0902D7Cu, 0x2A072107u, 0x2A072105u}, /* R1 ring depth 7 -> 5 */
};

static const struct og_ae_cell og_r8_enc_m14_6k_cells[2] = {
    {0xE09030D4u, 0x05940000u, 0x07800000u}, /* M1: 120 MiB >= 5 x 23.25 MiB */
    {0xE09030D8u, 0x00015180u, 0x00019000u}, /* M4: as 4K */
};

/* 50/60p encoder pool: Ring 7 / CME 10 stay stock; M1 (7 x 15 MiB) stays in
 * Heap 5, M2..M4 move to Heap 11, funded by Pool 11. */
static const struct og_ae_cell og_r8_enc_ring_hfr_cells[3] = {
    {0xE0902D1Cu, 0x1A16130Eu, 0x2116130Eu}, /* S8 ring TBB idx3 -> 8K slot */
    {0xE0902D60u, 0xF44F5600u, 0xF44F6670u}, /* S9 ring width 8192 -> 3840 */
    {0xE0902D64u, 0xE0075787u, 0xE0076720u}, /* S10 ring height 4320 -> 2560 */
};

static const struct og_ae_cell og_r8_enc_p11_hfr_cells[2] = {
    /* First cut was -28 MiB (0x199BC8C0), enough for H.264: after M2/M3/M4 moved in, Heap 11
     * had 2.73 MiB spare and three H.264 4K50 clips ran clean. With HEVC the body hangs inside
     * AllocCVrmCBR right after ImgTbl[6], i.e. at the first of the three IBusMem_Alloc calls
     * that now allocate M2/M3/M4 from Heap 11 - the suspicion is that HEVC's Suite B (B1/B2,
     * which scale with the stream bitrate) already fills the heap, so the 13 MiB M2 alloc
     * returns NULL and Canon dereferences it without an assert. Give the heap 16 MiB more
     * headroom as a single-variable test: if HEVC then records, the cause is heap pressure;
     * if it still dies at the same line, it is not. */
    {0xE05AC4A0u, 0x1B5BC8C0u, 0x189BC8C0u}, /* Pool 11 sl: 437.74 -> 393.74 MiB (-44 MiB) */
    {0xE05AC4C0u, 0x08677D40u, 0x05A77D40u}, /* Pool 11 sl2: 134.47 -> 90.47 MiB (-44 MiB) */
};

/* 10-bit 50p: 0xE0770BCC bl 0xE076F78A -> bl 0xE076F8C4 opens Suite A with the
 * kind-1 heap 5 (166.08 MiB instead of 106.58), so M1 + M2..M4 fit there. */
static const struct og_ae_cell og_r8_enc_suitea80_hfr10_cells[1] = {
    {0xE0770BCCu, 0xFDDDF7FEu, 0xFE7AF7FEu},
};

static const struct og_ae_cell og_r8_enc_heap11_hfr_cells[3] = {
    {0xE0902F38u, 0x9814348Cu, 0x200B348Cu}, /* M2 alloc: ldr r0,[sp,#0x50] -> movs r0,#11 */
    {0xE0902F6Cu, 0x9814462Au, 0x200B462Au}, /* M3 alloc: ldr r0,[sp,#0x50] -> movs r0,#11 */
    {0xE0902F84u, 0x9814A362u, 0x200BA362u}, /* M4 alloc: ldr r0,[sp,#0x50] -> movs r0,#11 */
};

static const struct og_ae_cell og_r8_enc_b12_cells[2] = {
    {0xE05AC300u, 0x900370AAu,
     0x900370C8u}, /* B1: 0x1540000 -> 0x1900000 (25.00 MB = 4096*2560*2.5
                      exact 10-bit 4:2:2!) */
    {0xE05AC304u, 0x7088F04Fu,
     0x70A0F04Fu}, /* B2: 0x1100000 -> 0x1400000 (20.00 MB = 4096*2560*2.0
                      exact!) */
};

static const struct og_ae_cell og_r8_enc_p11_cells[2] = {
    {0xE05AC4A0u, 0x1B5BC8C0u,
     0x1ADBC8C0u}, /* Pool 11 sl: 437.74 -> 429.74 MB (-8 MB for B1+B2+B2/4 =
                      +7.5 MB) */
    {0xE05AC4C0u, 0x08677D40u,
     0x07E77D40u}, /* Pool 11 sl2: 134.47 -> 126.47 MB (-8 MB) */
};

static const struct og_ae_cell og_r8_enc_m14_cells[2] = {
    {0xE09030D4u, 0x05940000u, 0x05500000u}, /* M1 image pool: 89.25 -> 85.00 MB
                                                (-4.25 MB for M2+M3+M4) */
    {0xE09030D8u, 0x00015180u, 0x00019000u}, /* M4: 86400 -> 102400 */
};

static const struct og_ae_cell og_r8_enc_m14_hfr_cells[2] = {
    /* 8-bit HFR preset: unchanged from the configuration that recorded the H.264 clips
     * (MVI_7686..7691, up to 13.68 s). 7 x 15.00 MiB = 105.00 fits in 105.50. */
    {0xE09030D4u, 0x05940000u, 0x06980000u}, /* M1 image pool: 89.25 -> 105.50 MiB */
    {0xE09030D8u, 0x00015180u, 0x00019000u}, /* M4: 86400 -> 102400 (kept for the 8-bit layout) */
};

static const struct og_ae_cell og_r8_enc_cvrm_cells[1] = {
    /* Codec::CVrmCalc.c @ 0xE05E77F8 (plane 6 HeightCMEReduct):
     * stock `cmp.w r6, #0x870` (2160) sends 2560 > 2160 into the 8K branch
     * (h >> 3 = 320 instead of 4K h >> 2 = 640), halving M3 height vs Sitter
     * GvCme mode 1 (4K 1/8H x 1/4V). Raise threshold to 2880 (0xB40) so 2560
     * stays in the 4K branch (5 x 640 KB = 3.125 MB <= M3 6.75 MB). */
    {0xE05E77F8u, 0x6F07F5B6u, 0x6F34F5B6u},
};

static const struct og_ae_cell og_r8_enc_h264_cells[12] = {
    {0xE222996Cu, 51u, 61u},
    {0xE2229974u, 120000u, 142000u}, /* UHD 30p IPB */
    {0xE222999Cu, 51u, 61u},
    {0xE22299A4u, 120000u, 142000u}, /* UHD 25p IPB */
    {0xE22299CCu, 51u, 61u},
    {0xE22299D4u, 60000u, 71000u}, /* UHD 30p IPB Light */
    {0xE22299FCu, 51u, 61u},
    {0xE2229A04u, 60000u, 71000u}, /* UHD 25p IPB Light */
    {0xE2229A5Cu, 51u, 61u},
    {0xE2229A64u, 120000u, 142000u}, /* UHD 24p IPB */
    {0xE2229A8Cu, 51u, 61u},
    {0xE2229A94u, 60000u, 71000u}, /* UHD 24p IPB Light */
};

static const struct og_ae_cell og_r8_enc_hevc_cells[15] = {
    {0xE222ACECu, 52u, 61u}, /* UHD 30p ALL-I */
    {0xE222AD1Cu, 52u, 61u}, /* UHD 25p ALL-I */
    {0xE222AD4Cu, 51u, 61u},
    {0xE222AD54u, 170000u, 201000u}, /* UHD 30p IPB */
    {0xE222AD7Cu, 51u, 61u},
    {0xE222AD84u, 170000u, 201000u}, /* UHD 25p IPB */
    {0xE222ADACu, 51u, 61u},
    {0xE222ADB4u, 85000u, 101000u}, /* UHD 30p IPB Light */
    {0xE222ADDCu, 51u, 61u},
    {0xE222ADE4u, 85000u, 101000u}, /* UHD 25p IPB Light */
    {0xE222AE0Cu, 52u, 61u},        /* UHD 24p ALL-I */
    {0xE222AE3Cu, 51u, 61u},
    {0xE222AE44u, 170000u, 201000u}, /* UHD 24p IPB */
    {0xE222AE6Cu, 51u, 61u},
    {0xE222AE74u, 85000u, 101000u}, /* UHD 24p IPB Light */
};

/* HEVC 10-bit UHD rows (>= 170 Mbit) not covered by encpool. Level 5.x
 * MaxLumaPs (8.9 Mpx) is below 3840x2560, so they are raised to level 6.x.
 * Generated from gang100.bin: f8==1, f1==6, kbps>=170000, level<60. */
static const struct og_ae_cell og_r8_enc_hevc_uhd_extra_cells[30] = {
    {0xE222A56Cu, 52u, 61u},  /* HEVC UHD row 103 */
    {0xE222A59Cu, 52u, 61u},  /* HEVC UHD row 104 */
    {0xE222A5CCu, 51u, 61u},  /* HEVC UHD row 105 */
    {0xE222A5FCu, 51u, 61u},  /* HEVC UHD row 106 */
    {0xE222A62Cu, 52u, 61u},  /* HEVC UHD row 107 */
    {0xE222A65Cu, 52u, 61u},  /* HEVC UHD row 108 */
    {0xE222A68Cu, 51u, 61u},  /* HEVC UHD row 109 */
    {0xE222A6BCu, 51u, 61u},  /* HEVC UHD row 110 */
    {0xE222A74Cu, 52u, 61u},  /* HEVC UHD row 113 */
    {0xE222A77Cu, 52u, 61u},  /* HEVC UHD row 114 */
    {0xE222A7ACu, 52u, 61u},  /* HEVC UHD row 115 */
    {0xE222A7DCu, 52u, 61u},  /* HEVC UHD row 116 */
    {0xE222A80Cu, 52u, 61u},  /* HEVC UHD row 117 */
    {0xE222A83Cu, 52u, 61u},  /* HEVC UHD row 118 */
    {0xE222A86Cu, 51u, 61u},  /* HEVC UHD row 119 */
    {0xE222A89Cu, 51u, 61u},  /* HEVC UHD row 120 */
    {0xE222A92Cu, 52u, 61u},  /* HEVC UHD row 123 */
    {0xE222A95Cu, 52u, 61u},  /* HEVC UHD row 124 */
    {0xE222A98Cu, 51u, 61u},  /* HEVC UHD row 125 */
    {0xE222A9BCu, 51u, 61u},  /* HEVC UHD row 126 */
    {0xE222AA4Cu, 52u, 61u},  /* HEVC UHD row 129 */
    {0xE222AA7Cu, 52u, 61u},  /* HEVC UHD row 130 */
    {0xE222AAACu, 51u, 61u},  /* HEVC UHD row 131 */
    {0xE222AADCu, 51u, 61u},  /* HEVC UHD row 132 */
    {0xE222AB0Cu, 52u, 61u},  /* HEVC UHD row 133 */
    {0xE222AB3Cu, 52u, 61u},  /* HEVC UHD row 134 */
    {0xE222AB6Cu, 51u, 61u},  /* HEVC UHD row 135 */
    {0xE222AB9Cu, 51u, 61u},  /* HEVC UHD row 136 */
    {0xE222B13Cu, 51u, 61u},  /* HEVC UHD row 166 */
    {0xE222B16Cu, 51u, 61u},  /* HEVC UHD row 167 */
};

static const struct og_ae_cell og_r8_enc_hfr_cells[8] = {
    {0xE222984Cu, 52u, 61u}, /* H264 UHD 60p IPB 230M */
    {0xE222987Cu, 52u, 61u}, /* H264 UHD 50p IPB 230M */
    {0xE22298ACu, 52u, 61u}, /* H264 UHD 60p IPB Light 120M */
    {0xE22298DCu, 52u, 61u}, /* H264 UHD 50p IPB Light 120M */
    {0xE222AC2Cu, 52u, 61u}, /* HEVC UHD 60p IPB 340M */
    {0xE222AC5Cu, 52u, 61u}, /* HEVC UHD 50p IPB 340M */
    {0xE222AC8Cu, 52u, 61u}, /* HEVC UHD 60p IPB Light 170M */
    {0xE222ACBCu, 52u, 61u}, /* HEVC UHD 50p IPB Light 170M */
};

static uint32_t og_encpool_paddrs[24];
static int og_encpool_np;

void ogate_encpool_apply(void *priv, int delta) {
  static const struct {
    const struct og_ae_cell *cells;
    int count;
    const char *desc;
    int is_insn;
  } grps[9] = {
      {og_r8_enc_m23_cells, 2, "ogate enc M2/M3", 1},
      {og_r8_enc_ring_cells, 4, "ogate enc ring S8..R1", 1},
      {og_r8_enc_r2_cells, 1, "ogate enc R2 MovRecState", 1},
      {og_r8_enc_b12_cells, 2, "ogate enc B1/B2", 1},
      {og_r8_enc_p11_cells, 2, "ogate enc Pool11 sl", 0},
      {og_r8_enc_m14_cells, 2, "ogate enc M1/M4", 0},
      {og_r8_enc_h264_cells, 12, "ogate enc H264 L6.1+bps", 0},
      {og_r8_enc_hevc_cells, 15, "ogate enc HEVC L6.1+bps", 0},
      {og_r8_enc_cvrm_cells, 1, "ogate enc CVrmCalc CMEReduct", 1},
  };
  char b[190];
  int i, rc = 0, rc_res = 0, sub_n = 0;

  (void)priv;
  (void)delta;
  if (og_encpool_applied || og_lvl_applied) {
    NotifyBox(2500, "OG: enc pool/levels already active");
    return;
  }
  og_encpool_np = 0;
  /* 10-bit 50p test: use the exact 24-30p layout that the working 10-bit 25p clip used
   * (Ring=5, CME=10, M1 85 MiB, M2..M4 in Heap 5, Pool11 -8) and only change the fps, so
   * the heap placement is the single variable against the failing HFR layout. */
  int use_hfr = og_allow_hfr && !og_hfr_10bit;
  for (i = 0; i < 9; i++) {
    const struct og_ae_cell *cells = grps[i].cells;
    int count = grps[i].count;
    const char *desc = grps[i].desc;
    int is_insn = grps[i].is_insn;

    /* A/B test for the HEVC 64-row stripes: ogate.cvrm=0 leaves CVrmCalc stock
     * (2560 takes the h/8 branch), 1 = the h/4 patch (default, as before). */
    if (i == 8 && !og_cvrm) {
      ogate_log("encpool: CVrmCalc CMEReduct skipped (ogate.cvrm=0)\n");
      continue;
    }

    if (og_tw == (int)OG_6K_W && !og_allow_hfr) {
      if (i == 0) {
        cells = og_r8_enc_m23_6k_cells;
        count = 3;
        desc = "ogate enc 6K M2/M3";
      } else if (i == 1) {
        cells = og_r8_enc_ring_6k_cells;
        desc = "ogate enc 6K ring S8..R1";
      } else if (i == 5) {
        cells = og_r8_enc_m14_6k_cells;
        desc = "ogate enc 6K M1=120M/M4";
      }
    }
    if (og_allow_hfr) {
      if (i == 1) {
        cells = og_r8_enc_ring_hfr_cells;
        count = 3;
        desc = "ogate enc HFR S8..S10 (ring7)";
        is_insn = 1;
      } else if (i == 2) {
        /* Keep MovRecState C2=10 and R2=7 stock to match CodecMgr C1=10 / R1=7. */
        continue;
      } else if (i == 4) {
        /* 8-bit: Pool11 -28M funds M2..M4 in Heap 11. 10-bit: M2..M4 stay in Heap 5, so only
         * the -8M for B1/B2 is needed. */
        cells = og_hfr_10bit ? og_r8_enc_p11_cells : og_r8_enc_p11_hfr_cells;
        count = 2;
        desc = og_hfr_10bit ? "ogate enc HFR10 Pool11 sl -8M" : "ogate enc HFR Pool11 sl -28M";
        is_insn = 0;
      } else if (i == 5) {
        cells = og_r8_enc_m14_hfr_cells;
        count = 2;
        desc = "ogate enc HFR M1=105.5M/M4";
        is_insn = 0;
      }
    }
    rc = ogate_apply_cells(cells, count, desc,
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res,
                           is_insn);
    if (rc != E_PATCH_OK) {
      snprintf(b, sizeof(b), "encpool grp[%d] (%s) failed rc_res=%d rc=%d\n", i,
               desc, rc_res, rc);
      ogate_log(b);
      ogate_unpatch_addrs(og_encpool_paddrs, og_encpool_np);
      og_encpool_np = 0;
      NotifyBox(3500, "OG encpool failed grp=%d rc=%d", i, rc);
      return;
    }
    og_encpool_np += sub_n;
  }
  if (use_hfr) {
    rc = ogate_apply_cells(og_r8_enc_heap11_hfr_cells, 3,
                           "ogate enc HFR M2..M4->Heap11",
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res,
                           1);
    if (rc != E_PATCH_OK) {
      snprintf(b, sizeof(b),
               "encpool HFR M2..M4->Heap11 failed rc_res=%d rc=%d\n", rc_res,
               rc);
      ogate_log(b);
      ogate_unpatch_addrs(og_encpool_paddrs, og_encpool_np);
      og_encpool_np = 0;
      NotifyBox(3500, "OG encpool Heap11 failed rc=%d", rc);
      return;
    }
    og_encpool_np += sub_n;
  }
  if (og_allow_hfr) {
    rc = ogate_apply_cells(og_r8_enc_hfr_cells, 8, "ogate enc HFR 50/60p L6.1",
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res,
                           0);
    if (rc == E_PATCH_OK)
      og_encpool_np += sub_n;
    else
      ogate_log("encpool: HFR 50/60p L6.1 patch skipped (non-fatal)\n");
    /* Every remaining HEVC 10-bit UHD row that level 5.x cannot encode. Without this a
     * 4K50 open-gate REC can hit a row still at 51/52 and be refused immediately. */
    rc = ogate_apply_cells(&og_r8_enc_hevc_uhd_extra_cells[0], 16,
                           "ogate enc HEVC UHD extra1 L6.1",
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res, 0);
    if (rc == E_PATCH_OK) {
      og_encpool_np += sub_n;
    } else {
      snprintf(b, sizeof(b),
               "encpool: HEVC UHD extra1 skipped rc_res=%d rc=%d\n", rc_res, rc);
      ogate_log(b);
    }
    rc = ogate_apply_cells(&og_r8_enc_hevc_uhd_extra_cells[16], 14,
                           "ogate enc HEVC UHD extra2 L6.1",
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res, 0);
    if (rc == E_PATCH_OK) {
      og_encpool_np += sub_n;
    } else {
      snprintf(b, sizeof(b),
               "encpool: HEVC UHD extra2 skipped rc_res=%d rc=%d\n", rc_res, rc);
      ogate_log(b);
    }
  }
  /* 6K: M1 120 + M2 22 MiB do not fit the 106.58 MiB kind-0 heap 5. */
  if (og_hfr_10bit || og_tw == (int)OG_6K_W) {
    rc = ogate_apply_cells(og_r8_enc_suitea80_hfr10_cells, 1,
                           "ogate enc HFR10 SuiteA 0x80 (heap5 166M)",
                           &og_encpool_paddrs[og_encpool_np], &sub_n, &rc_res, 1);
    if (rc != E_PATCH_OK) {
      snprintf(b, sizeof(b), "encpool SuiteA 0x80 redirect failed rc_res=%d rc=%d\n",
               rc_res, rc);
      ogate_log(b);
      ogate_unpatch_addrs(og_encpool_paddrs, og_encpool_np);
      og_encpool_np = 0;
      NotifyBox(3500, "OG encpool SuiteA 0x80 failed rc=%d", rc);
      return;
    }
    og_encpool_np += sub_n;
  }
  og_encpool_applied = 1;
  snprintf(b, sizeof(b),
           "encpool apply OK (%d slots, %s): M1..M4/S8..R1/R2/B1/B2/P11/CVrm + "
           "H264/HEVC L6.1+bps\n",
           og_encpool_np,
           og_hfr_10bit ? "ring=7/cme=10+SuiteA80"
                        : (og_allow_hfr ? "ring=7/cme=10+H11" : "ring=5/cme=10"));
  ogate_log(b);
}

static const struct {
  const char *name;
  uint32_t ofs;
} og_mnav_subs[10] = {
    {"m5", 0x02A8u},  {"m10", 0x0578u}, {"m4", 0x0848u}, {"m1", 0x0B18u},
    {"mM3", 0x0DE8u}, {"m2", 0x10B8u},  {"m7", 0x1388u}, {"m8", 0x1658u},
    {"m6", 0x1928u},  {"m9", 0x1BF8u},
};

uint8_t og_mnav_kind[10];

/* 0=none, 1=CaseA(e01 sz/cnt + e12 ofs/sz),
                                    2=CaseB(e12 cnt 3->2 + sz),
                                    4=Case4(e00 40Mx2 + e01 r3:15Mx3 + e12 r4:23.6Mx3) */

static int ogate_mnav_patch_sub(uint32_t m, int s) {
  uint32_t e00 = m + og_mnav_subs[s].ofs + 0x00u * 16u;
  uint32_t e01 = m + og_mnav_subs[s].ofs + 0x01u * 16u;
  uint32_t e12 = m + og_mnav_subs[s].ofs + 0x12u * 16u;
  uint32_t r00 = *(volatile uint32_t *)(uintptr_t)(e00 + 0u);
  uint32_t o00 = *(volatile uint32_t *)(uintptr_t)(e00 + 4u);
  uint32_t s00 = *(volatile uint32_t *)(uintptr_t)(e00 + 8u);
  uint32_t c00 = *(volatile uint32_t *)(uintptr_t)(e00 + 12u);
  uint32_t r01 = *(volatile uint32_t *)(uintptr_t)(e01 + 0u);
  uint32_t o01 = *(volatile uint32_t *)(uintptr_t)(e01 + 4u);
  uint32_t s01 = *(volatile uint32_t *)(uintptr_t)(e01 + 8u);
  uint32_t c01 = *(volatile uint32_t *)(uintptr_t)(e01 + 12u);
  uint32_t r12 = *(volatile uint32_t *)(uintptr_t)(e12 + 0u);
  uint32_t o12 = *(volatile uint32_t *)(uintptr_t)(e12 + 4u);
  uint32_t s12 = *(volatile uint32_t *)(uintptr_t)(e12 + 8u);
  uint32_t c12 = *(volatile uint32_t *)(uintptr_t)(e12 + 12u);

  if (r00 == 3u && o00 == 0u && s00 == OG_MNAV_E00_SZ_OLD &&
      c00 == OG_MNAV_E00_CNT_OLD && r01 == 4u && o01 == 0u &&
      s01 == OG_MNAV_E01_SZ_OLD && c01 == OG_MNAV_E01_CNT_OLD &&
      r12 == 4u && o12 == OG_MNAV_E12_OFS_OLD &&
      s12 == OG_MNAV_E12_SZ_OLD && c12 == 2u) {
    *(volatile uint32_t *)(uintptr_t)(e00 + 8u) = OG_MNAV_E00_SZ_NEW;
    ogate_clean_ram_u32(e00 + 8u);
    *(volatile uint32_t *)(uintptr_t)(e00 + 12u) = OG_MNAV_E00_CNT_NEW;
    ogate_clean_ram_u32(e00 + 12u);
    *(volatile uint32_t *)(uintptr_t)(e01 + 0u) = 3u;
    ogate_clean_ram_u32(e01 + 0u);
    *(volatile uint32_t *)(uintptr_t)(e01 + 4u) = OG_MNAV_E01_R3_OFS;
    ogate_clean_ram_u32(e01 + 4u);
    *(volatile uint32_t *)(uintptr_t)(e01 + 8u) = OG_MNAV_E01_SZ_NEW;
    ogate_clean_ram_u32(e01 + 8u);
    *(volatile uint32_t *)(uintptr_t)(e01 + 12u) = 3u;
    ogate_clean_ram_u32(e01 + 12u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 0u) = 4u;
    ogate_clean_ram_u32(e12 + 0u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 4u) = OG_MNAV_E12_R4_OFS;
    ogate_clean_ram_u32(e12 + 4u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_NEW;
    ogate_clean_ram_u32(e12 + 8u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 12u) = OG_MNAV_E12_R4_CNT;
    ogate_clean_ram_u32(e12 + 12u);
    return 4;
  }
  if (r01 == 4u && o01 == 0u && s01 == OG_MNAV_E01_SZ_OLD &&
      c01 == OG_MNAV_E01_CNT_OLD && r12 == 4u && o12 == OG_MNAV_E12_OFS_OLD &&
      s12 == OG_MNAV_E12_SZ_OLD && c12 == 2u) {
    *(volatile uint32_t *)(uintptr_t)(e01 + 8u) = OG_MNAV_E01_SZ_NEW;
    ogate_clean_ram_u32(e01 + 8u);
    *(volatile uint32_t *)(uintptr_t)(e01 + 12u) = OG_MNAV_E01_CNT_NEW;
    ogate_clean_ram_u32(e01 + 12u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 4u) = OG_MNAV_E12_OFS_NEW;
    ogate_clean_ram_u32(e12 + 4u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_NEW;
    ogate_clean_ram_u32(e12 + 8u);
    return 1;
  }
  if (s12 == OG_MNAV_E12_SZ_OLD && c12 == 3u) {
    *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_NEW;
    ogate_clean_ram_u32(e12 + 8u);
    *(volatile uint32_t *)(uintptr_t)(e12 + 12u) = 2u;
    ogate_clean_ram_u32(e12 + 12u);
    return 2;
  }
  return 0;
}

void ogate_mnav_apply(void *priv, int delta) {
  char b[200];
  uint32_t m;
  int s, hits = 0;

  (void)priv;
  (void)delta;
  if (og_mnav_applied)
    return;
  m = *(volatile uint32_t *)(uintptr_t)OG_MNAV_PTR;
  if (!ogate_ram_ptr_ok(m)) {
    snprintf(b, sizeof(b), "mnav: bad ptr 0x%08X\n", (unsigned)m);
    ogate_log(b);
    return;
  }
  memset(og_mnav_kind, 0, sizeof(og_mnav_kind));
  for (s = 0; s < 10; s++) {
    int k = ogate_mnav_patch_sub(m, s);
    if (k) {
      og_mnav_kind[s] = (uint8_t)k;
      hits++;
      snprintf(b, sizeof(b), "mnav %s apply OK (case %d) @0x%08X\n",
               og_mnav_subs[s].name, k, (unsigned)m);
      ogate_log(b);
    }
  }
  if (hits > 0) {
    og_mnav_obj = m;
    og_mnav_applied = 1;
    snprintf(b, sizeof(b),
             "mnav apply OK: %d sub-map(s) expanded yuv 15.0M + raw 23.6M\n",
             hits);
    ogate_log(b);
  } else {
    uint32_t e01 = m + OG_MNAV_E01_OFS;
    uint32_t e12 = m + OG_MNAV_E12_OFS;
    snprintf(b, sizeof(b),
             "mnav: no matching sub-map; m7 e01=(%d,0x%X,0x%08X,%d) "
             "e12=(%d,0x%X,0x%08X,%d)\n",
             (int)*(volatile uint32_t *)(uintptr_t)(e01 + 0u),
             (unsigned)*(volatile uint32_t *)(uintptr_t)(e01 + 4u),
             (unsigned)*(volatile uint32_t *)(uintptr_t)(e01 + 8u),
             (int)*(volatile uint32_t *)(uintptr_t)(e01 + 12u),
             (int)*(volatile uint32_t *)(uintptr_t)(e12 + 0u),
             (unsigned)*(volatile uint32_t *)(uintptr_t)(e12 + 4u),
             (unsigned)*(volatile uint32_t *)(uintptr_t)(e12 + 8u),
             (int)*(volatile uint32_t *)(uintptr_t)(e12 + 12u));
    ogate_log(b);
  }
}

void ogate_mnav_recheck(void) {
  char b[96];
  uint32_t m;
  int s;

  if (!og_mnav_applied || !ogate_safe_point())
    return;
  m = *(volatile uint32_t *)(uintptr_t)OG_MNAV_PTR;
  if (!ogate_ram_ptr_ok(m))
    return;
  for (s = 0; s < 10; s++) {
    int k = ogate_mnav_patch_sub(m, s);
    if (k) {
      og_mnav_kind[s] = (uint8_t)k;
      og_mnav_obj = m;
      snprintf(b, sizeof(b), "mnav %s: re-applied (case %d)\n",
               og_mnav_subs[s].name, k);
      ogate_log(b);
    }
  }
}

void ogate_restore_mnav_ram(void) {
  int s;
  if (ogate_ram_ptr_ok(og_mnav_obj)) {
    for (s = 0; s < 10; s++) {
      uint32_t e00 = og_mnav_obj + og_mnav_subs[s].ofs + 0x00u * 16u;
      uint32_t e01 = og_mnav_obj + og_mnav_subs[s].ofs + 0x01u * 16u;
      uint32_t e12 = og_mnav_obj + og_mnav_subs[s].ofs + 0x12u * 16u;
      if (og_mnav_kind[s] == 4u) {
        *(volatile uint32_t *)(uintptr_t)(e00 + 8u) = OG_MNAV_E00_SZ_OLD;
        ogate_clean_ram_u32(e00 + 8u);
        *(volatile uint32_t *)(uintptr_t)(e00 + 12u) = OG_MNAV_E00_CNT_OLD;
        ogate_clean_ram_u32(e00 + 12u);
        *(volatile uint32_t *)(uintptr_t)(e01 + 0u) = 4u;
        ogate_clean_ram_u32(e01 + 0u);
        *(volatile uint32_t *)(uintptr_t)(e01 + 4u) = 0u;
        ogate_clean_ram_u32(e01 + 4u);
        *(volatile uint32_t *)(uintptr_t)(e01 + 8u) = OG_MNAV_E01_SZ_OLD;
        ogate_clean_ram_u32(e01 + 8u);
        *(volatile uint32_t *)(uintptr_t)(e01 + 12u) = OG_MNAV_E01_CNT_OLD;
        ogate_clean_ram_u32(e01 + 12u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 0u) = 4u;
        ogate_clean_ram_u32(e12 + 0u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 4u) = OG_MNAV_E12_OFS_OLD;
        ogate_clean_ram_u32(e12 + 4u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_OLD;
        ogate_clean_ram_u32(e12 + 8u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 12u) = 2u;
        ogate_clean_ram_u32(e12 + 12u);
      } else if (og_mnav_kind[s] == 1u) {
        *(volatile uint32_t *)(uintptr_t)(e01 + 8u) = OG_MNAV_E01_SZ_OLD;
        ogate_clean_ram_u32(e01 + 8u);
        *(volatile uint32_t *)(uintptr_t)(e01 + 12u) = OG_MNAV_E01_CNT_OLD;
        ogate_clean_ram_u32(e01 + 12u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 4u) = OG_MNAV_E12_OFS_OLD;
        ogate_clean_ram_u32(e12 + 4u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_OLD;
        ogate_clean_ram_u32(e12 + 8u);
      } else if (og_mnav_kind[s] == 2u) {
        *(volatile uint32_t *)(uintptr_t)(e12 + 8u) = OG_MNAV_E12_SZ_OLD;
        ogate_clean_ram_u32(e12 + 8u);
        *(volatile uint32_t *)(uintptr_t)(e12 + 12u) = 3u;
        ogate_clean_ram_u32(e12 + 12u);
      }
      og_mnav_kind[s] = 0u;
    }
  } else {
    memset(og_mnav_kind, 0, sizeof(og_mnav_kind));
  }
}

/* Undo the encpool patches; returns 1 if anything was reverted. */
int ogate_encpool_revert(void) {
  if (!og_encpool_applied)
    return 0;
  ogate_unpatch_addrs(og_encpool_paddrs, og_encpool_np);
  og_encpool_np = 0;
  og_encpool_applied = 0;
  ogate_log("revert encpool done\n");
  return 1;
}

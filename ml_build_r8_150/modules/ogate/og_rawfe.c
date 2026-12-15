/* ogate: raw front-end (e00 RAW path) patches: AE grid, SAP/HIVSHD,
 * SapInOut, ObInteg, shading, MvRawPro, and the rawpipe orchestrator. */

#include "ogate.h"

static void ogate_ae_grid_apply(void *priv, int delta);
static void ogate_sap_all_apply(void *priv, int delta);
static void ogate_sapinout_apply(void *priv, int delta);
static void ogate_obinteg_apply(void *priv, int delta);
static void ogate_shditg_apply(void *priv, int delta);
static void ogate_cshd_apply(void *priv, int delta);
static void ogate_mvraw_apply(void *priv, int delta);
static void ogate_rawpipe_rollback(int did_imgh, int did_ae, int did_timing,
                                 int did_sapall, int did_mvraw, int did_sapio,
                                 int did_obi, int did_shditg, int did_cshd);
static uint8_t og_shditg_ram[OG_SHDITG_LEN] __attribute__((aligned(32)));

int og_ae_applied = 0;
int og_sapall_applied = 0;
int og_mvraw_applied = 0;
int og_sapio_applied = 0;
int og_obi_applied = 0;
int og_shditg_applied = 0;
int og_cshd_applied = 0;
static uint8_t *og_sapio_copy;
static uint8_t *og_obi_copy;
int og_hivtbl_applied = 0;

/* RAW-pipe prerequisites, applied before the readout widens (OutImageSize, AE,
 * SAP/HIVSHD, MvRawPro, SapInOut, ObInteg, mnav, scaler); rolled back on error. */
int ogate_rawpipe_apply(int with_timing) {
  int did_imgh = 0, did_ae = 0, did_timing = 0, did_sapall = 0;
  int did_mvraw = 0, did_sapio = 0, did_obi = 0;
  int did_shditg = 0, did_cshd = 0;

  if (!og_imgh_applied) {
    ogate_imgsize_apply(0, 0);
    if (!og_imgh_applied) {
      ogate_log("rawpipe: aborted - OutImageSize 4120 patch failed\n");
      NotifyBox(4000, "OG: OutImageSize failed");
      return 0;
    }
    did_imgh = 1;
  }
  if (!og_ae_applied) {
    ogate_ae_grid_apply(0, 0);
    if (!og_ae_applied) {
      ogate_log(
          "rawpipe: aborted - AE grid patch failed (preventing Err 70)\n");
      NotifyBox(4000, "OG: AE grid failed");
      goto fail_rollback;
    }
    did_ae = 1;
  }
  if (with_timing && !og_timing_applied) {
    ogate_timing_apply(0, 0);
    if (!og_timing_applied) {
      ogate_log("rawpipe: aborted - timing T0..T6 patch failed\n");
      NotifyBox(4000, "OG: timing failed");
      goto fail_rollback;
    }
    did_timing = 1;
  }
  if (!og_sapall_applied) {
    ogate_sap_all_apply(0, 0);
    if (!og_sapall_applied) {
      ogate_log("rawpipe: aborted - SAP/HIVSHD patch failed\n");
      NotifyBox(4000, "OG: SAP failed");
      goto fail_rollback;
    }
    did_sapall = 1;
  }
  if (!og_mvraw_applied) {
    ogate_mvraw_apply(0, 0);
    if (!og_mvraw_applied) {
      ogate_log("rawpipe: aborted - MvRawPro patch failed\n");
      NotifyBox(4000, "OG: MvRawPro failed");
      goto fail_rollback;
    }
    did_mvraw = 1;
  }
  if (!og_sapio_applied) {
    ogate_sapinout_apply(0, 0);
    if (!og_sapio_applied) {
      ogate_log("rawpipe: aborted - SapInOut patch failed\n");
      NotifyBox(4000, "OG: SapInOut failed");
      goto fail_rollback;
    }
    did_sapio = 1;
  }
  if (!og_obi_applied) {
    ogate_obinteg_apply(0, 0);
    if (!og_obi_applied) {
      ogate_log("rawpipe: aborted - ObInteg patch failed\n");
      NotifyBox(4000, "OG: ObInteg failed");
      goto fail_rollback;
    }
    did_obi = 1;
  }
  if (og_shd_off && !og_shditg_applied) {
    ogate_log("shditg: SKIPPED (ogate.shd_off=1)\n");
    og_shditg_applied = 1;
  }
  if (!og_shditg_applied) {
    ogate_shditg_apply(0, 0);
    if (!og_shditg_applied) {
      ogate_log("rawpipe: aborted - ShadingItg patch failed\n");
      NotifyBox(4000, "OG: ShadingItg failed");
      goto fail_rollback;
    }
    did_shditg = 1;
  }
  if (og_shd_off && !og_cshd_applied) {
    ogate_log("cshd: SKIPPED (ogate.shd_off=1)\n");
    og_cshd_applied = 1;
  }
  if (!og_cshd_applied) {
    ogate_cshd_apply(0, 0);
    if (!og_cshd_applied) {
      ogate_log("rawpipe: aborted - ColorCshd patch failed\n");
      NotifyBox(4000, "OG: ColorCshd failed");
      goto fail_rollback;
    }
    did_cshd = 1;
  }
  if (!og_mnav_applied)
    ogate_mnav_apply(0, 0);
  if (!og_mnav_applied)
    ogate_log("rawpipe: mnav m7 skipped\n");

  og_inh = 1;
  ogate_scaler_upgrade_inh();
  return 1;

fail_rollback:
  ogate_rawpipe_rollback(did_imgh, did_ae, did_timing, did_sapall, did_mvraw,
                       did_sapio, did_obi, did_shditg, did_cshd);
  return 0;
}

static const struct og_ae_cell og_r8_ae_cells[14] = {
    /* AEITGSmt Table 1 e[2] @ 0xE13AB650..0xE13AB68C */
    {0xE13AB654u, 428u, 108u},
    {0xE13AB65Cu, 3360u, 4000u},
    {0xE13AB670u, 210u, 250u},
    {0xE13AB674u, 210u, 250u},
    {0xE13AB678u, 210u, 250u},
    {0xE13AB684u, 420u, 108u},
    {0xE13AB68Cu, 3376u, 4000u},
    /* AEITGSmt Table 3 e[2] @ 0xE13ABCD0..0xE13ABD0C */
    {0xE13ABCD4u, 330u, 26u},
    {0xE13ABCDCu, 3360u, 3968u},
    {0xE13ABCF0u, 210u, 248u},
    {0xE13ABCF4u, 210u, 248u},
    {0xE13ABCF8u, 210u, 248u},
    {0xE13ABD04u, 422u, 110u},
    {0xE13ABD0Cu, 3372u, 3996u},
};

static uint32_t og_ae_paddrs[14];
static int og_ae_np;

static void ogate_ae_grid_apply(void *priv, int delta) {
  char b[160];
  int rc, rc_res = 0;

  (void)priv;
  (void)delta;
  if (og_ae_applied) {
    NotifyBox(2500, "OG: AE grid already patched");
    return;
  }
  rc = ogate_apply_cells(og_r8_ae_cells, 14, "ogate AE 3:2 grid", og_ae_paddrs,
                         &og_ae_np, &rc_res, 0);
  snprintf(b, sizeof(b),
           "aegrid apply n=14 (%d slots) rc_res=%d rc=%d winH=%d\n", og_ae_np,
           rc_res, rc, (int)*(volatile uint32_t *)(uintptr_t)0xE13AB68Cu);
  ogate_log(b);
  if (rc == E_PATCH_OK)
    og_ae_applied = 1;
}

/* Patch #17 (Dot 1 — R6 #4 SAP input + #5 SAP Stages 1/2/6/8 + HIVSHD):
 * All 24 words lie on 0xE1F60000 (0xE1F61F2C..0xE1F64AB4, already remapped by
 * imgsize): 10 SAP (6192,3496) tables x 2 slots (6 & 13) + 4 HIVSHD VOFF knot
 * counts. */
static const struct og_ae_cell og_r8_sapall_cells[24] = {
    {0xE1F61F2Cu, 3496u, 4120u},
    {0xE1F61F9Cu, 3496u, 4120u}, /* DfmkParam 1 */
    {0xE1F620F4u, 3496u, 4120u},
    {0xE1F62164u, 3496u, 4120u}, /* DfmkParam 2 */
    {0xE1F624F0u, 3496u, 4120u},
    {0xE1F62560u, 3496u, 4120u}, /* DfmkParam 3 */
    {0xE1F62628u, 3496u, 4120u},
    {0xE1F62698u, 3496u, 4120u}, /* ChgainParam 1 */
    {0xE1F62950u, 3496u, 4120u},
    {0xE1F629C0u, 3496u, 4120u}, /* ChgainParam 2 */
    {0xE1F634C0u, 3496u, 4120u},
    {0xE1F63530u, 3496u, 4120u}, /* HivshdParam */
    {0xE1F63718u, 3496u, 4120u},
    {0xE1F63788u, 3496u, 4120u}, /* Exte_1Param 1 */
    {0xE1F64618u, 3496u, 4120u},
    {0xE1F64688u, 3496u, 4120u}, /* Exte_1Param 2 */
    {0xE1F64908u, 3496u, 4120u},
    {0xE1F64978u, 3496u, 4120u}, /* DsintegPath */
    {0xE1F64A44u, 3496u, 4120u},
    {0xE1F64AB4u, 3496u, 4120u}, /* OrbitParam */
    {0xE1F631B8u, 224u, 264u},
    {0xE1F631D4u, 224u, 264u}, /* HIVSHD VOFF tbl 1 */
    {0xE1F6330Cu, 224u, 264u},
    {0xE1F63328u, 224u, 264u}, /* HIVSHD VIR  tbl 2 */
};

static const struct og_ae_cell og_r8_defmk_cells[3] = {
    {0xE1F61B0Cu, 3496u, 4120u}, /* DefMk2 id=15 H1 */
    {0xE1F61B10u, 3496u, 4120u}, /* DefMk2 id=15 H2 */
    {0xE1F61B14u, 312u, 0u},     /* DefMk2 id=15 yCrop */
};

/* Patch #17b: HIVSHD LvVOffset/VIR lookups for rows 6 and 13 use the 3:2
 * 264-entry tables, which removes the purple stripe at y=2227. */
static const struct og_ae_cell og_r8_hivshd_tbl_cells[4] = {
    {0xE0615008u, 0x0E06F002u,
     0x0E14F002u}, /* LvVOffset TBB row6:  0x06 -> 0x14 (264-knot 3:2) */
    {0xE0615010u, 0x090E0614u,
     0x090E1414u}, /* LvVOffset TBB row13: 0x06 -> 0x14 (264-knot 3:2) */
    {0xE0615134u, 0x0D06F002u,
     0x0D13F002u}, /* VIR       TBB row6:  0x06 -> 0x13 (264-knot 3:2) */
    {0xE061513Cu, 0x080D0613u,
     0x080D1313u}, /* VIR       TBB row13: 0x06 -> 0x13 (264-knot 3:2) */
};

static uint32_t og_sapall_paddrs[26];
static int og_sapall_np;
static uint32_t og_hivtbl_paddrs[4];
static int og_hivtbl_np;
static int og_orbit_ram_patched;

static void ogate_orbit_ram_revert(void) {
  if (!og_orbit_ram_patched)
    return;
  *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL0 = OG_ORBIT_STOCK_SZ;
  *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL1 = OG_ORBIT_STOCK_SZ;
  ogate_clean_ram_range(OG_ORBIT_RAM_REG0, 0x20u);
  og_orbit_ram_patched = 0;
}

static void ogate_sap_all_apply(void *priv, int delta) {
  char b[180];
  int rc, rc2, rc3, rc_res = 0, rc_res2 = 0, rc_res3 = 0, def_n = 0;

  (void)priv;
  (void)delta;
  if (og_sapall_applied)
    return;
  rc = ogate_apply_cells(og_r8_sapall_cells, 24, "ogate SAP/HIVSHD 3:2",
                         og_sapall_paddrs, &og_sapall_np, &rc_res, 0);
  if (rc != E_PATCH_OK) {
    snprintf(b, sizeof(b), "sapall apply n=24 failed rc_res=%d rc=%d\n", rc_res,
             rc);
    ogate_log(b);
    return;
  }
  rc2 = ogate_apply_cells(og_r8_defmk_cells, 3, "ogate DefMk2 3:2",
                          &og_sapall_paddrs[og_sapall_np], &def_n, &rc_res2, 0);
  if (rc2 != E_PATCH_OK) {
    snprintf(b, sizeof(b), "sapall DefMk2 failed rc_res=%d rc=%d\n", rc_res2,
             rc2);
    ogate_log(b);
    ogate_unpatch_addrs(og_sapall_paddrs, og_sapall_np);
    og_sapall_np = 0;
    return;
  }
  og_sapall_np += def_n;
  if (!og_hivtbl_applied) {
    rc3 = ogate_apply_cells(og_r8_hivshd_tbl_cells, 4,
                            "ogate HIVSHD 3:2 VOFF/VIR", og_hivtbl_paddrs,
                            &og_hivtbl_np, &rc_res3, 1);
    if (rc3 != E_PATCH_OK) {
      snprintf(b, sizeof(b), "sapall HIVSHD tbl failed rc_res=%d rc=%d\n",
               rc_res3, rc3);
      ogate_log(b);
      ogate_unpatch_addrs(og_sapall_paddrs, og_sapall_np);
      og_sapall_np = 0;
      return;
    }
    og_hivtbl_applied = 1;
  }
  og_sapall_applied = 1;
  snprintf(b, sizeof(b),
           "sapall apply n=27 (%d slots) rc_res=%d rc=%d hiv=%d "
           "hivtbl=(0x%08X,0x%08X)\n",
           og_sapall_np, rc_res2, rc2,
           (int)*(volatile uint32_t *)(uintptr_t)0xE1F631B8u,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE0615010u,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE061513Cu);
  ogate_log(b);
  {
    uint32_t r0 = *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_REG0;
    uint32_t v0 = *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL0;
    uint32_t r1 = *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_REG1;
    uint32_t v1 = *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL1;
    if (r0 == 0xD24148C8u && v0 == OG_ORBIT_STOCK_SZ && r1 == 0xD24148D0u &&
        v1 == OG_ORBIT_STOCK_SZ) {
      *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL0 = OG_ORBIT_FULL_SZ;
      *(volatile uint32_t *)(uintptr_t)OG_ORBIT_RAM_VAL1 = OG_ORBIT_FULL_SZ;
      ogate_clean_ram_range(OG_ORBIT_RAM_REG0, 0x20u);
      og_orbit_ram_patched = 1;
      ogate_log(
          "orbit ram @0x000226A0/B0: 0x0DA7182F -> 0x1017182F (4120 rows)\n");
    } else {
      snprintf(b, sizeof(b), "orbit ram skip: r0=0x%08X v0=0x%08X v1=0x%08X\n",
               (unsigned)r0, (unsigned)v0, (unsigned)v1);
      ogate_log(b);
    }
  }
}

static void ogate_sapinout_apply(void *priv, int delta) {
  char b[160];
  uint32_t i, hits = 0, base_dst0, base_dst1;
  int applied0 = 0, applied1 = 0;

  (void)priv;
  (void)delta;
  if (og_sapio_applied)
    return;
  if (!og_sapio_copy)
    og_sapio_copy = malloc(OG_SAPIO_LEN * 2u);
  if (!og_sapio_copy) {
    ogate_log("sapio: malloc failed\n");
    return;
  }

  base_dst0 = (uint32_t)(uintptr_t)og_sapio_copy;
  base_dst1 = base_dst0 + OG_SAPIO_LEN;
  memcpy(og_sapio_copy, (const void *)(uintptr_t)OG_SAPIO_TBL, OG_SAPIO_LEN);
  memcpy(og_sapio_copy + OG_SAPIO_LEN, (const void *)(uintptr_t)OG_SAPIO1_TBL,
         OG_SAPIO_LEN);
  for (i = 0; i < OG_SAPIO_CNT; i++) {
    uint32_t *w0 = (uint32_t *)(void *)(og_sapio_copy + i * 12u);
    uint32_t *w1 = (uint32_t *)(void *)(og_sapio_copy + OG_SAPIO_LEN + i * 12u);
    if (w0[1] == 6048u && w0[2] == 3388u) {
      if (w1[1] != 1004u || w1[2] != 564u) {
        snprintf(b, sizeof(b), "sapio: tbl1[%d] mismatch %dx%d\n", (int)i,
                 (int)w1[1], (int)w1[2]);
        ogate_log(b);
        return;
      }
      w0[2] = 4020u;
      w1[2] = 668u;
      hits++;
    }
  }
  if (hits != 14u) {
    snprintf(b, sizeof(b), "sapio: expected 14 hits, got %d\n", (int)hits);
    ogate_log(b);
    return;
  }
  ogate_clean_ram_range(base_dst0, OG_SAPIO_LEN * 2u);
  ogate_apply_lit_patch(OG_SAPIO_LIT, OG_SAPIO_TBL, base_dst0,
                        "ogate SapInOut tbl0 3:2", "sapio0", &applied0);
  if (!applied0)
    return;
  ogate_apply_lit_patch(OG_SAPIO1_LIT, OG_SAPIO1_TBL, base_dst1,
                        "ogate SapInOut tbl1 3:2", "sapio1", &applied1);
  if (!applied1) {
    unpatch_memory((uintptr_t)OG_SAPIO_LIT);
    return;
  }
  og_sapio_applied = 1;
}

static void ogate_obinteg_apply(void *priv, int delta) {
  char b[160];
  uint32_t i, hits = 0, base_dst;

  (void)priv;
  (void)delta;
  if (og_obi_applied)
    return;
  if (!og_obi_copy)
    og_obi_copy = malloc(OG_OBI_LEN);
  if (!og_obi_copy) {
    ogate_log("obi: malloc failed\n");
    return;
  }

  base_dst = (uint32_t)(uintptr_t)og_obi_copy;
  memcpy(og_obi_copy, (const void *)(uintptr_t)OG_OBI_TBL, OG_OBI_LEN);
  for (i = 0; i < OG_OBI_CNT; i++) {
    uint32_t *w = (uint32_t *)(void *)(og_obi_copy + i * 8u);
    if (w[0] == 6024u && w[1] == 3388u) {
      w[1] = 4020u;
      hits++;
    }
  }
  if (hits != 15u) {
    snprintf(b, sizeof(b), "obi: expected 15 hits, got %d\n", (int)hits);
    ogate_log(b);
    return;
  }
  ogate_clean_ram_range(base_dst, OG_OBI_LEN);
  ogate_apply_lit_patch(OG_OBI_LIT, OG_OBI_TBL, base_dst,
                        "ogate ObInteg 3:2 table", "obi", &og_obi_applied);
}

static void ogate_shditg_apply(void *priv, int delta) {
  static const uint32_t rec_ofs[2] = {0xC8u, 0x3D8u};
  char b[160];
  int i;

  (void)priv;
  (void)delta;
  if (og_shditg_applied)
    return;
  memcpy(og_shditg_ram, (const void *)(uintptr_t)OG_SHDITG_BASE, OG_SHDITG_LEN);
  for (i = 0; i < 2; i++) {
    uint32_t *r = (uint32_t *)(void *)(og_shditg_ram + rec_ofs[i]);
    /* h below 4020 would ask for fewer tile rows than the stock 3:2 record.
     */
    uint32_t h =
        (og_shd_h >= 4020 && og_shd_h <= 4400) ? (uint32_t)og_shd_h : 4020u;
    uint32_t tiles =
        (h - 8u + 15u) / 16u; /* 4020 -> 251 (0xFB); 4120 -> 257 (0x101) */
    uint32_t blk = (tiles + 15u) / 16u; /* 251 -> 16; 257 -> 17 */
    uint32_t pad = blk * 16u - tiles;   /* 16*16-251 = 5; 17*16-257 = 15      */
    if (r[0] != 6024u || r[1] != 3388u || r[4] != 6008u || r[5] != 3380u ||
        r[11] != 6024u || r[12] != 3388u || r[20] != 0x00D40002u ||
        r[24] != 0x000E0008u || r[25] != 0x000C0000u) {
      snprintf(b, sizeof(b), "shditg: rec[%d] stock mismatch (%dx%d)\n", i,
               (int)r[0], (int)r[1]);
      ogate_log(b);
      return;
    }
    r[1] = h;
    r[5] = h - 8u; /* stock: 3388 -> 3380, i.e. h-8 */
    r[12] = h;
    r[20] = (tiles << 16) | 2u;
    r[24] = (blk << 16) | 8u;
    r[25] = (pad << 16);
    /* Anchor: only at the default height, where the formula must reproduce
     * the 4020 header exactly - a mismatch there means the derivation is
     * wrong and the patch would change behaviour nobody asked about. */
    if (h == 4020u && (r[24] != 0x00100008u || r[25] != 0x00050000u)) {
      snprintf(b, sizeof(b),
               "shditg: rec[%d] header mismatch r24=0x%08X r25=0x%08X - "
               "refusing\n",
               i, (unsigned)r[24], (unsigned)r[25]);
      ogate_log(b);
      return;
    }
  }
  {
    const uint32_t *r0 =
        (const uint32_t *)(const void *)(og_shditg_ram + rec_ofs[0]);
    snprintf(b, sizeof(b), "shditg: h=%d r20=0x%08X r24=0x%08X r25=0x%08X\n",
             (int)r0[1], (unsigned)r0[20], (unsigned)r0[24], (unsigned)r0[25]);
    ogate_log(b);
  }
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_shditg_ram, OG_SHDITG_LEN);
  ogate_apply_lit_patch(
      OG_SHDITG_LIT, OG_SHDITG_BASE, (uint32_t)(uintptr_t)og_shditg_ram,
      "ogate PprchMvShadingItg 3:2", "shditg", &og_shditg_applied);
}

/* Patch #24 (EColor::ColorCshd.c @ 0xE1F72518): update 16:9 record 6024x3388
 * yOff=102 -> 6024x4020 yOff=98 (matching Canon's 3:2 record @ 0xE1F7241C).
 */
static struct og_ae_cell og_r8_cshd_cells[2] = {
    {0xE1F7251Cu, 3388u,
     4020u}, /* value replaced by ogate.shd_h at apply time */
    {0xE1F7252Cu, 102u, 98u},
};

static uint32_t og_cshd_paddrs[2];
static int og_cshd_np;

static void ogate_cshd_apply(void *priv, int delta) {
  char b[160];
  int rc, rc_res = 0;

  (void)priv;
  (void)delta;
  if (og_cshd_applied)
    return;
  {
    uint32_t h =
        (og_shd_h >= 4020 && og_shd_h <= 4400) ? (uint32_t)og_shd_h : 4020u;
    og_r8_cshd_cells[0].val = h;
    rc = ogate_apply_cells(og_r8_cshd_cells, 2, "ogate ColorCshd 3:2",
                           og_cshd_paddrs, &og_cshd_np, &rc_res, 0);
  }
  snprintf(b, sizeof(b), "cshd apply n=2 (%d slots) rc_res=%d rc=%d h=%d\n",
           og_cshd_np, rc_res, rc,
           (int)*(volatile uint32_t *)(uintptr_t)0xE1F7251Cu);
  ogate_log(b);
  if (rc == E_PATCH_OK)
    og_cshd_applied = 1;
}

static void ogate_rawpipe_rollback(int did_imgh, int did_ae, int did_timing,
                                 int did_sapall, int did_mvraw, int did_sapio,
                                 int did_obi, int did_shditg, int did_cshd) {
  if (did_cshd) {
    ogate_unpatch_addrs(og_cshd_paddrs, og_cshd_np);
    og_cshd_np = 0;
    og_cshd_applied = 0;
  }
  if (did_shditg) {
    unpatch_memory((uintptr_t)OG_SHDITG_LIT);
    og_shditg_applied = 0;
  }
  if (did_obi) {
    unpatch_memory((uintptr_t)OG_OBI_LIT);
    og_obi_applied = 0;
  }
  if (did_sapio) {
    unpatch_memory((uintptr_t)OG_SAPIO1_LIT);
    unpatch_memory((uintptr_t)OG_SAPIO_LIT);
    og_sapio_applied = 0;
  }
  if (did_mvraw) {
    unpatch_memory((uintptr_t)OG_MVRAW_LIT);
    og_mvraw_applied = 0;
  }
  if (did_sapall) {
    if (og_hivtbl_applied) {
      ogate_unpatch_addrs(og_hivtbl_paddrs, og_hivtbl_np);
      og_hivtbl_np = 0;
      og_hivtbl_applied = 0;
    }
    ogate_orbit_ram_revert();
    ogate_unpatch_addrs(og_sapall_paddrs, og_sapall_np);
    og_sapall_np = 0;
    og_sapall_applied = 0;
  }
  if (did_timing) {
    ogate_unpatch_addrs(og_timing_paddrs, og_timing_np);
    og_timing_np = 0;
    og_timing_applied = 0;
  }
  if (did_ae) {
    ogate_unpatch_addrs(og_ae_paddrs, og_ae_np);
    og_ae_np = 0;
    og_ae_applied = 0;
  }
  if (did_imgh) {
    unpatch_memory((uintptr_t)OG_IMGH_COL6_ADDR);
    unpatch_memory((uintptr_t)OG_IMGH_COL13_ADDR);
    og_imgh_applied = 0;
  }
}

static uint8_t *og_mvraw_copy;

static void ogate_mvraw_apply(void *priv, int delta) {
  static const uint32_t recs[3] = {0xE2243C8Cu, 0xE2243F98u, 0xE224409Cu};
  static const uint32_t stg2_recs[2] = {0xE2243C8Cu, 0xE224409Cu};
  static const uint32_t side_recs[2] = {0xE22452E4u, 0xE22453F8u};
  static const struct og_cmos_cell edits[11] = {
      {0x20u, 3496u, 4120u}, {0x3Cu, 102u, 98u},    {0x44u, 3388u, 4020u},
      {0x4Cu, 1796u, 2108u}, {0x5Cu, 3496u, 4120u}, {0x68u, 102u, 98u},
      {0x70u, 3388u, 4020u}, {0x80u, 3388u, 4020u}, {0x88u, 1694u, 2010u},
      {0xA0u, 3387u, 4019u}, {0xB0u, 3388u, 4020u},
  };
  static const struct og_cmos_cell stg2_edits[11] = {
      {0xB8u, 1u, 0u},
      {0xC0u, 3384u, 4020u},
      {0xC8u, 2u, 1u},
      {0xD0u, 2u, 1u},
      {0xD8u, 0x00020003u, 0x00010003u},
      {0xDCu, 0x00030004u, 0x00030002u},
      {0xE0u, 1u, 3u},
      {0xE4u, 4016u, 2008u},
      {0xE8u, 2256u, 1340u},
      {0xF4u, 4016u, 2008u},
      {0xF8u, 2256u, 1340u},
  };
  static const struct og_cmos_cell sub2_edits[11] = {
      {0x1Cu, 4015u, 2007u},
      {0x20u, 2255u, 1339u},
      {0x28u, 0u, 2u},
      {0x2Cu, 4016u, 2008u},
      {0x30u, 2256u, 1336u},
      {0x44u, 2007u, 1003u},
      {0x48u, 1127u, 667u},
      {0x54u, 2008u, 1004u},
      {0x58u, 1128u, 668u},
      {0x5Cu, 0x020F0202u, 0x010F0101u},
      {0x60u, 0x0A010201u, 0x00010101u},
  };
  char b[180];
  uint32_t base_dst, o;
  int r, e;

  (void)priv;
  (void)delta;
  if (og_mvraw_applied)
    return;
  if (!og_mvraw_copy)
    og_mvraw_copy = malloc(OG_MVRAW_LEN);
  if (!og_mvraw_copy) {
    ogate_log("mvraw: malloc failed\n");
    return;
  }

  base_dst = (uint32_t)(uintptr_t)og_mvraw_copy;
  memcpy(og_mvraw_copy, (const void *)(uintptr_t)OG_MVRAW_LO, OG_MVRAW_LEN);
  for (o = 0; o < OG_MVRAW_LEN; o += 4u) {
    uint32_t *w = (uint32_t *)(void *)(og_mvraw_copy + o);
    if (*w >= OG_MVRAW_LO && *w < OG_MVRAW_HI)
      *w = (*w - OG_MVRAW_LO) + base_dst;
  }

  for (r = 0; r < 3; r++) {
    for (e = 0; e < 11; e++) {
      uint32_t *w =
          (uint32_t *)(void *)(og_mvraw_copy +
                               (recs[r] + edits[e].off - OG_MVRAW_LO));
      if (*w != edits[e].stock) {
        snprintf(b, sizeof(b), "mvraw: rec[%d]+0x%02X is %d not %d\n", r,
                 (unsigned)edits[e].off, (int)*w, (int)edits[e].stock);
        ogate_log(b);
        return;
      }
      *w = edits[e].val;
    }
  }
  for (r = 0; r < 2; r++) {
    for (e = 0; e < 11; e++) {
      uint32_t *w = (uint32_t *)(void *)(og_mvraw_copy +
                                         (stg2_recs[r] + stg2_edits[e].off -
                                          OG_MVRAW_LO));
      if (*w != stg2_edits[e].stock) {
        snprintf(b, sizeof(b), "mvraw: stg2[%d]+0x%02X is %d not %d\n", r,
                 (unsigned)stg2_edits[e].off, (int)*w,
                 (int)stg2_edits[e].stock);
        ogate_log(b);
        return;
      }
      *w = stg2_edits[e].val;
    }
  }
  for (e = 0; e < 11; e++) {
    uint32_t *w =
        (uint32_t *)(void *)(og_mvraw_copy +
                             (0xE2245A70u + sub2_edits[e].off - OG_MVRAW_LO));
    if (*w != sub2_edits[e].stock) {
      snprintf(b, sizeof(b), "mvraw: sub2+0x%02X is %d not %d\n",
               (unsigned)sub2_edits[e].off, (int)*w, (int)sub2_edits[e].stock);
      ogate_log(b);
      return;
    }
    *w = sub2_edits[e].val;
  }
  for (r = 0; r < 2; r++) {
    uint32_t *w =
        (uint32_t *)(void *)(og_mvraw_copy + (side_recs[r] - OG_MVRAW_LO));
    if (w[0x10u / 4u] != 7u || w[0x14u / 4u] != 6016u ||
        w[0x18u / 4u] != 3374u) {
      snprintf(b, sizeof(b), "mvraw: side[%d] mismatch y=%d %dx%d\n", r,
               (int)w[4], (int)w[5], (int)w[6]);
      ogate_log(b);
      return;
    }
    w[0x10u / 4u] = 323u;
  }

  ogate_clean_ram_range(base_dst, OG_MVRAW_LEN);
  ogate_apply_lit_patch(OG_MVRAW_LIT, OG_MVRAW_LO, base_dst,
                        "ogate MvRawPro 3:2 table", "mvraw", &og_mvraw_applied);
}

/* Undo the cshd patches; returns 1 if anything was reverted. */
int ogate_cshd_revert(void) {
  if (!og_cshd_applied)
    return 0;
  ogate_unpatch_addrs(og_cshd_paddrs, og_cshd_np);
  og_cshd_np = 0;
  og_cshd_applied = 0;
  ogate_log("revert cshd done\n");
  return 1;
}

/* Undo the shditg patches; returns 1 if anything was reverted. */
int ogate_shditg_revert(void) {
  if (!og_shditg_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_SHDITG_LIT);
  og_shditg_applied = 0;
  ogate_log("revert shditg done\n");
  return 1;
}

/* Undo the obi patches; returns 1 if anything was reverted. */
int ogate_obi_revert(void) {
  if (!og_obi_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_OBI_LIT);
  og_obi_applied = 0;
  ogate_log("revert obi done\n");
  return 1;
}

/* Undo the sapio patches; returns 1 if anything was reverted. */
int ogate_sapio_revert(void) {
  if (!og_sapio_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_SAPIO1_LIT);
  unpatch_memory((uintptr_t)OG_SAPIO_LIT);
  og_sapio_applied = 0;
  ogate_log("revert sapio done\n");
  return 1;
}

/* Undo the mvraw patches; returns 1 if anything was reverted. */
int ogate_mvraw_revert(void) {
  if (!og_mvraw_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_MVRAW_LIT);
  og_mvraw_applied = 0;
  ogate_log("revert mvraw done\n");
  return 1;
}

/* Undo the hivtbl patches; returns 1 if anything was reverted. */
int ogate_hivtbl_revert(void) {
  if (!og_hivtbl_applied)
    return 0;
  ogate_unpatch_addrs(og_hivtbl_paddrs, og_hivtbl_np);
  og_hivtbl_np = 0;
  og_hivtbl_applied = 0;
  ogate_log("revert hivtbl done\n");
  return 1;
}

/* Undo the sapall patches; returns 1 if anything was reverted. */
int ogate_sapall_revert(void) {
  if (!og_sapall_applied)
    return 0;
  ogate_orbit_ram_revert();
  ogate_unpatch_addrs(og_sapall_paddrs, og_sapall_np);
  og_sapall_np = 0;
  og_sapall_applied = 0;
  ogate_log("revert sapall done\n");
  return 1;
}

/* Undo the ae patches; returns 1 if anything was reverted. */
int ogate_ae_revert(void) {
  if (!og_ae_applied)
    return 0;
  ogate_unpatch_addrs(og_ae_paddrs, og_ae_np);
  og_ae_np = 0;
  og_ae_applied = 0;
  ogate_log("revert aegrid done\n");
  return 1;
}

/* ogate: sensor readout: vsize, timing, slot remap, sensor blobs, AE grid, shading. */

#include "ogate.h"

static int ogate_aspect_read(void);
static int ogate_rawpipe_apply(int with_timing);
static void ogate_ae_grid_apply(void *priv, int delta);
static void ogate_timing_apply(void *priv, int delta);
static void ogate_hivshd_bypass_apply(void);
static void ogate_sap_all_apply(void *priv, int delta);
static void ogate_sapinout_apply(void *priv, int delta);
static void ogate_obinteg_apply(void *priv, int delta);
static void ogate_shditg_apply(void *priv, int delta);
static void ogate_cshd_apply(void *priv, int delta);
static void ogate_sblob_rollback(int did_imgh, int did_ae, int did_timing,
                                 int did_sapall, int did_mvraw, int did_sapio,
                                 int did_obi, int did_shditg, int did_cshd);
static int ogate_is_row13_mode(uint32_t m);
static int ogate_is_row6_mode(uint32_t m);
static uint32_t ogate_patch_dafcap_table(uint32_t rom_base, uint32_t *dst,
                                         uint32_t cnt);
static void ogate_slot_remap_apply(void *priv, int delta);

char ogate_msg[64] = "idle";

/* Returns the live aspect value, or -1 when the property is absent. */
static int ogate_aspect_read(void) {
  void *ptr = 0;
  uint32_t len = 0;
  int rc = ogate_prop_get(OG_PROP_IMAGE_ASPECT, &ptr, &len);
  if (rc != 0 || !ptr || len < 4)
    return -1;
  return (int)(*(volatile uint32_t *)((uint32_t)ptr & ~0x40000000u));
}

void ogate_aspect_test(void *priv, int delta) {
  char b[200];
  int before = ogate_aspect_read();
  int want = og_aspect;
  int after;
  typedef int (*set_t)(int *);
  int vr;

  (void)priv;
  (void)delta;
  if (want < 0 || want > 15) {
    snprintf(ogate_msg, sizeof(ogate_msg), "aspect %d out of 0..15", want);
    return;
  }
  vr = ((set_t)(OG_FN_LV_SET_MULTI_ASPECT | 1u))(&want);
  after = ogate_aspect_read();
  snprintf(b, sizeof(b), "aspect: before=%d want=%d returned=%d after=%d\n",
           before, want, vr, after);
  ogate_log(b);
  snprintf(ogate_msg, sizeof(ogate_msg), "aspect %d -> %d", before, after);
}

int og_imgh_applied;

void ogate_imgsize_apply(void *priv, int delta) {
  struct patch p[2];
  char b[220];
  uint32_t h6, h13;
  int rc, rc_res, n = 0;

  (void)priv;
  (void)delta;
  if (og_imgh_applied) {
    NotifyBox(2500, "OG: image size already patched");
    return;
  }
  ogate_mode_line();

  h6 = *(volatile uint32_t *)(uintptr_t)OG_IMGH_COL6_ADDR;
  h13 = *(volatile uint32_t *)(uintptr_t)OG_IMGH_COL13_ADDR;
  snprintf(b, sizeof(b),
           "imgsize stock: col6=0x%08X col13=0x%08X (want 0x%08X)\n",
           (unsigned)h6, (unsigned)h13, (unsigned)OG_IMGH_STOCK);
  ogate_log(b);

  memset(p, 0, sizeof(p));
  if (h6 == OG_IMGH_STOCK) {
    p[n].addr = (uint8_t *)(uintptr_t)OG_IMGH_COL6_ADDR;
    p[n].old_value = OG_IMGH_STOCK;
    p[n].new_value = OG_IMGH_FULL;
    p[n].size = 4;
    p[n].is_instruction = 0;
    p[n].keep_rom_memtype = 1;
    p[n].description = "ogate OutImageSize col6 full height";
    n++;
  }
  if (h13 == OG_IMGH_STOCK) {
    p[n].addr = (uint8_t *)(uintptr_t)OG_IMGH_COL13_ADDR;
    p[n].old_value = OG_IMGH_STOCK;
    p[n].new_value = OG_IMGH_FULL;
    p[n].size = 4;
    p[n].is_instruction = 0;
    p[n].keep_rom_memtype = 1;
    p[n].description = "ogate OutImageSize col13 full height";
    n++;
  }
  if (n == 0) {
    ogate_log("imgsize: no word was stock - refused\n");
    NotifyBox(4000, "OG imgsize: words not stock");
    return;
  }

  rc_res = mmu_reserve_pages_for_patches(p, (unsigned)n);
  rc = apply_patches(p, (unsigned)n);
  snprintf(b, sizeof(b),
           "imgsize apply n=%d rc_res=%d rc=%d now: 0x%08X 0x%08X\n", n, rc_res,
           rc, (unsigned)*(volatile uint32_t *)(uintptr_t)OG_IMGH_COL6_ADDR,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_IMGH_COL13_ADDR);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_imgh_applied = 1;
    NotifyBox(4000, "OG imgsize: %d word(s) -> %d", n, (int)OG_IMGH_FULL);
  } else {
    NotifyBox(3500, "OG imgsize failed rc=0x%x", (unsigned)rc);
  }
}

int og_senwin_applied;

void ogate_senwin_apply(void *priv, int delta) {
  struct patch p[2];
  char b[220];
  uint32_t w1, w2;
  int rc, rc_res, n = 0;

  (void)priv;
  (void)delta;
  if (og_senwin_applied) {
    NotifyBox(2500, "OG: sensor window already patched");
    return;
  }
  ogate_mode_line();

  w1 = *(volatile uint32_t *)(uintptr_t)OG_SENWIN_W1_ADDR;
  w2 = *(volatile uint32_t *)(uintptr_t)OG_SENWIN_W2_ADDR;
  snprintf(b, sizeof(b),
           "senwin stock: w1=0x%08X w2=0x%08X (want 0x%08X/0x%08X)\n",
           (unsigned)w1, (unsigned)w2, (unsigned)OG_SENWIN_W1_OLD,
           (unsigned)OG_SENWIN_W2_OLD);
  ogate_log(b);

  memset(p, 0, sizeof(p));
  if (w1 == OG_SENWIN_W1_OLD) {
    p[n].addr = (uint8_t *)(uintptr_t)OG_SENWIN_W1_ADDR;
    p[n].old_value = OG_SENWIN_W1_OLD;
    p[n].new_value = OG_SENWIN_W1_NEW;
    p[n].size = 4;
    p[n].keep_rom_memtype = 1;
    p[n].description = "ogate sensor window w1 3368->4000";
    n++;
  }
  if (w2 == OG_SENWIN_W2_OLD) {
    p[n].addr = (uint8_t *)(uintptr_t)OG_SENWIN_W2_ADDR;
    p[n].old_value = OG_SENWIN_W2_OLD;
    p[n].new_value = OG_SENWIN_W2_NEW;
    p[n].size = 4;
    p[n].keep_rom_memtype = 1;
    p[n].description = "ogate sensor window w2 3368->4000";
    n++;
  }
  if (n == 0) {
    ogate_log("senwin: no word was stock - refused\n");
    NotifyBox(4000, "OG senwin: words not stock");
    return;
  }

  rc_res = mmu_reserve_pages_for_patches(p, (unsigned)n);
  rc = apply_patches(p, (unsigned)n);
  snprintf(b, sizeof(b),
           "senwin apply n=%d rc_res=%d rc=%d now: 0x%08X 0x%08X\n", n, rc_res,
           rc, (unsigned)*(volatile uint32_t *)(uintptr_t)OG_SENWIN_W1_ADDR,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_SENWIN_W2_ADDR);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_senwin_applied = 1;
    NotifyBox(4000, "OG senwin: %d word(s) -> 4000 rows", n);
  } else {
    NotifyBox(3500, "OG senwin failed rc=0x%x", (unsigned)rc);
  }
}

void ogate_apply(void *priv, int delta) {
  struct patch p;
  char b[256];
  int before, after, rc, rc_res;
  uint32_t enc = ogate_encode_movw(4u, (uint32_t)og_value);
  (void)priv;
  (void)delta;

  if (og_applied) {
    NotifyBox(2500, "OG: already applied (reboot to clear)");
    return;
  }
  if (enc == 0 || (enc & 0xFFFF) != (0xF240u | (((og_value >> 11) & 1) << 10) |
                                     ((og_value >> 12) & 0xF))) {
    NotifyBox(3000, "OG: value 0x%x not encodable", og_value);
    return;
  }

  ogate_mode_line();
  before = ogate_vsize(2, 6);

  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)OG_INSN_ADDR;
  p.old_value = OG_INSN_OLD;
  p.new_value = enc;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "ogate vsize constant";

  rc_res = mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  after = ogate_vsize(2, 6);

  snprintf(b, sizeof(b),
           "apply rc_res=%d rc=%d old_insn=0x%08X new_insn=0x%08X target=%d "
           "vsize %d -> %d irqoff=%dus\n",
           rc_res, rc, (unsigned)OG_INSN_OLD, (unsigned)enc, og_value, before,
           after, (int)mmu_patch_max_irqoff_us);
  ogate_log(b);

  if (rc == E_PATCH_OK) {
    og_applied = 1;
    snprintf(ogate_msg, sizeof(ogate_msg), "on (%d -> %d)", before, after);
    NotifyBox(4000, "OG vsize: %d -> %d\n(reboot to clear)", before, after);
  } else {
    snprintf(ogate_msg, sizeof(ogate_msg), "fail rc=%d", rc);
    NotifyBox(3500, "OG patch failed rc=0x%x", (unsigned)rc);
  }
}

uint32_t og_tbl_paddrs[OG_TBL_COUNT];

int og_tbl_np;

void ogate_table_apply(void *priv, int delta) {
  struct og_ae_cell cells[OG_TBL_COUNT];
  char b[256];
  int i, rc, rc_res = 0, row_count = 0;
  (void)priv;
  (void)delta;

  if (og_tbl_applied) {
    NotifyBox(2500, "OG: table already patched");
    return;
  }

  ogate_mode_line();
  /* The menu clamps og_th to 480..4320, but a hand-written OGATE.CFG (or a file
   * from an older build) is not clamped: writing an absurd height into the
   * 3840x2160 records would corrupt the size table. Clamp before use. */
  if (og_th < 480 || og_th > 4320) {
    int clamped = og_th < 480 ? 480 : 4320;
    snprintf(b, sizeof(b),
             "table: ogate.th=%d out of 480..4320, clamped to %d\n", og_th,
             clamped);
    ogate_log(b);
    og_th = clamped;
  }
  memset(cells, 0, sizeof(cells));
  /* A hardware run left ogate.rec = 0 in ML/SETTINGS/ogate.cfg, which aborted
   * the whole 4K table patch ("out of range 7..13") even though the user asked
   * for all seven records. Anything outside the record window now means "all".
   */
  if (og_rec != -1 && (og_rec < (int)OG_TBL_FIRST ||
                       og_rec >= (int)(OG_TBL_FIRST + OG_TBL_COUNT))) {
    ogate_log("table: ogate.rec outside 7..13, treating as all (-1)\n");
    og_rec = -1;
  }
  for (i = 0; i < OG_TBL_COUNT; i++) {
    uint32_t rec = OG_TBL_BASE + (uint32_t)(OG_TBL_FIRST + i) * OG_TBL_STRIDE;
    if (og_rec != -1 && (int)(OG_TBL_FIRST + i) != og_rec) {
      snprintf(b, sizeof(b), "table: skip rec[%d] (ogate.rec=%d)\n",
               OG_TBL_FIRST + i, og_rec);
      ogate_log(b);
      continue;
    }
    uint32_t h = *(volatile uint32_t *)(rec + 4);
    /* Never write a record whose height is not the stock 2160: a second
     * apply, a different firmware or a half-reverted table must not be
     * silently overwritten. Refuse the whole batch instead. */
    if (h != 2160u || *(volatile uint32_t *)(rec + 0) != 3840u) {
      snprintf(
          b, sizeof(b),
          "table: rec[%d] @0x%08X is %d x %d, expected 3840 x 2160 - refused\n",
          OG_TBL_FIRST + i, (unsigned)rec, (int)*(volatile uint32_t *)(rec + 0),
          (int)h);
      ogate_log(b);
      NotifyBox(4000, "OG table: record %d not stock", OG_TBL_FIRST + i);
      return;
    }
    cells[row_count].addr = rec + 4u;
    cells[row_count].stock = h;
    cells[row_count].val = (uint32_t)og_th;
    row_count++;
    snprintf(b, sizeof(b), "  rec[%d] @0x%08X: %d -> %d\n", OG_TBL_FIRST + i,
             (unsigned)(rec + 4), (int)h, og_th);
    ogate_log(b);
  }

  if (row_count == 0) {
    ogate_log("table: nothing selected\n");
    return;
  }
  rc = ogate_apply_cells(cells, row_count, "ogate 4K table height",
                         og_tbl_paddrs, &og_tbl_np, &rc_res, 0);

  snprintf(b, sizeof(b),
           "table apply rc_res=%d rc=%d count=%d target=%d rec=%d\n", rc_res,
           rc, row_count, og_th, og_rec);
  ogate_log(b);

  if (rc == E_PATCH_OK) {
    og_tbl_applied = 1;
    NotifyBox(4000, "OG table: %d rec -> %d\n(reboot to clear)", row_count,
              og_th);
  } else {
    NotifyBox(3500, "OG table patch failed rc=0x%x", (unsigned)rc);
  }
}

void ogate_table_report(void *priv, int delta) {
  char b[256];
  int i;
  (void)priv;
  (void)delta;
  ogate_mode_line();
  ogate_log("table report:\n");
  for (i = 0; i < 8; i++) {
    uint32_t rec = OG_TBL_BASE + (uint32_t)i * OG_TBL_STRIDE;
    snprintf(b, sizeof(b), "  rec[%d] %d x %d\n", i,
             (int)*(volatile uint32_t *)(rec + 0),
             (int)*(volatile uint32_t *)(rec + 4));
    ogate_log(b);
  }
  NotifyBox(3000, "OG table logged");
}

int og_ae_applied;

int og_timing_applied;

int og_sapall_applied;

int og_mvraw_applied;

int og_sapio_applied;

int og_obi_applied;

int og_shditg_applied;

int og_cshd_applied;

static uint8_t *og_sapio_copy;

static uint8_t *og_obi_copy;

int og_hivtbl_applied;

const struct og_digic_cell og_r8_digic_cells[7] = {
    {0x1CFCu, 0xD2412B04u, 0x0DA7182Fu, 0x1017182Fu}, /* Block B: HEAD win */
    {0x1D0Cu, 0xD2412B0Cu, 0x0DA7182Fu, 0x1017182Fu}, /* Block B: HEAD win */
    {0x1D14u, 0xD2412B10u, 0x0DA70000u, 0x10170000u}, /* Block B: HEAD height */
    {0x3EC4u, 0xD2413064u, 0x0000041Bu,
     0x000004B7u}, /* Block C: READOUT 1 (+156) */
    {0x3F5Cu, 0xD2412594u, 0x0DA7182Fu,
     0x1017182Fu}, /* Block C: DIGIC read win */
    {0x3F6Cu, 0xD24125A4u, 0x0DA7182Fu,
     0x1017182Fu}, /* Block C: DIGIC read win */
    {0x4B4Cu, 0xD2413064u, 0x0000041Bu,
     0x000004B7u}, /* Block D: READOUT 2 (+156) */
};

static const struct og_cmos_cell og_r8_cmos_cells[9] = {
    {0x4388u, 0x00181F00u, 0x00001F00u}, /* ModeInit +0x0a8 */
    {0x438Cu, 0x06813367u, 0x06800000u}, /* ModeInit +0x0ac */
    {0x4390u, 0x001B040Au,
     0x001B02CBu}, /* ModeInit +0x0b0 V_START (-319 rows) */
    {0x4394u, 0x069B0040u, 0x069D0020u}, /* ModeInit +0x0b4 */
    {OG_R8_CMOS_ROWS_OFF, OG_R8_CMOS_ROWS_OLD,
     OG_R8_CMOS_ROWS_NEW}, /* ModeInit +0x0d0 3496 -> 4120 */
    {0x43B8u, 0x34452223u,
     0x34453445u}, /* ModeInit +0x0d8 (matches slot0/slot3) */
    {0x43C4u, 0x07750145u,
     0x07710145u}, /* ModeInit +0x0e4 (matches slot0/slot3) */
    {0x43E0u, 0xF2582581u,
     0x02582580u}, /* ModeInit +0x100 (matches slot0/slot3) */
    {0x43E4u, 0x07E0000Fu,
     0x07E00000u}, /* ModeInit +0x104 (matches slot0/slot3) */
};

static uint32_t og_sblob_cmos;

static uint32_t og_sblob_digic;

static uint32_t og_sblob_digic_orig[7];

void ogate_restore_blobs_ram(void) {
  int i;
  if (ogate_ram_ptr_ok(og_sblob_digic)) {
    for (i = 0; i < 7; i++) {
      uint32_t da = og_sblob_digic + og_r8_digic_cells[i].off + 4u;
      *(volatile uint32_t *)(uintptr_t)da = og_sblob_digic_orig[i]
                                                ? og_sblob_digic_orig[i]
                                                : og_r8_digic_cells[i].stock;
      ogate_clean_ram_u32(da);
    }
  }
  if (ogate_ram_ptr_ok(og_sblob_cmos)) {
    for (i = 0; i < 9; i++) {
      uint32_t ca = og_sblob_cmos + og_r8_cmos_cells[i].off;
      *(volatile uint32_t *)(uintptr_t)ca = og_r8_cmos_cells[i].stock;
      ogate_clean_ram_u32(ca);
    }
  }
}

/* Shared RAW-pipe prerequisite block (Direction A and legacy both use it).
 * These must be in place BEFORE the sensor readout widens: OutImageSize 4120,
 * AE 24x16 grid, SAP/HIVSHD, MvRawPro, SapInOut, ObInteg, MemoryNavigator m7,
 * and the 3:2 scaler upgrade.  with_timing adds the T0/T4 row-time bump that
 * only the legacy Slot #6 path needs (factory Slot #0 readout is 1030 HDs).
 */
static int ogate_rawpipe_apply(int with_timing) {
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
  ogate_sblob_rollback(did_imgh, did_ae, did_timing, did_sapall, did_mvraw,
                       did_sapio, did_obi, did_shditg, did_cshd);
  return 0;
}

void ogate_sensor_blob_apply(void *priv, int delta) {
  char b[200];
  uint32_t cmos, dig;
  int i;

  (void)priv;
  (void)delta;
  if (og_sblob_applied) {
    NotifyBox(2500, "OG: sensor 3:2 blob already patched");
    return;
  }
  if (RECORDING) {
    og_sblob_pending = 0;
    ogate_log("sblob: refused while RECORDING\n");
    NotifyBox(3000, "OG: Stop recording first");
    return;
  }
  if (!ogate_safe_point()) {
    og_sblob_pending = 1;
    ogate_log("sblob: deferred until safe point (press MENU or Photo mode)\n");
    NotifyBox(4000, "OG: Press Canon MENU or Photo mode to apply Sensor 3:2");
    return;
  }
  og_sblob_pending = 0;
  ogate_mode_line();

  cmos = *(volatile uint32_t *)(uintptr_t)OG_R8_CMOS_PTR;
  dig = *(volatile uint32_t *)(uintptr_t)OG_R8_DIGIC_PTR;
  if (!ogate_ram_ptr_ok(cmos) || !ogate_ram_ptr_ok(dig)) {
    snprintf(b, sizeof(b), "sblob: bad ptrs cmos=0x%08X dig=0x%08X\n",
             (unsigned)cmos, (unsigned)dig);
    ogate_log(b);
    NotifyBox(3500, "OG sblob: bad ptrs");
    return;
  }

  /* Verify ALL 7 DIGIC cells + 9 CMOS cells match stock before writing
   * anything. */
  uint32_t dig_new[7];
  for (i = 0; i < 7; i++) {
    uint32_t r =
        *(volatile uint32_t *)(uintptr_t)(dig + og_r8_digic_cells[i].off);
    uint32_t v =
        *(volatile uint32_t *)(uintptr_t)(dig + og_r8_digic_cells[i].off + 4u);
    if (og_r8_digic_cells[i].reg == 0xD2413064u) {
      if (r != 0xD2413064u || (v != 0x0000041Bu && v != 0x0000048Du)) {
        snprintf(
            b, sizeof(b),
            "sblob: DIGIC[%d] mismatch @+0x%04X got reg=0x%08X val=0x%08X\n", i,
            (unsigned)og_r8_digic_cells[i].off, (unsigned)r, (unsigned)v);
        ogate_log(b);
        NotifyBox(3500, "OG sblob: DIGIC[%d] mismatch", i);
        return;
      }
      dig_new[i] = v + 0x9Cu; /* +156 quads: 0x041B -> 0x04B7 (row 6), 0x048D
                                 -> 0x0529 (row 13) */
    } else {
      if (r != og_r8_digic_cells[i].reg || v != og_r8_digic_cells[i].stock) {
        snprintf(
            b, sizeof(b),
            "sblob: DIGIC[%d] mismatch @+0x%04X got reg=0x%08X val=0x%08X\n", i,
            (unsigned)og_r8_digic_cells[i].off, (unsigned)r, (unsigned)v);
        ogate_log(b);
        NotifyBox(3500, "OG sblob: DIGIC[%d] mismatch", i);
        return;
      }
      dig_new[i] = og_r8_digic_cells[i].val;
    }
    og_sblob_digic_orig[i] = v;
  }
  for (i = 0; i < 9; i++) {
    uint32_t cv =
        *(volatile uint32_t *)(uintptr_t)(cmos + og_r8_cmos_cells[i].off);
    if (cv != og_r8_cmos_cells[i].stock) {
      snprintf(b, sizeof(b), "sblob: CMOS[%d] +0x%04X mismatch got 0x%08X\n", i,
               (unsigned)og_r8_cmos_cells[i].off, (unsigned)cv);
      ogate_log(b);
      NotifyBox(3500, "OG sblob: CMOS[%d] mismatch", i);
      return;
    }
  }

  if (!ogate_rawpipe_apply(1))
    return;

  for (i = 0; i < 7; i++) {
    uint32_t da = dig + og_r8_digic_cells[i].off + 4u;
    *(volatile uint32_t *)(uintptr_t)da = dig_new[i];
    ogate_clean_ram_u32(da);
  }
  for (i = 0; i < 9; i++) {
    uint32_t ca = cmos + og_r8_cmos_cells[i].off;
    *(volatile uint32_t *)(uintptr_t)ca = og_r8_cmos_cells[i].val;
    ogate_clean_ram_u32(ca);
  }

  og_sblob_cmos = cmos;
  og_sblob_digic = dig;
  og_sblob_applied = 1;
  og_inh = 1;
  ogate_scaler_upgrade_inh();
  ogate_arm_mode_snapshot();
  snprintf(b, sizeof(b),
           "sblob apply OK: cmos=0x%08X dig=0x%08X (7 DIGIC [0x%03X] + 9 CMOS "
           "-> 4120, rawpipe ON)\n",
           (unsigned)cmos, (unsigned)dig, (unsigned)dig_new[3]);
  ogate_log(b);
  NotifyBox(4000, "OG Sensor 3:2 + RAW Pipe ON");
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

uint32_t og_ae_paddrs[14];

int og_ae_np;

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

/* Patch #15 (V4.2): R8 Sensor Timing T0..T6 for col 13 (4K 30p/25p/24p, fps
 * 2,3,4). slot 0 (Dir A):
 *     - fps2 (30p): copy Canon factory row 11 (Slot #0 30p mode) timing:
 *       T0=2257, T2=1244 (18.38 ms, 844 HD V-blank), T3=169, T4=798,
 *       T6=12192 us (12.19 ms + 17.5 ms PostDev = 29.69 ms < 33.35 ms).
 *     - fps3/4 (25p/24p): copy Canon factory row 12 (Photo 3:2 LV, Slot #0)
 *       timing: T0=2706/2822, T2=2068, T3=169, T4=798, T6=18281 us (proven).
 * legacy sblob (slot_mode=2): T2=1330 lines, T6=13400 us for row 13.
 */
static const struct og_ae_cell og_r8_timing_slot0_cells[10] = {
    {0xE138D180u, 0x08CF0000u,
     0x08D10000u}, /* T0 VTOTAL fps2: 2255 -> 2257 (row 11/12) */
    {0xE138D184u, 0x0B020A8Fu,
     0x0B060A92u}, /* T0 VTOTAL fps3/4: 2703/2818 -> 2706/2822 (row 12) */
    {0xE138D608u, 0x04960000u,
     0x04DC0000u}, /* T2 RO_HD  fps2 (30p): 1174 -> 1244 (Canon row 11 fps2) */
    {0xE138D60Cu, 0x04960496u,
     0x08140814u}, /* T2 RO_HD  fps3/4 (25/24p): 1174 -> 2068 (proven row 12) */
    {0xE138D84Cu, 0x00CA0000u, 0x00A90000u}, /* T3 START  fps2: 202 -> 169 */
    {0xE138D850u, 0x00CA00CAu, 0x00A900A9u}, /* T3 START  fps3/4: 202 -> 169 */
    {0xE138DA90u, 0x031F0000u, 0x031E0000u}, /* T4 HTOTAL fps2: 799 -> 798 */
    {0xE138DA94u, 0x031F031Fu, 0x031E031Eu}, /* T4 HTOTAL fps3/4: 799 -> 798 */
    {0xE138DF18u, 0x2DA60000u, 0x2FA00000u}, /* T6 ESYNC2 fps2 (30p): 11686 ->
                                                12192 us (Canon row 11 fps2) */
    {0xE138DF1Cu, 0x2DA62DA6u, 0x47694769u}, /* T6 RO_US  fps3/4 (25/24p): 11686
                                                -> 18281 us (proven row 12) */
};

static const struct og_ae_cell og_r8_timing_cells[4] = {
    {0xE138D608u, 0x04960000u, 0x05320000u}, /* T2 col13 fps2: 1174 -> 1330 */
    {0xE138D60Cu, 0x04960496u, 0x05320532u}, /* T2 col13 fps3/4: 1174 -> 1330 */
    {0xE138DF18u, 0x2DA60000u,
     0x34580000u}, /* T6 col13 fps2: 11686 -> 13400 us */
    {0xE138DF1Cu, 0x2DA62DA6u,
     0x34583458u}, /* T6 col13 fps3/4: 11686 -> 13400 us */
};

static struct og_ae_cell og_r8_hfr_col6_cells[2] = {
    /* NATIVE row 6 + slot 6 + sblob (4120 rows = 1207 HD = 12.78ms!) with TRUE
       stride-34 row 6 addresses: */
    {0xE138D518u, 0x04240424u,
     0x04D80460u}, /* row6 T2 60p/50p: 1060 -> 1120(<1128) / 1240(>1207 &
                      <1351!) */
    {0xE138DE28u, 0x2A5B2A5Bu, 0x32C832C8u}, /* row6 T6 60p/50p: 10843 -> 13000
                                                us (13.0ms < 16.67ms & 20ms!) */
};

/* Row 6 -> factory slot 0 (6192x4120, readout >= 1199 HD; Canon row 11 uses
 * T2=1244 HD = 18.38 ms, T6=12192 us) 50/60p timing:
 *   - T0: 60p 1127 -> 1129, 50p 1351 -> 1353 (exact 50.00/59.94 at T4=798)
 *   - T2: 60p kept 1060 (< T0=1129), 50p 1060 -> 1244 (factory row 11 slot 0;
 *         fits inside T0=1353 with 109 HD V-blank; stock 1060 cut off slot 0
 *         readout at ~row 3564 -> ISP miss=0x52 -> SensorDriverState.c:2858)
 *   - T3: 168 -> 169 (slot 0), T4: 799 -> 798 (slot 0 HD-1=797)
 *   - T6: 60p 10843 -> 10832 us (T2=1060), 50p 10843 -> 12192 us (factory
 *         row 11 slot 0: 3000 + 1244*(798/54)/2) */
static const struct og_ae_cell og_r8_hfr_slot0_cells[5] = {
    {0xE138D090u, 0x05470467u,
     0x05490469u}, /* row6 T0 60p/50p: 1127/1351 -> 1129/1353 */
    {0xE138D518u, 0x04240424u,
     0x04DC0424u}, /* row6 T2 60p/50p: 1060/1060 -> 1060/1244 (50p slot0) */
    {0xE138D75Cu, 0x00A800A8u,
     0x00A900A9u}, /* row6 T3 60p/50p: 168 -> 169 (slot0) */
    {0xE138D9A0u, 0x031F031Fu,
     0x031E031Eu}, /* row6 T4 60p/50p: 799 -> 798 (slot0 HD-1=797) */
    {0xE138DE28u, 0x2A5B2A5Bu,
     0x2FA02A50u}, /* row6 T6 60p/50p: 10843 -> 10832/12192 us (50p slot0) */
};

uint32_t og_timing_paddrs[16];

int og_timing_np;

static void ogate_timing_apply(void *priv, int delta) {
  char b[160];
  int n, rc, rc_res = 0;
  const struct og_ae_cell *cells;

  (void)priv;
  (void)delta;
  if (og_timing_applied)
    return;
  if (ogate_want_sblob()) {
    cells = og_r8_timing_cells;
    n = 4;
  } else {
    cells = og_r8_timing_slot0_cells;
    n = 10;
  }
  rc = ogate_apply_cells(cells, n, "ogate timing T0..T6", og_timing_paddrs,
                         &og_timing_np, &rc_res, 0);
  snprintf(b, sizeof(b),
           "timing apply n=%d (%d slots) rc_res=%d rc=%d t2_30=0x%08X "
           "t2=0x%08X t4=0x%08X t6_30=0x%08X t6=0x%08X\n",
           n, og_timing_np, rc_res, rc,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138D608u,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138D60Cu,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138DA94u,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138DF18u,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138DF1Cu);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    if (og_allow_hfr) {
      int hfr_n = 0, hfr_res = 0;
      if (!ogate_want_sblob()) {
        int hrc = ogate_apply_cells(
            og_r8_hfr_slot0_cells, 5, "ogate row6 slot0 50/60p timing",
            &og_timing_paddrs[og_timing_np], &hfr_n, &hfr_res, 0);
        if (hrc == E_PATCH_OK)
          og_timing_np += hfr_n;
        snprintf(b, sizeof(b),
                 "timing: row6->slot0 50/60p rc=%d(res=%d,n=%d) t0=0x%08X "
                 "t2=0x%08X t4=0x%08X t6=0x%08X\n",
                 hrc, hfr_res, hfr_n,
                 (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138D090u,
                 (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138D518u,
                 (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138D9A0u,
                 (unsigned)*(volatile uint32_t *)(uintptr_t)0xE138DE28u);
        ogate_log(b);
      } else {
        /* Optional 4K60 timing experiment (sblob path). Rules, so a bad cfg
         * cannot brick the body (review OG1/OG2/OG3/OG6):
         *   - both values must be given, otherwise nothing is overridden;
         *   - T2 must stay below the 60p VTOTAL ceiling (1128): above that the
         *     sensor would be asked for more rows than T0 allows;
         *   - T6 must fit inside a 60p frame with blanking left (<=15000 us);
         *   - the pair must keep >= 10.5 us per row, i.e. not faster than the
         *     native row6 line rate (otherwise it is the high-risk H3 hack).
         * The stock table is copied into a local so .val is never left
         * modified for the next apply/revert. */
        struct og_ae_cell hfr_cells[2];
        memcpy(hfr_cells, og_r8_hfr_col6_cells, sizeof(hfr_cells));
        if (og_hfr60_t2 || og_hfr60_t6) {
          int ok =
              (og_hfr60_t2 >= 512 && og_hfr60_t2 <= 1128 &&
               og_hfr60_t6 >= 6000 && og_hfr60_t6 <= 15000 &&
               (uint32_t)og_hfr60_t6 * 10u >= (uint32_t)og_hfr60_t2 * 105u);
          char b2[128];
          if (!ok) {
            snprintf(b2, sizeof(b2),
                     "hfr60 override REJECTED: T2=%d (max 1128) T6=%d "
                     "(6000..15000, >=10.5us/row)\n",
                     (int)og_hfr60_t2, (int)og_hfr60_t6);
          } else {
            hfr_cells[0].val =
                (hfr_cells[0].val & 0xFFFF0000u) | (uint32_t)og_hfr60_t2;
            hfr_cells[1].val =
                (hfr_cells[1].val & 0xFFFF0000u) | (uint32_t)og_hfr60_t6;
            snprintf(b2, sizeof(b2),
                     "hfr60 override: T2=%d T6=%d us (%.2f us/row)\n",
                     (int)og_hfr60_t2, (int)og_hfr60_t6,
                     (double)og_hfr60_t6 / (double)og_hfr60_t2);
          }
          ogate_log(b2);
        }
        int hrc = ogate_apply_cells(
            hfr_cells, 2, "ogate row6 slot6 sblob 50/60p timing",
            &og_timing_paddrs[og_timing_np], &hfr_n, &hfr_res, 0);
        if (hrc == E_PATCH_OK)
          og_timing_np += hfr_n;
        snprintf(b, sizeof(b),
                 "timing: col6->slot0 50/60p rc=%d(res=%d,n=%d)\n", hrc,
                 hfr_res, hfr_n);
        ogate_log(b);
      }
    }
    og_timing_applied = 1;
  }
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

/* Patch #17b (HIVSHD 3:2 calibration lookup on single ROM page 0xE0610000, 2
 * merged slots): Prima::HivshdPath.c calls LvVOffset (0xE0614FF6, TBB
 * @0xE061500A) and VIR (0xE0615124, TBB @0xE0615136) with row (r2 = row - 6).
 * Stock row 6 & row 13 select 224-entry 16:9 tables (0x06), causing knot #56
 * overrun (purple stripe @ y=2227) when knot counts are raised to 264.
 * Redirecting row 6 & row 13 to the row 11/12 3:2 264-entry tables (LvVOffset
 * 0x14 -> 0x001071A0, VIR 0x13 -> 0x00107490) removes the purple stripe with
 * HIVSHD bypass OFF (keeping Canon factory shading active, zero yellow cast).
 */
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

uint32_t og_sapall_paddrs[26];

int og_sapall_np;

uint32_t og_hivtbl_paddrs[4];

int og_hivtbl_np;

static uint32_t og_hivshd_bypass_orig;

static int og_hivshd_bypass_patched;

static void ogate_hivshd_bypass_apply(void) {
  char b[120];
  if (!og_hivshd_byp) {
    ogate_log("hivshd_bypass: OFF (Canon HIVSHD shading kept active)\n");
    return;
  }
  if (og_hivshd_bypass_patched)
    return;
  og_hivshd_bypass_orig = *(volatile uint32_t *)(uintptr_t)OG_HIVSHD_BYPASS_RAM;
  *(volatile uint32_t *)(uintptr_t)OG_HIVSHD_BYPASS_RAM = 1u;
  ogate_clean_ram_u32(OG_HIVSHD_BYPASS_RAM);
  og_hivshd_bypass_patched = 1;
  snprintf(b, sizeof(b), "hivshd_bypass: @0x%08X %d -> 1 (0 ROM)\n",
           (unsigned)OG_HIVSHD_BYPASS_RAM, (int)og_hivshd_bypass_orig);
  ogate_log(b);
}

void ogate_hivshd_bypass_revert(void) {
  if (!og_hivshd_bypass_patched)
    return;
  *(volatile uint32_t *)(uintptr_t)OG_HIVSHD_BYPASS_RAM = og_hivshd_bypass_orig;
  ogate_clean_ram_u32(OG_HIVSHD_BYPASS_RAM);
  og_hivshd_bypass_patched = 0;
}

static int og_orbit_ram_patched;

void ogate_orbit_ram_revert(void) {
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
  ogate_hivshd_bypass_apply();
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

static uint8_t og_shditg_ram[OG_SHDITG_LEN] __attribute__((aligned(32)));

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

uint32_t og_cshd_paddrs[2];

int og_cshd_np;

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

static void ogate_sblob_rollback(int did_imgh, int did_ae, int did_timing,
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

/* Remap 0xE0C22778 (called via 0xE0731454) daf_mode 4 -> 2 for all 8 row 13
 * modes (27, 35, 42, 51, 54, 88, 89, 92). In ImageSequenceParam.c, slot 0
 * maps to row 1 (0xE0B7067E), where col 4 has 0xFFFFFFFF sentinels (assert at
 * line 1757) while col 2 is Canon's factory 3:2 LV table (zero sentinels).
 * All 7 words span 116 bytes on page 0xE0C20000 (gap <= 36B < 0x100) and
 * merge into 1 MAX_PATCHES slot via ogate_apply_cells(..., is_insn=1). */
static const struct og_ae_cell og_r8_dafmode_cells[7] = {
    {0xE0C2277Cu, 0xD03B2833u,
     0xD0392833u}, /* mode 51 (0x33): beq -> movs r4,#2 */
    {0xE0C227A4u, 0x3F35373Fu,
     0x3F35353Fu}, /* mode 27 (0x1B) byte[1]: 0x37 -> 0x35 */
    {0xE0C227ACu, 0x3F3F373Bu,
     0x3F3F353Bu}, /* mode 35 (0x23) byte[1]: 0x37 -> 0x35 */
    {0xE0C227B4u, 0x00353537u,
     0x00353535u}, /* mode 42 (0x2A) byte[0]: 0x37 -> 0x35 */
    {0xE0C227C4u, 0x181A1A18u,
     0x18181A18u}, /* mode 54 (0x36) byte[2]: 0x1A -> 0x18 */
    {0xE0C227E8u, 0x18221A1Au,
     0x18221818u}, /* modes 88,89 (0x58,0x59) bytes[0..1]: 0x1A -> 0x18 */
    {0xE0C227ECu, 0x1822181Au,
     0x18221818u}, /* mode 92 (0x5C) byte[0]: 0x1A -> 0x18 */
};

static uint32_t og_dafcap_ram[(OG_DAFCAP_MAIN_CNT + OG_DAFCAP_FACT_CNT) * 3u]
    __attribute__((aligned(32)));

uint32_t og_dafcap_paddrs[2];

int og_dafcap_np;

uint32_t og_slot_paddrs[2];

int og_slot_np;

uint32_t og_dafmode_paddrs[1];

int og_dafmode_np;

static int ogate_is_row13_mode(uint32_t m) {
  return m == 27u || m == 35u || m == 42u || m == 51u || m == 54u || m == 88u ||
         m == 89u || m == 92u;
}

static int ogate_is_row6_mode(uint32_t m) {
  return m == 28u || m == 43u || m == 44u || m == 52u || m == 55u || m == 91u;
}

static uint32_t ogate_patch_dafcap_table(uint32_t rom_base, uint32_t *dst,
                                         uint32_t cnt) {
  uint32_t i, hits = 0;

  memcpy(dst, (const void *)(uintptr_t)rom_base, cnt * 12u);
  for (i = 0; i < cnt; i++) {
    uint32_t *e = dst + i * 3u;
    if (ogate_is_row13_mode(e[0]) && e[1] == 4u) {
      e[1] = 2u;
      e[2] = 6u; /* Hadi=0: 6024x824 matching ImageSequenceParam slot0 col2 */
      hits++;
    } else if (og_allow_hfr && ogate_is_row6_mode(e[0]) && e[1] == 2u &&
               e[2] == 4u) {
      e[2] = 6u; /* row 6 (50/60p) -> slot 0 6024x824 matching
                    ImageSequenceParam slot0 col2 */
    }
  }
  return hits;
}

static void ogate_slot_remap_apply(void *priv, int delta) {
  struct og_ae_cell cells[2], dc_cells[2];
  char b[180];
  int ncells = 0, rc, rc_res = 0, rc_dm, rc_res_dm = 0, rc_dc, rc_res_dc = 0;
  uint32_t cur, cur6, hits0, hits1;
  uint32_t *t0 = &og_dafcap_ram[0];
  uint32_t *t1 = &og_dafcap_ram[OG_DAFCAP_MAIN_CNT * 3u];

  (void)priv;
  (void)delta;
  if (og_slot_applied)
    return;
  cur = *(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW13_ADDR;
  if (cur != OG_SLOT_ROW13_OLD) {
    snprintf(b, sizeof(b), "slot13: @0x%08X is %d not %d - refused\n",
             (unsigned)OG_SLOT_ROW13_ADDR, (int)cur, (int)OG_SLOT_ROW13_OLD);
    ogate_log(b);
    NotifyBox(3500, "OG slot13: word not stock");
    return;
  }
  if (og_allow_hfr) {
    cur6 = *(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW6_ADDR;
    if (cur6 != OG_SLOT_ROW6_OLD) {
      snprintf(b, sizeof(b), "slot6: @0x%08X is %d not %d - refused\n",
               (unsigned)OG_SLOT_ROW6_ADDR, (int)cur6, (int)OG_SLOT_ROW6_OLD);
      ogate_log(b);
      NotifyBox(3500, "OG slot6: word not stock");
      return;
    }
  }

  hits0 = ogate_patch_dafcap_table(OG_DAFCAP_MAIN_BASE, t0, OG_DAFCAP_MAIN_CNT);
  hits1 = ogate_patch_dafcap_table(OG_DAFCAP_FACT_BASE, t1, OG_DAFCAP_FACT_CNT);
  if (hits0 != 8u || hits1 != 8u) {
    snprintf(b, sizeof(b), "dafcap: bad hits %d/%d (expected 8/8)\n",
             (int)hits0, (int)hits1);
    ogate_log(b);
    NotifyBox(3500, "OG dafcap: table mismatch");
    return;
  }
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_dafcap_ram,
                        (uint32_t)sizeof(og_dafcap_ram));

  dc_cells[0].addr = OG_DAFCAP_FACT_LIT;
  dc_cells[0].stock = OG_DAFCAP_FACT_BASE;
  dc_cells[0].val = (uint32_t)(uintptr_t)t1;
  dc_cells[1].addr = OG_DAFCAP_MAIN_LIT;
  dc_cells[1].stock = OG_DAFCAP_MAIN_BASE;
  dc_cells[1].val = (uint32_t)(uintptr_t)t0;
  rc_dc = ogate_apply_cells(dc_cells, 2, "ogate dafcap row13 col2->6",
                            og_dafcap_paddrs, &og_dafcap_np, &rc_res_dc, 0);
  snprintf(b, sizeof(b),
           "dafcap apply n=2 (%d slots) rc_res=%d rc=%d dst=0x%08X\n",
           og_dafcap_np, rc_res_dc, rc_dc, (unsigned)(uintptr_t)t0);
  ogate_log(b);
  if (rc_dc != E_PATCH_OK) {
    NotifyBox(3500, "OG dafcap patch err %d", rc_dc);
    return;
  }

  rc_dm = ogate_apply_cells(og_r8_dafmode_cells, 7, "ogate dafmode row13 4->2",
                            og_dafmode_paddrs, &og_dafmode_np, &rc_res_dm, 1);
  snprintf(b, sizeof(b),
           "dafmode apply n=7 (%d slots) rc_res=%d rc=%d w0=0x%08X\n",
           og_dafmode_np, rc_res_dm, rc_dm,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_DAFMODE_W0_ADDR);
  ogate_log(b);
  if (rc_dm != E_PATCH_OK) {
    if (og_dafcap_np > 0) {
      ogate_unpatch_addrs(og_dafcap_paddrs, og_dafcap_np);
      og_dafcap_np = 0;
    }
    NotifyBox(3500, "OG dafmode patch err %d", rc_dm);
    return;
  }

  if (og_allow_hfr) {
    cells[ncells].addr = OG_SLOT_ROW6_ADDR;
    cells[ncells].stock = OG_SLOT_ROW6_OLD;
    cells[ncells].val = OG_SLOT_ROW6_NEW;
    ncells++;
  }
  cells[ncells].addr = OG_SLOT_ROW13_ADDR;
  cells[ncells].stock = OG_SLOT_ROW13_OLD;
  cells[ncells].val = OG_SLOT_ROW13_NEW;
  ncells++;
  rc = ogate_apply_cells(cells, ncells,
                         og_allow_hfr ? "ogate slot6+13->slot0"
                                      : "ogate slot13 row13->slot0",
                         og_slot_paddrs, &og_slot_np, &rc_res, 0);
  snprintf(b, sizeof(b), "slot13 apply rc_res=%d rc=%d r6=%d r13=%d\n", rc_res,
           rc, (int)*(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW6_ADDR,
           (int)*(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW13_ADDR);
  ogate_log(b);
  if (rc != E_PATCH_OK) {
    if (og_dafmode_np > 0) {
      ogate_unpatch_addrs(og_dafmode_paddrs, og_dafmode_np);
      og_dafmode_np = 0;
    }
    if (og_dafcap_np > 0) {
      ogate_unpatch_addrs(og_dafcap_paddrs, og_dafcap_np);
      og_dafcap_np = 0;
    }
    return;
  }
  og_slot_applied = 1;
}

/* Direction A entry point: RAW pipe first
 * (OutImageSize/AE/SAP/MvRaw/SapIO/OBI/ MNav/scaler), then move row 13 onto
 * factory Slot #0.  Nothing in the CMOS or DIGIC RAM blobs is written, so
 * Canon's SYNGEN1 (INT-10h) phase stays stock.
 */
int og_slot_applied;

void ogate_slot0_apply(void *priv, int delta) {
  char b[200];

  (void)priv;
  (void)delta;
  if (og_slot_applied) {
    NotifyBox(2500, "OG: slot 0 already patched");
    return;
  }
  if (RECORDING) {
    og_slot_pending = 0;
    ogate_log("slot0: refused while RECORDING\n");
    NotifyBox(3000, "OG: Stop recording first");
    return;
  }
  if (!ogate_safe_point()) {
    og_slot_pending = 1;
    ogate_log("slot0: deferred until safe point (press MENU or Photo mode)\n");
    NotifyBox(4000, "OG: Press Canon MENU or Photo mode to apply Slot0");
    return;
  }
  og_slot_pending = 0;
  ogate_mode_line();

  if (!ogate_rawpipe_apply(og_slot_mode == 1))
    return;
  ogate_slot_remap_apply(0, 0);
  if (!og_slot_applied)
    return;

  ogate_arm_mode_snapshot();
  snprintf(b, sizeof(b),
           "slot0 apply OK: r6=%d r13=%d (factory 6192x4120), timing=%d\n",
           (int)*(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW6_ADDR,
           (int)*(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW13_ADDR,
           og_slot_mode == 1 ? 1 : 0);
  ogate_log(b);
  NotifyBox(4000, "OG Slot0 3:2 + RAW Pipe ON");
}

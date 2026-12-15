/* ogate: movie encoder: size classes, level, encoder pools/heaps, MemoryNavigator RAW ring. */

#include "ogate.h"

static int ogate_mnav_patch_sub(uint32_t m, int s);
static void ogate_level61_quick(void *priv, int delta);

void ogate_sizeindex_apply(void *priv, int delta) {
  struct patch p[3];
  char b[200];
  int rc, rc_res;
  uint32_t h = *(volatile uint32_t *)(uintptr_t)OG_PB_SIZEIDX_ADDR;
  uint32_t ck = *(volatile uint32_t *)(uintptr_t)OG_PB_COMPATI_OK_ADDR;
  uint32_t s2 = *(volatile uint32_t *)(uintptr_t)OG_PB_SZIDX2_ADDR;

  (void)priv;
  (void)delta;
  if (og_pbidx_applied) {
    NotifyBox(2500, "OG: size index already patched");
    return;
  }
  ogate_mode_line();

  if (h != OG_PB_SIZEIDX_OLD || ck != OG_PB_COMPATI_OK_OLD ||
      s2 != OG_PB_SZIDX2_OLD) {
    snprintf(b, sizeof(b),
             "pbidx: stock mismatch @5DC=0x%08X @C98=0x%08X @EB6=0x%08X\n",
             (unsigned)h, (unsigned)ck, (unsigned)s2);
    ogate_log(b);
    NotifyBox(4000, "OG pbidx: word not stock");
    return;
  }
  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)OG_PB_SIZEIDX_ADDR;
  p[0].old_value = OG_PB_SIZEIDX_OLD;
  p[0].new_value = OG_PB_SIZEIDX_NEW;
  p[0].size = 4;
  p[0].is_instruction = 1;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate playback size index any height";

  p[1].addr = (uint8_t *)(uintptr_t)OG_PB_COMPATI_OK_ADDR;
  p[1].old_value = OG_PB_COMPATI_OK_OLD;
  p[1].new_value = OG_PB_COMPATI_OK_NEW;
  p[1].size = 4;
  p[1].is_instruction = 1;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate playback compati bypass";

  p[2].addr = (uint8_t *)(uintptr_t)OG_PB_SZIDX2_ADDR;
  p[2].old_value = OG_PB_SZIDX2_OLD;
  p[2].new_value = OG_PB_SZIDX2_NEW;
  p[2].size = 4;
  p[2].is_instruction = 1;
  p[2].keep_rom_memtype = 1;
  p[2].description = "ogate playback sizeindex2 skip assert";

  rc_res = mmu_reserve_pages_for_patches(p, 3);
  rc = apply_patches(p, 3);
  snprintf(b, sizeof(b),
           "pbidx apply rc_res=%d rc=%d now=0x%08X ck=0x%08X s2=0x%08X\n",
           rc_res, rc,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_PB_SIZEIDX_ADDR,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_PB_COMPATI_OK_ADDR,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_PB_SZIDX2_ADDR);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_pbidx_applied = 1;
    NotifyBox(4000, "OG pbidx: 3840 x any -> UHD");
  } else {
    NotifyBox(3500, "OG pbidx failed rc=0x%x", (unsigned)rc);
  }
}

void ogate_encsize_apply(void *priv, int delta) {
  struct patch p;
  char b[200];
  int rc, rc_res;
  uint32_t h = *(volatile uint32_t *)(uintptr_t)OG_ENC_CLASS_ADDR;

  (void)priv;
  (void)delta;
  if (og_enccls_applied) {
    NotifyBox(2500, "OG: enc class already patched");
    return;
  }
  ogate_mode_line();

  if (h != OG_ENC_CLASS_OLD) {
    snprintf(b, sizeof(b), "enccls: @0x%08X is 0x%08X not 0x%08X - refused\n",
             OG_ENC_CLASS_ADDR, (unsigned)h, (unsigned)OG_ENC_CLASS_OLD);
    ogate_log(b);
    NotifyBox(4000, "OG enccls: word not stock");
    return;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)OG_ENC_CLASS_ADDR;
  p.old_value = OG_ENC_CLASS_OLD;
  p.new_value = OG_ENC_CLASS_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "ogate encoder size class 3840 x any";

  rc_res = mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  snprintf(b, sizeof(b), "enccls apply rc_res=%d rc=%d now=0x%08X\n", rc_res,
           rc, (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ENC_CLASS_ADDR);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_enccls_applied = 1;
    NotifyBox(4000, "OG enccls: 3840 x any -> UHD");
  } else {
    NotifyBox(3500, "OG enccls failed rc=0x%x", (unsigned)rc);
  }
}

/* Set once the live RAM values are managed (patch #9/#10); drives the 1 Hz
 * re-apply. */
int og_live_armed;

int og_lvl_applied;

/* Patch #6 (experimental): raise low encoder levels to ogate.lvl.
 * Only records whose LEVEL is 51 or 52 are touched; 61/62 are left alone.
 *
 * R6 completeness fix (round 52): the original filter also required
 * MAXKBPS == 120000, which silently skipped the 4K rows at 230000 (IPB high)
 * and 60000 (IPB Light) - 7 of the 22 low-level rows. R6's og_enc_words bumps
 * EVERY 4K row to level 6.1 (IPB, IPB Light and 24p alike, because the limit
 * being fixed is MaxFS = 38,400 macroblocks, not the bitrate). Keeping the
 * bitrate filter would leave those variants unable to record 3840x2560. */
void ogate_enclevel_apply(void *priv, int delta) {
  struct patch p[OG_ENC_N];
  char b[200];
  int i, n = 0, rc, rc_res, target;

  (void)priv;
  (void)delta;
  if (og_lvl_applied) {
    NotifyBox(2500, "OG: level already bumped");
    return;
  }
  if (og_encpool_applied) {
    /* The presets always apply encpool first, and EVERY encoder row that matters for
     * 4K/50p lives outside the 37-row window this loop scans (level words sit at
     * OG_ENC_TBL+20+48k; the HEVC 50p rows are k=139..142), so this pass cannot help
     * them. encpool's HFR group already raises those. Keep the old behaviour and the
     * caller guard at ogate_enable_all() - see analysis/CLAUDE_REVIEW_RECFIX.md. */
    NotifyBox(2500, "OG: encpool already patched levels");
    return;
  }
  if (og_lvl < 51 || og_lvl > 62) {
    NotifyBox(3000, "OG lvl: ogate.lvl=%d out of 51..62", og_lvl);
    return;
  }
  target = og_lvl;
  ogate_mode_line();
  memset(p, 0, sizeof(p));
  for (i = 0; i < (int)OG_ENC_N; i++) {
    uint32_t rec = OG_ENC_TBL + (uint32_t)i * OG_ENC_REC;
    uint32_t lv = *(volatile uint32_t *)(uintptr_t)(rec + OG_ENC_LEVEL_OFS);
    if (lv != 51u && lv != 52u)
      continue;
    if ((int)lv >= target)
      continue;
    p[n].addr = (uint8_t *)(uintptr_t)(rec + OG_ENC_LEVEL_OFS);
    p[n].old_value = lv;
    p[n].new_value = (uint32_t)target;
    p[n].size = 4;
    p[n].keep_rom_memtype = 1;
    p[n].description = "ogate encoder level bump";
    n++;
  }
  snprintf(b, sizeof(b), "enclevel: target=%d candidates=%d\n", target, n);
  ogate_log(b);
  if (n == 0) {
    ogate_log("enclevel: nothing to change\n");
    NotifyBox(3000, "OG lvl: nothing to bump");
    return;
  }
  rc_res = mmu_reserve_pages_for_patches(p, (unsigned)n);
  rc = apply_patches(p, (unsigned)n);
  snprintf(b, sizeof(b), "enclevel apply n=%d rc_res=%d rc=%d\n", n, rc_res,
           rc);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_lvl_applied = 1;
    NotifyBox(4000, "OG lvl: %d rec -> level %d", n, target);
  } else if (rc == E_PATCH_TOO_MANY_PATCHES) {
    ogate_log(
        "enclevel: E_PATCH_TOO_MANY_PATCHES - revert other groups first\n");
    NotifyBox(4000, "OG lvl: too many patches");
  } else {
    NotifyBox(3500, "OG lvl failed rc=0x%x", (unsigned)rc);
  }
}

static uint32_t og_mnav_obj;

void ogate_encsize2_apply(void *priv, int delta) {
  struct patch p[5];
  char b[220];
  int rc, rc_res;
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  uint32_t movw;
  uint32_t seq; /* "str r0,[r1] ; movw r0,#th(lo)" */

  (void)priv;
  (void)delta;
  if (og_encsz_applied) {
    NotifyBox(2500, "OG: enc size already patched");
    return;
  }
  ogate_mode_line();

  movw = ogate_encode_movw(0, th);
  seq = 0x6008u | (movw << 16); /* S4 */
  memset(p, 0, sizeof(p));

  /* S1: TBB redirect so index 5 (UHD 3840) enters the body at 0xE05CF0C4. */
  p[0].addr = (uint8_t *)(uintptr_t)OG_ENCSZ_TBB;
  p[0].old_value = OG_ENCSZ_TBB_OLD;
  p[0].new_value = OG_ENCSZ_TBB_NEW;
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate enc size S1 (tbb 3840)";

  /* S2: width for the shared body. */
  p[1].addr = (uint8_t *)(uintptr_t)OG_ENCSZ_S2;
  p[1].old_value = OG_ENCSZ_S2_OLD;
  p[1].new_value = ogate_encode_movw(0, 3840u);
  p[1].size = 4;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate enc size S2 (width 3840)";

  /* S3/S4: store width, then the movw height (low half). */
  p[2].addr = (uint8_t *)(uintptr_t)OG_ENCSZ_S4;
  p[2].old_value = OG_ENCSZ_S4_OLD;
  p[2].new_value = seq;
  p[2].size = 4;
  p[2].keep_rom_memtype = 1;
  p[2].description = "ogate enc size S4";

  /* S5: movw height (high half), then store it to [r2]. */
  p[3].addr = (uint8_t *)(uintptr_t)OG_ENCSZ_S5;
  p[3].old_value = OG_ENCSZ_S5_OLD;
  p[3].new_value = ((movw >> 16) | 0x60100000u); /* S5 */
  p[3].size = 4;
  p[3].keep_rom_memtype = 1;
  p[3].description = "ogate enc size S5";

  /* S6: pop, plus a dead trailing pop. */
  p[4].addr = (uint8_t *)(uintptr_t)OG_ENCSZ_S6;
  p[4].old_value = OG_ENCSZ_S6_OLD;
  p[4].new_value = OG_ENCSZ_S6_NEW;
  p[4].size = 4;
  p[4].keep_rom_memtype = 1;
  p[4].description = "ogate enc size S6";

  rc_res = mmu_reserve_pages_for_patches(p, 5);
  rc = apply_patches(p, 5);
  snprintf(b, sizeof(b),
           "encsize2 apply th=%d rc_res=%d rc=%d s1=0x%08X s2=0x%08X s4=0x%08X "
           "s5=0x%08X\n",
           (int)th, rc_res, rc, OG_ENCSZ_TBB_NEW, (unsigned)p[1].new_value,
           (unsigned)seq, (unsigned)p[3].new_value);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_encsz_applied = 1;
    /* Post-apply readback, one line: proves the TBB redirect really landed.
     * Without it the UHD path (size index 5) jumps into the middle of the new
     * body and the width is never stored - the V3.2 bug. */
    snprintf(b, sizeof(b), "encsize2: tbb=0x%08X s2=0x%08X\n",
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ENCSZ_TBB,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ENCSZ_S2);
    ogate_log(b);
    NotifyBox(3500, "OG encsize: 3840x%d", (int)th);
  } else {
    NotifyBox(3500, "OG encsize failed rc=0x%x", (unsigned)rc);
  }
}

int og_live_applied;

uint32_t og_live_addr[8];

uint32_t og_live_old[8];

int og_live_n;

void ogate_live_apply(void *priv, int delta) {
  char b[200];
  uint32_t a;

  (void)priv;
  (void)delta;
  ogate_mode_line();
  if (og_live_applied) {
    NotifyBox(2500, "OG: live window already patched");
    return;
  }
  og_live_n = 0;
  for (a = OG_LIVE_LO; a < OG_LIVE_HI; a += 4u) {
    uint32_t v = *(volatile uint32_t *)(uintptr_t)a;
    uint32_t nv = 0;
    if (v == OG_LIVE_W1_OLD)
      nv = OG_LIVE_W1_NEW;
    else if (v == OG_LIVE_W2_OLD)
      nv = OG_LIVE_W2_NEW;
    if (!nv || og_live_n >= 8)
      continue;
    og_live_addr[og_live_n] = a;
    og_live_old[og_live_n] = v;
    og_live_n++;
    *(volatile uint32_t *)(uintptr_t)a = nv;
    ogate_clean_ram_u32(a);
    snprintf(b, sizeof(b), "live win @0x%08X: 0x%08X -> 0x%08X\n", (unsigned)a,
             (unsigned)v, (unsigned)nv);
    ogate_log(b);
  }
  if (og_live_n == 0) {
    ogate_log("live win: no stock 3368 window found in 0x33E000..0x33F000\n");
    NotifyBox(3000, "OG live: nothing found");
    return;
  }
  og_live_applied = 1;
  og_live_armed = 1;
  snprintf(b, sizeof(b), "live win: %d word(s) patched\n", og_live_n);
  ogate_log(b);
  NotifyBox(3500, "OG live: %d word(s) -> 4000", og_live_n);
}

int og_enclive_applied;

uint32_t og_enclive_addr[16];

uint32_t og_enclive_old[16];

int og_enclive_n;

void ogate_encsize_live_apply(void *priv, int delta) {
  char b[200];
  uint32_t a, th;

  (void)priv;
  (void)delta;
  ogate_mode_line();
  if (og_enclive_applied) {
    NotifyBox(2500, "OG: live enc size already patched");
    return;
  }
  th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  og_enclive_n = 0;
  for (a = OG_ENC_LIVE_LO; a + 4u < OG_ENC_LIVE_HI; a += 4u) {
    uint32_t w = *(volatile uint32_t *)(uintptr_t)a;
    uint32_t h = *(volatile uint32_t *)(uintptr_t)(a + 4u);
    if (w != OG_ENC_LIVE_W || h != OG_ENC_LIVE_H)
      continue;
    if (og_enclive_n >= 16)
      break;
    og_enclive_addr[og_enclive_n] = a + 4u;
    og_enclive_old[og_enclive_n] = h;
    og_enclive_n++;
    *(volatile uint32_t *)(uintptr_t)(a + 4u) = th;
    ogate_clean_ram_u32(a + 4u);
    snprintf(b, sizeof(b), "live enc @0x%08X: 3840x%d -> 3840x%d\n",
             (unsigned)a, (int)h, (int)th);
    ogate_log(b);
  }
  if (og_enclive_n == 0) {
    ogate_log("live enc: no 3840x2160 pair found in 0x23200..0x24000\n");
    NotifyBox(3000, "OG live enc: nothing found");
    return;
  }
  og_enclive_applied = 1;
  og_live_armed = 1;
  snprintf(b, sizeof(b), "live enc: %d pair(s) patched to %d\n", og_enclive_n,
           (int)th);
  ogate_log(b);
  NotifyBox(3500, "OG live enc: %d pair(s) -> %d", og_enclive_n, (int)th);
}

void ogate_live_repatch(void) {
  uint32_t a, th;

  if (!og_live_armed)
    return;
  th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);

  /* Patch #10: live RAM 3840x2160 pairs -> 3840xth.
   * Stop 8 bytes early: the body reads both [a] and [a+4]. */
  for (a = OG_ENC_LIVE_LO; a + 4u < OG_ENC_LIVE_HI; a += 4u) {
    if (*(volatile uint32_t *)(uintptr_t)a == OG_ENC_LIVE_W &&
        *(volatile uint32_t *)(uintptr_t)(a + 4u) == OG_ENC_LIVE_H) {
      ogate_record_ram_write(og_enclive_addr, og_enclive_old, &og_enclive_n, 16,
                             a + 4u, OG_ENC_LIVE_H);
      og_enclive_applied = 1;
      *(volatile uint32_t *)(uintptr_t)(a + 4u) = th;
      ogate_clean_ram_u32(a + 4u);
    }
  }
  /* Patch #9: live sensor window 3368 -> 4000. */
  for (a = OG_LIVE_LO; a < OG_LIVE_HI; a += 4u) {
    uint32_t v = *(volatile uint32_t *)(uintptr_t)a;
    uint32_t nv = 0;
    if (v == OG_LIVE_W1_OLD)
      nv = OG_LIVE_W1_NEW;
    else if (v == OG_LIVE_W2_OLD)
      nv = OG_LIVE_W2_NEW;
    if (nv) {
      ogate_record_ram_write(og_live_addr, og_live_old, &og_live_n, 8, a, v);
      og_live_applied = 1;
      *(volatile uint32_t *)(uintptr_t)a = nv;
      ogate_clean_ram_u32(a);
    }
  }
}

/* armed, waiting for the REC key            */
/* 4K50/60p only ROM-proven difference on the record path: encdrwrapSetH26XEncodeParam
 * (0xE05ACEE4) writes [CVramParam+0x78] = 0x67 when the width is 3840/4096 AND fps is
 * 50000/60000 (0xE05ACFE8..E05AD032); at 24/25/30p the same field is 0. Stock only ever
 * pairs that flag with 2160 lines. Forcing it to 0 makes 50p take the same encode-param
 * path as the working 25p, which is the decisive experiment from
 * analysis/CLAUDE_4K50_REC_ROUND3.md section 5.2. */
static int og_hfr_flag_applied;

void ogate_hfrflag_apply(void *priv, int delta) {
  struct patch p[1];
  int rc, rc_res;
  (void)priv;
  (void)delta;
  if (og_hfr_flag_applied) {
    NotifyBox(2500, "OG: hfr flag already patched");
    return;
  }
  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)0xE05AD030u;
  p[0].old_value = 0x2067E003u; /* b.n + movs r0,#0x67 */
  p[0].new_value = 0x2000E003u; /* b.n + movs r0,#0    */
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate hfr encode flag 0x67 -> 0";
  rc_res = mmu_reserve_pages_for_patches(p, 1);
  rc = apply_patches(p, 1);
  {
    char b[128];
    snprintf(b, sizeof(b), "hfrflag apply @0xE05AD030 rc_res=%d rc=%d\n", rc_res, rc);
    ogate_log(b);
  }
  if (rc == E_PATCH_OK) {
    og_hfr_flag_applied = 1;
    NotifyBox(3500, "OG: HFR flag 0x67 -> 0 (test)\nrevert needs reboot");
  } else {
    NotifyBox(3500, "OG: hfr flag patch failed rc=%d", rc);
  }
}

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

/* HFR-only (50/60p) FULL STOCK Ring=7 + CME=10 encoder pool:
 *   Keep M1 (105.50 MiB for 7 * 15.00 MiB) in Heap 5 (106.58 MiB total) and move
 *   M2 (13.00 MiB for 10 * 1.25 MiB) + M3 (6.75 MiB for 10 * 0.625 MiB) + M4 (100 KiB)
 *   to Heap 11 (482.38 MiB total), funded by -28 MiB on Pool 11 sl/sl2 (-8 MiB B1/B2 +
 *   -20 MiB M2..M4). C1/R1 (CodecMgr) and C2/R2 (MovRecState) stay completely stock
 *   (CME=10, Ring=7), preventing Frame 7 CvramPrmTable overflow (CodecMgr.c:653). */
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

/* 10-bit 50p: redirect Suite A to the 166.08 MiB heap-5 layout (kind 1 constructor).
 * Stock opener 0xE0770BA0: kind 0 -> bl 0xE076F78A (heap 5 = 106.58 MiB), kind 1 -> bl
 * 0xE076F8C4 (request 0x80 / template 0xE0F3FB28, heap 5 = 166.08 MiB). With 166 MiB in
 * Heap 5, Ring=7 (M1 105.00) + M2 13.00 + M3 6.75 + M4 0.10 = 124.85 MiB all fit there, so
 * 10-bit 50p can keep M2..M4 in Heap 5 as the working 10-bit 25p clip did. The instruction
 * at 0xE0770BCC is `bl 0xE076F78A` = word 0xFDDDF7FE; `bl 0xE076F8C4` = 0xFE7AF7FE. */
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

/* The HEVC 10-bit UHD rows that the encpool groups above do NOT cover. They are still
 * at HEVC level 5.1/5.2 in stock, and level 5.x MaxLumaPs is 8,912,896 while an open-gate
 * frame is 3840x2560 = 9,830,400, so any of these rows cannot encode 4K50 open gate. The
 * 50p/60p rows (139..142) and the 24/25/30p rows (143..151) are patched by
 * ogate_encpool_apply(), but these 30 HEVC rows with 4K-class bitrates (170..470 Mbit) were
 * left out, and there is no public mapping telling which of them Canon picks for a given
 * quality/fps pair. Raising them all costs ~7 patch slots after the merge in
 * ogate_apply_cells(). Generated from gang100.bin: rows where f8==1 (10-bit), f1==6,
 * kbps>=170000 and level<60. */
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

uint32_t og_encpool_paddrs[24];

int og_encpool_np;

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
  if (og_hfr_10bit) {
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

/* 1-click fallback if REC hits Err70 / H.264 MaxFS limit: bump level
 * to 6.1. Frees the 7-slot 0xE1F80BAC table first if needed to stay under
 * MAX_PATCHES.
 */
static void ogate_level61_quick(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_tbl_applied && num_patches + 15 > MAX_PATCHES) {
    ogate_unpatch_addrs(og_tbl_paddrs, og_tbl_np);
    og_tbl_np = 0;
    og_tbl_applied = 0;
    ogate_log("level61: freed table slot to fit MAX_PATCHES\n");
  }
  if (og_lvl < 61)
    og_lvl = 61;
  ogate_enclevel_apply(0, 0);
  ogate_verify(0, 0);
}

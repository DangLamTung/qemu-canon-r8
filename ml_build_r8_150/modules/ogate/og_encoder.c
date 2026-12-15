/* ogate: movie encoder: size index, class, level, encsize2, live re-patch. */

#include "ogate.h"

int og_pbidx_applied = 0;
int og_enccls_applied = 0;
int og_encsz_applied = 0;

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
int og_lvl_applied = 0;

/* Patch #6: raise every level-51/52 encoder record to ogate.lvl (3840x2560 =
 * 38400 MB/frame needs level >= 6.0). The bitrate is not filtered. */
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
  p[1].new_value = ogate_encode_movw(0, (uint32_t)og_tw);
  p[1].size = 4;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate enc size S2 (width)";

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
    NotifyBox(3500, "OG encsize: %dx%d", og_tw, (int)th);
  } else {
    NotifyBox(3500, "OG encsize failed rc=0x%x", (unsigned)rc);
  }
}

int og_live_applied = 0;
static uint32_t og_live_addr[8];
static uint32_t og_live_old[8];
static int og_live_n;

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

int og_enclive_applied = 0;
/* 32: each pair can need two words (H, and W in the 6K experiment). */
static uint32_t og_enclive_addr[32];
static uint32_t og_enclive_old[32];
static int og_enclive_n;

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
    /* 4K keeps the old 16-pair cap; 6K stores two words per pair. */
    if (og_enclive_n >= ((uint32_t)og_tw != OG_ENC_LIVE_W ? 30 : 16))
      break;
    og_enclive_addr[og_enclive_n] = a + 4u;
    og_enclive_old[og_enclive_n] = h;
    og_enclive_n++;
    *(volatile uint32_t *)(uintptr_t)(a + 4u) = th;
    ogate_clean_ram_u32(a + 4u);
    if ((uint32_t)og_tw != OG_ENC_LIVE_W) {
      og_enclive_addr[og_enclive_n] = a;
      og_enclive_old[og_enclive_n] = w;
      og_enclive_n++;
      *(volatile uint32_t *)(uintptr_t)a = (uint32_t)og_tw;
      ogate_clean_ram_u32(a);
    }
    snprintf(b, sizeof(b), "live enc @0x%08X: 3840x%d -> %dx%d\n",
             (unsigned)a, (int)h, og_tw, (int)th);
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
      ogate_record_ram_write(og_enclive_addr, og_enclive_old, &og_enclive_n, 32,
                             a + 4u, OG_ENC_LIVE_H);
      og_enclive_applied = 1;
      *(volatile uint32_t *)(uintptr_t)(a + 4u) = th;
      ogate_clean_ram_u32(a + 4u);
      if ((uint32_t)og_tw != OG_ENC_LIVE_W) {
        ogate_record_ram_write(og_enclive_addr, og_enclive_old, &og_enclive_n, 32,
                               a, OG_ENC_LIVE_W);
        *(volatile uint32_t *)(uintptr_t)a = (uint32_t)og_tw;
        ogate_clean_ram_u32(a);
      }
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

/* Undo the pbidx patches; returns 1 if anything was reverted. */
int ogate_pbidx_revert(void) {
  char b[256];
  if (!og_pbidx_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_PB_SIZEIDX_ADDR);
  unpatch_memory((uintptr_t)OG_PB_COMPATI_OK_ADDR);
  unpatch_memory((uintptr_t)OG_PB_SZIDX2_ADDR);
  og_pbidx_applied = 0;
  snprintf(b, sizeof(b), "revert pbidx now=0x%08X\n",
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_PB_SIZEIDX_ADDR);
  ogate_log(b);
  return 1;
}

/* Undo the enccls patches; returns 1 if anything was reverted. */
int ogate_enccls_revert(void) {
  char b[256];
  if (!og_enccls_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_ENC_CLASS_ADDR);
  og_enccls_applied = 0;
  snprintf(b, sizeof(b), "revert enccls now=0x%08X\n",
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ENC_CLASS_ADDR);
  ogate_log(b);
  return 1;
}

/* Undo the lvl patches; returns 1 if anything was reverted. */
int ogate_lvl_revert(void) {
  if (!og_lvl_applied)
    return 0;
  int i;
  for (i = 0; i < (int)OG_ENC_N; i++) {
    uint32_t rec = OG_ENC_TBL + (uint32_t)i * OG_ENC_REC;
    unpatch_memory((uintptr_t)(rec + OG_ENC_LEVEL_OFS));
  }
  og_lvl_applied = 0;
  ogate_log("revert enclevel done\n");
  return 1;
}

/* Undo the enclive patches; returns 1 if anything was reverted. */
int ogate_enclive_revert(void) {
  if (!og_enclive_applied)
    return 0;
  int j;
  for (j = 0; j < og_enclive_n; j++) {
    *(volatile uint32_t *)(uintptr_t)og_enclive_addr[j] = og_enclive_old[j];
    ogate_clean_ram_u32(og_enclive_addr[j]);
  }
  og_enclive_n = 0;
  og_enclive_applied = 0;
  ogate_log("revert live enc done\n");
  return 1;
}

/* Undo the live patches; returns 1 if anything was reverted. */
int ogate_live_revert(void) {
  if (!og_live_applied)
    return 0;
  int j;
  for (j = 0; j < og_live_n; j++) {
    *(volatile uint32_t *)(uintptr_t)og_live_addr[j] = og_live_old[j];
    ogate_clean_ram_u32(og_live_addr[j]);
  }
  og_live_n = 0;
  og_live_applied = 0;
  ogate_log("revert live window done\n");
  return 1;
}

/* Undo the encsz patches; returns 1 if anything was reverted. */
int ogate_encsz_revert(void) {
  if (!og_encsz_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_ENCSZ_TBB);
  unpatch_memory((uintptr_t)OG_ENCSZ_S2);
  unpatch_memory((uintptr_t)OG_ENCSZ_S4);
  unpatch_memory((uintptr_t)OG_ENCSZ_S5);
  unpatch_memory((uintptr_t)OG_ENCSZ_S6);
  og_encsz_applied = 0;
  ogate_log("revert encsize2 done\n");
  return 1;
}

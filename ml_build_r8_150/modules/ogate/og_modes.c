/* ogate: Open Gate presets, enable-all and revert orchestration. */

#include "ogate.h"

static void ogate_auto_cycle_lv(void);
static void ogate_finish_deferred_revert(void);
static void ogate_apply_height(uint32_t th);
static void ogate_apply_preset(int idx);
static void ogate_video_ar_select(void *priv, int delta);

int og_pbidx_applied;

int og_enccls_applied;

int og_tbl_applied;

int og_scaler_applied;

int og_encpool_applied;

int og_encsz_applied;

int og_orcap_applied;

int og_devpath_applied;

int og_orcactrl_applied;

int og_sblob_applied;

int og_canvas_applied;

int og_postdev_applied;

volatile int og_defer_revert;

int og_armed_valid;

int og_allow_hfr;

int og_hfr_10bit;

/* preset riêng cho 10-bit 4K50: dùng M1 106.25 MiB */
static int og_force_sblob;

static int og_armed_crop;

static int og_armed_res;

static int og_armed_fps;

volatile int og_mode_changed;

int og_applied_th;

int ogate_want_sblob(void) {
  return (og_slot_mode == 2 || og_force_sblob);
}

void ogate_arm_mode_snapshot(void) {
  og_armed_crop = video_mode_crop;
  og_armed_res = video_mode_resolution;
  og_armed_fps = video_mode_fps;
  og_mode_changed = 0;
  og_armed_valid = 1;
}

int og_auto_return_lv;

int og_safe_ticks;

static void ogate_auto_cycle_lv(void) {
  extern void gui_stop_menu(void);
  og_safe_ticks = 0;
  gui_stop_menu();
  msleep(400);
  fake_simple_button(OG_BGMT_MENU);
}

static void ogate_finish_deferred_revert(void) {
  if (og_mnav_applied) {
    ogate_restore_mnav_ram();
    og_mnav_applied = 0;
    ogate_log("revert mnav done\n");
  }
  if (og_sblob_applied) {
    ogate_restore_blobs_ram();
    og_sblob_applied = 0;
    ogate_log("revert sblob done\n");
  }
  og_defer_revert = 0;
}

/* Revert everything this module applied, without a reboot.
 * unpatch_memory() is the patch API's counterpart to apply_patches(). */
void ogate_revert_impl(int force_ram) {
  char b[256];
  int i, ok = 0;

  if (!og_applied && !og_tbl_applied && !og_pbidx_applied &&
      !og_enccls_applied && !og_imgh_applied && !og_senwin_applied &&
      !og_lvl_applied && !og_scaler_applied && !og_encsz_applied &&
      !og_live_applied && !og_enclive_applied && !og_orcap_applied &&
      !og_devpath_applied && !og_orcactrl_applied && !og_sblob_applied &&
      !og_ae_applied && !og_postdev_applied && !og_encpool_applied &&
      !og_canvas_applied && !og_timing_applied && !og_sapall_applied &&
      !og_hivtbl_applied && !og_mvraw_applied && !og_sapio_applied &&
      !og_obi_applied && !og_shditg_applied && !og_cshd_applied &&
      !og_mnav_applied && !og_slot_applied && !og_slot_pending &&
      !og_live_armed && !og_sblob_pending && !og_apply_pending &&
      !og_defer_revert && !og_orcadisp_applied) {
    NotifyBox(2500, "OG: nothing applied");
    return;
  }

  /* Disarm pending apply & 1 Hz / REC re-patch FIRST so CBRs cannot
   * re-dirty RAM mid-revert. */
  og_sblob_pending = 0;
  og_slot_pending = 0;
  og_apply_pending = 0;
  og_live_armed = 0;
  og_armed_valid = 0;
  og_mode_changed = 0;
  og_allow_hfr = 0;
  og_hfr_10bit = 0;
  og_force_sblob = 0;

  if (!force_ram && (og_sblob_applied || og_mnav_applied) &&
      !ogate_safe_point()) {
    og_defer_revert = 1;
    og_auto_return_lv = 1;
    ogate_log("revert: auto-cycling Canon MENU to enter safe point\n");
    ogate_auto_cycle_lv();
    NotifyBox(5000, "OG revert: press Canon MENU or PLAY once");
    return;
  }

  if (og_pbidx_applied) {
    unpatch_memory((uintptr_t)OG_PB_SIZEIDX_ADDR);
    unpatch_memory((uintptr_t)OG_PB_COMPATI_OK_ADDR);
    unpatch_memory((uintptr_t)OG_PB_SZIDX2_ADDR);
    og_pbidx_applied = 0;
    snprintf(b, sizeof(b), "revert pbidx now=0x%08X\n",
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_PB_SIZEIDX_ADDR);
    ogate_log(b);
    ok++;
  }

  if (og_enccls_applied) {
    unpatch_memory((uintptr_t)OG_ENC_CLASS_ADDR);
    og_enccls_applied = 0;
    snprintf(b, sizeof(b), "revert enccls now=0x%08X\n",
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ENC_CLASS_ADDR);
    ogate_log(b);
    ok++;
  }
  if (og_imgh_applied) {
    unpatch_memory((uintptr_t)OG_IMGH_COL6_ADDR);
    unpatch_memory((uintptr_t)OG_IMGH_COL13_ADDR);
    og_imgh_applied = 0;
    snprintf(b, sizeof(b), "revert imgsize now: 0x%08X 0x%08X\n",
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_IMGH_COL6_ADDR,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_IMGH_COL13_ADDR);
    ogate_log(b);
    ok++;
  }

  if (og_slot_applied) {
    ogate_unpatch_addrs(og_slot_paddrs, og_slot_np);
    og_slot_np = 0;
    if (og_dafmode_np > 0) {
      ogate_unpatch_addrs(og_dafmode_paddrs, og_dafmode_np);
      og_dafmode_np = 0;
    }
    if (og_dafcap_np > 0) {
      ogate_unpatch_addrs(og_dafcap_paddrs, og_dafcap_np);
      og_dafcap_np = 0;
    }
    og_slot_applied = 0;
    snprintf(b, sizeof(b),
             "revert slot13 now=%d dafmode=0x%08X dafcap=0x%08X\n",
             (int)*(volatile uint32_t *)(uintptr_t)OG_SLOT_ROW13_ADDR,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_DAFMODE_W0_ADDR,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_DAFCAP_MAIN_LIT);
    ogate_log(b);
    ok++;
  }
  if (og_lvl_applied) {
    int i;
    for (i = 0; i < (int)OG_ENC_N; i++) {
      uint32_t rec = OG_ENC_TBL + (uint32_t)i * OG_ENC_REC;
      unpatch_memory((uintptr_t)(rec + OG_ENC_LEVEL_OFS));
    }
    og_lvl_applied = 0;
    ogate_log("revert enclevel done\n");
    ok++;
  }
  if (og_senwin_applied) {
    unpatch_memory((uintptr_t)OG_SENWIN_W1_ADDR);
    unpatch_memory((uintptr_t)OG_SENWIN_W2_ADDR);
    og_senwin_applied = 0;
    snprintf(b, sizeof(b), "revert senwin now: 0x%08X 0x%08X\n",
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_SENWIN_W1_ADDR,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_SENWIN_W2_ADDR);
    ogate_log(b);
    ok++;
  }
  if (og_applied) {
    unpatch_memory((uintptr_t)OG_INSN_ADDR);
    og_applied = 0;
    ok++;
    snprintf(b, sizeof(b),
             "revert vsize insn @0x%08X -> reads 0x%08X, vsize(2,6)=%d\n",
             (unsigned)OG_INSN_ADDR,
             (unsigned)*(volatile uint32_t *)OG_INSN_ADDR, ogate_vsize(2, 6));
    ogate_log(b);
  }

  if (og_cshd_applied) {
    ogate_unpatch_addrs(og_cshd_paddrs, og_cshd_np);
    og_cshd_np = 0;
    og_cshd_applied = 0;
    ogate_log("revert cshd done\n");
    ok++;
  }

  if (og_shditg_applied) {
    unpatch_memory((uintptr_t)OG_SHDITG_LIT);
    og_shditg_applied = 0;
    ogate_log("revert shditg done\n");
    ok++;
  }

  if (og_obi_applied) {
    unpatch_memory((uintptr_t)OG_OBI_LIT);
    og_obi_applied = 0;
    ogate_log("revert obi done\n");
    ok++;
  }

  if (og_sapio_applied) {
    unpatch_memory((uintptr_t)OG_SAPIO1_LIT);
    unpatch_memory((uintptr_t)OG_SAPIO_LIT);
    og_sapio_applied = 0;
    ogate_log("revert sapio done\n");
    ok++;
  }

  if (og_mvraw_applied) {
    unpatch_memory((uintptr_t)OG_MVRAW_LIT);
    og_mvraw_applied = 0;
    ogate_log("revert mvraw done\n");
    ok++;
  }

  if (og_hivtbl_applied) {
    ogate_unpatch_addrs(og_hivtbl_paddrs, og_hivtbl_np);
    og_hivtbl_np = 0;
    og_hivtbl_applied = 0;
    ogate_log("revert hivtbl done\n");
    ok++;
  }

  if (og_sapall_applied) {
    ogate_hivshd_bypass_revert();
    ogate_orbit_ram_revert();
    ogate_unpatch_addrs(og_sapall_paddrs, og_sapall_np);
    og_sapall_np = 0;
    og_sapall_applied = 0;
    ogate_log("revert sapall done\n");
    ok++;
  }

  if (og_timing_applied) {
    ogate_unpatch_addrs(og_timing_paddrs, og_timing_np);
    og_timing_np = 0;
    og_timing_applied = 0;
    ogate_log("revert timing done\n");
    ok++;
  }

  if (og_encpool_applied) {
    ogate_unpatch_addrs(og_encpool_paddrs, og_encpool_np);
    og_encpool_np = 0;
    og_encpool_applied = 0;
    ogate_log("revert encpool done\n");
    ok++;
  }

  if (og_postdev_applied) {
    for (i = 0; i < OG_POST_SLOTS_N; i++) {
      *(volatile uint32_t *)(uintptr_t)og_post_slots[i] = og_post_stock[i];
      ogate_clean_ram_u32(og_post_slots[i]);
    }
    ogate_lv_win_revert();
    og_postdev_applied = 0;
    ogate_log("revert postdev done\n");
    ok++;
  }

  if (og_canvas_applied) {
    ogate_unpatch_addrs(og_canvas_paddrs, og_canvas_np);
    og_canvas_np = 0;
    og_canvas_applied = 0;
    ogate_log("revert canvas done\n");
    ok++;
  }

  if (og_ae_applied) {
    ogate_unpatch_addrs(og_ae_paddrs, og_ae_np);
    og_ae_np = 0;
    og_ae_applied = 0;
    ogate_log("revert aegrid done\n");
    ok++;
  }

  if (og_mnav_applied || og_sblob_applied) {
    if (force_ram || ogate_safe_point()) {
      if (og_mnav_applied)
        ok++;
      if (og_sblob_applied)
        ok++;
      ogate_finish_deferred_revert();
    } else {
      og_defer_revert = 1;
      ogate_log("revert mnav/sblob deferred until safe point\n");
    }
  }

  if (og_orcadisp_applied) {
    unpatch_memory((uintptr_t)OG_ORCADISP_1_ADDR);
    unpatch_memory((uintptr_t)OG_ORCADISP_2_ADDR);
    og_orcadisp_applied = 0;
    ogate_log("revert orcadisp done\n");
    ok++;
  }

  if (og_orcactrl_applied) {
    unpatch_memory((uintptr_t)OG_ORCAC_TBB);
    unpatch_memory((uintptr_t)OG_ORCAC_C20);
    unpatch_memory((uintptr_t)OG_ORCAC_C24);
    unpatch_memory((uintptr_t)OG_ORCAC_C28);
    unpatch_memory((uintptr_t)OG_ORCAC_C2C);
    unpatch_memory((uintptr_t)OG_MOVREC1_H);
    unpatch_memory((uintptr_t)OG_MOVREC2_LO);
    unpatch_memory((uintptr_t)OG_MOVREC2_HI);
    og_orcactrl_applied = 0;
    ogate_log("revert orcactrl done\n");
    ok++;
  }

  if (og_orcap_applied) {
    unpatch_memory((uintptr_t)OG_ORCAP_H);
    og_orcap_applied = 0;
    ogate_log("revert orcaparam done\n");
    ok++;
  }

  if (og_devpath_applied) {
    unpatch_memory((uintptr_t)OG_DEVPATH_LIT0);
    unpatch_memory((uintptr_t)OG_DEVPATH_LIT1);
    unpatch_memory((uintptr_t)OG_DEVPATH_LIT2);
    unpatch_memory((uintptr_t)OG_DEVPATH_LIT3);
    og_devpath_applied = 0;
    ogate_log("revert devpath done\n");
    ok++;
  }

  if (og_scaler_applied) {
    unpatch_memory((uintptr_t)OG_DEV_LIT);
    unpatch_memory((uintptr_t)OG_MD_LIT);
    og_scaler_applied = 0;
    og_scaler_inh_patched = 0;
    ogate_log("revert scaler done\n");
    ok++;
  }

  if (og_enclive_applied) {
    int j;
    for (j = 0; j < og_enclive_n; j++) {
      *(volatile uint32_t *)(uintptr_t)og_enclive_addr[j] = og_enclive_old[j];
      ogate_clean_ram_u32(og_enclive_addr[j]);
    }
    og_enclive_n = 0;
    og_enclive_applied = 0;
    ogate_log("revert live enc done\n");
    ok++;
  }

  if (og_live_applied) {
    int j;
    for (j = 0; j < og_live_n; j++) {
      *(volatile uint32_t *)(uintptr_t)og_live_addr[j] = og_live_old[j];
      ogate_clean_ram_u32(og_live_addr[j]);
    }
    og_live_n = 0;
    og_live_applied = 0;
    ogate_log("revert live window done\n");
    ok++;
  }

  if (og_encsz_applied) {
    unpatch_memory((uintptr_t)OG_ENCSZ_TBB);
    unpatch_memory((uintptr_t)OG_ENCSZ_S2);
    unpatch_memory((uintptr_t)OG_ENCSZ_S4);
    unpatch_memory((uintptr_t)OG_ENCSZ_S5);
    unpatch_memory((uintptr_t)OG_ENCSZ_S6);
    og_encsz_applied = 0;
    ogate_log("revert encsize2 done\n");
    ok++;
  }

  if (og_tbl_applied) {
    ogate_unpatch_addrs(og_tbl_paddrs, og_tbl_np);
    og_tbl_np = 0;
    og_tbl_applied = 0;
    ok++;
    for (i = 0; i < OG_TBL_COUNT; i++) {
      uint32_t rec = OG_TBL_BASE + (uint32_t)(OG_TBL_FIRST + i) * OG_TBL_STRIDE;
      snprintf(b, sizeof(b), "revert rec[%d] height now %d\n", OG_TBL_FIRST + i,
               (int)*(volatile uint32_t *)(rec + 4));
      ogate_log(b);
    }
  }

  og_applied_th = 0;
  snprintf(ogate_msg, sizeof(ogate_msg), "reverted");
  if (og_defer_revert)
    NotifyBox(4000, "OG reverted (%d grp, RAM deferred)", ok);
  else
    NotifyBox(4000, "OG reverted (%d group(s))", ok);
}

void ogate_revert(void *priv, int delta) {
  (void)priv;
  (void)delta;
  ogate_revert_impl(0);
}

static const int og_video_ar_heights[5] = {2560, 2024, 1920, 1608, 1424};

static const char *const og_video_ar_names[5] = {
    "3:2 OpenGate (2560)", "1.90:1 DCI (2024)",  "2.00:1 Univis (1920)",
    "2.39:1 Scope (1608)", "2.70:1 XPan (1424)",
};

/* Apply an output height: revert whatever the previous height applied, then
 * run the full enable. ogate_revert() clears og_allow_hfr on purpose (a
 * plain revert must return to 24-30p), so the HFR guard the caller set is
 * saved and restored around the revert - otherwise enable_all() silently
 * takes the slot0 branch and records at
 * <= 30 fps while the log claims sblob/row6 (review HIGH #1). */
static void ogate_apply_height(uint32_t th) {
  int keep_hfr = og_allow_hfr;
  int keep_hfr10 = og_hfr_10bit;
  int keep_sblob = og_force_sblob;

  og_th = th;
  if (og_encsz_applied || og_orcactrl_applied || og_scaler_applied ||
      og_tbl_applied || og_orcap_applied || og_devpath_applied ||
      og_postdev_applied || og_encpool_applied) {
    if (og_applied_th != (int)th) {
      ogate_revert(0, 0);
      if (og_defer_revert)
        return;
    }
  }
  og_allow_hfr = keep_hfr;
  og_hfr_10bit = keep_hfr10;
  og_force_sblob = keep_sblob;
  ogate_enable_all(0, 0);
  og_applied_th = og_th;
}

static void ogate_apply_preset(int idx) {
  if (idx < 0 || idx > 4)
    idx = 0;
  og_video_ar = idx;
  ogate_apply_height(og_video_ar_heights[idx]);
}

static void ogate_video_ar_select(void *priv, int delta) {
  int idx = og_video_ar;
  (void)priv;
  idx = (idx + (delta < 0 ? 4 : 1)) % 5;
  og_video_ar = idx;
  og_th = og_video_ar_heights[idx];
  NotifyBox(2500, "Video Aspect: %s", og_video_ar_names[idx]);
}

void ogate_apply_xpan_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  ogate_apply_preset(4);
}

void ogate_apply_scope_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  ogate_apply_preset(3);
}

void ogate_apply_univis_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  ogate_apply_preset(2);
}

void ogate_apply_dci_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  ogate_apply_preset(1);
}

void ogate_apply_og32_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_sblob_applied) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_allow_hfr = 0;
  og_hfr_10bit = 0;
  og_force_sblob = 0;
  ogate_log("preset: Open Gate 8/10-bit (24/25/30p)\n");
  ogate_apply_preset(0);
}

void ogate_apply_og32_30p(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_slot_applied) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_allow_hfr = 0;
  og_hfr_10bit = 0;
  og_force_sblob = 1;
  ogate_log("preset: Open Gate slot6 sblob exp (T2=1330/T6=13400us)\n");
  ogate_apply_preset(0);
}

void ogate_apply_og32_hfr(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_sblob_applied || (og_slot_applied && !og_allow_hfr)) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_force_sblob = 0;
  og_allow_hfr = 1;
  if (og_lvl < 61)
    og_lvl = 61;
  ogate_log("preset: Open Gate 50/60p (slot0 row6->0, fps guard <= 60)\n");
  ogate_apply_preset(0);
}

/* Separate 10-bit 4K50 preset: same geometry as the 50/60p preset but M1 106.25 MiB, so the
 * proven 8-bit layout (M1 105.50) is never changed by 10-bit experiments. */
void ogate_apply_og32_hfr10(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_sblob_applied || (og_slot_applied && !og_allow_hfr)) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_force_sblob = 0;
  og_allow_hfr = 1;
  og_hfr_10bit = 1;
  if (og_lvl < 61)
    og_lvl = 61;
  ogate_log("preset: Open Gate 50/60p 10-bit (ring7/cme10, SuiteA 0x80 heap5=166M, M2..M4 heap5)\n");
  ogate_apply_preset(0);
}

/* 4K50 "Tall" preset (experiment): see CLAUDE_REVIEW_4K50_PLAN.md */
void ogate_apply_og50_tall(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_sblob_applied || (og_slot_applied && !og_allow_hfr)) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_force_sblob = 0;
  og_allow_hfr = 1;
  if (og_lvl < 61)
    og_lvl = 61;
  ogate_log("preset: 4K50 Tall 3840x2384 (slot0 row6->0)\n");
  ogate_apply_height(2384u);
}

/* 1-click enable: applies the verified Open Gate / Video Aspect groups,
 * then logs full verification to ML/LOGS/OGATE.LOG. */
void ogate_enable_all(void *priv, int delta) {
  (void)priv;
  (void)delta;
  /* Mutual exclusion with xpan_mmu: prevents overflowing the 24-page MMU L2
   * budget. */
  if (*(volatile uint32_t *)(uintptr_t)0xE1F8E11Cu != 316u) {
    og_apply_pending = 0;
    ogate_log("enable-all: refused - xpan_mmu is active\n");
    NotifyBox(4000, "OG: turn Native Aspect (XPan) OFF first");
    return;
  }
  /* Mutual exclusion with MLV RAW video (raw_lv_request holds LiveView RAW
   * DMA
   * + RAM). */
  {
    extern int raw_lv_is_enabled(void);
    if (raw_lv_is_enabled()) {
      og_apply_pending = 0;
      ogate_log("enable-all: refused - RAW video (mlv_lite) is active\n");
      NotifyBox(4000, "OG: turn RAW video OFF first");
      return;
    }
  }
  /* Open Gate 4120-row sensor patch requires full 4K readout, not Standby:
   * Low res. (row=16 slot=9). Best-effort: try turning 0x800000D8 OFF via
   * prop_write_int() when property writes are enabled, wait up to 400 ms
   * for Canon to accept; if it stays ON, refuse safely as before. */
  if (video_mode_standby_low_res) {
    extern int prop_write_available(void);
    extern int prop_write_int(unsigned property, int value);
    if (prop_write_available() && prop_write_int(0x800000D8u, 0)) {
      int w;
      for (w = 0; w < 8 && video_mode_standby_low_res; w++)
        msleep(50);
      ogate_log(video_mode_standby_low_res
                    ? "enable-all: auto-off Standby Low res -> IGNORED\n"
                    : "enable-all: auto-off Standby Low res -> ACCEPTED\n");
    }
  }
  if (video_mode_standby_low_res) {
    og_apply_pending = 0;
    ogate_log("enable-all: refused - Canon Standby: Low res. is ON\n");
    NotifyBox(4500, "OG: set Canon Standby Low res -> OFF");
    return;
  }
  if ((og_encsz_applied || og_orcactrl_applied || og_scaler_applied ||
       og_tbl_applied || og_devpath_applied || og_postdev_applied ||
       og_encpool_applied) &&
      og_applied_th != 0 && og_applied_th != og_th) {
    ogate_revert(0, 0);
    if (og_defer_revert)
      return;
  }
  if (og_th > 2160) {
    if (RECORDING) {
      og_apply_pending = 0;
      ogate_log("enable-all: refused while RECORDING\n");
      NotifyBox(3000, "OG: Stop recording first");
      return;
    }
    if (!ogate_safe_point()) {
      og_apply_pending = 1;
      og_auto_return_lv = 1;
      ogate_log("enable-all: auto-cycling Canon MENU to enter safe point\n");
      NotifyBox(2500, "Open Gate: switching sensor...");
      ogate_auto_cycle_lv();
      return;
    }
  }
  og_apply_pending = 0;
  ogate_log("enable-all: start\n");
  ogate_pre_reserve_mmu(og_th > 2160, ogate_want_sblob());
  if (!og_pbidx_applied)
    ogate_sizeindex_apply(0, 0);
  if (!og_enccls_applied)
    ogate_encsize_apply(0, 0);
  if (og_th >= 2160 && !og_scaler_applied)
    ogate_scaler_apply(0, 0);
  if (!og_encsz_applied)
    ogate_encsize2_apply(0, 0);
  if (!og_live_applied)
    ogate_live_apply(0, 0);
  if (!og_orcap_applied)
    ogate_orcaparam_apply(0, 0);
  if (!og_devpath_applied)
    ogate_devpath_apply(0, 0);
  if (!og_orcactrl_applied)
    ogate_orcactrl_apply(0, 0);
  if (!og_enclive_applied)
    ogate_encsize_live_apply(0, 0);
  if (og_scaler_applied || og_encsz_applied)
    og_live_armed = 1;
  if (!og_tbl_applied)
    ogate_table_apply(0, 0);
  if (!og_postdev_applied)
    ogate_postdev_apply(0, 0);
  if (og_th > 2160 && !og_encpool_applied)
    ogate_encpool_apply(0, 0);
  if (og_th > 2160 && !og_canvas_applied)
    ogate_canvas_apply(0, 0);
  if (og_lvl >= 51 && !og_lvl_applied && !og_encpool_applied)
    ogate_enclevel_apply(0, 0);
  {
    int want_sblob = ogate_want_sblob();
    if (og_th > 2160 && want_sblob && !og_sblob_applied)
      ogate_sensor_blob_apply(0, 0);
    if (og_th > 2160 && !want_sblob && !og_slot_applied)
      ogate_slot0_apply(0, 0);
  }
  og_applied_th = og_th;
  ogate_arm_mode_snapshot();
  ogate_verify(0, 0);
#if OGATE_DIAG
  if (og_th > 2160 && og_dmlog)
    ogate_dm_arm();
#endif
  if (og_th > 2160) {
    if ((og_sblob_applied || og_slot_applied) && og_imgh_applied &&
        og_scaler_applied && og_devpath_applied && og_postdev_applied &&
        og_encpool_applied)
      NotifyBox(4000, "Open Gate 3:2 ON: 3840x%d", og_th);
    else if (!og_sblob_pending && !og_slot_pending)
      NotifyBox(3500, "Open Gate partial - check OGATE.LOG");
  } else {
    if (og_pbidx_applied && og_enccls_applied && og_postdev_applied &&
        og_encsz_applied)
      NotifyBox(3500, "Video Aspect ON: 3840x%d", og_th);
    else
      NotifyBox(3500, "Video Aspect partial - check OGATE.LOG");
  }
}

/* Boot hooks are DEFERRED: a .RUN file on the card used to make this module
 * patch ROM and write ML/LOGS/OGATE.LOG from inside MODULE_INIT, i.e. while
 * Canon was still initialising the sensor - the INT-10h assert pattern
 * (Prima::SensorDriverState.c:2858, the crash lvlut hit the same way).
 * They now run ~4 s after boot from ogate_repatch_cbr. */
void ogate_run_boot_hooks(void) {
  uint32_t sz = 0;
  if (FIO_GetFileSize("ML/SETTINGS/OGATE.RUN", &sz) == 0) {
    ogate_apply(0, 0);
    ogate_report(0, 0);
    ogate_table_apply(0, 0);
    ogate_table_report(0, 0);
    ogate_revert(0, 0);
    ogate_table_report(0, 0);
  }
  /* Separate hook: exercises the Canon aspect API. Kept apart from
   * OGATE.RUN so a regression in it cannot mask the patch tests. */
  /* CI: exercise the single-record path (the array-compaction bug lived
   * here)
   */
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_PBIDX.RUN", &sz) == 0) {
    ogate_sizeindex_apply(0, 0);
    ogate_revert(0, 0);
  }
  /* Integration: apply every verified Open Gate group together (M0 + M5 +
   * size table + vsize), then revert. Proves the patches coexist on
   * different pages before any hardware attempt. */
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ALL.RUN", &sz) == 0) {
    ogate_log("all: begin\n");
    ogate_sizeindex_apply(0, 0); /* M0: MVP_GetMovieSize 3840 x any */
    ogate_encsize_apply(0, 0);   /* M5: encoder size class */
    ogate_imgsize_apply(0, 0);   /* R1: OutImageSize 3496 -> 4120 */
    ogate_senwin_apply(0, 0);    /* R149: sensor window 3368 -> 4000 rows */
    ogate_table_apply(0, 0);     /* size table heights -> ogate.th */
    ogate_apply(0, 0);           /* vsize experiment */
    ogate_report(0, 0);
    ogate_table_report(0, 0);
    ogate_revert(0, 0);
    ogate_log("all: end\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_SBLOB.RUN", &sz) == 0) {
    ogate_sensor_blob_apply(0, 0);
    ogate_verify(0, 0);
    ogate_revert(0, 0);
    ogate_verify(0, 0);
    ogate_log("sblob-run: done\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ORCAP.RUN", &sz) == 0) {
    ogate_orcaparam_apply(0, 0);
    ogate_log("orcap-run: applied\n");
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ENCLIVE.RUN", &sz) == 0) {
    ogate_encsize_live_apply(0, 0);
    ogate_revert(0, 0);
    ogate_log("enclive-run: done\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ENCSZ.RUN", &sz) == 0) {
    ogate_encsize2_apply(0, 0);
    ogate_log("encsz-run: applied\n");
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_LEVEL.RUN", &sz) == 0) {
    ogate_enclevel_apply(0, 0);
    ogate_log("level-run: applied, now reverting for CI\n");
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_APPLY.RUN", &sz) == 0) {
    ogate_log("apply-run: begin (atomic R6-style apply)\n");
    ogate_enable_all(0, 0);
    ogate_log("apply-run: end - switch to Movie 4K and press REC\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_SLOT0.RUN", &sz) == 0) {
    ogate_log("slot0-run: start\n");
    og_th = 2560;
    ogate_slot0_apply(0, 0);
    ogate_verify(0, 0);
    ogate_revert(0, 0);
    ogate_verify(0, 0);
    ogate_log("slot0-run: done\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_DOT2.RUN", &sz) == 0) {
    ogate_log("dot2-run: start\n");
    og_th = 2560;
    og_inh = 0;
    ogate_enable_all(0, 0);
    ogate_revert(0, 0);
    ogate_verify(0, 0);
    ogate_log("dot2-run: done\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_VERIFY.RUN", &sz) == 0) {
    /* Self-check: apply all five groups, verify they read back as
     * PATCHED, revert, verify they read back as stock again. */
    ogate_log("verify-run: apply all\n");
    ogate_sizeindex_apply(0, 0);
    ogate_encsize_apply(0, 0);
    ogate_imgsize_apply(0, 0);
    ogate_senwin_apply(0, 0);
    ogate_table_apply(0, 0);
    ogate_verify(0, 0);
    ogate_log("verify-run: revert all\n");
    ogate_revert(0, 0);
    ogate_verify(0, 0);
    ogate_log("verify-run: done\n");
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_SENWIN.RUN", &sz) == 0) {
    ogate_senwin_apply(0, 0);
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_IMGSZ.RUN", &sz) == 0) {
    ogate_imgsize_apply(0, 0);
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ENCCLS.RUN", &sz) == 0) {
    ogate_encsize_apply(0, 0);
    ogate_revert(0, 0);
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ONEREC.RUN", &sz) == 0) {
    og_rec = 8;
    ogate_table_apply(0, 0);
    ogate_table_report(0, 0);
    ogate_revert(0, 0);
    og_rec = -1;
  }
  if (FIO_GetFileSize("ML/SETTINGS/OGATE_ASPECT.RUN", &sz) == 0) {
    ogate_log("aspect-test: start\n");
    ogate_aspect_test(0, 0);
    ogate_log("aspect-test: done\n");
  }
}

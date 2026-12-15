/* ogate: Open Gate presets, enable-all and boot hooks. */

#include "ogate.h"

static void ogate_apply_height(uint32_t th);
static void ogate_apply_preset(int idx);
int og_armed_valid;
int og_allow_hfr;
int og_hfr_10bit;
static int og_armed_crop;
static int og_armed_res;
static int og_armed_fps;
volatile int og_mode_changed;
int og_applied_th;

void ogate_arm_mode_snapshot(void) {
  og_armed_crop = video_mode_crop;
  og_armed_res = video_mode_resolution;
  og_armed_fps = video_mode_fps;
  og_mode_changed = 0;
  og_armed_valid = 1;
}

static const int og_video_ar_heights[5] = {2560, 2024, 1920, 1608, 1424};

/* Re-apply at a new output height: revert first, keeping the HFR guards the
 * caller set (revert clears them), then run enable_all. */
static void ogate_apply_height(uint32_t th) {
  int keep_hfr = og_allow_hfr;
  int keep_hfr10 = og_hfr_10bit;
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
  ogate_enable_all(0, 0);
  og_applied_th = og_th;
}

static void ogate_apply_preset(int idx) {
  if (idx < 0 || idx > 4)
    idx = 0;
  og_tw = 3840;
  og_video_ar = idx;
  ogate_apply_height(og_video_ar_heights[idx]);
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
  og_allow_hfr = 0;
  og_hfr_10bit = 0;
  ogate_log("preset: Open Gate 8/10-bit (24/25/30p)\n");
  ogate_apply_preset(0);
}

void ogate_apply_og32_hfr(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_slot_applied && !og_allow_hfr) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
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
  if (og_slot_applied && !og_allow_hfr) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_allow_hfr = 1;
  og_hfr_10bit = 1;
  if (og_lvl < 61)
    og_lvl = 61;
  ogate_log("preset: Open Gate 50/60p 10-bit (ring7/cme10, SuiteA 0x80 heap5=166M, M2..M4 heap5)\n");
  ogate_apply_preset(0);
}

/* 6K experiment (og_6k.c). Step 1 only logs. Step 2 is the 4K 24-30p preset plus
 * the MP4 width lists. Step 3 sets 5952 x 2496. */
void ogate_apply_6k_video(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (og_6k_step <= 0) {
    NotifyBox(3000, "OG 6K: choose a step first");
    return;
  }
  if (og_6k_step == 1) {
    ogate_6k_probe(0, 0);
    return;
  }
  /* 26 runtime 64 kB MMU pages are used by ogate 4K, the MP4 lists add 2, and the
   * R8 has 28 (CONFIG_MMU_RUNTIME_PAGES_MAX). Orca DISP would need a 29th. */
  if (og_orca_disp) {
    ogate_log("6k: refused - Orca DISP on (MMU page budget)\n");
    NotifyBox(4000, "OG 6K: set Orca DISP OFF first");
    return;
  }
  if (og_slot_applied && og_allow_hfr) {
    NotifyBox(3000, "OG: Disable / Revert first");
    return;
  }
  og_allow_hfr = 0;
  og_hfr_10bit = 0;
  if (og_6k_step >= 3) {
    og_tw = (int)OG_6K_W;
    if (og_lvl < 61)
      og_lvl = 61;
    ogate_log("preset: 6K T2 5952x2496 (develop still 3840 wide)\n");
    ogate_apply_height(OG_6K_H);
  } else {
    og_tw = 3840;
    og_video_ar = 0;
    ogate_log("preset: 6K T1 = Open Gate 4K 24-30p + MP4 width lists\n");
    ogate_apply_height(og_video_ar_heights[0]);
  }
  ogate_6k_probe(0, 0);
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
  ogate_pre_reserve_mmu(og_th > 2160);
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
  if (og_th > 2160 && !og_slot_applied)
    ogate_slot0_apply(0, 0);
  if (og_th > 2160 && og_6k_step >= 2 && !og_6k_applied)
    ogate_6k_apply();
  og_applied_th = og_th;
  ogate_arm_mode_snapshot();
  ogate_verify(0, 0);
#if OGATE_DIAG
  if (og_th > 2160 && og_dmlog)
    ogate_dm_arm();
#endif
  if (og_th > 2160) {
    if (og_slot_applied && og_imgh_applied &&
        og_scaler_applied && og_devpath_applied && og_postdev_applied &&
        og_encpool_applied)
      NotifyBox(4000, "Open Gate 3:2 ON: %dx%d", og_tw, og_th);
    else if (!og_slot_pending)
      NotifyBox(3500, "Open Gate partial - check OGATE.LOG");
  } else {
    if (og_pbidx_applied && og_enccls_applied && og_postdev_applied &&
        og_encsz_applied)
      NotifyBox(3500, "Video Aspect ON: 3840x%d", og_th);
    else
      NotifyBox(3500, "Video Aspect partial - check OGATE.LOG");
  }
}

/* Card .RUN test hooks. Deferred ~4 s after boot (or first key): running them in
 * MODULE_INIT hit the INT-10h assert (SensorDriverState.c:2858). */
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
}

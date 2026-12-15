/* ogate: menu, CBRs, property handler, module init/deinit, config. */

#include "ogate.h"

static unsigned int ogate_repatch_cbr(unsigned int ctx);
static unsigned int ogate_keypress_cbr(unsigned int ctx);
static MENU_UPDATE_FUNC(ogate_upd);
static MENU_UPDATE_FUNC(ogate_status_upd);
static unsigned int ogate_init(void);
static unsigned int ogate_deinit(void);

CONFIG_INT("ogate.value", og_value, 5440);

/* 3840 wide at the sensor's native 3:2 => 2560 tall. 2736 was an earlier
 * experiment value; 2560 is the actual open gate target (matches R6's
 * 3840x2560). */
CONFIG_INT("ogate.th", og_th, 2560);

/* Which 3840x2160 record to rewrite: -1 = all seven (the original shotgun, kept
 * as default), or a single index 7..13. Each record carries a different video
 * code (97/96/95/94/193/93/316), so one run per record isolates which code the
 * current 4K mode really uses - without touching the other six. */
CONFIG_INT("ogate.rec", og_rec, -1);

/* 0 = keep the scaler input window stock (3375 rows, full-frame stretch).
 * 1 = widen it to 4000 rows (only useful once the sensor reads 4000 rows). */
CONFIG_INT("ogate.inh", og_inh, 0);

/* Video Aspect Ratio preset for 3840-wide movie recording:
 *   0 = 3:2 Open Gate (3840x2560)
 *   1 = 1.90:1 DCI (3840x2024)
 *   2 = 2.00:1 Univisium (3840x1920)
 *   3 = 2.39:1 CinemaScope (3840x1608)
 *   4 = 2.70:1 XPan Video (3840x1424) */
CONFIG_INT("ogate.video_ar", og_video_ar, 0);

/* NOT a config: the patches only live in the remapped RAM page, so it is gone
 * after a reboot and must never be loaded as "already applied". */
int og_applied;

CONFIG_INT("ogate.aspect", og_aspect, 7);

/* Live View 3:2 full-screen display window (.data RAM, 0 ROM slots).
 * Expands the 16:9 letterbox display rows (0x00022B84 LCD, 0x00022D64 EVF1,
 * 0x00022F44 EVF2) to full 3:2 (900x600 / 1024x682) when Open Gate is ON. */
CONFIG_INT("ogate.lvfull", og_lvfull, 1);

/* Default 0 = keep Canon hardware HIVSHD shading active (prevents yellow cast
 * in LV + MP4). Set 1 only if vertical shading knots ever misbehave. */
CONFIG_INT("ogate.hivshd_byp", og_hivshd_byp, 0);

/* Yellow-cast diagnostics for Open Gate 3:2. The 3:2 shading integration and
 * ColorCshd records are patched to a hard-coded 4020-row window while the rest
 * of the pipeline uses 4120 (see OGATE.LOG). A vertical shading mismatch shows
 * up as a colour cast (yellow/green) over the frame.
 *   ogate.shd_off = 1  -> skip the ShadingItg + ColorCshd patches entirely
 *   ogate.shd_h        -> height written into those records (default 4020)
 * Both are plain cfg values so one card cycle can tell which one is wrong. */
CONFIG_INT("ogate.shd_off", og_shd_off, 0);

/* 4K60 "taller than 16:9" experiment (row6/HFR readout).
 * The 60p half-word of T2 (rows) and T6 (readout us) can be overridden so one
 * card cycle can try how many rows still fit in a 16.667 ms frame:
 *   T2=1400, T6=14320  -> 10.2 us/row, i.e. the native row6 line rate, +25 %
 * rows T2=1600, T6=16370  -> same rate, +43 % rows (about the 60p ceiling) 0 =
 * keep the stock ogate values (T2 1120 / T6 13000). */
CONFIG_INT("ogate.hfr60_t2", og_hfr60_t2, 0);

CONFIG_INT("ogate.hfr60_t6", og_hfr60_t6, 0);

CONFIG_INT("ogate.shd_h", og_shd_h, 4020);

/* Optional H.264 level bump (patch #6, experimental, default OFF).
 * 3840x2560 is 38400 macroblocks/frame, above MaxFS 36864 of level 5.1/5.2, so
 * the standard requires level >= 6.0 (MaxFS 139264). Set ogate.lvl to the
 * target level idc (e.g. 61) to raise every level-51/52 encoder record to it.
 */
CONFIG_INT("ogate.lvl", og_lvl, 0);

/* Direction A (R6 OG_LVCAP style): how 4K 24/25/30p (row 13) gets its 3:2
 * readout. 0 = remap 0xE1393CD0 row13 slot 6->0 + daf_mode 4->2 without timing
 * bump 1 = same + timing T0/T4 bump (required default: slot 0 + daf_mode=2 sets
 *       D2413064 = 1235 > stock T_2 = 1174, so T_2/T_5 = 1330/12840 is
 * mandatory) 2 = legacy: edit Slot #6 CMOS/DIGIC RAM blobs (sblob) */
CONFIG_INT("ogate.slot_mode", og_slot_mode, 1);

/* Optional ORCA Cumulo DISP height gate (analysis/ORCA_HEIGHT_R8.md).
 * Default 0 (OFF) so proven 4K25p behavior stays untouched unless enabled in
 * ogate.cfg. */
CONFIG_INT("ogate.orca_disp", og_orca_disp, 0);

/* Capture Canon DryosDebugMsg (MovRec/CodecMgr/SensorDriver/Orca/BUF_A) in RAM
 * via dmstore/dmstart (zero SD I/O while recording) and dump via dumpf after
 * REC stops. */
CONFIG_INT("ogate.dmlog", og_dmlog, 1);

/* Optional continuous 1 Hz SD flush while RECORDING (default OFF because
 * FAT32 writes during REC can trigger tearing/INT-10h misses; turn ON only
 * to diagnose a hard freeze that produces no CRASHxx.LOG). */
CONFIG_INT("ogate.livelog", og_livelog, 0);

void ogate_report(void *priv, int delta) {
  static const int modes[6] = {0, 2, 3, 5, 6, 7};
  char b[256];
  int mi;
  (void)priv;
  (void)delta;

  ogate_mode_line();
  snprintf(b, sizeof(b), "report applied=%d irqoff=%dus\n", og_applied,
           (int)mmu_patch_max_irqoff_us);
  ogate_log(b);
  for (mi = 0; mi < 6; mi++) {
    int a = ogate_vsize(modes[mi], 6);
    int t = ogate_ceil_div(200000, a);
    snprintf(b, sizeof(b), "  mode %d subarg 6: A=%d  ceil(200000/A)=%d\n",
             modes[mi], a, t);
    ogate_log(b);
  }
  NotifyBox(4500, "m2s6 A=%d X=%d", ogate_vsize(2, 6),
            ogate_ceil_div(200000, ogate_vsize(2, 6)));
}

int og_mnav_applied;

volatile int og_sblob_pending;

volatile int og_slot_pending;

volatile int og_apply_pending;

PROP_HANDLER(PROP_VIDEO_MODE) {
  if (len >= 12) {
    int crop = (int)buf[0];
    int res = (int)buf[1];
    int fps = ((int)buf[2] + 50) / 100;
    if (og_armed_valid &&
        (crop != 0 || res != 0 || fps > (og_allow_hfr ? 60 : 30)))
      og_mode_changed = 1;
  }
}

static volatile int og_rec_log_pending;

static int og_was_rec;

static int og_rec_secs;

static int og_post_rec_dump;

static int og_post_rec_ticks;

/* forward declaration; real definition further down */
/* One-shot window for a REC press that never reaches RECORDING ("record failed"):
 * the normal auto-dump only fires on a RECORDING -> idle transition, so a failed
 * attempt left no dump at all. The menu arms this, the CBR counts it down, and if the
 * body is still not recording when it expires the ring is flushed on purpose. */
static int og_dm_arm_window;

/* thresholds currently all-level-1 */
int og_dm_dump_pending;

/* NULL = LIVE_DM.LOG                        */
static uint32_t og_dm_key_log_until;

static int ogate_boot_hooks_pending;

static int ogate_boot_hook_ticks;

static unsigned int ogate_repatch_cbr(unsigned int ctx) {
  (void)ctx;

  /* ~4 s after boot: run the .RUN-file hooks that used to run in MODULE_INIT.
   */
  if (ogate_boot_hooks_pending && ++ogate_boot_hook_ticks >= 4) {
    ogate_boot_hooks_pending = 0;
    ogate_run_boot_hooks();
  }
  if (og_armed_valid && is_movie_mode() &&
      (video_mode_crop != 0 || video_mode_resolution != 0 ||
       video_mode_fps > (og_allow_hfr ? 60 : 30))) {
    og_mode_changed = 1;
  }
  if (og_mode_changed && ogate_safe_point()) {
    og_mode_changed = 0;
    og_armed_valid = 0;
    ogate_log("auto-revert: video mode changed\n");
    ogate_revert_impl(0);
    NotifyBox(4000, "OG auto-reverted: mode changed");
    return 0;
  }
  if (og_apply_pending || og_defer_revert) {
    if (ogate_safe_point())
      og_safe_ticks++;
    else
      og_safe_ticks = 0;
  }
  if (og_apply_pending && og_safe_ticks >= 2) {
    int ret_lv = og_auto_return_lv;
    og_apply_pending = 0;
    og_auto_return_lv = 0;
    og_safe_ticks = 0;
    ogate_enable_all(0, 0);
    if (ret_lv) {
      msleep(400);
      fake_simple_button(OG_BGMT_MENU);
    }
    return 0;
  }
  if (og_sblob_pending && ogate_safe_point())
    ogate_sensor_blob_apply(0, 0);
  if (og_slot_pending && ogate_safe_point())
    ogate_slot0_apply(0, 0);
  if (og_defer_revert && og_safe_ticks >= 2) {
    int ret_lv = og_auto_return_lv;
    og_defer_revert = 0;
    og_auto_return_lv = 0;
    og_safe_ticks = 0;
    ogate_revert_impl(1);
    if (ret_lv) {
      msleep(400);
      fake_simple_button(OG_BGMT_MENU);
    }
    return 0;
  }
  if (og_mnav_applied && ogate_safe_point())
    ogate_mnav_recheck();
  /* The 40 ms watchdog takes the RS0 snapshot and runs the CVFULL detector; make sure it
   * runs in movie LiveView even for a stock REC (plan step B0 measures b5sz on stock). */
  if (is_movie_mode() && lv)
    ogate_wd_ensure();
  ogate_rec_track();
  if (RECORDING) {
    if (!og_was_rec) {
      og_was_rec = 1;
      og_rec_secs = 0;
      og_post_rec_dump = 0;
      og_post_rec_ticks = 0;
      og_dm_arm_window = 0;   /* REC started: the normal stop path will dump */
      ogate_dm_rec_mark("start", 0);
      /* independent of any applied flag: a stock REC must log HEAP too (P1) */
      ogate_heap_snap("RS1");
    }
    og_rec_secs++;
    og_rec_log_pending = 0;
    if (og_rec_secs == 2)
      ogate_heap_snap("RS2");
    if (og_rec_secs <= 30)
      ogate_log_rec_tick(og_rec_secs);
  } else {
    if (og_was_rec) {
      char sb[96];
      og_was_rec = 0;
      snprintf(sb, sizeof(sb), "REC stop after %ds (fps=%d lv=%d)\n",
               og_rec_secs, (int)video_mode_fps, (int)lv);
      ogate_log_ram(sb);
      ogate_dm_rec_mark("stop", og_rec_secs);
      ogate_heap_snap("ST1");
      og_post_rec_dump = 1;
      og_post_rec_ticks = 0;
    }
    if (og_post_rec_dump) {
      /* ticks=1 is this same call (stop seen); ticks=4 is the 3rd tick after the stop:
       * take ST3 there, then flush OGATE.LOG and run the auto dump, so both ST lines are on
       * the card. */
      og_post_rec_ticks++;
      if (og_post_rec_ticks >= 2 && !RECORDING) {
        og_post_rec_dump = 0;
        og_post_rec_ticks = 0;
        ogate_heap_snap("ST3");
        ogate_log_flush(0);
        ogate_dm_auto_dump();
      }
    } else if (og_dm_arm_window > 0) {
      /* Freeze the ring (dmstop only, no SD I/O in LiveView) once the capture window
       * closes. The actual dumpf happens at a safe point - during movie LiveView the
       * body is tearing down/rebuilding the record path right then, which is the worst
       * moment to add a large synchronous card write. */
      og_dm_arm_window--;
      if (og_dm_arm_window == 0) {
        call("dmstop");
        og_dm_dump_pending = 1;
        ogate_log_ram("dmlog: diag capture frozen (dmstop), dump at next safe point\n");
        ogate_log_flush(0);
      }
    } else if (og_dm_dump_pending && ogate_safe_point()) {
      ogate_log_ram("dmlog: dumping frozen diagnostic ring at safe point\n");
      call("dmstop");
      call("dumpf");
      ogate_dm_config_classes(0);
      og_dm_dump_pending = 0;
      call("dmstart");
      ogate_log_flush(0);
    } else if (og_log_dirty && ogate_safe_point()) {
      ogate_log_flush(0);
    }
  }
  if (og_rec_log_pending && !RECORDING) {
    og_rec_log_pending = 0;
    ogate_log_rec_tick(0);
  }
  ogate_live_repatch();
  return 0;
}

static unsigned int ogate_keypress_cbr(unsigned int ctx) {
  struct event *ev = (struct event *)ctx;

  /* Second, safe trigger for the deferred .RUN hooks: the first user keypress
   * after boot happens long after Canon's sensor init window, and it is what
   * the QEMU harness delivers (CBR_SECONDS_CLOCK never ticks there, so the
   * ~4 s fallback alone makes the hooks untestable). */
  if (ogate_boot_hooks_pending) {
    ogate_boot_hooks_pending = 0;
    ogate_run_boot_hooks();
  }

  if (ev && ev->param == OG_BGMT_REC) {
    ogate_live_repatch();
    if (og_encpool_applied)
      og_rec_log_pending = 1;
    if (og_dm_recwatch && (int32_t)(og_dm_key_log_until - get_ms_clock()) > 0) {
      char kb[96];
      snprintf(kb, sizeof(kb), "key ev param=0x%X t=%d",
               ev ? (unsigned)ev->param : 0u, (int)get_ms_clock());
      ogate_log_ram(kb);
    }
    if (og_dm_recwatch && og_dm_press_ms == 0u) {
      og_dm_press_ms = get_ms_clock();
      DryosDebugMsg(0, 15, "[OGATE] REC key t=%dms fps=%d lv=%d slot=%d",
                    (int)og_dm_press_ms, (int)video_mode_fps, (int)lv,
                    og_slot_applied);
      ogate_log_ram("dmlog: REC key seen, capture window 1.2s\n");
    }
  }
  return 1;
}

static MENU_UPDATE_FUNC(ogate_upd) { MENU_SET_VALUE("%s", ogate_msg); }

static MENU_UPDATE_FUNC(ogate_status_upd) {
  int n = (og_pbidx_applied ? 1 : 0) + (og_enccls_applied ? 1 : 0) +
          (og_imgh_applied ? 1 : 0) + (og_tbl_applied ? 1 : 0) +
          (og_scaler_applied ? 1 : 0) + (og_encsz_applied ? 1 : 0);
  if (og_apply_pending)
    MENU_SET_VALUE("PENDING -> press MENU");
  else if (og_defer_revert)
    MENU_SET_VALUE("REVERT -> press MENU");
  else if (og_encsz_applied && (og_scaler_applied || og_postdev_applied))
    MENU_SET_VALUE("ON (%dx%d%s)", 3840, og_th, og_lvl_applied ? " L6.1" : "");
  else if (n > 0)
    MENU_SET_VALUE("PARTIAL (%d/6)", n);
  else
    MENU_SET_VALUE("OFF");
}

static struct menu_entry ogate_top_menu[] = {
    {
        .name = "Open Gate",
        .select = menu_open_submenu,
        .update = ogate_status_upd,
        .help = "4K 3:2 Open Gate (3840x2560) + Live View 3:2 + Playback.",
        .children =
            (struct menu_entry[]){
                {
                    .name = "Enable Open Gate (24-30p)",
                    .select = ogate_apply_og32_video,
                    .update = ogate_status_upd,
                    .help = "1-click 3840x2560 8-bit H.264 & 10-bit 4:2:2 "
                            "HEVC (C-Log3/PQ).",
                },
                {
                    .name = "Enable Open Gate 50/60p",
                    .select = ogate_apply_og32_hfr,
                    .help = "3840x2560 50/60p (8-bit H.264; Ring 7/CME 10, M2..M4 in "
                            "Heap 11). Turn OFF Canon Lens Corr!",
                },
                {
                    .name = "Enable OG 50/60p 10-bit",
                    .select = ogate_apply_og32_hfr10,
                    .help = "3840x2560 50/60p 10-bit HEVC/C-Log3: M1 106.25 MiB "
                            "(separate from the working 8-bit layout).",
                },
                {
                    .name = "Disable / Revert all",
                    .select = ogate_revert,
                    .help = "Undo all Open Gate patches cleanly without "
                            "rebooting.",
                },
                {
                    .name = "Options",
                    .select = menu_open_submenu,
                    .help = "Look/aspect toggles and the experimental "
                            "variants.",
                    .children =
                        (struct menu_entry[]){
                            {
                                .name = "Live View 3:2 full",
                                .priv = &og_lvfull,
                                .min = 0,
                                .max = 1,
                                .choices = CHOICES("OFF (16:9)", "ON (3:2 full)"),
                                .help = "Expand LCD/EVF window to full 3:2 "
                                        "when Open Gate is ON.",
                            },
                            {
                                .name = "HIVSHD bypass",
                                .priv = &og_hivshd_byp,
                                .min = 0,
                                .max = 1,
                                .choices = CHOICES("OFF (natural color)",
                                                   "ON (bypass shading)"),
                                .help = "OFF keeps Canon shading active "
                                        "(fixes yellow cast). Set before "
                                        "enabling OG.",
                            },
                            {
                                .name = "Orca DISP (Cumulo)",
                                .priv = &og_orca_disp,
                                .min = 0,
                                .max = 1,
                                .choices = CHOICES("OFF (MEMNAVI)",
                                                   "ON (Cumulo DISP)"),
                                .help = "Route >2160p via Cumulo DISP gate "
                                        "instead of MEMNAVI. Set before "
                                        "enabling OG.",
                            },
                            {
                                .name = "Experimental",
                                .select = menu_open_submenu,
                                .help = "Untested variants. Use only to "
                                        "collect logs.",
                                .children =
                                    (struct menu_entry[]){
                                        {
                                            .name = "slot6 sblob (exp)",
                                            .select = ogate_apply_og32_30p,
                                            .help = "Old sblob path; 24-30p "
                                                    "now uses slot0 row11.",
                                        },
                                        {
                                            .name = "4K50 Tall 3840x2384 (exp)",
                                            .select = ogate_apply_og50_tall,
                                            .help = "Tall 50p variant for "
                                                    "row6 T2=1240.",
                                        },
                                        MENU_EOL,
                                    },
                            },
                            {
                                .name = "Widescreen presets",
                                .select = menu_open_submenu,
                                .help = "Other 3840-wide cinema aspect "
                                        "ratios.",
                                .children =
                                    (struct menu_entry[]){
                                        {
                                            .name = "DCI Cinema 1.90:1 (2024)",
                                            .select = ogate_apply_dci_video,
                                            .help = "1-click 3840x2024.",
                                        },
                                        {
                                            .name = "Univisium 2.00:1 (1920)",
                                            .select = ogate_apply_univis_video,
                                            .help = "1-click 3840x1920.",
                                        },
                                        {
                                            .name = "CinemaScope 2.39:1 (1608)",
                                            .select = ogate_apply_scope_video,
                                            .help = "1-click 3840x1608.",
                                        },
                                        {
                                            .name = "XPan Video 2.70:1 (1424)",
                                            .select = ogate_apply_xpan_video,
                                            .help = "1-click 3840x1424.",
                                        },
                                        MENU_EOL,
                                    },
                            },
                            MENU_EOL,
                        },
                },
                {
                    .name = "Debug",
                    .select = menu_open_submenu,
                    .help = "Canon DebugMsg capture and patch verification.",
                    .children =
                        (struct menu_entry[]){
                            {
                                .name = "Verify status (log)",
                                .select = ogate_verify,
                                .help = "Write current Open Gate patch status "
                                        "to ML/LOGS/OGATE.LOG.",
                            },
                            {
                                .name = "Arm LCD REC HUD (0-SD)",
                                .select = ogate_hud_arm,
                                .update = ogate_hud_upd,
                                .help = "Live Canon DM milestones on LCD (zero "
                                        "SD writes). Exit menu & press REC; "
                                        "photograph frozen LCD.",
                            },
                            {
                                .name = "Exp: HFR encode flag 0x67 -> 0",
                                .select = ogate_hfrflag_apply,
                                .help = "4K50/60p only ROM difference: force the "
                                        "VCE encode flag to 0 so 50p takes the "
                                        "same path as the working 25p. Reboot to "
                                        "undo.",
                            },
                            {
                                .name = "Canon DM log (dumpf)",
                                .priv = &og_dmlog,
                                .min = 0,
                                .max = 1,
                                .choices = CHOICES("OFF", "ON (auto dumpf)"),
                                .help = "Capture Canon DebugMsg in RAM and "
                                        "dump after REC stops.",
                            },
                            {
                                .name = "Live SD log (risky)",
                                .priv = &og_livelog,
                                .min = 0,
                                .max = 1,
                                .choices = CHOICES("OFF (RAM+crash safe)",
                                                   "ON (1Hz SD flush)"),
                                .help = "OFF avoids SD stalls during REC.",
                            },
                            {
                                .name = "Arm dump for next REC",
                                .select = ogate_dm_arm_next_rec,
                                .help = "Arm the capture, then press REC: a "
                                        "failed REC is written to "
                                        "ML/LOGS/DMFAIL_n.LOG.",
                            },
                            {
                                .name = "Heap snap now",
                                .select = ogate_heap_snap_menu,
                                .help = "Log HEAP/BLK/BLKB (tag IDLE) of the "
                                        "MovRecResource heaps to OGATE.LOG.",
                            },
                            {
                                .name = "Dump Canon DM log now",
                                .select = ogate_dm_dump_now,
                                .help = "Call Canon dumpf now to save the RAM "
                                        "DebugMsg ring to SD root.",
                            },
                            MENU_EOL,
                        },
                },
                MENU_EOL,
            },
    },
};

static unsigned int ogate_init(void) {
  menu_add("Movie", ogate_top_menu, COUNT(ogate_top_menu));

  /* The .RUN hooks below patch ROM and write ML/LOGS/OGATE.LOG, i.e. SD
   * I/O. The dangerous window is BOOT, while Canon is still initialising
   * the sensor (INT-10h, Prima::SensorDriverState.c:2858) - and at boot lv
   * == 0. So the hooks run inline only when LiveView is ALREADY streaming
   * (SD I/O next to a running LV is what mlv_lite does all the time); at
   * boot they are deferred to ogate_repatch_cbr (CBR_SECONDS_CLOCK) or the
   * first keypress. An earlier version had this test inverted and therefore
   * ran everything in MODULE_INIT.
   */
  if (lv && !RECORDING) {
    ogate_run_boot_hooks();
  } else {
    ogate_boot_hooks_pending = 1;
    ogate_boot_hook_ticks = 0;
  }
  return 0;
}

static unsigned int ogate_deinit(void) {
  if (og_wd_running) {
    int w;
    og_wd_stop = 1;
    for (w = 0; w < 6 && og_wd_running; w++)
      msleep(50);
  }
  /* Never yank 64 ROM/RAM patches out from under an active recording or
   * live Movie sensor stream on power-off (causes crash on shutdown;
   * power-off resets RAM/MMU). */
  if (RECORDING || (is_movie_mode() && lv))
    return 0;
  if (og_applied || og_tbl_applied || og_pbidx_applied || og_enccls_applied ||
      og_imgh_applied || og_senwin_applied || og_lvl_applied ||
      og_scaler_applied || og_encsz_applied || og_live_applied ||
      og_enclive_applied || og_orcap_applied || og_devpath_applied ||
      og_orcactrl_applied || og_sblob_applied || og_ae_applied ||
      og_postdev_applied || og_encpool_applied || og_canvas_applied ||
      og_timing_applied || og_sapall_applied || og_hivtbl_applied ||
      og_mvraw_applied || og_sapio_applied || og_obi_applied ||
      og_shditg_applied || og_cshd_applied || og_mnav_applied ||
      og_live_armed || og_sblob_pending || og_slot_pending || og_slot_applied ||
      og_apply_pending || og_defer_revert || og_orcadisp_applied) {
    ogate_revert_impl(1);
  }
  return 0;
}

MODULE_PROPHANDLERS_START()
MODULE_PROPHANDLER(PROP_VIDEO_MODE)
MODULE_PROPHANDLERS_END()

MODULE_CBRS_START()
MODULE_CBR(CBR_SECONDS_CLOCK, ogate_repatch_cbr, 0)
MODULE_CBR(CBR_KEYPRESS_RAW, ogate_keypress_cbr, 0)
MODULE_CBRS_END()

MODULE_INFO_START()
MODULE_INIT(ogate_init)
MODULE_DEINIT(ogate_deinit)
MODULE_INFO_END()

MODULE_CONFIGS_START()
MODULE_CONFIG(og_value)
MODULE_CONFIG(og_hivshd_byp)
MODULE_CONFIG(og_th)
MODULE_CONFIG(og_lvl)
MODULE_CONFIG(og_rec)
MODULE_CONFIG(og_inh)
MODULE_CONFIG(og_video_ar)
MODULE_CONFIG(og_aspect)
MODULE_CONFIG(og_lvfull)
MODULE_CONFIG(og_slot_mode)
MODULE_CONFIG(og_shd_off)
MODULE_CONFIG(og_shd_h)
MODULE_CONFIG(og_hfr60_t2)
MODULE_CONFIG(og_hfr60_t6)
MODULE_CONFIG(og_orca_disp)
MODULE_CONFIG(og_dmlog)
MODULE_CONFIG(og_livelog)
MODULE_CONFIGS_END()

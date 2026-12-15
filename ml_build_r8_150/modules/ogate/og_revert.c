/* ogate: revert everything ogate applied, in a fixed order, without a reboot. */

#include "ogate.h"


volatile int og_defer_revert;
int og_auto_return_lv;
int og_safe_ticks;

void ogate_auto_cycle_lv(void) {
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
  og_defer_revert = 0;
}

/* Revert everything this module applied, without a reboot.
 * unpatch_memory() is the patch API's counterpart to apply_patches(). */
void ogate_revert_impl(int force_ram) {
  int ok = 0;

  if (!og_applied && !og_tbl_applied && !og_pbidx_applied &&
      !og_enccls_applied && !og_imgh_applied && !og_senwin_applied &&
      !og_lvl_applied && !og_scaler_applied && !og_encsz_applied &&
      !og_live_applied && !og_enclive_applied && !og_orcap_applied &&
      !og_devpath_applied && !og_orcactrl_applied &&
      !og_ae_applied && !og_postdev_applied && !og_encpool_applied &&
      !og_canvas_applied && !og_timing_applied && !og_sapall_applied &&
      !og_hivtbl_applied && !og_mvraw_applied && !og_sapio_applied &&
      !og_obi_applied && !og_shditg_applied && !og_cshd_applied &&
      !og_mnav_applied && !og_slot_applied && !og_slot_pending &&
      !og_live_armed && !og_apply_pending &&
      !og_defer_revert && !og_orcadisp_applied && !og_6k_applied) {
    NotifyBox(2500, "OG: nothing applied");
    return;
  }

  /* Disarm pending apply & 1 Hz / REC re-patch FIRST so CBRs cannot
   * re-dirty RAM mid-revert. */
  og_slot_pending = 0;
  og_apply_pending = 0;
  og_live_armed = 0;
  og_armed_valid = 0;
  og_mode_changed = 0;
  og_allow_hfr = 0;
  og_hfr_10bit = 0;

  if (!force_ram && og_mnav_applied &&
      !ogate_safe_point()) {
    og_defer_revert = 1;
    og_auto_return_lv = 1;
    ogate_log("revert: auto-cycling Canon MENU to enter safe point\n");
    ogate_auto_cycle_lv();
    NotifyBox(5000, "OG revert: press Canon MENU or PLAY once");
    return;
  }

  /* Each stage file owns its own revert. The order below is the order the
   * single-file ogate.c used; keep it unless a camera test says otherwise. */
  ok += ogate_6k_revert();
  ok += ogate_pbidx_revert();
  ok += ogate_enccls_revert();
  ok += ogate_imgh_revert();
  ok += ogate_slot_revert();
  ok += ogate_lvl_revert();
  ok += ogate_senwin_revert();
  ok += ogate_vsize_revert();
  ok += ogate_cshd_revert();
  ok += ogate_shditg_revert();
  ok += ogate_obi_revert();
  ok += ogate_sapio_revert();
  ok += ogate_mvraw_revert();
  ok += ogate_hivtbl_revert();
  ok += ogate_sapall_revert();
  ok += ogate_timing_revert();
  ok += ogate_encpool_revert();
  ok += ogate_postdev_revert();
  ok += ogate_canvas_revert();
  ok += ogate_ae_revert();

  if (og_mnav_applied) {
    if (force_ram || ogate_safe_point()) {
      ok++;
      ogate_finish_deferred_revert();
    } else {
      og_defer_revert = 1;
      ogate_log("revert mnav deferred until safe point\n");
    }
  }

  ok += ogate_orcadisp_revert();
  ok += ogate_orcactrl_revert();
  ok += ogate_orcap_revert();
  ok += ogate_devpath_revert();
  ok += ogate_scaler_revert();
  ok += ogate_enclive_revert();
  ok += ogate_live_revert();
  ok += ogate_encsz_revert();
  ok += ogate_tbl_revert();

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

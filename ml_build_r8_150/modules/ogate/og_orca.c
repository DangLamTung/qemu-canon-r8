/* ogate: Orca (YUV / display) patches: OrcaParam, OrcaCtrl, display path. */

#include "ogate.h"

int og_orcap_applied = 0;
int og_orcactrl_applied = 0;
int og_orcadisp_applied = 0;

void ogate_orcaparam_apply(void *priv, int delta) {
  struct patch p[1];
  char b[200];
  int rc, rc_res;
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);

  (void)priv;
  (void)delta;
  if (og_orcap_applied) {
    NotifyBox(2500, "OG: ORCA param already patched");
    return;
  }
  ogate_mode_line();
  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)OG_ORCAP_H;
  p[0].old_value = OG_ORCAP_H_OLD;
  p[0].new_value = ogate_encode_movw(1u, th); /* movw r1,#th */
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate ORCA param height";

  rc_res = mmu_reserve_pages_for_patches(p, 1);
  rc = apply_patches(p, 1);
  snprintf(b, sizeof(b), "orcaparam apply th=%d rc_res=%d rc=%d new=0x%08X\n",
           (int)th, rc_res, rc, (unsigned)p[0].new_value);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_orcap_applied = 1;
    /* Post-apply readback (same shape as verify prints). */
    snprintf(b, sizeof(b), "  orcaparam: @0x%08X = 0x%08X  %s\n",
             (unsigned)OG_ORCAP_H,
             (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ORCAP_H,
             *(volatile uint32_t *)(uintptr_t)OG_ORCAP_H != OG_ORCAP_H_OLD
                 ? "PATCHED"
                 : "stock(2160)");
    ogate_log(b);
    NotifyBox(3500, "OG ORCA param: height %d", (int)th);
  } else {
    NotifyBox(3500, "OG ORCA param failed rc=0x%x", (unsigned)rc);
  }
}

void ogate_orcactrl_apply(void *priv, int delta) {
  struct patch p[9];
  char b[220];
  int rc, rc_res;
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  /* Width of the UHD case: 3840, or 5952 for the 6K experiment (og_6k.c). */
  uint32_t mw = ogate_encode_movw(0u, (uint32_t)og_tw);
  uint32_t m0 = ogate_encode_movw(0u, th);
  uint32_t m2 = ogate_encode_movw(2u, th);

  (void)priv;
  (void)delta;
  if (og_orcactrl_applied) {
    NotifyBox(2500, "OG: ORCA ctrl already patched");
    return;
  }
  ogate_mode_line();
  memset(p, 0, sizeof(p));

  p[0].addr = (uint8_t *)(uintptr_t)OG_ORCAC_TBB;
  p[0].old_value = OG_ORCAC_TBB_OLD;
  p[0].new_value = OG_ORCAC_TBB_NEW;
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate OrcaCtrlUtil TBB";

  p[1].addr = (uint8_t *)(uintptr_t)OG_ORCAC_C20;
  p[1].old_value = OG_ORCAC_C20_OLD;
  p[1].new_value = 0xBD70u | ((mw & 0xFFFFu) << 16);
  p[1].size = 4;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate OrcaCtrlUtil C20";

  p[2].addr = (uint8_t *)(uintptr_t)OG_ORCAC_C24;
  p[2].old_value = OG_ORCAC_C24_OLD;
  p[2].new_value = (mw >> 16) | 0x60080000u;
  p[2].size = 4;
  p[2].keep_rom_memtype = 1;
  p[2].description = "ogate OrcaCtrlUtil C24";

  p[3].addr = (uint8_t *)(uintptr_t)OG_ORCAC_C28;
  p[3].old_value = OG_ORCAC_C28_OLD;
  p[3].new_value = m0;
  p[3].size = 4;
  p[3].keep_rom_memtype = 1;
  p[3].description = "ogate OrcaCtrlUtil C28";

  p[4].addr = (uint8_t *)(uintptr_t)OG_ORCAC_C2C;
  p[4].old_value = OG_ORCAC_C2C_OLD;
  p[4].new_value = OG_ORCAC_C2C_NEW;
  p[4].size = 4;
  p[4].keep_rom_memtype = 1;
  p[4].description = "ogate OrcaCtrlUtil C2C";

  p[5].addr = (uint8_t *)(uintptr_t)OG_MOVREC1_H;
  p[5].old_value = OG_MOVREC1_H_OLD;
  p[5].new_value = m2;
  p[5].size = 4;
  p[5].keep_rom_memtype = 1;
  p[5].description = "ogate MovieRecorder #1 H";

  p[6].addr = (uint8_t *)(uintptr_t)OG_MOVREC2_LO;
  p[6].old_value = OG_MOVREC2_LO_OLD;
  p[6].new_value = 0x5A87u | ((m2 & 0xFFFFu) << 16);
  p[6].size = 4;
  p[6].keep_rom_memtype = 1;
  p[6].description = "ogate MovieRecorder #2 H lo";

  p[7].addr = (uint8_t *)(uintptr_t)OG_MOVREC2_HI;
  p[7].old_value = OG_MOVREC2_HI_OLD;
  p[7].new_value = (m2 >> 16) | 0xF44F0000u;
  p[7].size = 4;
  p[7].keep_rom_memtype = 1;
  p[7].description = "ogate MovieRecorder #2 H hi";

  /* OG_DEVIO_H (0xE0B84F24) omitted: debug .YUV dump only, saves 1 full 64 kB
   * MMU page. */
  rc_res = mmu_reserve_pages_for_patches(p, 8);
  rc = apply_patches(p, 8);
  snprintf(b, sizeof(b),
           "orcactrl apply n=8 th=%d rc_res=%d rc=%d tbb=0x%08X mr1=0x%08X\n",
           (int)th, rc_res, rc,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ORCAC_TBB,
           (unsigned)*(volatile uint32_t *)(uintptr_t)OG_MOVREC1_H);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_orcactrl_applied = 1;
    NotifyBox(3500, "OG ORCA/Rec/Dev: %dx%d", og_tw, (int)th);
  } else {
    NotifyBox(3500, "OG orcactrl failed rc=0x%x", (unsigned)rc);
  }

  /* Only run when the main ORCA group actually landed (otherwise the
   * C28/height writes it depends on are stock and forcing the DISP gate would
   * be nonsense), and for any height above 2160: the ROM gate compares
   * against 2160, so every larger height falls into MEMNAVI, not only 2560
   * (review #4/#5). */
  if (og_orca_disp && og_orcactrl_applied && th > 2160u &&
      !og_orcadisp_applied) {
    uint32_t neww = ogate_encode_cmp_r1_imm(th);
    /* Gate 2 at 0xE09E8152..154 can stay 32-bit aligned at 0xE09E8154 only if
     * hw1 remains 0xF5B1 (true for 2384, 2560, 2688, 2816, ...). */
    if (neww == 0u || (neww & 0xFFFFu) != 0xF5B1u) {
      snprintf(
          b, sizeof(b),
          "orcadisp: height %d not encodable for aligned gate2 - skipped\n",
          (int)th);
      ogate_log(b);
    } else if (num_patches + 2 > (int)MAX_PATCHES) {
      ogate_log("orcadisp: skipped - MAX_PATCHES budget full\n");
    } else {
      struct patch dp[2];
      int drc_res, drc;
      memset(dp, 0, sizeof(dp));
      dp[0].addr = (uint8_t *)(uintptr_t)OG_ORCADISP_1_ADDR;
      dp[0].old_value = OG_ORCADISP_1_OLD;
      dp[0].new_value = neww;
      dp[0].size = 4;
      dp[0].keep_rom_memtype = 1;
      dp[0].description = "ogate OrcaCtrl_Init cmp height";
      dp[1].addr = (uint8_t *)(uintptr_t)OG_ORCADISP_2_ADDR;
      dp[1].old_value = OG_ORCADISP_2_OLD;
      dp[1].new_value = OG_ORCADISP_2_HI | (neww >> 16);
      dp[1].size = 4;
      dp[1].keep_rom_memtype = 1;
      dp[1].description = "ogate OrcaCtrl_Create cmp height";
      drc_res = mmu_reserve_pages_for_patches(dp, 2);
      drc = apply_patches(dp, 2);
      snprintf(b, sizeof(b),
               "orcadisp apply th=%d n=2 rc_res=%d rc=%d w1=0x%08X w2=0x%08X\n",
               (int)th, drc_res, drc,
               (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ORCADISP_1_ADDR,
               (unsigned)*(volatile uint32_t *)(uintptr_t)OG_ORCADISP_2_ADDR);
      ogate_log(b);
      if (drc == E_PATCH_OK)
        og_orcadisp_applied = 1;
    }
  }
}

/* Undo the orcadisp patches; returns 1 if anything was reverted. */
int ogate_orcadisp_revert(void) {
  if (!og_orcadisp_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_ORCADISP_1_ADDR);
  unpatch_memory((uintptr_t)OG_ORCADISP_2_ADDR);
  og_orcadisp_applied = 0;
  ogate_log("revert orcadisp done\n");
  return 1;
}

/* Undo the orcactrl patches; returns 1 if anything was reverted. */
int ogate_orcactrl_revert(void) {
  if (!og_orcactrl_applied)
    return 0;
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
  return 1;
}

/* Undo the orcap patches; returns 1 if anything was reverted. */
int ogate_orcap_revert(void) {
  if (!og_orcap_applied)
    return 0;
  unpatch_memory((uintptr_t)OG_ORCAP_H);
  og_orcap_applied = 0;
  ogate_log("revert orcaparam done\n");
  return 1;
}

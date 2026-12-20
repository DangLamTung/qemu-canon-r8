/* ogate: 4K Open Gate (3840x2560, 3:2) and widescreen movie presets for the
 * Canon EOS R8, firmware 1.5.0.
 *
 * The sensor reads the full 6192x4120 through factory slot 0 (og_sensor.c), the
 * develop, ORCA and encoder sizes are raised to 3840 x ogate.th (og_develop.c,
 * og_orca.c, og_encoder.c), and og_modes.c applies and reverts the groups in
 * order. ROM addresses live in og_rom_r8_150.h; design notes in
 * analysis/OGATE_PATCH_NOTES.md.
 */

/* ogate: shared declarations between the ogate source files. */
#ifndef OGATE_H
#define OGATE_H

#include <config.h>
#include <dryos.h>
#include <fio-ml.h>
#include <menu.h>
#include <bmp.h>
#include <module.h>
#include <patch.h>
#include <property.h>
#include <propvalues.h>
#include <stdio.h>
#include <string.h>

/* src/patch_mmu.h is not visible to module builds, declare what we need. */
extern int mmu_reserve_pages_for_patches(const struct patch *patches,
                                         uint32_t count);
extern uint32_t mmu_patch_max_irqoff_us;
extern void dcache_clean(uint32_t addr, uint32_t size);
extern void dcache_clean_multicore(uint32_t addr, uint32_t size);
/* ML patch bookkeeping (src/patch.c / patch.h): MAX_PATCHES is 96 on this
 * non-LOW_MEM build (CRASH logs show pch=67/96), and apply_patches() refuses the
 * WHOLE batch with E_PATCH_TOO_MANY_PATCHES once the table is full. Report it in the verify log so the budget is visible on
 * camera. */
extern int num_patches;

#define OG_IMGH_FULL 4120u
#define OG_TBL_STRIDE 20u
#define OG_TBL_FIRST 7 /* first 3840x2160 record */
#define OG_TBL_COUNT 7 /* 7 of them */
#define OG_ENC_REC 48u
#define OG_ENC_N 37u
#define OG_ENC_LEVEL_OFS 20u
#define OG_DEV_STRIDE 0x57Cu
#define OG_DEV_COUNT 32u
#define OG_DEV_SIZE (OG_DEV_COUNT * OG_DEV_STRIDE)
#define OG_DEV_REC_IDX 19u
#define OG_MD_LIT_OFF 0x20u
#define OG_MD_REC0_OFF 0x30u
#define OG_MD_SIZE 0x1428u
/* Patch #9: live DRAM copy of the sensor readout window at 0x0033E8xx
 * (5832x3368 -> 5832x4000). Canon reads this copy, not the ROM table. */
#define OG_LIVE_LO 0x0033E000u
#define OG_LIVE_HI 0x0033F000u
#define OG_ENC_LIVE_W 3840u
#define OG_ENC_LIVE_H 2160u
#define OG_BGMT_MENU 0x0Cu
#define OG_H5_MAGIC     0x63764931u /* literal 0xE076FB40 */
#define OG_H11_MAGIC    0x72654932u /* literal 0xE076FFEC (0x72654931) + 1 */
/* RAW keypress hook: re-apply the live RAM values on the REC press itself, so
 * the encoder cannot read a value Canon rebuilt a moment earlier. Always
 * returns 1 (pass) - this module must never swallow a button. */
#define OG_BGMT_REC 0x2Du
#define OG_ORCADISP_2_HI                                                       \
  0xD1030000u /* preserve bne.n 0xE09E8160 at 0xE09E8156      */
/* Patch #14: 16:9 4K AE grid/window @0xE13AB650..0xE13AB68C set to the 3:2
 * 4000-row entry above it; a short AE window overflowed BUF_A (Err 70). */
#define OG_CELL_MERGE_GAP 0x100u
/* Patch #21: MvPostDevelop pointer table in RAM (slots 0..4 @0x0003D1C4..D8)
 * and the display crop tables, re-pointed to edited RAM copies. */
#define OG_POST_SLOTS_N 5
#define OG_POST_REC_LEN 0x110u
#define OG_CROP_LEN 0xA0u
#define OG_ORBIT_STOCK_SZ 0x0DA7182Fu /* 3495 x 6191 */
#define OG_ORBIT_FULL_SZ 0x1017182Fu  /* 4119 x 6191 */
#define OG_MVRAW_LEN (OG_MVRAW_HI - OG_MVRAW_LO)
#define OG_SAPIO_CNT 50u
#define OG_SAPIO_LEN (OG_SAPIO_CNT * 12u)
#define OG_OBI_CNT 86u
#define OG_OBI_LEN (OG_OBI_CNT * 8u)
#define OG_SHDITG_LEN 1432u
#define OG_MNAV_M7_OFS 0x1388u
#define OG_MNAV_E01_OFS (OG_MNAV_M7_OFS + 0x01u * 16u)
#define OG_MNAV_E12_OFS (OG_MNAV_M7_OFS + 0x12u * 16u)
#define OG_MNAV_E01_R3_OFS 0x05000000u /* 15.00M x 3 = 45.00M in reg 3 (end 0x07D00000 <= 0x07F50000) */
#define OG_MNAV_E12_R4_CNT 3u
#define OG_DEVPATH_CNT 85u
#define OG_DEVPATH_STRIDE 0x190u
#define OG_DEVPATH_LEN (OG_DEVPATH_CNT * OG_DEVPATH_STRIDE)
#define OG_DAFCAP_MAIN_CNT 85u
#define OG_DAFCAP_FACT_CNT 93u
/* Zero-FIO LCD Debug HUD buffers (kept static off ogate_wd_task's 4 KB stack). */
/* 14, not 16: the RS0 + CvFull rows added at the bottom must end where the old 23-row
 * HUD ended (y ~366), clear of Canon's bottom-row icons. */
#define OG_HUD_NROWS 14
#define OG_HUD_COLS 86

#include "og_rom_r8_150.h"

struct og_ae_cell {
  uint32_t addr, stock, val;
};

struct og_cmos_cell {
  uint32_t off, stock, val;
};

/* Live View 16:9 letterbox rows in RAM (same as xpan_mmu.c): LCD 0x00022B84,
 * EVF1 0x00022D64, EVF2 0x00022F44. */
struct og_lv_win_row {
  uint32_t addr;
  uint16_t win_w, area_h, y_pad;
  uint32_t stk_h, stk_y;
};

/* og_menu.c: menu, config and module state */
extern int og_value;
extern int og_th;
extern int og_rec;
extern int og_inh;
extern int og_video_ar;
extern int og_lvfull;
extern int og_shd_off;
extern int og_shd_h;
extern int og_lvl;
extern int og_slot_mode;
extern int og_orca_disp;
extern int og_cvrm;
extern int og_dmlog;
extern int og_livelog;
extern volatile int og_slot_pending;
extern volatile int og_apply_pending;
void ogate_report(void *priv, int delta);

/* og_core.c: shared helpers: logging, cache clean, patch helpers */
extern volatile int og_log_dirty;
int ogate_ceil_div(int a, int b);
void ogate_mode_line(void);
int ogate_vsize(int mode, int subarg);
void ogate_clean_ram_range(uint32_t addr, uint32_t size);
void ogate_clean_ram_u32(uint32_t addr);
uint32_t ogate_encode_movw(uint32_t rd, uint32_t imm);
void ogate_log_ram(const char *s);
void ogate_log_flush(int allow_rec);
void ogate_log(const char *s);
uint32_t ogate_gcd(uint32_t a, uint32_t b);
int og_cell32(uint8_t *base, uint32_t off, uint32_t val, int write);
void ogate_record_ram_write(uint32_t *addrs, uint32_t *olds, int *n,
                                   int max_n, uint32_t addr, uint32_t oldv);
uint32_t ogate_rd32(uint32_t a);
uint32_t ogate_encode_cmp_r1_imm(uint32_t v);
int ogate_ram_ptr_ok(uint32_t v);
int ogate_safe_point(void);
int ogate_apply_cells(const struct og_ae_cell *cells, int count,
                             const char *desc, uint32_t *out_addrs, int *out_n,
                             int *rc_res_out, int is_insn);
void ogate_unpatch_addrs(const uint32_t *addrs, int n);
void ogate_apply_lit_patch(uint32_t lit_addr, uint32_t stock,
                                  uint32_t new_val, const char *desc,
                                  const char *tag, int *flag);
int ogate_popcount32(uint32_t v);
void ogate_pre_reserve_mmu(int want_og);

/* og_sensor.c: sensor readout: image size, window, timing, slot remap */
extern int og_applied;
extern char ogate_msg[64];
extern int og_imgh_applied;
extern int og_senwin_applied;
extern int og_tbl_applied;
extern int og_timing_applied;
extern int og_slot_applied;
extern uint32_t og_timing_paddrs[16];
extern int og_timing_np;
void ogate_imgsize_apply(void *priv, int delta);
void ogate_senwin_apply(void *priv, int delta);
void ogate_apply(void *priv, int delta);
void ogate_table_apply(void *priv, int delta);
void ogate_table_report(void *priv, int delta);
void ogate_slot0_apply(void *priv, int delta);
int ogate_imgh_revert(void);
int ogate_slot_revert(void);
int ogate_senwin_revert(void);
int ogate_vsize_revert(void);
int ogate_timing_revert(void);
int ogate_tbl_revert(void);
void ogate_timing_apply(void *priv, int delta);

/* og_rawfe.c: raw front-end (e00): AE, SAP, ObInteg, shading, MvRawPro */
extern int og_ae_applied;
extern int og_sapall_applied;
extern int og_mvraw_applied;
extern int og_sapio_applied;
extern int og_obi_applied;
extern int og_shditg_applied;
extern int og_cshd_applied;
extern int og_hivtbl_applied;
int ogate_cshd_revert(void);
int ogate_shditg_revert(void);
int ogate_obi_revert(void);
int ogate_sapio_revert(void);
int ogate_mvraw_revert(void);
int ogate_hivtbl_revert(void);
int ogate_sapall_revert(void);
int ogate_ae_revert(void);
int ogate_rawpipe_apply(int with_timing);

/* og_develop.c: develop / post-develop (e12): scaler, canvas, LV window, devpath */
extern int og_scaler_applied;
extern int og_devpath_applied;
extern int og_canvas_applied;
extern int og_postdev_applied;
extern const uint32_t og_post_slots[OG_POST_SLOTS_N];
extern const uint32_t og_post_stock[OG_POST_SLOTS_N];
void ogate_scaler_apply(void *priv, int delta);
void ogate_scaler_upgrade_inh(void);
void ogate_canvas_apply(void *priv, int delta);
void ogate_postdev_apply(void *priv, int delta);
void ogate_devpath_apply(void *priv, int delta);
int ogate_postdev_revert(void);
int ogate_canvas_revert(void);
int ogate_devpath_revert(void);
int ogate_scaler_revert(void);

/* og_orca.c: Orca (YUV/display) patches */
extern int og_orcap_applied;
extern int og_orcactrl_applied;
extern int og_orcadisp_applied;
void ogate_orcaparam_apply(void *priv, int delta);
void ogate_orcactrl_apply(void *priv, int delta);
int ogate_orcadisp_revert(void);
int ogate_orcactrl_revert(void);
int ogate_orcap_revert(void);

/* og_encoder.c: encoder: size index, level, live re-patch */
extern int og_pbidx_applied;
extern int og_enccls_applied;
extern int og_live_armed;
extern int og_lvl_applied;
extern int og_encsz_applied;
extern int og_live_applied;
extern int og_enclive_applied;
void ogate_sizeindex_apply(void *priv, int delta);
void ogate_encsize_apply(void *priv, int delta);
void ogate_enclevel_apply(void *priv, int delta);
void ogate_encsize2_apply(void *priv, int delta);
void ogate_live_apply(void *priv, int delta);
void ogate_encsize_live_apply(void *priv, int delta);
void ogate_live_repatch(void);
int ogate_pbidx_revert(void);
int ogate_enccls_revert(void);
int ogate_lvl_revert(void);
int ogate_enclive_revert(void);
int ogate_live_revert(void);
int ogate_encsz_revert(void);

/* og_memory.c: memory: encoder pools, MemoryNavigator */
extern int og_encpool_applied;
extern int og_mnav_applied;
extern uint8_t og_mnav_kind[10];
void ogate_encpool_apply(void *priv, int delta);
void ogate_mnav_apply(void *priv, int delta);
void ogate_mnav_recheck(void);
void ogate_restore_mnav_ram(void);
int ogate_encpool_revert(void);

/* og_6k.c: 6K (5952 x 2496) experiment, opt-in, step by step */
#define OG_6K_W 5952u
#define OG_6K_H 2496u
extern int og_tw;          /* output width: 3840, or OG_6K_W while step T2 is on */
extern int og_6k_step;     /* menu: 0 off, 1 T0 probe, 2 T1 MP4 lists, 3 T2 width */
extern int og_6k_applied;
uint32_t ogate_modimm12(uint32_t v);
uint32_t ogate_6k_pages(uint32_t *out, int max);
void ogate_6k_probe(void *priv, int delta);
void ogate_6k_apply(void);
int ogate_6k_revert(void);
void ogate_apply_6k_video(void *priv, int delta);

/* og_presets.c: presets and enable-all */
extern int og_armed_valid;
extern int og_allow_hfr;
extern int og_hfr_10bit;
extern volatile int og_mode_changed;
extern int og_applied_th;
void ogate_arm_mode_snapshot(void);
void ogate_apply_xpan_video(void *priv, int delta);
void ogate_apply_scope_video(void *priv, int delta);
void ogate_apply_univis_video(void *priv, int delta);
void ogate_apply_dci_video(void *priv, int delta);
void ogate_apply_og32_video(void *priv, int delta);
void ogate_apply_og32_hfr(void *priv, int delta);
void ogate_apply_og32_hfr10(void *priv, int delta);
void ogate_enable_all(void *priv, int delta);
void ogate_run_boot_hooks(void);

/* og_revert.c: revert */
extern volatile int og_defer_revert;
extern int og_auto_return_lv;
extern int og_safe_ticks;
void ogate_revert_impl(int force_ram);
void ogate_revert(void *priv, int delta);
void ogate_auto_cycle_lv(void);

/* og_diag.c: diagnostics (OGATE_DIAG=1 only) */
void ogate_heap_snap_menu(void *priv, int delta);
void ogate_dm_arm_next_rec(void *priv, int delta);
void ogate_dm_dump_now(void *priv, int delta);
void ogate_hud_arm(void *priv, int delta);
MENU_UPDATE_FUNC(ogate_hud_upd);

/* Diagnostics (og_diag.c) are only built with `make OGATE_DIAG=1`. Without it the
 * hooks below are empty and the Debug menu, ogate.dmlog and ogate.livelog are gone. */
#ifndef OGATE_DIAG
#define OGATE_DIAG 0
#endif
#if OGATE_DIAG
void ogate_verify(void *priv, int delta);
void ogate_dm_arm(void);
int ogate_diag_tick(void);
void ogate_diag_rec_key(struct event *ev);
void ogate_diag_deinit(void);
#else
static inline void ogate_verify(void *priv, int delta) { (void)priv; (void)delta; }
static inline void ogate_dm_arm(void) {}
static inline int ogate_diag_tick(void) { return 0; }
static inline void ogate_diag_rec_key(struct event *ev) { (void)ev; }
static inline void ogate_diag_deinit(void) {}
#endif

#endif

/** Open Gate prototype for Canon EOS R8 1.5.0 — ONE 4-byte instruction.
 *
 * Prima::ShootVsizeSetting.c has a pure lookup at 0xE0C9C0EA: (mode, subarg) ->
 * vertical-size constant. For mode 2 with subarg 6 it returns 4096, and that is
 * the only place the 4K-width value appears:
 *
 *   e0c9c108  cmp  r1, #6
 *   e0c9c10a  beq.n 0xE0C9C110
 *   e0c9c10c  mov  r4, r2          ; 3111
 *   e0c9c10e  b    0xE0C9C132
 *   e0c9c110  mov.w r4, #4096      ; <-- this instruction, 4 bytes: 4F F4 80 54
 *
 * This module rewrites only those 4 bytes (imm8 of the MOVW), through the
 * multi-page MMU pool, and prints the lookup result before and after so the
 * effect is measurable on the camera. Nothing else is touched.
 *
 * Deliberately tiny blast radius: earlier attempts that patched the whole
 * 6000x3368 JPEG size set (18 words across two ROM pages) hung the camera in
 * ImgScheStateShootNormal.c:1350, because the DIGIC X coupled tables
 * (sensor blob / MemoryNavigator / SAP / develop / encoder) disagreed.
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

#define OG_PROP_IMAGE_ASPECT 0x80040054u
#define OG_IMGH_FULL 4120u
#define OG_TBL_STRIDE 20u
#define OG_TBL_FIRST 7 /* first 3840x2160 record */
#define OG_TBL_COUNT 7 /* 7 of them */
#define OG_ENC_REC 48u
#define OG_ENC_N 37u
#define OG_ENC_LEVEL_OFS 20u
#define OG_ENC_MAXKBPS_OFS 28u
/* ML allows MAX_PATCHES = 32 total. The five mandatory groups already use 13
 * slots (1 + 1 + 7 + 2 + 2), so this optional group may add at most 19.
 * Only the 4K-style records (MAX_KBPS == 120000) are touched: 15 of them, so
 * 13 + 15 = 28 fits. Patching all 22 level-51/52 records returned
 * E_PATCH_TOO_MANY_PATCHES (4) when combined with the other groups. */
#define OG_ENC_KBPS_4K 120000u
#define OG_DEV_STRIDE 0x57Cu
#define OG_DEV_COUNT 32u
#define OG_DEV_SIZE (OG_DEV_COUNT * OG_DEV_STRIDE)
#define OG_DEV_REC_IDX 19u
#define OG_MD_LIT_OFF 0x20u
#define OG_MD_REC0_OFF 0x30u
#define OG_MD_SIZE 0x1428u
/* Patch #9 (V3.3, R6 method): patch the LIVE DRAM copy of the sensor readout
 * window instead of the ROM table. The hardware ogprobe run found the live copy
 * at RAM 0x0033E8xx: needle 0x0D2816C8 (5832x3368, the 16:9 movie window) is
 * present twice, next to 0x0FA016C8 (5832x4000, the full window). Patching the
 * ROM table at 0xE10349D0 did nothing because Canon reads this RAM copy.
 * This is a plain RAM write: it uses ZERO MAX_PATCHES slots and is revertible.
 */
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
#define OG_R8_CMOS_ROWS_OFF 0x43B0u
/* Patch #14 (V4.1, R6 og_ae_words 1:1 port — 7 ROM slots):
 * R8 16:9 4K AE 24x16 block grid & window @ 0xE13AB650..0xE13AB68C, matched to
 * Canon's own 3:2 4000-row entry immediately above it @ 0xE13AB610..0xE13AB64C:
 *   0xE13AB654: grid y     428  -> 108
 *   0xE13AB65C: grid H     3360 -> 4000
 *   0xE13AB670: block H1   210  -> 250
 *   0xE13AB674: block H2   210  -> 250
 *   0xE13AB678: block H3   210  -> 250
 *   0xE13AB684: win  y     420  -> 108
 *   0xE13AB68C: win  H     3376 -> 4000
 * On R6 (og_r6_190.h.txt:244-259), leaving the 16:9 AE window shorter than the
 * 3:2 sensor readout overflowed the HEAD buffer (BUF_A -> Err 70). */
#define OG_CELL_MERGE_GAP 0x100u
/* Patch #21 (Dot 2 — R6 OG_POST_* + OG_CROP_TBL 1:1 port, 0 ROM patch slots):
 * R8 MvPostDevelop .data pointer table in live RAM:
 *   slots 0..3 @ { 0x0003D1C4, 0x0003D1C8, 0x0003D1CC, 0x0003D1D4 } (Digital IS
 * OFF) slot  4    @   0x0003D1D8 (p=5, Digital IS Standard: 4264x2400 ->
 * 4264x2844) stock ROM  = { 0xE22636C4, 0xE22637D4, 0xE22638E4, 0xE22656A4,
 * 0xE22657B4 } (0x110 B each) display crop tables: 0xE2262FE4 (slots 0..2) and
 * 0xE2263444 (slots 3..4), 0xA0 B each. */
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
#define OG_MNAV_E00_OFS (OG_MNAV_M7_OFS + 0x00u * 16u)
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

struct og_digic_cell {
  uint32_t off, reg, stock, val;
};

struct og_cmos_cell {
  uint32_t off, stock, val;
};

/* Live View LCD/EVF 16:9 letterbox window rows in .data RAM (0 ROM slots).
 * Same verified addresses as xpan_mmu.c lv_rows_alt:
 *   0x00022B84 LCD  (900x600 area, stock 506 @ y=47)
 *   0x00022D64 EVF1 (1024x682 area, stock 576 @ y=53)
 *   0x00022F44 EVF2 (900x600 area, stock 506 @ y=131, y_pad=84) */
struct og_lv_win_row {
  uint32_t addr;
  uint16_t win_w, area_h, y_pad;
  uint32_t stk_h, stk_y;
};

/* config (og_menu.c) and shared state */
extern int og_value;
extern int og_th;
extern int og_rec;
extern int og_inh;
extern int og_video_ar;
extern int og_applied;
extern char ogate_msg[64];
extern volatile int og_log_dirty;
extern int og_aspect;
extern int og_lvfull;
extern int og_hivshd_byp;
extern int og_shd_off;
extern int og_hfr60_t2;
extern int og_hfr60_t6;
extern int og_shd_h;
extern int og_lvl;
extern int og_slot_mode;
extern int og_orca_disp;
extern int og_dmlog;
extern int og_livelog;
extern int og_pbidx_applied;
extern int og_enccls_applied;
extern int og_imgh_applied;
extern int og_senwin_applied;
extern int og_live_armed;
extern uint32_t og_tbl_paddrs[OG_TBL_COUNT];
extern int og_tbl_np;
extern int og_tbl_applied;
extern int og_lvl_applied;
extern int og_scaler_applied;
extern int og_scaler_inh_patched;
extern int og_encpool_applied;
extern int og_encsz_applied;
extern int og_orcap_applied;
extern int og_devpath_applied;
extern int og_orcactrl_applied;
extern int og_sblob_applied;
extern int og_ae_applied;
extern int og_canvas_applied;
extern int og_postdev_applied;
extern int og_timing_applied;
extern int og_sapall_applied;
extern int og_mvraw_applied;
extern int og_sapio_applied;
extern int og_obi_applied;
extern int og_shditg_applied;
extern int og_cshd_applied;
extern int og_mnav_applied;
extern volatile int og_sblob_pending;
extern volatile int og_slot_pending;
extern volatile int og_apply_pending;
extern volatile int og_defer_revert;
extern int og_hivtbl_applied;
extern int og_armed_valid;
extern int og_allow_hfr;
extern int og_hfr_10bit;
extern volatile int og_mode_changed;
extern int og_applied_th;
extern int og_live_applied;
extern uint32_t og_live_addr[8];
extern uint32_t og_live_old[8];
extern int og_live_n;
extern int og_enclive_applied;
extern uint32_t og_enclive_addr[16];
extern uint32_t og_enclive_old[16];
extern int og_enclive_n;
extern int og_auto_return_lv;
extern int og_safe_ticks;
extern int og_slot_applied;
extern int og_dm_dump_pending;
extern int og_dm_recwatch;
extern uint32_t og_dm_press_ms;
extern volatile int og_wd_running;
extern volatile int og_wd_stop;
extern int og_orcadisp_applied;
extern const struct og_digic_cell og_r8_digic_cells[7];
extern uint32_t og_ae_paddrs[14];
extern int og_ae_np;
extern uint32_t og_canvas_paddrs[3];
extern int og_canvas_np;
extern const uint32_t og_post_slots[OG_POST_SLOTS_N];
extern const uint32_t og_post_stock[OG_POST_SLOTS_N];
extern uint32_t og_encpool_paddrs[24];
extern int og_encpool_np;
extern uint32_t og_timing_paddrs[16];
extern int og_timing_np;
extern uint32_t og_sapall_paddrs[26];
extern int og_sapall_np;
extern uint32_t og_hivtbl_paddrs[4];
extern int og_hivtbl_np;
extern uint32_t og_cshd_paddrs[2];
extern int og_cshd_np;
extern uint8_t og_mnav_kind[10];
extern uint32_t og_dafcap_paddrs[2];
extern int og_dafcap_np;
extern uint32_t og_slot_paddrs[2];
extern int og_slot_np;
extern uint32_t og_dafmode_paddrs[1];
extern int og_dafmode_np;

/* cross-file functions */
int ogate_ceil_div(int a, int b);
void ogate_mode_line(void);
int ogate_vsize(int mode, int subarg);
void ogate_clean_ram_range(uint32_t addr, uint32_t size);
void ogate_clean_ram_u32(uint32_t addr);
uint32_t ogate_encode_movw(uint32_t rd, uint32_t imm);
void ogate_log_ram(const char *s);
void ogate_log_flush(int allow_rec);
void ogate_log(const char *s);
int ogate_prop_get(uint32_t prop, void **ptr, uint32_t *len);
void ogate_aspect_test(void *priv, int delta);
void ogate_sizeindex_apply(void *priv, int delta);
void ogate_encsize_apply(void *priv, int delta);
void ogate_imgsize_apply(void *priv, int delta);
void ogate_senwin_apply(void *priv, int delta);
void ogate_apply(void *priv, int delta);
void ogate_table_apply(void *priv, int delta);
void ogate_table_report(void *priv, int delta);
void ogate_report(void *priv, int delta);
uint32_t ogate_gcd(uint32_t a, uint32_t b);
int og_cell32(uint8_t *base, uint32_t off, uint32_t val, int write);
void ogate_scaler_apply(void *priv, int delta);
void ogate_scaler_upgrade_inh(void);
void ogate_enclevel_apply(void *priv, int delta);
int ogate_want_sblob(void);
void ogate_arm_mode_snapshot(void);
void ogate_encsize2_apply(void *priv, int delta);
void ogate_live_apply(void *priv, int delta);
void ogate_encsize_live_apply(void *priv, int delta);
void ogate_record_ram_write(uint32_t *addrs, uint32_t *olds, int *n,
                                   int max_n, uint32_t addr, uint32_t oldv);
void ogate_live_repatch(void);
uint32_t ogate_rd32(uint32_t a);
void ogate_rec_track(void);
void ogate_heap_snap(const char *tag);
void ogate_heap_snap_menu(void *priv, int delta);
void ogate_hfrflag_apply(void *priv, int delta);
void ogate_orcaparam_apply(void *priv, int delta);
uint32_t ogate_encode_cmp_r1_imm(uint32_t v);
void ogate_orcactrl_apply(void *priv, int delta);
int ogate_ram_ptr_ok(uint32_t v);
int ogate_safe_point(void);
void ogate_restore_blobs_ram(void);
void ogate_sensor_blob_apply(void *priv, int delta);
int ogate_apply_cells(const struct og_ae_cell *cells, int count,
                             const char *desc, uint32_t *out_addrs, int *out_n,
                             int *rc_res_out, int is_insn);
void ogate_unpatch_addrs(const uint32_t *addrs, int n);
void ogate_apply_lit_patch(uint32_t lit_addr, uint32_t stock,
                                  uint32_t new_val, const char *desc,
                                  const char *tag, int *flag);
void ogate_canvas_apply(void *priv, int delta);
void ogate_lv_win_revert(void);
void ogate_postdev_apply(void *priv, int delta);
void ogate_encpool_apply(void *priv, int delta);
void ogate_hivshd_bypass_revert(void);
void ogate_orbit_ram_revert(void);
void ogate_mvraw_apply(void *priv, int delta);
void ogate_mnav_apply(void *priv, int delta);
void ogate_mnav_recheck(void);
void ogate_devpath_apply(void *priv, int delta);
void ogate_slot0_apply(void *priv, int delta);
void ogate_dm_config_classes(int diag);
void ogate_dm_rec_mark(const char *tag, int sec);
void ogate_dm_auto_dump(void);
void ogate_dm_arm_next_rec(void *priv, int delta);
void ogate_dm_dump_now(void *priv, int delta);
void ogate_log_rec_tick(int sec);
void ogate_hud_arm(void *priv, int delta);
MENU_UPDATE_FUNC(ogate_hud_upd);
int ogate_popcount32(uint32_t v);
void ogate_wd_ensure(void);
void ogate_restore_mnav_ram(void);
void ogate_revert_impl(int force_ram);
void ogate_revert(void *priv, int delta);
void ogate_apply_xpan_video(void *priv, int delta);
void ogate_apply_scope_video(void *priv, int delta);
void ogate_apply_univis_video(void *priv, int delta);
void ogate_apply_dci_video(void *priv, int delta);
void ogate_apply_og32_video(void *priv, int delta);
void ogate_apply_og32_30p(void *priv, int delta);
void ogate_apply_og32_hfr(void *priv, int delta);
void ogate_apply_og32_hfr10(void *priv, int delta);
void ogate_apply_og50_tall(void *priv, int delta);
void ogate_pre_reserve_mmu(int want_og, int want_sblob);
void ogate_enable_all(void *priv, int delta);
void ogate_run_boot_hooks(void);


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

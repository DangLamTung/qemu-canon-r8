/** crm_exp — Phase 2 CRM (Cinema RAW Light) experiment for Canon EOS R8 1.5.0.
 *
 * Static ROM analysis (analysis/CRM_PHASE1_STATIC_DIG.md) found the whole CRM
 * pipeline is present in the R8 firmware; the entry point is Canon's own
 * MovieControlParam property:
 *
 *   0xE07B7F58  MVR SetIns dispatch on row kind (manager+0x37A):
 *                 1 = MP4, 3 = CRM, 4 = MXF, 5 = WAVE, else STREAMING.
 *   mvrChangeAckCBR(0xE07BD2A8) handles PROP_MOVIE_CONTROL_PARAM (0x800000CC,
 *                 52 bytes) at 0xE07BDDFE: copies bytes 4..15 into the record
 *                 row, so Container (prop+0x0A) becomes row+6 = kind and
 *                 BitDepth (prop+0x0E) becomes row+10 = bpp.  It also copies
 *                 rawmovie index prop+0x2C -> manager+0x338.
 *   0xE07BA52E  MVR reads/writes the same 52-byte property; when Container==3
 *                 it forces BitDepth=12 and sets the CRM rates.
 *   0xE07B810A  "SetIns CRM": CodecType 0xD/0xF, copies manager+0x780
 * table[idx] (rawmovie size entry: totalW,totalH,cropL,cropT,cropR,cropB) into
 * ctx+0x2650.
 *
 * So we can try to enable the dormant CRM path through the *property* Canon
 * itself uses, without patching a single instruction:
 *   - crm.probe / "log state" is read-only: dumps PROP_MOVIE_MODE_DX,
 *     PROP_MOVIE_CONTROL_PARAM, the MVR record row, ctx and manager+0x780.
 *   - "write MOVIE_CONTROL_PARAM = CRM" reads the current 52-byte value,
 * changes only Container (+0x0A), BitDepth (+0x0E) and optionally rawmovie
 * index
 *     (+0x2C), and writes it back with prop_request_change().
 *   Requires crm.enable=1 and prop.extra=1 (the property is in the opt-in write
 *   whitelist). RAM/property only, never writes flash.
 *
 * Remaining unknowns tracked in the report: where manager+0x780 gets filled
 * (mvrChangeAckCBR change id 23 "Rawmovie", 0xD0 bytes), the mechaless/Mop CRX
 * start, and LvEncodeController's "lv_rawmovie" event (raw Bayer encode).
 */

#include <bmp.h>
#include <config.h>
#include <dryos.h>
#include <fio-ml.h>
#include <menu.h>
#include <module.h>
#include <patch.h>
#include <property.h>
#include <propvalues.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <timer.h>

#include "crm_trace.h"

static volatile uint32_t
    crm_fail_vals[4]; /* 0=Remain 1=Cannot 2=pool ptr (fail-hook) */
static volatile uint32_t
    crm_state_snap[8]; /* quiet=2: state at late dump:
                          ctrl,st8,st18,s60,rf,edw,ck,p22used */

/* src/patch_mmu.h is not visible to module builds. */
extern int mmu_reserve_pages_for_patches(const struct patch *patches,
                                         uint32_t count);
extern uint32_t mmu_patch_max_irqoff_us;
extern const char *get_assert_msg(void);
extern void refresh_yuv_from_rgb(void);

/* Mechaless switch (analysis §23): 0xE07CFC0C() returns GuiParam(0x13F) != 0;
 * 0xE040B22C maps it to MVR param+0 = 6 -> Mop IDLEHandler takes
 * MopMechalessSeqStartPreRec.  Patch the function to return 1:
 *   0xE07CFC0C: 10 b5 40 f2 = push {r4,lr}; movw r0,#0x13f
 *   -> movs r0,#1 ; bx lr   = 01 20 70 47 (word 0x47702001) */
#define CRM_MECH_ADDR 0xE07CFC0Cu
#define CRM_MECH_OLD 0xF240B510u
#define CRM_MECH_NEW 0x47702001u

/* Direct fallback (analysis §25/§26): in 0xE040B18C the call to 0xE040B22C
 * at 0xE040B1A4 computes the MVR param+0 value; replace it by "movs r0,#6; nop"
 * so the following bl set_mvr0 (0xE040B1A8, unchanged) always gets 6
 * (mechaless), regardless of GuiParam 0x13F.
 *   0xE040B1A4: bl 0xE040B22C = 00 f0 42 f8 (word 0xF842F000)
 *   -> movs r0,#6 ; nop       = 06 20 00 bf (word 0xBF002006) */
#define CRM_MVR0_ADDR 0xE040B1A4u
#define CRM_MVR0_OLD 0xF842F000u
#define CRM_MVR0_NEW 0xBF002006u

/* Arm-gate patch (analysis sec. 44): ImgSche job checks
 * 0xE073103E(0xE0773E04(1)) before calling arm fn 0xE0A9E032.  0xE073103E(x) is
 * just "x == 1", so replace the call at 0xE0CA13E8 with "movs r0,#1; nop" to
 * always take the arm branch. 0xE0CA13E8: bl 0xE073103E = 8f f6 29 f6 (word
 * 0xF629F68F)
 *   -> movs r0,#1 ; nop       = 01 20 00 bf (word 0xBF002001) */
#define CRM_ARMGATE_ADDR 0xE0CA13E8u
#define CRM_ARMGATE_OLD 0xF629F68Fu
#define CRM_ARMGATE_NEW 0xBF002001u

/* Pool remap patch (analysis sec. 49): EDW CRM Bayer alloc calls
 * IBusMem_Alloc(id=12, 6 x 0x16D4DE0 = 137 MiB); MRRSC AllocRecWork hardcodes
 * sub-pool 2 (= IBusMem id 12, mgr+0x158) size 0, while sub-pool 0 (id 10,
 * mgr+0x150) has 155.17 MiB.  get_pool(id) is a TBB table at 0xE076EA76;
 * remap id 12 -> slot of id 10 (table byte 0x2f -> 0x29) so both alloc and
 * free wrappers (0xE0771168 / 0xE07711F6, both use get_pool) use Pool 10.
 *   0xE076EA80 (entries id10..13): 29 2c 2f 4e -> 29 2c 29 4e
 *   word 0x4E2F2C29 -> 0x4E292C29 */
#define CRM_POOL_ADDR 0xE076EA80u
#define CRM_POOL_OLD 0x4E2F2C29u
#define CRM_POOL_NEW 0x4E292C29u
/* Second word of the same TBB table (ids 18..21): Pool 20 (id 20, slot +0x178)
 * is NEVER created by AllocRecWork (mgr+0x178 == NULL) -> get_pool(20) == NULL.
 * ENCDRWRAP_StartupEncoder calls IBusMem_Alloc(id=20, 0x285780 / 0x7080, align
 * 16) at 0xE05AF49C / 0xE05AF4CC -> wrapper asserts at
 * MovieDS::MovRecResource.c:3342 (CRASH95 e0771199).  Remap id 20 -> slot of id
 * 11 (Pool 11 = 482.38 MiB): bytes ids 18..21: 38 3b 3e 41 -> 38 3b 2c 41 (word
 * 0x413E3B38 -> 0x412C3B38) Same 64KB ROM page 0xE0760000 as CRM_POOL_ADDR ->
 * one remap for both. */
#define CRM_POOL2_ADDR 0xE076EA88u
#define CRM_POOL2_OLD 0x413E3B38u
#define CRM_POOL2_NEW 0x412C3B38u
/* CRM LvEncodeController + Sensor DMA Bayer path (applied at boot when
 * crm.rawpath=1):
 * - 0xE0A9D714: orr.w r2,r2,#2 -> orr.w r2,r2,#1 (sets rawflag bit0=CRM instead
 * of bit1=MP4)
 * - 0xE0A9D9B8: bpl.n 0xE0A9DA6A -> b.n 0xE0A9DA6A (blocks MP4 0xE07BB066 from
 * touching CRM ctx)
 * - 0xE0CA4078: cbz r0,0xE0CA40D8 -> nop (opens sensor DMA Bayer gate 1:
 * 0xE0731028)
 * - 0xE0CA4084: cbz r0,0xE0CA40D8 -> nop (opens sensor DMA Bayer gate 2:
 * 0xE073103E) */
#define CRM_RP_FLAG_ADDR 0xE0A9D714u
#define CRM_RP_FLAG_OLD 0x0202F042u
#define CRM_RP_FLAG_NEW 0x0201F042u
#define CRM_RP_MP4_ADDR 0xE0A9D9B8u
#define CRM_RP_MP4_OLD 0x4689D557u
#define CRM_RP_MP4_NEW 0x4689E057u
#define CRM_RP_DMA1_ADDR 0xE0CA4078u
#define CRM_RP_DMA1_OLD 0x2001B370u
#define CRM_RP_DMA1_NEW 0x2001BF00u
#define CRM_RP_DMA2_ADDR 0xE0CA4084u
#define CRM_RP_DMA2_OLD 0xF6D0B340u
#define CRM_RP_DMA2_NEW 0xF6D0BF00u
/* Test #57a: EncDrvWrapper.c:865 / :886 NULL guard. When ImgDevelop reaches
 * 0xE05CFCCE/0xE05CFD18 with r0==NULL (no kind==1/MP4 context in CRM mode),
 * the stock code DebugAsserts. Replace the bne+bl with bne+pop {r4,r5,r6,pc}
 * (r0 stays 0). Non-NULL path is unchanged (bne skips the pop). */
#define CRM_RP_NULL1_ADDR 0xE05CFCD4u
#define CRM_RP_NULL1_OLD 0xF29CD107u /* bne 0xE05CFCE6 ; bl 0xE086C6BC */
#define CRM_RP_NULL1_NEW 0xBD70D107u /* bne 0xE05CFCE6 ; pop {r4,r5,r6,pc} */
#define CRM_RP_NULL2_ADDR 0xE05CFD24u
#define CRM_RP_NULL2_OLD 0xFCCAF29Cu /* bl 0xE086C6BC */
#define CRM_RP_NULL2_NEW 0xFCCABD70u /* pop {r4,r5,r6,pc} */
/* Test #57b: conditional isRawMovie override at 0xE0731028.
 * Stock function (10 bytes): ldr r0,[r0]; cmp r0,#1; beq +2; movs r0,#0; bx lr
 * Patch first 8 bytes to: ldr.w pc,[pc,#0] ; &crm_israw_tramp.
 * Trampoline forwards original r0 + original LR to crm_israw_hook_c, which
 * returns 1 only for call sites 0xE0CA1F32 (Bayer DMA gate) and 0xE0CA413A
 * (StartRawEncode dispatch) while REC CRM (st8==0 && st18!=0 && rf&1). */
#define CRM_ISRAW_ADDR 0xE0731028u
#define CRM_ISRAW_W0_OLD 0x28016800u /* ldr r0,[r0] ; cmp r0,#1 */
#define CRM_ISRAW_W0_NEW 0xF000F8DFu /* ldr.w pc,[pc,#0] */
#define CRM_ISRAW_W1_ADDR 0xE073102Cu
#define CRM_ISRAW_W1_OLD 0x2000D000u /* beq +2 ; movs r0,#0 */
/* Consumer-path read-only call-counter probes (sr / se / cv).
 * All three hook points are 4-byte aligned with 8-byte replaced prologues. */
#define CRM_PRB_SR_ADDR                                                        \
  0xE0A9E70Cu /* StartRawEncode: ldr r1,[r4]; ldrb.w r0,[r1,#0x6c]; lsls       \
                 r0,r0,#0x1f */
#define CRM_PRB_SR_W0_OLD 0xF8916821u
#define CRM_PRB_SR_W1_OLD 0x07C0006Cu
#define CRM_PRB_SR_W0_NEW 0xF000F8DFu /* ldr.w pc,[pc,#0] */
#define CRM_PRB_SR_W1_ADDR 0xE0A9E710u
#define CRM_PRB_SE_ADDR                                                        \
  0xE07BAF68u /* mvrSendRawEncode: push.w {r0..r8,lr}; mov r4,r0; movs r5,#0   \
               */
#define CRM_PRB_SE_W0_OLD 0x41FFE92Du
#define CRM_PRB_SE_W1_OLD 0x25004604u
#define CRM_PRB_SE_W0_NEW 0xF000F8DFu
#define CRM_PRB_SE_W1_ADDR 0xE07BAF6Cu
#define CRM_PRB_CV_ADDR                                                        \
  0xE053DE9Cu /* mvrCreateCvram: push.w {r4..fp,lr}; mov.w r8,#0 */
#define CRM_PRB_CV_W0_OLD 0x4FF0E92Du
#define CRM_PRB_CV_W1_OLD 0x0800F04Fu
#define CRM_PRB_CV_W0_NEW 0xF000F8DFu
#define CRM_PRB_CV_W1_ADDR 0xE053DEA0u
#define CRM_PRB_YN_ADDR                                                        \
  0xE07BB078u /* mvrSendEncode: mov r6,r0; ldr r7,[pc,#400]; ldrd              \
                 r0,r1,[r4,#8] */
#define CRM_PRB_YN_W1_ADDR 0xE07BB07Cu
#define CRM_PRB_YN_W0_OLD 0x4F644606u
#define CRM_PRB_YN_W1_OLD 0x0102E9D4u
#define CRM_PRB_YN_W0_NEW 0xF000F8DFu
/* Test #57c: MemIfSelfRefresh.c:25 assert branch at 0xE09238F4 (true entry
 * 0xE09238E8): e09238f4: tst r2,r1        (0x420A) e09238f6: beq 0xE092390A
 * (0xD008) Change the conditional branch to unconditional b.n 0xE092390A
 * (0xE008) so the missing-mask-bit assert is bypassed and the function returns.
 */
#define CRM_SR_ADDR 0xE09238F4u
#define CRM_SR_OLD 0xD008420Au
#define CRM_SR_NEW 0xE008420Au
/* Test #57e: TRUE MemIfSelfRefresh entry 0xE09238E8 (4-byte aligned; 153
 * callers). Stock: 0xE09238E8: 08 49 10 b5  ldr r1,[pc,#0x20] ; push {r4,lr}
 *   0xE09238EC: 09 68 01 22  ldr r1,[r1]       ; movs r2,#1
 *   0xE092390C: 0xDFFC4FA8   (DRAM self-refresh status MMIO literal)
 * Patch W0 -> ldr.w pc,[pc,#0] and W1 -> &crm_sr_tramp; trampoline passes r0 to
 * crm_sr_probe_c, which only READS 0xDFFC4FA8 (never writes), records, returns
 * (r0-1) -> assert bypassed safely. */
#define CRM_SR_PROBE_ADDR 0xE09238E8u
#define CRM_SR_PROBE_W0_OLD 0xB5104908u
#define CRM_SR_PROBE_W1_ADDR 0xE09238ECu
#define CRM_SR_PROBE_W1_OLD 0x22016809u
#define CRM_SR_MASK_ADDR 0xDFFC4FA8u
/* Master RAW_MOVIE_MODE (PROP 0x0A) hook at 0xE08519EE (page 0xE0850000):
 * ALL 11 PROP 0x0A consumers across the entire 32 MB ROM (0xE01279E2,
 * 0xE01439B0, 0xE0143CA2, 0xE01496CC, 0xE01536E0 Prima:EncodeMovie,
 * 0xE017EBD4, 0xE0773E1E [all 6 ImgSche callers incl. job+0x314],
 * 0xE07DA280, 0xE0A13478, 0xE0BFC90A, 0xE0BFCE0C Prima/SensorDriver) read
 * *(uint32_t *)0xE08519EE(0x0A, key).
 * Stock bytes at 0xE08519EC..19F7:
 *   0xE08519EC: f0 8f 10 b5 (0xB5108FF0)  ldrh r0,[r6,#0x3e] ; push {r4,lr}
 *   0xE08519F0: ff f7 5d ff (0xFF5DF7FF)  bl #0xe08518ae
 *   0xE08519F4: 00 28 00 d0 (0xD0002800)  cmp r0,#0 ; beq #0xe08519fa
 * Patched trampoline:
 *   0xE08519EC: f0 8f 00 bf (0xBF008FF0)  ldrh r0,[r6,#0x3e] ; nop
 *   0xE08519F0: df f8 00 f0 (0xF000F8DF)  ldr.w pc, [pc, #0]
 *   0xE08519F4: (uint32_t)&crm_prop0a_hook (interworking branch to ARM hook) */
#define CRM_RP_P0A_W0_ADDR 0xE08519ECu
#define CRM_RP_P0A_W0_OLD 0xB5108FF0u
#define CRM_RP_P0A_W0_NEW 0xBF008FF0u
#define CRM_RP_P0A_W1_ADDR 0xE08519F0u
#define CRM_RP_P0A_W1_OLD 0xFF5DF7FFu
#define CRM_RP_P0A_W1_NEW 0xF000F8DFu
#define CRM_RP_P0A_W2_ADDR 0xE08519F4u
#define CRM_RP_P0A_W2_OLD 0xD0002800u
/* Front-end RAW-movie ISP unlock (Step 1 + Round-2 ROM audit, 2026-12-20):
 * 1) 0xE0BE2ED8 (page 0xE0BE0000, inside Engine::RawPro cfg builder
 *    0xE0BE2D3E): stock 0x2104D032 = `beq.n 0xe0be2f40 ; movs r1, #4` ->
 *    0x2104E032 (`b.n 0xe0be2f40 ; movs r1, #4`) so cfg+0x1C (md1) always
 *    loads [desc + 4] (3 on remapped desc[5]/desc[4], 4 on stock desc[0]/
 *    desc[8] -- Photo/FHD/untouched modes stay md1==4, and [job+0x1C0] stays
 *    0 so the 6 other [job+0x1C0] callers do not fire).
 * 2) 0xE0C09094 (page 0xE0C00000, inside Engine::RawPro 0xE0C09088):
 *    stock 0xF463D107 = `bne.n 0xe0c090a6 ; bl 0xe086c6bc` (assert line 2243
 *    when [0x181550+0x1C]==4) -> 0xBD70D107 = `bne.n 0xe0c090a6 ; pop
 * {r4,r5,r6,pc}` so modes still on desc[0]/desc[8] (md1==4, incl. stock
 * 4K/FHD/Photo) return cleanly while remapped desc[4]/desc[5] with raw job flag
 * (md1==3) run stock. 3) 0xE05B0C38 (page 0xE05B0000): hardcoded EDW Bayer slot
 * size literal loaded by 0xE05B0876 for Container==3 (CRM): stock 0x016D4DE0
 * (22.83 MiB) fits 4K Crop desc[5] (3760x2116@12b=11.38 MiB) but OVERFLOWS on
 * 6K FF desc[4] (6024x3388@12b=29.20 MiB) by +6.36 MiB/frame! For unlock modes
 * 2/3 (6K FF), patch to 0x01E00000 (30.00 MiB) AND force crm_pool_sel = 11
 * (Pool 11 = 482.38 MiB, since 6 x 30 MiB = 180 MiB > P10). 4) 0xE224315C (page
 * 0xE2240000): Engine::PprchMvRawPro Case-0 mode table (stride 12 B: u32
 * r4=desc_idx, u32 r5, u32 r7=dma_ch_table_idx).
 *    - Crop (15 modes: 17..19, 34..39, 44..49): desc[8] (rp[1]=4) -> desc[5]
 *      (3760x2116, rp[1]=3 ON) + r7[1] ([55,3,1,...]), matching stock mode 15.
 *    - FF   (12 modes: 0..2, 4..6, 25..30): desc[0] (rp[1]=4) -> desc[4]
 *      (6024x3388, rp[1]=3 ON) + r7[1] ([55,3,1,...]), matching stock mode
 * 3/13. */
#define CRM_RPU_MD1_ADDR 0xE0BE2ED8u
#define CRM_RPU_MD1_OLD 0x2104D032u
#define CRM_RPU_MD1_NEW 0x2104E032u
#define CRM_RPU_GRD_ADDR 0xE0C09094u
#define CRM_RPU_GRD_OLD 0xF463D107u
#define CRM_RPU_GRD_NEW 0xBD70D107u
#define CRM_RPU_KICK1_ADDR 0xE0C07E80u
#define CRM_RPU_KICK1_OLD                                                      \
  0x68E0D01Du /* beq.n 0xe0c07ebe ; ldr r0, [r4, #12]                          \
               */
#define CRM_RPU_KICK1_NEW                                                      \
  0x68E0E01Du /* b.n   0xe0c07ebe (skip ch1 VD-kick on LV Frame 0) */
#define CRM_RPU_D8MD1_ADDR                                                     \
  0xE22444B0u /* desc[8] + 0x04: 4 -> 3 (15 4K Crop modes only) */
#define CRM_RPU_D8MD1_OLD 4u
#define CRM_RPU_D8MD1_NEW 3u
#define CRM_RPU_R7CH2_ADDR                                                     \
  0xE22439ECu /* r7[0][2]: Bayer ch2 3 -> 2 (DMA ch=2) */
#define CRM_RPU_R7CH2_OLD 3u
#define CRM_RPU_R7CH2_NEW 2u
#define CRM_RPU_R71CH1_ADDR                                                    \
  0xE2243A08u /* r7[1][1]: Main LV ch1 3 -> 2 (Bayer stays ch=1 w/ bit21) */
#define CRM_RPU_R71CH1_OLD 3u
#define CRM_RPU_R71CH1_NEW 2u
#define CRM_RPU_BSEL_ADDR                                                      \
  0xE0840548u /* Engine::BoomerSelector.c:358 cmp r0,r4; beq -> b (overwrite   \
                 idle MUX_ch3=0x2D) */
#define CRM_RPU_BSEL_OLD 0xD00742A0u /* cmp r0, r4 ; beq.n 0xe084055c */
#define CRM_RPU_BSEL_NEW 0xE00742A0u /* cmp r0, r4 ; b.n   0xe084055c */
#define CRM_RPU_SLOT_ADDR 0xE05B0C38u
#define CRM_RPU_SLOT_OLD 0x016D4DE0u /* 23,940,576 B = 22.83 MiB (stock) */
#define CRM_RPU_SLOT_FF                                                        \
  0x01E00000u /* 31,457,280 B = 30.00 MiB (> 6024x3388@12b) */
#define CRM_RPU_FF_MIN_SZ 30613968u /* 6024 * 3388 * 12 / 8 = 29.20 MiB */
#define CRM_RPU_TBL_BASE 0xE224315Cu
#define CRM_RAWPRO_RAM 0x181550u
#define CRM_POOL11_WORD 0x4E2C2C29u
struct crm_rpu_mode {
  uint8_t mode, old_r4, new_r4, old_r7, new_r7;
};
static const struct crm_rpu_mode crm_rpu_crop_modes[15] = {
    {17, 8, 5, 0, 1}, {18, 8, 5, 0, 1}, {19, 8, 5, 0, 1}, {34, 8, 5, 0, 1},
    {35, 8, 5, 0, 1}, {36, 8, 5, 0, 1}, {37, 8, 5, 0, 1}, {38, 8, 5, 0, 1},
    {39, 8, 5, 0, 1}, {44, 8, 5, 0, 1}, {45, 8, 5, 0, 1}, {46, 8, 5, 0, 1},
    {47, 8, 5, 0, 1}, {48, 8, 5, 0, 1}, {49, 8, 5, 0, 1},
};
static const struct crm_rpu_mode crm_rpu_ff_modes[12] = {
    {0, 0, 4, 0, 1},  {1, 0, 4, 0, 1},  {2, 0, 4, 0, 1},  {4, 0, 4, 0, 1},
    {5, 0, 4, 0, 1},  {6, 0, 4, 0, 1},  {25, 0, 4, 0, 1}, {26, 0, 4, 0, 1},
    {27, 0, 4, 0, 1}, {28, 0, 4, 0, 1}, {29, 0, 4, 0, 1}, {30, 0, 4, 0, 1},
};
/* RawPro unlock bitmask stored in crm_rawpro_patched: */
#define CRM_RPU_PAT_CODE 0x1u
#define CRM_RPU_PAT_CROP 0x2u
#define CRM_RPU_PAT_FF 0x4u
#define CRM_RPU_PAT_SLOT 0x8u
#define CRM_RPU_PAT_R7 0x10u
#define CRM_RPU_PAT_MD1GRD 0x20u
#define CRM_RPU_PAT_D8MD1 0x40u
#define CRM_RPU_PAT_R7CH2 0x80u
#define CRM_RPU_PAT_R71CH1 0x100u
#define CRM_RPU_PAT_BSEL 0x200u
/* Test #9 isolation: skip ALGSMGR_PrepareEncode (bl 0xE0A2D946 at 0xE05B0BB0)
 * -> movs r0,#0; nop (0xBF002000). Separates AlgsMgr CRX HW freeze vs Pool
 * 10/11 RAM overwrite. */
#define CRM_ALGS_ADDR 0xE05B0BB0u
#define CRM_ALGS_OLD 0xF6C9F07Cu
#define CRM_ALGS_NEW 0xBF002000u
/* Test #10: cap Pool 20 alloc loop at 0xE05AF500 from 150 (382 MiB) -> 4 (10.4
 * MiB): uxtb r4,r4 (0xB2E4) + cmp r4,#150 (0x2C96) -> cmp r4,#4 (0x2C04). */
#define CRM_P20CAP_ADDR 0xE05AF500u
#define CRM_P20CAP_OLD 0x2C96B2E4u
#define CRM_P20CAP_NEW 0x2C04B2E4u
/* Previously shrunk CRXW's two 16 MiB Pool 22 buffers (0xE0694F60, 0xE0695434)
 * to 4 MiB when Pool 22 was still stock 30.15 MiB; Test #39 proved that
 * starving 0xE0695434 to 4 MiB overflows CRXLibCompose's bump allocator and
 * triggers Container::CRXLibCompose.c:74. With Pool 22 enlarged to 160 MiB
 * (154.4 MiB used < 160 MiB), both sites stay at stock 16 MiB (0x7180F04F). */
#define CRM_CRXW1_ADDR 0xE0694F60u
#define CRM_CRXW2_ADDR 0xE0695434u
#define CRM_CRXW_STOCK 0x7180F04Fu
/* Route CRXW FBMargin buffer (0xE069533C: movs r0,#22 -> #21) from Pool 22
 * (only 11.65 MiB left) to Pool 21 (Alloc Writer Store, 26.0 MiB empty CpuMem).
 * NOTE: routing 0xE0694EB8 (3x write-buffer loop, big sizes) to Pool 21 made
 * the camera freeze right after ACTIVITY (run28) -> reverted. */
#define CRM_CRXW3_ADDR 0xE069533Cu
#define CRM_CRXW3_OLD 0xF0DB2016u
#define CRM_CRXW3_NEW 0xF0DB2015u
/* Enlarge Pool 22 ("Alloc Writer", CA 0x5de3ac00) CPool descriptor size in the
 * MVR resource table: 30.15 MiB stock -> 160 MiB (0x0A000000).
 * run34: rem=28331K can=32768K pool=pool22 (1st 32MiB chunk failed).
 * run35: 1st 32MiB OK (used 51692K/63640K), 2nd 32MiB failed with 11947K free
 *        -> CRXW allocates multiple 32 MiB buffers from Pool 22.
 * Next table region starts at 0x685af400: 0x5de3ac00+0x0a000000=0x67e3ac00 <
 * 0x685af400 -> safe. */
#define CRM_P22SZ_ADDR 0xE0F3EC28u
#define CRM_P22SZ_OLD 0x01E26000u
#define CRM_P22SZ_NEW 0x0A000000u

/* MovCrxWriter hardcodes MovieKind=2 (MP4) when calling
 * FCS_CreateFileParamInstance (vtable[0]), causing File::FcsCraw.c:219
 * ("Illegal MovieKind") in FCS_GetCMTADataSize (requires Kind=3 for CRM). Patch
 * both call sites to movs r0, #3:
 * - 0xE06986A8 (CRXW_Create): 2002 4790 -> 2003 4790 (word 0x47902002 ->
 * 0x47902003)
 * - 0xE0692A0C (next/split):  4401 2002 -> 4401 2003 (word 0x20024401 ->
 * 0x20034401) With Kind=3, CRXW_Create's 240x timed-meta loop
 * (0xE06986CA..0xE0698704) grows by +19.5 MiB (8.1 -> 27.6 MiB). Keep
 * timed-meta on CpuMem Pool 22 (Pool 11 is IBus-only
 * -> MovRecResource.c:3326 "Not Assignd Memory" in run41), and instead offload
 * two smaller CpuMem buffers (16 MiB + 2x3 MiB = 22 MiB) to stock 26 MiB CpuMem
 * Pool 21 (do NOT enlarge Pool 21 past 0x01A00000: Pool 10 Bayer starts right
 * at 0x5393EC00):
 * - 0xE0694F74 (16 MiB CRXW1):         movs r0,#0x16 -> #0x15 (0xF0DC2016 ->
 * 0xF0DC2015)
 * - 0xE06953AC (2x3 MiB UuidUdtaMeta): movs r0,#0x16 -> #0x15 (0xF8CD2016 ->
 * 0xF8CD2015) Result: Pool 21 ~22.0 / 26.0 MiB, Pool 22 ~148.9 / 160.0 MiB.
 * Same page 0xE0690000. */
#define CRM_CRXW_KIND1_ADDR 0xE06986A8u
#define CRM_CRXW_KIND1_OLD 0x47902002u
#define CRM_CRXW_KIND1_NEW 0x47902003u
#define CRM_CRXW_KIND2_ADDR 0xE0692A0Cu
#define CRM_CRXW_KIND2_OLD 0x20024401u
#define CRM_CRXW_KIND2_NEW 0x20034401u
#define CRM_CRXW_P21A_ADDR 0xE0694F74u
#define CRM_CRXW_P21A_OLD 0xF0DC2016u
#define CRM_CRXW_P21A_NEW 0xF0DC2015u
#define CRM_CRXW_P21B_ADDR 0xE06953ACu
#define CRM_CRXW_P21B_OLD 0xF8CD2016u
#define CRM_CRXW_P21B_NEW 0xF8CD2015u

/* EvDispatch log-level patch (analysis sec. 55): crash SensorDriverState.c:2841
 * goes through 0xE0C686A0's failure path, which logs
 *   "EvDispatch State=%d Event=%d"  (0xE0C68AAC) at level r1=6 (c=140, l=6).
 * c=140 only records l<=3 in the dump ring (VDInterrupt l=3 appears).  Change
 * the level to 3 so the State/Event values land in CRDM*.LOG on the next crash:
 *   0xE0C686C0: mov r3,r0 ; movs r1,#6   = 03 46 06 21 (word 0x21064603)
 *   ->          mov r3,r0 ; movs r1,#3   = 03 46 03 21 (word 0x21034603) */
#define CRM_EVLOG_ADDR 0xE0C686C0u
#define CRM_EVLOG_OLD 0x21064603u
#define CRM_EVLOG_NEW 0x21034603u

#define CRM_LOG "ML/LOGS/CRM.LOG"
#define CRM_RUN_MARKER "ML/SETTINGS/CRM.RUN"

/* MVR manager: *(0x82FC); two contexts at manager+0x28 and manager+0x2C. */
#define CRM_MGR_PTR_ADDR 0x000082FCu
#define CRM_MGR_ROW_OFF 0x374u
#define CRM_MGR_IDX_OFF 0x338u
#define CRM_MGR_TABLE_OFF 0x780u

/* --- configs ---------------------------------------------------------------
 */
/* Master enable for property writes; read-only probe always works. */
static CONFIG_INT("crm.enable", crm_enable, 0);
/* Container byte (+0x0A). 3 = CRM (0xE07BA52E forces BitDepth 12 when 3). */
static CONFIG_INT("crm.container", crm_container, 3);
/* BitDepth byte (+0x0E). 12 for CRM. */
static CONFIG_INT("crm.bpp", crm_bpp, 12);
/* rawmovie table index (+0x2C): 0..7; -1 = keep current value.
 * mapper 0xE07B767A: idx4 -> block0 (the only populated block in QEMU). */
static CONFIG_INT("crm.rawidx", crm_rawidx, 4);
/* Rawmovie table entry builder: output W/H.  Block0 gets total W+32/H+16,
 * crop 16/8 -> W+15/H+7, tails +C0/+C4 = W/4, H/4 (8K default: 8192x4320 ->
 * 8224,4336,16,8,8207,4327 + 2048,1080).  Default: 4K UHD 3840x2160. */
static CONFIG_INT("crm.outw", crm_outw, 3840);
static CONFIG_INT("crm.outh", crm_outh, 2160);
/* Which rawmovie index to select after installing block0 (idx4 -> block0). */
static CONFIG_INT("crm.tableidx", crm_tableidx, 4);
/* Rawmovie entry w6/w7 -> CRM param +0x58/+0x5C (8K default 2048x1080 = out/4).
 * -1 = auto outW/4, outH/4; >=0 overrides (for buffer-size experiments). */
static CONFIG_INT("crm.tail6", crm_tail6, -1);
static CONFIG_INT("crm.tail7", crm_tail7, -1);
/* PROP_MECHALESS write value (-1 = don't touch); 0x80020061 -> mgr+0x658. */
static CONFIG_INT("crm.mechaless", crm_mechaless, -1);
/* Scripted autotest bitmask (only when CRM.RUN marker exists; QEMU/card):
 * 1 = rawmovie table, 2 = MOVIE_CONTROL_PARAM, 4 = mechaless + LvEncode
 * rawflag, 8 = force record row (kind=Container / bpp / idx) directly in RAM.
 */
static CONFIG_INT("crm.autotest", crm_autotest, 0);
/* Also force the MVR record row in RAM (manager+0x37A/0x37E/0x338) after
 * writing MOVIE_CONTROL_PARAM, in case MovieRecorder overwrites the property.
 */
static CONFIG_INT("crm.force_row", crm_force_row, 1);
/* 1 = FULL SETUP arms the LvEncode raw path: set [ctrl+0x18]=1 (like arm fn
 * 0xE0A9E032).  Raw workers are gated by rawflag bit0 && [ctrl+24]!=0; worker
 * 0xE0A9E7B4 runs when [ctrl+8]!=0, worker 0xE0A9E706 (which reaches
 * 0xE0A9D9D8 -> 0xE07BB066 -> SetCvram -> EDW Cvram plan) runs when
 * [ctrl+8]==0.  See analysis sec. 38/40. */
static CONFIG_INT("crm.arm", crm_arm, 0);
/* 1 = FULL SETUP also clears LvEncodeController st(+8) to 0 (in addition to the
 * arm/rawflag writes; only takes effect when crm.arm=1 or the watcher is used).
 * Raw workers both need rawflag bit0 && [ctrl+24]!=0: worker 0xE0A9E7B4 runs
 * when st(+8)!=0, worker 0xE0A9E706 (which reaches 0xE0A9D9D8 -> 0xE07BB066 ->
 * SetCvram) runs when st(+8)==0.  Experiment B: lv_stop=1 forces st(+8)=0. */
static CONFIG_INT("crm.lv_stop", crm_lv_stop, 0);
/* 1 = FULL SETUP applies the ImgSche arm-gate patch at 0xE0CA13E8 so the
 * natural arm (0xE0A9E032) is always taken regardless of state 0xE0773E04(1).
 */
static CONFIG_INT("crm.arm_gate_patch", crm_armgate_cfg, 0);
/* 1 = FULL SETUP applies the Pool remap patch (IBusMem id 12 -> id 10 / Pool
 * 10, 155.17 MiB).  This is the direct fix for "Not Assignd Memory" (analysis
 * sec. 49). */
static CONFIG_INT("crm.pool_patch", crm_pool_cfg, 1);
/* Target pool for the remap: 10 (default, 155.17 MiB) or 11 (482.38 MiB
 * fallback). TBB byte for id 12: 0x29 (id10 slot +0x150) or 0x2c (id11 slot
 * +0x154). */
static CONFIG_INT("crm.pool_sel", crm_pool_sel, 10);
/* 1 = also remap get_pool(20) -> Pool 11 (0xE076EA88).  Set 0 for the control
 * test: then ENCDRWRAP_StartupEncoder's id-20 alloc hits NULL again
 * (MovRecResource:3342) instead of progressing into the REC hang (sec. 61). */
static CONFIG_INT("crm.pool20", crm_pool20_cfg, 1);
/* 1 = also patch LvEncodeController (0xE0A9D714/0xE0A9D9B8) + Sensor DMA Bayer
 * gates (0xE0CA4078/0xE0CA4084) at boot so MP4 YUV never hits CRM ctx and
 * sensor DMA calls MVR_GetInputBufferCRM -> Pool 10.  Default 0 (breaks normal
 * MP4). */
static CONFIG_INT("crm.rawpath", crm_rawpath_cfg, 0);
/* Test #57b: opt-in conditional override of 0xE0731028 (isRawMovie predicate)
 * at the two CRM call sites (0xE0CA1F2E Bayer DMA gate, 0xE0CA4136
 * StartRawEncode dispatch), only while st8==0 && st18!=0 && rawflag bit0.
 * All other callers and LiveView idle keep stock behavior. Default 0. */
static CONFIG_INT("crm.bayer_dma", crm_bayer_dma_cfg, 0);
/* Test #57c: bypass MemIfSelfRefresh.c:25 assert at 0xE09238F6 (beq -> b.n).
 * Default 0; diagnostic opt-in only. */
static CONFIG_INT("crm.sr_bypass", crm_sr_bypass_cfg, 0);
/* Test #57e: SAFE read-only probe at TRUE MemIfSelfRefresh entry 0xE09238E8
 * (4-byte aligned; 153 callers). Reads hardware status 0xDFFC4FA8, records
 * r0/mask/bit/assert-condition, NEVER writes, returns (r0-1) to bypass assert.
 * Default 0. */
static CONFIG_INT("crm.sr_probe", crm_sr_probe_cfg, 0);
/* Bitmask of callers allowed to receive PROP 0x0A = 1 from crm_prop0a_hook_c
 * when crm_prop0a_enable=1:
 *   bit0(1)  = ImgSche [job+0x314]=1 (0xE0CA2156) + ML self-test
 *   bit1(2)  = ImgSche ArmLvEncode (0xE0CA13E8) + GetRawMovieBuffer
 * (0xE0CA4080) bit2(4)  = ImgSche SetS60_1 (0xE0CA3FDC) - OFF by default
 *   bit3(8)  = ImgSche LV mode flippers (0xE0C97636/0xE0C9D06E/0xE0C9xxxx) -
 * OFF bit4(16) = Sensor/Develop (0xE07D/A1/BF) bit5(32) = Prima/MovieCtrl
 * (0xE012..0xE017) bit6(64) = other Default 3 enables J314 +
 * Arm/GetRawMovieBuffer while avoiding premature SetS60_1 and LV mode flippers
 * that trigger SensorDriverState.c:2841. */
static CONFIG_INT("crm.p0a_mask", crm_p0a_mask, 6);
/* RAW resolution preset (Menu -> Movie -> CRM RAW (Native)):
 *   0 = 4K Crop 3728x2100 (exact desc[5] 3760x2116, Safe P10)
 *   1 = 4K UHD  3840x2160 (run52/53 baseline, Crop P10)
 *   2 = 6K FF   5992x3372 (exact desc[4] 6024x3388, P11+30M)
 *   3 = 6K FF   6000x3376 (P11+30M)
 *   4 = Custom  (crm.outw x crm.outh) */
static CONFIG_INT("crm.res_preset", crm_res_preset, 0);
struct crm_res_preset_info {
  const char *label;
  int outw, outh;
  int need_ff; /* 1 = requires rawpro_unlock 2 or 3 (Pool 11 + 30 MiB/slot) */
};
static const struct crm_res_preset_info crm_res_presets[5] = {
    {"4K Crop 3728x2100", 3728, 2100, 0},
    {"4K UHD 3840x2160", 3840, 2160, 0},
    {"6K FF 5992x3372", 5992, 3372, 1},
    {"6K FF 6000x3376", 6000, 3376, 1},
    {"Custom", 0, 0, 0},
};
static void crm_apply_res_preset(int idx) {
  if (idx >= 0 && idx <= 3) {
    crm_outw = crm_res_presets[idx].outw;
    crm_outh = crm_res_presets[idx].outh;
  }
}
/* 0 = OFF, 1 = 4K Crop Safe (Pool 10: G6C+GRD + 15 crop modes),
 * 2 = 6K FF Safe (Pool 11 + 30 MiB slot: G6C+GRD + SLOT + 12 ff modes),
 * 3 = Both 4K Crop + 6K FF (Pool 11 + 30 MiB slot: G6C+GRD + SLOT + 27 modes).
 */
static CONFIG_INT("crm.rawpro_unlock", crm_rawpro_unlock_cfg, 0);
/* 0 = full rawpro_unlock (md1b + grd + k1 + desc + r7),
 * 1 = Bisect A: desc + r7 only (keeps md1=4),
 * 2 = Bisect B: desc only (keeps r7[0] ch=111/1/3 and md1=4),
 * 3 = Clean Crop md1=3 on desc[8] + ch1=1 stock + ch2=3 (3 patches, no k1
 * skip), 4 = Same as 3, with Bayer ch2 routed to DMA ch=2 (4 patches). */
static CONFIG_INT("crm.rawpro_bisect", crm_rawpro_bisect_cfg, 0);
/* 1 = skip ALGSMGR_PrepareEncode at 0xE05B0BB0 (bl 0xE0A2D946 -> movs r0,#0;
 * nop). */
static CONFIG_INT("crm.skip_algs", crm_skip_algs_cfg, 0);
/* 1 = cap Pool 20 loop (0xE05AF500) 150 -> 4 buffers (10.4 MiB instead of 382
 * MiB). */
static CONFIG_INT("crm.small_p20", crm_small_p20_cfg, 0);
/* 1 = invoke Canon DebugAssert (0xE086C5FD) right when ML RECORDING=1 is seen
 * so Canon writes CRASH96.LOG + full 98KB CRDM96.LOG before the <400ms freeze.
 */
static CONFIG_INT("crm.crash_rec", crm_crash_rec_cfg, 0);
/* 1 = FULL SETUP starts the 'crm_hang' watchdog task: heartbeat to CRM.LOG
 * (~1 per 2 s; window 30 s, extended to 90 s while MVR activity lasts) with
 * row/rawflag/ctx/edw/ew + Pool 10/11 usage.  If activity persists >=8 s (hang)
 * it calls dmstop/dumpf/dmstart once to get the DM log of the hung REC.
 * Keep normal recordings >8 s with crm.hangwatch=0. */
static CONFIG_INT("crm.hangwatch", crm_hangwatch_cfg, 1);
CONFIG_INT("crm.run", crm_run, CRM_RUN_TRACE);
static CONFIG_INT("crm.quiet", crm_quiet_cfg,
                  0); /* 0=normal, 1=no FIO, 2=single CRMDM2 dump after assert /
                         Pool22>=45MiB / 5s */
/* 1 = FULL SETUP sets LvEncodeController rawflag bit0 (+0x6C |= 1).
 * Default 0: test #2 (2026-12-16) set rawflag -> [0x16038] (SensorDriverState
 * "started" flag) toggled 1->0 in the probe right after, then REC crashed with
 * no CRASH/CRDM written.  Hypothesis: rawflag bit0 triggers a raw-mode sensor
 * state transition; without a proper raw sensor start the encoder getter
 * asserts (SensorDriverState:2858).  Next test: pool-remap only, rawflag
 * untouched. */
static CONFIG_INT("crm.lvraw", crm_lvraw_cfg, 0);
/* 1 = FULL SETUP applies the EvDispatch log-level patch (0xE0C686C0 -> level
 * 3). DEFAULT 0: useless & risky (sec. 56): Canon CRDM prints %d literally (no
 * numbers), and remapping the SensorDriverState ROM page while LV runs invites
 * crash 2841.  Diagnostic only, explicit opt-in. */
static CONFIG_INT("crm.evlog", crm_evlog_cfg, 0);
/* MVR param block lives at RAM 0x15ACC (literal 0xE07B43A8 = 0x15ACC); field +0
 * selects Mop IDLEHandler behavior: 6 -> MopMechalessSeqStartPreRec
 * (0xE04544EE). crm.mvrparam0 = value to write; crm.force_mvrparam = also apply
 * in FULL SETUP. */
static CONFIG_INT("crm.mvrparam0", crm_mvrparam0, 6);
static CONFIG_INT("crm.force_mvrparam", crm_force_mvrparam, 0);
/* NOTE (analysis §28): Mop "mechaless" = RAW Burst Mode (stills, SW1/SW2
 * pre-shoot), NOT CRM movie.  These two patches are the RAW-Burst mechaless
 * switch (0xE07CFC0C -> 1: GuiParam 0x13F treated as enabled) and the direct
 * set_mvr0(6) fallback (0xE040B1A4).  They are NOT part of CRM FULL SETUP and
 * must not be used for CRM movie experiments; kept only as separate actions. */
static CONFIG_INT("crm.mech_patch", crm_mech_patch, 0);
static CONFIG_INT("crm.mvr0_patch", crm_mvr0_patch, 0);
/* Optional overrides, -1 = keep current value:
 *   +0x08 MovieSize (0=FHD, 5=4K UHD), +0x09 GopStructure, +0x0B Quality,
 *   +0x0C FrameField, +0x0D ChromaSample, +0x00 dwFrameRate, +0x04
 * dwFileFrameRate. */
static CONFIG_INT("crm.moviesize", crm_moviesize, -1);
static CONFIG_INT("crm.gop", crm_gop, -1);
static CONFIG_INT("crm.quality", crm_quality, -1);
static CONFIG_INT("crm.field", crm_field, -1);
static CONFIG_INT("crm.chroma", crm_chroma, -1);
static CONFIG_INT("crm.fps", crm_fps, -1);
static CONFIG_INT("crm.filefps", crm_filefps, -1);

static uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }

static int crm_patched;
static char crm_patch_note[96];
static char crm_armgate_note[96];
static int crm_armgate_patched;
static char crm_pool_note[192];
static int crm_pool_patched;
static char crm_rawpath_note[192];
static int crm_rawpath_patched;
static int crm_bayer_pool_id(void);
static uint32_t crm_gmt_6c(void);
static void crm_check_rawpro_safety(char *msg, int cap, int *stale_out,
                                    int *overflow_out);
static void crm_bp_snapshot(const char *why);

static char crm_rawpro_note[192] = "off";
static int crm_rawpro_patched;
static int crm_israw_patched;
static int crm_enc_probe_patched;
static char crm_enc_probe_note[96] = "off";
static volatile uint32_t crm_sr_enc_cnt, crm_se_enc_cnt, crm_cv_enc_cnt,
    crm_yuv_null_skip_cnt;
static volatile uint32_t crm_sr_last_f, crm_se_last_f;
static int crm_sr_patched;
static int crm_sr_probe_patched;
static volatile uint32_t crm_israw_hits, crm_israw_forced;
static volatile uint32_t crm_sr_hits;
static volatile uint32_t crm_sr_r0, crm_sr_mask, crm_sr_bit, crm_sr_assert;
static volatile uint32_t crm_prop0a_enable;
static const uint32_t crm_prop0a_one = 1u;
static volatile uint32_t crm_prop0a_hits;
static volatile uint32_t crm_p0a_ca21;
static volatile uint32_t crm_p0a_ca13;
static volatile uint32_t crm_p0a_ca3f;
static volatile uint32_t crm_p0a_c9;
static volatile uint32_t crm_p0a_sns;
static volatile uint32_t crm_p0a_pri;
static volatile uint32_t crm_p0a_oth;
static volatile uint32_t crm_p0a_last_lr;
static volatile uint32_t crm_p0a_last_img;

static uint32_t crm_in_rec_crm(void) {
  uint32_t ctrl = rd32(0x8E60u);
  uint32_t st8, st18, rf;
  if (!(ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0u))
    return 0u;
  st8 = rd32(ctrl + 0x08u);
  st18 = rd32(ctrl + 0x18u);
  rf = rd32(ctrl + 0x6Cu);
  return (st8 == 0u && st18 != 0u && (rf & 1u) != 0u) ? 1u : 0u;
}

static uint32_t __attribute__((used, noinline, target("arm")))
crm_prop0a_hook_c(uint32_t id, uint32_t key, uint32_t lr, uint32_t caller_sp) {
  if (id == 0x0Au && crm_prop0a_enable) {
    uint32_t lr_even = lr & ~1u;
    uint32_t hi = lr_even & 0xFFFF0000u;
    uint32_t bit;
    crm_p0a_last_lr = lr;
    if (lr_even == 0xE0773E22u) {
      uint32_t img_lr = 0u;
      if (caller_sp > 0x1000u && caller_sp < 0x40000000u &&
          (caller_sp & 3u) == 0u) {
        img_lr = rd32(caller_sp + 4u) & ~1u;
      }
      crm_p0a_last_img = img_lr;
      if (img_lr == 0xE0CA2156u || (img_lr != 0u && img_lr < 0xE0000000u)) {
        crm_p0a_ca21++;
        bit = 1u;
      } else if (img_lr == 0xE0CA13E8u || img_lr == 0xE0CA4080u) {
        crm_p0a_ca13++;
        bit = 2u;
      } else if (img_lr == 0xE0CA3FDCu) {
        crm_p0a_ca3f++;
        bit = 4u;
      } else if (img_lr == 0xE0C97636u || img_lr == 0xE0C9D06Eu ||
                 (img_lr & 0xFFFF0000u) == 0xE0C90000u) {
        crm_p0a_c9++;
        bit = 8u;
      } else {
        crm_p0a_oth++;
        bit = 64u;
      }
    } else if (lr < 0xE0000000u) {
      crm_p0a_ca21++;
      bit = 1u;
    } else if (hi == 0xE07D0000u || hi == 0xE0A10000u || hi == 0xE0BF0000u) {
      crm_p0a_sns++;
      bit = 16u;
    } else if (lr_even >= 0xE0120000u && lr_even < 0xE0180000u) {
      crm_p0a_pri++;
      bit = 32u;
    } else {
      crm_p0a_oth++;
      bit = 64u;
    }
    if ((((uint32_t)crm_p0a_mask & bit) != 0u) ||
        (bit == 1u && ((uint32_t)crm_p0a_mask & 128u) != 0u &&
         crm_in_rec_crm()) ||
        (bit == 16u && ((uint32_t)crm_p0a_mask & 256u) != 0u &&
         crm_in_rec_crm()) ||
        (bit == 32u && ((uint32_t)crm_p0a_mask & 512u) != 0u &&
         crm_in_rec_crm())) {
      crm_prop0a_hits++;
      return (uint32_t)(uintptr_t)&crm_prop0a_one;
    }
  }
  {
    typedef uint32_t (*fn_t)(uint32_t, uint32_t);
    uint32_t entry = ((fn_t)(0xE08518AEu | 1u))(id, key);
    return entry ? *(volatile uint32_t *)(uintptr_t)entry : 0u;
  }
}

static uint32_t __attribute__((naked, target("arm")))
crm_prop0a_tramp(uint32_t id, uint32_t key) {
  __asm__ volatile("mov r2, lr\n"
                   "mov r3, sp\n"
                   "b crm_prop0a_hook_c\n");
}
static char crm_algs_note[96];
static int crm_algs_patched;
static char crm_p20cap_note[192];
static int crm_p20cap_patched;
static char crm_evlog_note[96];
static int crm_evlog_patched;
static int crm_mvr0_patched;
static char crm_mvr0_note[96];

/* Safe read of GuiParam via thunk 0xE083862E: ldr r1,[0xE08388E4]; ldr r1,[r1];
 * bx r1 */
static int crm_gp(uint32_t id, int *out) {
  uint32_t pp = rd32(0xE08388E4u);
  uint32_t fn;
  if (pp <= 0x1000u || pp >= 0x2000000u || (pp & 3u))
    return -1;
  fn = rd32(pp);
  if (fn < 0xE0000000u)
    return -1;
  {
    uint32_t (*get)(uint32_t) = (uint32_t (*)(uint32_t))(uintptr_t)(fn | 1u);
    *out = (int)get(id);
  }
  return 0;
}

static void put32le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}
static uint32_t get32le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static char crm_buf[4096];
/* FULL SETUP log accumulation (sec. 56): write CRM.LOG once per FULL SETUP
 * instead of 5 file writes in a row while LiveView is running. */
static char crm_accum[8192];
static int crm_accum_on;
static int crm_accum_len;
static int
    crm_suppress_dump; /* FULL SETUP: one dump at the end, not per helper */

static void crm_append(char **pp, char *end, const char *fmt, ...) {
  va_list ap;
  int n;
  if (*pp >= end - 1)
    return;
  va_start(ap, fmt);
  n = vsnprintf(*pp, (size_t)(end - *pp), fmt, ap);
  va_end(ap);
  if (n > 0) {
    *pp += n;
    if (*pp > end - 1)
      *pp = end - 1;
  }
}

static void crm_log_line(const char *s) {
  int i, n;
  if (crm_accum_on) {
    n = (int)strlen(s);
    if (crm_accum_len + n > (int)sizeof(crm_accum) - 1)
      n = (int)sizeof(crm_accum) - 1 - crm_accum_len;
    if (n > 0) {
      memcpy(crm_accum + crm_accum_len, s, (size_t)n);
      crm_accum_len += n;
      crm_accum[crm_accum_len] = 0;
    }
    return;
  }
  /* Re-opening the card right after close can fail transiently in
   * MODULE_INIT (FIO_OpenFile fails, then CreateFile fails because the file
   * exists) - retry briefly instead of silently dropping the line. */
  for (i = 0; i < 20; i++) {
    FILE *f = FIO_CreateFileOrAppend(CRM_LOG);
    if (f) {
      FIO_WriteFile(f, s, (int)strlen(s));
      FIO_CloseFile(f);
      return;
    }
    msleep(50);
  }
}

/* Read a Canon property via its real getter (prop_get_value 0xE085B5FA). */
static int crm_prop_get(uint32_t prop, void *out, uint32_t maxlen,
                        uint32_t *len_out) {
  typedef int (*t)(uint32_t, void **, uint32_t *);
  void *ptr = 0;
  uint32_t len = 0;
  int rc;
  uint32_t n, i;
  const volatile uint8_t *p;

  if (len_out)
    *len_out = 0;
  rc = ((t)(0xE085B5FAu | 1u))(prop, &ptr, &len);
  if (len_out)
    *len_out = len;
  if (rc != 0 || !ptr || len == 0)
    return -1;
  p = (const volatile uint8_t *)((uint32_t)ptr & ~0x40000000u);
  n = len < maxlen ? len : maxlen;
  for (i = 0; i < n; i++)
    ((uint8_t *)out)[i] = p[i];
  return 0;
}

/* StateObject table readiness (analysis sec. 45): 0xE08518AE asserts when the
 * 16-byte table entry for an id is not initialised (entry[0]==0 or byte[8]==0).
 * Check entry 10 before calling the 0xE0773E04 state getters from the probe. */
static int crm_state10_ready(void) {
  uint32_t g = rd32(0xE0851A10u);
  uint32_t tbl, e;
  if (g <= 0x1000u || g >= 0x2000000u || (g & 3u))
    return 0;
  tbl = rd32(g + 4u);
  if (tbl <= 0x1000u || tbl >= 0x2000000u || (tbl & 3u))
    return 0;
  e = tbl + 10u * 16u;
  if (rd32(e) == 0)
    return 0;
  if (*(volatile uint8_t *)(uintptr_t)(e + 8u) == 0)
    return 0;
  return 1;
}

/* --- dump helpers ----------------------------------------------------------
 */
static const char *crm_container_name(int v) {
  switch (v) {
  case 0:
    return "MOV?";
  case 1:
    return "MP4";
  case 2:
    return "STREAMING?";
  case 3:
    return "CRM";
  case 4:
    return "MXF";
  case 5:
    return "WAVE";
  default:
    return "?";
  }
}

static void crm_dump_props(char **pp, char *end) {
  uint32_t len = 0;
  uint8_t b16[16];
  uint8_t b52[52];
  int i;

  memset(b16, 0, sizeof(b16));
  memset(b52, 0, sizeof(b52));

  crm_append(pp, end, "== properties ==\n");
  if (crm_prop_get(0x800000C7u /* PROP_MOVIE_MODE_DX */, b16, sizeof(b16),
                   &len) == 0 &&
      len >= 16) {
    uint32_t fr = (uint32_t)b16[0] | ((uint32_t)b16[1] << 8) |
                  ((uint32_t)b16[2] << 16) | ((uint32_t)b16[3] << 24);
    uint32_t ffr = (uint32_t)b16[4] | ((uint32_t)b16[5] << 8) |
                   ((uint32_t)b16[6] << 16) | ((uint32_t)b16[7] << 24);
    crm_append(pp, end,
               "PROP_MOVIE_MODE_DX (800000C7) len=%d: fps=%d filefps=%d"
               " MovieSize=%d Gop=%d Container=%d(%s) Quality=%d"
               " FrameField=%d Chroma=%d BitDepth=%d pad=%d\n",
               (unsigned)len, (unsigned)fr, (unsigned)ffr, (unsigned)b16[8],
               (unsigned)b16[9], (unsigned)b16[10], crm_container_name(b16[10]),
               (unsigned)b16[11], (unsigned)b16[12], (unsigned)b16[13],
               (unsigned)b16[14], (unsigned)b16[15]);
  } else {
    crm_append(pp, end, "PROP_MOVIE_MODE_DX (800000C7) unreadable (len=%d)\n",
               (unsigned)len);
  }

  if (crm_prop_get(0x800000CCu /* PROP_MOVIE_CONTROL_PARAM */, b52, sizeof(b52),
                   &len) == 0 &&
      len >= 52) {
    uint32_t fr = (uint32_t)b52[0] | ((uint32_t)b52[1] << 8) |
                  ((uint32_t)b52[2] << 16) | ((uint32_t)b52[3] << 24);
    uint32_t ffr = (uint32_t)b52[4] | ((uint32_t)b52[5] << 8) |
                   ((uint32_t)b52[6] << 16) | ((uint32_t)b52[7] << 24);
    uint32_t m28 = (uint32_t)b52[0x28] | ((uint32_t)b52[0x29] << 8) |
                   ((uint32_t)b52[0x2A] << 16) | ((uint32_t)b52[0x2B] << 24);
    crm_append(
        pp, end,
        "PROP_MOVIE_CONTROL_PARAM (800000CC) len=%d: fps=%d filefps=%d"
        " MovieSize=%d Gop=%d Container=%d(%s) Quality=%d"
        " FrameField=%d Chroma=%d BitDepth=%d pad=%d"
        " m28=%d rawidx(+2C)=%d m2d=%d m2e=%d m30=%d m31=%d m32=%d m33=%d\n",
        (unsigned)len, (unsigned)fr, (unsigned)ffr, (unsigned)b52[0x08],
        (unsigned)b52[0x09], (unsigned)b52[0x0A], crm_container_name(b52[0x0A]),
        (unsigned)b52[0x0B], (unsigned)b52[0x0C], (unsigned)b52[0x0D],
        (unsigned)b52[0x0E], (unsigned)b52[0x0F], (unsigned)m28,
        (unsigned)b52[0x2C], (unsigned)b52[0x2D], (unsigned)b52[0x2E],
        (unsigned)b52[0x30], (unsigned)b52[0x31], (unsigned)b52[0x32],
        (unsigned)b52[0x33]);
    crm_append(pp, end, "  raw52:");
    for (i = 0; i < 52; i++) {
      if ((i & 15) == 0)
        crm_append(pp, end, "\n   +%02X:", (unsigned)((i >> 4) << 4) + 0);
      crm_append(pp, end, " %02X", (unsigned)b52[i]);
    }
    crm_append(pp, end, "\n");
  } else {
    crm_append(
        pp, end,
        "PROP_MOVIE_CONTROL_PARAM (800000CC) unreadable (len=%d, expect 52)\n",
        (unsigned)len);
  }
}

/* MVR-internal change-ack ids (mvrChangeAckCBR): 0x17 = rawmovie table
 * (0xD0 -> manager+0x780), 0x12 = mechaless define (0xD0 -> +0x65C),
 * 0x80020061 = PROP_MECHALESS (-> +0x658).  Also LvEncodeController ptr at
 * *(0x8E60), raw flag byte at [ctrl+0x6C] bit0. */
static void crm_dump_extra(char **pp, char *end) {
  uint32_t len = 0;
  uint8_t t[208];
  uint32_t v = 0;
  uint32_t ctrl;
  int i;

  crm_append(pp, end, "== extra MVR props ==\n");
  memset(t, 0, sizeof(t));
  if (crm_prop_get(0x17u, t, sizeof(t), &len) == 0 && len >= 32) {
    crm_append(pp, end,
               "prop 0x17 rawmovie define: len=%d blk0=%d %d %d %d %d %d "
               "tailC0=%d %d tailC8=%d %d\n",
               (int)len, (int)get32le(t + 0), (int)get32le(t + 4),
               (int)get32le(t + 8), (int)get32le(t + 12), (int)get32le(t + 16),
               (int)get32le(t + 20), (int)get32le(t + 0xc0),
               (int)get32le(t + 0xc4), (int)get32le(t + 0xc8),
               (int)get32le(t + 0xcc));
  } else {
    crm_append(pp, end, "prop 0x17 rawmovie define: unreadable (len=%d)\n",
               (int)len);
  }
  len = 0;
  memset(t, 0, sizeof(t));
  if (crm_prop_get(0x12u, t, sizeof(t), &len) == 0 && len >= 16) {
    crm_append(pp, end,
               "prop 0x12 mechaless define: len=%d first=%d %d %d %d\n",
               (int)len, (int)get32le(t + 0), (int)get32le(t + 4),
               (int)get32le(t + 8), (int)get32le(t + 12));
  } else {
    crm_append(pp, end, "prop 0x12 mechaless define: unreadable (len=%d)\n",
               (int)len);
  }
  len = 0;
  if (crm_prop_get(0x80020061u, (uint8_t *)&v, 4, &len) == 0 && len >= 4) {
    crm_append(pp, end, "PROP_MECHALESS (80020061): len=%d value=%d\n",
               (int)len, (int)v);
  } else {
    crm_append(pp, end, "PROP_MECHALESS (80020061): unreadable (len=%d)\n",
               (int)len);
  }
  {
    int g13f = 0, g0 = 0, g12f = 0, g116 = 0, gdb = 0;
    if (crm_gp(0x13Fu, &g13f) == 0 && crm_gp(0u, &g0) == 0 &&
        crm_gp(0x12Fu, &g12f) == 0 && crm_gp(0x116u, &g116) == 0 &&
        crm_gp(0xDBu, &gdb) == 0) {
      crm_append(pp, end,
                 "GuiParam: 13F(mechaless)=%d 0=%d 12F=%d 116=%d DB=%d  "
                 "word@E07CFC0C=0x%08X%s  word@E040B1A4=0x%08X%s\n",
                 g13f, g0, g12f, g116, gdb, (unsigned)rd32(CRM_MECH_ADDR),
                 crm_patched ? " [patch on]" : "",
                 (unsigned)rd32(CRM_MVR0_ADDR),
                 crm_mvr0_patched ? " [mvr0 patch on]" : "");
      if (crm_patch_note[0])
        crm_append(pp, end, "mech patch: %s\n", crm_patch_note);
      if (crm_mvr0_note[0])
        crm_append(pp, end, "mvr0 patch: %s\n", crm_mvr0_note);
      crm_append(pp, end, "arm-gate word@E0CA13E8=0x%08X%s\n",
                 (unsigned)rd32(CRM_ARMGATE_ADDR),
                 crm_armgate_patched ? " [patch on]" : "");
      if (crm_armgate_note[0])
        crm_append(pp, end, "arm-gate patch: %s\n", crm_armgate_note);
      crm_append(pp, end,
                 "pool-remap word@E076EA80=0x%08X%s, word@E076EA88=0x%08X%s\n",
                 (unsigned)rd32(CRM_POOL_ADDR),
                 crm_pool_patched ? " [patch on]" : "",
                 (unsigned)rd32(CRM_POOL2_ADDR),
                 crm_pool_patched ? " [patch on]" : "");
      if (crm_pool_note[0])
        crm_append(pp, end, "pool-remap patch: %s\n", crm_pool_note);
      crm_append(
          pp, end,
          "rawpath words: D714=%08X D9B8=%08X 4078=%08X 4084=%08X 19EC=%08X "
          "19F0=%08X 19F4=%08X p0a_en=%d m=%d "
          "hits=%d(j21=%d arm=%d s60=%d c9=%d sns=%d pri=%d oth=%d) "
          "lr=%08X ilr=%08X%s\n",
          (unsigned)rd32(CRM_RP_FLAG_ADDR), (unsigned)rd32(CRM_RP_MP4_ADDR),
          (unsigned)rd32(CRM_RP_DMA1_ADDR), (unsigned)rd32(CRM_RP_DMA2_ADDR),
          (unsigned)rd32(CRM_RP_P0A_W0_ADDR),
          (unsigned)rd32(CRM_RP_P0A_W1_ADDR),
          (unsigned)rd32(CRM_RP_P0A_W2_ADDR), (int)crm_prop0a_enable,
          (int)crm_p0a_mask, (int)crm_prop0a_hits, (int)crm_p0a_ca21,
          (int)crm_p0a_ca13, (int)crm_p0a_ca3f, (int)crm_p0a_c9,
          (int)crm_p0a_sns, (int)crm_p0a_pri, (int)crm_p0a_oth,
          (unsigned)crm_p0a_last_lr, (unsigned)crm_p0a_last_img,
          crm_rawpath_patched ? " [patch on]" : "");
      if (crm_rawpath_note[0])
        crm_append(pp, end, "rawpath patch: %s\n", crm_rawpath_note);
      {
        char smsg[96];
        int stale = 0, ovf = 0;
        crm_check_rawpro_safety(smsg, (int)sizeof(smsg), &stale, &ovf);
        crm_append(
            pp, end,
            "res_preset=%d (%dx%d) slot=%08X(%dK) bpool=%d "
            "rawpro_unlock=%d (%s) md1b=%08X grd=%08X k1=%08X "
            "m17=%d/%d m34=%d/%d m0=%d/%d m25=%d/%d "
            "RP m=%d/%d ch=%d/%d/%d md=%d/%d 6c=%d safety=%s\n",
            crm_res_preset, crm_outw, crm_outh,
            (unsigned)rd32(CRM_RPU_SLOT_ADDR),
            (int)(rd32(CRM_RPU_SLOT_ADDR) >> 10), crm_bayer_pool_id(),
            crm_rawpro_unlock_cfg, crm_rawpro_note,
            (unsigned)rd32(CRM_RPU_MD1_ADDR), (unsigned)rd32(CRM_RPU_GRD_ADDR),
            (unsigned)rd32(CRM_RPU_KICK1_ADDR),
            (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u),
            (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u + 8u),
            (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u),
            (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u + 8u),
            (int)rd32(CRM_RPU_TBL_BASE), (int)rd32(CRM_RPU_TBL_BASE + 8u),
            (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u),
            (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u + 8u), (int)rd32(0xF544u),
            (int)rd32(0xF548u), (int)rd32(CRM_RAWPRO_RAM + 0x04u),
            (int)rd32(CRM_RAWPRO_RAM + 0x08u),
            (int)rd32(CRM_RAWPRO_RAM + 0x0Cu),
            (int)rd32(CRM_RAWPRO_RAM + 0x18u),
            (int)rd32(CRM_RAWPRO_RAM + 0x1Cu), (int)crm_gmt_6c(), smsg);
      }
      crm_append(pp, end, "enc-probe: %s (sr=%d se=%d cv=%d yn=%d)\n",
                 crm_enc_probe_note, (int)crm_sr_enc_cnt, (int)crm_se_enc_cnt,
                 (int)crm_cv_enc_cnt, (int)crm_yuv_null_skip_cnt);
      crm_append(pp, end, "skip-algs word@E05B0BB0=0x%08X%s\n",
                 (unsigned)rd32(CRM_ALGS_ADDR),
                 crm_algs_patched ? " [patch on]" : "");
      if (crm_algs_note[0])
        crm_append(pp, end, "skip-algs patch: %s\n", crm_algs_note);
      crm_append(pp, end, "small-p20 word@E05AF500=0x%08X%s\n",
                 (unsigned)rd32(CRM_P20CAP_ADDR),
                 crm_p20cap_patched ? " [patch on]" : "");
      if (crm_p20cap_note[0])
        crm_append(pp, end, "small-p20 patch: %s\n", crm_p20cap_note);
      crm_append(pp, end, "evlog word@E0C686C0=0x%08X%s\n",
                 (unsigned)rd32(CRM_EVLOG_ADDR),
                 crm_evlog_patched ? " [patch on]" : "");
      if (crm_evlog_note[0])
        crm_append(pp, end, "evlog patch: %s\n", crm_evlog_note);
    } else {
      crm_append(pp, end, "GuiParam getter not ready; word@E07CFC0C=0x%08X\n",
                 (unsigned)rd32(CRM_MECH_ADDR));
    }
  }
  ctrl = rd32(0x8E60u);
  if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0) {
    crm_append(
        pp, end,
        "LvEncodeController *(0x8E60)=0x%08X rawflag(+6C)=0x%02X"
        " st(+8)=%d st(+18)=%d st(+1C)=%d st(+24)=%d st(+28)=%d glob8E7C=%d\n",
        (unsigned)ctrl, (unsigned)*(volatile uint8_t *)(uintptr_t)(ctrl + 0x6c),
        (int)rd32(ctrl + 0x8), (int)rd32(ctrl + 0x18), (int)rd32(ctrl + 0x1c),
        (int)rd32(ctrl + 0x24), (int)rd32(ctrl + 0x28), (int)rd32(0x8E7Cu));
  } else {
    crm_append(pp, end, "LvEncodeController *(0x8E60)=0x%08X (not ready)\n",
               (unsigned)ctrl);
  }
  /* Prima::SensorDriverState (analysis sec. 51): the state struct itself is at
   * RAM 0x16030 (literal 0xE0C68AA8 = 0x16030).  Assert at 0xE0C68966 checks
   * [0x16030+8] != 0 and [+12] != 0; init fn 0xE0C6899C sets [0x16038]=1
   * (0xE0C689D8).  Dump the fields before REC to compare with a repeated crash.
   */
  crm_append(pp, end,
             "  sensorstate@16030: %08X %08X %08X %08X %08X %08X %08X %08X\n",
             (unsigned)rd32(0x16030u), (unsigned)rd32(0x16034u),
             (unsigned)rd32(0x16038u), (unsigned)rd32(0x1603cu),
             (unsigned)rd32(0x16040u), (unsigned)rd32(0x16044u),
             (unsigned)rd32(0x16048u), (unsigned)rd32(0x1604cu));
  { /* state object pointer at [0x16030]; dump its vtable area (sec. 54) */
    uint32_t so = rd32(0x16030u);
    if (so > 0x1000u && so < 0x2000000u && (so & 3u) == 0)
      crm_append(pp, end,
                 "  stateobj@%08X: %08X %08X %08X %08X %08X %08X %08X %08X | "
                 "%08X %08X %08X %08X\n",
                 (unsigned)so, (unsigned)rd32(so), (unsigned)rd32(so + 4),
                 (unsigned)rd32(so + 8), (unsigned)rd32(so + 12),
                 (unsigned)rd32(so + 16), (unsigned)rd32(so + 20),
                 (unsigned)rd32(so + 24), (unsigned)rd32(so + 28),
                 (unsigned)rd32(so + 32), (unsigned)rd32(so + 36),
                 (unsigned)rd32(so + 40), (unsigned)rd32(so + 44));
    else
      crm_append(pp, end, "  stateobj: [0x16030]=0x%08X unusable\n",
                 (unsigned)so);
  }
  /* ImgSche raw-arm gate (analysis sec. 44): 0xE0CA13E2 calls 0xE0773E04(1)
   * and arms only when it returns 1 (0xE073103E(x) is just "x==1").  Dump the
   * state values in Movie mode so the next camera test shows whether the raw
   * state is what blocks the natural arm. */
  if (is_movie_mode() && crm_state10_ready()) {
    typedef uint32_t (*get1_t)(uint32_t);
    uint32_t sv0 = ((get1_t)(0xE0773E04u | 1u))(0u);
    uint32_t sv1 = ((get1_t)(0xE0773E04u | 1u))(1u);
    uint32_t p0 = ((get1_t)(0xE0773866u | 1u))(0u);
    uint32_t p1 = ((get1_t)(0xE0773866u | 1u))(1u);
    crm_append(pp, end,
               "  state: 0xE0773E04(0)=0x%X (1)=0x%X  armgate 0xE073103E(1)=%d"
               "  stateobj p0=0x%X p1=0x%X\n",
               (unsigned)sv0, (unsigned)sv1,
               (int)((get1_t)(0xE073103Eu | 1u))(sv1), (unsigned)p0,
               (unsigned)p1);
    if (p0 > 0x1000u && p0 < 0x2000000u && (p0 & 3u) == 0)
      crm_append(pp, end,
                 "    p0[0..7]: %08X %08X %08X %08X %08X %08X %08X %08X\n",
                 (unsigned)rd32(p0), (unsigned)rd32(p0 + 4),
                 (unsigned)rd32(p0 + 8), (unsigned)rd32(p0 + 12),
                 (unsigned)rd32(p0 + 16), (unsigned)rd32(p0 + 20),
                 (unsigned)rd32(p0 + 24), (unsigned)rd32(p0 + 28));
    if (p1 > 0x1000u && p1 < 0x2000000u && (p1 & 3u) == 0)
      crm_append(pp, end,
                 "    p1[0..7]: %08X %08X %08X %08X %08X %08X %08X %08X\n",
                 (unsigned)rd32(p1), (unsigned)rd32(p1 + 4),
                 (unsigned)rd32(p1 + 8), (unsigned)rd32(p1 + 12),
                 (unsigned)rd32(p1 + 16), (unsigned)rd32(p1 + 20),
                 (unsigned)rd32(p1 + 24), (unsigned)rd32(p1 + 28));
  } else if (is_movie_mode()) {
    crm_append(pp, end,
               "  state: StateObject table entry 10 not ready (skipped)\n");
  }
  (void)i;
}

static void crm_dump_mvr(char **pp, char *end) {
  uint32_t m = rd32(CRM_MGR_PTR_ADDR);
  int i, j;

  crm_append(pp, end, "== mvr ==\n");
  if (m <= 0x1000u || m >= 0x2000000u || (m & 3u)) {
    crm_append(pp, end, "  manager *(0x82FC)=0x%08X unusable\n", (unsigned)m);
    return;
  }
  crm_append(pp, end,
             "  manager=0x%08X row+374: u32=%08X bytes+378: %02X %02X %02X "
             "%02X | %02X %02X %02X %02X"
             " => kind(+37A)=%02X(%s) bpp(+37E)=%02X\n",
             (unsigned)m, (unsigned)rd32(m + 0x374),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x378),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x379),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37A),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37B),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37C),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37D),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37E),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37F),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37A),
             crm_container_name(*(volatile uint8_t *)(uintptr_t)(m + 0x37A)),
             (unsigned)*(volatile uint8_t *)(uintptr_t)(m + 0x37E));
  crm_append(pp, end, "  mvrparam@15ACC: +0=%d +4=%d +8=%d +C=%d +10=%d\n",
             (int)rd32(0x15ACCu), (int)rd32(0x15AD0u), (int)rd32(0x15AD4u),
             (int)rd32(0x15AD8u), (int)rd32(0x15ADCu));
  crm_append(
      pp, end,
      "  movctl copy mgr+39C: b0A(Container)=%d b0E(BitDepth)=%d b2C(rawidx)=%d"
      " b08=%d b09=%d b0B=%d fps=%d filefps=%d | m560=%d mechdef+65C=%d %d %d "
      "%d\n",
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x0a),
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x0e),
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x2c),
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x08),
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x09),
      (int)*(volatile uint8_t *)(uintptr_t)(m + 0x39c + 0x0b),
      (int)(rd32(m + 0x39c) & 0xffff), (int)(rd32(m + 0x39c + 4) & 0xffff),
      (int)rd32(m + 0x560), (int)rd32(m + 0x65c), (int)rd32(m + 0x660),
      (int)rd32(m + 0x664), (int)rd32(m + 0x668));
  crm_append(pp, end,
             "  idx(+338)=0x%X m4FC(+4FC)=0x%X m658(+658)=%d ctx0(+28)=0x%X "
             "ctx1(+2C)=0x%X\n",
             (unsigned)rd32(m + CRM_MGR_IDX_OFF), (unsigned)rd32(m + 0x4fc),
             (int)rd32(m + 0x658), (unsigned)rd32(m + 0x28),
             (unsigned)rd32(m + 0x2c));

  for (i = 0; i < 2; i++) {
    uint32_t c = rd32(m + 0x28 + (uint32_t)i * 4);
    if (c <= 0x1000u || c >= 0x2000000u || (c & 3u))
      continue;
    crm_append(
        pp, end,
        "  ctx[%d]=0x%08X: kind(+2A8)=0x%X bpp(+2AC)=0x%X codec(+23CC)=0x%X"
        " +25C=0x%X +264=0x%X +274=0x%X +2A0=0x%X +678=0x%X\n",
        i, (unsigned)c, (unsigned)rd32(c + 0x2a8), (unsigned)rd32(c + 0x2ac),
        (unsigned)rd32(c + 0x23cc), (unsigned)rd32(c + 0x25c),
        (unsigned)rd32(c + 0x264), (unsigned)rd32(c + 0x274),
        (unsigned)rd32(c + 0x2a0), (unsigned)rd32(c + 0x678));
    crm_append(pp, end,
               "    cvram/edw: edw(+267C)=0x%X +2704=0x%X +2708=0x%X "
               "+2458=0x%X +244C=0x%X"
               " +2450=0x%X +2454=0x%X\n",
               (unsigned)rd32(c + 0x267c), (unsigned)rd32(c + 0x2704),
               (unsigned)rd32(c + 0x2708), (unsigned)rd32(c + 0x2458),
               (unsigned)rd32(c + 0x244c), (unsigned)rd32(c + 0x2450),
               (unsigned)rd32(c + 0x2454));
    crm_append(pp, end,
               "    CRM block +2650: %08X %08X %08X %08X %08X %08X %08X %08X\n",
               (unsigned)rd32(c + 0x2650), (unsigned)rd32(c + 0x2654),
               (unsigned)rd32(c + 0x2658), (unsigned)rd32(c + 0x265c),
               (unsigned)rd32(c + 0x2660), (unsigned)rd32(c + 0x2664),
               (unsigned)rd32(c + 0x2668), (unsigned)rd32(c + 0x266c));
  }

  crm_append(
      pp, end,
      "  rawmovie table manager+780 (8 blocks x 6 words, tails +C0/+C8):\n");
  for (i = 0; i < 8; i++) {
    crm_append(pp, end, "   blk%d:", i);
    for (j = 0; j < 6; j++)
      crm_append(pp, end, " %d",
                 (unsigned)rd32(m + CRM_MGR_TABLE_OFF + (uint32_t)i * 0x18 +
                                (uint32_t)j * 4));
    crm_append(pp, end, "\n");
    if (*pp >= end - 32)
      break;
  }
  crm_append(pp, end, "   tails: +C0=%d +C4=%d +C8=%d +CC=%d\n",
             (unsigned)rd32(m + CRM_MGR_TABLE_OFF + 0xc0),
             (unsigned)rd32(m + CRM_MGR_TABLE_OFF + 0xc4),
             (unsigned)rd32(m + CRM_MGR_TABLE_OFF + 0xc8),
             (unsigned)rd32(m + CRM_MGR_TABLE_OFF + 0xcc));
}

static void crm_dump_status(void) {
  char *p = crm_buf;
  if (crm_suppress_dump)
    return;
  char *end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end,
             "CRM probe v2: enable=%d autotest=%d container=%d bpp=%d "
             "rawidx=%d moviesize=%d gop=%d quality=%d"
             " field=%d chroma=%d fps=%d filefps=%d mode(movie=%d lv=%d "
             "rec=%d) propwrite=%d\n",
             crm_enable, crm_autotest, crm_container, crm_bpp, crm_rawidx,
             crm_moviesize, crm_gop, crm_quality, crm_field, crm_chroma,
             crm_fps, crm_filefps, is_movie_mode(), lv, RECORDING,
             prop_write_available());
  crm_dump_props(&p, end);
  crm_dump_extra(&p, end);
  crm_dump_mvr(&p, end);
  crm_log_line(crm_buf);
}

/* --- write PROP_MOVIE_CONTROL_PARAM ----------------------------------------
 */
/* Pace multi-page ROM patches one 64 KB page per cli() window so boot-time
 * patching never starves 50 fps Photo LV's 20 ms INT-10h deadline
 * (Prima::SensorDriverState.c:2858). Adjacent same-page words stay atomic. */
static int crm_apply_patches_paced(struct patch *ps, uint32_t count) {
  uint32_t i = 0;
  int rc = mmu_reserve_pages_for_patches(ps, count);
  if (rc != 0)
    return rc;
  while (i < count) {
    uint32_t j = i + 1;
    uint32_t pg = ((uint32_t)(uintptr_t)ps[i].addr) & 0xFFFF0000u;
    while (j < count &&
           ((((uint32_t)(uintptr_t)ps[j].addr) & 0xFFFF0000u) == pg)) {
      j++;
    }
    rc = apply_patches(&ps[i], j - i);
    if (rc != 0)
      return rc;
    i = j;
    if (i < count)
      msleep(40);
  }
  return 0;
}

/* Apply / revert the mechaless switch patch (stock-checked, RAM/MMU only). */
static int crm_apply_mech_patch(void) {
  struct patch p;
  int rc;
  uint32_t cur = rd32(CRM_MECH_ADDR);
  if (crm_patched) {
    snprintf(crm_patch_note, sizeof(crm_patch_note), "already patched");
    return 0;
  }
  if (cur != CRM_MECH_OLD) {
    snprintf(crm_patch_note, sizeof(crm_patch_note),
             "stock mismatch: word=0x%08X expected 0x%08X", (unsigned)cur,
             (unsigned)CRM_MECH_OLD);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_MECH_ADDR;
  p.old_value = CRM_MECH_OLD;
  p.new_value = CRM_MECH_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: mechaless switch E07CFC0C -> return 1";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_patch_note, sizeof(crm_patch_note), "apply_patches rc=%d", rc);
    return rc;
  }
  crm_patched = 1;
  snprintf(crm_patch_note, sizeof(crm_patch_note),
           "applied: 0x%08X -> 0x%08X (readback 0x%08X)",
           (unsigned)CRM_MECH_OLD, (unsigned)CRM_MECH_NEW,
           (unsigned)rd32(CRM_MECH_ADDR));
  return 0;
}

static int crm_revert_mech_patch(void) {
  uint32_t cur;
  if (!crm_patched) {
    snprintf(crm_patch_note, sizeof(crm_patch_note), "not patched");
    return 0;
  }
  unpatch_memory(CRM_MECH_ADDR);
  crm_patched = 0;
  cur = rd32(CRM_MECH_ADDR);
  {
    size_t l = strlen(crm_patch_note);
    snprintf(crm_patch_note + l, sizeof(crm_patch_note) - l,
             "; reverted: word=0x%08X%s", (unsigned)cur,
             cur == CRM_MECH_OLD ? " (stock OK)" : " (MISMATCH!)");
  }
  return cur == CRM_MECH_OLD ? 0 : -1;
}

static int crm_apply_evlog_patch(void) {
  struct patch p;
  int rc;
  uint32_t cur = rd32(CRM_EVLOG_ADDR);
  if (crm_evlog_patched) {
    snprintf(crm_evlog_note, sizeof(crm_evlog_note), "already patched");
    return 0;
  }
  if (cur != CRM_EVLOG_OLD) {
    snprintf(crm_evlog_note, sizeof(crm_evlog_note),
             "stock mismatch: word=0x%08X expected 0x%08X", (unsigned)cur,
             (unsigned)CRM_EVLOG_OLD);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_EVLOG_ADDR;
  p.old_value = CRM_EVLOG_OLD;
  p.new_value = CRM_EVLOG_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: EvDispatch log level 6 -> 3 (0xE0C686C0)";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_evlog_note, sizeof(crm_evlog_note), "apply_patches rc=%d", rc);
    return rc;
  }
  crm_evlog_patched = 1;
  snprintf(crm_evlog_note, sizeof(crm_evlog_note),
           "applied: 0x%08X -> 0x%08X (readback 0x%08X)",
           (unsigned)CRM_EVLOG_OLD, (unsigned)CRM_EVLOG_NEW,
           (unsigned)rd32(CRM_EVLOG_ADDR));
  return 0;
}

static int crm_revert_evlog_patch(void) {
  uint32_t cur;
  if (!crm_evlog_patched) {
    snprintf(crm_evlog_note, sizeof(crm_evlog_note), "not patched");
    return 0;
  }
  unpatch_memory(CRM_EVLOG_ADDR);
  crm_evlog_patched = 0;
  cur = rd32(CRM_EVLOG_ADDR);
  {
    size_t l = strlen(crm_evlog_note);
    snprintf(crm_evlog_note + l, sizeof(crm_evlog_note) - l,
             "; reverted: word=0x%08X%s", (unsigned)cur,
             cur == CRM_EVLOG_OLD ? " (stock OK)" : " (MISMATCH!)");
  }
  return cur == CRM_EVLOG_OLD ? 0 : -1;
}

static int crm_apply_pool_patch(void) {
  struct patch ps[2];
  int rc, np = 1;
  uint32_t nw = (crm_pool_sel == 11) ? 0x4E2C2C29u : CRM_POOL_NEW;
  uint32_t cur = rd32(CRM_POOL_ADDR);
  uint32_t cur2 = rd32(CRM_POOL2_ADDR);

  if (crm_pool_patched) {
    if (crm_pool_note[0] == 0)
      snprintf(crm_pool_note, sizeof(crm_pool_note), "already patched");
    return 0;
  }
  if (cur != CRM_POOL_OLD) {
    snprintf(crm_pool_note, sizeof(crm_pool_note),
             "stock mismatch @E076EA80: word=0x%08X expected 0x%08X",
             (unsigned)cur, (unsigned)CRM_POOL_OLD);
    return -1;
  }
  if (crm_pool20_cfg && cur2 != CRM_POOL2_OLD) {
    snprintf(crm_pool_note, sizeof(crm_pool_note),
             "stock mismatch @E076EA88: word=0x%08X expected 0x%08X",
             (unsigned)cur2, (unsigned)CRM_POOL2_OLD);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_POOL_ADDR;
  ps[0].old_value = CRM_POOL_OLD;
  ps[0].new_value = nw;
  ps[0].size = 4;
  ps[0].is_instruction = 0;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = (crm_pool_sel == 11)
                          ? "crm: get_pool(12) -> id 11 slot (Pool 11, 482MB)"
                          : "crm: get_pool(12) -> id 10 slot (Pool 10, 155MB)";
  if (crm_pool20_cfg) {
    ps[1].addr = (uint8_t *)(uintptr_t)CRM_POOL2_ADDR;
    ps[1].old_value = CRM_POOL2_OLD;
    ps[1].new_value = CRM_POOL2_NEW;
    ps[1].size = 4;
    ps[1].is_instruction = 0;
    ps[1].keep_rom_memtype = 1;
    ps[1].description = "crm: get_pool(20) -> id 11 slot (Pool 11, 482MB)";
    np = 2;
  }
  mmu_reserve_pages_for_patches(ps, (uint32_t)np);
  rc = apply_patches(ps, (uint32_t)np);
  if (rc != 0) {
    snprintf(crm_pool_note, sizeof(crm_pool_note), "apply_patches rc=%d", rc);
    return rc;
  }
  crm_pool_patched = 1;
  if (crm_pool20_cfg)
    snprintf(crm_pool_note, sizeof(crm_pool_note),
             "applied: 0x%08X -> 0x%08X (readback 0x%08X), 0x%08X -> 0x%08X "
             "(readback 0x%08X)",
             (unsigned)CRM_POOL_OLD, (unsigned)nw,
             (unsigned)rd32(CRM_POOL_ADDR), (unsigned)CRM_POOL2_OLD,
             (unsigned)CRM_POOL2_NEW, (unsigned)rd32(CRM_POOL2_ADDR));
  else
    snprintf(crm_pool_note, sizeof(crm_pool_note),
             "applied: 0x%08X -> 0x%08X (readback 0x%08X), pool20: OFF",
             (unsigned)CRM_POOL_OLD, (unsigned)nw,
             (unsigned)rd32(CRM_POOL_ADDR));
  return 0;
}

static int crm_revert_pool_patch(void) {
  uint32_t cur, cur2;
  if (!crm_pool_patched) {
    snprintf(crm_pool_note, sizeof(crm_pool_note), "not patched");
    return 0;
  }
  unpatch_memory(CRM_POOL_ADDR);
  if (rd32(CRM_POOL2_ADDR) != CRM_POOL2_OLD)
    unpatch_memory(CRM_POOL2_ADDR);
  crm_pool_patched = 0;
  cur = rd32(CRM_POOL_ADDR);
  cur2 = rd32(CRM_POOL2_ADDR);
  {
    size_t l = strlen(crm_pool_note);
    snprintf(crm_pool_note + l, sizeof(crm_pool_note) - l,
             "; reverted: words=0x%08X/0x%08X%s", (unsigned)cur, (unsigned)cur2,
             (cur == CRM_POOL_OLD && cur2 == CRM_POOL2_OLD) ? " (stock OK)"
                                                            : " (MISMATCH!)");
  }
  return (cur == CRM_POOL_OLD && cur2 == CRM_POOL2_OLD) ? 0 : -1;
}

static int crm_apply_rawpath_patch(void) {
  struct patch ps[9];
  int rc;
  uint32_t w0 = rd32(CRM_RP_FLAG_ADDR), w1 = rd32(CRM_RP_MP4_ADDR);
  uint32_t w2 = rd32(CRM_RP_DMA1_ADDR), w3 = rd32(CRM_RP_DMA2_ADDR);
  uint32_t w4 = rd32(CRM_RP_P0A_W0_ADDR), w5 = rd32(CRM_RP_P0A_W1_ADDR);
  uint32_t w6 = rd32(CRM_RP_P0A_W2_ADDR);
  uint32_t w7 = rd32(CRM_RP_NULL1_ADDR), w8 = rd32(CRM_RP_NULL2_ADDR);
  if (crm_rawpath_patched)
    return 0;
  if (w0 != CRM_RP_FLAG_OLD || w1 != CRM_RP_MP4_OLD || w2 != CRM_RP_DMA1_OLD ||
      w3 != CRM_RP_DMA2_OLD || w4 != CRM_RP_P0A_W0_OLD ||
      w5 != CRM_RP_P0A_W1_OLD || w6 != CRM_RP_P0A_W2_OLD ||
      w7 != CRM_RP_NULL1_OLD || w8 != CRM_RP_NULL2_OLD) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note),
             "stock mismatch: %08X %08X %08X %08X %08X %08X %08X %08X %08X",
             (unsigned)w0, (unsigned)w1, (unsigned)w2, (unsigned)w3,
             (unsigned)w4, (unsigned)w5, (unsigned)w6, (unsigned)w7,
             (unsigned)w8);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_RP_FLAG_ADDR;
  ps[0].old_value = CRM_RP_FLAG_OLD;
  ps[0].new_value = CRM_RP_FLAG_NEW;
  ps[0].size = 4;
  ps[0].is_instruction = 1;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = "crm: rawflag bit0 instead of bit1";
  ps[1].addr = (uint8_t *)(uintptr_t)CRM_RP_MP4_ADDR;
  ps[1].old_value = CRM_RP_MP4_OLD;
  ps[1].new_value = CRM_RP_MP4_NEW;
  ps[1].size = 4;
  ps[1].is_instruction = 1;
  ps[1].keep_rom_memtype = 1;
  ps[1].description = "crm: skip MP4 0xE07BB066 in LvEncodeController";
  ps[2].addr = (uint8_t *)(uintptr_t)CRM_RP_DMA1_ADDR;
  ps[2].old_value = CRM_RP_DMA1_OLD;
  ps[2].new_value = CRM_RP_DMA1_NEW;
  ps[2].size = 4;
  ps[2].is_instruction = 1;
  ps[2].keep_rom_memtype = 1;
  ps[2].description = "crm: open sensor DMA Bayer gate 1";
  ps[3].addr = (uint8_t *)(uintptr_t)CRM_RP_DMA2_ADDR;
  ps[3].old_value = CRM_RP_DMA2_OLD;
  ps[3].new_value = CRM_RP_DMA2_NEW;
  ps[3].size = 4;
  ps[3].is_instruction = 1;
  ps[3].keep_rom_memtype = 1;
  ps[3].description = "crm: open sensor DMA Bayer gate 2";
  ps[4].addr = (uint8_t *)(uintptr_t)CRM_RP_P0A_W0_ADDR;
  ps[4].old_value = CRM_RP_P0A_W0_OLD;
  ps[4].new_value = CRM_RP_P0A_W0_NEW;
  ps[4].size = 4;
  ps[4].is_instruction = 1;
  ps[4].keep_rom_memtype = 1;
  ps[4].description = "crm: master PROP 0x0A trampoline w0 nop (0xE08519EC)";
  ps[5].addr = (uint8_t *)(uintptr_t)CRM_RP_P0A_W1_ADDR;
  ps[5].old_value = CRM_RP_P0A_W1_OLD;
  ps[5].new_value = CRM_RP_P0A_W1_NEW;
  ps[5].size = 4;
  ps[5].is_instruction = 1;
  ps[5].keep_rom_memtype = 1;
  ps[5].description = "crm: master PROP 0x0A trampoline w1 ldr pc (0xE08519F0)";
  ps[6].addr = (uint8_t *)(uintptr_t)CRM_RP_P0A_W2_ADDR;
  ps[6].old_value = CRM_RP_P0A_W2_OLD;
  ps[6].new_value = (uint32_t)(uintptr_t)&crm_prop0a_tramp;
  ps[6].size = 4;
  ps[6].is_instruction = 0;
  ps[6].keep_rom_memtype = 1;
  ps[6].description =
      "crm: master PROP 0x0A hook target &crm_prop0a_tramp (0xE08519F4)";
  ps[7].addr = (uint8_t *)(uintptr_t)CRM_RP_NULL1_ADDR;
  ps[7].old_value = CRM_RP_NULL1_OLD;
  ps[7].new_value = CRM_RP_NULL1_NEW;
  ps[7].size = 4;
  ps[7].is_instruction = 1;
  ps[7].keep_rom_memtype = 1;
  ps[7].description = "crm: EncDrvWrapper NULL guard (line 865)";
  ps[8].addr = (uint8_t *)(uintptr_t)CRM_RP_NULL2_ADDR;
  ps[8].old_value = CRM_RP_NULL2_OLD;
  ps[8].new_value = CRM_RP_NULL2_NEW;
  ps[8].size = 4;
  ps[8].is_instruction = 1;
  ps[8].keep_rom_memtype = 1;
  ps[8].description = "crm: EncDrvWrapper NULL guard (line 886)";
  rc = crm_apply_patches_paced(ps, 9);
  if (rc != 0) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "apply_patches rc=%d",
             rc);
    return rc;
  }
  crm_rawpath_patched = 1;
  snprintf(
      crm_rawpath_note, sizeof(crm_rawpath_note),
      "applied: %08X %08X %08X %08X %08X %08X %08X %08X %08X",
      (unsigned)rd32(CRM_RP_FLAG_ADDR), (unsigned)rd32(CRM_RP_MP4_ADDR),
      (unsigned)rd32(CRM_RP_DMA1_ADDR), (unsigned)rd32(CRM_RP_DMA2_ADDR),
      (unsigned)rd32(CRM_RP_P0A_W0_ADDR), (unsigned)rd32(CRM_RP_P0A_W1_ADDR),
      (unsigned)rd32(CRM_RP_P0A_W2_ADDR), (unsigned)rd32(CRM_RP_NULL1_ADDR),
      (unsigned)rd32(CRM_RP_NULL2_ADDR));
  return 0;
}

static int crm_rawpro_is_ff_mode(uint32_t m) {
  return (m <= 6u || m == 13u || m == 14u || (m >= 25u && m <= 30u));
}
static int crm_rawpro_is_crop_mode(uint32_t m) {
  return ((m >= 15u && m <= 19u) || (m >= 34u && m <= 39u) ||
          (m >= 44u && m <= 49u));
}
static int crm_bayer_pool_id(void) {
  return (rd32(CRM_POOL_ADDR) == CRM_POOL11_WORD) ? 11 : 10;
}
static uint32_t crm_gmt_6c(void) {
  uint32_t g_base = rd32(0x12A68u + 0x14u);
  if (g_base > 0x1000u && g_base < 0x40000000u && (g_base & 3u) == 0u)
    return rd32(g_base + 2u * 0xB8u + 0x6Cu);
  return 0xEEu;
}
/* Runtime safety & readiness validator: detects stale Engine::RawPro config
 * (must toggle Crop or Photo<->Movie after boot) and blocks 6K FF DMA overflow
 * if slot < 30,613,968 B or Bayer pool != 11. */
static void crm_check_rawpro_safety(char *msg, int cap, int *stale_out,
                                    int *overflow_out) {
  uint32_t m = rd32(0xF544u);
  uint32_t ch2 = rd32(CRM_RAWPRO_RAM + 0x0Cu);
  uint32_t md1 = rd32(CRM_RAWPRO_RAM + 0x1Cu);
  uint32_t slot_sz = rd32(CRM_RPU_SLOT_ADDR);
  int bpool = crm_bayer_pool_id();
  int ff = crm_rawpro_is_ff_mode(m);
  int cr = crm_rawpro_is_crop_mode(m);
  int stale = 0, ovf = 0;
  if (md1 == 3u && ch2 == 1u && ff &&
      (slot_sz < CRM_RPU_FF_MIN_SZ || bpool != 11)) {
    ovf = 1;
    if (msg && cap > 0)
      snprintf(msg, (size_t)cap,
               "BLOCKED: 6K FF m=%d needs sl>=30M/P11 (got %dK/P%d)", (int)m,
               (int)(slot_sz >> 10), bpool);
  } else if (crm_rawpro_patched && md1 != 3u) {
    stale = 1;
    if (msg && cap > 0)
      snprintf(msg, (size_t)cap,
               "STALE(md1=%d m=%d: toggle Crop or Photo<->Movie)", (int)md1,
               (int)m);
  } else if (msg && cap > 0) {
    const char *kind = ff ? "FF" : (cr ? "CROP" : "OTHER");
    snprintf(msg, (size_t)cap, "OK(%s m=%d md1=%d ch2=%d sl=%dM P%d)", kind,
             (int)m, (int)md1, (int)ch2, (int)(slot_sz >> 20), bpool);
  }
  if (stale_out)
    *stale_out = stale;
  if (overflow_out)
    *overflow_out = ovf;
}

static int crm_apply_rawpro_unlock(int mode) {
  static struct patch ps[60];
  int np = 0;
  int i, rc;
  int do_crop = (mode == 1 || mode == 3);
  int do_ff = (mode == 2 || mode == 3);
  uint32_t mask = 0u;
  if (crm_rawpro_patched)
    return 0;
  if (mode < 1 || mode > 3)
    return -1;
  memset(ps, 0, sizeof(ps));
  if (crm_rawpro_bisect_cfg == 3 || crm_rawpro_bisect_cfg == 4 ||
      crm_rawpro_bisect_cfg == 6) {
    uint32_t w = rd32(CRM_RPU_MD1_ADDR);
    uint32_t g = rd32(CRM_RPU_GRD_ADDR);
    uint32_t d8 = rd32(CRM_RPU_D8MD1_ADDR);
    if (w != CRM_RPU_MD1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "md1b mismatch: %08X != %08X", (unsigned)w,
               (unsigned)CRM_RPU_MD1_OLD);
      return -1;
    }
    if (g != CRM_RPU_GRD_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "grd mismatch: %08X != %08X", (unsigned)g,
               (unsigned)CRM_RPU_GRD_OLD);
      return -1;
    }
    if (d8 != CRM_RPU_D8MD1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "d8md1 mismatch: %d != %d", (int)d8, (int)CRM_RPU_D8MD1_OLD);
      return -1;
    }
    if (crm_rawpro_bisect_cfg == 4) {
      uint32_t c2 = rd32(CRM_RPU_R7CH2_ADDR);
      if (c2 != CRM_RPU_R7CH2_OLD) {
        snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
                 "r7ch2 mismatch: %d != %d", (int)c2, (int)CRM_RPU_R7CH2_OLD);
        return -1;
      }
    }
    if (crm_rawpro_bisect_cfg == 6) {
      uint32_t bs = rd32(CRM_RPU_BSEL_ADDR);
      if (bs != CRM_RPU_BSEL_OLD) {
        snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
                 "bsel mismatch: %08X != %08X", (unsigned)bs,
                 (unsigned)CRM_RPU_BSEL_OLD);
        return -1;
      }
    }
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_MD1_ADDR;
    ps[np].old_value = CRM_RPU_MD1_OLD;
    ps[np].new_value = CRM_RPU_MD1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: Engine::RawPro load md1=[desc+4] (beq->b)";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_GRD_ADDR;
    ps[np].old_value = CRM_RPU_GRD_OLD;
    ps[np].new_value = CRM_RPU_GRD_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: guard Engine::RawPro:2243 for md1==4";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_D8MD1_ADDR;
    ps[np].old_value = CRM_RPU_D8MD1_OLD;
    ps[np].new_value = CRM_RPU_D8MD1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 0;
    ps[np].keep_rom_memtype = 1;
    ps[np].description =
        "crm: desc[8]+4 md1 4->3 (15 4K Crop modes, ch1=1 stock)";
    np++;
    mask = CRM_RPU_PAT_MD1GRD | CRM_RPU_PAT_D8MD1;
    if (crm_rawpro_bisect_cfg == 4) {
      ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_R7CH2_ADDR;
      ps[np].old_value = CRM_RPU_R7CH2_OLD;
      ps[np].new_value = CRM_RPU_R7CH2_NEW;
      ps[np].size = 4;
      ps[np].is_instruction = 0;
      ps[np].keep_rom_memtype = 1;
      ps[np].description = "crm: r7[0][2] Bayer ch2 3->2 (DMA ch=2)";
      np++;
      mask |= CRM_RPU_PAT_R7CH2;
    }
    if (crm_rawpro_bisect_cfg == 6) {
      ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_BSEL_ADDR;
      ps[np].old_value = CRM_RPU_BSEL_OLD;
      ps[np].new_value = CRM_RPU_BSEL_NEW;
      ps[np].size = 4;
      ps[np].is_instruction = 1;
      ps[np].keep_rom_memtype = 1;
      ps[np].description =
          "crm: BoomerSelector:358 allow MUX overwrite (beq->b)";
      np++;
      mask |= CRM_RPU_PAT_BSEL;
    }
    rc = crm_apply_patches_paced(ps, (uint32_t)np);
    if (rc != 0) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note), "apply_patches rc=%d",
               rc);
      return rc;
    }
    crm_rawpro_patched = (int)mask;
    if (crm_rawpro_bisect_cfg == 6) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "applied bs=6 np=%d md1b=%08X grd=%08X k1=%08X d8m=%d r7c2=%d "
               "bsel=%08X",
               np, (unsigned)rd32(CRM_RPU_MD1_ADDR),
               (unsigned)rd32(CRM_RPU_GRD_ADDR),
               (unsigned)rd32(CRM_RPU_KICK1_ADDR),
               (int)rd32(CRM_RPU_D8MD1_ADDR), (int)rd32(CRM_RPU_R7CH2_ADDR),
               (unsigned)rd32(CRM_RPU_BSEL_ADDR));
    } else {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "applied bs=%d np=%d md1b=%08X grd=%08X k1=%08X d8m=%d r7c2=%d",
               crm_rawpro_bisect_cfg, np, (unsigned)rd32(CRM_RPU_MD1_ADDR),
               (unsigned)rd32(CRM_RPU_GRD_ADDR),
               (unsigned)rd32(CRM_RPU_KICK1_ADDR),
               (int)rd32(CRM_RPU_D8MD1_ADDR), (int)rd32(CRM_RPU_R7CH2_ADDR));
    }
    return 0;
  }
  if (!crm_rawpro_bisect_cfg) {
    uint32_t w = rd32(CRM_RPU_MD1_ADDR);
    uint32_t g = rd32(CRM_RPU_GRD_ADDR);
    uint32_t k1 = rd32(CRM_RPU_KICK1_ADDR);
    if (w != CRM_RPU_MD1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "md1b mismatch: %08X != %08X", (unsigned)w,
               (unsigned)CRM_RPU_MD1_OLD);
      return -1;
    }
    if (g != CRM_RPU_GRD_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "grd mismatch: %08X != %08X", (unsigned)g,
               (unsigned)CRM_RPU_GRD_OLD);
      return -1;
    }
    if (k1 != CRM_RPU_KICK1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "k1 mismatch: %08X != %08X", (unsigned)k1,
               (unsigned)CRM_RPU_KICK1_OLD);
      return -1;
    }
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_MD1_ADDR;
    ps[np].old_value = CRM_RPU_MD1_OLD;
    ps[np].new_value = CRM_RPU_MD1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: Engine::RawPro load md1=[desc+4] (beq->b)";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_GRD_ADDR;
    ps[np].old_value = CRM_RPU_GRD_OLD;
    ps[np].new_value = CRM_RPU_GRD_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: guard Engine::RawPro:2243 for md1==4";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_KICK1_ADDR;
    ps[np].old_value = CRM_RPU_KICK1_OLD;
    ps[np].new_value = CRM_RPU_KICK1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description =
        "crm: skip RawPro ch1 VD-kick at 0xE0C07E80 (LV frame-0 isolation)";
    np++;
    mask |= CRM_RPU_PAT_CODE;
  } else if (crm_rawpro_bisect_cfg == 5) {
    uint32_t w = rd32(CRM_RPU_MD1_ADDR);
    uint32_t g = rd32(CRM_RPU_GRD_ADDR);
    uint32_t c1 = rd32(CRM_RPU_R71CH1_ADDR);
    if (w != CRM_RPU_MD1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "md1b mismatch: %08X != %08X", (unsigned)w,
               (unsigned)CRM_RPU_MD1_OLD);
      return -1;
    }
    if (g != CRM_RPU_GRD_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "grd mismatch: %08X != %08X", (unsigned)g,
               (unsigned)CRM_RPU_GRD_OLD);
      return -1;
    }
    if (c1 != CRM_RPU_R71CH1_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "r71ch1 mismatch: %d != %d", (int)c1, (int)CRM_RPU_R71CH1_OLD);
      return -1;
    }
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_MD1_ADDR;
    ps[np].old_value = CRM_RPU_MD1_OLD;
    ps[np].new_value = CRM_RPU_MD1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: Engine::RawPro load md1=[desc+4] (beq->b)";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_GRD_ADDR;
    ps[np].old_value = CRM_RPU_GRD_OLD;
    ps[np].new_value = CRM_RPU_GRD_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 1;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: guard Engine::RawPro:2243 for md1==4";
    np++;
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_R71CH1_ADDR;
    ps[np].old_value = CRM_RPU_R71CH1_OLD;
    ps[np].new_value = CRM_RPU_R71CH1_NEW;
    ps[np].size = 4;
    ps[np].is_instruction = 0;
    ps[np].keep_rom_memtype = 1;
    ps[np].description =
        "crm: r7[1][1] Main LV ch1 3->2 (Bayer ch2=1 w/ bit21)";
    np++;
    mask |= CRM_RPU_PAT_MD1GRD | CRM_RPU_PAT_R71CH1;
  }
  if (do_ff) {
    uint32_t sl = rd32(CRM_RPU_SLOT_ADDR);
    if (sl != CRM_RPU_SLOT_OLD) {
      snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
               "slot mismatch: %08X != %08X", (unsigned)sl,
               (unsigned)CRM_RPU_SLOT_OLD);
      return -1;
    }
    ps[np].addr = (uint8_t *)(uintptr_t)CRM_RPU_SLOT_ADDR;
    ps[np].old_value = CRM_RPU_SLOT_OLD;
    ps[np].new_value = CRM_RPU_SLOT_FF;
    ps[np].size = 4;
    ps[np].is_instruction = 0;
    ps[np].keep_rom_memtype = 1;
    ps[np].description = "crm: EDW Bayer slot 22.8M -> 30.0M (6K FF safe)";
    np++;
    mask |= CRM_RPU_PAT_SLOT;
  }
  if (do_crop) {
    for (i = 0; i < (int)COUNT(crm_rpu_crop_modes); i++) {
      uint32_t a =
          CRM_RPU_TBL_BASE + (uint32_t)crm_rpu_crop_modes[i].mode * 12u;
      uint32_t r4 = rd32(a + 0u);
      uint32_t r7 = rd32(a + 8u);
      if (r4 != (uint32_t)crm_rpu_crop_modes[i].old_r4 ||
          r7 != (uint32_t)crm_rpu_crop_modes[i].old_r7) {
        snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
                 "crop m%d mismatch: %d/%d != %d/%d",
                 (int)crm_rpu_crop_modes[i].mode, (int)r4, (int)r7,
                 (int)crm_rpu_crop_modes[i].old_r4,
                 (int)crm_rpu_crop_modes[i].old_r7);
        return -1;
      }
      ps[np].addr = (uint8_t *)(uintptr_t)(a + 0u);
      ps[np].old_value = (uint32_t)crm_rpu_crop_modes[i].old_r4;
      ps[np].new_value = (uint32_t)crm_rpu_crop_modes[i].new_r4;
      ps[np].size = 4;
      ps[np].is_instruction = 0;
      ps[np].keep_rom_memtype = 1;
      ps[np].description = "crm: PprchMvRawPro crop desc_idx -> desc[5]";
      np++;
      if (crm_rawpro_bisect_cfg != 2) {
        ps[np].addr = (uint8_t *)(uintptr_t)(a + 8u);
        ps[np].old_value = (uint32_t)crm_rpu_crop_modes[i].old_r7;
        ps[np].new_value = (uint32_t)crm_rpu_crop_modes[i].new_r7;
        ps[np].size = 4;
        ps[np].is_instruction = 0;
        ps[np].keep_rom_memtype = 1;
        ps[np].description = "crm: PprchMvRawPro crop r7 -> [55,3,1]";
        np++;
      }
    }
    mask |= CRM_RPU_PAT_CROP;
    if (crm_rawpro_bisect_cfg != 2)
      mask |= CRM_RPU_PAT_R7;
  }
  if (do_ff) {
    for (i = 0; i < (int)COUNT(crm_rpu_ff_modes); i++) {
      uint32_t a = CRM_RPU_TBL_BASE + (uint32_t)crm_rpu_ff_modes[i].mode * 12u;
      uint32_t r4 = rd32(a + 0u);
      uint32_t r7 = rd32(a + 8u);
      if (r4 != (uint32_t)crm_rpu_ff_modes[i].old_r4 ||
          r7 != (uint32_t)crm_rpu_ff_modes[i].old_r7) {
        snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
                 "ff m%d mismatch: %d/%d != %d/%d",
                 (int)crm_rpu_ff_modes[i].mode, (int)r4, (int)r7,
                 (int)crm_rpu_ff_modes[i].old_r4,
                 (int)crm_rpu_ff_modes[i].old_r7);
        return -1;
      }
      ps[np].addr = (uint8_t *)(uintptr_t)(a + 0u);
      ps[np].old_value = (uint32_t)crm_rpu_ff_modes[i].old_r4;
      ps[np].new_value = (uint32_t)crm_rpu_ff_modes[i].new_r4;
      ps[np].size = 4;
      ps[np].is_instruction = 0;
      ps[np].keep_rom_memtype = 1;
      ps[np].description = "crm: PprchMvRawPro FF desc_idx -> desc[4]";
      np++;
      if (crm_rawpro_bisect_cfg != 2) {
        ps[np].addr = (uint8_t *)(uintptr_t)(a + 8u);
        ps[np].old_value = (uint32_t)crm_rpu_ff_modes[i].old_r7;
        ps[np].new_value = (uint32_t)crm_rpu_ff_modes[i].new_r7;
        ps[np].size = 4;
        ps[np].is_instruction = 0;
        ps[np].keep_rom_memtype = 1;
        ps[np].description = "crm: PprchMvRawPro FF r7 -> [55,3,1]";
        np++;
      }
    }
    mask |= CRM_RPU_PAT_FF;
    if (crm_rawpro_bisect_cfg != 2)
      mask |= CRM_RPU_PAT_R7;
  }
  rc = crm_apply_patches_paced(ps, (uint32_t)np);
  if (rc != 0) {
    snprintf(crm_rawpro_note, sizeof(crm_rawpro_note), "apply_patches rc=%d",
             rc);
    return rc;
  }
  crm_rawpro_patched = (int)mask;
  if (crm_rawpro_bisect_cfg == 5) {
    snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
             "applied bs=5 m=%d np=%d md1b=%08X grd=%08X k1=%08X sl=%08X "
             "r71c1=%d m17=%d/%d m34=%d/%d m0=%d/%d m25=%d/%d",
             mode, np, (unsigned)rd32(CRM_RPU_MD1_ADDR),
             (unsigned)rd32(CRM_RPU_GRD_ADDR),
             (unsigned)rd32(CRM_RPU_KICK1_ADDR),
             (unsigned)rd32(CRM_RPU_SLOT_ADDR), (int)rd32(CRM_RPU_R71CH1_ADDR),
             (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u + 8u),
             (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u + 8u),
             (int)rd32(CRM_RPU_TBL_BASE), (int)rd32(CRM_RPU_TBL_BASE + 8u),
             (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u + 8u));
  } else {
    snprintf(crm_rawpro_note, sizeof(crm_rawpro_note),
             "applied m=%d np=%d md1b=%08X grd=%08X k1=%08X sl=%08X m17=%d/%d "
             "m34=%d/%d "
             "m0=%d/%d m25=%d/%d",
             mode, np, (unsigned)rd32(CRM_RPU_MD1_ADDR),
             (unsigned)rd32(CRM_RPU_GRD_ADDR),
             (unsigned)rd32(CRM_RPU_KICK1_ADDR),
             (unsigned)rd32(CRM_RPU_SLOT_ADDR),
             (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u + 8u),
             (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u + 8u),
             (int)rd32(CRM_RPU_TBL_BASE), (int)rd32(CRM_RPU_TBL_BASE + 8u),
             (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u),
             (int)rd32(CRM_RPU_TBL_BASE + 25u * 12u + 8u));
  }
  return 0;
}

static uint32_t crm_israw_force_state(void) {
  uint32_t ctrl = rd32(0x8E60u);
  uint32_t st8, st18, rf;
  if (!(ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0u))
    return 0u;
  st8 = rd32(ctrl + 0x08u);
  st18 = rd32(ctrl + 0x18u);
  rf = rd32(ctrl + 0x6Cu);
  return (st8 == 0u && st18 != 0u && (rf & 1u) != 0u) ? 1u : 0u;
}

/* Called only from crm_israw_tramp (r0 = original arg, r1 = original LR). */
static __attribute__((used, noinline)) uint32_t
crm_israw_hook_c(uint32_t ptr, uint32_t caller_lr) {
  uint32_t raw = rd32(ptr);
  uint32_t lr = caller_lr & ~1u;
  crm_israw_hits++;
  if ((lr == 0xE0CA1F32u || lr == 0xE0CA413Au) && crm_israw_force_state()) {
    crm_israw_forced++;
    return 1u;
  }
  return (raw == 1u) ? 1u : 0u;
}

static __attribute__((naked, used)) uint32_t crm_israw_tramp(void) {
  __asm__ volatile("push {r4, lr}\n"
                   "ldr r1, [sp, #4]\n"
                   "bl crm_israw_hook_c\n"
                   "pop {r4, pc}\n");
}

static int crm_apply_israw_hook(void) {
  struct patch ps[2];
  uint32_t w0, w1;
  int rc;
  if (crm_israw_patched)
    return 0;
  w0 = rd32(CRM_ISRAW_ADDR);
  w1 = rd32(CRM_ISRAW_W1_ADDR);
  if (w0 != CRM_ISRAW_W0_OLD || w1 != CRM_ISRAW_W1_OLD) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note),
             "israw stock mismatch: %08X %08X", (unsigned)w0, (unsigned)w1);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_ISRAW_ADDR;
  ps[0].old_value = CRM_ISRAW_W0_OLD;
  ps[0].new_value = CRM_ISRAW_W0_NEW;
  ps[0].size = 4;
  ps[0].is_instruction = 1;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = "crm: isRawMovie conditional hook (0xE0731028)";
  ps[1].addr = (uint8_t *)(uintptr_t)CRM_ISRAW_W1_ADDR;
  ps[1].old_value = CRM_ISRAW_W1_OLD;
  ps[1].new_value = (uint32_t)(uintptr_t)&crm_israw_tramp;
  ps[1].size = 4;
  ps[1].is_instruction = 0;
  ps[1].keep_rom_memtype = 1;
  ps[1].description = "crm: isRawMovie hook target";
  mmu_reserve_pages_for_patches(ps, 2);
  rc = apply_patches(ps, 2);
  if (rc != 0) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "israw apply rc=%d",
             rc);
    return rc;
  }
  crm_israw_patched = 1;
  snprintf(crm_rawpath_note, sizeof(crm_rawpath_note),
           "israw hook ON: %08X %08X", (unsigned)rd32(CRM_ISRAW_ADDR),
           (unsigned)rd32(CRM_ISRAW_W1_ADDR));
  return 0;
}

static __attribute__((used, noinline)) void crm_probe_sr_c(uint32_t r4_val) {
  uint32_t prv;
  (void)r4_val;
  crm_sr_enc_cnt++;
  prv = rd32(0x8E7Cu);
  if (prv < 2u)
    crm_sr_last_f = rd32(0x108C78u + prv * 40u);
}

static __attribute__((naked, used)) void crm_probe_sr_tramp(void) {
  __asm__ volatile("push {r0, r1, r2, r3, r12, lr}\n"
                   "mov r0, r4\n"
                   "bl crm_probe_sr_c\n"
                   "pop {r0, r1, r2, r3, r12, lr}\n"
                   "ldr r1, [r4]\n"
                   "ldrb r0, [r1, #0x6c]\n"
                   "movs r0, r0, lsl #31\n"
                   "ldr pc, [pc, #-4]\n"
                   ".word 0xE0A9E715\n");
}

static __attribute__((used, noinline)) void crm_probe_se_c(uint32_t r0_arg) {
  crm_se_enc_cnt++;
  if (r0_arg > 0x1000u && r0_arg < 0x40000000u && (r0_arg & 3u) == 0u)
    crm_se_last_f = rd32(r0_arg);
}

static __attribute__((naked, used)) void crm_probe_se_tramp(void) {
  __asm__ volatile("push {r0, r1, r2, r3, r12, lr}\n"
                   "bl crm_probe_se_c\n"
                   "pop {r0, r1, r2, r3, r12, lr}\n"
                   "push {r0, r1, r2, r3, r4, r5, r6, r7, r8, lr}\n"
                   "mov r4, r0\n"
                   "movs r5, #0\n"
                   "ldr pc, [pc, #-4]\n"
                   ".word 0xE07BAF71\n");
}

static __attribute__((used, noinline)) void crm_probe_cv_c(void) {
  crm_cv_enc_cnt++;
}

static __attribute__((naked, used)) void crm_probe_cv_tramp(void) {
  __asm__ volatile("push {r0, r1, r2, r3, r12, lr}\n"
                   "bl crm_probe_cv_c\n"
                   "pop {r0, r1, r2, r3, r12, lr}\n"
                   "push {r4, r5, r6, r7, r8, r9, r10, r11, lr}\n"
                   "mov r8, #0\n"
                   "ldr pc, [pc, #-4]\n"
                   ".word 0xE053DEA5\n");
}

static __attribute__((used, noinline)) void crm_yuv_null_count_c(void) {
  crm_yuv_null_skip_cnt++;
}

/* Guard mvrSendEncode (0xE07BB066) against NULL kind==1 ctx in pure CRM mode.
 * At 0xE07BB078, r0 = mvrGetContextByKind(1), r8 = 0.
 * If r0 == NULL: count and jump to clean epilogue 0xE07BB1A1 (returns 0;
 * caller 0xE09E9FF8 ignores return value and frees YUV buf via 0xE09EA3A4).
 * If r0 != NULL (normal MP4 / dual REC): replay the 3 overwritten
 * instructions and resume stock Thumb code at 0xE07BB081. */
static __attribute__((naked, used)) void crm_mvr_yuv_null_tramp(void) {
  __asm__ volatile("cmp r0, #0\n"
                   "beq 1f\n"
                   "mov r6, r0\n"
                   "ldr r7, 2f\n"
                   "ldr r0, [r4, #8]\n"
                   "ldr r1, [r4, #12]\n"
                   "ldr pc, 3f\n"
                   "1:\n"
                   "push {r0, r1, r2, r3, r12, lr}\n"
                   "bl crm_yuv_null_count_c\n"
                   "pop {r0, r1, r2, r3, r12, lr}\n"
                   "ldr pc, 4f\n"
                   "2: .word 0x000082E4\n"
                   "3: .word 0xE07BB081\n"
                   "4: .word 0xE07BB1A1\n");
}

static int crm_apply_enc_probes(void) {
  struct patch ps[2];
  uint32_t y0, y1;
  int rc;
  if (crm_enc_probe_patched)
    return 0;
  y0 = rd32(CRM_PRB_YN_ADDR);
  y1 = rd32(CRM_PRB_YN_W1_ADDR);
  if (y0 != CRM_PRB_YN_W0_OLD || y1 != CRM_PRB_YN_W1_OLD) {
    snprintf(crm_enc_probe_note, sizeof(crm_enc_probe_note),
             "stock mismatch: %08X/%08X", (unsigned)y0, (unsigned)y1);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_PRB_YN_ADDR;
  ps[0].old_value = CRM_PRB_YN_W0_OLD;
  ps[0].new_value = CRM_PRB_YN_W0_NEW;
  ps[0].size = 4;
  ps[0].is_instruction = 1;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = "crm: mvrSendEncode NULL-ctx guard (0xE07BB078)";
  ps[1].addr = (uint8_t *)(uintptr_t)CRM_PRB_YN_W1_ADDR;
  ps[1].old_value = CRM_PRB_YN_W1_OLD;
  ps[1].new_value = (uint32_t)(uintptr_t)&crm_mvr_yuv_null_tramp;
  ps[1].size = 4;
  ps[1].is_instruction = 0;
  ps[1].keep_rom_memtype = 1;
  ps[1].description = "crm: mvrSendEncode NULL-ctx target";

  rc = crm_apply_patches_paced(ps, 2);
  if (rc != 0) {
    snprintf(crm_enc_probe_note, sizeof(crm_enc_probe_note), "apply rc=%d", rc);
    return rc;
  }
  crm_enc_probe_patched = 1;
  snprintf(crm_enc_probe_note, sizeof(crm_enc_probe_note), "applied yn=%08X",
           (unsigned)rd32(CRM_PRB_YN_W1_ADDR));
  return 0;
}

static __attribute__((used, noinline)) uint32_t crm_sr_probe_c(uint32_t r0) {
  uint32_t mask = rd32(CRM_SR_MASK_ADDR);
  uint32_t bit = 0u;
  crm_sr_hits++;
  crm_sr_r0 = r0;
  crm_sr_mask = mask;
  crm_sr_bit = 0u;
  crm_sr_assert = 0u;
  if (r0 >= 1u && r0 <= 32u) {
    bit = 1u << (r0 - 1u);
    crm_sr_bit = bit;
    crm_sr_assert = ((mask & bit) != 0u) ? 1u : 0u;
  }
  /* READ-ONLY: never write 0xDFFC4FA8 or any mask. Return like "bit clear"
   * (stock return r0-1) so the assert at MemIfSelfRefresh.c:25 is bypassed. */
  return (r0 >= 1u) ? (r0 - 1u) : 0u;
}

static __attribute__((naked, used)) uint32_t crm_sr_tramp(void) {
  __asm__ volatile("push {r4, lr}\n"
                   "bl crm_sr_probe_c\n"
                   "pop {r4, pc}\n");
}

static int crm_apply_sr_probe(void) {
  struct patch ps[2];
  uint32_t w0, w1;
  int rc;
  if (crm_sr_probe_patched)
    return 0;
  w0 = rd32(CRM_SR_PROBE_ADDR);
  w1 = rd32(CRM_SR_PROBE_W1_ADDR);
  if (w0 != CRM_SR_PROBE_W0_OLD || w1 != CRM_SR_PROBE_W1_OLD) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note),
             "sr_probe stock mismatch: %08X %08X", (unsigned)w0, (unsigned)w1);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_SR_PROBE_ADDR;
  ps[0].old_value = CRM_SR_PROBE_W0_OLD;
  ps[0].new_value = 0xF000F8DFu;
  ps[0].size = 4;
  ps[0].is_instruction = 1;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = "crm: MemIfSelfRefresh read-only probe (0xE09238E8)";
  ps[1].addr = (uint8_t *)(uintptr_t)CRM_SR_PROBE_W1_ADDR;
  ps[1].old_value = CRM_SR_PROBE_W1_OLD;
  ps[1].new_value = (uint32_t)(uintptr_t)&crm_sr_tramp;
  ps[1].size = 4;
  ps[1].is_instruction = 0;
  ps[1].keep_rom_memtype = 1;
  ps[1].description = "crm: MemIfSelfRefresh probe target";
  mmu_reserve_pages_for_patches(ps, 2);
  rc = apply_patches(ps, 2);
  if (rc != 0) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "sr_probe apply rc=%d",
             rc);
    return rc;
  }
  crm_sr_probe_patched = 1;
  snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "sr_probe ON: %08X %08X",
           (unsigned)rd32(CRM_SR_PROBE_ADDR),
           (unsigned)rd32(CRM_SR_PROBE_W1_ADDR));
  return 0;
}

static int crm_apply_sr_bypass(void) {
  struct patch p;
  uint32_t w;
  int rc;
  if (crm_sr_patched)
    return 0;
  w = rd32(CRM_SR_ADDR);
  if (w != CRM_SR_OLD) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note),
             "sr stock mismatch: %08X", (unsigned)w);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_SR_ADDR;
  p.old_value = CRM_SR_OLD;
  p.new_value = CRM_SR_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: bypass MemIfSelfRefresh bit assert (0xE09238F6)";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "sr apply rc=%d", rc);
    return rc;
  }
  crm_sr_patched = 1;
  snprintf(crm_rawpath_note, sizeof(crm_rawpath_note), "sr bypass ON: %08X",
           (unsigned)rd32(CRM_SR_ADDR));
  return 0;
}

static int crm_apply_skip_algs_patch(void) {
  struct patch p;
  int rc;
  uint32_t cur = rd32(CRM_ALGS_ADDR);
  if (crm_algs_patched)
    return 0;
  if (cur != CRM_ALGS_OLD) {
    snprintf(crm_algs_note, sizeof(crm_algs_note), "stock mismatch: 0x%08X",
             (unsigned)cur);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_ALGS_ADDR;
  p.old_value = CRM_ALGS_OLD;
  p.new_value = CRM_ALGS_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: skip ALGSMGR_PrepareEncode (0xE05B0BB0)";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_algs_note, sizeof(crm_algs_note), "apply_patches rc=%d", rc);
    return rc;
  }
  crm_algs_patched = 1;
  snprintf(crm_algs_note, sizeof(crm_algs_note), "applied: 0x%08X -> 0x%08X",
           (unsigned)CRM_ALGS_OLD, (unsigned)rd32(CRM_ALGS_ADDR));
  return 0;
}

static uint32_t crm_movw_lo(uint32_t rd, uint32_t imm) {
  uint32_t imm4 = (imm >> 12) & 0xFu, i = (imm >> 11) & 1u;
  uint32_t imm3 = (imm >> 8) & 7u, imm8 = imm & 0xFFu;
  return (0xF240u | (i << 10) | imm4) |
         (((imm3 << 12) | (rd << 8) | imm8) << 16);
}
static uint32_t crm_movt_hi(uint32_t rd, uint32_t imm) {
  uint32_t imm4 = (imm >> 12) & 0xFu, i = (imm >> 11) & 1u;
  uint32_t imm3 = (imm >> 8) & 7u, imm8 = imm & 0xFFu;
  return (0xF2C0u | (i << 10) | imm4) |
         (((imm3 << 12) | (rd << 8) | imm8) << 16);
}

static int crm_apply_p20cap_patch(void) {
  struct patch ps[15];
  int rc;
  uint32_t cur = rd32(CRM_P20CAP_ADDR);
  uint32_t c1 = rd32(CRM_CRXW1_ADDR);
  uint32_t c2 = rd32(CRM_CRXW2_ADDR);
  uint32_t c3 = rd32(CRM_CRXW3_ADDR);
  uint32_t c4 = rd32(CRM_P22SZ_ADDR);
  uint32_t c5 = rd32(CRM_CRXW_KIND1_ADDR);
  uint32_t c6 = rd32(CRM_CRXW_KIND2_ADDR);
  uint32_t c7 = rd32(CRM_CRXW_P21A_ADDR);
  uint32_t c8 = rd32(CRM_CRXW_P21B_ADDR);
  if (crm_p20cap_patched)
    return 0;
  if (cur != CRM_P20CAP_OLD || c1 != CRM_CRXW_STOCK || c2 != CRM_CRXW_STOCK ||
      c3 != CRM_CRXW3_OLD || c4 != CRM_P22SZ_OLD || c5 != CRM_CRXW_KIND1_OLD ||
      c6 != CRM_CRXW_KIND2_OLD || c7 != CRM_CRXW_P21A_OLD ||
      c8 != CRM_CRXW_P21B_OLD) {
    snprintf(crm_p20cap_note, sizeof(crm_p20cap_note),
             "stock mismatch: %08X %08X %08X %08X %08X %08X %08X %08X %08X",
             (unsigned)cur, (unsigned)c1, (unsigned)c2, (unsigned)c3,
             (unsigned)c4, (unsigned)c5, (unsigned)c6, (unsigned)c7,
             (unsigned)c8);
    return -1;
  }
  memset(ps, 0, sizeof(ps));
  ps[0].addr = (uint8_t *)(uintptr_t)CRM_P20CAP_ADDR;
  ps[0].old_value = CRM_P20CAP_OLD;
  ps[0].new_value = CRM_P20CAP_NEW;
  ps[0].size = 4;
  ps[0].is_instruction = 1;
  ps[0].keep_rom_memtype = 1;
  ps[0].description = "crm: cap Pool 20 alloc loop 150 -> 4 (0xE05AF500)";
  ps[1].addr = (uint8_t *)(uintptr_t)CRM_CRXW3_ADDR;
  ps[1].old_value = CRM_CRXW3_OLD;
  ps[1].new_value = CRM_CRXW3_NEW;
  ps[1].size = 4;
  ps[1].is_instruction = 1;
  ps[1].keep_rom_memtype = 1;
  ps[1].description =
      "crm: route CRXW FBMargin buf Pool 22 -> Pool 21 (0xE069533C)";
  ps[2].addr = (uint8_t *)(uintptr_t)CRM_P22SZ_ADDR;
  ps[2].old_value = CRM_P22SZ_OLD;
  ps[2].new_value = CRM_P22SZ_NEW;
  ps[2].size = 4;
  ps[2].is_instruction = 0;
  ps[2].keep_rom_memtype = 1;
  ps[2].description =
      "crm: enlarge Pool22 Writer 30.15MB -> 160MB (0xE0F3EC28)";
  /* Failure-branch hook at 0xE076EC2C: store r1(Remain), r5(Cannot), r4(pool)
   * into crm_fail_vals then jump to 0xE076EC3E (return 0). 16 bytes: movw
   * r0,lo; movt r0,hi; str r1,[r0]; str r5,[r0,#4]; str r4,[r0,#8]; b.n
   * 0xE076EC3E */
  {
    uint32_t va = (uint32_t)(uintptr_t)&crm_fail_vals[0];
    uint32_t w0 = crm_movw_lo(0, va & 0xFFFFu);
    uint32_t w1 = crm_movt_hi(0, (va >> 16) & 0xFFFFu);
    uint32_t w2 = 0x6001u | (0x6045u << 16); /* str r1,[r0]; str r5,[r0,#4] */
    uint32_t w3 =
        0x6084u | (0xE000u << 16); /* str r4,[r0,#8]; b.n +0 -> 0xE076EC3E */
    ps[3].addr = (uint8_t *)(uintptr_t)0xE076EC2Cu;
    ps[3].old_value = 0xF8D99500u;
    ps[3].new_value = w0;
    ps[3].size = 4;
    ps[3].is_instruction = 1;
    ps[3].keep_rom_memtype = 1;
    ps[3].description = "crm: fail-hook1 movw r0, &crm_fail_vals (0xE076EC2C)";
    ps[4].addr = (uint8_t *)(uintptr_t)0xE076EC30u;
    ps[4].old_value = 0x460B0000u;
    ps[4].new_value = w1;
    ps[4].size = 4;
    ps[4].is_instruction = 1;
    ps[4].keep_rom_memtype = 1;
    ps[4].description = "crm: fail-hook2 movt r0, &crm_fail_vals (0xE076EC30)";
    ps[5].addr = (uint8_t *)(uintptr_t)0xE076EC34u;
    ps[5].old_value = 0x7800A2B5u;
    ps[5].new_value = w2;
    ps[5].size = 4;
    ps[5].is_instruction = 1;
    ps[5].keep_rom_memtype = 1;
    ps[5].description = "crm: fail-hook3 store Remain/Cannot (0xE076EC34)";
    ps[6].addr = (uint8_t *)(uintptr_t)0xE076EC38u;
    ps[6].old_value = 0xF0FB2106u;
    ps[6].new_value = w3;
    ps[6].size = 4;
    ps[6].is_instruction = 1;
    ps[6].keep_rom_memtype = 1;
    ps[6].description =
        "crm: fail-hook4 store pool ptr + b 0xE076EC3E (0xE076EC38)";
  }
  /* Site-2 NotEnoughMemory (0xE076ED3C, CPool alloc wrapper): hook
   * 0xE076ED36..45: movw r0,lo; movt r0,hi; str r3(Remain),[r0]; str
   * r5(Cannot),[r0,#4]; str r4(pool),[r0,#8]; b.n 0xE076ED54 (skip
   * log+DebugAssert1406, return 0) */
  {
    uint32_t va = (uint32_t)(uintptr_t)&crm_fail_vals[0];
    uint32_t w0 = crm_movw_lo(0, va & 0xFFFFu);
    uint32_t w1 = crm_movt_hi(0, (va >> 16) & 0xFFFFu);
    uint32_t w2 = 0x6003u | (0x6045u << 16); /* str r3,[r0]; str r5,[r0,#4] */
    uint32_t w3 =
        0x6084u | (0xE006u << 16); /* str r4,[r0,#8]; b.n 0xE076ED54 */
    ps[7].addr = (uint8_t *)(uintptr_t)0xE076ED36u;
    ps[7].old_value = 0x68389500u;
    ps[7].new_value = w0;
    ps[7].size = 4;
    ps[7].is_instruction = 1;
    ps[7].keep_rom_memtype = 1;
    ps[7].description = "crm: fail2-hook1 movw r0,&crm_fail_vals (0xE076ED36)";
    ps[8].addr = (uint8_t *)(uintptr_t)0xE076ED3Au;
    ps[8].old_value = 0xA2732106u;
    ps[8].new_value = w1;
    ps[8].size = 4;
    ps[8].is_instruction = 1;
    ps[8].keep_rom_memtype = 1;
    ps[8].description = "crm: fail2-hook2 movt r0 (0xE076ED3A)";
    ps[9].addr = (uint8_t *)(uintptr_t)0xE076ED3Eu;
    ps[9].old_value = 0xF0FB7800u;
    ps[9].new_value = w2;
    ps[9].size = 4;
    ps[9].is_instruction = 1;
    ps[9].keep_rom_memtype = 1;
    ps[9].description = "crm: fail2-hook3 store Remain/Cannot (0xE076ED3E)";
    ps[10].addr = (uint8_t *)(uintptr_t)0xE076ED42u;
    ps[10].old_value = 0xF0FDFDCAu;
    ps[10].new_value = w3;
    ps[10].size = 4;
    ps[10].is_instruction = 1;
    ps[10].keep_rom_memtype = 1;
    ps[10].description =
        "crm: fail2-hook4 store pool + b 0xE076ED54 (0xE076ED42)";
  }
  ps[11].addr = (uint8_t *)(uintptr_t)CRM_CRXW_KIND1_ADDR;
  ps[11].old_value = CRM_CRXW_KIND1_OLD;
  ps[11].new_value = CRM_CRXW_KIND1_NEW;
  ps[11].size = 4;
  ps[11].is_instruction = 1;
  ps[11].keep_rom_memtype = 1;
  ps[11].description = "crm: CRXW_Create FCS MovieKind 2 -> 3 (0xE06986A8)";
  ps[12].addr = (uint8_t *)(uintptr_t)CRM_CRXW_KIND2_ADDR;
  ps[12].old_value = CRM_CRXW_KIND2_OLD;
  ps[12].new_value = CRM_CRXW_KIND2_NEW;
  ps[12].size = 4;
  ps[12].is_instruction = 1;
  ps[12].keep_rom_memtype = 1;
  ps[12].description = "crm: CRXW next-file FCS MovieKind 2 -> 3 (0xE0692A0C)";
  ps[13].addr = (uint8_t *)(uintptr_t)CRM_CRXW_P21A_ADDR;
  ps[13].old_value = CRM_CRXW_P21A_OLD;
  ps[13].new_value = CRM_CRXW_P21A_NEW;
  ps[13].size = 4;
  ps[13].is_instruction = 1;
  ps[13].keep_rom_memtype = 1;
  ps[13].description =
      "crm: route CRXW1 16MiB CpuMem buf Pool 22 -> Pool 21 (0xE0694F74)";
  ps[14].addr = (uint8_t *)(uintptr_t)CRM_CRXW_P21B_ADDR;
  ps[14].old_value = CRM_CRXW_P21B_OLD;
  ps[14].new_value = CRM_CRXW_P21B_NEW;
  ps[14].size = 4;
  ps[14].is_instruction = 1;
  ps[14].keep_rom_memtype = 1;
  ps[14].description = "crm: route 2x3MiB UuidUdtaMeta CpuMem bufs Pool 22 -> "
                       "Pool 21 (0xE06953AC)";
  rc = crm_apply_patches_paced(ps, 15);
  if (rc != 0) {
    snprintf(crm_p20cap_note, sizeof(crm_p20cap_note), "apply_patches rc=%d",
             rc);
    return rc;
  }
  crm_p20cap_patched = 1;
  snprintf(crm_p20cap_note, sizeof(crm_p20cap_note),
           "applied: p20=%08X p21=%08X p22sz=%08X k1=%08X k2=%08X p21a=%08X "
           "p21b=%08X",
           (unsigned)rd32(CRM_P20CAP_ADDR), (unsigned)rd32(CRM_CRXW3_ADDR),
           (unsigned)rd32(CRM_P22SZ_ADDR), (unsigned)rd32(CRM_CRXW_KIND1_ADDR),
           (unsigned)rd32(CRM_CRXW_KIND2_ADDR),
           (unsigned)rd32(CRM_CRXW_P21A_ADDR),
           (unsigned)rd32(CRM_CRXW_P21B_ADDR));
  return 0;
}

static int crm_apply_armgate_patch(void) {
  struct patch p;
  int rc;
  uint32_t cur = rd32(CRM_ARMGATE_ADDR);
  if (crm_armgate_patched) {
    snprintf(crm_armgate_note, sizeof(crm_armgate_note), "already patched");
    return 0;
  }
  if (cur != CRM_ARMGATE_OLD) {
    snprintf(crm_armgate_note, sizeof(crm_armgate_note),
             "stock mismatch: word=0x%08X expected 0x%08X", (unsigned)cur,
             (unsigned)CRM_ARMGATE_OLD);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_ARMGATE_ADDR;
  p.old_value = CRM_ARMGATE_OLD;
  p.new_value = CRM_ARMGATE_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: ImgSche arm gate E0CA13E8 -> return 1";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_armgate_note, sizeof(crm_armgate_note), "apply_patches rc=%d",
             rc);
    return rc;
  }
  crm_armgate_patched = 1;
  snprintf(crm_armgate_note, sizeof(crm_armgate_note),
           "applied: 0x%08X -> 0x%08X (readback 0x%08X)",
           (unsigned)CRM_ARMGATE_OLD, (unsigned)CRM_ARMGATE_NEW,
           (unsigned)rd32(CRM_ARMGATE_ADDR));
  return 0;
}

static int crm_revert_armgate_patch(void) {
  uint32_t cur;
  if (!crm_armgate_patched) {
    snprintf(crm_armgate_note, sizeof(crm_armgate_note), "not patched");
    return 0;
  }
  unpatch_memory(CRM_ARMGATE_ADDR);
  crm_armgate_patched = 0;
  cur = rd32(CRM_ARMGATE_ADDR);
  {
    size_t l = strlen(crm_armgate_note);
    snprintf(crm_armgate_note + l, sizeof(crm_armgate_note) - l,
             "; reverted: word=0x%08X%s", (unsigned)cur,
             cur == CRM_ARMGATE_OLD ? " (stock OK)" : " (MISMATCH!)");
  }
  return cur == CRM_ARMGATE_OLD ? 0 : -1;
}

static int crm_apply_mvr0_patch(void) {
  struct patch p;
  int rc;
  uint32_t cur = rd32(CRM_MVR0_ADDR);
  if (crm_mvr0_patched)
    return 0;
  if (cur != CRM_MVR0_OLD) {
    snprintf(crm_mvr0_note, sizeof(crm_mvr0_note),
             "stock mismatch: word=0x%08X expected 0x%08X", (unsigned)cur,
             (unsigned)CRM_MVR0_OLD);
    return -1;
  }
  memset(&p, 0, sizeof(p));
  p.addr = (uint8_t *)(uintptr_t)CRM_MVR0_ADDR;
  p.old_value = CRM_MVR0_OLD;
  p.new_value = CRM_MVR0_NEW;
  p.size = 4;
  p.is_instruction = 1;
  p.keep_rom_memtype = 1;
  p.description = "crm: force set_mvr0(6) at E040B1A4 (mechaless fallback)";
  mmu_reserve_pages_for_patches(&p, 1);
  rc = apply_patches(&p, 1);
  if (rc != 0) {
    snprintf(crm_mvr0_note, sizeof(crm_mvr0_note), "apply_patches rc=%d", rc);
    return rc;
  }
  crm_mvr0_patched = 1;
  snprintf(crm_mvr0_note, sizeof(crm_mvr0_note),
           "applied: 0x%08X -> 0x%08X (readback 0x%08X)",
           (unsigned)CRM_MVR0_OLD, (unsigned)CRM_MVR0_NEW,
           (unsigned)rd32(CRM_MVR0_ADDR));
  return 0;
}

static int crm_revert_mvr0_patch(void) {
  uint32_t cur;
  if (!crm_mvr0_patched) {
    snprintf(crm_mvr0_note, sizeof(crm_mvr0_note), "not patched");
    return 0;
  }
  unpatch_memory(CRM_MVR0_ADDR);
  crm_mvr0_patched = 0;
  cur = rd32(CRM_MVR0_ADDR);
  {
    size_t l = strlen(crm_mvr0_note);
    snprintf(crm_mvr0_note + l, sizeof(crm_mvr0_note) - l,
             "; reverted: word=0x%08X%s", (unsigned)cur,
             cur == CRM_MVR0_OLD ? " (stock OK)" : " (MISMATCH!)");
  }
  return cur == CRM_MVR0_OLD ? 0 : -1;
}

/* MVR param block at RAM 0x15ACC; field +0 = Mop IDLEHandler mode
 * (6 -> mechaless pre-rec, see analysis §22). */
static int crm_mvrparam_set(int v) {
  volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)0x15ACCu;
  p[0] = (uint32_t)v;
  return (int)p[0];
}

/* Direct RAM fallback: set record row kind/bpp/rawmovie index in the MVR
 * manager (row at manager+0x374; kind +0x37A, bpp +0x37E, idx +0x338). */
static int crm_force_row_ram(void) {
  uint32_t m = rd32(0x82FCu);
  if (m <= 0x1000u || m >= 0x2000000u || (m & 3u))
    return -1;
  if (crm_container >= 0 && crm_container <= 5)
    *(volatile uint8_t *)(uintptr_t)(m + 0x37au) = (uint8_t)crm_container;
  if (crm_bpp >= 0 && crm_bpp <= 16)
    *(volatile uint8_t *)(uintptr_t)(m + 0x37eu) = (uint8_t)crm_bpp;
  if (crm_rawidx >= 0 && crm_rawidx <= 7)
    *(volatile uint32_t *)(uintptr_t)(m + 0x338u) = (uint32_t)crm_rawidx;
  return 0;
}

static int crm_do_write_prop(void) {
  uint8_t cur[52], newb[52], back[52];
  uint32_t len = 0, blen = 0;
  char *p, *end;
  int i;

  if (!crm_enable) {
    crm_dump_status();
    return -1;
  }
  if (RECORDING)
    return -1;
  if (!is_movie_mode()) {
    crm_dump_status();
    return -1;
  }
  if (!prop_write_available())
    return -1;
  memset(cur, 0, sizeof(cur));
  if (crm_prop_get(0x800000CCu, cur, sizeof(cur), &len) != 0 || len != 52) {
    char *q = crm_buf;
    char *qe = crm_buf + sizeof(crm_buf);
    crm_append(&q, qe,
               "== write MOVIE_CONTROL_PARAM: read failed (len=%d) ==\n",
               (int)len);
    crm_log_line(crm_buf);
    crm_dump_status();
    return -1;
  }
  memcpy(newb, cur, sizeof(newb));
  if (crm_container >= 0 && crm_container <= 5)
    newb[0x0A] = (uint8_t)crm_container;
  if (crm_bpp >= 0 && crm_bpp <= 16)
    newb[0x0E] = (uint8_t)crm_bpp;
  if (crm_rawidx >= 0 && crm_rawidx <= 7)
    newb[0x2C] = (uint8_t)crm_rawidx;
  if (crm_moviesize >= 0)
    newb[0x08] = (uint8_t)crm_moviesize;
  if (crm_gop >= 0)
    newb[0x09] = (uint8_t)crm_gop;
  if (crm_quality >= 0)
    newb[0x0B] = (uint8_t)crm_quality;
  if (crm_field >= 0)
    newb[0x0C] = (uint8_t)crm_field;
  if (crm_chroma >= 0)
    newb[0x0D] = (uint8_t)crm_chroma;
  if (crm_fps >= 0) {
    uint32_t v = (uint32_t)crm_fps;
    newb[0] = (uint8_t)v;
    newb[1] = (uint8_t)(v >> 8);
    newb[2] = (uint8_t)(v >> 16);
    newb[3] = (uint8_t)(v >> 24);
  }
  if (crm_filefps >= 0) {
    uint32_t v = (uint32_t)crm_filefps;
    newb[4] = (uint8_t)v;
    newb[5] = (uint8_t)(v >> 8);
    newb[6] = (uint8_t)(v >> 16);
    newb[7] = (uint8_t)(v >> 24);
  }

  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end,
             "== write MOVIE_CONTROL_PARAM (800000CC) ==\n"
             "  before: Container=%d BitDepth=%d rawidx=%d moviesize=%d gop=%d "
             "quality=%d fps=%d filefps=%d\n"
             "  target: Container=%d BitDepth=%d rawidx=%d moviesize=%d gop=%d "
             "quality=%d fps=%d filefps=%d\n",
             (unsigned)cur[0x0A], (unsigned)cur[0x0E], (unsigned)cur[0x2C],
             (unsigned)cur[0x08], (unsigned)cur[0x09], (unsigned)cur[0x0B],
             (unsigned)((uint32_t)cur[0] | ((uint32_t)cur[1] << 8)),
             (unsigned)((uint32_t)cur[4] | ((uint32_t)cur[5] << 8)),
             crm_container, crm_bpp, crm_rawidx, crm_moviesize, crm_gop,
             crm_quality, crm_fps, crm_filefps);
  crm_append(&p, end, "  before raw52:");
  for (i = 0; i < 52; i++) {
    if ((i & 15) == 0)
      crm_append(&p, end, "\n   +%02X:", i & ~15);
    crm_append(&p, end, " %02X", (unsigned)cur[i]);
  }
  crm_append(&p, end, "\n  new raw52:");
  for (i = 0; i < 52; i++) {
    if ((i & 15) == 0)
      crm_append(&p, end, "\n   +%02X:", i & ~15);
    crm_append(&p, end, " %02X", (unsigned)newb[i]);
  }
  crm_append(&p, end, "\n");

  prop_request_change(0x800000CCu, newb, sizeof(newb));
  msleep(300);
  if (crm_force_row)
    crm_force_row_ram();

  memset(back, 0, sizeof(back));
  crm_append(
      &p, end, "  readback: %s",
      (crm_prop_get(0x800000CCu, back, sizeof(back), &blen) == 0 && blen == 52)
          ? "ok"
          : "failed");
  if (blen == 52) {
    crm_append(&p, end,
               " Container=%d BitDepth=%d rawidx=%d moviesize=%d gop=%d "
               "quality=%d fps=%d filefps=%d\n",
               (unsigned)back[0x0A], (unsigned)back[0x0E], (unsigned)back[0x2C],
               (unsigned)back[0x08], (unsigned)back[0x09], (unsigned)back[0x0B],
               (unsigned)((uint32_t)back[0] | ((uint32_t)back[1] << 8)),
               (unsigned)((uint32_t)back[4] | ((uint32_t)back[5] << 8)));
  } else {
    crm_append(&p, end, " (len=%d)\n", (unsigned)blen);
  }
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- force record row in RAM (no property write needed) ------------------- */
static int crm_do_force_row(void) {
  char *p, *end;
  uint32_t m;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  rc = crm_force_row_ram();
  m = rd32(0x82FCu);
  crm_append(&p, end,
             "== force MVR record row in RAM (rc=%d) ==\n"
             "  manager=0x%08X row kind(+37A)=%d bpp(+37E)=%d idx(+338)=%d\n",
             rc, (unsigned)m, (int)*(volatile uint8_t *)(uintptr_t)(m + 0x37au),
             (int)*(volatile uint8_t *)(uintptr_t)(m + 0x37eu),
             (int)rd32(m + 0x338u));
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

static int crm_do_mvr0_patch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  rc = crm_apply_mvr0_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== mvr0=6 patch (%s) rc=%d ==\n", crm_mvr0_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_mvr0_unpatch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  rc = crm_revert_mvr0_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== mvr0=6 unpatch (%s) rc=%d ==\n", crm_mvr0_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_mech_patch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  rc = crm_apply_mech_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== mechaless patch (%s) rc=%d ==\n", crm_patch_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_mech_unpatch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  rc = crm_revert_mech_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== mechaless unpatch (%s) rc=%d ==\n", crm_patch_note,
             rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_evlog_patch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  rc = crm_apply_evlog_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== evlog patch (%s) rc=%d ==\n", crm_evlog_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_evlog_unpatch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  rc = crm_revert_evlog_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== evlog unpatch (%s) rc=%d ==\n", crm_evlog_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_pool_patch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  rc = crm_apply_pool_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== pool-remap patch (%s) rc=%d ==\n", crm_pool_note, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_pool_unpatch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  rc = crm_revert_pool_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== pool-remap unpatch (%s) rc=%d ==\n", crm_pool_note,
             rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_armgate_patch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  rc = crm_apply_armgate_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== arm-gate patch (%s) rc=%d ==\n", crm_armgate_note,
             rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_armgate_unpatch(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  rc = crm_revert_armgate_patch();
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== arm-gate unpatch (%s) rc=%d ==\n", crm_armgate_note,
             rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return rc;
}

static int crm_do_force_mvrparam(void) {
  char *p, *end;
  int rc;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  rc = crm_mvrparam_set(crm_mvrparam0);
  crm_append(&p, end,
             "== set MVR param+0 = %d (mechaless=6) -> readback %d ==\n",
             crm_mvrparam0, rc);
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- rawmovie table (change-ack id 0x17 / manager+0x780) -------------------
 */
static void crm_build_rawmovie(uint8_t *t, uint32_t W, uint32_t H) {
  memset(t, 0, 208);
  put32le(t + 0x00, W + 32); /* total width  */
  put32le(t + 0x04, H + 16); /* total height */
  put32le(t + 0x08, 16);     /* crop left    */
  put32le(t + 0x0c, 8);      /* crop top     */
  put32le(t + 0x10, W + 15); /* crop right   */
  put32le(t + 0x14, H + 7);  /* crop bottom  */
  /* tails for idx 2,4,5,6,7 (block0 is selected by idx4) */
  put32le(t + 0xc0, crm_tail6 >= 0 ? (uint32_t)crm_tail6 : W / 4);
  put32le(t + 0xc4, crm_tail7 >= 0 ? (uint32_t)crm_tail7 : H / 4);
}

static int crm_do_write_table(void) {
  uint8_t t[208];
  uint32_t m, len = 0;
  char *p, *end;
  int i, prop_ok = 0, ram_ok = 0, match = 0;

  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  if (crm_outw < 320 || crm_outw > 8192 || crm_outh < 240 || crm_outh > 4320 ||
      (crm_tableidx & 7) != crm_tableidx)
    return -1;
  crm_build_rawmovie(t, (uint32_t)crm_outw, (uint32_t)crm_outh);

  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end,
             "== write rawmovie table: %dx%d -> block0, idx=%d ==\n"
             "  entry w0..w5: %d %d %d %d %d %d  tail C0/C4: %d %d\n",
             crm_outw, crm_outh, crm_tableidx, crm_outw + 32, crm_outh + 16, 16,
             8, crm_outw + 15, crm_outh + 7,
             crm_tail6 >= 0 ? crm_tail6 : crm_outw / 4,
             crm_tail7 >= 0 ? crm_tail7 : crm_outh / 4);

  {
    uint8_t tmp[208];
    if (crm_prop_get(0x17u, tmp, sizeof(tmp), &len) == 0 && len == 208) {
      prop_request_change(0x17u, t, 208);
      msleep(250);
      m = rd32(0x82FCu);
      if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0) {
        match = 1;
        for (i = 0; i < 6; i++)
          if (rd32(m + 0x780u + (uint32_t)i * 4) != get32le(t + i * 4)) {
            match = 0;
            break;
          }
      }
      prop_ok = match;
      crm_append(&p, end, "  prop 0x17 write sent (len=208), ack=%d\n", match);
    } else {
      crm_append(&p, end,
                 "  prop 0x17 unreadable/len!=208 (len=%d) -> direct RAM\n",
                 (int)len);
    }
  }

  m = rd32(0x82FCu);
  if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0) {
    if (!match) {
      volatile uint8_t *dst = (volatile uint8_t *)(uintptr_t)(m + 0x780u);
      for (i = 0; i < 208; i++)
        dst[i] = t[i];
      ram_ok = 1;
    }
    *(volatile uint32_t *)(uintptr_t)(m + 0x338u) = (uint32_t)crm_tableidx;
    crm_append(&p, end,
               "  manager=0x%08X block0=[%d %d %d %d %d %d] tails C0=%d C4=%d "
               "C8=%d CC=%d idx=%d (ram=%d prop=%d)\n",
               (unsigned)m, (int)rd32(m + 0x780), (int)rd32(m + 0x784),
               (int)rd32(m + 0x788), (int)rd32(m + 0x78c), (int)rd32(m + 0x790),
               (int)rd32(m + 0x794), (int)rd32(m + 0x840), (int)rd32(m + 0x844),
               (int)rd32(m + 0x848), (int)rd32(m + 0x84c), (int)rd32(m + 0x338),
               ram_ok, prop_ok);
  } else {
    crm_append(&p, end, "  manager unusable (0x%08X)\n", (unsigned)m);
  }
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- PROP_MECHALESS (0x80020061 -> manager+0x658) --------------------------
 */
static int crm_do_write_mech(void) {
  uint32_t m, len = 0, v = (uint32_t)crm_mechaless;
  uint8_t b[4];
  char *p, *end;

  if (crm_mechaless < 0)
    return -1;
  if (RECORDING)
    return -1;
  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== write PROP_MECHALESS (80020061) = %d ==\n", (int)v);
  if (crm_prop_get(0x80020061u, b, 4, &len) == 0 && len >= 4) {
    prop_request_change(0x80020061u, &v, 4);
    msleep(200);
    crm_append(&p, end, "  prop write sent (len=%d)\n", (int)len);
  } else {
    crm_append(&p, end, "  prop unreadable (len=%d) -> direct RAM\n", (int)len);
  }
  m = rd32(0x82FCu);
  if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0) {
    *(volatile uint32_t *)(uintptr_t)(m + 0x658u) = v;
    crm_append(&p, end, "  manager+0x658=%d\n", (int)rd32(m + 0x658));
  }
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- LvEncodeController raw flag ([*(0x8E60)+0x6C] bit0) -------------------
 */
static int crm_do_lvraw(void) {
  uint32_t ctrl = rd32(0x8E60u);
  char *p, *end;
  uint8_t old;

  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== set LvEncodeController raw flag ==\n");
  if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0) {
    volatile uint8_t *b = (volatile uint8_t *)(uintptr_t)(ctrl + 0x6c);
    old = *b;
    *b = (uint8_t)(old | 1u);
    crm_append(&p, end, "  ctrl=0x%08X rawflag(+6C) 0x%02X -> 0x%02X\n",
               (unsigned)ctrl, (unsigned)old, (unsigned)*b);
  } else {
    crm_append(&p, end, "  ctrl *(0x8E60)=0x%08X not ready\n", (unsigned)ctrl);
  }
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- LvEncodeController raw arm ([*(0x8E60)+0x18] = 1) ----------------------
 * Raw workers are gated by rawflag bit0 && [ctrl+24]!=0; worker 0xE0A9E7B4
 * needs [ctrl+8]!=0, worker 0xE0A9E706 needs [ctrl+8]==0.  Arm fn 0xE0A9E032
 * sets [ctrl+0x18]=1 (natural arm is gated by state 0xE0773E04(1)); we write
 * it directly in RAM before REC. */
static int crm_do_arm(void) {
  uint32_t ctrl = rd32(0x8E60u);
  char *p, *end;
  uint32_t old;

  p = crm_buf;
  end = crm_buf + sizeof(crm_buf);
  crm_append(&p, end, "== arm LvEncodeController raw (st+18=1) ==\n");
  if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0) {
    old = rd32(ctrl + 0x18u);
    *(volatile uint32_t *)(uintptr_t)(ctrl + 0x18u) = 1u;
    crm_append(&p, end,
               "  ctrl=0x%08X st(+18) %d -> %d st(+8)=%d rawflag=0x%02X\n",
               (unsigned)ctrl, (int)old, (int)rd32(ctrl + 0x18u),
               (int)rd32(ctrl + 0x8u),
               (unsigned)*(volatile uint8_t *)(uintptr_t)(ctrl + 0x6cu));
    if (crm_lv_stop) {
      uint32_t old8 = rd32(ctrl + 0x8u);
      *(volatile uint32_t *)(uintptr_t)(ctrl + 0x8u) = 0u;
      crm_append(&p, end,
                 "  lv_stop: st(+8) %d -> %d (raw worker 0xE0A9E706 path)\n",
                 (int)old8, (int)rd32(ctrl + 0x8u));
    }
  } else {
    crm_append(&p, end, "  ctrl *(0x8E60)=0x%08X not ready\n", (unsigned)ctrl);
  }
  crm_log_line(crm_buf);
  crm_dump_status();
  return 0;
}

/* --- REC hang watchdog (sec. 61/64) ----------------------------------------
 * Test #5: with pool-remap 12->10 + 20->11 at boot and FULL SETUP, pressing REC
 * froze the camera; no CRASH/CRDM was written.  Started from the FULL SETUP
 * menu action (task_create from MODULE_INIT is unsafe).  Logs a tiny heartbeat
 * (~1 per 2 s; window 30 s, extended to 90 s while activity lasts) with MVR
 * row/rawflag/ctx/ck/edw AND Pool 10/11 used/capacity (proves the allocs
 * succeeded even without any DM log).  No dmstop/dumpf/dmstart here: the menu
 * item itself refuses when RECORDING || movie LV. */
static int crm_quiet_active;
static volatile int crm_hang_run;
static volatile int crm_hang_alive;
static char crm_hang_buf[512];

static void crm_append_dm_sub(char **pp, char *end, const char *kind,
                              uint32_t ring, uint32_t sub_idx,
                              uint32_t max_entries) {
  uint32_t sub = ring + 8u + sub_idx * 60u;
  uint32_t buf_ofs = rd32(sub + 0u);
  uint32_t cap = rd32(sub + 8u);
  uint32_t start = rd32(sub + 12u);
  uint32_t cnt = rd32(sub + 16u);
  uint32_t base, n, i;
  crm_append(pp, end, "=== %s sub%d cap=%d start=%d cnt=%d ===\n", kind,
             (int)sub_idx, (int)cap, (int)start, (int)cnt);
  if (cap == 0u || cap > 32768u || cnt == 0u || buf_ofs >= 0x10000000u)
    return;
  base = ring + buf_ofs;
  if (base < 0x1000u || base + cap * 80u >= 0x40000000u)
    return;
  n = cnt;
  if (n > cap)
    n = cap;
  if (n > max_entries)
    n = max_entries;
  for (i = cnt - n; i < cnt; i++) {
    uint32_t slot = base + ((start + i) % cap) * 80u;
    uint32_t seq = rd32(slot + 0u);
    uint32_t ts_us = rd32(slot + 4u);
    uint8_t cls = *(volatile uint8_t *)(uintptr_t)(slot + 9u);
    uint8_t lvl = *(volatile uint8_t *)(uintptr_t)(slot + 10u);
    char msg[72];
    int k;
    if (seq == 0u)
      continue;
    for (k = 0; k < 69; k++) {
      uint8_t c = *(volatile uint8_t *)(uintptr_t)(slot + 11u + (uint32_t)k);
      if (c == 0u)
        break;
      msg[k] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : ' ';
    }
    msg[k] = '\0';
    crm_append(pp, end, "%d: %d.%03d c=%d l=%d %s\n", (int)seq,
               (int)(ts_us / 1000u), (int)(ts_us % 1000u), (int)cls, (int)lvl,
               msg);
  }
}

static void crm_sample_buf(uint32_t base, uint32_t *nz, uint32_t *sm);

static uint32_t crm_get_bayer_arr(uint32_t edw0, uint32_t *work_out,
                                  uint32_t *num_out) {
  uint32_t work, num, arr;
  if (!(edw0 > 0x1000u && edw0 < 0x40000000u && (edw0 & 3u) == 0u))
    return 0u;
  work = rd32(edw0 + 0x2FF3Cu);
  if (!(work > 0x1000u && work < 0x40000000u && (work & 3u) == 0u))
    return 0u;
  num = rd32(work + 0x2Cu);
  arr = rd32(work + 0x48u);
  if (work_out)
    *work_out = work;
  if (num_out)
    *num_out = num;
  return (arr > 0x1000u && arr < 0x40000000u && (arr & 3u) == 0u) ? arr : 0u;
}

static int crm_dump_dm_ram(const char *path, int first_sub) {
  uint32_t dm_obj = rd32(0x00004D80u);
  uint32_t ring, isr_ring;
  static char out[32768];
  char *p, *end;
  FILE *f;
  int pass;
  size_t len;
  if (dm_obj < 0x1000u || dm_obj >= 0x40000000u || (dm_obj & 3u))
    return -1;
  ring = rd32(dm_obj + 16u); /* TASK ring */
  if (ring < 0x1000u || ring >= 0x40000000u || (ring & 3u))
    return -1;
  if (rd32(ring) != 0x4157554Bu)
    return -1;
  p = out;
  end = out + sizeof(out);
  crm_append(&p, end, "FAILVALS rem=%dK can=%dK pool=%08X raw=%08X/%08X/%08X\n",
             (int)(crm_fail_vals[0] >> 10), (int)(crm_fail_vals[1] >> 10),
             (unsigned)crm_fail_vals[2], (unsigned)crm_fail_vals[0],
             (unsigned)crm_fail_vals[1], (unsigned)crm_fail_vals[2]);
  if (crm_state_snap[0]) {
    crm_append(&p, end,
               "STATE ctrl=%08X st8=%d st18=%d s60=%d rawflag=%02X edw=%08X "
               "ck=%d p22=%dK\n",
               (unsigned)crm_state_snap[0], (int)crm_state_snap[1],
               (int)crm_state_snap[2], (int)crm_state_snap[3],
               (unsigned)(crm_state_snap[4] & 0xFFu),
               (unsigned)crm_state_snap[5], (int)crm_state_snap[6],
               (int)(crm_state_snap[7] >> 10));
  }
  {
    uint32_t ctrl = crm_state_snap[0];
    uint32_t g_cur = rd32(0x8E60u + 0x18u);
    uint32_t g_prv = rd32(0x8E60u + 0x1Cu);
    uint32_t fc_lo = rd32(0x8E60u + 0x40u);
    uint32_t fc_hi = rd32(0x8E60u + 0x44u);
    uint32_t s0_f = rd32(0x108C78u), s0_a = rd32(0x108C78u + 8u);
    uint32_t s1_f = rd32(0x108CA0u), s1_a = rd32(0x108CA0u + 8u);
    uint32_t c_st = 0u, exp_lo = 0u, exp_hi = 0u, lf_lo = 0u;
    uint32_t work = 0u, num = 0u, arr, i;
    if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0u) {
      c_st = rd32(ctrl + 0x0Cu);
      exp_lo = rd32(ctrl + 0x10u);
      exp_hi = rd32(ctrl + 0x14u);
      lf_lo = rd32(ctrl + 0x58u);
    }
    crm_append(&p, end,
               "LVENC cur=%d prv=%d fcnt=%d/%d c0C=%d exp=%d/%d lf=%d "
               "s0=%d:%08X s1=%d:%08X p0a=%d/%d/%d/%d/%d/%d/%d\n",
               (int)g_cur, (int)g_prv, (int)fc_lo, (int)fc_hi, (int)c_st,
               (int)exp_lo, (int)exp_hi, (int)lf_lo, (int)s0_f, (unsigned)s0_a,
               (int)s1_f, (unsigned)s1_a, (int)crm_p0a_ca21, (int)crm_p0a_ca13,
               (int)crm_p0a_ca3f, (int)crm_p0a_c9, (int)crm_p0a_sns,
               (int)crm_p0a_pri, (int)crm_p0a_oth);
    arr = crm_get_bayer_arr(crm_state_snap[5], &work, &num);
    if (work > 0x1000u && work < 0x40000000u && (work & 3u) == 0u) {
      crm_append(
          &p, end, "BAYER_HDR work=%08X num=%d arr=%08X widx=%d bs=%d/%d\n",
          (unsigned)work, (int)num, (unsigned)arr, (int)rd32(work + 0x28u),
          (int)rd32(work + 0xE60u), (int)rd32(work + 0xE64u));
      if (num > 0u && num <= 8u && arr) {
        for (i = 0u; i < num && i < 6u; i++) {
          uint32_t e = arr + i * 56u;
          uint32_t st = rd32(e + 0u), id = rd32(e + 4u);
          uint32_t a32 = rd32(e + 32u), base = rd32(e + 40u);
          uint32_t nz = 0xFFFFFFFFu, sm = 0u, nz2 = 0xFFFFFFFFu, sm2 = 0u;
          uint8_t hb[8] = {0, 0, 0, 0, 0, 0, 0, 0};
          crm_sample_buf(base, &nz, &sm);
          if (base > 0x1000u && base < 0x40000000u && (base & 3u) == 0u) {
            volatile uint8_t *ub =
                (volatile uint8_t *)(uintptr_t)(base | 0x40000000u);
            int k;
            crm_sample_buf(base | 0x40000000u, &nz2, &sm2);
            for (k = 0; k < 8; k++)
              hb[k] = ub[k];
          }
          crm_append(&p, end,
                     "BAYER[%d] st=%d id=%d a32=%08X base=%08X c=%d/%08X "
                     "u=%d/%08X hex=%02X%02X%02X%02X%02X%02X%02X%02X\n",
                     (int)i, (int)st, (int)id, (unsigned)a32, (unsigned)base,
                     (int)nz, (unsigned)sm, (int)nz2, (unsigned)sm2,
                     (unsigned)hb[0], (unsigned)hb[1], (unsigned)hb[2],
                     (unsigned)hb[3], (unsigned)hb[4], (unsigned)hb[5],
                     (unsigned)hb[6], (unsigned)hb[7]);
        }
      }
    }
  }
  {
    const char *amsg = get_assert_msg();
    if (amsg && amsg[0]) {
      crm_append(&p, end, "ASSERT:\n%s\n", amsg);
    }
  }
  crm_append(
      &p, end,
      "dm_obj=%08X ring=%08X en=%d task=%08X isr=%08X sub_t=%d sub_i=%d\n",
      (unsigned)dm_obj, (unsigned)ring, (int)rd32(dm_obj + 12u),
      (unsigned)rd32(dm_obj + 16u), (unsigned)rd32(dm_obj + 20u),
      (int)rd32(dm_obj + 40u), (int)rd32(dm_obj + 44u));
  /* Pool table: id -> CPool ptr, used(+4), cap(+8); slot = mgr+0x128+4*id */
  {
    uint32_t mgr = rd32(0x15D64u);
    if (mgr > 0x1000u && mgr < 0x2000000u && (mgr & 3u) == 0) {
      uint32_t id;
      for (id = 0; id < 28u; id++) {
        uint32_t pp = rd32(mgr + 0x128u + 4u * id);
        if (pp > 0x1000u && pp < 0x2000000u && (pp & 3u) == 0) {
          uint32_t used = rd32(pp + 4u), cap = rd32(pp + 8u);
          crm_append(&p, end, "POOL id=%d ptr=%08X used=%dK cap=%dK\n", (int)id,
                     (unsigned)pp, (int)(used >> 10), (int)(cap >> 10));
        }
      }
    }
  }
  /* Dump the MovieRecorder ring (sub1) first so a freeze mid-dump cannot hide
   * it. */
  for (pass = 0; pass < 2; pass++) {
    uint32_t sub_idx = (uint32_t)((pass == 0) ? first_sub : (1 - first_sub));
    crm_append_dm_sub(&p, end, "TASK", ring, sub_idx, 150u);
  }
  isr_ring = rd32(dm_obj + 20u); /* ISR ring */
  if (isr_ring >= 0x1000u && isr_ring < 0x40000000u && (isr_ring & 3u) == 0u &&
      rd32(isr_ring) == 0x4157554Bu) {
    crm_append_dm_sub(&p, end, "ISR", isr_ring, 0u, 80u);
  }
  f = FIO_CreateFile(path);
  if (!f)
    return -1;
  len = (size_t)(p - out);
  FIO_WriteFile(f, out, len);
  FIO_CloseFile(f);
  return (int)len;
}

static void crm_lcd_pad_line(char *buf, int len, int width) {
  if (len > width)
    len = width;
  while (len < width)
    buf[len++] = ' ';
  buf[len] = '\0';
}

static void crm_lcd_draw_row(int row, uint32_t fg, const char *s) {
  static char lbuf[96];
  int len = 0;
  while (s[len] && len < 74) {
    char c = s[len];
    lbuf[len++] = (c >= 0x20u && c <= 0x7Eu) ? c : ' ';
  }
  crm_lcd_pad_line(lbuf, len, 74);
  bmp_printf(FONT(FONT_MONO_12, fg, COLOR_BLACK), 28, 10 + row * 14, "%s",
             lbuf);
}

static uint32_t crm_dm_sub_cnt(uint32_t ring, uint32_t sub_idx) {
  uint32_t sub;
  if (ring < 0x1000u || ring >= 0x40000000u || (ring & 3u))
    return 0u;
  if (rd32(ring) != 0x4157554Bu)
    return 0u;
  sub = ring + 8u + sub_idx * 60u;
  return rd32(sub + 16u);
}

static void crm_lcd_draw_dm_sub(int *row, int max_row, uint32_t fg,
                                const char *pfx, uint32_t ring,
                                uint32_t sub_idx, uint32_t max_show) {
  static char lbuf[96];
  uint32_t sub, buf_ofs, cap, start, cnt, base, show, i;
  if (ring < 0x1000u || ring >= 0x40000000u || (ring & 3u))
    return;
  if (rd32(ring) != 0x4157554Bu)
    return;
  sub = ring + 8u + sub_idx * 60u;
  buf_ofs = rd32(sub + 0u);
  cap = rd32(sub + 8u);
  start = rd32(sub + 12u);
  cnt = rd32(sub + 16u);
  if (cap == 0u || cap > 32768u || cnt == 0u || buf_ofs >= 0x10000000u)
    return;
  base = ring + buf_ofs;
  if (base < 0x1000u || base + cap * 80u >= 0x40000000u)
    return;
  show = cnt;
  if (show > cap)
    show = cap;
  if (show > max_show)
    show = max_show;
  for (i = cnt - show; i < cnt && *row < max_row; i++) {
    uint32_t slot = base + ((start + i) % cap) * 80u;
    uint32_t seq = rd32(slot + 0u);
    uint32_t ts_us = rd32(slot + 4u);
    uint8_t cls = *(volatile uint8_t *)(uintptr_t)(slot + 9u);
    uint8_t lvl = *(volatile uint8_t *)(uintptr_t)(slot + 10u);
    char msg[60];
    int k, n;
    if (seq == 0u)
      continue;
    for (k = 0; k < 56; k++) {
      uint8_t c = *(volatile uint8_t *)(uintptr_t)(slot + 11u + (uint32_t)k);
      if (c == 0u)
        break;
      msg[k] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : ' ';
    }
    msg[k] = '\0';
    n = snprintf(lbuf, sizeof(lbuf), "%s%d:%d.%03d c%d l%d %s", pfx, (int)seq,
                 (int)(ts_us / 1000u), (int)(ts_us % 1000u), (int)cls, (int)lvl,
                 msg);
    if (n > 0)
      crm_lcd_draw_row((*row)++, fg, lbuf);
  }
}

static int crm_has_sub(const char *hay, const char *needle) {
  int i, j;
  for (i = 0; hay[i]; i++) {
    for (j = 0; needle[j] && hay[i + j] == needle[j]; j++)
      ;
    if (!needle[j])
      return 1;
  }
  return 0;
}

static int crm_is_crm_cls(uint8_t cls) {
  return (cls == 33u || cls == 34u || cls == 63u || cls == 149u ||
          cls == 156u || cls == 203u || cls == 210u);
}

static int crm_dm_ring_bounds(uint32_t ring, uint32_t sub_idx,
                              uint32_t *cap_out, uint32_t *start_out,
                              uint32_t *cnt_out, uint32_t *base_out) {
  uint32_t sub, buf_ofs, cap, start, cnt, base;
  if (ring < 0x1000u || ring >= 0x40000000u || (ring & 3u))
    return 0;
  if (rd32(ring) != 0x4157554Bu)
    return 0;
  sub = ring + 8u + sub_idx * 60u;
  buf_ofs = rd32(sub + 0u);
  cap = rd32(sub + 8u);
  start = rd32(sub + 12u);
  cnt = rd32(sub + 16u);
  if (cap == 0u || cap > 32768u || cnt == 0u || buf_ofs >= 0x10000000u)
    return 0;
  base = ring + buf_ofs;
  if (base < 0x1000u || base + cap * 80u >= 0x40000000u)
    return 0;
  *cap_out = cap;
  *start_out = start;
  *cnt_out = cnt;
  *base_out = base;
  return 1;
}

static void crm_dm_read_msg(uint32_t slot, char *msg, int cap_len) {
  int k;
  for (k = 0; k < cap_len - 1; k++) {
    uint8_t c = *(volatile uint8_t *)(uintptr_t)(slot + 11u + (uint32_t)k);
    if (c == 0u)
      break;
    msg[k] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : ' ';
  }
  msg[k] = '\0';
}

static void crm_lcd_scan_dm_counts(uint32_t task_ring, int *c_se, int *c_ce,
                                   int *c_we, int *c_ws, int *c_gb, int *c_al,
                                   int *c_bf, int *c_ec, int *c_bw, int *c_cr3,
                                   int *c_af) {
  uint32_t sub_idx;
  *c_se = *c_ce = *c_we = *c_ws = *c_gb = *c_al = *c_bf = 0;
  *c_ec = *c_bw = *c_cr3 = *c_af = 0;
  for (sub_idx = 0u; sub_idx < 2u; sub_idx++) {
    uint32_t cap, start, cnt, base, show, i;
    if (!crm_dm_ring_bounds(task_ring, sub_idx, &cap, &start, &cnt, &base))
      continue;
    show = (cnt > cap) ? cap : cnt;
    if (show > 600u)
      show = 600u;
    for (i = cnt - show; i < cnt; i++) {
      uint32_t slot = base + ((start + i) % cap) * 80u;
      char msg[60];
      if (rd32(slot + 0u) == 0u)
        continue;
      crm_dm_read_msg(slot, msg, 57);
      if (crm_has_sub(msg, "send StartRawEncode"))
        (*c_se)++;
      if (crm_has_sub(msg, "cannot StartRawEncode"))
        (*c_ce)++;
      if (crm_has_sub(msg, "Waiting For Exposure"))
        (*c_we)++;
      if (crm_has_sub(msg, "Wait StartExposure"))
        (*c_ws)++;
      if (crm_has_sub(msg, "GetRawMovieBuffer"))
        (*c_gb)++;
      if (crm_has_sub(msg, "Algs") || crm_has_sub(msg, "algs") ||
          crm_has_sub(msg, "Sitter"))
        (*c_al)++;
      if (crm_has_sub(msg, "bayer full"))
        (*c_bf)++;
      if (crm_has_sub(msg, "AlgsEncCompCBR"))
        (*c_ec)++;
      if (crm_has_sub(msg, "BufferWriteComplete"))
        (*c_bw)++;
      if (crm_has_sub(msg, "MVR_GetInputBufferCR3"))
        (*c_cr3)++;
      if (crm_has_sub(msg, "I:%llx"))
        (*c_af)++;
    }
  }
}

static int crm_lcd_draw_dm_filtered(int *row, int max_row, uint32_t fg,
                                    const char *pfx, uint32_t ring,
                                    uint32_t sub_idx, uint32_t max_show,
                                    int crm_only) {
  static char lbuf[96];
  uint32_t cap, start, cnt, base, scan, i;
  uint32_t idxs[12];
  uint32_t matched = 0u, keep_cap, out_cnt, j;
  if (!crm_dm_ring_bounds(ring, sub_idx, &cap, &start, &cnt, &base))
    return 0;
  keep_cap = (max_show <= 12u) ? max_show : 12u;
  if (keep_cap == 0u)
    return 0;
  scan = (cnt > cap) ? cap : cnt;
  if (scan > 400u)
    scan = 400u;
  for (i = cnt - scan; i < cnt; i++) {
    uint32_t slot = base + ((start + i) % cap) * 80u;
    uint8_t cls = *(volatile uint8_t *)(uintptr_t)(slot + 9u);
    if (rd32(slot + 0u) == 0u)
      continue;
    if (crm_only) {
      if (!crm_is_crm_cls(cls))
        continue;
    } else if (cls == 166u) {
      continue;
    }
    idxs[matched % keep_cap] = i;
    matched++;
  }
  out_cnt = (matched < keep_cap) ? matched : keep_cap;
  for (j = 0u; j < out_cnt && *row < max_row; j++) {
    uint32_t idx =
        idxs[((matched >= keep_cap) ? (matched - keep_cap + j) : j) % keep_cap];
    uint32_t slot = base + ((start + idx) % cap) * 80u;
    uint32_t seq = rd32(slot + 0u);
    uint32_t ts_us = rd32(slot + 4u);
    uint8_t cls = *(volatile uint8_t *)(uintptr_t)(slot + 9u);
    uint8_t lvl = *(volatile uint8_t *)(uintptr_t)(slot + 10u);
    char msg[60];
    int n;
    crm_dm_read_msg(slot, msg, 57);
    n = snprintf(lbuf, sizeof(lbuf), "%s%d:%d.%03d c%d l%d %s", pfx, (int)seq,
                 (int)(ts_us / 1000u), (int)(ts_us % 1000u), (int)cls, (int)lvl,
                 msg);
    if (n > 0)
      crm_lcd_draw_row((*row)++, fg, lbuf);
  }
  return (int)out_cnt;
}

static void crm_sample_bayer_slot(uint32_t arr, uint32_t idx,
                                  uint32_t *base_out, uint32_t *nz_out,
                                  uint32_t *sm_out, uint8_t hb[4]) {
  uint32_t base = rd32(arr + idx * 56u + 40u);
  int k;
  *base_out = base;
  *nz_out = 0xFFFFFFFFu;
  *sm_out = 0u;
  for (k = 0; k < 4; k++)
    hb[k] = 0u;
  if (base > 0x1000u && base < 0x40000000u && (base & 3u) == 0u) {
    volatile uint8_t *ub = (volatile uint8_t *)(uintptr_t)(base | 0x40000000u);
    crm_sample_buf(base | 0x40000000u, nz_out, sm_out);
    for (k = 0; k < 4; k++)
      hb[k] = ub[k];
  }
}

static void crm_lcd_draw_header(const char *why, uint32_t dm_en, uint32_t t_ms,
                                int *row) {
  static char lbuf[96];
  int n;
  uint32_t mgr = rd32(0x15D64u), pp10 = 0u, u10 = 0u, pp11 = 0u, u11 = 0u;
  uint32_t pp21 = 0u, u21 = 0u;
  if (mgr > 0x1000u && mgr < 0x2000000u && (mgr & 3u) == 0u) {
    pp10 = rd32(mgr + 0x150u);
    pp11 = rd32(mgr + 0x154u);
    pp21 = rd32(mgr + 0x17Cu);
  }
  if (pp10 > 0x1000u && pp10 < 0x2000000u && (pp10 & 3u) == 0u)
    u10 = rd32(pp10 + 4u);
  if (pp11 > 0x1000u && pp11 < 0x2000000u && (pp11 & 3u) == 0u)
    u11 = rd32(pp11 + 4u);
  if (pp21 > 0x1000u && pp21 < 0x2000000u && (pp21 & 3u) == 0u)
    u21 = rd32(pp21 + 4u);

  n = snprintf(lbuf, sizeof(lbuf),
               "CRM[%s] t=%dms en=%d p22=%dK p10=%dK p11=%dK p21=%dK",
               why ? why : "?", (int)t_ms, (int)dm_en,
               (int)(crm_state_snap[7] >> 10), (int)(u10 >> 10),
               (int)(u11 >> 10), (int)(u21 >> 10));
  crm_lcd_draw_row((*row)++, COLOR_YELLOW, (n > 0) ? lbuf : "CRM");

  n = snprintf(lbuf, sizeof(lbuf),
               "ST st8=%d st18=%d s60=%d rf=%02X edw=%08X ck=%d "
               "p0a=%d/%d/%d/%d F=%dK/%dK",
               (int)crm_state_snap[1], (int)crm_state_snap[2],
               (int)crm_state_snap[3], (unsigned)(crm_state_snap[4] & 0xFFu),
               (unsigned)crm_state_snap[5], (int)crm_state_snap[6],
               (int)crm_p0a_ca21, (int)crm_p0a_ca13, (int)crm_p0a_ca3f,
               (int)crm_p0a_c9, (int)(crm_fail_vals[0] >> 10),
               (int)(crm_fail_vals[1] >> 10));
  crm_lcd_draw_row((*row)++, COLOR_YELLOW, (n > 0) ? lbuf : "ST");
}

static void crm_lcd_draw_assert_lines(const char *amsg, int max_alines,
                                      int *row) {
  static char lbuf[96];
  const char *q = amsg;
  int alines = 0;
  while (*q && alines < max_alines) {
    int k = 0;
    while (*q == '\r' || *q == '\n')
      q++;
    if (!*q)
      break;
    while (*q && *q != '\n' && *q != '\r' && k < 74) {
      char c = *q++;
      lbuf[k++] = (c >= 0x20 && c <= 0x7E) ? c : ' ';
    }
    while (*q && *q != '\n')
      q++;
    lbuf[k] = '\0';
    crm_lcd_draw_row((*row)++, COLOR_RED, lbuf);
    alines++;
  }
}

/* Lightweight Zero-FIO LCD diagnostic overlay for the 5 ms loop: identical in
 * cost to Test #52/#53 (no heavy DM scans, no uncached Bayer reads). */
static void crm_lcd_dump_diag(const char *why, uint32_t dm_en, uint32_t t_ms,
                              int force_flush) {
  const char *amsg = get_assert_msg();
  int row = 0, lim;
  uint32_t dm_obj;

  crm_lcd_draw_header(why, dm_en, t_ms, &row);
  if (amsg && amsg[0])
    crm_lcd_draw_assert_lines(amsg, 5, &row);
  else
    crm_lcd_draw_row(row++, COLOR_WHITE, "ASSERT: (none)");

  dm_obj = rd32(0x00004D80u);
  if (dm_obj >= 0x1000u && dm_obj < 0x40000000u && (dm_obj & 3u) == 0u) {
    uint32_t task_ring = rd32(dm_obj + 16u);
    uint32_t isr_ring = rd32(dm_obj + 20u);
    uint32_t n_t1 = (amsg && amsg[0]) ? 5u : 7u;
    uint32_t n_t0 = (amsg && amsg[0]) ? 3u : 4u;
    lim = row + (int)n_t1;
    crm_lcd_draw_dm_sub(&row, lim, COLOR_WHITE, "T1:", task_ring, 1u, n_t1);
    lim = row + (int)n_t0;
    crm_lcd_draw_dm_sub(&row, lim, COLOR_GREEN1, "T0:", task_ring, 0u, n_t0);
    lim = row + 3;
    crm_lcd_draw_dm_sub(&row, lim, COLOR_CYAN, "I:", isr_ring, 0u, 3u);
  }
  while (row < 18)
    crm_lcd_draw_row(row++, COLOR_WHITE, "");
  if (force_flush)
    refresh_yuv_from_rgb();
}

static char crm_b0_snap[1024];
static char crm_b0_exp[768];

static void crm_b0_append(char *dst, int cap, int *pos, const char *line) {
  int n;
  if (!dst || !pos || !line || *pos < 0 || *pos >= cap - 1)
    return;
  n = snprintf(dst + *pos, (size_t)(cap - *pos), "%s\n", line);
  if (n > 0) {
    if (*pos + n >= cap)
      *pos = cap - 1;
    else
      *pos += n;
  }
}

static void crm_write_b0_log(void) {
  FILE *f;
  size_t len;
  if (!crm_b0_exp[0] && !crm_b0_snap[0])
    return;
  f = FIO_CreateFile("B:/ML/LOGS/CRM_B0.LOG");
  if (!f)
    return;
  if (crm_b0_exp[0]) {
    len = strlen(crm_b0_exp);
    if (len > 0)
      FIO_WriteFile(f, crm_b0_exp, (int)len);
  }
  if (crm_b0_snap[0] &&
      (!crm_b0_exp[0] || strcmp(crm_b0_snap, crm_b0_exp) != 0)) {
    len = strlen(crm_b0_snap);
    if (len > 0)
      FIO_WriteFile(f, crm_b0_snap, (int)len);
  }
  FIO_CloseFile(f);
}

/* One-shot Zero-FIO 21-row final report: called ONCE at P135+800ms, ASSERT,
 * END, or TMO (never inside the 5 ms loop). */
static void crm_lcd_show_final_report(const char *why, uint32_t dm_en,
                                      uint32_t t_ms) {
  static char lbuf[96];
  const char *amsg = get_assert_msg();
  int row = 0, n, lim;
  int sit_row = -1, sit_can = 0, d2_row = -1;
  int b0_pos = 0;
  uint32_t sit_ctx = 0u, b0_base = 0u;
  uint32_t dm_obj;

  crm_b0_snap[0] = '\0';
  n = snprintf(lbuf, sizeof(lbuf), "[%s] t=%dms dm=%d edw=%08X ck=%d",
               why ? why : "?", (int)t_ms, (int)dm_en,
               (unsigned)crm_state_snap[5], (int)crm_state_snap[6]);
  if (n > 0)
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos, lbuf);

  crm_lcd_draw_header(why, dm_en, t_ms, &row);

  {
    uint32_t ctrl = crm_state_snap[0];
    uint32_t g_cur = rd32(0x8E60u + 0x18u);
    uint32_t g_prv = rd32(0x8E60u + 0x1Cu);
    uint32_t fc = rd32(0x8E60u + 0x40u);
    uint32_t s0_f = rd32(0x108C78u), s0_a = rd32(0x108C78u + 8u);
    uint32_t s1_f = rd32(0x108CA0u), s1_a = rd32(0x108CA0u + 8u);
    uint32_t c0C = 0u, exp_lo = 0u, lf_lo = 0u;
    if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0u) {
      c0C = rd32(ctrl + 0x0Cu);
      exp_lo = rd32(ctrl + 0x10u);
      lf_lo = rd32(ctrl + 0x58u);
    }
    n = snprintf(
        lbuf, sizeof(lbuf),
        "LV cur=%d prv=%d fc=%d c0C=%d exp=%d lf=%d s0=%d:%08X s1=%d:%08X",
        (int)g_cur, (int)g_prv, (int)fc, (int)c0C, (int)exp_lo, (int)lf_lo,
        (int)s0_f, (unsigned)s0_a, (int)s1_f, (unsigned)s1_a);
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "LV");
    crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "LV");
  }

  {
    uint32_t work = 0u, num = 0u, arr, widx = 0u, bs_i = 0u, bs_u = 0u, i;
    char st_str[8] = "------";
    arr = crm_get_bayer_arr(crm_state_snap[5], &work, &num);
    if (work > 0x1000u && work < 0x40000000u && (work & 3u) == 0u) {
      widx = rd32(work + 0x28u);
      bs_i = rd32(work + 0xE60u);
      bs_u = rd32(work + 0xE64u);
    }
    if (arr && num > 0u) {
      for (i = 0u; i < 6u; i++) {
        if (i < num) {
          uint32_t st = rd32(arr + i * 56u);
          st_str[i] = (st <= 9u) ? (char)('0' + st) : '?';
        } else {
          st_str[i] = '-';
        }
      }
      st_str[6] = '\0';
    }
    if (arr && num > 0u) {
      uint32_t base0, nz0, sm0;
      uint8_t hb0[4];
      crm_sample_bayer_slot(arr, 0u, &base0, &nz0, &sm0, hb0);
      b0_base = base0;
      n = snprintf(lbuf, sizeof(lbuf),
                   "BY st=%s w=%d bs=%d/%d B0=%08X:%02X%02X%02X%02X u=%d/%X",
                   st_str, (int)widx, (int)bs_i, (int)bs_u, (unsigned)base0,
                   (unsigned)hb0[0], (unsigned)hb0[1], (unsigned)hb0[2],
                   (unsigned)hb0[3], (int)nz0, (unsigned)sm0);
    } else {
      n = snprintf(lbuf, sizeof(lbuf), "BY st=%s w=%d bs=%d/%d (no arr)",
                   st_str, (int)widx, (int)bs_i, (int)bs_u);
    }
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "BY");
    crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "BY");

    if (arr && num >= 3u) {
      uint32_t base1, nz1, sm1, base2, nz2, sm2;
      uint8_t hb1[4], hb2[4];
      crm_sample_bayer_slot(arr, 1u, &base1, &nz1, &sm1, hb1);
      crm_sample_bayer_slot(arr, 2u, &base2, &nz2, &sm2, hb2);
      n = snprintf(lbuf, sizeof(lbuf),
                   "B1=%08X:%02X%02X%02X%02X u=%d/%X B2=%02X%02X%02X%02X "
                   "u=%d/%X gC8=%08X",
                   (unsigned)base1, (unsigned)hb1[0], (unsigned)hb1[1],
                   (unsigned)hb1[2], (unsigned)hb1[3], (int)nz1, (unsigned)sm1,
                   (unsigned)hb2[0], (unsigned)hb2[1], (unsigned)hb2[2],
                   (unsigned)hb2[3], (int)nz2, (unsigned)sm2,
                   (unsigned)rd32(0x2BEC8u));
    } else {
      n = snprintf(lbuf, sizeof(lbuf),
                   "B1/B2 unavailable (g2BEC4=%08X g2BEC8=%08X)",
                   (unsigned)rd32(0x2BEC4u), (unsigned)rd32(0x2BEC8u));
    }
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "B1");
    crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "B1");
  }

  dm_obj = rd32(0x00004D80u);
  {
    int c_se = 0, c_ce = 0, c_we = 0, c_ws = 0, c_gb = 0, c_al = 0, c_bf = 0;
    int c_ec = 0, c_bw = 0, c_cr3 = 0, c_af = 0;
    if (amsg && amsg[0]) {
      crm_lcd_draw_assert_lines(amsg, 4, &row);
    } else if (dm_obj >= 0x1000u && dm_obj < 0x40000000u &&
               (dm_obj & 3u) == 0u) {
      crm_lcd_scan_dm_counts(rd32(dm_obj + 16u), &c_se, &c_ce, &c_we, &c_ws,
                             &c_gb, &c_al, &c_bf, &c_ec, &c_bw, &c_cr3, &c_af);
      n = snprintf(lbuf, sizeof(lbuf),
                   "DM se=%d ce=%d we=%d ws=%d gb=%d id=%d ec=%d bw=%d bf=%d "
                   "al=%d cr3=%d",
                   c_se, c_ce, c_we, c_ws, c_gb, c_af, c_ec, c_bw, c_bf, c_al,
                   c_cr3);
      crm_lcd_draw_row(row++, COLOR_GREEN1, (n > 0) ? lbuf : "DM");
    } else {
      crm_lcd_draw_row(row++, COLOR_WHITE, "ASSERT: (none)");
    }

    /* Sitter/CRaw MMIO is read ONLY AFTER the first LCD flush below, so a
     * bus fault on a gated CRaw block cannot lose the rest of the report.
     * Require an active encoder session (edw0 != 0) so we never probe a
     * clock-gated CRaw block when idle/after an earlier MP4 clip. */
    {
      sit_ctx = rd32(0x2BEC8u);
      sit_can = (crm_state_snap[5] != 0u) &&
                ((c_al > 0) || (sit_ctx > 0x1000u && sit_ctx < 0x40000000u &&
                                (sit_ctx & 3u) == 0u));
      if (sit_can) {
        sit_row = row;
        crm_lcd_draw_row(row++, COLOR_CYAN, "SIT=(MMIO after flush)");
      } else {
        n = snprintf(lbuf, sizeof(lbuf), "SIT=skip(al=%d edw=%d) gC8=%08X",
                     c_al, (crm_state_snap[5] != 0u) ? 1 : 0,
                     (unsigned)sit_ctx);
        crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "SIT");
      }
    }
  }

  {
    if (!crm_sr_probe_cfg && !crm_sr_bypass_cfg) {
      uint32_t g_6c = crm_gmt_6c();
      uint32_t slot_mb = rd32(CRM_RPU_SLOT_ADDR) >> 20;
      int bpool = crm_bayer_pool_id();
      n = snprintf(
          lbuf, sizeof(lbuf),
          "RP m=%d/%d ch=%d/%d/%d md=%d/%d 6c=%d sl=%dM p=%d IH=%d/%d",
          (int)rd32(0xF544u), (int)rd32(0xF548u),
          (int)rd32(CRM_RAWPRO_RAM + 0x04u), (int)rd32(CRM_RAWPRO_RAM + 0x08u),
          (int)rd32(CRM_RAWPRO_RAM + 0x0Cu), (int)rd32(CRM_RAWPRO_RAM + 0x18u),
          (int)rd32(CRM_RAWPRO_RAM + 0x1Cu), (int)g_6c, (int)slot_mb, bpool,
          (int)crm_israw_hits, (int)crm_israw_forced);
      crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                    (n > 0) ? lbuf : "RP");
      crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "RP");
    } else {
      n = snprintf(lbuf, sizeof(lbuf), "SR r0=%d m=%08X b=%08X a=%d IH=%d/%d",
                   (int)crm_sr_r0, (unsigned)crm_sr_mask, (unsigned)crm_sr_bit,
                   (int)crm_sr_assert, (int)crm_israw_hits,
                   (int)crm_israw_forced);
      crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                    (n > 0) ? lbuf : "SR");
      crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "SR");
    }
  }

  {
    uint32_t edw = crm_state_snap[5];
    uint32_t e4 = 0u, s128 = 0u, f110 = 0u, e30 = 0u, cb28 = 0u, sm = 0u;
    if (edw > 0x1000u && edw < 0x40000000u && (edw & 3u) == 0u) {
      e4 = rd32(edw + 0x04u);
      cb28 = rd32(edw + 0x28u);
      f110 = rd32(edw + 0x110u);
      s128 = rd32(edw + 0x128u);
      e30 = rd32(edw + 0x2FE30u);
    }
    sm = rd32(0x1392BCu + 0x10u);
    n = snprintf(lbuf, sizeof(lbuf),
                 "ED e4=%d s128=%d f110=%d e30=%d cb28=%08X sm=%d", (int)e4,
                 (int)s128, (int)f110, (int)e30, (unsigned)cb28, (int)sm);
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "ED");
    crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "ED");
  }

  if (crm_state_snap[5] != 0u) {
    d2_row = row;
    crm_lcd_draw_row(row++, COLOR_YELLOW, "D2=(MMIO after flush)");
  } else {
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  "D2=skip(edw=0)");
    crm_lcd_draw_row(row++, COLOR_YELLOW, "D2=skip(edw=0)");
  }

  {
    uint32_t m = rd32(0x82FCu);
    int m_ok = (m > 0x1000u && m < 0x40000000u && (m & 3u) == 0u);
    uint32_t co = m_ok ? rd32(m + 0x28u) : 0u;
    uint32_t mvr_q = m_ok ? rd32(m + 0x04u) : 0u;
    int st = -1, fn = -1, x3 = -1, d0 = -1, fe = -1, qcnt = -1;
    int sf = (int)(crm_se_enc_cnt ? crm_se_last_f : crm_sr_last_f);
    if (mvr_q > 0x1000u && mvr_q < 0x40000000u && (mvr_q & 3u) == 0u) {
      uint32_t mq_h = rd32(mvr_q + 0x10u);
      if (mq_h != 0u && (mq_h & 1u) == 0u) {
        typedef int (*mvr_mq_cnt_fn)(uint32_t, uint32_t *);
        uint32_t qn = 0u;
        int qrc = ((mvr_mq_cnt_fn)0xE083F5EDu)(mq_h, &qn);
        qcnt = (qrc == 0) ? (int)qn : -qrc;
      }
    }
    if (co > 0x1000u && co < 0x40000000u && (co & 3u) == 0u) {
      uint32_t so = rd32(co + 0x0Cu);
      if (so > 0x1000u && so < 0x40000000u && (so & 3u) == 0u)
        st = (int)rd32(so + 0x1Cu);
      fn = (int)rd32(co + 0x22A0u);
      x3 = (int)rd32(co + 0x23B8u);
      d0 = (int)rd32(co + 0x23D0u);
      fe = (int)rd32(co + 0x2368u);
    }
    n = snprintf(
        lbuf, sizeof(lbuf),
        "MVR st=%d fn=%d x3=%d d0=%d e=%d sr=%d se=%d cv=%d sf=%d q=%d yn=%d",
        st, fn, x3, d0, fe, (int)crm_sr_enc_cnt, (int)crm_se_enc_cnt,
        (int)crm_cv_enc_cnt, sf, qcnt, (int)crm_yuv_null_skip_cnt);
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "MVR");
    crm_lcd_draw_row(row++, COLOR_CYAN, (n > 0) ? lbuf : "MVR");
    if (mvr_q > 0x1000u && mvr_q < 0x40000000u && (mvr_q & 3u) == 0u) {
      uint32_t th = rd32(mvr_q + 0x0Cu);
      if (th != 0u && (th & 1u) == 0u) {
        typedef int (*mvr_task_info_fn)(uint32_t, uint32_t *);
        uint32_t tid = th >> 1;
        uint32_t attr[16];
        int trc;
        uint32_t ex_ptr = 0u;
        memset(attr, 0, sizeof(attr));
        trc = ((mvr_task_info_fn)0xE04FFA51u)(tid, attr);
        if (trc == 0) {
          uint32_t ts = attr[0];
          uint32_t wt = attr[5];
          uint32_t wo = attr[6];
          uint32_t stk = attr[7];
          uint32_t ssz = attr[8];
          uint32_t ctx = attr[12];
          uint32_t mpc = 0u, mlr = 0u, r0 = 0u, r1 = 0u;
          if (ctx > 0x1000u && ctx < 0x40000000u && (ctx & 3u) == 0u) {
            uint32_t sp = ctx + 0x40u;
            uint32_t lim_sp = (stk > 0x1000u && ssz > 0u && ssz <= 0x10000u &&
                               sp >= stk && sp < stk + ssz)
                                  ? (stk + ssz)
                                  : (sp + 0x180u);
            uint32_t p;
            int got = 0;
            if (lim_sp > sp + 0x200u)
              lim_sp = sp + 0x200u;
            mlr = rd32(ctx + 0x34u);
            mpc = rd32(ctx + 0x38u);
            for (p = sp; p < lim_sp && (got < 2 || !ex_ptr); p += 4u) {
              uint32_t w = rd32(p);
              if (!ex_ptr && w == 0xE02F67A1u && p >= sp + 4u)
                ex_ptr = rd32(p - 4u);
              if (got < 2 && w >= 0xE0000000u && w < 0xE2000000u &&
                  (w & 1u) != 0u && w != mlr) {
                if (got == 0)
                  r0 = w;
                else
                  r1 = w;
                got++;
              }
            }
          }
          n = snprintf(lbuf, sizeof(lbuf),
                       "MVT %X s=%d w=%X/%X pc=%08X lr=%08X %08X %08X",
                       (unsigned)tid, (int)ts, (unsigned)wt, (unsigned)wo,
                       (unsigned)mpc, (unsigned)mlr, (unsigned)r0,
                       (unsigned)r1);
        } else {
          n = snprintf(lbuf, sizeof(lbuf), "MVT %X rc=%d", (unsigned)tid, trc);
        }
        crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                      (n > 0) ? lbuf : "MVT");
        crm_lcd_draw_row(row++, COLOR_YELLOW, (n > 0) ? lbuf : "MVT");
        if (trc == 0 && ex_ptr != 0u) {
          if (ex_ptr > 0x1000u && ex_ptr < 0x40000000u && (ex_ptr & 3u) == 0u) {
            uint32_t ex_type = rd32(ex_ptr + 0x00u);
            uint32_t ex_regs = rd32(ex_ptr + 0x0Cu);
            if (ex_regs > 0x1000u && ex_regs < 0x40000000u &&
                (ex_regs & 3u) == 0u) {
              uint32_t er0 = rd32(ex_regs + 0x00u);
              uint32_t er1 = rd32(ex_regs + 0x04u);
              uint32_t er2 = rd32(ex_regs + 0x08u);
              uint32_t er3 = rd32(ex_regs + 0x0Cu);
              uint32_t esp = rd32(ex_regs + 0x34u);
              uint32_t elr = rd32(ex_regs + 0x38u);
              uint32_t epc = rd32(ex_regs + 0x3Cu);
              uint32_t dfsr = rd32(ex_regs + 0x4Cu);
              uint32_t ifsr = rd32(ex_regs + 0x50u);
              uint32_t dfar = rd32(ex_regs + 0x54u);
              uint32_t ifar = rd32(ex_regs + 0x58u);
              n = snprintf(lbuf, sizeof(lbuf),
                           "MEX t=%d pc=%08X lr=%08X df=%04X:%08X if=%04X:%08X",
                           (int)ex_type, (unsigned)epc, (unsigned)elr,
                           (unsigned)(dfsr & 0xFFFFu), (unsigned)dfar,
                           (unsigned)(ifsr & 0xFFFFu), (unsigned)ifar);
              crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                            (n > 0) ? lbuf : "MEX");
              crm_lcd_draw_row(row++, COLOR_YELLOW, (n > 0) ? lbuf : "MEX");
              n = snprintf(lbuf, sizeof(lbuf),
                           "MXR r0=%08X r1=%08X r2=%08X r3=%08X sp=%08X",
                           (unsigned)er0, (unsigned)er1, (unsigned)er2,
                           (unsigned)er3, (unsigned)esp);
              crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                            (n > 0) ? lbuf : "MXR");
              crm_lcd_draw_row(row++, COLOR_YELLOW, (n > 0) ? lbuf : "MXR");
            } else {
              n = snprintf(lbuf, sizeof(lbuf), "MEX ptr=%08X t=%d regs=%08X",
                           (unsigned)ex_ptr, (int)ex_type, (unsigned)ex_regs);
              crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                            (n > 0) ? lbuf : "MEX");
              crm_lcd_draw_row(row++, COLOR_YELLOW, (n > 0) ? lbuf : "MEX");
            }
          } else {
            n = snprintf(lbuf, sizeof(lbuf), "MEX bad=%08X", (unsigned)ex_ptr);
            crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                          (n > 0) ? lbuf : "MEX");
            crm_lcd_draw_row(row++, COLOR_YELLOW, (n > 0) ? lbuf : "MEX");
          }
        }
      }
    }
  }

  if (dm_obj >= 0x1000u && dm_obj < 0x40000000u && (dm_obj & 3u) == 0u) {
    uint32_t task_ring = rd32(dm_obj + 16u);
    uint32_t isr_ring = rd32(dm_obj + 20u);
    uint32_t n_crm =
        (amsg && amsg[0]) ? 2u : 4u; /* fit <=21 rows incl. SIT+ED+D2+MVR */
    int drawn;
    lim = row + (int)n_crm;
    drawn = crm_lcd_draw_dm_filtered(&row, lim, COLOR_WHITE, "C:", task_ring,
                                     1u, n_crm, 1);
    if (drawn == 0)
      crm_lcd_draw_dm_filtered(&row, lim, COLOR_WHITE, "T1:", task_ring, 1u,
                               n_crm, 0);
    lim = row + 2;
    crm_lcd_draw_dm_filtered(&row, lim, COLOR_GREEN1, "T0:", task_ring, 0u, 2u,
                             0);
    lim = row + 2;
    crm_lcd_draw_dm_sub(&row, lim, COLOR_CYAN, "I:", isr_ring, 0u, 2u);
  }
  while (row < 21)
    crm_lcd_draw_row(row++, COLOR_WHITE, "");
  bmp_printf(FONT(FONT_MONO_12, COLOR_GREEN1, COLOR_BLACK), 28, 306,
             "HUD READY (%s) - PHOTO LCD    ", why ? why : "?");
  refresh_yuv_from_rgb(); /* flush base report BEFORE touching Sitter/CRaw MMIO
                           */

  if (sit_can && sit_row >= 0) {
    n = snprintf(lbuf, sizeof(lbuf),
                 "SIT=%08X ctl=%08X CRW=%08X/%08X/%08X gC8=%08X",
                 (unsigned)rd32(0xD2710074u), (unsigned)rd32(0xD2711000u),
                 (unsigned)rd32(0xD2721000u), (unsigned)rd32(0xD2721008u),
                 (unsigned)rd32(0xD272101Cu), (unsigned)sit_ctx);
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "SIT");
    crm_lcd_draw_row(sit_row, COLOR_CYAN, (n > 0) ? lbuf : "SIT");
    refresh_yuv_from_rgb();
  }
  if (crm_state_snap[5] != 0u && d2_row >= 0) {
    uint32_t ch2 = rd32(CRM_RAWPRO_RAM + 0x0Cu);
    uint32_t dma_base = (ch2 >= 1u && ch2 <= 3u)
                            ? (0xD241C000u + (ch2 - 1u) * 0x100u)
                            : 0xD241C100u;
    uint32_t now2 = rd32(dma_base + 0xD8u);
    uint32_t sz2 =
        (b0_base > 0x1000u && now2 >= b0_base) ? (now2 - b0_base) : 0u;
    uint32_t hb2 = rd32(dma_base + 0x48u);
    uint32_t vl2 = rd32(dma_base + 0x4Cu) + 1u;
    uint32_t rp_idx = rd32(0x3C20Cu);
    uint32_t rp_exp = (rp_idx < 3u) ? rd32(0x181544u + 4u * rp_idx) : 0xFFu;
    uint32_t ef_h = rd32(0x3C20Cu + 0x18u);
    uint32_t ef_v =
        (ef_h < 64u) ? (rd32(0xD2402000u + 4u * ef_h) & 0xFFFFu) : 0xFFFFu;
    uint32_t mux2 =
        (ch2 >= 1u && ch2 <= 3u) ? rd32(0xD241E360u + (ch2 - 1u) * 4u) : 0u;
    uint32_t isp_c = rd32(0x17960u);
    uint32_t isp_w = rd32(0x17968u);
    n = snprintf(lbuf, sizeof(lbuf),
                 "D%d n=%08X sz=%X %dx%d ef=%X/%X m=%X WC=%X/%X", (int)ch2,
                 (unsigned)now2, (unsigned)sz2, (int)hb2, (int)vl2,
                 (unsigned)ef_v, (unsigned)rp_exp, (unsigned)mux2,
                 (unsigned)isp_w, (unsigned)isp_c);
    crm_b0_append(crm_b0_snap, (int)sizeof(crm_b0_snap), &b0_pos,
                  (n > 0) ? lbuf : "D?");
    crm_lcd_draw_row(d2_row, COLOR_YELLOW, (n > 0) ? lbuf : "D?");
    refresh_yuv_from_rgb();
  }
  if (crm_b0_exp[0] == '\0' && crm_state_snap[5] != 0u) {
    memcpy(crm_b0_exp, crm_b0_snap, sizeof(crm_b0_exp));
    crm_b0_exp[sizeof(crm_b0_exp) - 1] = '\0';
  }
}

static void crm_pool_summary(char *out, int cap) {
  static const int ids[] = {4, 5, 10, 11, 19, 21, 22, 25};
  uint32_t mgr = rd32(0x15D64u);
  int n = 0, i;
  n += snprintf(out + n, (size_t)(cap - n), "pl");
  for (i = 0; i < 8 && n < cap - 24; i++) {
    uint32_t pp = 0, u = 0, c = 0;
    if (mgr > 0x1000u && mgr < 0x2000000u && (mgr & 3u) == 0)
      pp = rd32(mgr + 0x128u + 4u * (uint32_t)ids[i]);
    if (pp > 0x1000u && pp < 0x2000000u && (pp & 3u) == 0) {
      u = rd32(pp + 4u);
      c = rd32(pp + 8u);
      n += snprintf(out + n, (size_t)(cap - n), " %d=%dK/%dK", ids[i],
                    (int)(u >> 10), (int)(c >> 10));
    } else {
      n += snprintf(out + n, (size_t)(cap - n), " %d=-", ids[i]);
    }
  }
}

static void crm_sample_buf(uint32_t base, uint32_t *nz, uint32_t *sm) {
  uint32_t j, n = 0, s = 0;
  uint8_t *p;
  if (!(base > 0x1000u && base < 0x80000000u && (base & 3u) == 0u)) {
    *nz = 0xFFFFFFFFu;
    *sm = 0;
    return;
  }
  p = (uint8_t *)(uintptr_t)base;
  for (j = 0; j < 256u; j++) {
    uint8_t v = p[j];
    if (v)
      n++;
    s += v;
  }
  for (j = 0x100000u; j < 0x100000u + 256u; j++) {
    uint8_t v = p[j];
    if (v)
      n++;
    s += v;
  }
  *nz = n;
  *sm = s;
}

static uint32_t mmrd(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }

/* Probe Algs/CRaw logger context: globals 0x2BEC4 (AlgsEnc table) & 0x2BEC8
 * (Algs ctx/logger), 0x46E4 (resource table).  Logger descriptor at ctx has
 * magic {0x44476B46,0x4C6F6731} (0xE0817C54): +0xc=size, +0x1c=write ofs,
 * buffer=desc+32 (0xE0817CD8). */
static void crm_probe_algs(char *out, int cap) {
  uint32_t b = rd32(0x2BEC4u), c = rd32(0x2BEC8u), g = rd32(0x46E4u);
  int k = 0, i;
  k += snprintf(out + k, (size_t)(cap - k),
                "ALGS g2BEC4=%08X g2BEC8=%08X g46E4=%08X", (unsigned)b,
                (unsigned)c, (unsigned)g);
  if (b > 0x1000u && b < 0x40000000u && (b & 3u) == 0u && k < cap - 90) {
    k += snprintf(out + k, (size_t)(cap - k), " |T:");
    for (i = 0; i < 8 && k < cap - 12; i++)
      k += snprintf(out + k, (size_t)(cap - k), " %08X",
                    (unsigned)rd32(b + 4u * (uint32_t)i));
  }
  if (c > 0x1000u && c < 0x40000000u && (c & 3u) == 0u && k < cap - 90) {
    k += snprintf(out + k, (size_t)(cap - k), " |C:");
    for (i = 0; i < 14 && k < cap - 12; i++)
      k += snprintf(out + k, (size_t)(cap - k), " %08X",
                    (unsigned)rd32(c + 4u * (uint32_t)i));
  }
}

/* Read codec HW blocks: Sitter/codec top 0xD2710xxx & CRaw core 0xD2721xxx.
 * Sitter version reg 0xD2710074 expected 0x107F0249 (see 0xE05F41C4). */
static void crm_probe_mmio(char *out, int cap) {
  snprintf(out, (size_t)cap,
           "MMIO SIT[0000=%08X 0074=%08X 1000=%08X 1004=%08X 1008=%08X "
           "1014=%08X 1030=%08X] "
           "CRAW[0000=%08X 0008=%08X 1000=%08X 1008=%08X 100C=%08X 101C=%08X "
           "1064=%08X]",
           (unsigned)mmrd(0xD2710000u), (unsigned)mmrd(0xD2710074u),
           (unsigned)mmrd(0xD2711000u), (unsigned)mmrd(0xD2711004u),
           (unsigned)mmrd(0xD2711008u), (unsigned)mmrd(0xD2711014u),
           (unsigned)mmrd(0xD2711030u), (unsigned)mmrd(0xD2720000u),
           (unsigned)mmrd(0xD2720008u), (unsigned)mmrd(0xD2721000u),
           (unsigned)mmrd(0xD2721008u), (unsigned)mmrd(0xD272100Cu),
           (unsigned)mmrd(0xD272101Cu), (unsigned)mmrd(0xD2721064u));
}

static void crm_probe_bayer(char *out, int cap, uint32_t edw0, int pass) {
  uint32_t work, num, arr, i;
  int k = 0;
  if (!(edw0 > 0x1000u && edw0 < 0x40000000u && (edw0 & 3u) == 0u))
    return;
  work = rd32(edw0 + 0x2f000u + 0xf3cu);
  if (!(work > 0x1000u && work < 0x40000000u && (work & 3u) == 0u))
    return;
  num = rd32(work + 0x2cu);
  arr = rd32(work + 0x48u);
  k += snprintf(out + k, (size_t)(cap - k),
                "BAYER p%d work=%08X num=%d arr=%08X", pass, (unsigned)work,
                (int)num, (unsigned)arr);
  if (num > 0u && num <= 8u && arr > 0x1000u && arr < 0x40000000u &&
      (arr & 3u) == 0u) {
    for (i = 0; i < num && i < 6u && k < cap - 52; i++) {
      uint32_t e = arr + i * 56u;
      uint32_t base = rd32(e + 40u);
      uint32_t nz, sm, nz2 = 0, sm2 = 0;
      crm_sample_buf(base, &nz, &sm);
      if (base > 0x1000u && base < 0x40000000u)
        crm_sample_buf(base | 0x40000000u, &nz2, &sm2);
      k += snprintf(out + k, (size_t)(cap - k),
                    " |B%d:%08X c=%d/%08X u=%d/%08X", (int)i, (unsigned)base,
                    (int)nz, (unsigned)sm, (int)nz2, (unsigned)sm2);
    }
  }
}

static void crm_hang_log(const char *s) {
  if (!crm_quiet_active)
    crm_log_line(s);
}
static void crm_hang_dump(void) {
  if (!crm_quiet_active)
    crm_dump_dm_ram("B:/ML/LOGS/CRMDM2.LOG", 1);
}

static int crm_sample_live_snap(uint32_t *dm_obj_out, uint32_t *dm_en_out,
                                const char **amsg_out, uint32_t *used22_out) {
  uint32_t m = rd32(0x82FCu);
  uint32_t ctrl = rd32(0x8E60u);
  int m_ok = (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0u);
  int ctrl_ok = (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0u);
  uint32_t co = m_ok ? rd32(m + 0x28u) : 0u;
  uint32_t c1 = m_ok ? rd32(m + 0x2Cu) : 0u;
  int co_ok = (co > 0x1000u && co < 0x2000000u && (co & 3u) == 0u);
  int c1_ok = (c1 > 0x1000u && c1 < 0x2000000u && (c1 & 3u) == 0u);
  uint32_t edw0 = co_ok ? rd32(co + 0x267Cu) : 0u;
  uint32_t edw1 = c1_ok ? rd32(c1 + 0x267Cu) : 0u;
  int ck0 = co_ok ? (int)rd32(co + 0x2A8u) : -1;
  uint32_t st18 = ctrl_ok ? rd32(ctrl + 0x18u) : 0u;
  uint32_t mgr = rd32(0x15D64u);
  uint32_t pp22 = (mgr > 0x1000u && mgr < 0x2000000u && (mgr & 3u) == 0u)
                      ? rd32(mgr + 0x180u)
                      : 0u;
  uint32_t used22 = (pp22 > 0x1000u && pp22 < 0x2000000u && (pp22 & 3u) == 0u)
                        ? rd32(pp22 + 4u)
                        : 0u;
  uint32_t dm_obj = rd32(0x00004D80u);
  uint32_t dm_en =
      (dm_obj > 0x1000u && dm_obj < 0x40000000u && (dm_obj & 3u) == 0u)
          ? rd32(dm_obj + 12u)
          : 1u;

  crm_state_snap[0] = ctrl;
  if (ctrl_ok) {
    crm_state_snap[1] = rd32(ctrl + 0x08u);
    crm_state_snap[2] = st18;
    crm_state_snap[3] = rd32(ctrl + 0x60u);
    crm_state_snap[4] = *(volatile uint8_t *)(uintptr_t)(ctrl + 0x6Cu);
  }
  crm_state_snap[5] = edw0;
  crm_state_snap[6] = (uint32_t)ck0;
  crm_state_snap[7] = used22;
  *dm_obj_out = dm_obj;
  *dm_en_out = dm_en;
  *amsg_out = get_assert_msg();
  *used22_out = used22;
  return (RECORDING || edw0 != 0u || edw1 != 0u || st18 != 0u ||
          crm_sr_enc_cnt != 0u || crm_cv_enc_cnt != 0u ||
          crm_yuv_null_skip_cnt != 0u)
             ? 1
             : 0;
}

static void crm_hang_task(void) {
  int n, rec, rec_seen = 0, rec_n = 0, act, act_seen = 0, ended = 0,
              dump_done = 0;
  int act_n = 0;
  int max_n = 1800;
  int no_act_limit = 600;
  char *p, *end;
  uint32_t m, co, c1, ctrl, edw0, edw1, ew0, ew1, ew2, ew3;
  int rk, rb, ri, rf, rs8, rs18, rs60, ck0, ck1;
  int m_ok, ctrl_ok;
  uint32_t im, p10, p11, u10, c10, u11, c11;

  crm_hang_alive = 1;
  crm_quiet_active = crm_quiet_cfg;
  crm_state_snap[0] = 0u;
  /* On R8 ML's RECORDING depends on PROP_SHOOTING_TYPE==4 (PROP_MVR_REC_START
   * handlers are denied in property_whitelist.h); CRM raw REC may not set it,
   * so 'activity' is also tracked from MVR ctx/EDW (ck0/ck1/edw0/edw1 != 0).
   * If activity persists >=8 s (normal REC test is 2-3 s => this means hang),
   * dump the Canon DM ring once (dmstop/dumpf/dmstart): at that point the
   * camera is already frozen, so the menu-item guard is moot and the DM log
   * (StartEncCRM / MVR_GetInputBufferCRM / CrxWriteCBR / CRXW ...) is our only
   * direct evidence of whether sensor frames reach the encoder.  Keep normal
   * recordings >8 s with crm.hangwatch=0. */
  crm_hang_log("== hang-watch start (heartbeat ~2s; window 30s, extended to "
               "90s while active) ==\n");

  if (crm_quiet_cfg == 2) {
    /* Pure Zero-FIO Live LCD HUD: render WAIT immediately when ML menu closes
     * (up to 60 s at 50 ms), switch to 100 Hz live updates (up to 10 s at 10
     * ms) as soon as REC/assert starts with ZERO FIO calls during recording,
     * and write CRMDM2.LOG only after assert or clean REC end. */
    uint32_t t0_ms = get_ms_clock();
    uint32_t dm_obj2 = 0u, dm_en = 1u, used22 = 0u;
    const char *amsg = NULL;
    int wi, wj, enter_act = 0;

    for (wi = 0; wi < 1200 && crm_hang_run; wi++) { /* up to 60 s at 50 ms */
      act = crm_sample_live_snap(&dm_obj2, &dm_en, &amsg, &used22);
      if (act || dm_en == 0u || (amsg && amsg[0])) {
        enter_act = 1;
        break;
      }
      if (!gui_menu_shown())
        crm_lcd_dump_diag("WAIT", dm_en, get_ms_clock() - t0_ms, 0);
      msleep(50);
    }

    if (enter_act) {
      uint32_t act_t0 = get_ms_clock(), p135_t0 = 0u;
      int end_streak = 0, any_dumped = 0, exp_shown = 0, t2s_dumped = 0;

      crm_b0_exp[0] = '\0';
      crm_b0_snap[0] = '\0';

      for (wj = 0; wj < 1500 && crm_hang_run;
           wj++) { /* up to 30 s; silent during active REC */
        uint32_t ctrlv = 0u, s60v = 0u;
        const char *why;

        act = crm_sample_live_snap(&dm_obj2, &dm_en, &amsg, &used22);
        ctrlv = rd32(0x8E60u);
        if (ctrlv > 0x1000u && ctrlv < 0x2000000u && (ctrlv & 3u) == 0u)
          s60v = rd32(ctrlv + 0x60u);
        if (used22 >= 135u * 1024u * 1024u && p135_t0 == 0u)
          p135_t0 = get_ms_clock();
        why = (dm_en == 0u)
                  ? "DM0"
                  : ((amsg && amsg[0])
                         ? "AMSG"
                         : ((used22 >= 135u * 1024u * 1024u)
                                ? "P135"
                                : ((used22 >= 45u * 1024u * 1024u) ? "P45"
                                                                   : "ACT")));
        if (wj >= 30 && !act && dm_en != 0u && (!amsg || !amsg[0]))
          end_streak++;
        else
          end_streak = 0;

        if (dm_en == 0u || (amsg && amsg[0])) {
          crm_lcd_show_final_report(why, dm_en, get_ms_clock() - act_t0);
          crm_write_b0_log();
          crm_dump_dm_ram("B:/ML/LOGS/CRMDM2.LOG", 1);
          any_dumped = 1;
          break;
        } else if (end_streak >= 20) {
          crm_lcd_show_final_report("END", dm_en, get_ms_clock() - act_t0);
          crm_write_b0_log();
          crm_dump_dm_ram("B:/ML/LOGS/CRMDM2.LOG", 1);
          any_dumped = 1;
          break;
        } else if (!exp_shown &&
                   ((crm_cv_enc_cnt != 0u &&
                     (get_ms_clock() - act_t0) >= 300u) ||
                    (s60v != 0u && (get_ms_clock() - act_t0) >= 400u) ||
                    (get_ms_clock() - act_t0) >= 500u)) {
          /* Stay completely silent during active REC (zero bmp_printf /
           * refresh_yuv_from_rgb CPU contention); take a single snapshot once
           * REC has had time to run past file creation. */
          crm_lcd_show_final_report(crm_cv_enc_cnt ? "CV"
                                                   : (s60v ? "EXP" : "TIME"),
                                    dm_en, get_ms_clock() - act_t0);
          exp_shown = 1;
          any_dumped = 1;
        } else if (exp_shown && !t2s_dumped &&
                   (get_ms_clock() - act_t0) >= 1500u) {
          uint32_t m_mvr = rd32(0x15ACCu);
          uint32_t co_mvr =
              (m_mvr > 0x1000u && m_mvr < 0x40000000u && (m_mvr & 3u) == 0u)
                  ? rd32(m_mvr + 0x28u)
                  : 0u;
          uint32_t fn_mvr =
              (co_mvr > 0x1000u && co_mvr < 0x40000000u && (co_mvr & 3u) == 0u)
                  ? rd32(co_mvr + 0x23B4u)
                  : 0u;
          uint32_t edw0 = crm_state_snap[5];
          uint32_t e30v =
              (edw0 > 0x1000u && edw0 < 0x40000000u && (edw0 & 3u) == 0u)
                  ? rd32(edw0 + 0x2FE30u)
                  : 0u;
          if (fn_mvr == 0u || e30v == 0u) {
            crm_lcd_show_final_report("T15", dm_en, get_ms_clock() - act_t0);
            crm_write_b0_log();
            crm_dump_dm_ram("B:/ML/LOGS/CRMDM2.LOG", 1);
            t2s_dumped = 1;
          }
        }
        msleep(exp_shown ? 50 : 20);
      }
      if (!any_dumped)
        crm_lcd_show_final_report("TMO", dm_en, get_ms_clock() - act_t0);
    }
    crm_quiet_active = 0;
    crm_hang_alive = 0;
    crm_hang_run = 0;
    return;
  }

  for (n = 1; crm_hang_run && n <= max_n; n++) {
    m = rd32(0x82FCu);
    ctrl = rd32(0x8E60u);
    m_ok = (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0);
    ctrl_ok = (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0);
    co = m_ok ? rd32(m + 0x28u) : 0;
    c1 = m_ok ? rd32(m + 0x2cu) : 0;
    rk = m_ok ? (int)*(volatile uint8_t *)(uintptr_t)(m + 0x37au) : -1;
    rb = m_ok ? (int)*(volatile uint8_t *)(uintptr_t)(m + 0x37eu) : -1;
    ri = m_ok ? (int)rd32(m + 0x338u) : -1;
    rf = ctrl_ok ? (int)*(volatile uint8_t *)(uintptr_t)(ctrl + 0x6cu) : -1;
    rs8 = ctrl_ok ? (int)rd32(ctrl + 0x08u) : -1;
    rs18 = ctrl_ok ? (int)rd32(ctrl + 0x18u) : -1;
    rs60 = ctrl_ok ? (int)rd32(ctrl + 0x60u) : -1;
    edw0 = (co > 0x1000u && co < 0x2000000u && (co & 3u) == 0)
               ? rd32(co + 0x267cu)
               : 0;
    edw1 = (c1 > 0x1000u && c1 < 0x2000000u && (c1 & 3u) == 0)
               ? rd32(c1 + 0x267cu)
               : 0;
    ck0 = (co > 0x1000u && co < 0x2000000u && (co & 3u) == 0)
              ? (int)rd32(co + 0x2a8u)
              : -1;
    ck1 = (c1 > 0x1000u && c1 < 0x2000000u && (c1 & 3u) == 0)
              ? (int)rd32(c1 + 0x2a8u)
              : -1;
    /* IBusMem pool usage: manager = *(0x15D64); Pool10 = mgr+0x150, Pool11
     * = mgr+0x154; CPool: +4 = used offset (bytes), +8 = capacity (bytes).
     */
    im = rd32(0x15D64u);
    p10 = p11 = 0;
    if (im > 0x1000u && im < 0x2000000u && (im & 3u) == 0) {
      p10 = rd32(im + 0x150u);
      p11 = rd32(im + 0x154u);
    }
    u10 = (p10 > 0x1000u && p10 < 0x2000000u && (p10 & 3u) == 0)
              ? rd32(p10 + 4u)
              : 0;
    c10 = (p10 > 0x1000u && p10 < 0x2000000u && (p10 & 3u) == 0)
              ? rd32(p10 + 8u)
              : 0;
    u11 = (p11 > 0x1000u && p11 < 0x2000000u && (p11 & 3u) == 0)
              ? rd32(p11 + 4u)
              : 0;
    c11 = (p11 > 0x1000u && p11 < 0x2000000u && (p11 & 3u) == 0)
              ? rd32(p11 + 8u)
              : 0;
    ew0 = ew1 = ew2 = ew3 = 0;
    if (edw0 > 0x1000u && edw0 < 0x40000000u && (edw0 & 3u) == 0) {
      ew0 = rd32(edw0);
      ew1 = rd32(edw0 + 4u);
      ew2 = rd32(edw0 + 8u);
      ew3 = rd32(edw0 + 12u);
    }
    rec = RECORDING ? 1 : 0;
    act = (rec || edw0 != 0u || edw1 != 0u || ck0 > 0 || ck1 > 0) ? 1 : 0;
    act_n = act ? act_n + 1 : 0;

    if (act && !act_seen) {
      act_seen = 1;
      p = crm_hang_buf;
      end = crm_hang_buf + sizeof(crm_hang_buf);
      crm_append(
          &p, end,
          "== hang-watch: ACTIVITY start t=%d rec=%d row=%02X/%02X/idx=%d "
          "rawflag=%02X st8=%d st18=%d s60=%d ctx=%08X/%08X ctrl=%08X "
          "ck=%d/%d "
          "edw=%08X/%08X e=%08X,%08X,%08X,%08X p10=%dK/%dK p11=%dK/%dK "
          "==\n",
          get_seconds_clock(), rec, (unsigned)(rk & 0xFF),
          (unsigned)(rb & 0xFF), ri, (unsigned)(rf & 0xFF), rs8, rs18, rs60,
          (unsigned)co, (unsigned)c1, (unsigned)ctrl, ck0, ck1, (unsigned)edw0,
          (unsigned)edw1, (unsigned)ew0, (unsigned)ew1, (unsigned)ew2,
          (unsigned)ew3, (int)(u10 >> 10), (int)(c10 >> 10), (int)(u11 >> 10),
          (int)(c11 >> 10));
      crm_hang_log(crm_hang_buf);
      if (crm_crash_rec_cfg && !dump_done) {
        char bs[420];
        dump_done = 1;
        msleep(30);
        crm_hang_dump();
        crm_probe_mmio(bs, (int)sizeof(bs));
        snprintf(crm_hang_buf, sizeof(crm_hang_buf), "== hang-watch %s ==\n",
                 bs);
        crm_hang_log(crm_hang_buf);
        crm_probe_algs(bs, (int)sizeof(bs));
        snprintf(crm_hang_buf, sizeof(crm_hang_buf), "== hang-watch %s ==\n",
                 bs);
        crm_hang_log(crm_hang_buf);
        bs[0] = 0;
        crm_probe_bayer(bs, (int)sizeof(bs), edw0, 1);
        if (bs[0]) {
          snprintf(crm_hang_buf, sizeof(crm_hang_buf), "== hang-watch %s ==\n",
                   bs);
          crm_hang_log(crm_hang_buf);
        }
        msleep(25);
        crm_hang_dump();
        bs[0] = 0;
        crm_probe_bayer(bs, (int)sizeof(bs), edw0, 2);
        if (bs[0]) {
          snprintf(crm_hang_buf, sizeof(crm_hang_buf), "== hang-watch %s ==\n",
                   bs);
          crm_hang_log(crm_hang_buf);
        }
        msleep(25);
        crm_hang_dump();
        bs[0] = 0;
        crm_probe_bayer(bs, (int)sizeof(bs), edw0, 3);
        if (bs[0]) {
          snprintf(crm_hang_buf, sizeof(crm_hang_buf), "== hang-watch %s ==\n",
                   bs);
          crm_hang_log(crm_hang_buf);
        }
      }
    }
    if (rec && !rec_seen) {
      rec_seen = 1;
      rec_n = 0;
      if (crm_crash_rec_cfg && !dump_done) {
        dump_done = 1;
        crm_hang_dump();
        {
          char bs[420];
          bs[0] = 0;
          crm_probe_bayer(bs, (int)sizeof(bs), edw0, 9);
          if (bs[0]) {
            snprintf(crm_hang_buf, sizeof(crm_hang_buf),
                     "== hang-watch %s ==\n", bs);
            crm_hang_log(crm_hang_buf);
          }
        }
      }
      p = crm_hang_buf;
      end = crm_hang_buf + sizeof(crm_hang_buf);
      crm_append(&p, end,
                 "== hang-watch: ML RECORDING=1 t=%d row=%02X/%02X/idx=%d "
                 "rawflag=%02X st8=%d st18=%d s60=%d ctx=%08X/%08X ctrl=%08X "
                 "p10=%dK/%dK p11=%dK/%dK ==\n",
                 get_seconds_clock(), (unsigned)(rk & 0xFF),
                 (unsigned)(rb & 0xFF), ri, (unsigned)(rf & 0xFF), rs8, rs18,
                 rs60, (unsigned)co, (unsigned)c1, (unsigned)ctrl,
                 (int)(u10 >> 10), (int)(c10 >> 10), (int)(u11 >> 10),
                 (int)(c11 >> 10));
      crm_hang_log(crm_hang_buf);
    }
    if (!act && act_seen) {
      p = crm_hang_buf;
      end = crm_hang_buf + sizeof(crm_hang_buf);
      crm_append(&p, end,
                 "== hang-watch: ACTIVITY ended t=%d (rec_n=%d, n=%d) ==\n",
                 get_seconds_clock(), rec_n, n);
      crm_hang_log(crm_hang_buf);
      ended = 1;
      break;
    }
    if (!act_seen && n > no_act_limit) {
      crm_hang_log("== hang-watch: no activity within 30s, exit ==\n");
      ended = 1;
      break;
    }
    if (rec)
      rec_n++;
    { /* dense (every ~400 ms) for first ~3 s of activity, then ~2 s */
      int hb = (act && act_n <= 60) ? 8 : 40;
      if ((n % hb) == 0) {
        p = crm_hang_buf;
        end = crm_hang_buf + sizeof(crm_hang_buf);
        crm_append(&p, end,
                   "== hang-watch t=%d n=%d rec=%d act=%d row=%02X/%02X/idx=%d "
                   "rawflag=%02X st8=%d st18=%d s60=%d ctx=%08X/%08X ctrl=%08X "
                   "ck=%d/%d edw=%08X/%08X e=%08X,%08X,%08X,%08X p10=%dK/%dK "
                   "p11=%dK/%dK ==\n",
                   get_seconds_clock(), n, rec, act, (unsigned)(rk & 0xFF),
                   (unsigned)(rb & 0xFF), ri, (unsigned)(rf & 0xFF), rs8, rs18,
                   rs60, (unsigned)co, (unsigned)c1, (unsigned)ctrl, ck0, ck1,
                   (unsigned)edw0, (unsigned)edw1, (unsigned)ew0, (unsigned)ew1,
                   (unsigned)ew2, (unsigned)ew3, (int)(u10 >> 10),
                   (int)(c10 >> 10), (int)(u11 >> 10), (int)(c11 >> 10));
        crm_hang_log(crm_hang_buf);
        {
          char ps[160];
          crm_pool_summary(ps, (int)sizeof(ps));
          snprintf(crm_hang_buf, sizeof(crm_hang_buf),
                   "== hang-watch pools t=%d n=%d rec_seen=%d %s ==\n",
                   get_seconds_clock(), n, rec_seen, ps);
          crm_hang_log(crm_hang_buf);
        }
        if (crm_quiet_cfg == 0) {
          if (edw0 > 0x1000u && edw0 < 0x40000000u && (edw0 & 3u) == 0u) {
            char bs[420];
            bs[0] = 0;
            if ((n % 80) == 0) {
              crm_probe_mmio(bs, (int)sizeof(bs));
              snprintf(crm_hang_buf, sizeof(crm_hang_buf),
                       "== hang-watch %s ==\n", bs);
              crm_hang_log(crm_hang_buf);
            }
            bs[0] = 0;
            crm_probe_bayer(bs, (int)sizeof(bs), edw0, n);
            if (bs[0]) {
              snprintf(crm_hang_buf, sizeof(crm_hang_buf),
                       "== hang-watch %s ==\n", bs);
              crm_hang_log(crm_hang_buf);
            }
          }
        }
      }
    }
    msleep(50);
  }
  if (!ended)
    crm_hang_log("== hang-watch: exit (90s cap or task stopped) ==\n");
  crm_quiet_active = 0;
  crm_hang_alive = 0;
  crm_hang_run = 0;
}

/* --- one-tap full setup (sec. 56): table + force row only; 1 log write
 * ----- Pool-remap must be applied BEFORE, ideally in Playback (LV off):
 * apply_patches remaps the 64KB ROM page 0xE0760000 with cli(); doing that
 * while LiveView runs disturbs SensorDriverState timing (R8 crash 2858 /
 * 2841). If it was already applied in this boot, crm_do_pool_patch() is a
 * no-op (no cli, no remap). Deliberately NOT done here: MOVIE_CONTROL_PARAM
 * 0x800000CC write (always reverted by MovieRecorder -> noise), rawflag,
 * arm/lv_stop/armgate (off). */
static int crm_last_stale_warn;
static char crm_last_safety_msg[96];

static int crm_do_full_setup_impl(int require_movie) {
  int hang_start = 0;
  int stale = 0, ovf = 0;
  if (!crm_enable)
    return -1;
  if (RECORDING)
    return -1;
  if (require_movie && !is_movie_mode())
    return -1;

  crm_apply_res_preset(crm_res_preset);
  crm_last_safety_msg[0] = '\0';
  crm_last_stale_warn = 0;
  crm_sr_enc_cnt = 0u;
  crm_se_enc_cnt = 0u;
  crm_cv_enc_cnt = 0u;
  crm_yuv_null_skip_cnt = 0u;
  crm_sr_last_f = 0u;
  crm_se_last_f = 0u;
  crm_check_rawpro_safety(crm_last_safety_msg, (int)sizeof(crm_last_safety_msg),
                          &stale, &ovf);
  crm_last_stale_warn = stale;

  crm_accum_on = 1;
  crm_accum_len = 0;
  crm_accum[0] = 0;
  crm_suppress_dump = 1; /* helpers: log lines only; one dump below */

  {
    char sbuf[192];
    snprintf(sbuf, sizeof(sbuf),
             "== FULL SETUP: preset=%d (%dx%d) unlock=%d bpool=%d sl=%dK "
             "safety=%s ==\n",
             crm_res_preset, crm_outw, crm_outh, crm_rawpro_unlock_cfg,
             crm_bayer_pool_id(), (int)(rd32(CRM_RPU_SLOT_ADDR) >> 10),
             crm_last_safety_msg);
    crm_log_line(sbuf);
  }
  if (ovf) {
    crm_log_line(
        "== ABORTED: unsafe 6K FF DMA configuration (overflow guard) ==\n");
    crm_suppress_dump = 0;
    crm_dump_status();
    crm_accum_on = 0;
    crm_log_line(crm_accum);
    return -2;
  }
  if (stale) {
    crm_log_line("== WARNING: Engine::RawPro STALE (md1!=3) - toggle Movie "
                 "Crop or Photo<->Movie before REC ==\n");
  }

  /* NEVER patch/remap ROM here: FULL SETUP runs with LiveView active, and
   * apply_patches() remaps 64KB ROM pages with cli() (=> SensorDriverState
   * crash 2841/2858, sec. 56).  pool-remap must be applied beforehand in
   * Playback (LV off); if not, only warn - do not touch ROM. */
  if (crm_pool_patched)
    crm_log_line("== pool-remap: already applied (boot/MODULE_INIT) ==\n");
  else
    crm_log_line("== pool-remap: NOT applied (crm.pool_patch=0 or boot apply "
                 "failed); NOT applying inside LV ==\n");
  if (crm_rawpath_patched) {
    typedef uint32_t (*p0a_fn_t)(uint32_t, uint32_t);
    typedef uint32_t (*get1_t)(uint32_t);
    uint32_t p0a_ptr, p0a_val = 0xFFFFFFFFu;
    int sv0 = -1, sv1 = -1;
    crm_prop0a_enable = 1u;
    __asm__ volatile("" ::: "memory");
    p0a_ptr = ((p0a_fn_t)(0xE08519EEu | 1u))(0x0Au, 0u);
    if (p0a_ptr > 0x1000u && p0a_ptr < 0x40000000u && (p0a_ptr & 3u) == 0u)
      p0a_val = rd32(p0a_ptr);
    if (crm_state10_ready()) {
      sv0 = (int)((get1_t)(0xE0773E04u | 1u))(0u);
      sv1 = (int)((get1_t)(0xE0773E04u | 1u))(1u);
    }
    {
      char pbuf[160];
      snprintf(pbuf, sizeof(pbuf),
               "== prop0a master hook ON: 0xE08519EE(0xA,0)->0x%08X val=%d "
               "3E04=(%d,%d) hits=%d ilr=%08X ==\n",
               (unsigned)p0a_ptr, (int)p0a_val, sv0, sv1, (int)crm_prop0a_hits,
               (unsigned)crm_p0a_last_img);
      crm_log_line(pbuf);
    }
  }
  crm_do_write_table();
  crm_force_row_ram();
  if (crm_mechaless >= 0)
    crm_do_write_mech(); /* RAW Burst stills only */
  if (crm_lvraw_cfg)
    crm_do_lvraw(); /* default OFF (sec. 52) */
  if (crm_arm)
    crm_do_arm(); /* default OFF */
  if (crm_armgate_cfg)
    crm_do_armgate_patch(); /* default OFF */
  /* Start watchdog unless autotest is doing other bits concurrently (a pure
   * bit-4096 autotest may start it, so QEMU can exercise the task). */
  if (crm_trace_boot_run() == CRM_RUN_OFF && crm_hangwatch_cfg &&
      (crm_autotest == 0 || crm_autotest == 4096)) {
    if (crm_hang_run || crm_hang_alive)
      crm_log_line("== hang-watch: already running ==\n");
    else {
      hang_start = 1;
      crm_log_line("== hang-watch: task will be started after log write ==\n");
    }
  }
  crm_suppress_dump = 0;
  crm_dump_status();

  crm_accum_on = 0;
  crm_log_line(crm_accum);
  /* Start the watchdog only after the single accumulated write finished:
   * starting it earlier races with crm_accum/crm_accum_on (task would
   * append its first line into the same buffer while FULL SETUP still fills
   * it). */
  if (hang_start) {
    crm_hang_run = 1;
    crm_hang_alive = 1;
    if (!task_create("crm_hang", 0x1e, 0x1000, (void *)crm_hang_task,
                     (void *)0)) {
      crm_hang_run = 0;
      crm_hang_alive = 0;
      crm_log_line("== hang-watch: task_create FAILED ==\n");
    }
  }
  return 0;
}

static int crm_do_full_setup(void) { return crm_do_full_setup_impl(1); }

/* --- menu wrappers + scripted autotest
 * -------------------------------------
 */
static void crm_menu_full(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  if (crm_trace_boot_run() == CRM_RUN_ALONE) {
    NotifyBox(4000, "Not for R5: press R5: start encoder test");
    return;
  }
  rc = crm_do_full_setup();
  if (rc == -2)
    NotifyBox(4000, "CRM BLOCKED: %s", crm_last_safety_msg);
  else if (rc == 0 && crm_last_stale_warn)
    NotifyBox(4000, "CRM %dx%d WARN: %s", crm_outw, crm_outh,
              crm_last_safety_msg);
  else
    NotifyBox(3000, "CRM: %dx%d rc=%d (%s)", crm_outw, crm_outh, rc,
              crm_last_safety_msg[0] ? crm_last_safety_msg : "see CRM.LOG");
}
static void crm_menu_res_select(void *priv, int delta) {
  (void)priv;
  menu_numeric_toggle(&crm_res_preset, delta, 0, 4);
  crm_apply_res_preset(crm_res_preset);
  if (crm_res_preset >= 0 && crm_res_preset <= 3)
    NotifyBox(2200, "CRM res: %s (%dx%d)",
              crm_res_presets[crm_res_preset].label, crm_outw, crm_outh);
  else
    NotifyBox(2200, "CRM res: Custom (%dx%d)", crm_outw, crm_outh);
}
static MENU_UPDATE_FUNC(crm_menu_rawpro_update) {
  uint32_t m = rd32(0xF544u);
  uint32_t ch2 = rd32(CRM_RAWPRO_RAM + 0x0Cu);
  uint32_t md0 = rd32(CRM_RAWPRO_RAM + 0x18u);
  uint32_t md1 = rd32(CRM_RAWPRO_RAM + 0x1Cu);
  uint32_t slot_mb = rd32(CRM_RPU_SLOT_ADDR) >> 20;
  int bpool = crm_bayer_pool_id();
  int stale = 0, ovf = 0;
  char smsg[96];
  crm_check_rawpro_safety(smsg, (int)sizeof(smsg), &stale, &ovf);
  MENU_SET_VALUE("m=%d md=%d/%d ch=%d P%d", (int)m, (int)md0, (int)md1,
                 (int)ch2, bpool);
  (void)slot_mb;
  if (ovf)
    MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "%s", smsg);
  else if (stale)
    MENU_SET_WARNING(MENU_WARN_ADVICE, "%s", smsg);
  else
    MENU_SET_HELP("%s (SET=snapshot to CRM.LOG)", smsg);
}
static void crm_mmio_append_line(const char *path, int trunc,
                                 const char *line) {
  FILE *f = trunc ? FIO_CreateFile(path) : FIO_CreateFileOrAppend(path);
  if (f) {
    FIO_WriteFile(f, line, (int)strlen(line));
    FIO_CloseFile(f);
  }
}

static uint32_t crm_mmio_m1, crm_mmio_m2, crm_mmio_m3, crm_mmio_c3c,
    crm_mmio_c3n;

static void crm_probe_rawpro_mmio(void) {
  static const struct {
    uint32_t addr;
    const char *name;
  } regs[] = {
      {0xD2420078u, "RashOut0_stock"},   {0xD2420080u, "RashOut1_md3"},
      {0xD2420204u, "Degeen0_stock"},    {0xD2420294u, "Degeen1_md3"},
      {0xD2420704u, "Ygamma1_stock"},    {0xD2420644u, "Ygamma0_md3"},
      {0xD242065Cu, "Ygamma0_rst_md3"},  {0xD2420030u, "Ygamma0_en_md3"},
      {0xD24322DCu, "VdKick42_stock"},   {0xD24322E4u, "VdKick43_md3"},
      {0xD24323A4u, "VdKick43_sel_md3"}, {0xD2420A14u, "LouisClkGate"},
      {0xD241C000u, "DMA_ch1_stock"},    {0xD241D000u, "DMA_ch1_w1_stock"},
      {0xD241C100u, "DMA_ch2_base"},     {0xD241D040u, "DMA_ch2_w1"},
      {0xD241C200u, "DMA_ch3_base"},     {0xD241D080u, "DMA_ch3_w1"},
      {0xD241D640u, "DMA_ch3_sub7"},     {0xD241D680u, "DMA_ch3_sub18"},
      {0xD241D510u, "DMA_ch3_sub7_en"},  {0xD241D514u, "DMA_ch3_sub18_en"},
      {0xD241E360u, "MUX_ch1"},          {0xD241E364u, "MUX_ch2"},
      {0xD241E368u, "MUX_ch3"},          {0xD241E214u, "RST_ch1"},
      {0xD241E218u, "VD_ch1"},           {0xD241E21Cu, "RST_ch2"},
      {0xD241E220u, "VD_ch2"},           {0xD241E224u, "RST_ch3"},
      {0xD241E228u, "VD_ch3"},           {0xD241C020u, "ch1_ctrl"},
      {0xD241C02Cu, "ch1_irqst"},        {0xD241C048u, "ch1_hb"},
      {0xD241C04Cu, "ch1_vl"},           {0xD241C0D8u, "ch1_now"},
      {0xD241C220u, "ch3_ctrl"},         {0xD241C22Cu, "ch3_irqst"},
      {0xD241C248u, "ch3_hb"},           {0xD241C24Cu, "ch3_vl"},
      {0xD241C2D8u, "ch3_now"},
  };
  static char line[160];
  int i;
  crm_mmio_m1 = crm_mmio_m2 = crm_mmio_m3 = crm_mmio_c3c = crm_mmio_c3n = 0u;
  snprintf(line, sizeof(line), "MMIO_CHK mv=%d m=%d/%d md=%d/%d ch=%d/%d/%d\n",
           is_movie_mode() ? 1 : 0, (int)rd32(0xF544u), (int)rd32(0xF548u),
           (int)rd32(CRM_RAWPRO_RAM + 0x18u), (int)rd32(CRM_RAWPRO_RAM + 0x1Cu),
           (int)rd32(CRM_RAWPRO_RAM + 0x04u), (int)rd32(CRM_RAWPRO_RAM + 0x08u),
           (int)rd32(CRM_RAWPRO_RAM + 0x0Cu));
  crm_mmio_append_line("ML/LOGS/MMIO_CHK.LOG", 1, line);
  msleep(20);
  for (i = 0; i < (int)COUNT(regs); i++) {
    uint32_t v;
    snprintf(line, sizeof(line), "STEP %d PRE %08X %s\n", i,
             (unsigned)regs[i].addr, regs[i].name);
    crm_mmio_append_line("ML/LOGS/MMIO_CHK.LOG", 0, line);
    msleep(20);
    v = rd32(regs[i].addr);
    if (regs[i].addr == 0xD241E360u)
      crm_mmio_m1 = v;
    else if (regs[i].addr == 0xD241E364u)
      crm_mmio_m2 = v;
    else if (regs[i].addr == 0xD241E368u)
      crm_mmio_m3 = v;
    else if (regs[i].addr == 0xD241C220u)
      crm_mmio_c3c = v;
    else if (regs[i].addr == 0xD241C2D8u)
      crm_mmio_c3n = v;
    snprintf(line, sizeof(line), "STEP %d OK  %08X = %08X\n", i,
             (unsigned)regs[i].addr, (unsigned)v);
    crm_mmio_append_line("ML/LOGS/MMIO_CHK.LOG", 0, line);
  }
  snprintf(line, sizeof(line), "ALL %d OK\n", (int)COUNT(regs));
  crm_mmio_append_line("ML/LOGS/MMIO_CHK.LOG", 0, line);
}

static void crm_menu_quick_snap(void *priv, int delta) {
  (void)priv;
  (void)delta;
  crm_bp_snapshot("MENU");
  crm_dump_status();
  crm_probe_rawpro_mmio();
  NotifyBox(4000, "M=%X/%X/%X C3=%X/%X", (unsigned)crm_mmio_m1,
            (unsigned)crm_mmio_m2, (unsigned)crm_mmio_m3,
            (unsigned)crm_mmio_c3c, (unsigned)crm_mmio_c3n);
}
static void crm_menu_write(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_write_prop();
  NotifyBox(2500, "CRM: prop write rc=%d (see CRM.LOG)", rc);
}
static void crm_menu_write_table(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_write_table();
  NotifyBox(2500, "CRM: rawmovie table rc=%d", rc);
}
static void crm_menu_force_row(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_force_row();
  NotifyBox(2500, "CRM: force row rc=%d", rc);
}
static void crm_menu_force_mvrparam(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_force_mvrparam();
  NotifyBox(2500, "CRM: mvrparam+0=%d rc=%d", crm_mvrparam0, rc);
}
static void crm_menu_mvr0_patch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_mvr0_patch();
  NotifyBox(2500, "CRM: mvr0 patch rc=%d", rc);
}
static void crm_menu_mvr0_unpatch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_mvr0_unpatch();
  NotifyBox(2500, "CRM: mvr0 unpatch rc=%d", rc);
}
static void crm_menu_mech_patch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_mech_patch();
  NotifyBox(2500, "CRM: mech patch rc=%d", rc);
}
static void crm_menu_mech_unpatch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_mech_unpatch();
  NotifyBox(2500, "CRM: mech unpatch rc=%d", rc);
}
static void crm_menu_write_mech(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_write_mech();
  NotifyBox(2500, "CRM: mechaless rc=%d", rc);
}
static void crm_menu_evlog_patch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_evlog_patch();
  NotifyBox(2500, "CRM: evlog patch rc=%d", rc);
}
static void crm_menu_evlog_unpatch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_evlog_unpatch();
  NotifyBox(2500, "CRM: evlog unpatch rc=%d", rc);
}
static void crm_menu_pool_patch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_pool_patch();
  NotifyBox(2500, "CRM: pool-remap patch rc=%d", rc);
}
static void crm_menu_pool_unpatch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_pool_unpatch();
  NotifyBox(2500, "CRM: pool-remap unpatch rc=%d", rc);
}
static void crm_menu_armgate_patch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_armgate_patch();
  NotifyBox(2500, "CRM: arm-gate patch rc=%d", rc);
}
static void crm_menu_armgate_unpatch(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_armgate_unpatch();
  NotifyBox(2500, "CRM: arm-gate unpatch rc=%d", rc);
}
static void crm_menu_lvraw(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_lvraw();
  NotifyBox(2500, "CRM: lv raw flag rc=%d", rc);
}
static void crm_menu_arm(void *priv, int delta) {
  int rc;
  (void)priv;
  (void)delta;
  rc = crm_do_arm();
  NotifyBox(2500, "CRM: LvEncode arm rc=%d", rc);
}

static int crm_watch_write(void);

static void crm_autotest_run(void) {
  /* Scripted dry-run (QEMU/card): apply state changes WITHOUT intermediate
   * card writes (repeated FIO opens from MODULE_INIT are unreliable), then
   * write ONE status dump that shows the result. */
  uint32_t m = rd32(0x82FCu);
  uint32_t ctrl = rd32(0x8E60u);
  uint8_t t[208], tmp[208];
  uint32_t len = 0;
  int i, match = 1;

  if ((crm_autotest & 1) && crm_enable && !RECORDING && crm_outw >= 320 &&
      crm_outw <= 8192 && crm_outh >= 240 && crm_outh <= 4320) {
    crm_build_rawmovie(t, (uint32_t)crm_outw, (uint32_t)crm_outh);
    if (crm_prop_get(0x17u, tmp, sizeof(tmp), &len) == 0 && len == 208) {
      prop_request_change(0x17u, t, 208);
      msleep(250);
    }
    m = rd32(0x82FCu);
    if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0) {
      for (i = 0; i < 6; i++)
        if (rd32(m + 0x780u + (uint32_t)i * 4) != get32le(t + i * 4)) {
          match = 0;
          break;
        }
      if (!match) {
        volatile uint8_t *dst = (volatile uint8_t *)(uintptr_t)(m + 0x780u);
        for (i = 0; i < 208; i++)
          dst[i] = t[i];
      }
      *(volatile uint32_t *)(uintptr_t)(m + 0x338u) = (uint32_t)crm_tableidx;
    }
  }
  if ((crm_autotest & 4)) {
    if (crm_mechaless >= 0 && m > 0x1000u && m < 0x2000000u && (m & 3u) == 0)
      *(volatile uint32_t *)(uintptr_t)(m + 0x658u) = (uint32_t)crm_mechaless;
    if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0)
      *(volatile uint8_t *)(uintptr_t)(ctrl + 0x6c) |= 1u;
  }
  if ((crm_autotest & 64) && ctrl > 0x1000u && ctrl < 0x2000000u &&
      (ctrl & 3u) == 0)
    *(volatile uint32_t *)(uintptr_t)(ctrl + 0x18u) = 1u;
  if ((crm_autotest & 256) && crm_enable)
    crm_watch_write();
  if ((crm_autotest & 8))
    crm_force_row_ram();
  if ((crm_autotest & 16) && crm_enable && !RECORDING) {
    if (crm_apply_mech_patch() == 0)
      crm_revert_mech_patch();
  }
  if ((crm_autotest & 32) && crm_enable && !RECORDING) {
    if (crm_apply_mvr0_patch() == 0)
      crm_revert_mvr0_patch();
  }
  if ((crm_autotest & 512) && crm_enable && !RECORDING) {
    if (crm_apply_armgate_patch() == 0)
      crm_revert_armgate_patch();
  }
  if ((crm_autotest & 1024) && crm_enable && !RECORDING) {
    int was = crm_pool_patched;
    if (crm_apply_pool_patch() == 0 && !was)
      crm_revert_pool_patch();
  }
  if ((crm_autotest & 2048) && crm_enable && !RECORDING) {
    if (crm_apply_evlog_patch() == 0)
      crm_revert_evlog_patch();
  }
  /* bit 4096 (sec. 56): exercise FULL SETUP path end-to-end (table + row +
   * single accumulated log write; no 0x800000CC write, no rawflag). */
  if ((crm_autotest & 4096) && crm_enable && !RECORDING) {
    crm_do_full_setup_impl(0); /* QEMU runs in photo mode: no movie guard */
    if (crm_pool_patched)
      crm_revert_pool_patch();
    if (crm_evlog_patched)
      crm_revert_evlog_patch();
    crm_log_line("== autotest marker: after FULL SETUP ==\n");
  }
  crm_dump_status();
}

static void crm_menu_log(void *priv, int delta) {
  (void)priv;
  (void)delta;
  crm_dump_status();
  NotifyBox(1800, "CRM: state logged");
}

/* --- auto-arm watcher task: re-apply row/rawflag/arm DURING REC
 * -------------- LvEncode/MVR may reset row/rawflag/st(+18)/st(+8) when REC
 * starts, so the pre-REC FULL SETUP values may not survive.  A small task
 * polls RECORDING every 50 ms and re-applies them while recording.
 * task_create() is done from a menu action (NOT MODULE_INIT: task_create in
 * MODULE_INIT is known to trip Prima::SensorDriverState INT-10h).  Stop it
 * from the menu (or reboot). */
static volatile int crm_watch_run;
static volatile int crm_watch_alive;
static volatile int crm_watch_armed;
static char crm_watch_buf[768];

static int crm_watch_write(void) {
  uint32_t m = rd32(CRM_MGR_PTR_ADDR);
  uint32_t ctrl = rd32(0x8E60u);
  int did = 0;

  if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0) {
    /* row kind/bpp are single bytes at +0x37A / +0x37E (see
     * crm_force_row_ram)
     */
    *(volatile uint8_t *)(uintptr_t)(m + CRM_MGR_ROW_OFF + 6u) =
        (uint8_t)crm_container;
    *(volatile uint8_t *)(uintptr_t)(m + CRM_MGR_ROW_OFF + 10u) =
        (uint8_t)crm_bpp;
    *(volatile uint32_t *)(uintptr_t)(m + CRM_MGR_IDX_OFF) =
        (uint32_t)crm_rawidx;
    did |= 1;
  }
  if (ctrl > 0x1000u && ctrl < 0x2000000u && (ctrl & 3u) == 0) {
    *(volatile uint8_t *)(uintptr_t)(ctrl + 0x6cu) |= 1u;
    *(volatile uint32_t *)(uintptr_t)(ctrl + 0x18u) = 1u;
    if (crm_lv_stop)
      *(volatile uint32_t *)(uintptr_t)(ctrl + 0x8u) = 0u;
    did |= 2;
  }
  return did;
}

static void crm_watch_task(void) {
  int n = 0;
  int idle = 0;
  char *p, *end;
  uint32_t m, ctrl;

  crm_watch_alive = 1;
  crm_watch_armed = 0;
  while (crm_watch_run) {
    if (RECORDING) {
      crm_watch_write();
      n++;
      idle = 0;
      if (n == 1 || (n % 20) == 0) {
        m = rd32(CRM_MGR_PTR_ADDR);
        ctrl = rd32(0x8E60u);
        p = crm_watch_buf;
        end = crm_watch_buf + sizeof(crm_watch_buf);
        crm_append(&p, end, "== auto-arm (REC) n=%d ==\n", n);
        if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0 && ctrl > 0x1000u &&
            ctrl < 0x2000000u && (ctrl & 3u) == 0) {
          crm_append(
              &p, end,
              "  row kind=%d bpp=%d idx=%d rawflag=0x%02X st(+8)=%d "
              "st(+18)=%d\n",
              (int)*(volatile uint8_t *)(uintptr_t)(m + CRM_MGR_ROW_OFF + 6u),
              (int)*(volatile uint8_t *)(uintptr_t)(m + CRM_MGR_ROW_OFF + 10u),
              (int)rd32(m + CRM_MGR_IDX_OFF),
              (unsigned)*(volatile uint8_t *)(uintptr_t)(ctrl + 0x6cu),
              (int)rd32(ctrl + 0x8u), (int)rd32(ctrl + 0x18u));
        } else {
          crm_append(&p, end, "  m=0x%X ctrl=0x%X unusable\n", (unsigned)m,
                     (unsigned)ctrl);
        }
        crm_log_line(crm_watch_buf);
      }
      crm_watch_armed = 1;
    } else if (crm_watch_armed) {
      p = crm_watch_buf;
      end = crm_watch_buf + sizeof(crm_watch_buf);
      crm_append(&p, end, "== auto-arm: REC ended (n=%d), watcher exits ==\n",
                 n);
      crm_log_line(crm_watch_buf);
      break;
    } else if (++idle > 2400) { /* ~120 s without REC: self-exit */
      break;
    }
    msleep(50);
  }
  crm_watch_armed = 0;
  crm_watch_run = 0;
  crm_watch_alive = 0;
}

static void crm_menu_watch_start(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (!crm_enable) {
    NotifyBox(2000, "CRM: enable=1 first");
    return;
  }
  if (crm_watch_run || crm_watch_alive) {
    NotifyBox(1500, "CRM: watcher already running");
    return;
  }
  crm_watch_run = 1;
  crm_watch_alive = 1; /* also covers the window before the task first runs */
  if (!task_create("crm_arm", 0x1e, 0x1000, (void *)crm_watch_task,
                   (void *)0)) {
    crm_watch_run = 0;
    crm_watch_alive = 0;
    NotifyBox(2000, "CRM: task_create failed");
    return;
  }
  NotifyBox(2000, "CRM: REC auto-arm watcher started");
}

static void crm_menu_watch_stop(void *priv, int delta) {
  (void)priv;
  (void)delta;
  crm_watch_run = 0;
  NotifyBox(1500, "CRM: watcher stopped");
}

static void crm_menu_dm_dump(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (RECORDING || (is_movie_mode() && lv)) {
    NotifyBox(2000, "CRM: not safe now (movie LV/rec)");
    return;
  }
  call("dmstop");
  call("dumpf");
  call("dmstart");
  NotifyBox(2500, "CRM: Canon DM log dumped");
}

/* --- Bayer-path probe (READ-ONLY) -------------------------------------------
 * Reads the variables that decide whether the ISP DMAs Bayer to a memory
 * buffer (see analysis/CRM_BAYER_MODE_DEEP_DIG.md, U1/U3-U6).
 * NEVER writes Canon memory. Plain RAM loads with every pointer range-checked;
 * the only Canon call is the property getter already used by 'log state'
 * (snapshot cross-check of PROP 0x800000CC, not called by the watcher loop).
 *
 * Addresses (FW 1.5.0, ROM-verified 2026-12-20):
 *  - Gmt LV record: G=0x12A68, cur idx [G+0x10], rows [G+0x14] + idx*0xB8
 *    (+0 usage 1=movie, +4 FrameRate code, +8 LVProductParam idx, +0x10 zoom,
 *    +0x1C submode, +0x50 RawBurst 0/1/2, +0x60 fps*100, +0x64 CapMode,
 *    +0x6C isRawMovieSize written by 0xE071B532 when MovieSize==10, read by
 *    0xE0731370 / 0xE0CA1F18 / 0xE0A9E12A).
 *  - ImgSche: S=[0xF520] (snapshot M), override [0xF4DC] (static M), FrameRate
 *    override [0xF538], handles [0xF528]/[0xF52C].
 *  - MovieParam = CamCon data item 61: [0x12A90] + 0x1CC, 0x34 bytes (layout
 *    identical to PROP_MOVIE_CONTROL_PARAM 0x800000CC; stream k at 4+12k:
 *    fps u32, size u8 (+8/+0x14/+0x20), gop, container, quality, field,
 *    chroma, bitdepth, pad (Canon: MovieSize, GopStructure, Container, ...);
 *    +0x28 dwExecuteMode (u32, bit11 checked); +0x2C RawSize; +0x31..0x33
 *    bMainValid/b2ndValid/bStreamingValid).
 *    rawflag writers: 0xE0A9D6E2 (RecReady, MovieSize==10) and 0xE0A9E12A
 *    (AllocateMovieBuffer, [M+0x6C]==1 for bit0).
 *  - LvEncode globals at 0x8E60: [0]=ctrl, [+0x10] state, [+0x18] raw slot
 *    idx, [+0x1C] raw state (GetRawMovieMainAddr needs !=2), [+0x3C] burst
 *    idx.  ctrl+0x6C rawflag, ctrl+0x08, ctrl+0x18.
 *  - Raw-movie slots 0x108C78 + idx*40 (addr u64 at +8); RAW-burst slots
 *    0x108CE8 + idx*72 (u64 at +0/+0x10), burst mode word 0x108E18 + idx*4.
 *  - Property table at 0x12A80: entry array at [0x12A84], 16 B per id;
 *    PROP 0x0A entry at [0x12A84] + 10*16 (+0 arr, +4 cap, +8 valid, +12 gen).
 *    Read directly from RAM to bypass any 0xE08519EE hook. */
#define CRM_BP_G 0x12A68u
#define CRM_BP_CAMCON 0x12A88u
#define CRM_BP_MP_OFF 0x1CCu
#define CRM_BP_MP_LEN 0x34u
#define CRM_BP_IMGS 0xF4C8u
#define CRM_BP_LVENC 0x8E60u
#define CRM_BP_RAWSLOT 0x108C78u
#define CRM_BP_BURSTSLOT 0x108CE8u
#define CRM_BP_BURSTMODE 0x108E18u
#define CRM_BP_PROPTBL 0x12A80u

/* 1 = the Bayer probe watcher also draws two HUD lines (top-left). */
static CONFIG_INT("crm.bp_hud", crm_bp_hud, 1);

static int crm_bp_ok(uint32_t p, uint32_t len) {
  /* RAM only (cached 0x0..0x3FFFFFFF / uncached mirror up to 0x7FFFFFFF);
   * never touch MMIO. */
  return p >= 0x1000u && p < 0x7FFF0000u && len < 0x10000u &&
         p + len < 0x7FFF0000u;
}
static uint32_t crm_bp_rd32(uint32_t a) {
  return ((a & 3u) == 0u && crm_bp_ok(a, 4)) ? rd32(a) : 0xDEADDEADu;
}
static uint32_t crm_bp_rd8(uint32_t a) {
  return crm_bp_ok(a, 1) ? *(volatile uint8_t *)(uintptr_t)a : 0xEEu;
}
static uint32_t crm_bp_rd16(uint32_t a) {
  return ((a & 1u) == 0u && crm_bp_ok(a, 2))
             ? *(volatile uint16_t *)(uintptr_t)a
             : 0xEEEEu;
}

struct crm_bp {
  /* Gmt record */
  uint32_t gidx, grow; /* grow = row pointer or 0 */
  uint32_t r_use, r_fr, r_pp, r_zoom, r_sub, r_rb, r_fps, r_cap, r_6c;
  /* ImgSche */
  uint32_t s_ptr, s_ovr, s_frovr, h0, h1;
  uint32_t s_use, s_fr, s_pp, s_rb;
  /* MovieParam (CamCon item 61) */
  uint32_t mp; /* pointer or 0 */
  uint32_t mp_size[3], mp_cont[3], mp_bpp[3], mp_en[3];
  uint32_t mp_flags, mp_rawidx;
  /* LvEncode */
  uint32_t ctrl, rawflag, c8, c18, g10, g18, g1c, g3c;
  uint32_t slot_lo, slot_hi;           /* raw-movie slot addr (g18) */
  uint32_t burst_lo, burst_lo2, bmode; /* RAW-burst slot (g3c) */
  /* PROP 0x0A raw RAM table ([0x12A84] + 10*16) */
  uint32_t p0a_ent, p0a_arr, p0a_cap, p0a_val, p0a_gen;
  uint32_t p0a_v0, p0a_v1;
  /* Engine::PprchMvRawPro & Engine::RawPro (0x181550) */
  uint32_t pprch_m, pprch_s, rp_ch0, rp_ch1, rp_ch2, rp_md0, rp_md1;
  /* derived */
  uint32_t want_bit0; /* what rawflag fn would compute for bit0 */
};

static int crm_bp_is_rec(void) {
  uint32_t m = crm_bp_rd32(0x82FCu);
  uint32_t co = 0u, c1 = 0u, edw0 = 0u, edw1 = 0u;
  int ck0 = -1, ck1 = -1;
  if (m > 0x1000u && m < 0x2000000u && (m & 3u) == 0u) {
    co = rd32(m + 0x28u);
    c1 = rd32(m + 0x2Cu);
  }
  if (co > 0x1000u && co < 0x2000000u && (co & 3u) == 0u) {
    edw0 = rd32(co + 0x267Cu);
    ck0 = (int)rd32(co + 0x2A8u);
  }
  if (c1 > 0x1000u && c1 < 0x2000000u && (c1 & 3u) == 0u) {
    edw1 = rd32(c1 + 0x267Cu);
    ck1 = (int)rd32(c1 + 0x2A8u);
  }
  return (RECORDING || edw0 != 0u || edw1 != 0u || ck0 > 0 || ck1 > 0) ? 1 : 0;
}

static void crm_bp_sample(struct crm_bp *s) {
  uint32_t base, i;
  memset(s, 0, sizeof(*s));

  s->gidx = crm_bp_rd32(CRM_BP_G + 0x10u);
  base = crm_bp_rd32(CRM_BP_G + 0x14u);
  if (s->gidx < 15u && crm_bp_ok(base, 15u * 0xB8u) && (base & 3u) == 0u) {
    uint32_t r = base + s->gidx * 0xB8u;
    s->grow = r;
    s->r_use = rd32(r + 0x00u);
    s->r_fr = rd32(r + 0x04u);
    s->r_pp = rd32(r + 0x08u);
    s->r_zoom = rd32(r + 0x10u);
    s->r_sub = rd32(r + 0x1Cu);
    s->r_rb = rd32(r + 0x50u);
    s->r_fps = rd32(r + 0x60u);
    s->r_cap = rd32(r + 0x64u);
    s->r_6c = rd32(r + 0x6Cu);
  }

  s->s_ptr = crm_bp_rd32(CRM_BP_IMGS + 0x58u);
  s->s_ovr = crm_bp_rd32(CRM_BP_IMGS + 0x14u);
  s->s_frovr = crm_bp_rd32(CRM_BP_IMGS + 0x70u);
  s->h0 = crm_bp_rd32(CRM_BP_IMGS + 0x60u);
  s->h1 = crm_bp_rd32(CRM_BP_IMGS + 0x64u);
  if (crm_bp_ok(s->s_ptr, 0xB8u) && (s->s_ptr & 3u) == 0u) {
    s->s_use = rd32(s->s_ptr + 0x00u);
    s->s_fr = rd32(s->s_ptr + 0x04u);
    s->s_pp = rd32(s->s_ptr + 0x08u);
    s->s_rb = rd32(s->s_ptr + 0x50u);
  }

  base = crm_bp_rd32(CRM_BP_CAMCON + 8u);
  if (crm_bp_ok(base, 0xD84u) && (base & 3u) == 0u) {
    uint32_t mp = base + CRM_BP_MP_OFF;
    s->mp = mp;
    for (i = 0; i < 3u; i++) {
      uint32_t st = mp + 4u + 12u * i;
      s->mp_size[i] = crm_bp_rd8(st + 4u);
      s->mp_cont[i] = crm_bp_rd8(st + 6u);
      s->mp_bpp[i] = crm_bp_rd8(st + 10u);
      s->mp_en[i] = crm_bp_rd8(mp + 0x31u + i);
    }
    s->mp_flags = crm_bp_rd32(mp + 0x28u);
    s->mp_rawidx = crm_bp_rd8(mp + 0x2Cu);
    s->want_bit0 = ((s->mp_en[0] == 1u && s->mp_size[0] == 10u) ||
                    (s->mp_en[1] == 1u && s->mp_size[1] == 10u)) &&
                   !(s->mp_flags & 0x800u);
  }

  s->ctrl = crm_bp_rd32(CRM_BP_LVENC);
  if (crm_bp_ok(s->ctrl, 0x80u) && (s->ctrl & 3u) == 0u) {
    s->rawflag = crm_bp_rd8(s->ctrl + 0x6Cu);
    s->c8 = rd32(s->ctrl + 0x08u);
    s->c18 = rd32(s->ctrl + 0x18u);
  } else {
    s->rawflag = 0xEEu;
  }
  s->g10 = crm_bp_rd32(CRM_BP_LVENC + 0x10u);
  s->g18 = crm_bp_rd32(CRM_BP_LVENC + 0x18u);
  s->g1c = crm_bp_rd32(CRM_BP_LVENC + 0x1Cu);
  s->g3c = crm_bp_rd32(CRM_BP_LVENC + 0x3Cu);
  if (s->g18 < 2u) { /* table holds 2 entries of 40 B before the burst table */
    s->slot_lo = crm_bp_rd32(CRM_BP_RAWSLOT + s->g18 * 40u + 8u);
    s->slot_hi = crm_bp_rd32(CRM_BP_RAWSLOT + s->g18 * 40u + 12u);
  }
  if (s->g3c < 4u) {
    s->burst_lo = crm_bp_rd32(CRM_BP_BURSTSLOT + s->g3c * 72u);
    s->burst_lo2 = crm_bp_rd32(CRM_BP_BURSTSLOT + s->g3c * 72u + 0x10u);
    s->bmode = crm_bp_rd32(CRM_BP_BURSTMODE + s->g3c * 4u);
  }

  base = crm_bp_rd32(CRM_BP_PROPTBL + 4u);
  if (crm_bp_ok(base, 11u * 16u) && (base & 3u) == 0u) {
    uint32_t ent = base + 10u * 16u;
    s->p0a_ent = ent;
    s->p0a_arr = rd32(ent + 0u);
    s->p0a_cap = rd32(ent + 4u);
    s->p0a_val = crm_bp_rd8(ent + 8u);
    s->p0a_gen = crm_bp_rd16(ent + 12u);
    if (s->p0a_cap > 0u && s->p0a_cap <= 256u &&
        crm_bp_ok(s->p0a_arr, s->p0a_cap * 8u) && (s->p0a_arr & 3u) == 0u) {
      s->p0a_v0 = rd32(s->p0a_arr + 0u);
      if (s->p0a_cap > 1u)
        s->p0a_v1 = rd32(s->p0a_arr + 8u);
    }
  }
  s->pprch_m = crm_bp_rd32(0xF544u);
  s->pprch_s = crm_bp_rd32(0xF548u);
  s->rp_ch0 = crm_bp_rd32(CRM_RAWPRO_RAM + 0x04u);
  s->rp_ch1 = crm_bp_rd32(CRM_RAWPRO_RAM + 0x08u);
  s->rp_ch2 = crm_bp_rd32(CRM_RAWPRO_RAM + 0x0Cu);
  s->rp_md0 = crm_bp_rd32(CRM_RAWPRO_RAM + 0x18u);
  s->rp_md1 = crm_bp_rd32(CRM_RAWPRO_RAM + 0x1Cu);
}

/* One compact line; also the change-detection key for the watcher. */
static void crm_bp_line(const struct crm_bp *s, char *out, int cap) {
  snprintf(out, (size_t)cap,
           "G%d use%d fr%d pp%d rb%d fps%d cap%d 6c%d | S%d/%d/%d/%d ovr%d "
           "fro%d | MP sz%d/%d/%d ct%d/%d bd%d en%d%d%d fl%08X ri%d want%d | "
           "RF%02X c8=%d c18=%d g10=%d g18=%d g1c=%d g3c=%d slot%08X bst%08X/"
           "%08X bm%X | P0A v%d g%d=%d/%d | RP m%d/%d ch%d/%d/%d md%d/%d\n",
           (int)s->gidx, (int)s->r_use, (int)s->r_fr, (int)s->r_pp,
           (int)s->r_rb, (int)s->r_fps, (int)s->r_cap, (int)s->r_6c,
           (int)s->s_use, (int)s->s_fr, (int)s->s_pp, (int)s->s_rb,
           (int)s->s_ovr, (int)s->s_frovr, (int)s->mp_size[0],
           (int)s->mp_size[1], (int)s->mp_size[2], (int)s->mp_cont[0],
           (int)s->mp_cont[1], (int)s->mp_bpp[0], (int)s->mp_en[0],
           (int)s->mp_en[1], (int)s->mp_en[2], (unsigned)s->mp_flags,
           (int)s->mp_rawidx, (int)s->want_bit0, (unsigned)s->rawflag,
           (int)s->c8, (int)s->c18, (int)s->g10, (int)s->g18, (int)s->g1c,
           (int)s->g3c, (unsigned)s->slot_lo, (unsigned)s->burst_lo,
           (unsigned)s->burst_lo2, (unsigned)s->bmode, (int)s->p0a_val,
           (int)s->p0a_gen, (int)s->p0a_v0, (int)s->p0a_v1, (int)s->pprch_m,
           (int)s->pprch_s, (int)s->rp_ch0, (int)s->rp_ch1, (int)s->rp_ch2,
           (int)s->rp_md0, (int)s->rp_md1);
}

static void crm_bp_hex(char **pp, char *end, const char *tag, uint32_t a,
                       uint32_t len) {
  uint32_t i;
  if (!crm_bp_ok(a, len)) {
    crm_append(pp, end, "  %s @%08X: (invalid)\n", tag, (unsigned)a);
    return;
  }
  crm_append(pp, end, "  %s @%08X:\n", tag, (unsigned)a);
  for (i = 0; i < len; i++) {
    if ((i & 15u) == 0u)
      crm_append(pp, end, "   +%02X:", (unsigned)i);
    crm_append(pp, end, " %02X",
               (unsigned)*(volatile uint8_t *)(uintptr_t)(a + i));
    if ((i & 15u) == 15u || i + 1u == len)
      crm_append(pp, end, "\n");
  }
}

static void crm_bp_snapshot(const char *why) {
  struct crm_bp s;
  char line[400];
  char *p = crm_buf;
  char *end = crm_buf + sizeof(crm_buf);
  uint8_t prop[CRM_BP_MP_LEN];
  uint32_t plen = 0;
  int rc;

  crm_bp_sample(&s);
  crm_bp_line(&s, line, sizeof(line));
  crm_append(&p, end,
             "== Bayer probe snapshot (%s) movie=%d lv=%d rec=%d t=%d ==\n",
             why, is_movie_mode(), lv, RECORDING, (int)get_ms_clock());
  crm_append(&p, end, "%s", line);
  crm_append(&p, end,
             "  Gmt idx=%d row@%08X  ImgSche S@%08X h0=%08X h1=%08X  "
             "MP@%08X ctrl@%08X\n",
             (int)s.gidx, (unsigned)s.grow, (unsigned)s.s_ptr, (unsigned)s.h0,
             (unsigned)s.h1, (unsigned)s.mp, (unsigned)s.ctrl);
  if (s.mp)
    crm_bp_hex(&p, end, "MovieParam (CamCon #61)", s.mp, CRM_BP_MP_LEN);
  /* Cross-check: CamCon item 61 should equal PROP_MOVIE_CONTROL_PARAM. */
  rc = crm_prop_get(0x800000CCu, prop, sizeof(prop), &plen);
  if (rc == 0 && plen >= CRM_BP_MP_LEN && s.mp) {
    int same = memcmp(prop, (const void *)(uintptr_t)s.mp, CRM_BP_MP_LEN) == 0;
    crm_append(&p, end, "  PROP 0x800000CC len=%d %s CamCon #61\n", (int)plen,
               same ? "==" : "!=");
  } else {
    crm_append(&p, end, "  PROP 0x800000CC read rc=%d len=%d\n", rc, (int)plen);
  }
  if (s.grow)
    crm_bp_hex(&p, end, "Gmt row", s.grow, 0x70u);
  if (crm_bp_ok(s.s_ptr, 0x70u))
    crm_bp_hex(&p, end, "ImgSche S", s.s_ptr, 0x70u);
  if (s.p0a_ent)
    crm_bp_hex(&p, end, "PROP 0x0A entry", s.p0a_ent, 16u);
  if (s.p0a_cap > 0u && s.p0a_cap <= 256u) {
    uint32_t cnt = (s.p0a_cap < 8u) ? s.p0a_cap : 8u;
    if (crm_bp_ok(s.p0a_arr, cnt * 8u))
      crm_bp_hex(&p, end, "PROP 0x0A arr", s.p0a_arr, cnt * 8u);
  }
  crm_bp_hex(&p, end, "raw slots", CRM_BP_RAWSLOT, 80u);
  crm_bp_hex(&p, end, "Engine::RawPro (0x181550)", CRM_RAWPRO_RAM, 0x38u);
  crm_log_line(crm_buf);
}

static volatile int crm_bp_run;
static volatile int crm_bp_alive;
static char crm_bp_rbuf[4096];

static void crm_bp_rbuf_append(uint32_t *len, const char *s) {
  uint32_t n = (uint32_t)strlen(s);
  uint32_t avail;
  if (*len + 1u >= sizeof(crm_bp_rbuf))
    return;
  avail = (uint32_t)sizeof(crm_bp_rbuf) - 1u - *len;
  if (n > avail)
    n = avail;
  memcpy(crm_bp_rbuf + *len, s, n);
  *len += n;
  crm_bp_rbuf[*len] = '\0';
}

static void crm_bp_task(void) {
  struct crm_bp s;
  static char cur[400], last[400];
  uint32_t t0 = (uint32_t)get_ms_clock();
  uint32_t tlast = 0;
  uint32_t rlen = 0;
  int n = 0;
  int was_rec = 0;

  crm_bp_alive = 1;
  crm_bp_rbuf[0] = '\0';
  last[0] = 0;
  crm_log_line("== Bayer probe watcher start (read-only, 100 ms) ==\n");
  while (crm_bp_run) {
    uint32_t t = (uint32_t)get_ms_clock();
    int rec = crm_bp_is_rec();
    crm_bp_sample(&s);
    crm_bp_line(&s, cur, sizeof(cur));
    /* Zero FIO while REC is active: buffer lines in RAM, flush on stop. */
    if (rec != was_rec) {
      if (rec) {
        char hdr[48];
        snprintf(hdr, sizeof(hdr), "bp REC_START t=%d ", (int)(t - t0));
        crm_bp_rbuf_append(&rlen, hdr);
        crm_bp_rbuf_append(&rlen, cur);
        memcpy(last, cur, sizeof(last));
        tlast = t;
        n++;
      } else {
        if (rlen > 0u) {
          crm_log_line(crm_bp_rbuf);
          rlen = 0u;
          crm_bp_rbuf[0] = '\0';
        }
        crm_bp_snapshot("REC stop");
      }
      was_rec = rec;
    }
    /* change-triggered lines are rate-limited to 2/s (buffered during REC) */
    if ((strcmp(cur, last) != 0 && t - tlast >= 500u) || t - tlast >= 5000u) {
      char hdr[48];
      snprintf(hdr, sizeof(hdr), "bp t=%d rec=%d ", (int)(t - t0), rec);
      if (rec) {
        crm_bp_rbuf_append(&rlen, hdr);
        crm_bp_rbuf_append(&rlen, cur);
      } else {
        if (rlen > 0u) {
          crm_log_line(crm_bp_rbuf);
          rlen = 0u;
          crm_bp_rbuf[0] = '\0';
        }
        crm_log_line(hdr);
        crm_log_line(cur);
      }
      memcpy(last, cur, sizeof(last));
      tlast = t;
      n++;
    }
    if (crm_bp_hud) {
      bmp_printf(FONT(FONT_MONO_12, COLOR_YELLOW, COLOR_BLACK), 28, 40,
                 "BP G%d u%d f%d p%d rb%d 6c%d | MP sz%d en%d ct%d w%d   ",
                 (int)s.gidx, (int)s.r_use, (int)s.r_fr, (int)s.r_pp,
                 (int)s.r_rb, (int)s.r_6c, (int)s.mp_size[0], (int)s.mp_en[0],
                 (int)s.mp_cont[0], (int)s.want_bit0);
      bmp_printf(FONT(FONT_MONO_12, COLOR_YELLOW, COLOR_BLACK), 28, 54,
                 "BP RF%02X g18=%d sl%08X p0a%d/%d rp%d/%d m%d r%d   ",
                 (unsigned)s.rawflag, (int)s.g18, (unsigned)s.slot_lo,
                 (int)s.p0a_v0, (int)s.p0a_v1, (int)s.rp_md0, (int)s.rp_md1,
                 (int)s.pprch_m, rec);
    }
    if (t - t0 > 600000u) /* 10 min cap */
      break;
    msleep(100);
  }
  if (rlen > 0u) {
    crm_log_line(crm_bp_rbuf);
    rlen = 0u;
    crm_bp_rbuf[0] = '\0';
  }
  {
    char tail[64];
    snprintf(tail, sizeof(tail), "== Bayer probe watcher stop (lines=%d) ==\n",
             n);
    crm_log_line(tail);
  }
  crm_bp_run = 0;
  crm_bp_alive = 0;
}

static void crm_menu_bp_snap(void *priv, int delta) {
  (void)priv;
  (void)delta;
  crm_bp_snapshot("menu");
  NotifyBox(1500, "CRM: Bayer probe -> CRM.LOG");
}

static void crm_menu_bp_start(void *priv, int delta) {
  (void)priv;
  (void)delta;
  if (crm_bp_run || crm_bp_alive) {
    NotifyBox(1500, "CRM: Bayer probe already running");
    return;
  }
  crm_bp_run = 1;
  crm_bp_alive = 1;
  if (!task_create("crm_bp", 0x1f, 0x1000, (void *)crm_bp_task, (void *)0)) {
    crm_bp_run = 0;
    crm_bp_alive = 0;
    NotifyBox(2000, "CRM: task_create failed");
    return;
  }
  NotifyBox(2000, "CRM: Bayer probe watcher started");
}

static void crm_menu_bp_stop(void *priv, int delta) {
  (void)priv;
  (void)delta;
  crm_bp_run = 0;
  NotifyBox(1500, "CRM: Bayer probe watcher stopped");
}

static MENU_UPDATE_FUNC(crm_run_update) {
  static char status[96];
  crm_trace_status(status, sizeof(status));
  if (crm_run != crm_trace_boot_run())
    MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Restart the camera first.");
  else
    MENU_SET_WARNING(MENU_WARN_INFO, "%s", status);
}

static void crm_menu_encoder_test(void *priv, int delta) {
  (void)priv;
  (void)delta;
  static char line[128] = "== R5 pressed: ";
  crm_trace_status(line + 15, sizeof(line) - 20);
  strcat(line, " ==\n");
  crm_log_line(line);
  crm_trace_encoder_test();
}

static struct menu_entry crm_top_menu[] = {
    {
        .name = "CRM RAW",
        .select = menu_open_submenu,
        .submenu_width = 680,
        .help = "Native Canon .CRM RAW unlock & test (EOS R8 1.5.0).",
        .children =
            (struct menu_entry[]){
                {
                    .name = "Run",
                    .priv = &crm_run,
                    .min = CRM_RUN_OFF,
                    .max = CRM_RUN_ALONE,
                    .update = crm_run_update,
                    .choices = CHOICES("OFF (old HUD)", "R0/R1 log only",
                                       "R2 encoder P1-P3", "R3 12 slots P4",
                                       "R4 P1-P4", "R5 encoder alone"),
                    .help = "Test run, takes effect after a restart.",
                    .help2 = "R0: record MP4 without Start CRM Setup.",
                },
                {
                    .name = "R5: start encoder test",
                    .select = crm_menu_encoder_test,
                    .help = "Encodes 27 LiveView frames as CRM, saves only a log.",
                },
                {
                    .name = "Resolution",
                    .priv = &crm_res_preset,
                    .min = 0,
                    .max = 4,
                    .select = crm_menu_res_select,
                    .choices =
                        CHOICES("4K Crop 3728x2100", "4K UHD 3840x2160",
                                "6K FF 5992x3372", "6K FF 6000x3376", "Custom"),
                    .help = "RAW resolution preset for Start CRM Setup.",
                },
                {
                    .name = "Unlock (reboot)",
                    .priv = &crm_rawpro_unlock_cfg,
                    .min = 0,
                    .max = 3,
                    .choices = CHOICES("OFF", "4K Crop (P10)", "6K FF (P11)",
                                       "Both (P11)"),
                    .help =
                        "Boot-time RawPro unlock (takes effect after reboot).",
                },
                {
                    .name = "Status",
                    .update = crm_menu_rawpro_update,
                    .select = crm_menu_quick_snap,
                    .help = "Live Pprch/RawPro state. SET = dump to CRM.LOG.",
                },
                {
                    .name = "Start CRM Setup",
                    .select = crm_menu_full,
                    .help =
                        "Sync preset, check safety, apply table+row, arm HUD.",
                },
                MENU_EOL,
            },
    },
};

/* 1 Hz diagnostic monitor for RawPro md1==3 switchover hangs.
 * Draws 2 yellow lines while LiveView runs (zero FIO during normal operation).
 * If Movie/md1==3 freezes isp_vd for >=3 s after warmup, dumps RP_HANG.LOG +
 * RPDM.LOG once so we can separate ISP deadlock from hard CPU/MMIO bus hang. */
static void crm_evflag_read(uint32_t st_addr, uint32_t exp_arr,
                            uint32_t *out_got, uint32_t *out_exp) {
  uint32_t idx = rd32(st_addr);
  uint32_t id = rd32(st_addr + 0x18u);
  *out_exp = (idx < 3u) ? rd32(exp_arr + idx * 4u) : 0xFFFFu;
  if (id < 64u && rd32(0x0016AE80u + id * 4u) != 0u)
    *out_got = rd32(0xD2402000u + id * 4u) & 0x7FFFu;
  else
    *out_got = 0xFFFFu;
}

static volatile int crm_rpmon_ticks = 0;
static volatile int crm_rpmon_stuck = 0;
static volatile int crm_rpmon_dumped = 0;
static uint32_t crm_rpmon_last_fc = 0u;

static void crm_rpmon_dump_hang(int t, int mv, int m, int m2, int md0, int md1,
                                int ch0, int ch1, int ch2, int en44, int en48,
                                uint32_t rp_g, uint32_t rp_e, uint32_t r1_g,
                                uint32_t r1_e, uint32_t rs_g, uint32_t rs_e,
                                uint32_t ol_g, uint32_t ol_e, uint32_t isp_comp,
                                uint32_t isp_wait, uint32_t isp_vd, uint32_t fc,
                                uint32_t corr) {
  static char buf[3072];
  char *p = buf;
  char *end = buf + sizeof(buf);
  FILE *f;
  int i;
  crm_append(&p, end, "RPM t=%d mv=%d m=%d/%d md=%d/%d ch=%d/%d/%d e=%d/%d\n",
             t, mv, m, m2, md0, md1, ch0, ch1, ch2, en44, en48);
  crm_append(&p, end,
             "EV rp=%X/%X r1=%X/%X rs=%X/%X ol=%X/%X isp=%X/%X miss=%X fc=%d "
             "vd=%d corr=%X\n",
             (unsigned)rp_g, (unsigned)rp_e, (unsigned)r1_g, (unsigned)r1_e,
             (unsigned)rs_g, (unsigned)rs_e, (unsigned)ol_g, (unsigned)ol_e,
             (unsigned)isp_comp, (unsigned)isp_wait,
             (unsigned)(isp_wait & ~isp_comp), (int)fc, (int)isp_vd,
             (unsigned)corr);
  crm_append(
      &p, end,
      "PAT md1b=%08X grd=%08X k1=%08X bs=%d m17=%d/%d m34=%d/%d sl=%08X\n",
      (unsigned)rd32(CRM_RPU_MD1_ADDR), (unsigned)rd32(CRM_RPU_GRD_ADDR),
      (unsigned)rd32(CRM_RPU_KICK1_ADDR), crm_rawpro_bisect_cfg,
      (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u),
      (int)rd32(CRM_RPU_TBL_BASE + 17u * 12u + 8u),
      (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u),
      (int)rd32(CRM_RPU_TBL_BASE + 34u * 12u + 8u),
      (unsigned)rd32(CRM_RPU_SLOT_ADDR));
  crm_append(&p, end, "RAWPRO 0x181550 (14w):");
  for (i = 0; i < 14; i++) {
    if ((i & 7) == 0)
      crm_append(&p, end, "\n  +%02X:", i * 4);
    crm_append(&p, end, " %08X",
               (unsigned)rd32(CRM_RAWPRO_RAM + (uint32_t)i * 4u));
  }
  crm_append(&p, end, "\nSTATE 0x3C20C (24w):");
  for (i = 0; i < 24; i++) {
    if ((i & 7) == 0)
      crm_append(&p, end, "\n  +%02X:", i * 4);
    crm_append(&p, end, " %08X",
               (unsigned)rd32(0x0003C20Cu + (uint32_t)i * 4u));
  }
  crm_append(&p, end, "\nMGR 0x297C4 (28w):");
  for (i = 0; i < 28; i++) {
    if ((i & 7) == 0)
      crm_append(&p, end, "\n  +%02X:", i * 4);
    crm_append(&p, end, " %08X",
               (unsigned)rd32(0x000297C4u + (uint32_t)i * 4u));
  }
  crm_append(&p, end, "\n");
  f = FIO_CreateFile("ML/LOGS/RP_HANG.LOG");
  if (f) {
    FIO_WriteFile(f, buf, (int)(p - buf));
    FIO_CloseFile(f);
  }
  crm_dump_dm_ram("ML/LOGS/RPDM.LOG", 1);
}

static volatile int crm_auto_mmio_ticks = 0;
static volatile int crm_auto_mmio_state = 0; /* 0=idle, 1=running, 2=done */

static void crm_auto_mmio_task(void *arg) {
  (void)arg;
  crm_probe_rawpro_mmio();
  crm_auto_mmio_state = 2;
}

static unsigned int crm_rpmon_cbr(unsigned int ctx) {
  int t, mv, m, m2, md0, md1, ch0, ch1, ch2, en44, en48;
  uint32_t rp_g, rp_e, r1_g, r1_e, rs_g, rs_e, ol_g, ol_e;
  uint32_t isp_comp, isp_wait, isp_vd, fc, corr;
  (void)ctx;
  if (crm_trace_boot_run() != CRM_RUN_OFF) {
    crm_trace_tick(); /* the logger replaces this monitor and the HUD */
    return 0;
  }
  if (!crm_enable && !crm_rawpro_patched) {
    if (is_movie_mode() && lv && !RECORDING) {
      if (crm_auto_mmio_state == 0 && ++crm_auto_mmio_ticks >= 3) {
        crm_auto_mmio_state = 1;
        if (!task_create("crm_mmio", 0x1f, 0x1000, (void *)crm_auto_mmio_task,
                         (void *)0))
          crm_auto_mmio_state = 0;
      } else if (crm_auto_mmio_state == 2 && !gui_menu_shown()) {
        bmp_printf(FONT(FONT_MONO_12, COLOR_GREEN1, COLOR_BLACK), 12, 8,
                   "MMIO_CHK OK M=%X/%X/%X C3=%X/%X   ", (unsigned)crm_mmio_m1,
                   (unsigned)crm_mmio_m2, (unsigned)crm_mmio_m3,
                   (unsigned)crm_mmio_c3c, (unsigned)crm_mmio_c3n);
      }
    }
    return 0;
  }
  if (!crm_enable || !crm_rawpro_unlock_cfg)
    return 0;
  t = ++crm_rpmon_ticks;
  m = (int)rd32(0xF544u);
  m2 = (int)rd32(0xF548u);
  md0 = (int)rd32(CRM_RAWPRO_RAM + 0x18u);
  md1 = (int)rd32(CRM_RAWPRO_RAM + 0x1Cu);
  ch0 = (int)rd32(CRM_RAWPRO_RAM + 0x04u);
  ch1 = (int)rd32(CRM_RAWPRO_RAM + 0x08u);
  ch2 = (int)rd32(CRM_RAWPRO_RAM + 0x0Cu);
  en44 = (int)rd32(0x0003C20Cu + 0x44u);
  en48 = (int)rd32(0x0003C20Cu + 0x48u);
  isp_comp = rd32(0x00017960u);
  isp_wait = rd32(0x00017968u);
  isp_vd = rd32(0x0001798Cu);
  fc = rd32(0x8E60u + 0x40u);
  corr = rd32(0x00015E8Cu);
  mv = is_movie_mode() ? 1 : 0;
  crm_evflag_read(0x000297C4u, 0x0016B608u, &rp_g, &rp_e);
  crm_evflag_read(0x0003C20Cu, 0x00181544u, &r1_g, &r1_e);
  crm_evflag_read(0x0003C28Cu, 0x00181588u, &rs_g, &rs_e);
  crm_evflag_read(0x0003C2D4u, 0x001815C8u, &ol_g, &ol_e);
  if (fc == crm_rpmon_last_fc) {
    crm_rpmon_stuck++;
  } else {
    crm_rpmon_last_fc = fc;
    crm_rpmon_stuck = 0;
  }
  if (!gui_menu_shown() && !crm_hang_alive) {
    bmp_printf(FONT(FONT_MONO_12, COLOR_YELLOW, COLOR_BLACK), 12, 8,
               "RPM t=%d mv=%d m=%d/%d md=%d/%d ch=%d/%d/%d e=%d/%d   ", t, mv,
               m, m2, md0, md1, ch0, ch1, ch2, en44, en48);
    bmp_printf(FONT(FONT_MONO_12, COLOR_YELLOW, COLOR_BLACK), 12, 22,
               "EV rp=%X/%X r1=%X/%X rs=%X/%X isp=%X/%X fc=%d st=%d   ",
               (unsigned)rp_g, (unsigned)rp_e, (unsigned)r1_g, (unsigned)r1_e,
               (unsigned)rs_g, (unsigned)rs_e, (unsigned)isp_comp,
               (unsigned)isp_wait, (int)fc, (int)crm_rpmon_stuck);
  }
  if (!crm_rpmon_dumped && crm_rpmon_ticks >= 2 && crm_rpmon_stuck >= 2 &&
      (mv || md1 == 3)) {
    crm_rpmon_dumped = 1;
    crm_rpmon_dump_hang(t, mv, m, m2, md0, md1, ch0, ch1, ch2, en44, en48, rp_g,
                        rp_e, r1_g, r1_e, rs_g, rs_e, ol_g, ol_e, isp_comp,
                        isp_wait, isp_vd, fc, corr);
    if (!gui_menu_shown() && !crm_hang_alive) {
      bmp_printf(FONT(FONT_MONO_12, COLOR_GREEN1, COLOR_BLACK), 12, 36,
                 "RP_HANG.LOG + RPDM.LOG WRITTEN");
    }
  }
  return 0;
}

static unsigned int crm_mod_init(void) {
  menu_add("Movie", crm_top_menu, COUNT(crm_top_menu));
  crm_trace_boot();
  if (crm_trace_boot_run() == CRM_RUN_ALONE)
    return 0; /* the encoder test needs none of the recorder patches */
  /* Sync outw/outh from selected preset (0..3); preset 4 preserves config. */
  crm_apply_res_preset(crm_res_preset);
  /* 6K FF (unlock 2 or 3) writes 6024x3388@12b = 29.20 MiB/frame -> requires
   * 30 MiB/slot x 6 = 180 MiB > Pool 10 (155.17 MiB). Force Pool 11 (482 MiB)
   * BEFORE crm_apply_pool_patch() runs. */
  if (crm_enable &&
      (crm_rawpro_unlock_cfg == 2 || crm_rawpro_unlock_cfg == 3)) {
    crm_pool_sel = 11;
  }
  /* Pool-remap at BOOT (sec. 59): ML modules load before Canon LiveView /
   * SensorDriverState starts, so apply_patches()'s cli()+64KB ROM remap is
   * safe here.  Doing the same from a menu while LV runs is what produced
   * crash SensorDriverState.c:2841 (test #3).  Playback has no ML menu on
   * R8, so boot is the only LV-off moment we control.  No card I/O here. */
  if (crm_enable && crm_pool_cfg) {
    crm_apply_pool_patch();
    msleep(40);
  }
  if (crm_enable && crm_rawpath_cfg) {
    crm_apply_rawpath_patch();
    msleep(40);
  }
  if (crm_enable && crm_rawpro_unlock_cfg) {
    crm_apply_rawpro_unlock(crm_rawpro_unlock_cfg);
    msleep(40);
  }
  if (crm_enable && crm_rawpath_cfg) {
    crm_apply_enc_probes();
    msleep(40);
  }
  if (crm_enable && crm_rawpath_cfg && crm_bayer_dma_cfg) {
    crm_apply_israw_hook();
    msleep(40);
  }
  if (crm_enable && crm_sr_probe_cfg) {
    crm_apply_sr_probe();
    msleep(40);
  } else if (crm_enable && crm_sr_bypass_cfg) {
    crm_apply_sr_bypass();
    msleep(40);
  }
  if (crm_enable && crm_skip_algs_cfg) {
    crm_apply_skip_algs_patch();
    msleep(40);
  }
  if (crm_enable && crm_small_p20_cfg)
    crm_apply_p20cap_patch();
  /* Auto-log only when the .RUN marker exists (QEMU test / scripted
   * session); never touch the card from MODULE_INIT on a normal card. */
  {
    uint32_t sz = 0;
    if (lv && FIO_GetFileSize(CRM_RUN_MARKER, &sz) == 0) {
      if (crm_enable && crm_autotest)
        crm_autotest_run();
      else
        crm_dump_status();
    }
  }
  return 0;
}

static unsigned int crm_mod_deinit(void) {
  int i;
  crm_trace_stop();
  crm_trace_unpatch();
  crm_prop0a_enable = 0u;
  crm_watch_run = 0;
  crm_hang_run = 0;
  if (crm_sr_probe_patched) {
    unpatch_memory(CRM_SR_PROBE_ADDR);
    unpatch_memory(CRM_SR_PROBE_W1_ADDR);
    msleep(20);
  }
  if (crm_sr_patched) {
    unpatch_memory(CRM_SR_ADDR);
    msleep(20);
  }
  if (crm_enc_probe_patched) {
    unpatch_memory(CRM_PRB_YN_ADDR);
    unpatch_memory(CRM_PRB_YN_W1_ADDR);
    msleep(20);
  }
  if (crm_israw_patched) {
    unpatch_memory(CRM_ISRAW_ADDR);
    unpatch_memory(CRM_ISRAW_W1_ADDR);
    msleep(20);
  }
  if (crm_rawpath_patched) {
    unpatch_memory(CRM_RP_P0A_W0_ADDR);
    unpatch_memory(CRM_RP_P0A_W1_ADDR);
    unpatch_memory(CRM_RP_P0A_W2_ADDR);
    msleep(20);
  }
  if (crm_rawpro_patched) {
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_CODE) {
      unpatch_memory(CRM_RPU_MD1_ADDR);
      unpatch_memory(CRM_RPU_GRD_ADDR);
      unpatch_memory(CRM_RPU_KICK1_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_MD1GRD) {
      unpatch_memory(CRM_RPU_MD1_ADDR);
      unpatch_memory(CRM_RPU_GRD_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_D8MD1) {
      unpatch_memory(CRM_RPU_D8MD1_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_R7CH2) {
      unpatch_memory(CRM_RPU_R7CH2_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_R71CH1) {
      unpatch_memory(CRM_RPU_R71CH1_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_BSEL) {
      unpatch_memory(CRM_RPU_BSEL_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_SLOT) {
      unpatch_memory(CRM_RPU_SLOT_ADDR);
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_CROP) {
      for (i = 0; i < (int)COUNT(crm_rpu_crop_modes); i++) {
        uint32_t a =
            CRM_RPU_TBL_BASE + (uint32_t)crm_rpu_crop_modes[i].mode * 12u;
        unpatch_memory(a + 0u);
        if (crm_rawpro_patched & (int)CRM_RPU_PAT_R7)
          unpatch_memory(a + 8u);
      }
    }
    if (crm_rawpro_patched & (int)CRM_RPU_PAT_FF) {
      for (i = 0; i < (int)COUNT(crm_rpu_ff_modes); i++) {
        uint32_t a =
            CRM_RPU_TBL_BASE + (uint32_t)crm_rpu_ff_modes[i].mode * 12u;
        unpatch_memory(a + 0u);
        if (crm_rawpro_patched & (int)CRM_RPU_PAT_R7)
          unpatch_memory(a + 8u);
      }
    }
    msleep(20);
  }
  /* Give the watcher task a chance to leave our code before the module is
   * unloaded (it sleeps 50 ms per iteration). */
  for (i = 0; i < 60 && crm_watch_alive; i++)
    msleep(25);
  for (i = 0; i < 60 && crm_hang_alive; i++)
    msleep(25);
  crm_bp_run = 0;
  for (i = 0; i < 60 && crm_bp_alive; i++)
    msleep(25);
  for (i = 0; i < 60 && crm_auto_mmio_state == 1; i++)
    msleep(25);
  return 0;
}

MODULE_INFO_START()
MODULE_INIT(crm_mod_init)
MODULE_DEINIT(crm_mod_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
MODULE_CBR(CBR_SECONDS_CLOCK, crm_rpmon_cbr, 0)
MODULE_CBRS_END()

MODULE_CONFIGS_START()
MODULE_CONFIG(crm_enable)
MODULE_CONFIG(crm_container)
MODULE_CONFIG(crm_bpp)
MODULE_CONFIG(crm_rawidx)
MODULE_CONFIG(crm_outw)
MODULE_CONFIG(crm_outh)
MODULE_CONFIG(crm_tableidx)
MODULE_CONFIG(crm_tail6)
MODULE_CONFIG(crm_tail7)
MODULE_CONFIG(crm_mechaless)
MODULE_CONFIG(crm_autotest)
MODULE_CONFIG(crm_force_row)
MODULE_CONFIG(crm_arm)
MODULE_CONFIG(crm_lv_stop)
MODULE_CONFIG(crm_armgate_cfg)
MODULE_CONFIG(crm_pool_cfg)
MODULE_CONFIG(crm_pool_sel)
MODULE_CONFIG(crm_pool20_cfg)
MODULE_CONFIG(crm_rawpath_cfg)
MODULE_CONFIG(crm_bayer_dma_cfg)
MODULE_CONFIG(crm_sr_bypass_cfg)
MODULE_CONFIG(crm_sr_probe_cfg)
MODULE_CONFIG(crm_p0a_mask)
MODULE_CONFIG(crm_res_preset)
MODULE_CONFIG(crm_rawpro_unlock_cfg)
MODULE_CONFIG(crm_rawpro_bisect_cfg)
MODULE_CONFIG(crm_skip_algs_cfg)
MODULE_CONFIG(crm_small_p20_cfg)
MODULE_CONFIG(crm_crash_rec_cfg)
MODULE_CONFIG(crm_quiet_cfg)
MODULE_CONFIG(crm_hangwatch_cfg)
MODULE_CONFIG(crm_run)
MODULE_CONFIG(crm_lvraw_cfg)
MODULE_CONFIG(crm_evlog_cfg)
MODULE_CONFIG(crm_mvrparam0)
MODULE_CONFIG(crm_force_mvrparam)
MODULE_CONFIG(crm_mech_patch)
MODULE_CONFIG(crm_mvr0_patch)
MODULE_CONFIG(crm_moviesize)
MODULE_CONFIG(crm_gop)
MODULE_CONFIG(crm_quality)
MODULE_CONFIG(crm_field)
MODULE_CONFIG(crm_chroma)
MODULE_CONFIG(crm_fps)
MODULE_CONFIG(crm_filefps)
MODULE_CONFIG(crm_bp_hud)
MODULE_CONFIGS_END()

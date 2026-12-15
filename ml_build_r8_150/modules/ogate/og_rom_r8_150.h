/* Canon EOS R8 firmware 1.5.0: ROM addresses and stock/new values used by ogate.
 * Data only. Moved verbatim from ogate.c. */
#ifndef OG_ROM_R8_150_H
#define OG_ROM_R8_150_H

#define OG_INSN_ADDR 0xE0C9C110u /* mov.w r4, #4096 */
#define OG_INSN_OLD 0x5480F44Fu  /* little-endian u32 of "4F F4 80 54" */
#define OG_LOOKUP 0xE0C9C0EAu    /* int vsize(int mode, int subarg) */
/* ---- Canon Aspect API test (rounds 101-107) ---------------------------
 * R8 firmware ships the setter itself:
 *   int lv_set_multi_aspect(int *aspect)   @ 0xE07231EC
 *     asm: ldr r0,[r0]; cmp r0,#16; bcs return 0;
 *          r0 = *(0xE0723514) = 0x80040054 (PROP_IMAGE_ASPECT_RATIO)
 *          r1 = &value; r2 = 4; bl property_write(0xE085AFDE)
 * Reading the live property back proves whether the Canon path accepted it.
 * Low risk: it goes through PropMgr exactly like the camera's own menu does.
 * The 16:9 slot is 7 (canon-r5-mod uses the same property and slot).
 */
#define OG_FN_LV_SET_MULTI_ASPECT 0xE07231ECu
#define OG_FN_PROP_GET 0xE085B5FAu /* (prop, &ptr, &len) -> rc */
/* ---- Layer 6: playback size index (round 121) -------------------------
 * R8's MVP_GetMovieSize is at 0xE0B195BA (reached from FA_MVP_GetMovieSize
 * 0xE013F094 by a tail call). It classifies the clip from the player object:
 *
 *   e0b195c4  ldr.w r1,[r0,#0xA90]   ; width
 *   e0b195c8  cmp.w r1,#3840
 *   e0b195cc  beq   3840_case
 *   e0b195ce  cmp.w r1,#1920
 *   e0b195d2  beq   1920_case
 *   3840_case:
 *   e0b195d6  ldr.w r1,[r0,#0xA94]   ; height
 *   e0b195da  cmp.w r1,#2160         ; ONLY 2160 is accepted
 *   e0b195de  bne   done             ; <-- this is what we neutralise
 *   e0b195e0  movs  r4,#1            ; UHD index
 *
 * canon-r5-mod does the same thing on R6 ("playback size index maps 3840 x any
 * height to the UHD index", og_pb_words 0xE04EFB84/B98). Patching the 4 bytes
 * at 0xE0B195DC turns `bne` (0xD1xx) into `b` (0xE0xx) while keeping the cmp.w
 * low half, so a 3840-wide clip of ANY height - e.g. the open gate 3840x2560 -
 * is classified as UHD instead of failing the height check. The 1920 branch is
 * already harmless: its `bne` has offset 0 (no-op).
 */
#define OG_PB_SIZEIDX_ADDR 0xE0B195DCu
#define OG_PB_SIZEIDX_OLD                                                      \
  0xD1076F07u /* cmp.w low half + bne.n +7 (skip the accept) */
/* The stock branch SKIPS the acceptance: `bne` jumps to 0xE0B195F0 where r4 is
 * still -1 (reject). Round 121 turned it into `b.n` (0xE007...), which jumps
 * there UNCONDITIONALLY and so rejected even a stock 3840x2160 clip. The fix is
 * a NOP: the `cmp.w` stays for reference and `movs r4,#1` always runs, so 3840
 * x ANY height is accepted. Verified with objdump: e0b195da  f5b1 6f07  cmp.w
 * r1,#2160 e0b195de  d107       bne.n 0xe0b195f0   <-- stock: skip accept
 *   e0b195e0  2401       movs  r4,#1        <-- acceptance
 *   e0b195e2  e005       b.n   0xe0b195f0
 * New word keeps the cmp.w low half 0x6F07 and makes 0xDE = 0xBF00 (nop). */
#define OG_PB_SIZEIDX_NEW 0xBF006F07u /* cmp.w low half + nop */
/* MovieDS::MovPlayer.c @ 0xE0B15C98 (same 0xE0B10000 page -> 0 extra MMU
 * pages): After bl mvpCheckCompatiTable, force the OK branch (beq -> b.n
 * 0xe0b15caa) so non-2160 heights (2560/1608/1424) and >120 Mbps bitrates pass
 * compatibility check. */
#define OG_PB_COMPATI_OK_ADDR 0xE0B15C98u
#define OG_PB_COMPATI_OK_OLD 0xD00607C0u /* lsls r0,r0,#31; beq.n +6 */
#define OG_PB_COMPATI_OK_NEW 0xE00607C0u /* lsls r0,r0,#31; b.n   +6 */
/* MovieDS::MovPlayer.c:5203 MVP_GetMovieSizeIndex (same 0xE0B10000 page -> 0
 * extra MMU pages): 0xE0B19EB6: cmp r1,r2 (2160); beq 0xe0b19eca; else
 * ASSERT(5203) -> CRASH73.LOG! Turn beq into unconditional b.n 0xe0b19eca (movs
 * r4,#3) so 3840 x ANY passes. */
#define OG_PB_SZIDX2_ADDR 0xE0B19EB6u
#define OG_PB_SZIDX2_OLD 0xD0074291u /* cmp r1,r2; beq.n +7 */
#define OG_PB_SZIDX2_NEW 0xE0074291u /* cmp r1,r2; b.n   +7 */
/* ---- M5: encoder size classifier (round 130) -------------------------
 * 0xE05ADA50 maps an encoder width to the matching height:
 *   cmp #1920 ; mov r1,#1080 ; ... lsls r1,#1 (=2160) ; cmp #3840 -> 0xE05ADABC
 * and the 3840 branch is:
 *   e05adabc 428e      cmp  r6, r1        ; r6 = height, r1 = 2160
 *   e05adabe d10e      bne  0xe05adade    ; <-- anything but 2160 is REJECTED
 *   e05adac0 2003      movs r0, #3       ; size index 3 (UHD)
 * R6's equivalent (0xE03B85AC, stock 0x2703D10D {bne,movs r7,#3}) was patched
 * the same way. Turning `bne` into `nop` makes 3840 x ANY height take index 3,
 * which is what a 3840x2560 open gate clip needs.
 */
#define OG_ENC_CLASS_ADDR 0xE05ADABCu
#define OG_ENC_CLASS_OLD 0xD10E428Eu /* cmp r6,r1 ; bne (reject) */
#define OG_ENC_CLASS_NEW                                                       \
  0xBF00428Eu /* cmp r6,r1 ; nop  (accept any height)                          \
               */
/* ---- R1/MS: OutImageSize height (round 146) ----------------------------
 * 0xE1F64724 is Canon's per-mode OutImageSize table, 16-byte records {W,H,0,0},
 * indexed by COL[mode] (table 0xE138DFE4). Proven in round 144: the reader at
 * 0xE03900AC logs "OutImageSize[%d:%d:%d]" and defaults to movw r1,#6192 /
 * movw r0,#4120 - i.e. 4120 IS the full-sensor output height (4000 image + OB).
 *
 *   col  6 (mode 55/56) : rec 0xE1F64784  W=6192  H=3496  (16:9 readout)
 *   col 13 (mode 54)    : rec 0xE1F647F4  W=6192  H=3496  (16:9 readout)
 *   col 12 (mode 58)    : rec 0xE1F647E4  W=6192  H=4120  (full height, stock
 * ref)
 *
 * Raising H to 4120 is the smallest possible Open Gate lever: two data words,
 * no code and no mode->col table touched. Stock-checked and revertible.
 */
#define OG_IMGH_COL6_ADDR 0xE1F64788u
#define OG_IMGH_COL13_ADDR 0xE1F647F8u
#define OG_IMGH_STOCK 3496u
/* ---- R149/R150: sensor readout window (round 151) ---------------------
 * 0xE1034920 is Canon's per-mode sensor readout window table, 64-byte blocks.
 * Each of the three words at +0x30/+0x34/+0x38 decodes as {u16 W, u16 H}
 * (verified over 16 blocks: every one yields a sane aspect ratio, W<=6000,
 * H<=4000). Block 2 (0xE10349A0) is the 16:9 movie window and block 0 is the
 * full 3:2 window with the SAME width:
 *
 *   blk0 @0xE1034920: w1=(5832,4000) w2=(5400,4000)   <- 3:2 full, already
 * exists blk2 @0xE10349A0: w1=(5832,3368) w2=(5400,3368)   <- 16:9 movie
 *
 * Everything else in blk0 and blk2 is identical, so raising blk2's two heights
 * from 3368 to 4000 turns the movie window into the full 3:2 window. Width is
 * untouched. Stock-checked, revertible, RAM-only (no flash write).
 */
#define OG_SENWIN_W1_ADDR 0xE10349D0u
#define OG_SENWIN_W2_ADDR 0xE10349D4u
#define OG_SENWIN_W1_OLD 0x0D2816C8u /* {5832,3368} */
#define OG_SENWIN_W1_NEW 0x0FA016C8u /* {5832,4000} */
#define OG_SENWIN_W2_OLD 0x0D281518u /* {5400,3368} */
#define OG_SENWIN_W2_NEW 0x0FA01518u /* {5400,4000} */
/* ------------------------------------------------------------------ *
 * Second, independent experiment: the movie recording-size table.
 *
 * 0xE1F80BAC holds 41 records of 20 bytes  {width, height, code, idx, idx}.
 * Records 7..13 are the 3840x2160 (4K UHD) family; records 0..6 are 4096x2160.
 * This rewrites the HEIGHT of the 3840x2160 records so one hardware run can
 * answer "does the encoder read its frame height from this table?". The table
 * is inside page 0xE1F80000, already in the MMU remap set.
 * ------------------------------------------------------------------ */
/* R171: the four scaler records that map 6000 wide -> 3840 wide.
 * Shape: { outW, inW, outH, inH-1 } = { 3840, 6000, 2160, 3374 }.
 * 6000 x 3375 -> 3840 x 2160. No static pointer exists to them (the cluster is
 * reached through a dynamic base), so they are REPORTED ONLY until a hardware
 * run proves they are the live source. */
#define OG_SCALER_R0 0xE22CAB9Cu
#define OG_SCALER_R1 0xE22CAC0Cu
#define OG_SCALER_R2 0xE22DA668u
#define OG_SCALER_R3 0xE22DA738u
#define OG_TBL_BASE 0xE1F80BACu
#define OG_ENC_TBL 0xE2229208u
/* Patch #7 (Dot 2 — R6 OG_DEV_* full 2-pipe band/pyramid/DMA/scaler RAM copy):
 * Engine::PprchMvDevelop.c (0xE22C3E80, 32 x 0x57C, rec[19]=0xE22CA6B4) and
 * Engine::PprchMvDevelopMultDirect.c (0xE22D9D50, copy from -0x20 header at
 * 0xE22D9D30, md[0]=0xE22D9D60). Only 2 ROM literal patches (0xE021370C and
 * 0xE02138A8), saving 6 MAX_PATCHES slots vs patching 8 ROM words individually.
 */
#define OG_DEV_BASE 0xE22C3E80u
#define OG_DEV_LIT 0xE021370Cu
#define OG_MD_COPY_BASE 0xE22D9D30u
#define OG_MD_LIT_STOCK 0xE22D9D50u
#define OG_MD_LIT 0xE02138A8u
/* Patch #8 (V3.5, R6 S1+S2+S3+S4+S5+S6 ported 1:1): EncDrvWrapper.c encoder
 * size. Module: Current/MovieDriverWrapper/Prima/EncDrvWrapper.c (string
 * @0xE05CEEF0).
 *
 *   e05cf098  push {r4,r5,r6,lr}
 *   e05cf09a  mov.w r3,#4320
 *   e05cf09e  asrs  r4,r3,#1        ; r4 = 2160
 *   e05cf0a0  asrs  r5,r3,#2        ; r5 = 1080
 *   e05cf0a6  tbb   [pc,r0]         ; table @0xE05CF0AA, 10 bytes
 *   e05cf0c4  mov.w r0,#4096  \  idx3 (DCI 4K)
 *   e05cf0c8  b.n   0xE05CF0CE |  falls through
 *   e05cf0ca  mov.w r0,#3840  /  idx5 (UHD 3840)  <== the R8 4K movie mode
 *   e05cf0ce  str   r0,[r1]         ; width out
 *   e05cf0d0  str   r4,[r2]         ; height out = 2160
 *   e05cf0d2  pop   {r4,r5,r6,pc}
 *
 * V3.2 shipped only S4/S5/S6 and was BROKEN: it overwrote 0xE05CF0CA, which is
 * exactly where the TBB sends index 5, so the UHD path jumped straight into the
 * middle of the new body and never stored the width. R6 solved this with its
 * S1/S2 words (it also rewrote the TBB entry). We do the same:
 *   S1 @0xE05CF0AC  TBB: index5 0x10 -> 0x0D  (both idx3 and idx5 ->
 * 0xE05CF0C4) S2 @0xE05CF0C4  mov.w r0,#4096 -> movw r0,#3840 S4 @0xE05CF0C8
 * b.n + mov.w r0,#3840 -> str r0,[r1] ; movw r0,#<th> (lo) S5 @0xE05CF0CC mov.w
 * r0,#3840 (hi) + str r0,[r1] -> movw<hi> ; str r0,[r2] S6 @0xE05CF0D0  str
 * r4,[r2] ; pop -> pop ; pop (dead) 2560 cannot be a Thumb modified immediate
 * (two non-adjacent bits), hence movw. NOTE: a DCI-4096 request now also
 * returns 3840x<th>; R8 offers no 4096 movie mode, and leaving idx3 on stock
 * code would need 6 more bytes we do not have. */
#define OG_ENCSZ_TBB 0xE05CF0ACu
#define OG_ENCSZ_TBB_OLD 0x10230D23u /* idx2=23 idx3=0D idx4=23 idx5=10 */
#define OG_ENCSZ_TBB_NEW                                                       \
  0x0D230D23u /* idx5 10 -> 0D : UHD joins the 0C4 body */
#define OG_ENCSZ_S2 0xE05CF0C4u
#define OG_ENCSZ_S2_OLD 0x5080F44Fu /* mov.w r0,#4096 */
#define OG_ENCSZ_S4 0xE05CF0C8u
#define OG_ENCSZ_S4_OLD 0xF44FE001u
#define OG_ENCSZ_S5 0xE05CF0CCu
#define OG_ENCSZ_S5_OLD 0x60086070u
#define OG_ENCSZ_S6 0xE05CF0D0u
#define OG_ENCSZ_S6_OLD 0xBD706014u
#define OG_ENCSZ_S6_NEW 0xBD70BD70u
#define OG_LIVE_W1_OLD 0x0D2816C8u /* 5832 x 3368 */
#define OG_LIVE_W1_NEW 0x0FA016C8u /* 5832 x 4000 */
#define OG_LIVE_W2_OLD 0x0D281518u /* 5400 x 3368 */
#define OG_LIVE_W2_NEW 0x0FA01518u /* 5400 x 4000 */
/* Patch #10 (V3.4, R6 method): patch the LIVE RAM copies of the 4K frame size.
 * The hardware ogprobe run found FIVE consecutive {u32 w; u32 h;} pairs holding
 * 3840 x 2160 in RAM:
 *     0x00023604 0x00023634 0x0002363C 0x00023644 0x0002364C   (h at +4)
 * These sit next to the MovieServoState global (0x00023664) and PostDev ctx
 * (0x000239F8) - i.e. the live movie pipeline state, not the ROM tables.
 * Patching ROM (EncDrvWrapper S4/S5/S6) does nothing if Canon reads these
 * instead, exactly like the sensor readout window (patch #9). Zero MAX_PATCHES
 * slots. */
#define OG_ENC_LIVE_LO 0x00023200u
#define OG_ENC_LIVE_HI 0x00024000u
/* Lifecycle/heap snapshot for the 4K50 Open Gate investigation (analysis/CLAUDE_PLAN_CVRAM.md
 * B-instr, fixed per analysis/CLAUDE_REREVIEW_CVRAM.md section 7). Read-only RAM reads; emitted
 * through ogate_log_ram so nothing touches the card while recording. Layout (ROM 0xE076EA72 TBB
 * + 0xE076EC22):
 *   ctx = *(u32*)0x15D64; refA = ctx+0x0C (Suite A), refB = ctx+0x18 (Suite B),
 *   sA = *(ctx+0x38) partition object of Suite A, sB = *(ctx+0x3C) partition object of Suite B,
 *   heap id -> struct at ctx + {5:0x13C, 11:0x154}, struct = {magic, used@+4, size@+8, base@+0x10},
 *   b5sz = ctx+0x74 (block 1 of sA = heap 5), b11sz = ctx+0xA4 (block 1 of sB = heap 11),
 *   partition entry idx: ptr +idx*24+8, base64 +idx*24+0x10 (what the heap really uses,
 *   getter 0xE01226D2), size +idx*24+0x18.
 * Dangling pointers: Free RecWork (0xE07715B6) frees ctx+0x150/0x154/0x158 but only clears
 * ctx+0x3C; the Suite A close (0xE07713BC) frees +0x138/+0x13C and only clears ctx+0x38. So a
 * heap is reported only while its suite pointer is non-zero (and, for heap 11, refB > 0);
 * otherwise "FREED". A magic mismatch on an open suite prints the values flagged "MAG?". */
#define OG_MRR_CTX_PTR  0x00015D64u
/* Canon's REC path logs from MovieRecorder ("mvr..."/[MR]) and CameraController. The
 * keypress CBR is proven not to see the REC event in movie LiveView, and a REC that fails
 * before RECORDING rises leaves no other signal, so scan the newest ring slots for those
 * message bodies instead. Called from the 200 ms watchdog while armed. */
#define OG_DM_OBJ_PTR 0x00004D80u
/* Patch #11 (V3.6): the ORCA parameter builder of Prima::ImgDevOrcaParam.c.
 * Module string: "Prima::ImgDevOrcaParam.c" @0xE017DFD8 / @0xE017E99C.
 *
 *   e017e86c  push  {r4,lr}
 *   e017e870  str   r2,[r0,#0]        ; out[0]  = 1
 *   e017e880  mov.w r2, #4096         ; default width
 *   e017e884  ldrb.w r3,[r1,#44]      ; size index
 *   e017e888  mov.w r1, #2160         ; <<< default HEIGHT  (the 400 green
 * rows) e017e88c  cmp   r3, #8 e017e890  tbb   [pc, r3]          ; switch index
 * 0..7 e017e89c  str   r2,[r0,#4]        ; out[+4]  = width e017e89e  strd
 * r2,r1,[r0,#16]    ; out[+16] = width, out[+20] = HEIGHT e017e8a4  mov.w r1,
 * #2048 ; 0xE017E8AC mov.w r1,#1080   (FHD case) e017e8b4  mov.w r2, #3840 (UHD
 * case)
 *
 * 2160 cannot stay: measured on the R8 (MVI_7357/7358) the encoder already
 * writes 2560 rows but the develop only fills 2160 of them, so the bottom
 * 400 rows are uninitialised DDR. 2560 is not a Thumb modified immediate
 * (its two bits are 2 apart in a rotated 8-bit pattern) -> use movw. */
#define OG_ORCAP_H 0xE017E888u
#define OG_ORCAP_H_OLD 0x6107F44Fu /* mov.w r1,#2160 */
/* Patch #12 (V3.7): Upstream ORCA / MovieRecorder / DevelopIO 4K height (9
 * slots). Proven by arm-none-eabi-objdump against gang100.bin (R8 1.5.0): 1)
 * OrcaDS::OrcaCtrlUtil.c @ 0xE09D1BF2 (size switch, identical to
 * EncDrvWrapper):
 *      - 0xE09D1C08: TBB idx5 (UHD 3840) 0x12 -> 0x0F (jumps to 0xE09D1C22)
 *      - 0xE09D1C22..C2F: movw r0,#3840; str r0,[r1]; movw r0,#th; str r0,[r2];
 * pop (5 aligned 32-bit words: 0xE09D1C08, C20, C24, C28, C2C; leaves FHD=1080
 * & 8K=4320 intact) 2) MovieDS::MovieRecorder.c #1 @ 0xE07BCDE0: mov.w r2,#2160
 * -> movw r2,#th (1 word) 3) MovieDS::MovieRecorder.c #2 @ 0xE07BD136
 * (halfword-aligned -> 2 aligned words 0xE07BD134 & 0xE07BD138): mov.w r2,#2160
 * -> movw r2,#th 4) DevCommon/DevelopIO.c @ 0xE0B84F24: mov.w r4,#2160 -> movw
 * r4,#th (1 word) */
#define OG_ORCAC_TBB 0xE09D1C08u
#define OG_ORCAC_TBB_OLD 0x17241224u
#define OG_ORCAC_TBB_NEW 0x17240F24u
#define OG_ORCAC_C20 0xE09D1C20u
#define OG_ORCAC_C20_OLD 0xF44FBD70u
#define OG_ORCAC_C24 0xE09D1C24u
#define OG_ORCAC_C24_OLD 0xE0015080u
#define OG_ORCAC_C28 0xE09D1C28u
#define OG_ORCAC_C28_OLD 0x6070F44Fu
#define OG_ORCAC_C2C 0xE09D1C2Cu
#define OG_ORCAC_C2C_OLD 0x60136008u
#define OG_ORCAC_C2C_NEW 0xBD706010u
#define OG_MOVREC1_H 0xE07BCDE0u
#define OG_MOVREC1_H_OLD 0x6207F44Fu
#define OG_MOVREC2_LO 0xE07BD134u
#define OG_MOVREC2_LO_OLD 0xF44F5A87u
#define OG_MOVREC2_HI 0xE07BD138u
#define OG_MOVREC2_HI_OLD 0xF44F6207u
#define OG_DEVIO_H 0xE0B84F24u
#define OG_DEVIO_H_OLD 0x6407F44Fu
#define OG_ORCADISP_1_ADDR                                                     \
  0xE09E7A88u /* word aligned cmp.w r1, #2160                 */
#define OG_ORCADISP_2_ADDR                                                     \
  0xE09E8154u /* aligned word spanning hi16(cmp) + bne.n ..160 */
#define OG_ORCADISP_1_OLD                                                      \
  0x6F07F5B1u /* cmp.w r1, #2160                              */
#define OG_ORCADISP_2_OLD                                                      \
  0xD1036F07u /* u32 @0xE09E8154 = [..154]=6F07 [..156]=D103  */
/* Patch #13 (V4.0, R6 OG_BLOB_PTRS 1:1 port — surgical Slot #7 3496 -> 4120):
 * Proven by objdump of ImageSequence::ImageSequenceParam.c @ 0xE0B73512,
 * real R8 hardware blobs (OG_CMOS_HW.BIN / OG_DIGIC_HW.BIN), and CRASH32.LOG:
 *   *(0x00009384) = LIVE CMOS BLOB POINTER  (real R8: 0x42EE2944)
 *   *(0x00009388) = LIVE DIGIC BLOB POINTER (real R8: 0x42EEC15C)
 *
 * Exact R6 formula (+624 rows = +156 quads of 4 rows):
 *   - 5 DIGIC window regs (0xD2412B04/0C/10, 0xD2412594/A4): 0x0DA7 -> 0x1017
 *   - BOTH DIGIC readout HD-1 copies (0xD2413064 @ +0x3EC4 & +0x4B4C):
 *       0x041B (1051) + 156 = 0x04B7 (1207)  (exact R6 formula: +delta_quads!)
 *   - 1 CMOS ModeInit row-count word (+0x43B0):
 *       0x03690001 (873) -> 0x04050001 (1029, +156 quads = 4120 rows)
 *   - Leaves ALL Movie/DAF/INT-10h registers of Slot #7 100% untouched
 * (avoiding Prima::SensorDriverState.c:2858 INT-10h assert seen when cloning
 * Slot #1). Zero MAX_PATCHES slots (RAM write). Full stock verification + clean
 * revert. */
#define OG_R8_CMOS_PTR 0x00009384u
#define OG_R8_DIGIC_PTR 0x00009388u
#define OG_R8_CMOS_ROWS_OLD 0x03690001u
#define OG_R8_CMOS_ROWS_NEW 0x04050001u
/* Prima::HivshdPath.c @ 0xE0D75E66 ("imcg_sap_hivshd_bypass"):
 *   RAM 0x00021F3C (0x00021F34 + 8) = 1 bypasses HIVSHD vertical shading (0 ROM
 * slots). */
#define OG_HIVSHD_BYPASS_RAM 0x00021F3Cu
/* Prima::OrbitParam.c (SAP Orbit stage) reads its register-write blob from
 * live RAM .data at 0x00022674 (copied from ROM 0xE2336F0C, delta 0xE2314898).
 * Entry 1 (row 6 / row 13, 0x0002269C) clips SAP to 3496 rows via
 * 0xD24148C8/D0 = 0x0DA7182F (3495 x 6191); entry 0 uses 0x1017182F (4120). */
#define OG_ORBIT_RAM_REG0 0x0002269Cu /* 0xD24148C8 */
#define OG_ORBIT_RAM_VAL0 0x000226A0u /* 0x0DA7182F -> 0x1017182F */
#define OG_ORBIT_RAM_REG1 0x000226ACu /* 0xD24148D0 */
#define OG_ORBIT_RAM_VAL1 0x000226B0u /* 0x0DA7182F -> 0x1017182F */
/* Patch #18 (Dot 1 — R6 #6 PprchMvRawPro RAM copy + 1 ROM literal redirect):
 * Copy 0xE22434E0..0xE2246300 (11808 B), rebase internal pointers, patch 3
 * movie 4K records (0xE2243C8C, 0xE2243F98, 0xE224409C) and 2 side records
 * (0xE22452E4, 0xE22453F8) to 4120/4020 rows, then redirect literal 0xE0C0BA50.
 */
#define OG_MVRAW_LO 0xE22434E0u
#define OG_MVRAW_HI 0xE2246300u
#define OG_MVRAW_LIT 0xE0C0BA50u
/* Patch #19 (Dot 1 — Engine::SapInOut.c RAW buffer tables copy + 2 ROM
 * literals): tbl0 (50 x 12 B @ 0xE1F6C6C8, lit 0xE0BE26D0): expand all 14
 * full-frame 4K entries (pprch 0..6, 13, 25..30) from (6048 x 3388) -> (6048 x
 * 4020). tbl1 (50 x 12 B @ 0xE1F6CAC4, lit 0xE0BE26D4): expand the exact same
 * 14 sub-RAW entries from (1004 x 564) -> (1004 x 668), matching RawShrink sub2
 * output height (2008x1340 -> crop(y=2, h=1336) -> 1004x668). */
#define OG_SAPIO_TBL 0xE1F6C6C8u
#define OG_SAPIO1_TBL 0xE1F6CAC4u
#define OG_SAPIO_LIT 0xE0BE26D0u
#define OG_SAPIO1_LIT 0xE0BE26D4u
/* Patch #20 (Dot 1 — R6 #7 Prima::ObIntegParam.c OB size table copy + 1 ROM
 * literal): 86 entries x 8 B @ 0xE222C83C: expand all 15 entries of (6024 x
 * 3388) -> 4020. */
#define OG_OBI_TBL 0xE222C83Cu
#define OG_OBI_LIT 0xE0CB40C4u
/* Patch #23 (Engine::PprchMvShadingItg.c @ 0xE22AB9B0, literal 0xE0CC3138):
 * rec[0] (+0xC8) and rec[7] (+0x3D8) both carry 6024x3388 (crop 6008x3380).
 * Expand to 6024x4020 (crop 6008x4012) and update vertical tile counts:
 * [20]=(ceil(4012/16)<<16)|2=0x00FB0002, [24]=(16<<16)|8=0x00100008,
 * [25]=5<<16=0x00050000. */
#define OG_SHDITG_BASE 0xE22AB9B0u
#define OG_SHDITG_LIT 0xE0CC3138u
/* Patch #16 (V4.2, R6 MemoryNavigator RAW ring port for R8 active_map=7):
 * Real hardware OGPROBE.LOG confirmed active_map=7 (Region 4 total =
 * 0x04D55300): m7[0x01] @ m+0x1398: {reg=4, ofs=0x0,        sz=0x00CC0000,
 * cnt=3}  (12.75M = 4096*2176*1.5) m7[0x12] @ m+0x14A8: {reg=4, ofs=0x02640000,
 * sz=0x0138A980, cnt=2}  (19.54M = 6048*3388) Lowering m7[0x01].cnt 3 -> 2
 * while raising m7[0x01].sz 0x00CC0000 -> 0x00F00000 (15.00M = 4096*2560*1.5)
 * avoids the 2.25M YUV overlap, and leaves room for m7[0x12] @ ofs=0x01E00000,
 * sz=0x017A0000 (23.625M x 2 > 6048*4020 = 0x0172FC80, total end 0x04D40000 <=
 * 0x04D55300). */
#define OG_MNAV_PTR 0x000088BCu
#define OG_MNAV_E00_SZ_OLD 0x02A70000u
#define OG_MNAV_E00_SZ_NEW 0x02800000u /* 40.00M x 2 = 80.00M in reg 3 */
#define OG_MNAV_E00_CNT_OLD 3u
#define OG_MNAV_E00_CNT_NEW 2u
#define OG_MNAV_E01_SZ_OLD 0x00CC0000u
#define OG_MNAV_E01_SZ_NEW 0x00F00000u
#define OG_MNAV_E01_CNT_OLD 3u
#define OG_MNAV_E01_CNT_NEW 2u
#define OG_MNAV_E12_OFS_OLD 0x02640000u
#define OG_MNAV_E12_OFS_NEW 0x01E00000u
#define OG_MNAV_E12_R4_OFS 0x00000000u /* 23.625M x 3 = 70.875M in reg 4 (end 0x046E0000 <= 0x04D55300) */
#define OG_MNAV_E12_SZ_OLD 0x0138A980u
#define OG_MNAV_E12_SZ_NEW 0x017A0000u
/* Patch #21 (R6 og_memmap_words twin — Prima::DevPathParam.c 0xE1042D58 +
 * Prima::DevPathProductParam.c 0xE104B228, 85 x 0x190 byte-for-byte twin):
 * Only 4 ROM literals reference these two tables (0xE074D6D8/0xE074DAD4 ->
 * 0xE1042D58 and 0xE0173154/0xE01733A8 -> 0xE104B228). Copy once to RAM
 * (34,000 B), patch all 6 full-frame 4K records (+0x6C/+0x78, aligned +0x10/
 * +0x98, RAW +0x130, YUV +0x170), and redirect all 4 ROM literals. */
#define OG_DEVPATH_BASE 0xE1042D58u
#define OG_DEVPATH_PROD_BASE 0xE104B228u
#define OG_DEVPATH_LIT0 0xE074D6D8u
#define OG_DEVPATH_LIT1 0xE074DAD4u
#define OG_DEVPATH_LIT2 0xE0173154u
#define OG_DEVPATH_LIT3 0xE01733A8u
/* ---- Direction A: R6 OG_LVCAP twin ----
 * 0xE1393C9C is the ONLY row -> sensor_slot map in the whole 64 MB ROM
 * (verified: one u32 copy, zero u8/u16 copies).  Mode2Row(0xE0B26EB8) maps 4K
 * 24/25/30p (imager_mode 0x1B/0x36) to row 13, so 0xE1393CD0 = slot 6 (16:9
 * 6192x3496). Writing 0 there makes the firmware program factory Slot #0
 * instead, whose DIGIC blob already carries HEAD 6192x4120, readout 1030 HDs,
 * HD-1 = 797 and untouched CMOS ModeInit/SR lists - i.e. Canon's own factory
 * 3:2 sequence. Stock-checked and revertible; 1 ROM slot; keep_rom_memtype
 * keeps the flash cache attributes of the 0xE1300000 supersection
 * (aegrid/timing already live there). */
#define OG_SLOT_ROW6_ADDR 0xE1393CB4u
#define OG_SLOT_ROW6_OLD 6u
#define OG_SLOT_ROW6_NEW 0u
#define OG_SLOT_ROW13_ADDR 0xE1393CD0u
#define OG_SLOT_ROW13_OLD 6u
#define OG_SLOT_ROW13_NEW 0u
#define OG_DAFMODE_W0_ADDR 0xE0C2277Cu
#define OG_DAFMODE_W0_OLD 0xD03B2833u
#define OG_DAFMODE_W0_NEW 0xD0392833u
#define OG_DAFMODE_W1_ADDR 0xE0C227A4u
#define OG_DAFMODE_W1_OLD 0x3F35373Fu
#define OG_DAFMODE_W1_NEW 0x3F35353Fu
#define OG_DAFCAP_MAIN_BASE 0xE1397E48u
#define OG_DAFCAP_FACT_BASE 0xE1398244u
#define OG_DAFCAP_MAIN_LIT 0xE0731A14u
#define OG_DAFCAP_FACT_LIT 0xE07318B0u

#endif

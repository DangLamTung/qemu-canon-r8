/* Canon EOS R8 firmware 1.5.0: ROM addresses and stock/new values used by ogate.
 * Data only; see analysis/OGATE_PATCH_NOTES.md for the longer notes. */
#ifndef OG_ROM_R8_150_H
#define OG_ROM_R8_150_H

#define OG_INSN_ADDR 0xE0C9C110u /* mov.w r4, #4096 */
#define OG_INSN_OLD 0x5480F44Fu  /* little-endian u32 of "4F F4 80 54" */
#define OG_LOOKUP 0xE0C9C0EAu    /* int vsize(int mode, int subarg) */
/* M0 playback size index: MVP_GetMovieSize (0xE0B195BA) accepts 3840 x 2160
 * only. Patching the bne at 0xE0B195DC lets 3840 x any height play as UHD. */
#define OG_PB_SIZEIDX_ADDR 0xE0B195DCu
#define OG_PB_SIZEIDX_OLD                                                      \
  0xD1076F07u /* cmp.w low half + bne.n +7 (skip the accept) */
/* Stock bne skips the UHD accept; the new word keeps the cmp.w low half
 * (0x6F07) and turns the branch into a nop. */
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
/* M5 encoder size classifier @0xE05ADABC: bne -> nop so 3840 x any height takes
 * size index 3 (UHD). */
#define OG_ENC_CLASS_ADDR 0xE05ADABCu
#define OG_ENC_CLASS_OLD 0xD10E428Eu /* cmp r6,r1 ; bne (reject) */
#define OG_ENC_CLASS_NEW                                                       \
  0xBF00428Eu /* cmp r6,r1 ; nop  (accept any height)                          \
               */
/* R1 OutImageSize table 0xE1F64724 ({W,H,0,0} per COL[mode]): cols 6 and 13
 * read 6192x3496; raise H to 4120 (full sensor incl. OB). */
#define OG_IMGH_COL6_ADDR 0xE1F64788u
#define OG_IMGH_COL13_ADDR 0xE1F647F8u
#define OG_IMGH_STOCK 3496u
/* R149 sensor readout window table 0xE1034920: block 2 (16:9 movie, 5832x3368)
 * gets block 0's 3:2 height 4000. Width unchanged. */
#define OG_SENWIN_W1_ADDR 0xE10349D0u
#define OG_SENWIN_W2_ADDR 0xE10349D4u
#define OG_SENWIN_W1_OLD 0x0D2816C8u /* {5832,3368} */
#define OG_SENWIN_W1_NEW 0x0FA016C8u /* {5832,4000} */
#define OG_SENWIN_W2_OLD 0x0D281518u /* {5400,3368} */
#define OG_SENWIN_W2_NEW 0x0FA01518u /* {5400,4000} */
/* Movie recording-size table 0xE1F80BAC: 41 x {w,h,code,idx,idx}; records
 * 7..13 are 3840x2160 and get height ogate.th (ogate.rec = one record only). */
#define OG_TBL_BASE 0xE1F80BACu
#define OG_ENC_TBL 0xE2229208u
/* Patch #7: PprchMvDevelop (0xE22C3E80) and MvDevelopMultDirect (0xE22D9D50)
 * copied to RAM and edited; 2 ROM literals redirect to the copies. */
#define OG_DEV_BASE 0xE22C3E80u
#define OG_DEV_LIT 0xE021370Cu
#define OG_MD_COPY_BASE 0xE22D9D30u
#define OG_MD_LIT_STOCK 0xE22D9D50u
#define OG_MD_LIT 0xE02138A8u
/* Patch #8: EncDrvWrapper size switch @0xE05CF098. S1 re-points TBB idx5 to
 * idx3's code, S2..S6 return 3840 x ogate.th (movw: 2560 is no modified
 * immediate). DCI 4096 also returns 3840 (R8 has no 4096 movie mode). */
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
/* Patch #10: live RAM copies of the 4K frame size, five {w,h} pairs at
 * 0x00023604..0x0002364C next to the movie pipeline state. RAM writes only. */
#define OG_ENC_LIVE_LO 0x00023200u
#define OG_ENC_LIVE_HI 0x00024000u
/* Heap snapshot layout (read-only): ctx = *(u32*)0x15D64, heap 5 at ctx+0x13C,
 * heap 11 at ctx+0x154, struct {magic, used@+4, size@+8, base@+0x10}. */
#define OG_MRR_CTX_PTR  0x00015D64u
/* Canon's REC path logs from MovieRecorder ("mvr..."/[MR]) and CameraController. The
 * keypress CBR is proven not to see the REC event in movie LiveView, and a REC that fails
 * before RECORDING rises leaves no other signal, so scan the newest ring slots for those
 * message bodies instead. Called from the 200 ms watchdog while armed. */
#define OG_DM_OBJ_PTR 0x00004D80u
/* Patch #11: ImgDevOrcaParam @0xE017E86C default height 2160 -> ogate.th, else
 * the develop fills only 2160 of the encoder's 2560 rows (movw). */
#define OG_ORCAP_H 0xE017E888u
#define OG_ORCAP_H_OLD 0x6107F44Fu /* mov.w r1,#2160 */
/* Patch #12: 4K height in OrcaCtrlUtil (0xE09D1BF2 switch), MovieRecorder
 * (0xE07BCDE0, 0xE07BD136) and DevelopIO (0xE0B84F24): 2160 -> ogate.th. */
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
#define OG_ORCADISP_1_ADDR                                                     \
  0xE09E7A88u /* word aligned cmp.w r1, #2160                 */
#define OG_ORCADISP_2_ADDR                                                     \
  0xE09E8154u /* aligned word spanning hi16(cmp) + bne.n ..160 */
#define OG_ORCADISP_1_OLD                                                      \
  0x6F07F5B1u /* cmp.w r1, #2160                              */
#define OG_ORCADISP_2_OLD                                                      \
  0xD1036F07u /* u32 @0xE09E8154 = [..154]=6F07 [..156]=D103  */
/* Prima::OrbitParam.c (SAP Orbit stage) reads its register-write blob from
 * live RAM .data at 0x00022674 (copied from ROM 0xE2336F0C, delta 0xE2314898).
 * Entry 1 (row 6 / row 13, 0x0002269C) clips SAP to 3496 rows via
 * 0xD24148C8/D0 = 0x0DA7182F (3495 x 6191); entry 0 uses 0x1017182F (4120). */
#define OG_ORBIT_RAM_REG0 0x0002269Cu /* 0xD24148C8 */
#define OG_ORBIT_RAM_VAL0 0x000226A0u /* 0x0DA7182F -> 0x1017182F */
#define OG_ORBIT_RAM_REG1 0x000226ACu /* 0xD24148D0 */
#define OG_ORBIT_RAM_VAL1 0x000226B0u /* 0x0DA7182F -> 0x1017182F */
/* Patch #18: PprchMvRawPro 0xE22434E0..0xE2246300 copied to RAM; 4K records
 * set to 4120/4020 rows; literal 0xE0C0BA50 redirected. */
#define OG_MVRAW_LO 0xE22434E0u
#define OG_MVRAW_HI 0xE2246300u
#define OG_MVRAW_LIT 0xE0C0BA50u
/* Patch #19: SapInOut RAW buffer tables (0xE1F6C6C8, 0xE1F6CAC4) copied to RAM;
 * 14 full-frame entries 6048x3388 -> 6048x4020 (sub-RAW 1004x564 -> 1004x668). */
#define OG_SAPIO_TBL 0xE1F6C6C8u
#define OG_SAPIO1_TBL 0xE1F6CAC4u
#define OG_SAPIO_LIT 0xE0BE26D0u
#define OG_SAPIO1_LIT 0xE0BE26D4u
/* Patch #20 (Dot 1 — R6 #7 Prima::ObIntegParam.c OB size table copy + 1 ROM
 * literal): 86 entries x 8 B @ 0xE222C83C: expand all 15 entries of (6024 x
 * 3388) -> 4020. */
#define OG_OBI_TBL 0xE222C83Cu
#define OG_OBI_LIT 0xE0CB40C4u
/* Patch #23: PprchMvShadingItg @0xE22AB9B0 rec[0]/rec[7] 6024x3388 -> 6024x4020
 * with the vertical tile counts updated. */
#define OG_SHDITG_BASE 0xE22AB9B0u
#define OG_SHDITG_LIT 0xE0CC3138u
/* Patch #16: MemoryNavigator map 7 RAW/YUV ring. e01 YUV 12.75M x3 -> 15M x2,
 * e12 RAW 19.54M -> 23.625M (>= 6048x4020) at ofs 0x01E00000. */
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
/* Patch #21: DevPathParam (0xE1042D58) and DevPathProductParam (0xE104B228)
 * copied to RAM, the 6 full-frame 4K records edited, 4 ROM literals redirected. */
#define OG_DEVPATH_BASE 0xE1042D58u
#define OG_DEVPATH_PROD_BASE 0xE104B228u
#define OG_DEVPATH_LIT0 0xE074D6D8u
#define OG_DEVPATH_LIT1 0xE074DAD4u
#define OG_DEVPATH_LIT2 0xE0173154u
#define OG_DEVPATH_LIT3 0xE01733A8u
/* Slot remap: 0xE1393C9C is the only row -> sensor-slot map. Row 13 (4K
 * 24/25/30p) slot 6 (6192x3496) -> factory slot 0 (6192x4120, 1030 HD). */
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

/* 6K experiment (og_6k.c, branch feat/6k-experiment). Every site is a Thumb-2
 * mov.w/cmp.w with a modified immediate. Only the second halfword (imm3/imm8)
 * changes; the first halfword keeps i=1, which 3840, 7680 and 5952 all need.
 * ADDR is the aligned word that holds that second halfword; *_HI says whether it
 * is the upper (1) or lower (0) half of the word. Stock words read from
 * gang100.bin (FW 1.5.0). */
#define OG6K_ORCAP_W 0xE017E8B4u     /* OrcaParam UHD: mov.w r2,#3840 */
#define OG6K_ORCAP_W_OLD 0x6270F44Fu
#define OG6K_MOVREC1_W 0xE07BCE14u   /* MovieRecorder #1: mov.w r3,#3840 */
#define OG6K_MOVREC1_W_OLD 0x6370F44Fu
#define OG6K_MOVREC2_W 0xE07BD16Cu   /* MovieRecorder #2: mov.w r3,#3840 @0xE07BD16A */
#define OG6K_MOVREC2_W_OLD 0xE9C06370u
#define OG6K_ENCCLS_W 0xE05ADA6Cu    /* encoder size class: cmp.w sb,#3840 */
#define OG6K_ENCCLS_W_OLD 0x6F70F5B9u
#define OG6K_MP4W_W 0xE06CAC88u      /* MovMp4Writer width list: cmp.w r0,#7680 */
#define OG6K_MP4W_W_OLD 0x5FF0F5B0u
#define OG6K_MP4S_W 0xE06B4848u      /* MovMp4Sender width list: cmp.w r0,#7680 @0xE06B4846 */
#define OG6K_MP4S_W_OLD 0xD0135FF0u
#define OG6K_MVP_W 0xE0B195C8u       /* MVP_GetMovieSize: cmp.w r1,#3840 */
#define OG6K_MVP_W_OLD 0x6F70F5B1u
/* CodecMgr M2 (CME pool) is `mov.w r8,#imm` at 0xE0902C7E: hw1 in the upper half
 * of 0xE0902C7C, hw2 in the lower half of 0xE0902C80 (the word ogate's M2 cell
 * already patches). 22 MiB needs i=0, so both halves change. */
#define OG6K_M2_HW1 0xE0902C7Cu
#define OG6K_M2_HW1_OLD 0xF44F68C8u
/* Develop 1:1 table (PprchMvDevelop.c literal pool), 12 entries x 480 bytes.
 * Entries 0-5 are 6000x3374 -> 6000x3374, used by develop records 13-18. */
#define OG6K_DEV11_TBL 0xE22D4800u
#define OG6K_DEV11_STRIDE 480u

#endif

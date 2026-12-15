# ogate patch notes

The long design notes that used to sit in the ogate sources, verbatim. Each
entry names the source file and the symbol it documents.

## og_core.c: `ogate_pre_reserve_mmu`

```c
/* Pre-reserve all 64 kB ROM pages ogate_enable_all() will touch in ONE
 * mmu_reserve_pages_for_patches() call so patch_mmu allocates them in
 * 4-page blocks (~2.2 MB total) instead of ~20 separate 1-page calls
 * (~3.4 MB due to 64 kB alignment padding per call, which caused
 * System::Memory.c:278 [MEM] NG AllocateMemory on 4K 50p). */
```

## og_core.c: `ogate_record_ram_write`

```c
/* The live RAM values (patch #9/#10) are rebuilt by Canon when a movie mode is
 * (re)configured, so a one-shot write at boot is usually overwritten. Once Open
 * Gate is enabled we therefore re-apply them from a 1 Hz CBR: the writes only
 * happen while the value is still the stock one, so this is idempotent and
 * safe. */
```

## og_develop.c: `og_r8_canvas_cells`

```c
/* Patch #17 (V4.4, R6 og_canvas_words 1:1 port - 1 merged ROM slot):
 * R6 header: Canon puts AF area / AF frame / face+eye frames in FaceYuv
 * coordinates and maps them onto a canvas that is (3H/2, H) when 3H > 2W,
 * else a HARD-CODED 640x426 - so a 640x360 movie FaceYuv is squeezed into the
 * middle 360 of 426 and faces were drawn up to 15 px low. R6's else branch
 * makes the canvas (W, W - H/2 - 1): 640x360 -> 640x459.
 *
 * R8 stock else branch @ 0xE066BF4A (module = the E066Bxxx FaceYuv/DAF
 * cluster): e066bf4a  mov.w r1,#640       (0x7120F44F) e066bf4e  strh
 * r1,[r0,#0] e066bf50  mov.w r1,#426       (0x71D5F44F) e066bf54  strh
 * r1,[r0,#2] R8 patch (verified by objdump simulation, identical semantics to
 * R6): e066bf48  b.n + ; strh r2,[r0]        strh r2,[r0] e066bf4c  sub.w
 * r1,r2,r1,lsr #1       H = W - H/2 e066bf50  subs r1,#1 ; nop            ...
 * -
 * 1 */
```

## og_encoder.c: `og_r8_enc_hevc_uhd_extra_cells`

```c
/* The HEVC 10-bit UHD rows that the encpool groups above do NOT cover. They are still
 * at HEVC level 5.1/5.2 in stock, and level 5.x MaxLumaPs is 8,912,896 while an open-gate
 * frame is 3840x2560 = 9,830,400, so any of these rows cannot encode 4K50 open gate. The
 * 50p/60p rows (139..142) and the 24/25/30p rows (143..151) are patched by
 * ogate_encpool_apply(), but these 30 HEVC rows with 4K-class bitrates (170..470 Mbit) were
 * left out, and there is no public mapping telling which of them Canon picks for a given
 * quality/fps pair. Raising them all costs ~7 patch slots after the merge in
 * ogate_apply_cells(). Generated from gang100.bin: rows where f8==1 (10-bit), f1==6,
 * kbps>=170000 and level<60. */
```

## og_encoder.c: `og_r8_enc_suitea80_hfr10_cells`

```c
/* 10-bit 50p: redirect Suite A to the 166.08 MiB heap-5 layout (kind 1 constructor).
 * Stock opener 0xE0770BA0: kind 0 -> bl 0xE076F78A (heap 5 = 106.58 MiB), kind 1 -> bl
 * 0xE076F8C4 (request 0x80 / template 0xE0F3FB28, heap 5 = 166.08 MiB). With 166 MiB in
 * Heap 5, Ring=7 (M1 105.00) + M2 13.00 + M3 6.75 + M4 0.10 = 124.85 MiB all fit there, so
 * 10-bit 50p can keep M2..M4 in Heap 5 as the working 10-bit 25p clip did. The instruction
 * at 0xE0770BCC is `bl 0xE076F78A` = word 0xFDDDF7FE; `bl 0xE076F8C4` = 0xFE7AF7FE. */
```

## og_encoder.c: `og_r8_enc_ring_hfr_cells`

```c
/* HFR-only (50/60p) FULL STOCK Ring=7 + CME=10 encoder pool:
 *   Keep M1 (105.50 MiB for 7 * 15.00 MiB) in Heap 5 (106.58 MiB total) and move
 *   M2 (13.00 MiB for 10 * 1.25 MiB) + M3 (6.75 MiB for 10 * 0.625 MiB) + M4 (100 KiB)
 *   to Heap 11 (482.38 MiB total), funded by -28 MiB on Pool 11 sl/sl2 (-8 MiB B1/B2 +
 *   -20 MiB M2..M4). C1/R1 (CodecMgr) and C2/R2 (MovRecState) stay completely stock
 *   (CME=10, Ring=7), preventing Frame 7 CvramPrmTable overflow (CodecMgr.c:653). */
```

## og_encoder.c: `ogate_enclevel_apply`

```c
/* Patch #6 (experimental): raise low encoder levels to ogate.lvl.
 * Only records whose LEVEL is 51 or 52 are touched; 61/62 are left alone.
 *
 * R6 completeness fix (round 52): the original filter also required
 * MAXKBPS == 120000, which silently skipped the 4K rows at 230000 (IPB high)
 * and 60000 (IPB Light) - 7 of the 22 low-level rows. R6's og_enc_words bumps
 * EVERY 4K row to level 6.1 (IPB, IPB Light and 24p alike, because the limit
 * being fixed is MaxFS = 38,400 macroblocks, not the bitrate). Keeping the
 * bitrate filter would leave those variants unable to record 3840x2560. */
```

## og_menu.c: `CONFIG_INT`

```c
/* Optional H.264 level bump (patch #6, experimental, default OFF).
 * 3840x2560 is 38400 macroblocks/frame, above MaxFS 36864 of level 5.1/5.2, so
 * the standard requires level >= 6.0 (MaxFS 139264). Set ogate.lvl to the
 * target level idc (e.g. 61) to raise every level-51/52 encoder record to it.
 */
```

## og_menu.c: `CONFIG_INT`

```c
/* Yellow-cast diagnostics for Open Gate 3:2. The 3:2 shading integration and
 * ColorCshd records are patched to a hard-coded 4020-row window while the rest
 * of the pipeline uses 4120 (see OGATE.LOG). A vertical shading mismatch shows
 * up as a colour cast (yellow/green) over the frame.
 *   ogate.shd_off = 1  -> skip the ShadingItg + ColorCshd patches entirely
 *   ogate.shd_h        -> height written into those records (default 4020)
 * Both are plain cfg values so one card cycle can tell which one is wrong. */
```

## og_menu.c: `CONFIG_INT`

```c
/* Video Aspect Ratio preset for 3840-wide movie recording:
 *   0 = 3:2 Open Gate (3840x2560)
 *   1 = 1.90:1 DCI (3840x2024)
 *   2 = 2.00:1 Univisium (3840x1920)
 *   3 = 2.39:1 CinemaScope (3840x1608)
 *   4 = 2.70:1 XPan Video (3840x1424) */
```

## og_modes.c: `ogate_run_boot_hooks`

```c
/* Boot hooks are DEFERRED: a .RUN file on the card used to make this module
 * patch ROM and write ML/LOGS/OGATE.LOG from inside MODULE_INIT, i.e. while
 * Canon was still initialising the sensor - the INT-10h assert pattern
 * (Prima::SensorDriverState.c:2858, the crash lvlut hit the same way).
 * They now run ~4 s after boot from ogate_repatch_cbr. */
```

## og_modes.c: `ogate_apply_height`

```c
/* Apply an output height: revert whatever the previous height applied, then
 * run the full enable. ogate_revert() clears og_allow_hfr on purpose (a
 * plain revert must return to 24-30p), so the HFR guard the caller set is
 * saved and restored around the revert - otherwise enable_all() silently
 * takes the 24-30p timing and records at <= 30 fps. */
```

## og_rom_r8_150.h: `OG_SLOT_ROW6_ADDR`

```c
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
```

## og_rom_r8_150.h: `OG_DEVPATH_BASE`

```c
/* Patch #21 (R6 og_memmap_words twin — Prima::DevPathParam.c 0xE1042D58 +
 * Prima::DevPathProductParam.c 0xE104B228, 85 x 0x190 byte-for-byte twin):
 * Only 4 ROM literals reference these two tables (0xE074D6D8/0xE074DAD4 ->
 * 0xE1042D58 and 0xE0173154/0xE01733A8 -> 0xE104B228). Copy once to RAM
 * (34,000 B), patch all 6 full-frame 4K records (+0x6C/+0x78, aligned +0x10/
 * +0x98, RAW +0x130, YUV +0x170), and redirect all 4 ROM literals. */
```

## og_rom_r8_150.h: `OG_MNAV_PTR`

```c
/* Patch #16 (V4.2, R6 MemoryNavigator RAW ring port for R8 active_map=7):
 * Real hardware OGPROBE.LOG confirmed active_map=7 (Region 4 total =
 * 0x04D55300): m7[0x01] @ m+0x1398: {reg=4, ofs=0x0,        sz=0x00CC0000,
 * cnt=3}  (12.75M = 4096*2176*1.5) m7[0x12] @ m+0x14A8: {reg=4, ofs=0x02640000,
 * sz=0x0138A980, cnt=2}  (19.54M = 6048*3388) Lowering m7[0x01].cnt 3 -> 2
 * while raising m7[0x01].sz 0x00CC0000 -> 0x00F00000 (15.00M = 4096*2560*1.5)
 * avoids the 2.25M YUV overlap, and leaves room for m7[0x12] @ ofs=0x01E00000,
 * sz=0x017A0000 (23.625M x 2 > 6048*4020 = 0x0172FC80, total end 0x04D40000 <=
 * 0x04D55300). */
```

## og_rom_r8_150.h: `OG_SHDITG_BASE`

```c
/* Patch #23 (Engine::PprchMvShadingItg.c @ 0xE22AB9B0, literal 0xE0CC3138):
 * rec[0] (+0xC8) and rec[7] (+0x3D8) both carry 6024x3388 (crop 6008x3380).
 * Expand to 6024x4020 (crop 6008x4012) and update vertical tile counts:
 * [20]=(ceil(4012/16)<<16)|2=0x00FB0002, [24]=(16<<16)|8=0x00100008,
 * [25]=5<<16=0x00050000. */
```

## og_rom_r8_150.h: `OG_SAPIO_TBL`

```c
/* Patch #19 (Dot 1 — Engine::SapInOut.c RAW buffer tables copy + 2 ROM
 * literals): tbl0 (50 x 12 B @ 0xE1F6C6C8, lit 0xE0BE26D0): expand all 14
 * full-frame 4K entries (pprch 0..6, 13, 25..30) from (6048 x 3388) -> (6048 x
 * 4020). tbl1 (50 x 12 B @ 0xE1F6CAC4, lit 0xE0BE26D4): expand the exact same
 * 14 sub-RAW entries from (1004 x 564) -> (1004 x 668), matching RawShrink sub2
 * output height (2008x1340 -> crop(y=2, h=1336) -> 1004x668). */
```

## og_rom_r8_150.h: `OG_MVRAW_LO`

```c
/* Patch #18 (Dot 1 — R6 #6 PprchMvRawPro RAM copy + 1 ROM literal redirect):
 * Copy 0xE22434E0..0xE2246300 (11808 B), rebase internal pointers, patch 3
 * movie 4K records (0xE2243C8C, 0xE2243F98, 0xE224409C) and 2 side records
 * (0xE22452E4, 0xE22453F8) to 4120/4020 rows, then redirect literal 0xE0C0BA50.
 */
```

## og_rom_r8_150.h: `OG_ORCAC_TBB`

```c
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
```

## og_rom_r8_150.h: `OG_ORCAP_H`

```c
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
```

## og_rom_r8_150.h: `OG_MRR_CTX_PTR`

```c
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
```

## og_rom_r8_150.h: `OG_ENC_LIVE_LO`

```c
/* Patch #10 (V3.4, R6 method): patch the LIVE RAM copies of the 4K frame size.
 * The hardware ogprobe run found FIVE consecutive {u32 w; u32 h;} pairs holding
 * 3840 x 2160 in RAM:
 *     0x00023604 0x00023634 0x0002363C 0x00023644 0x0002364C   (h at +4)
 * These sit next to the MovieServoState global (0x00023664) and PostDev ctx
 * (0x000239F8) - i.e. the live movie pipeline state, not the ROM tables.
 * Patching ROM (EncDrvWrapper S4/S5/S6) does nothing if Canon reads these
 * instead, exactly like the sensor readout window (patch #9). Zero MAX_PATCHES
 * slots. */
```

## og_rom_r8_150.h: `OG_ENCSZ_TBB`

```c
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
```

## og_rom_r8_150.h: `OG_DEV_BASE`

```c
/* Patch #7 (Dot 2 — R6 OG_DEV_* full 2-pipe band/pyramid/DMA/scaler RAM copy):
 * Engine::PprchMvDevelop.c (0xE22C3E80, 32 x 0x57C, rec[19]=0xE22CA6B4) and
 * Engine::PprchMvDevelopMultDirect.c (0xE22D9D50, copy from -0x20 header at
 * 0xE22D9D30, md[0]=0xE22D9D60). Only 2 ROM literal patches (0xE021370C and
 * 0xE02138A8), saving 6 MAX_PATCHES slots vs patching 8 ROM words individually.
 */
```

## og_rom_r8_150.h: `/* R171: the four scaler records that map 6000 wide -> 3840 wide.`

```c
/* ------------------------------------------------------------------ *
 * Second, independent experiment: the movie recording-size table.
 *
 * 0xE1F80BAC holds 41 records of 20 bytes  {width, height, code, idx, idx}.
 * Records 7..13 are the 3840x2160 (4K UHD) family; records 0..6 are 4096x2160.
 * This rewrites the HEIGHT of the 3840x2160 records so one hardware run can
 * answer "does the encoder read its frame height from this table?". The table
 * is inside page 0xE1F80000, already in the MMU remap set.
 * ------------------------------------------------------------------ */
```

## og_rom_r8_150.h: `OG_SENWIN_W1_ADDR`

```c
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
```

## og_rom_r8_150.h: `OG_IMGH_COL6_ADDR`

```c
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
```

## og_rom_r8_150.h: `OG_ENC_CLASS_ADDR`

```c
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
```

## og_rom_r8_150.h: `OG_PB_SIZEIDX_NEW`

```c
/* The stock branch SKIPS the acceptance: `bne` jumps to 0xE0B195F0 where r4 is
 * still -1 (reject). Round 121 turned it into `b.n` (0xE007...), which jumps
 * there UNCONDITIONALLY and so rejected even a stock 3840x2160 clip. The fix is
 * a NOP: the `cmp.w` stays for reference and `movs r4,#1` always runs, so 3840
 * x ANY height is accepted. Verified with objdump: e0b195da  f5b1 6f07  cmp.w
 * r1,#2160 e0b195de  d107       bne.n 0xe0b195f0   <-- stock: skip accept
 *   e0b195e0  2401       movs  r4,#1        <-- acceptance
 *   e0b195e2  e005       b.n   0xe0b195f0
 * New word keeps the cmp.w low half 0x6F07 and makes 0xDE = 0xBF00 (nop). */
```

## og_rom_r8_150.h: `OG_PB_SIZEIDX_ADDR`

```c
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
```

## og_sensor.c: `og_slot_applied`

```c
/* Direction A entry point: RAW pipe first
 * (OutImageSize/AE/SAP/MvRaw/SapIO/OBI/ MNav/scaler), then move row 13 onto
 * factory Slot #0.  Nothing in the CMOS or DIGIC RAM blobs is written, so
 * Canon's SYNGEN1 (INT-10h) phase stays stock.
 */
```

## og_sensor.c: `og_r8_dafmode_cells`

```c
/* Remap 0xE0C22778 (called via 0xE0731454) daf_mode 4 -> 2 for all 8 row 13
 * modes (27, 35, 42, 51, 54, 88, 89, 92). In ImageSequenceParam.c, slot 0
 * maps to row 1 (0xE0B7067E), where col 4 has 0xFFFFFFFF sentinels (assert at
 * line 1757) while col 2 is Canon's factory 3:2 LV table (zero sentinels).
 * All 7 words span 116 bytes on page 0xE0C20000 (gap <= 36B < 0x100) and
 * merge into 1 MAX_PATCHES slot via ogate_apply_cells(..., is_insn=1). */
```

## og_sensor.c: `og_r8_hivshd_tbl_cells`

```c
/* Patch #17b (HIVSHD 3:2 calibration lookup on single ROM page 0xE0610000, 2
 * merged slots): Prima::HivshdPath.c calls LvVOffset (0xE0614FF6, TBB
 * @0xE061500A) and VIR (0xE0615124, TBB @0xE0615136) with row (r2 = row - 6).
 * Stock row 6 & row 13 select 224-entry 16:9 tables (0x06), causing knot #56
 * overrun (purple stripe @ y=2227) when knot counts are raised to 264.
 * Redirecting row 6 & row 13 to the row 11/12 3:2 264-entry tables (LvVOffset
 * 0x14 -> 0x001071A0, VIR 0x13 -> 0x00107490) removes the purple stripe with
 * HIVSHD bypass OFF (keeping Canon factory shading active, zero yellow cast).
 */
```

## og_sensor.c: `og_r8_hfr_slot0_cells`

```c
/* Row 6 -> factory slot 0 (6192x4120, readout >= 1199 HD; Canon row 11 uses
 * T2=1244 HD = 18.38 ms, T6=12192 us) 50/60p timing:
 *   - T0: 60p 1127 -> 1129, 50p 1351 -> 1353 (exact 50.00/59.94 at T4=798)
 *   - T2: 60p kept 1060 (< T0=1129), 50p 1060 -> 1244 (factory row 11 slot 0;
 *         fits inside T0=1353 with 109 HD V-blank; stock 1060 cut off slot 0
 *         readout at ~row 3564 -> ISP miss=0x52 -> SensorDriverState.c:2858)
 *   - T3: 168 -> 169 (slot 0), T4: 799 -> 798 (slot 0 HD-1=797)
 *   - T6: 60p 10843 -> 10832 us (T2=1060), 50p 10843 -> 12192 us (factory
 *         row 11 slot 0: 3000 + 1244*(798/54)/2) */
```

## og_sensor.c: `og_r8_timing_slot0_cells`

```c
/* Patch #15 (V4.2): R8 Sensor Timing T0..T6 for col 13 (4K 30p/25p/24p, fps
 * 2,3,4). slot 0 (Dir A):
 *     - fps2 (30p): copy Canon factory row 11 (Slot #0 30p mode) timing:
 *       T0=2257, T2=1244 (18.38 ms, 844 HD V-blank), T3=169, T4=798,
 *       T6=12192 us (12.19 ms + 17.5 ms PostDev = 29.69 ms < 33.35 ms).
 *     - fps3/4 (25p/24p): copy Canon factory row 12 (Photo 3:2 LV, Slot #0)
 *       timing: T0=2706/2822, T2=2068, T3=169, T4=798, T6=18281 us (proven).
 */
```

## og_sensor.c: `ogate_rawpipe_apply`

```c
/* RAW-pipe prerequisites, applied BEFORE the sensor readout widens:
 * OutImageSize 4120, AE 24x16 grid, SAP/HIVSHD, MvRawPro, SapInOut, ObInteg,
 * MemoryNavigator m7 and the 3:2 scaler upgrade. with_timing adds the T0..T6
 * timing bump (ogate.slot_mode=1). On failure everything done here is rolled
 * back. */
```

## ogate.h: `og_lv_win_row`

```c
/* Live View LCD/EVF 16:9 letterbox window rows in .data RAM (0 ROM slots).
 * Same verified addresses as xpan_mmu.c lv_rows_alt:
 *   0x00022B84 LCD  (900x600 area, stock 506 @ y=47)
 *   0x00022D64 EVF1 (1024x682 area, stock 576 @ y=53)
 *   0x00022F44 EVF2 (900x600 area, stock 506 @ y=131, y_pad=84) */
```

## ogate.h: `OG_POST_SLOTS_N`

```c
/* Patch #21 (Dot 2 — R6 OG_POST_* + OG_CROP_TBL 1:1 port, 0 ROM patch slots):
 * R8 MvPostDevelop .data pointer table in live RAM:
 *   slots 0..3 @ { 0x0003D1C4, 0x0003D1C8, 0x0003D1CC, 0x0003D1D4 } (Digital IS
 * OFF) slot  4    @   0x0003D1D8 (p=5, Digital IS Standard: 4264x2400 ->
 * 4264x2844) stock ROM  = { 0xE22636C4, 0xE22637D4, 0xE22638E4, 0xE22656A4,
 * 0xE22657B4 } (0x110 B each) display crop tables: 0xE2262FE4 (slots 0..2) and
 * 0xE2263444 (slots 3..4), 0xA0 B each. */
```

## ogate.h: `OG_CELL_MERGE_GAP`

```c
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
```

## ogate.h: `OG_LIVE_LO`

```c
/* Patch #9 (V3.3, R6 method): patch the LIVE DRAM copy of the sensor readout
 * window instead of the ROM table. The hardware ogprobe run found the live copy
 * at RAM 0x0033E8xx: needle 0x0D2816C8 (5832x3368, the 16:9 movie window) is
 * present twice, next to 0x0FA016C8 (5832x4000, the full window). Patching the
 * ROM table at 0xE10349D0 did nothing because Canon reads this RAM copy.
 * This is a plain RAM write: it uses ZERO MAX_PATCHES slots and is revertible.
 */
```

## ogate.h: original module header (first prototype)

```c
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
```

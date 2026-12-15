# R8 (FW 1.5.0): how a frame goes from the sensor to the MP4 file, and what ogate changes

For **each stage** of the movie pipeline this document answers:
1. What Canon does at that stage.
2. What ogate (Open Gate 3840×2560) patches there, in which file, at which address.
3. What breaks without the patch, and what 6K (5952×2496) needs on top.

Labels:
- **[CONFIRMED]**: backed by a ROM address, a value in code, or a real log.
- **[INFERRED]**: derived from numbers, not measured on the camera.
- **[UNKNOWN]**: no data yet.

Addresses come from `modules/ogate/og_rom_r8_150.h` and the `og_r8_*_cells` tables in the code. Long per-patch notes are in `analysis/OGATE_PATCH_NOTES.md`. RAM details are in `R8_6K_DATAFLOW_RAM.md`.

---

## 0. Summary

- The R8 records 4K by **reading almost the whole sensor (6192 × 3496), developing to 6000 wide, then letting Orca scale down to 3840 × 2160**.
- The number 2160 (3496/3388 at the RAW stage) is **hard-coded in about 15 places**. Every stage keeps its own size table; there is no single switch.
- Ogate changes **each of those places**: read the full 4120 rows instead of 3496, and make every later stage use a height of 2560 instead of 2160.
- Missing one stage gives one of these failures:
  - an assert or crash;
  - colour stripes;
  - an image where only 2160 of 2560 rows are filled;
  - REC producing a 0-byte file;
  - a file that cannot be played back.
- 6K reuses this whole chain but **also changes the width**, and moves the encoder onto the **8K path** that already exists in the ROM.

---

## 1. Diagram

### 1.1 Three different things are called "slot"

This is the most common source of confusion, so it comes first.

| Name | Stage | What it is | Stock 4K | ogate |
|---|---|---|---|---|
| **Sensor slot** | ① | A readout mode of the CMOS: window size, rows, its own DIGIC/CMOS register blob. Chosen per movie mode through the row → slot table `0xE1393C9C`. | slot 6 = 6192 × 3496 | slot 0 = 6192 × 4120 (Canon factory 3:2 mode) |
| **MemoryNavigator ring slot** (e00 / e01 / e12) | ② ③ ④ | One frame buffer in the LV RAM regions. Each ring has a size per slot and a slot count. | e00 42.4 M × 3, e01 12.75 M × 3, e12 19.5 M | e00 40 M × 2, e01 15 M × 2, e12 23.6 M × 3 |
| **CodecMgr size slot** (S8 / S9 / S10) | ⑤ | The entry of the CodecMgr switch that gives the frame-ring W × H for a size class. Class 5/6 = the 8K entry. | class 3 → 3840 × 2160 entry | class 3 → **8K entry**, patched to 3840 × 2560 |

The word "row" also has two meanings: a **mode row** (e.g. row 13 = 4K 24/25/30p, row 6 = 4K 50/60p), which indexes the slot and timing tables, and an **image row** (a line of pixels). Below, "row 13" always means the mode row.

### 1.2 How a movie mode picks its tables

```
 movie mode (4K 25p, imager_mode 0x36)
   │ Mode2Row 0xE0B26EB8
   ▼
 mode row 13 ──┬── row→slot table 0xE1393C9C ──► sensor slot 6 ──[ogate: 0]──► slot 0
               ├── timing table 0xE138D… (col 13, fps 2/3/4) ──[ogate: copy row 11/12 values]
               ├── COL[mode] 0xE138DFE4 ──► OutImageSize col 13 0xE1F647F8 ──[ogate: H 3496→4120]
               ├── daf_mode table 0xE0C22778 ──[ogate: 4 → 2]
               └── HIVSHD table select 0xE0615008 ──[ogate: 16:9 224-knot → 3:2 264-knot]
```

Row 6 (50/60p) goes through the same tables (`0xE1393CB4`, `og_r8_hfr_slot0_cells`, OutImageSize col 6 `0xE1F64788`).

### 1.3 Full pipeline, with every table ogate changes

Legend: `[P]` = ROM word patched in place, `[C]` = ROM table copied to RAM and the literal that points to it redirected, `[R]` = live RAM value written. Numbers are stock → ogate 4K. The last line of each box is what 6K needs.

```
┌─ ① SENSOR READOUT ─────────────────────────────── og_sensor.c ────┐
│ Canon: CMOS 6192×4120. The sensor slot decides the window and     │
│        rows; the timing table decides how long one frame takes.   │
│ [P] row→slot 0xE1393CD0 (row 13), 0xE1393CB4 (row 6)   6 → 0      │
│ [P] timing col 13  0xE138D180..  T0/T2/T6 = factory row 11/12     │
│ [P] timing row 6   0xE138D090..  50p T2 1060 → 1244               │
│ [P] daf_mode       0xE0C2277C, 0xE0C227A4               4 → 2     │
│ [C] DAF capture    0xE1397E48, 0xE1398244 (lit 0xE0731A14/18B0)   │
│ [P] readout window 0xE10349D0/D4   {5832,3368} → {5832,4000}      │
│ [P] rec size table 0xE1F80BAC rec 7..13  3840×2160 → 3840×2560    │
│ 6K: same slot 0; add a 5952×2496 record; (optional) find the      │
│     vertical-window register to read ~2600 rows                   │
└───────────────────────────────┬───────────────────────────────────┘
                                │ RAW 6192 × 4120
┌─ ② RAW FRONT-END ─────────────────────────────── og_rawfe.c ──────┐
│ Canon: each block keeps its own copy of the frame size            │
│        (3496 or 3388 rows).                                       │
│ [P] OutImageSize   0xE1F64788 (col 6), 0xE1F647F8 (col 13)        │
│                    H 3496 → 4120            (og_sensor.c)         │
│ [P] AE grid        0xE13AB650.., 0xE13ABCD0..    3360 → 4000      │
│ [P] SAP ×10 + DefMk 0xE1F61F2C..0xE1F64AB4, 0xE1F61B0C            │
│                    3496 → 4120                                    │
│ [P] HIVSHD select  0xE0615008..   224-knot → 264-knot tables      │
│ [R] Orbit blob     RAM 0x0002269C.. clip 3495 → 4119              │
│ [C] SapInOut       0xE1F6C6C8, 0xE1F6CAC4  6048×3388 → ×4020      │
│ [C] ObInteg        0xE222C83C (lit 0xE0CB40C4)  3388 → 4020       │
│ [C] ShadingItg     0xE22AB9B0 (lit 0xE0CC3138)  3388 → 4020       │
│ [P] ColorCshd      0xE1F7251C   3388 → ogate.shd_h, yOff 102→98   │
│ [C] MvRawPro       0xE22434E0.. (lit 0xE0C0BA50) → 4120/4020      │
│ RAM: e00 RAW ring in region 3 (MemoryNavigator *0x88BC)           │
│      42.4 M × 3 → 40 M × 2                    (og_memory.c)       │
│ 6K: nothing if full readout; redo all of the above if the         │
│     vertical window is cut                                        │
└───────────────────────────────┬───────────────────────────────────┘
                                │ RAW 6048 × 4020 (active)
┌─ ③ DEVELOP / PostDevelop ─────────────────────── og_develop.c ────┐
│ Canon: demosaic + lens corr + NR, scaler 6000 → 3840 in two       │
│        vertical bands. Record {3840,6000,2160,3374,1924,..}       │
│ [C] scaler   PprchMvDevelop 0xE22C3E80 (lit 0xE021370C)           │
│              MvDevelopMultDirect 0xE22D9D50 (lit 0xE02138A8)      │
│              in/out height → 2560                                 │
│ [C] DevPath  0xE1042D58, 0xE104B228 (4 lits) 6 full-frame recs    │
│ [R] PostDevelop 5 records RAM 0x0003D1C4..  ratio / crop            │
│ [R] LV window RAM 0x00022B84..  LV shows full height              │
│ [P] AF canvas 0xE066BF48..  W × (W − H/2 − 1)                     │
│ RAM: e12 in region 4: 19.5 M → 23.6 M × 3                         │
│ 6K: replace the 3840 oversample record by a 1:1 record built      │
│     from 0xE22D4800 (6000→6000, band 3008) → 5952×2496            │
└───────────────────────────────┬───────────────────────────────────┘
                                │ YUV 3840 × 2560  (6K: 5952 × 2496)
                                ▼  written to e01 (region 3): 12.75 M×3 → 15 M×2
┌─ ④ ORCA ──────────────────────────────────────── og_orca.c ───────┐
│ Canon: OrcaDS_Start 0xE018181A reads e01 once and writes all      │
│        outputs in one run; then OrcaMain → 1stOrcaCodec →         │
│        2ndOrcaCodec (sequential per frame).                       │
│ [P] OrcaParam H   0xE017E888  mov #2160 → ogate.th                │
│ [P] OrcaCtrl H    0xE09D1C08..2C  switch → ogate.th               │
│ [P] Orca display  0xE09E7A88, 0xE09E8154  cmp #2160               │
│        ├──► LCD / EVF / waveform  (LV, no encoder needed)         │
│        └──► CVRAM slot from CodecMgr ─────────────┐               │
│ 6K: W at 0xE017E8B4 3840 → 5952; 8K resize branch  │              │
│     0xE09C0854; e01 22.5 M × 2 (tight) or × 3      │              │
└────────────────────────────────────────────────────┼──────────────┘
                                                     ▼
┌─ ⑤ ENCODER ───────────────────── og_encoder.c + og_memory.c ──────┐
│ Canon: EncDrvWrapperH26X maps W → size class                      │
│        (3840→3, 7680→5, 8192→6); CodecMgr gives the frame ring    │
│        (M1) per class from Heap 5.                                │
│ [P] size class   0xE05ADABC  bne → nop (any height = class 3)     │
│ [P] size switch  0xE05CF0AC..D0  returns 3840 × ogate.th          │
│ [P] level        recs 0xE2229208..  L5.1/5.2 → L6.1               │
│ [R] live sizes   RAM 0x00023604..  5 {w,h} pairs                  │
│ [P] CodecMgr S8  0xE0902D1C  class 3 → 8K entry                   │
│ [P] CodecMgr S9/S10 0xE0902D60/64  8192×4320 → 3840×2560          │
│ [P] ring depth R1 0xE0902D7C, R2 0xE053BBB4   7 → 5               │
│ [P] M2/M3 0xE0902C80/88, M1/M4 0xE09030D4/D8, CVrmCalc 0xE05E77F8 │
│ [P] Heap 5 kind 1  0xE0770BCC  106.58 → 166.08 MiB (10-bit 50p)   │
│ 6K: S9/S10 → 5952×2496, class must accept W 5952                  │
│     (0xE05ADA54..), heap kind 1 required (~141 MiB)               │
└───────────────────────────────┬───────────────────────────────────┘
                                │ HEVC / H.264 bitstream
┌─ ⑥ BITSTREAM ─────────────────────────────────── og_memory.c ─────┐
│ [P] B1/B2  0xE05AC300/304   21.3/17 M → 25/20 M                   │
│ [P] Pool 11 0xE05AC4A0/C0   −8 MB                                 │
│ [P] bitrate H.264 0xE222996C.., HEVC 0xE222ACEC..                 │
│ 6K: B1/B2 ≈ 37/30 M                                               │
└───────────────────────────────┬───────────────────────────────────┘
                                ▼
┌─ ⑦ MovieRecorder → MP4 → SD ──────────────────────────────────────┐
│ [P] MovieRecorder H 0xE07BCDE0, 0xE07BD134/38 (in og_orca.c)      │
│     MP4 width list 0xE06CAC60.. (Writer), 0xE06B4824.. (Sender)   │
│     640/1280/1920/2048/3840/4096/7680/8192, else return 3         │
│ 6K: MUST patch 0xE06CAC88 + 0xE06B4846 → 5952,                    │
│     MovieRecorder W 0xE07BCE14 / 0xE07BD16A                       │
└───────────────────────────────┬───────────────────────────────────┘
                                ▼
┌─ ⑧ PLAYBACK (in camera) ─────────────────────── og_encoder.c ─────┐
│ [P] 0xE0B195DC GetMovieSize, 0xE0B19EB6 GetMovieSizeIndex         │
│     (else ASSERT 5203), 0xE0B15C98 CheckCompatiTable              │
│ 6K: let W 5952 through                                            │
└───────────────────────────────────────────────────────────────────┘
```

### 1.4 Two kinds of RAM

| | LV RAM | REC RAM |
|---|---|---|
| Where | MemoryNavigator region 3 (127.33 MiB) and region 4 (77.33 MiB) | Heap 5 (Suite A) and Heap 11 / Pool 11 (Suite B) |
| Holds | e00 RAW, e01 YUV (region 3); e12 (region 4) | M1 frame ring, M2 CME, M3 reduced image; B1/B2 bitstream |
| Allocated | Whenever LV runs | Only when REC is pressed |
| Too small → | LV dies | LV runs, REC fails (0-byte file) |

[CONFIRMED]

---

## 2. Stage by stage

### ① Sensor: slot and timing → `og_sensor.c`

**What Canon does:**
- Each movie mode ("row", e.g. row 13 = 4K 24/25/30p, row 6 = 4K 50/60p) points to a sensor **slot** through the table at `0xE1393C9C` [CONFIRMED].
- Stock 4K uses slot 6: 6192 × 3496. Slot 0 is the factory slot and reads 6192 × 4120 (full, OB included) in about 15.2 ms [CONFIRMED].
- The timing table (T0 VTOTAL, T2, T6…) at `0xE138D…` sets the readout time per frame.

| ogate patch | Address | Change | Without it |
|---|---|---|---|
| Slot remap (`ogate_slot_remap_apply`) | `0xE1393CB4` (row 6), `0xE1393CD0` (row 13) | slot 6 → 0 | Only 3496 rows are read, no open gate |
| DAF mode (`og_r8_dafmode_cells`) | `0xE0C2277C`, `0xE0C227A4` | daf_mode 4 → 2 | Slot 0 maps to row 1, which holds `0xFFFFFFFF` → **assert line 1757** [CONFIRMED by comment] |
| DAF capture table | `0xE1397E48`, `0xE1398244` (copied to RAM, literal redirected) | AF table matches slot 0 | AF/DAF reads the wrong area [INFERRED] |
| Slot 0 timing (`og_r8_timing_slot0_cells`) | `0xE138D180…` | 30p copies row 11 (T2 1244, T6 12192 µs); 25/24p copy row 12 | Timing does not match the slot |
| 50/60p timing (`og_r8_hfr_slot0_cells`) | `0xE138D090…` | 50p T2 1060 → 1244 | Readout stops at about **row 3564**, the bottom is broken [CONFIRMED by comment] |
| 16:9 readout window (`ogate_senwin_apply`) | `0xE10349D0/D4` | {5832, 3368} → {5832, 4000} | Window cut at 3368 |
| Recording size table (`ogate_table_apply`) | `0xE1F80BAC`, records 7..13 | 3840 × 2160 → 3840 × `ogate.th` | Every later stage still assumes 2160 |

**6K needs:**
- [CONFIRMED] Readout is already enough: slot 0 reads the full sensor.
- [UNKNOWN] The **vertical window** register, to read only about 2600 rows. That would save region-3 RAM (see ②).
- Recording size table: a 5952 × 2496 record.

### ② RAW front-end (e00) → `og_rawfe.c`

**What Canon does:** after readout, each RAW block (SAP, ObInteg, Shading…) **keeps its own size table**, hard-coded to 3496 or 3388 rows. Ogate raises each table to 4120 or 4020.

| ogate patch | Address | Change | Without it |
|---|---|---|---|
| OutImageSize (`ogate_imgsize_apply`, in `og_sensor.c`) | `0xE1F64788`, `0xE1F647F8` | H 3496 → 4120 | RAW output stays 3496 rows |
| AE grid (`og_r8_ae_cells`) | `0xE13AB650…`, `0xE13ABCD0…` | metering grid 3360 → 4000 | AE meters the wrong area [INFERRED] |
| SAP + DefMk (`og_r8_sapall_cells`, `og_r8_defmk_cells`) | `0xE1F61F2C…0xE1F64AB4`, `0xE1F61B0C…` | 10 SAP tables 3496 → 4120 | Defect correction covers the wrong area |
| HIVSHD (`og_r8_hivshd_tbl_cells`) | `0xE0615008…` | use the 264-knot 3:2 tables | **Purple stripe at y = 2227** [CONFIRMED by comment] |
| Orbit RAM blob (`ogate_orbit_ram_*`) | RAM `0x0002269C…` | clip 3495 → 4119 rows | SAP is cut at 3496 |
| SapInOut (`ogate_sapinout_apply`) | tables `0xE1F6C6C8`, `0xE1F6CAC4` (copied to RAM) | 6048 × 3388 → 6048 × 4020 | Wrong RAW buffer size |
| ObInteg (`ogate_obinteg_apply`) | `0xE222C83C` (copied to RAM) | 15 entries 3388 → 4020 | Wrong black level [INFERRED] |
| ShadingItg (`ogate_shditg_apply`) | `0xE22AB9B0` | 3388 → 4020, vertical tile counts | Wrong vignetting/shading |
| ColorCshd (`ogate_cshd_apply`) | `0xE1F7251C` | 3388 → `ogate.shd_h` | Wrong colour shading |
| MvRawPro (`ogate_mvraw_apply`) | `0xE22434E0…` (copied to RAM) | 4K records → 4120/4020 | — |

**RAM:** the e00 ring is in **region 3**. Ogate sets it to 40 MiB × 2 (`og_memory.c`, mnav) [CONFIRMED].

**6K needs:** **nothing here** if the full sensor is still read (RAW stays 6192 × 4120). If the vertical window is cut to save RAM, every table above must be redone for the new row count.

### ③ Develop / PostDevelop (e12) → `og_develop.c`

**What Canon does:**
- Develops RAW → YUV and scales 6000 → 3840. Scaler record `{3840, 6000, 2160, 3374, 1924, …}` at `0xE22CAB9C`. Develop runs as **2 vertical bands** [CONFIRMED].
- PostDevelop (lens correction, …) takes 3.8–4.35 ms with lens correction off and 18.5 ms with it on [CONFIRMED, log MVI_7554].

| ogate patch | Address | Change | Without it |
|---|---|---|---|
| Scaler (`ogate_scaler_apply`, patch #7) | `PprchMvDevelop 0xE22C3E80`, `MvDevelopMultDirect 0xE22D9D50` (copied to RAM, literals `0xE021370C`, `0xE02138A8` redirected) | develop in/out height → 2560 | Develop outputs only 2160 rows |
| PostDevelop (`ogate_postdev_apply`) | 5 RAM slots `0x0003D1C4…` | vertical ratio, crop | Wrong ratio or crop |
| LV window (`ogate_lv_win_apply`) | RAM `0x00022B84…` | LV shows the full height | LV cropped or distorted |
| AF/face canvas (`ogate_canvas_apply`) | `0xE066BF48…` | canvas = W × (W − H/2 − 1) | Face boxes drawn too low [CONFIRMED by comment] |
| DevPath (`ogate_devpath_apply`, patch #21) | `0xE1042D58`, `0xE104B228` (copied to RAM, 4 literals redirected) | 6 full-frame 4K records | — |

**RAM:** e12 is in **region 4**, ogate sets 23.625 MiB × 3 [CONFIRMED].

**6K needs:**
- The 3840 oversample record **cannot be used**. Start from the **1:1 6000 → 6000 records** already in ROM at `0xE22D4800…0xE22D52C8` (band = 3008) [CONFIRMED they exist] and change them to 5952 × 2496.
- [INFERRED] PostDevelop is about 1.4× heavier at 6K. Keep lens correction off, as now.

### ④ Orca: output to LV and to the encoder → `og_orca.c`

**What Canon does:**
- `OrcaDS_Start` (`0xE018181A`) reads **one input** (e01 YUV) and writes **every output in the same run**: LCD/EVF and the encoder slots (`OutImgCvrm1/OutPrmCvrm1/OutCVrm2`) [CONFIRMED].
- Each frame then goes through 3 **sequential** steps: `OrcaMain` → `1stOrcaCodec` → `2ndOrcaCodec`. Frames overlap like a pipeline [CONFIRMED order, INFERRED overlap].
- If CodecMgr has no free slot, the log shows `GetCvrm NULL`: LV keeps running, REC fails.

| ogate patch | Address | Change | Without it |
|---|---|---|---|
| OrcaParam H (`ogate_orcaparam_apply`, patch #11) | `0xE017E888` | `mov r1, #2160` → `ogate.th` | **Develop fills only 2160 of 2560 rows** of the encoder frame [CONFIRMED by comment] |
| OrcaCtrl + MovieRecorder H (`ogate_orcactrl_apply`, patch #12) | `0xE09D1C08…2C`, `0xE07BCDE0`, `0xE07BD134/38` | 2160 → `ogate.th` | Orca or MovieRecorder keeps 2160 |
| Orca display (`og_orca_disp`) | `0xE09E7A88`, `0xE09E8154` | `cmp #2160` | Wrong display branch |

**RAM:** e01 (YUV) is in **region 3**, ogate sets 15 MiB × 2 [CONFIRMED].

**6K needs:**
- `0xE017E8B4`: W 3840 → 5952 (`mov.w`; 5952 is encodable).
- The 8K resize branch in `OrcaCtrlResizeDSML 0xE09C0854`.
- **Region 3 RAM is risk #1:** a 6K e01 slot is 22.5 MiB. ×2 just fits; ×3 is about 20 MiB short unless the readout window in ① is cut [INFERRED, must be measured].

### ⑤ Encoder → `og_encoder.c` (sizes, level), `og_memory.c` (buffers)

**What Canon does:**
- `EncDrvWrapperH26X` maps W → **size class**: 1920 → 1, 3840 → 3, 4096 → 4, **7680 → 5, 8192 → 6** [CONFIRMED]. The 8K code is fully present.
- CodecMgr allocates the frame-slot ring (M1) by class. Classes 5/6 use **8192 × 4320**.
- Encoder records at `0xE2228000…` hold level/bitrate/GOP, not W/H.

| ogate patch | Address | Change | Without it |
|---|---|---|---|
| Size class (`ogate_encsize_apply`) | `0xE05ADABC` | bne → nop: 3840 × any height stays class 3 | Encoder rejects height 2560 |
| Size switch (`ogate_encsize2_apply`, patch #8) | `0xE05CF0AC…D0` | returns 3840 × `ogate.th` | Encoder configured for 2160 |
| Level (`ogate_enclevel_apply`, patch #6) | records `0xE2229208…` | level 5.1/5.2 → 6.1 | 3840 × 2560 = 38400 MB/frame **exceeds level 5.x** |
| Live RAM (`ogate_live_apply`, `ogate_encsize_live_apply`, patch #10) | RAM `0x00023604…` | 5 {w, h} pairs in RAM | Old values stay in RAM |
| CodecMgr ring (`og_r8_enc_ring_cells`, in `og_memory.c`) | S8 `0xE0902D1C`, S9 `0xE0902D60`, S10 `0xE0902D64`, R1 `0xE0902D7C`, R2 `0xE053BBB4` | class 3 **uses the 8K slot**, W/H 8192 × 4320 → 3840 × 2560, ring 7 → 5 | 2160 slot too small for 2560 |
| M2/M3/M4, CVrmCalc | `0xE0902C80/88`, `0xE09030D4/D8`, `0xE05E77F8` | CME and reduced-image sizes | M3 takes the 8K branch and gets half the height |
| Heap 5 kind 1 (10-bit 50p) | `0xE0770BCC` | heap 106.58 → **166.08 MiB** | M1 + M2..M4 do not fit |

**6K needs:**
- [CONFIRMED location, INFERRED result] **Same approach as ogate**: the class uses the 8K slot, only S9/S10 change to 5952/2496 (both valid Thumb immediates).
- The size class must accept W = 5952 at `0xE05ADA54…`.
- Heap kind 1 is **required**: M1 about 112.5 MiB + M2/M3 ≈ 141 MiB.
- [UNKNOWN] Whether the encoder requires the width to be a multiple of 128. If so, use 5888.

### ⑥ Bitstream (B1/B2) → `og_memory.c`

| ogate patch | Address | Change |
|---|---|---|
| B1/B2 (`og_r8_enc_b12_cells`) | `0xE05AC300/304` | 25.0 / 20.0 MB (= 4096 × 2560 × 2.5 and × 2.0, 10-bit 4:2:2) |
| Pool 11 (`og_r8_enc_p11_cells`) | `0xE05AC4A0/C0` | −8 MB to make room for B1/B2 |
| H.264/HEVC bitrate (`og_r8_enc_h264_cells`, `og_r8_enc_hevc_cells`) | `0xE222996C…`, `0xE222ACEC…` | e.g. UHD 30p IPB 120 → 142 Mbps |

**6K needs:** B1/B2 about 37 / 30 MB (about +22 MB). Pool 11 still has room (482 MiB) [INFERRED].

### ⑦ MovieRecorder → MP4 → SD card

**What Canon does:** MovieRecorder writes W/H into the header. `MovMp4Writer` and `MovMp4Sender` have a **list of allowed widths**: 640/1280/1920/2048/3840/4096/7680/8192. Any other width → `return 3` [CONFIRMED].

| ogate patch | Note |
|---|---|
| MovieRecorder height | Part of patch #12 in ④ |
| MP4 width list | Ogate **does not need it**, W stays 3840 |

**6K needs (mandatory):**
- `0xE06CAC88` (Writer) and `0xE06B4846` (Sender): change one width in the list (e.g. 7680) to 5952.
- MovieRecorder: add the width at `0xE07BCE14` / `0xE07BD16A`.

### ⑧ In-camera playback → `og_encoder.c` (`ogate_sizeindex_apply`)

| ogate patch | Address | Without it |
|---|---|---|
| MVP_GetMovieSize | `0xE0B195DC` | 3840 × 2560 files do not play |
| MVP_GetMovieSizeIndex | `0xE0B19EB6` | **ASSERT 5203 → CRASH73.LOG** [CONFIRMED] |
| CheckCompatiTable | `0xE0B15C98` | Blocks unusual heights or bitrate > 120 Mbps |

**6K:** W = 5952 must pass these checks too, otherwise in-camera playback crashes. The file on the card is still fine.

---

## 3. Order in which ogate applies patches (`ogate_enable_all` in `og_presets.c`)

[CONFIRMED from code]
1. If not at a safe point (MENU/PLAY), cycle LV through MENU and wait.
2. `ogate_pre_reserve_mmu`: reserve MMU pages for the ROM patches.
3. Apply order: playback size index → encoder class → scaler → encoder size switch → live RAM → OrcaParam → DevPath → OrcaCtrl/MovieRecorder → live encoder RAM → recording size table → PostDevelop → encoder pool/heap → canvas → encoder level.
4. **Last, `ogate_slot0_apply`.** It runs `ogate_rawpipe_apply` (`og_rawfe.c`): OutImageSize → AE → timing → SAP/HIVSHD → MvRawPro → SapInOut → ObInteg → shading → mnav → scaler upgrade. Any failure rolls back what was done. Only then is slot 6 remapped to 0 and DAF changed.
5. **Revert** (`og_revert.c`): undoes everything in a fixed order. mnav waits for a safe point.

---

## 4. 6K summary table

| Stage | File | ogate today | 6K needs | Label |
|---|---|---|---|---|
| ① Sensor | `og_sensor.c` | slot 0, timing, 4000/4120 | (optional) vertical window about 2600 rows | UNKNOWN register |
| ② RAW | `og_rawfe.c` | 3496/3388 → 4120/4020 | No change if full readout | CONFIRMED |
| ③ Develop | `og_develop.c` | scaler 6000 → 3840 × 2560 | 1:1 record 5952 × 2496 (template `0xE22D4800`) | CONFIRMED template exists |
| ④ Orca | `og_orca.c` | H 2160 → 2560 | W 3840 → 5952, 8K resize branch | CONFIRMED location |
| Region 3 RAM | `og_memory.c` (mnav) | e00 40 × 2 + e01 15 × 2 | e01 22.5 × 2 (tight) or cut rows | **must measure** |
| ⑤ Encoder | `og_encoder.c` + `og_memory.c` | class 3 → 8K slot 3840 × 2560 | 8K slot 5952 × 2496, heap kind 1 | CONFIRMED location |
| ⑥ Bitstream | `og_memory.c` | B1/B2 25/20 MB | about 37/30 MB | INFERRED |
| ⑦ MP4 | (new) | not needed | **2 width-list patches** | CONFIRMED |
| ⑧ Playback | `og_encoder.c` | 3 patches | add the width | CONFIRMED location |

## 5. What must be measured on the camera before writing 6K code

1. The real MemoryNavigator map (e00/e01/e12) and Heap 5 size in Open Gate 25p 10-bit. Read-only probe.
2. The e01/M1 slot stride for W = 5952: 5952 or 6144.
3. Whether the encoder accepts W = 5952, or needs 5888.

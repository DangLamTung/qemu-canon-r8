# 6K cinemascope (5952 × 2496) on the R8: patch plan

Companion to `R8_MOVIE_PIPELINE.md` (what each stage does) and `R8_6K_DATAFLOW_RAM.md` (RAM numbers).

Labels:
- **[CONFIRMED]**: read from the ROM in this session (instruction bytes checked against the encoder), or already working in ogate.
- **[INFERRED]**: derived, not tested.
- **[UNKNOWN]**: needs a camera measurement or more ROM reading.

---

## 0. Approach

- **Same chain as ogate 4K**, with one extra variable: the target **width**. Today every patch takes `ogate.th` (height). 6K adds `og_tw` (width, 3840 or 5952). Every place below that writes `3840` / `#0xF00` writes `og_tw` instead.
- **Sensor and RAW front-end stay exactly as ogate** (slot 0, full 6192 × 4120 readout). No new risk there.
- **Develop switches from oversampling (6000 → 3840) to 1:1** (6000 → 5952 crop).
- **The encoder keeps using the 8K CodecMgr entry**, as ogate already does, only with 5952 × 2496.
- **Two new patches have no ogate equivalent:**
  - the MP4 writer/sender width list;
  - the playback width check.
- **New preset `og_6k`** in `og_presets.c`. It is a separate menu entry and does not change the 4K presets.

Why 5952 × 2496:
- Both are Thumb-2 modified immediates (`5952 = 0xBA ror 27`, `2496 = 0x9C ror 28`), so every `cmp.w` / `mov.w` patch stays one 4-byte word [CONFIRMED].
- 5952 = 93 × 64. 2496 = 156 × 16. Aspect ratio 2.385:1.

---

## 1. Patch list by stage

Instruction words below were **checked against the ROM** with the same encoder that reproduces the stock bytes ("stock" column = bytes read from `gang100.bin`).

### ① Sensor → `og_sensor.c`: **no new patch**

| # | What | Address | 6K | Note |
|---|---|---|---|---|
| S1 | row → slot, timing, DAF, readout window | (as ogate) | unchanged | full readout; T0..T6 already fit 24/25p [CONFIRMED] |
| S2 | recording size table | `0xE1F80BAC` rec 7..13 | `{3840, th}` → **`{5952, 2496}`** | ogate already writes H; also write W (`og_tw`) |

### ② RAW front-end → `og_rawfe.c`: **no change**

RAW stays 6192 × 4120, so all ten tables stay as ogate [CONFIRMED same input].

### ③ Develop → `og_develop.c`: **main new work**

| # | What | Address | 6K | Confidence |
|---|---|---|---|---|
| D1 | Develop record 19, sizes sub-block `{outW, inW, outH, inH, band, …}` | RAM copy of `0xE22C3E80` rec 19 (+0x4C8 = ROM `0xE22CAB9C`): `{3840, 6000, 2160, 3374, 1924}` | **`{5952, 6000?, 2496, 2496?, 3008?}`**, built from the 1:1 template | location CONFIRMED, values UNKNOWN |
| D2 | 1:1 template | `0xE22D4800` table, 12 entries × 480 B (4 sub-records × 0x78). Getter `0xE02136A2(idx, a, b)`, called from `0xE01F172A`. First entry `{6000, 6000, 3374, 3374, 3008, …, 1534}` | copy the horizontal fields from here | table and getter CONFIRMED (same `PprchMvDevelop.c` literal pool `0xE0213708..1C`); which mode uses it UNKNOWN |
| D3 | Vertical rule (73 fields, `og_dev_apply_v`) | same RAM copy | outH = inH (no vertical scaling) or 2496 from a centred crop | formula CONFIRMED for scaling; 1:1 case untested |
| D4 | MvDevelopMultDirect record 0 | RAM copy of `0xE22D9D50` (contains `{3840, 6000}` at `0xE22DA668`, `0xE22DA738`) | same change as D1 | location CONFIRMED |
| D5 | PostDevelop ratio/crop | RAM `0x0003D1C4…` | recompute for 5952 × 2496 | existing code (`ogate_postdev_refresh_ratio`) |
| D6 | LV window | RAM `0x00022B84…` | recompute for 2.385:1 | existing code |
| D7 | DevPath | RAM copy of `0xE1042D58` / `0xE104B228` | check the width fields | [UNKNOWN] whether it holds W |

**How Canon selects the 1:1 table [CONFIRMED, caller `0xE01F16C6..0xE01F174C`]:**
- Each develop record (32 records, stride `0x57C`) has two fields: `+0x574` (threshold) and `+0x578` (index).
- If the caller's argument is at or above `+0x574`, develop uses entry `+0x578` of the `0xE22D4800` table.
- Otherwise it uses the record's own size blocks at `+0x4E8` / `+0x558`.

| Records | Own block (normal) | 1:1 table entry (when switched) |
|---|---|---|
| 13–18 (inH 3374, 16:9 full width) | 6000×3374 → **3000×1687** (half size) | entries 0–5: **6000×3374 → 6000×3374**, band 3008 |
| 23–28 | 3744×2106 → 3744×2106 | entries 6–11: 3744×2106 1:1 |
| 19 (4K movie, ogate edits this) | 6000×3374 → 3840×2160 | none (index 13 = unused) |

So the stock camera already switches develop to **6000-wide 1:1 output** in some state of records 13–18. [UNKNOWN] what the caller's argument is (it could be a zoom or magnify level).


No new ROM slot is needed: ogate already copies both develop tables to RAM and redirects their literals. 6K only writes different values into those copies.

**Open question for D1/D3:** crop where? There are two options:
- (a) Develop reads 6000 × 2496 rows directly. This needs the vertical window from the readout, or a develop input offset.
- (b) Develop reads 6000 × 4000 and outputs a centred 5952 × 2496.

Which develop fields hold the input offset is **[UNKNOWN]**. The first 6K step therefore keeps the height at 4000 → 2496 with vertical scaling allowed (as today's 4000 → 2560). That tests width first and leaves the crop for later.

### ④ Orca → `og_orca.c`

| # | What | Address | Stock | 6K new word | Confidence |
|---|---|---|---|---|---|
| O1 | OrcaParam W (UHD case) | `0xE017E8B4` | `F44F 6270` `mov.w r2,#3840` | `F44F 52BA` `mov.w r2,#5952` | CONFIRMED |
| O2 | OrcaParam H | `0xE017E888` | `mov.w r1,#2160` | 2496 (existing patch, `th`) | CONFIRMED |
| O3 | OrcaCtrlUtil W (UHD case) | `0xE09D1C28` | `F44F 6070` `mov.w r0,#3840` | `mov.w r0,#5952` (inside ogate's C28 word) | CONFIRMED location |
| O4 | OrcaCtrlUtil H | `0xE09D1C08..2C` | 2160 | 2496 (existing patch) | CONFIRMED |
| O5 | MovieRecorder W (2 paths) | `0xE07BCE14`, `0xE07BD16A` | `F44F 6370` `mov.w r3,#3840` | `F44F 53BA` `mov.w r3,#5952` | CONFIRMED |
| O6 | MovieRecorder H | `0xE07BCDE0`, `0xE07BD134/38` | 2160 | 2496 (existing patch) | CONFIRMED |
| — | OrcaCtrlResizeDSML | `0xE09C0854` | maps 2048/4096/8192 → 1920/3840/7680, **any other width passes through** | **no patch** | CONFIRMED |

### ⑤ Encoder → `og_encoder.c` + `og_memory.c`

| # | What | Address | Stock | 6K new | Confidence |
|---|---|---|---|---|---|
| E1 | Size class W | `0xE05ADA6C` | `F5B9 6F70` `cmp.w sb,#3840` | `F5B9 5FBA` `cmp.w sb,#5952` → class 3 | CONFIRMED |
| E2 | Size class H | `0xE05ADABC` | `bne` | `nop` (existing ogate patch) | CONFIRMED |
| E3 | EncDrvWrapper size switch, UHD case | `0xE05CF0CA` | `F44F 6070` `mov.w r0,#3840` | `F44F 50BA` `mov.w r0,#5952`; H 2496 in ogate's S2..S6 words | CONFIRMED |
| E4 | CodecMgr S8 | `0xE0902D1C` | class 3 → 3840 entry | 8K entry (existing) | CONFIRMED |
| E5 | CodecMgr S9 (W) | `0xE0902D60` | `0xF44F5600` (8192) | **`0xF44F56BA`** (5952) | CONFIRMED encoding |
| E6 | CodecMgr S10 (H) | `0xE0902D64` | `0xE0075787` (4320) | `0xE0076720` (2560, ≥2496 — code in `og_memory.c` keeps 2560; 2496 = `0xE007671C` if ever needed) | CONFIRMED encoding |
| E7 | Ring depth | `0xE0902D7C`, `0xE053BBB4` | 7 | 5 (existing), 4 if Heap 5 is short | CONFIRMED location |
| E8 | M1 pool / M2 / M3 / M4 | `0xE09030D4/D8`, `0xE0902C80/88` | — | **120 / 22 / 6.75 MiB** (M1: 0x07800000, M2: 0x1600000, M3 as 4K; M1 120 MiB = 5 × 23.25, giả định 1.6 B/px; nếu frame theo stride 8192 thì 5×30 = 150 > 120 → **phải đo stride ở T0**) | INFERRED sizes |
| E9 | CVrmCalc plane height | `0xE05E77F8` | `cmp.w r6,#2160` | keep 4K branch for 2496 | INFERRED |
| E10 | Heap 5 kind 1 | `0xE0770BCC` | 106.58 MiB | **166.08 MiB, always on for 6K** | CONFIRMED patch exists |
| E11 | Level | records `0xE2229208…` | L5.1/5.2 | L6.1 (existing). 5952 × 2496 = 58032 MB/frame, within L6.x | CONFIRMED |
| E12 | Live RAM sizes | RAM `0x00023604…` | 3840 × 2160 | 5952 × 2496 | existing code |

### ⑥ Bitstream → `og_memory.c`

| # | What | Address | 6K | Confidence |
|---|---|---|---|---|
| B1 | B1 / B2 | `0xE05AC300/304` | **B1 39 MiB (0x2700000, patch `0x9003701C`), B2 21 MiB (0x1500000, patch `0x70A8F04F`)** — suy từ assert `0xE087A8BC` (B1 ≥ 0x2700000, B2 ≥ 0x1500000, B3 = 0x540000) | CONFIRMED word decode; assert đọc từ appendix |
| B2 | Pool 11 | `0xE05AC4A0/C0` | **−23.25 MiB** (`0x19E7C8C0` / `0x06F37D40`; B1+B2+B2/4 = 65.25 MiB, +22.75 MiB so stock) | CONFIRMED arithmetic |
| B3 | Bitrate | `0xE222996C…`, `0xE222ACEC…` | ≈ 1.5× the 4K rate | INFERRED |

### ⑦ MP4 → **new file section in `og_encoder.c`**

| # | What | Address | Stock | 6K new word | Confidence |
|---|---|---|---|---|---|
| M1 | MovMp4Writer width list | `0xE06CAC88` | `F5B0 5FF0` `cmp.w r0,#7680` | `F5B0 5FBA` `cmp.w r0,#5952` | CONFIRMED |
| M2 | MovMp4Sender width list | `0xE06B4846` | `F5B0 5FF0` `cmp.w r0,#7680` | `F5B0 5FBA` `cmp.w r0,#5952` | CONFIRMED |

The R8 has no 7680 mode, so taking over that entry costs nothing.

### ⑧ Playback → `og_encoder.c`

| # | What | Address | Stock | 6K | Confidence |
|---|---|---|---|---|---|
| P1 | MVP_GetMovieSize W | `0xE0B195C8` | `cmp.w r1,#3840` | `cmp.w r1,#5952` | CONFIRMED location |
| P2 | MVP_GetMovieSize H | `0xE0B195DC` | `bne` | `nop` (existing) | CONFIRMED |
| P3 | GetMovieSizeIndex, CheckCompatiTable | `0xE0B19EB6`, `0xE0B15C98` | — | existing patches | CONFIRMED |

Playback is optional for recording: a missing P1 only breaks in-camera playback, not the file.

### RAM (region 3 / LV) → `og_memory.c` (mnav)

| # | What | ogate 4K | 6K | Confidence |
|---|---|---|---|---|
| R1 | e00 RAW ring | 40 M × 2 | 40 M × 2 (unchanged, full readout) | CONFIRMED |
| R2 | e01 YUV ring | 15 M × 2 | **21.25 M × 2** (stride 5952) / 21.94 (6144) / 29.25 (8192) — `e01 = stride×H×1.5`; 22.5 = 6144×**2560**×1.5, với 2496 là 21.94 | INFERRED, **must measure stride** |
| R3 | Region 3 total | 125 / 127.31 MiB (dư 2.31) | e01×2: **122.50** (stride 5952, dư 4.81) / 123.88 (6144, dư 3.44) / **138.50** (8192, **vượt 11.19**); e01×3: 143.76/145.81 (vượt 16.4–18.5) / 167.75 (vượt 40.4). `e00` giữ 80 M; consumer e00 = CHƯA BIẾT | SUY LUẬN, **cần đo** |
| R4 | e12 | 23.6 M × 3 | unchanged | INFERRED |

---

## 2. Code changes (in the new layout)

1. `ogate.h`: add `og_tw` (3840 default). `og_rom_r8_150.h`: add the new addresses and stock words above.
2. Replace `3840` / `0xF00` with `og_tw` in:
   - `og_sensor.c`: S2.
   - `og_orca.c`: O1, O3, O5.
   - `og_encoder.c`: E1, E3, E12.
   - `og_memory.c`: E5, E6.
3. New `og_develop.c` path: `ogate_develop_1to1_apply()` builds D1/D4 from the `0xE22D4800` template. It is used when `og_tw > 3840`.
4. New `og_encoder.c` patches: M1, M2, P1. Each gets its own `ogate_*_revert()`.
5. New memory sizes for E8, B1 and R2 in `og_memory.c`, selected by `og_tw`.
6. `og_presets.c`: `ogate_apply_6k_scope()` sets `og_tw = 5952`, `og_th = 2496`, 24/25p only, heap kind 1, then runs `ogate_enable_all`.
7. `og_revert.c`: call the new reverts in the same order slots as the patches they mirror.

Each new patch is written stock-checked (refuse if the ROM word is not the expected stock word) and revertible, like the existing ones.

---

## 3. Test ladder (one build per step, stop at the first failure)

| Step | What is on | Pass if | Tells us |
|---|---|---|---|
| T0 | Read-only probe in OG 25p 10-bit | log has the mnav map, Heap 5 size, e01 stride | the real RAM numbers for R2/R3 |
| T1 | ogate 4K + M1/M2 only (no width change yet). P1 moved to T2: it replaces the 3840 check, so it would break 4K playback | 4K still records and plays | the new patches are harmless |
| T2 | W = 5952 at encoder + MP4 + Orca (E1, E3, E5, O1, O3, O5, M1, M2), develop **still 3840** | REC starts, file has 5952 width (left part black or stretched) | encoder accepts 5952, or needs 5888 |
| T3 | + develop 1:1 (D1–D4), H still 4000 → 2496 scaled | picture is correct, no colour or band errors | develop works 1:1 at 6000 |
| T4 | + e01 21.25–29.25 M × 2 (theo stride), B1/B2 39/21 MiB, bitrate | 30 s REC at 25p without drops | RAM and bandwidth OK |
| T5 | crop instead of vertical scale (if D1 offset found) | correct framing | final 6K scope |

For every REC test, check the clip with `scripts/check_6k_clip.py` (plan section 4.2 of `R8_6K_SCOPE_DEEPSEEK_PLAN.md`) and read `OGATE.LOG`.

---

## 4. Unknowns, in order of risk

1. **Region 3 RAM**: e01 stride for W = 5952 (5952 or 6144). Measure at T0.
2. **Encoder width**: 5952 (93 × 64) accepted, or needs 5888 (46 × 128). Answered by T2.
3. **Develop 1:1 fields**: which mode the `0xE22D4800` table serves, and which field is the input offset for a vertical crop. Answered by ROM reading plus T3.
4. **DevPath**: whether its records hold the width (D7).

---

## 5. Implementation status (branch `feat/6k-experiment`)

Menu: **Open Gate → Options → 6K experiment → Step / Run step.** The step is not saved in `ogate.cfg`; it is OFF after every reboot.

| Step | Code | What it does |
|---|---|---|
| T0 | `ogate_6k_probe()` in `og_6k.c` | Read-only. Logs every 6K ROM word (current, stock, new), develop records 13 and 19 (`+0x4E8`, `+0x558`, `+0x574`, `+0x578`), 1:1 table entries 0 and 6, size table records 7–13, a memory estimate, and (diag build) the HEAP/BLK lines. |
| T1 | `ogate_apply_6k_video()` step 2 | The normal 4K 24–30p preset, then M1 + M2 (MP4 writer/sender accept 5952 in place of 7680). |
| T2 | `ogate_apply_6k_video()` step 3 | `og_tw = 5952`, `og_th = 2496`, then the 4K chain with the width taken from `og_tw`, plus O1, O5a, O5b, E1, P1 and the 6K memory layout. Develop still outputs 3840 wide. |
| T3+ | not written | Needs the develop crop field (section 4, item 3) and the T0/T2 RAM numbers. |

What `og_tw` changes when it is 5952 (it is 3840 in every other preset, so 4K builds produce the same patch words as before):

| File | Patch | 4K | 6K |
|---|---|---|---|
| `og_sensor.c` | size table rec 7–13 | H only | W and H |
| `og_orca.c` | OrcaCtrlUtil C20/C24 `movw r0` | 3840 | 5952 |
| `og_encoder.c` | encsize2 S2 `movw r0` | 3840 | 5952 |
| `og_encoder.c` | live RAM encoder pairs | H only | W and H |
| `og_memory.c` | ring S9 | 3840 | 5952 (`0xF44F56BA`) |
| `og_memory.c` | M1 / M2 / B1 / B2 / Pool11 | 85 / 13 MiB, B1 25 / B2 20, Pool11 −8 | **120 / 22 MiB, B1 39 / B2 21 MiB, Pool11 −23.25 MiB** [M1/M2 INFERRED: 5952/3840 scaling; B1/B2 từ assert] |
| `og_memory.c` | Suite A heap 5 | kind 0 (106.58 MiB) | kind 1 (166.08 MiB), as the 10-bit 50p preset |

New ROM words in `og_6k.c` (all checked by disassembling the patched bytes; every one decodes as `#0x1740` = 5952):

| # | Word address | Stock | New |
|---|---|---|---|
| M1 MP4 writer | `0xE06CAC88` | `0x5FF0F5B0` | `0x5FBAF5B0` |
| M2 MP4 sender | `0xE06B4848` (insn at `…846`) | `0xD0135FF0` | `0xD0135FBA` |
| O1 OrcaParam W | `0xE017E8B4` | `0x6270F44F` | `0x52BAF44F` |
| O5a MovieRecorder #1 W | `0xE07BCE14` | `0x6370F44F` | `0x53BAF44F` |
| O5b MovieRecorder #2 W | `0xE07BD16C` (insn at `…16A`) | `0xE9C06370` | `0xE9C053BA` |
| E1 enc size class W | `0xE05ADA6C` | `0x6F70F5B9` | `0x5FBAF5B9` |
| P1 playback W | `0xE0B195C8` | `0x6F70F5B1` | `0x5FBAF5B1` |
| M2 pool hw1 | `0xE0902C7C` | `0xF44F68C8` | `0xF04F68C8` (with `0xE0902C80` → `0xF8DF78B0`: `mov.w r8,#0x1600000`) |

`og_6k.c` re-derives each new word from the stock word at apply time and refuses if the stock word does not carry the expected immediate (3840 or 7680).

**MMU budget:** ogate 4K reserves 26 runtime 64 kB pages; M1/M2 add 2 (`0xE06C…`, `0xE06B…`); the R8 has 28 (`CONFIG_MMU_RUNTIME_PAGES_MAX`). So 6K refuses to run with Orca DISP on (that would be page 29).

**Known risk at T2:** Orca and the encoder are told 5952 while develop still writes 3840-wide lines into e01. Expect a wrong picture. Over-reading e01 is a read, not a write, but this is [UNKNOWN] until tested.

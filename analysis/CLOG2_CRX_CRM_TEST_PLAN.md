# R8 1.5.0: CLog2 + realtime LUT, CRX, CRM. Review and test plan

Date: 2026-12-23. ROM: `gang100.bin`. Nothing here has been installed or run on the camera. Built so far: CRX (PR #20) and `clogtrc` (section 2.3).
Tags: **[V]** checked in ROM, code or logs. **[I]** inferred. **[U]** unknown.

## 0. Summary

| Feature | Where it stands | What blocks it | First experiment |
|---|---|---|---|
| CRX (C-RAW in MLV) | Rewritten in PR #20, builds and loads in QEMU [V] | Not run on the camera; 12/10-bit acceptance and write speed [U] | X1: 1440p 14-bit, film a millisecond timer |
| Monitor LUT | Not started on this path | Nothing known. Canon's gamma tables are in RAM and the converter is identified [V] | L1: change one RAM table with View Assist on |
| Recorded CLog2 | The stage that makes the recorded CLog3 curve is found: gamma tables in the "Kaito" develop block, loaded only when Canon Log is on [V] | Not yet confirmed on a recorded clip | C1: put a ceiling on that table and measure the clip |
| CRM | Bayer reaches the 6 slots, 0-byte file | Frames never reach the encoder [U]; four more obstacles behind it are known and have patches [V] | E0: encoder alone, one frame |

Order: **CRX, then LUT/CLog2, then CRM.** The CRX fix is ready to test. CRM has the most unknowns.

## 1. CRX

### 1.1 What was wrong (old code)
1. **[V]** The direct source encoded one live surface instead of the captured frames, so "285 frames / 11.4 s at
   1440p" is not proof of continuous recording. The slot source applied the crop twice.
2. **[V]** Frame headers were read at write time, and the address FIFO (64) was smaller than the queue (241).
3. **[V]** Slow writer: several small writes per frame, `msleep(10)` on release, one frame at a time. 11.5 MB/s on the camera.

### 1.2 Fix: PR #20 (`claude/crx-fast-writer`)
- Each captured frame is encoded as it arrives; the compressed frame goes into a slot with its own header.
  The direct source and its options are gone.
- Writes are grouped, up to 32 MB each.
- 14, 12 and 10 bit are set in the pack unit of the sensor DMA (`0xE0848504`: 0x21 / 0x11 / 0x01), the same
  function CRM uses [V]. CRM also writes a second register (`0xE08481C8`); its meaning is [U], menu
  RAW debug > "CRX LSB step", default off.
- All resolution and aspect presets can be selected.

Status: builds, and the modules load at boot in QEMU with no error [V]. QEMU has no CRX encoder, so recording is
untested. **Never run on the camera; not installed.** Whether Canon's encoder accepts 12 and 10 bit, and the real
write speed, are [U].

### 1.3 Experiments
Common setup: 25p, tripod, exposure 1/1000, a phone showing a running millisecond timer beside a static chart.
After every clip keep the MLV, `ML/LOGS/RAWREC.LOG` and `ML/LOGS/CRAW_TEST.LOG`.

| ID | Setup | Pass | If it fails |
|---|---|---|---|
| X1 | 2560x1440, 14-bit, 10 s | Every timer step 40 ms, frame numbers continuous, picture not shifted | Read the encoder error and dropped frames in the logs |
| X2 geometry | Same scene as uncompressed 14-bit MLV and CRX | Same framing to the pixel | The offset gives the wrong crop term |
| X3 lossless | Lens cap on, then static chart: CRX vs uncompressed | Mean and noise per channel match within 1 DN | Do not call it lossless |
| X4 bit depth | X1 at 12-bit, then 10-bit | Decodes, colours and black level right | 12-bit: repeat with "CRX LSB step" on |
| X5 speed | 1080p, 1440p, then 4K crop, until stop | Read encode time, MB/s and dropped frames in the logs | Encode time > 40 ms: limit the resolution |
| X6 length | Best X5 mode, 3 minutes, 3 times | No drops, file opens each time | Report the honest limit |

## 2. CLog2 and realtime LUT

### 2.1 New ROM facts
1. **[V] Canon's CLog3 curve is found, and it is in RAM.** Table `0x27550`, 83 x u32, 4 knots per octave,
   12-bit code minus black (128 x 4), up to 16.0 linear. It matches the published CLog3 formula within
   1.35 LSB of 12 bits over 77 knots. A search of the ROM for the same curve on octave-spaced or linear knots
   found only two stored copies of this same table (`0xE233BDE8`, loaded to RAM at boot, and one near `0xE1DEB5D4`).
2. **[V] It belongs to the "Hrady" converter**: input curve, 3x3 matrix, output curve. `0xE0246248(in, out, assist, regs)`
   chooses the tables; each format is `{colour matrix, range, gamma}` and gamma 5 is CLog3. Emulated on the real ROM code:

   | In -> out | Input curve | Matrix | Output curve |
   |---|---|---|---|
   | CLog3 -> same | none (bypass) | none | none |
   | CLog3 Cinema Gamut -> 709, gamma 0 | `0x26CDC` | `0x26364` | `0x26D88` |
   | CLog3 709 -> 709, gamma 0 | `0x26CDC` | none | `0x26D88` |
   | CLog3 -> other gamut, CLog3 | `0x26CDC` | `0x26364` | `0x27550` |

   Users are the rear panel ("Pnl"), viewfinder ("Evf") and line output ("Ln"). This is the hardware behind View Assist.
3. **[V] It is not shown to be in the recorded path.** For CLog3 the live develop sets output equal to input
   (`0xE0299B8E`), which is a bypass. The movie PMA stage passes a null Hrady pointer (`0xE0152C1C`).
   Changing `0x27550` alone should therefore not change the file [I].
4. **[V] The recorded curve is set in the live develop, block "Kaito"** (demosaic, matrices, two gammas), before the cube:

   | Step | Address | What it does |
   |---|---|---|
   | Develop setup | `0xE0299550` (`ColorLvAlgor.c`) | Builds the register image, one per frame |
   | Test | `0xE02996B6` | `ctx+0x13C` = Canon Log on. Off: the block is skipped and the picture-style gamma stays |
   | Load CLog set | `0xE0B313A8` | Copies matrices and two gamma curves, turns on the 25-grid cube |
   | Curve A | ROM `0xE1476ABC` + 0x84 x row -> image +0x7B0 | 33 words |
   | Curve B | ROM `0xE14770CC` + 0x84 x row -> image +0x954 | 33 words, same values as A |
   | Row | `0xE028071C` | 10 rows by ISO (`ctx+0x166`), 1 stop from `0x1000` = 1; later rows are finer |

   Each row is 25 knots plus 8 words for the darkest part (meaning [U]).
5. **[V] The values are CLog3.** With the scale fixed at 2048, `2048 x CLog3(g x) - c` fits all 10 rows within 5 to 15 units.
   The same fit gives 66 to 90 units with CLog and 113 to 292 with CLog2. `g` grows with ISO from 0.088 to 0.69.
   This also explains why the cube's grey axis is a straight line: its input is already CLog3.
   Card log: `Log3Gamma[ON]: 2 1`, so index 2 (`0xE14960C8`) is the cube in use.
   Ruled out as the curve: the 512-word table `0xE1989A08` (all zeros, so do not run the `ogprobe` tone hook),
   the noise-reduction set, and the clarity/ALO curves (these are gains).
   Open: the two curves' roles, the output scale, and where the black offset (128 in 10-bit) is added [U].
6. **[V] Correction:** PostDev maps `CanonLogGamma` 3 to code 5 but 2 to code **2** (`0xE017E028`). Older notes say both map to 5.

### 2.2 What this means
- **Monitor LUT: feasible.** Tone curve plus 3x3 matrix, on the display only, using Canon hardware and RAM writes.
  It cannot do hue-dependent 3D looks. The 3D cube (`lvlut`) still can, but it changes the recording too.
- **Recorded CLog2 today is a transform.** Near black CLog2 is about 4.6 times steeper than CLog3, so a 10-bit CLog3 step
  becomes 4 to 5 codes and shadows can band. "Real" CLog2 needs the curve changed before that quantisation: in curves A and B.
- CLog2 adds no sensor dynamic range. For RAW clips it is exact in post (`tools/lut/post/linear_to_clog2.cube`).

### 2.3 Experiments
| ID | Setup | Read | Decision |
|---|---|---|---|
| L0 log only | Capture Canon's own log lines `Pnl/Evf/Ln In/Out ColMtx,DataRange,Gamma` (class 60, level 3) and checksum the RAM tables. No hook. Cases: CLog3 off/on, View Assist off/on, LV and REC | Which format each display uses, and at which action the line is printed again | That action is the reload trigger for L1 |
| L1 monitor | CLog3 on, View Assist on. Write a clearly different curve to `0x26D88` (84th word onward untouched), toggle View Assist, record 5 s, restore | Panel changes? File changes? | Panel only: build the monitor LUT. Both: the converter is in the record path. Neither: wrong table or no reload, use the L0 log |

**Where is the recorded curve made?** Test module `clogtrc` (`modules/clogtrc/` in magic-lantern-r8_build150), menu Debug > "CLog3 curve test".
It edits curves A and B in place. A curve that shapes the recording must also limit it, so a ceiling at a known height
in the table has to appear in the clip at a known code. No colour judgement is needed.

Setup: movie mode, Canon Log 3, 4K 25p 10-bit, manual exposure, fixed ISO, tripod. Scene with a clearly overexposed lamp
or window and a grey ramp. After each change turn the ISO one step up and back, so that Canon reloads the table, and
check `ML/LOGS/CLOGTRC.LOG`: it says whether the live develop now holds the edited row. 5 s per clip, then
`python3 judge_clip.py CLIP...`

| ID | Test / curves | Expected highest code, 10-bit [I] |
|---|---|---|
| C1 | OFF | Stock ceiling, clearly above 640 |
| C2 | Clamp 1024, A+B | About 640 |
| C3 | Clamp 768, A+B | About 512 |
| C4 | OFF again | Same as C1 |
| C5 | Clamp 768, A only | Shows whether A carries brightness |
| C6 | Clamp 768, B only | Shows whether B carries brightness |
| C7 | CLog2 shape, A+B | Only after C1-C6 pass |

| Result | Meaning | Next |
|---|---|---|
| C2 and C3 have different flat ceilings, C4 = C1 | **Proven: this table makes the recorded curve.** The two ceilings give the scale and the black offset | C7, then L3 |
| Only one of C5, C6 has the ceiling | That curve carries luma | Edit only that one, look at colour for the other |
| Log says the edited row is live, but the clip does not change | The recorded curve is made elsewhere | Hook the Kaito register writer (`0xE0CE5D8E`) and dump what REC loads |
| Log says the edited row is not live | Test not valid | Fix the reload step, do not draw a conclusion |

**L3 real CLog2:** rebuild the 10 rows with the scale and offset measured above. Pass: grey card from -8 to +6 stops within
2 codes (10-bit) of the CLog2 formula, and no regular gaps in the shadow histogram. With gaps it is still a transform and must be labelled so.
C7 is only an estimate: it keeps Canon's 8 dark words, and black sits about 33 codes too high [I].

Checked so far [V]: Canon's own `0xE0B313A8` run on ROM data (`rom_emulation/emulate_clog_gamma.py`) writes the rows above;
`clogtrc` builds, loads in QEMU with no error and edits exactly the intended words; `judge_clip.py` reads 640 and 512 on synthetic
clips made with those ceilings. **Not on the camera, not installed.** The live-row readout cannot be tested in QEMU.

Safety: L0 and L1 patch no ROM; C1-C7 remap ROM data pages. No change is accepted while recording, and OFF or a restart
undoes it. L1 must save the original 83 words first and refuse to write if they do not match this ROM.

## 3. CRM

Full plan: `CRM_FINISH_PLAN.md`. Short version:

- **[V]** Bayer frames fill the 6 slots. No run has ever reached the encoder, and the reason is **[U]**.
- **[V]** Four more obstacles wait behind that, each with a prepared patch: missing work memory 97, codec 18 refusing 12-bit
  data, a 900 Mbps (112 MB/s) default rate on a 40-43 MB/s card, and a slot pool that fills before the file is open.

| ID | Build | Question | Stop or go |
|---|---|---|---|
| E0 | Encoder alone, one captured frame | Can the R8 encoder make a CRM frame, and how large is it? | No completion with either codec: stop CRM |
| E1 | Measurement only in the recorder | Which event is dropped, in which state? | Names the fix |
| E2 | E1's fix + memory, codec and rate patches | First finished frame, file > 0 bytes | Two failed fixes: stop CRM |
| E3 | + 12-slot pool | 5 s without "bayer full" | |
| E4 | Same | 30 s, clean stop, opens in Resolve | |

## 4. What is needed
| Step | Camera time | Needs |
|---|---|---|
| X0 | 5 min | Card and a phone timer |
| X1-X5 | 1 session | New `mlv_lite` build |
| C1-C7 | 1 session, about 15 min | `clogtrc` (built), bright lamp or window |
| L0-L1 | 1 session | Small test module (not built) |
| E0-E1 | 1 session, about 20 min | Encoder-only module and `crm_exp` measurement build (neither built) |

Emulation scripts for sections 2.1 and 2.3: `rom_emulation/emulate_log_converter.py`, `rom_emulation/emulate_clog_gamma.py`.

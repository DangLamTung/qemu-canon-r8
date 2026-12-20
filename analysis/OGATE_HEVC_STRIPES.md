# Open Gate HEVC 10-bit: horizontal stripes every 64 rows

Date: 2026-12-20. Revised after review on the same day.

Labels:
- **[CONFIRMED]**: measured on the clips below.
- **[INFERRED]**: reasoning, not yet tested.
- **[UNKNOWN]**: open.

## 0. Reproduce

Everything is on GitHub, branch `feat/6k-experiment`:

| Commit | Content |
|---|---|
| `78be240` | `ogate.cvrm` switch: `og_memory.c` (skips encpool group 8 = `og_r8_enc_cvrm_cells`), `og_menu.c` (config + menu), `ogate.h` |
| `dbcdcbb` | this report + `scripts/og_stripe_measure.py` |

The branch uses the split module (`og_*.c`), not the single-file `ogate.c`. To read it on a machine that is on another branch, without touching the working tree:

```
git fetch origin feat/6k-experiment
git show origin/feat/6k-experiment:ml_build_r8_150/modules/ogate/og_memory.c | grep -n og_cvrm
git show origin/feat/6k-experiment:scripts/og_stripe_measure.py
```

Clips (card `DCIM/100CANON`, still on the card on 2026-12-20):

| Clip | md5 | Bytes |
|---|---|---|
| MVI_7702.MP4 | `a37a5d8d19cc211113d50e999b378f68` | 1155322656 |
| MVI_7703.MP4 | `3540ef3c04b823ebf72bf32afcfcd489` | 325644200 |
| MVI_7707.MP4 | `097640db9eb6048e208d8190818646c1` | 88861252 |
| MVI_7713.MP4 | `629c1b1cb3cf80457d9f4c20387123b1` | 39608408 |
| MVI_7734.MP4 | `f3961a57adc920243fd78c4989822f4a` | 365744560 |

Command: `python3 scripts/og_stripe_measure.py MVI_7713.MP4 3840 2560 37`. The full per-frame output is in the appendix.

## 1. Symptom

Thin horizontal lines across the whole frame in 4K Open Gate (3840 × 2560) 10-bit HEVC clips. They are most visible in dark, flat areas (for example the cup in MVI_7713).

## 2. Clips

| Clip | Mode | Codec / depth | Size | Rate | Camera motion |
|---|---|---|---|---|---|
| MVI_7713 | Open Gate 25p | HEVC Rext 4:2:2 **10-bit** | 3840 × 2560 | 211 Mbps | still for frames 0–8, then panning |
| MVI_7707 | Open Gate 25p | HEVC Rext 4:2:2 10-bit | 3840 × 2560 | 198 Mbps | same pattern |
| MVI_7702 | Open Gate 50p | HEVC Rext 4:2:2 10-bit | 3840 × 2560 | 324 Mbps | almost still |
| MVI_7734 | Open Gate | **H.264 8-bit** | 3840 × 2560 | — | moderate motion |
| MVI_7703 | Canon stock 4K | HEVC Rext 4:2:2 10-bit | 3840 × 2160 | — | — |

What the metrics mean:
- **r64**: mean |row step| at rows that are multiples of 64, divided by the median row step.
- **r32**: the same at rows 32 mod 64.
- **c64**: the same for columns that are multiples of 64.

A clean picture gives about 1.0–1.3. These numbers depend strongly on motion, content and QP. **Comparing different clips is only a rough guide. The only fair comparison is the A/B in section 5: same scene, same pan, same settings.**

## 3. Results

### 3.1 Shape [CONFIRMED]

- The main period is **64 rows**. There is a weaker one at **32 rows**. c64 stays at about 1.0, so the seams are horizontal only.
- The 32-row seam is **[UNKNOWN]**. It could be a 32-row CU or transform split, or a 32-row CME block. Nothing has tested either.
- At 2× zoom, 7713 frame 17 (panning) shows heavy quantisation with blocks that are wide horizontally.

### 3.2 Which clips have it [CONFIRMED for the clips; cause not isolated]

| Clip | r64 (range over frames) |
|---|---|
| 7703 stock HEVC 4K | 0.91–1.29, flat |
| 7734 Open Gate H.264 8-bit | 1.12–1.24, flat, with motion 1–5 |
| 7713 Open Gate HEVC 25p | 0.96–1.83 (still) → 2.1–5.1 (panning) |
| 7707 Open Gate HEVC 25p | 0.97–2.1 (still) → 2.5–4.5 (panning) |
| 7702 Open Gate HEVC 50p, still | 1.37–1.79 |

Readout, RAW front end, develop (4000 → 2560) and Orca are the same for 7734 and 7713. 7734 is clean. That points away from the pre-encoder pipeline, but **it does not isolate the HEVC encoder**. 7734 differs from 7713 in **two** variables:
- the codec (H.264 vs HEVC);
- the bit depth (8 vs 10 bit, which also means a different picture style and Orca output format).

**Whether H.264 uses CVrmCalc plane 6 / GvCme is [UNKNOWN].** No ROM code has been read for this. The first draft said "H.264 does not use this block"; that was an assumption.

### 3.3 Motion dependence [CONFIRMED]; mechanism [UNKNOWN]

MVI_7713:

| Frames | Global motion (mean frame difference at 1/4 scale) | r64 |
|---|---|---|
| 0–8 (still) | 0.8–2.7 | 0.96–1.83; frame 2, the first I-frame: **0.96** |
| 9–11 (pan starts) | 3.1–3.8 | 2.08–2.40 |
| 12–33 (panning) | 4.1–9.5 | 2.57–5.13 |
| I-frames 14, 26, 36 | 7.1 / 5.8 / 2.8 | **4.04, 4.26, 4.57** |

MVI_7707 has the same curve.

- The later I-frames have stripes. An I-frame references no other frame, so the cause is **not only inter prediction**.
- But those I-frames all fall in or right after motion, and frame 2 was in a still part. So motion/content and encoder state (QP, rate control) are confounded here.
- The first draft blamed rate control. That is a guess, not a result.

### 3.4 Ruled out on these frames [CONFIRMED]

- **Brightness sawtooth inside a band** (shading gain or scaler phase): the average profile over a band's 64 rows stays within ±2 codes (10-bit) and has no consistent shape.
- **Different detail level per band** (per-CTU-row QP steps): the horizontal high-frequency energy per band is smooth and the same in frames 2 and 14.
- **Horizontal tearing at seams**: the horizontal shift across a seam is about 1 px, against 0.4–0.9 px mid-band. Weak and not systematic.

## 4. Hypotheses [INFERRED]

Main suspect: the **CVrmCalc HeightCMEReduct patch** (`og_r8_enc_cvrm_cells`, `0xE05E77F8`):
- Stock `cmp.w r6,#2160` sends 2560 to the 8K branch (`h >> 3`). ogate's threshold of 2880 keeps 2560 in the 4K branch (`h >> 2`).
- The encoder also runs on the 8K CodecMgr ring slot (S8).

Possible mechanisms, which the A/B alone **cannot** tell apart:
1. GvCme mode mismatch: hardware in 8K mode (1/8 vertical), descriptor at 1/4, or the reverse.
2. M2 (CME, `0xE0902C80`, 13 MiB) or M3 (reduced image, `0xE0902C88`, 6.75 MiB) too small for the `h >> 2` plane.
3. A rate-control or QP side effect of CME quality.
4. CME throughput at the larger plane.

Other suspects that do not involve CVrmCalc:
- the 10-bit-only path (bit depth in 3.2);
- HEVC level/bitrate rows tied to the 2160-row stock record.

## 5. Tests

### 5.1 A/B on CVrmCalc (one variable)

Menu: **Open Gate → Options → CME reduce (CVrm)**, config `ogate.cvrm`:
- `Stock h/8`: patch not applied.
- `Patched h/4`: as before (default 1).

Both runs need the **same scene, ISO, shutter, picture style, codec (HEVC 10-bit 25p), bitrate setting and pan** (for example: still 2 s, pan left-right 2 s, still 2 s).

1. Set `Stock h/8` → Enable Open Gate (24–30p) → record 10 s.
2. Revert → set `Patched h/4` → Enable → record 10 s.
3. Run the script on both clips. Compare r64 frame by frame in the same segment (still, panning, still).

How to read it:
- `h/8` clean, `h/4` striped: the CVrmCalc patch is **involved**. Which of mechanisms 1–4 it is stays open (section 5.2).
- Both striped: CVrmCalc is not the cause. Next: the 10-bit path (record Open Gate HEVC **8-bit** if the camera offers it, or H.264 vs HEVC at the same depth), then M2/M3.
- `h/8` fails (REC error, `GetCvrm NULL`, hang): M3 was sized for `h/4`. Keep OGATE.LOG.

### 5.2 Separating the mechanisms (after 5.1)

- **Size vs mode:** keep `h/4` and raise M2/M3 (needs a build). If the stripes go, it was buffer size. If not, it points to mode.
- **QP/rate control vs motion:** record still → pan → **still for 3 s or more**, so an I-frame lands in the still part after the pan. A clean late I-frame means the stripes follow content/motion. A striped one means encoder state carries over.
- **Logging:** read the CME/M2/M3 sizes from the diag HEAP/BLK lines (`ogate_heap_snap`) during REC. Per-frame QP needs an HEVC bitstream parser; [UNKNOWN] tool.

### 5.3 Install and safety

- Copy `ogate.mo` to `ML/MODULES/` on the card (FAT is case-insensitive; this card shows `ML/modules`). Modules load at boot, so **power-cycle** after copying.
- Back up `ML/SETTINGS/ogate.cfg` (or note its `ogate.cvrm` line) before the test.
- If the camera hangs: take the battery out, put it back, and boot. If it hangs again at boot or when enabling, either set `ogate.cvrm = 1` in `ML/SETTINGS/ogate.cfg` on a computer, or put the previous `ogate.mo` back (`ML/modules/STALE/`).
- Keep `ML/LOGS/OGATE.LOG` and `OGATE.PRV` from the failing run.

## 6. Status

- [CONFIRMED] Symptom shape; seen in Open Gate HEVC 10-bit and not in the stock HEVC or Open Gate H.264 8-bit clips; dependence on motion.
- [INFERRED] CVrmCalc patch involved. Mechanism open.
- [UNKNOWN] Whether H.264 uses CVrmCalc/GvCme; the 32-row seam; the A/B result (not run yet).
- Module with the switch: `~/Documents/qemu-r8/tmp/ogate_cvrm/ogate.mo` (diag build of `78be240`, md5 `00a4bbbad68fcdba9cff58ff4d5c09d0`). Not yet on the card.

## Appendix: per-frame output

Format: `frame + type : r64 / r32 / c64`.

```
MVI_7713.MP4 0B:1.18/1.20/c1.14 1B:1.11/1.13/c1.08 2I:0.96/0.98/c0.98 3B:1.63/1.35/c1.06 4B:1.36/1.36/c1.04 5P:1.24/1.23/c1.14 6B:1.40/1.40/c1.09 7B:1.83/1.56/c1.12 8P:1.71/1.49/c1.12 9B:2.08/1.64/c1.20 10B:2.40/1.73/c1.25 11P:2.15/1.82/c1.20 12B:4.60/2.79/c1.67 13B:3.02/2.00/c1.55 14I:4.04/2.38/c1.48 15B:4.04/2.39/c1.64 16B:4.27/2.36/c1.66 17P:3.53/2.20/c1.55 18B:2.93/2.07/c1.41 19B:3.48/2.29/c1.41 20P:3.33/2.21/c1.37 21B:3.27/1.96/c1.31 22B:2.57/1.91/c1.27 23P:2.90/2.34/c1.31 24B:5.13/2.75/c1.53 25B:3.42/1.85/c1.35 26I:4.26/2.47/c1.47 27B:3.02/1.89/c1.39 28B:2.64/2.01/c1.35 29P:2.82/2.12/c1.39 30B:2.74/1.88/c1.33 31B:3.32/2.15/c1.49 32P:4.02/2.64/c1.43 33B:3.58/2.26/c1.46 34B:3.02/2.02/c1.31 35P:2.83/2.57/c1.28 36I:4.57/2.67/c1.55
MVI_7707.MP4 0B:1.22/1.22/c1.24 1B:1.15/1.15/c1.19 2I:0.97/0.98/c1.03 3B:1.69/1.39/c1.14 4B:1.47/1.44/c1.12 5P:1.32/1.30/c1.22 6B:1.80/1.43/c1.16 7B:2.11/1.53/c1.21 8P:1.71/1.58/c1.15 9B:2.03/1.64/c1.22 10B:2.01/1.63/c1.25 11P:2.08/1.62/c1.18 12B:3.57/2.18/c1.59 13B:2.86/1.88/c1.56 14I:3.74/2.26/c1.45 15B:2.93/1.65/c1.51 16B:3.07/1.98/c1.39 17P:2.62/1.96/c1.42 18B:3.07/1.85/c1.40 19B:2.57/1.81/c1.31 20P:2.74/1.71/c1.26 21B:2.57/1.70/c1.31 22B:2.77/1.86/c1.42 23P:2.49/2.05/c1.31 24B:4.15/2.50/c1.43 25B:3.06/1.91/c1.47 26I:4.30/2.48/c1.55 27B:3.08/2.03/c1.45 28B:2.98/1.82/c1.26 29P:2.68/1.85/c1.26 30B:2.96/1.81/c1.28 31B:2.83/2.03/c1.29 32P:2.88/2.03/c1.28 33B:3.16/2.03/c1.31 34B:3.01/1.97/c1.32 35P:3.23/1.99/c1.26 36B:4.12/2.60/c1.44 37B:3.42/2.14/c1.47 38I:4.45/2.63/c1.54 39P:3.16/2.02/c1.44
MVI_7703.MP4 0B:1.29/1.30/c1.27 1B:0.97/0.98/c1.03 2I:0.91/0.91/c1.01 3B:1.12/1.12/c1.17 4B:1.16/1.16/c1.20 5P:1.20/1.20/c1.25 6B:1.12/1.13/c1.19 7B:1.12/1.12/c1.20 8P:1.18/1.17/c1.23 9B:1.16/1.16/c1.21 10B:1.15/1.14/c1.19 11P:1.13/1.13/c1.20 12B:1.14/1.13/c1.19 13B:1.15/1.14/c1.18 14P:1.15/1.14/c1.20 15B:1.15/1.14/c1.18 16B:1.14/1.14/c1.18 17P:1.15/1.14/c1.20 18B:1.15/1.16/c1.18 19B:1.15/1.16/c1.19 20P:1.14/1.15/c1.20 21B:1.15/1.16/c1.18 22B:1.15/1.16/c1.18 23P:1.18/1.17/c1.21 24B:1.12/1.12/c1.19 25B:1.15/1.16/c1.23 26I:1.06/1.05/c1.14 27B:1.17/1.17/c1.23 28B:1.17/1.17/c1.21 29P:1.18/1.20/c1.24 30B:1.17/1.17/c1.20 31B:1.16/1.17/c1.21 32P:1.15/1.14/c1.20 33B:1.17/1.17/c1.20 34B:1.18/1.17/c1.19 35P:1.14/1.14/c1.19 36B:1.18/1.18/c1.19 37B:1.17/1.16/c1.19 38P:1.14/1.13/c1.17 39P:1.17/1.17/c1.19
MVI_7734.MP4 0B:1.19/1.18/c1.24 1B:1.14/1.16/c1.21 2I:1.12/1.14/c1.15 3B:1.22/1.21/c1.26 4B:1.18/1.20/c1.26 5P:1.15/1.17/c1.20 6B:1.15/1.19/c1.24 7B:1.17/1.21/c1.25 8P:1.16/1.20/c1.23 9B:1.17/1.17/c1.26 10B:1.17/1.15/c1.22 11P:1.21/1.17/c1.26 12B:1.19/1.13/c1.23 13B:1.21/1.17/c1.23 14P:1.17/1.18/c1.23 15B:1.16/1.19/c1.22 16B:1.17/1.21/c1.22 17P:1.19/1.19/c1.23 18B:1.22/1.21/c1.24 19B:1.24/1.19/c1.26 20P:1.20/1.15/c1.22 21B:1.20/1.16/c1.22 22B:1.22/1.21/c1.22 23P:1.23/1.23/c1.24 24B:1.22/1.22/c1.25 25B:1.17/1.21/c1.25 26I:1.22/1.29/c1.28 27B:1.23/1.30/c1.29 28B:1.17/1.22/c1.24 29P:1.20/1.25/c1.29
MVI_7702.MP4 0B:1.79/1.58/c1.15 1B:1.48/1.24/c1.22 2I:1.55/1.11/c1.19 3B:1.52/1.24/c1.24 4B:1.54/1.32/c1.16 5P:1.51/1.34/c1.16 6B:1.58/1.36/c1.17 7B:1.52/1.39/c1.15 8P:1.43/1.40/c1.12 9B:1.49/1.32/c1.15 10B:1.50/1.34/c1.15 11P:1.47/1.35/c1.13 12B:1.45/1.28/c1.15 13B:1.44/1.27/c1.14 14P:1.44/1.31/c1.12 15B:1.39/1.27/c1.14 16B:1.39/1.26/c1.13 17P:1.39/1.28/c1.11 18B:1.47/1.29/c1.13 19B:1.44/1.26/c1.14 20P:1.46/1.32/c1.12 21B:1.45/1.28/c1.14 22B:1.37/1.25/c1.13 23P:1.39/1.31/c1.10 24B:1.78/1.51/c1.15 25B:1.52/1.17/c1.22 26I:1.49/0.97/c1.18 27B:1.57/1.13/c1.24 28B:1.64/1.15/c1.18 29P:1.67/1.14/c1.17 30B:1.64/1.11/c1.17 31B:1.63/1.17/c1.14 32P:1.60/1.08/c1.12 33B:1.57/1.10/c1.15 34B:1.56/1.23/c1.13 35P:1.55/1.16/c1.13 36B:1.58/1.22/c1.14 37B:1.53/1.33/c1.12 38P:1.51/1.32/c1.11 39P:1.52/1.33/c1.13
```

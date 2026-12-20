# Open Gate HEVC 10-bit: horizontal stripes every 64 rows

Date: 2026-12-20. Branch `feat/6k-experiment` (commit `78be240` adds the A/B switch).

Labels: **[CONFIRMED]** measured on the clips below; **[INFERRED]** reasoning, not yet tested; **[UNKNOWN]** open.

## 1. Symptom

Thin horizontal lines across the whole frame in 4K Open Gate (3840 × 2560) 10-bit HEVC clips. They are most visible in dark, flat areas (for example the cup in MVI_7713).

## 2. Clips measured (card, DCIM/100CANON)

| Clip | Mode | Codec | Size | Rate | Camera motion |
|---|---|---|---|---|---|
| MVI_7713 | Open Gate 25p 10-bit | HEVC Rext 4:2:2 | 3840 × 2560 | 211 Mbps | still for frames 0–8, then panning |
| MVI_7707 | Open Gate 25p 10-bit | HEVC Rext 4:2:2 | 3840 × 2560 | 198 Mbps | same pattern |
| MVI_7702 | Open Gate 50p 10-bit | HEVC Rext 4:2:2 | 3840 × 2560 | 324 Mbps | almost still |
| MVI_7734 | Open Gate 8-bit | H.264 | 3840 × 2560 | — | moderate motion |
| MVI_7703 | Canon stock 4K | HEVC Rext 4:2:2 | 3840 × 2160 | — | — |

Tool: `scripts/og_stripe_measure.py CLIP W H N`. Its numbers:
- **r64**: the row-to-row step at rows that are multiples of 64, divided by the median row step.
- **r32**: the same at rows that are 32 mod 64.
- **c64**: the same for columns that are multiples of 64.

A clean picture gives about 1.0–1.3 for all three.

## 3. Results

### 3.1 Shape of the artifact [CONFIRMED]

- Seams are **horizontal only**, every **64 rows** (the HEVC CTU height). A weaker seam sits at **32 rows**.
- Column seams stay at about 1.0. So this is not ordinary square 64 × 64 CTU blocking.
- A 2× zoom of a panning frame (7713 frame 17) shows heavy quantisation with blocks that are wide horizontally.

### 3.2 Only HEVC Open Gate is affected [CONFIRMED]

| Clip | r64, typical frame |
|---|---|
| 7703 Canon stock HEVC 4K | 1.15 (flat across all 40 frames) |
| 7734 Open Gate **H.264** 3840 × 2560 | 1.2 (flat, with motion) |
| 7713 Open Gate HEVC 25p | 3–5 once the camera moves |
| 7707 Open Gate HEVC 25p | 2.5–4.5 once the camera moves |
| 7702 Open Gate HEVC 50p, still | about 1.5 |

The H.264 clip uses the same sensor readout, RAW front end, develop (4000 → 2560) and Orca path, and it is clean. So the **image pipeline before the encoder is not the cause**. The fault is in the HEVC encoder path.

### 3.3 It follows motion and spreads to I-frames [CONFIRMED]

MVI_7713, per frame: picture type, r64, and global motion (mean frame difference, 1/4 scale).

| Frames | Motion | r64 |
|---|---|---|
| 0–8 (still) | 0.8–2.7 | 0.96–1.7 (frame 2, the first I-frame: **0.96**) |
| 9–11 (pan starts) | 3.1–3.8 | 2.1–2.4 |
| 12–33 (panning) | 4.1–9.5 | 2.6–5.1 |
| I-frames 14, 26, 36 | — | **4.0, 4.3, 4.6** |

MVI_7707 has the same curve.

Two observations:
- The first I-frame is clean.
- Later I-frames are striped as badly as the P/B frames around them.

So it is not only bad motion prediction inside a P-frame. Something the encoder carries from frame to frame (rate control, QP) degrades after motion starts.

### 3.4 What was ruled out [CONFIRMED]

- **Brightness sawtooth inside each band** (a shading gain or scaler phase reset): the average profile across the 64 rows of a band is under ±2 codes (10-bit) and has no consistent shape.
- **Different detail level per band** (per-CTU-row QP steps): the horizontal high-frequency energy per band is smooth and the same in frame 2 and frame 14.
- **Horizontal tearing at the seams**: the horizontal shift across a seam is about 1 px, against about 0.4–0.9 px in the middle of a band. Weak and not systematic.

## 4. Cause hypothesis [INFERRED]

**Main suspect: the CVrmCalc HeightCMEReduct patch** (`og_memory.c`, `og_r8_enc_cvrm_cells`, `0xE05E77F8`):
- `Codec::CVrmCalc.c`, plane 6: stock `cmp.w r6,#2160` sends heights above 2160 to the 8K branch (`h >> 3`).
- ogate raises the threshold to 2880, so 2560 takes the 4K branch (`h >> 2`).
- That plane is the reduced image used by HEVC coarse motion estimation (GvCme). Orca writes it as `OutCVrm2`.

At the same time the encoder runs on the **8K CodecMgr ring slot** (patch S8). If the GvCme hardware works in its 8K mode (1/8 vertical) while the descriptor says 1/4, or the other way round, then the coarse **vertical** motion vectors are wrong. That would explain:
- why there are only horizontal seams;
- why they appear only with motion;
- why rate control raises QP and the damage stays in later I-frames;
- why H.264 is clean (it does not use this block).

Other suspects, in order:
1. CME / reduced-image pool sizes M2 (`0xE0902C80`, 13 MiB) and M3 (`0xE0902C88`, 6.75 MiB): too small for 2560 rows.
2. HEVC rate-control parameters tied to the 2160-row stock record (level and bitrate rows).

## 5. Test (A/B, one variable)

The build now has **Open Gate → Options → CME reduce (CVrm)** (`ogate.cvrm`, saved in `ogate.cfg`):
- `Stock h/8`: the CVrmCalc patch is not applied.
- `Patched h/4`: as before (default).

Steps:
1. Set `Stock h/8`. Enable Open Gate (24–30p), HEVC 10-bit 25p. Record 10 s while panning.
2. Revert. Set `Patched h/4`. Record the same scene and pan.
3. Run `scripts/og_stripe_measure.py` on both clips and compare r64 in the panning frames.

How to read the result:
- `h/8` clean (r64 ≈ 1.2) and `h/4` striped: the CVrmCalc patch is the cause. Make `h/8` the default.
- Both striped: next test M2/M3 sizes.
- `h/8` fails to record (alloc error or hang): the M3 size was sized for `h/4`. Check OGATE.LOG.

## 6. Status

- [CONFIRMED] Symptom shape, HEVC-only, motion dependence.
- [INFERRED] Cause = CVrmCalc CME patch.
- [UNKNOWN] A/B result. The module with the switch is at `~/Documents/qemu-r8/tmp/ogate_cvrm/ogate.mo` (diag build) and must be copied to `ML/modules/` on the card.

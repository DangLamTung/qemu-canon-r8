# R8: CRM size vs CRX 12-bit, card headroom, PhotonsToPhotos

Date: 2026-12-23. [V] published data / local file, [H] estimate, [U] unknown.

## 1. PhotonsToPhotos (PDR)

| Camera | Max PDR (EV) | Low-light ISO | Low-light EV |
|---|---:|---:|---:|
| Canon R8 | 11.58 | 5542 | 10.79 |
| Sony A7 IV | 11.71 | 5365 | 10.75 |

- A7 IV leads PDR by 0.13 EV; R8 leads low-light ISO by ~3.3%.
- PDR is not DxOMark's "Landscape DR" (14.7 EV): different SNR target and image normalization. PDR is "usable DR" from the RAW file, so baked NR affects it (PhotonsToPhotos marks NR points).
- R8 PDR is close to A7 IV; if we bypass Canon NR (CRX/MLV), detail may improve but noise/PDR at high ISO may look worse. Needs paired measurement.

## 2. CRM vs CRX 12-bit bitrate

Reference: Canon C70, Cinema RAW Light ST, 4K DCI 25p, 12-bit: **414 Mb/s = 51.8 MB/s** (CineD database).

R8 CRM crop is 3760x2116 = 7.955 MP vs 4096x2160 = 8.847 MP: ratio 0.899.
Assumed same bits/pixel: **~372 Mb/s = 46.5 MB/s = ~2.8 GB/min** [H].

CRX 12-bit measured:
- 5.08 bpp at 1080p 12-bit; 5.45 bpp at 3520 12-bit.
- At 3760x2116 25p: 5.45 bpp -> **~1.08 Gb/s = 135 MB/s = ~8.1 GB/min**.
- CRM is **~2.6-2.9x smaller** than CRX 12-bit.

CRM is compressed RAW Light (lossy compression; 12-bit); CRX 12-bit in our pipeline is lossless 12-bit. Smaller CRM is not free: lower bitrate and lossy compression.

## 3. Card headroom

| Mode | Data rate | Current card (49.5 MB/s) | UHS-II (~90 MB/s) | UHS-II (~100 MB/s) |
|---|---:|---|---|---|
| CRM 4K crop 12-bit (est.) | ~46.5 MB/s | ~94% -> borderline / maybe | ~52% -> fits | ~47% -> fits |
| CRX 12-bit 3760 | ~126-135 MB/s | ~2.6x over -> no | ~1.4-1.5x over -> no | ~1.3-1.4x over -> no |
| CRX 10-bit 4K 3760 (est.) | ~72 MB/s | over -> no | ~80% -> fits | ~72% -> fits |
| CRX 10-bit 6K | ~108-138 MB/s | over -> no | ~1.2-1.5x over -> no | ~1.1-1.4x over -> no |

- Current card: CRM is **near the limit**; only a real CRM recording can decide if it sustains.
- UHS-II: CRM comfortably fits; CRX 12-bit still does not; CRX 10-bit 4K may fit; 6K 10-bit does not.
- Current card 58 GB, free ~9.4-15 GB: CRM ~5.4 min per 15 GB; CRX 12-bit ~2 min per 15 GB.

## 4. Canon NR ROM progress

- Diva NR modules found: `ColorStillNrParam.c`, `ColorLvNrParam.c`, `ColorCommonNrParam.c`, `ColorMultiShot_NR.c`, `ColorNrWrap.c`.
- `ColorStillNrParam` code around `0xE0B28502` reads ISO/parameter tables and packs bitfields; no per-pixel image loop. It is parameter generation, not the filter [V, static].
- Actual per-pixel NLM filter is likely in ISP/Pprch hardware [H]. Exact R8 tables/h/weights remain [U].
- Patent US 9,432,596 B2 describes Canon RAW NLM: same-color Bayer pixels, 3x3 target, 5x5 reference, weights from patch similarity, h controls strength. US 2024/0354900 A1: NR parameter from ISO and OB noise variance.

## 5. Input-referred read noise (PhotonsToPhotos RN_e)

Chart values are log2(e-); lower is better. Markers: triangle-down = noise reduction; triangle-up = scaling; diamond = both; open symbol = outside normal analog range.

| ISO | Canon R8 | Sony A7 IV | Nikon Z6 II |
|---:|---:|---:|---:|
| 50 | 6.11 e- | 4.63 e- | 8.46 e- |
| 100 | 6.06 | 4.59 | 8.51 |
| 200 | 4.41 | 4.11 | 5.54 |
| 400 | 1.84 | 1.35 | 4.99 |
| 800 | 1.53 | 1.32 | 1.67 |
| 1600 | 1.42 | 1.32 | 1.30 |
| 3200 | 1.32 | 1.25 | 1.23 |
| 6400 | 1.11 | 1.22 | 1.13 |
| 12800 | 1.11 | 1.13 | 1.06 |
| 25600 | 1.12 | 1.11 | 0.89 |
| 51200 | 1.09 | 1.05 | 0.88 |
| 102400 | 1.11 | 0.77 | 0.88 |
| 204800 | 0.81 | 0.71 | 0.83 |

- R8 has triangle-down (NR) marks at ISO 50-400 (open at 50 and 204800); A7 IV has open diamonds (scaling+NR) at ISO 102400+; Z6 II has triangle-up (scaling) at ISO 102400+.
- R8 base read noise is higher than A7 IV, lower than Z6 II; at ISO 6400+ R8 is close to or slightly better than A7 IV. The NR marks complicate interpretation.
- Source: https://www.photonstophotos.net/Charts/RN_e.htm

## 6. Is CRM useful?

- CRM 12-bit is **~2.6-2.9x smaller than CRX 12-bit** and **~1.5x smaller than CRX 10-bit 4K**; 12-bit vs 10-bit.
- On current card (~49.5 MB/s) CRM is borderline (~94%); on UHS-II (~90-100 MB/s) CRM fits comfortably. CRX 12-bit does not fit either.
- But CRM is **lossy compressed RAW Light** (not lossless like our CRX 12-bit), not implemented yet, and needs P1-P4/recorder work.
- Verdict: **useful only if** you want long 4K RAW recording on UHS-II; **not needed** for 6K marketing/CRX; **don't spend more time now** unless long RAW is a goal.

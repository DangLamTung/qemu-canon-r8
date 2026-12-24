# R8: Canon RAW noise reduction, CR3 vs Sony/Nikon, and codec comparison

Date: 2026-12-23. Tags: [V] verified in local files / published data; [H] inferred; [U] unknown.

## 1. Canon RAW noise reduction

- Canon's recent bodies apply **baked-in noise reduction to RAW** (not only JPEG). PhotonsToPhotos notes it for R5 Mark II (`DPReview` thread); R6 II/R3 are described the same way. R8 shares the R6 II sensor/processor generation, so the same is likely [H] for R8.
- Canon's **High ISO speed NR** menu item is user-facing and mostly affects JPEG; the RAW NR is **not controllable** in the menu [H].
- There is no public reverse-engineered Canon RAW NR algorithm. LibRaw/RawSpeed/darktable/exiftool decode CR3/CRX but do not remove Canon NR [V for those projects' scope].
- Local R8 ROM: NR-related wrappers/symbols exist (`ColorNrWrap.c`, `ApcNrDebug`, `ApcNrMvRawDebug`, `ApcNrSv`, `col_CyclicNrDebugMode`, `PNRM`, `NRMLYOFF`, `lv_mvcfil_noise`), and the menu is on tab 4 (Lens aberration correction / High ISO speed NR) [V]. The pixel algorithm and its tables are **not decoded** [U].
- Our ML RAW tap is **upstream of Canon's still/video processing**; CRX/MLV frames carry **no picture style, no creative filter, no noise reduction** [V, `R8_150_VERSION_NOTES.md`]. This is the main reason MLV/CRX looks noisier but keeps more texture than Canon's own CR3/H.265.

### How to decode it, if we choose to

1. Tripod, same scene/exposure/ISO/WB, capture **CR3 still + CRX 14-bit / MLV 14-bit** back-to-back.
2. Compare pre-NR (CRX/MLV) and post-NR (CR3) at pixel level: noise spectrum, texture/stars/fabric, shadow lift.
3. Trace `ColorNrWrap` / `ApcNr` / menu property in ROM to find the stage and tables.
4. Result would be an **empirical model** (e.g. spatial filter + threshold), not necessarily Canon's exact code; full exact algorithm may stay [U].

### Canon's published RAW NR algorithm (patent)

US 9,432,596 B2 (Canon, priority 2012, granted 2016) describes **RAW-domain Non-Local Means (NLM)**:

- Only pixels of the **same CFA colour** are compared (R/G/B separately), so it works before demosaic.
- Target area: **3x3**; reference area: **5x5 same-colour pixels** (25 for R/B; green is larger or trimmed to match).
- Similarity `C_j` = squared/absolute difference between target patch and each reference patch.
- Weight `w_j` decreases as `C_j` increases; a parameter `h` controls the strength:
  - larger `h` -> stronger noise reduction, **but blurs edges**;
  - output = weighted average of reference pixels.
- US 2024/0354900 A1 additionally shows Canon choosing the NR/development parameter from **ISO and OB noise variance** after RAW combine.

So the algorithm family is **not a simple blur**: it is **edge-aware, patch-based NLM on Bayer RAW**, which explains the "waxy / texture-smearing / star-eating-like" complaints at strong settings.

### What the R8 ROM contains

- Diva library strings: `Diva/K481_K487/NrParam/ColorStillNrParam.c`, `ColorLvNrParam.c`, `ColorCommonNrParam.c`, `ColorMultiShot_NR.c`, and `ColorNrWrap.c` [V, string search].
- `ApcNr*` debug symbols, `NRMLYOFF`, menu High ISO speed NR [V].
- These are **parameter/setup modules**, not a readable per-pixel filter in ARM code; the actual filter is likely **ISP/Pprch hardware** [H]. Exact R8 coefficients and tables remain [U].
- **Not decoded:** the exact filter used by R8, its patch size, weight function, thresholds, and table values.

## 2. CR3 vs Sony/Nikon RAW

| Camera | DxOMark | DR (DxO) | Low-light ISO | Notes |
|---|---:|---:|---:|---|
| Canon R8 | 93 | 14.7 EV | 3295 | 24 MP; baked NR likely; R8/R6 II cleaner at very high ISO |
| Sony A7 IV | 97 | 14.7 EV | 3379 | 33 MP; more detail; A7 IV slightly better color (25.4 vs 24.5) |
| Nikon Z6 II | 94 | ~14.4 EV | 3303 | 24 MP BSI; comparable sensor; DxO says close to R8 |

- PDR (PhotonsToPhotos): R8 11.58 EV vs A7 IV 11.71 EV [V].
- DPReview studio scene: R8/R6 II results are competitive; A7 IV shows more detail; at fixed print size noise is close; at ISO 6400 R8/R6 II looks cleaner [H from published comparisons].
- **Canon RAW NR is heavy** according to user reports and PhotonsToPhotos; it can soften low-contrast texture and stars. Sony also applies NR on RAW in some cases (notably long-exposure "star eater"), so neither is a pure untouched readout; but A7 IV trades that for more pixel detail [H].
- **CR3 vs Sony ARW conclusion:** R8 is close in DR/noise, slightly behind in color/resolution; the bigger difference for detail is Canon's baked NR, not sensor dynamic range.

## 3. Video codecs

| Camera | Internal 4K | 4K50/60 | Log | Codec/bitrate |
|---|---|---|---|---|
| Canon R8 | 4K25 10-bit 4:2:2 | **4K50/60 10-bit 4:2:2** (6K oversampling, full frame), C-Log3/HDR PQ | C-Log3 | H.265/H.264 MP4, IPB/IPB Light; 4K25 C-Log3 ~170 Mbps; 4K50/60 C-Log3 ~340 Mbps |
| Sony A7 IV | 4K25 10-bit 4:2:2, full frame (7K oversampling) | 4K50/60 10-bit 4:2:2 but **Super35 crop** | S-Log3 | XAVC HS (H.265), XAVC S (H.264), **XAVC S-I All-I** up to 600 Mbps |
| Nikon Z6 II | **8-bit 4:2:0 internal**; 10-bit 4:2:2 N-Log only via HDMI | 4K50/60 8-bit 4:2:0, DX crop | N-Log (HDMI for 10-bit) | H.264 internal; ProRes RAW/N-Log externally |

- **Canon R8 video codec is strong**: full-frame 4K60 10-bit 4:2:2 C-Log3 at 340 Mbps is better than Z6 II internal and more convenient than A7 IV's cropped 4K60.
- **Sony's advantages**: XAVC S-I All-I (editing/quality), more detail from 33 MP, 7K oversampling for 4K25; **Canon's limitation**: IPB long-GOP only, no All-I.
- **Nikon Z6 II**: internal 8-bit 4:2:0; 10-bit requires external HDMI recorder; clearly weaker than R8 and A7 IV internally. (Z6 III is a newer generation.)
- Codec quality is not the same as sensor quality: Canon C-Log3 10-bit is well regarded for grading; measured DR on R3 CLog3 H.265 was ~11.2 stops at SNR=2 (CineD), far below the 14.7 EV DxO stills number.

## 4. Do MLV and CRX beat Canon's own codec?

- **CRX is Canon's own CRX encoder**; it is not a better codec than Canon's. The differences are **how we configure it** and **where we tap**:
  - **MLV uncompressed 14-bit**: best image quality (no compression, no NR), but huge and no audio/metadata; not a codec.
  - **CRX 14-bit**: Canon lossless RAW, same class as CR3; avoids Canon's baked NR; up to 6K short bursts; no audio/metadata.
  - **CRX 12/10-bit**: smaller/faster, but lower bit depth than CR3/CRM; 10-bit linear has less shadow precision than 10-bit C-Log3; good for 6K burst, not a universal upgrade.
  - **Canon H.265 10-bit CLog3**: lossy but efficient; long recording, audio, metadata, standard workflow.
  - **Canon CRM (12-bit compressed RAW)**: would be the best middle ground (RAW, 12-bit, smaller than MLV), but it is not working.
- **Verdict**:
  - **Codec compression**: MLV uncompressed > CRX 14-bit (lossless) > CRM 12-bit > CRX 10/12 (bit-depth limited) > Canon H.265 (lossy) in raw-quality terms; **but** usability is the reverse for anything long.
  - **Canon original video is not beaten as a deliverable**: H.265 has audio, long duration, metadata, editability.
  - **CRX/MLV beat Canon original on**: no baked NR, 6K/Open Gate, raw grading, lossless compression (14-bit).
  - **Canon original beats CRX/MLV on**: audio, long recording, metadata (ISO/WB), standard workflow, full 10-bit log efficiency.
- **Practical recommendation**: keep MLV 14-bit for quality/archival, CRX 10-bit for 6K marketing bursts, Canon H.265 for anything long or with sound; CRM only if it starts producing files.

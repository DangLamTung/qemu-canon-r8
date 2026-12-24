# Uncompressed RAW, CRX lossless and CRM on the EOS R8

Firmware 1.5.0, `mlv_lite` branch `claude/r8-craw-lossy`, 2026-12-24. Updated the same day after the first CRM clips came off the camera (section 3b) and the MLV App fork opened them (section 7).
[V] verified in the ROM, the code or a real clip. [I] inferred. [U] unknown.

## 1. In short

| | Uncompressed 14-bit | CRX lossless 14 / 12 / 10-bit | CRM 12-bit |
|---|---|---|---|
| Menu (Data format) | `14-bit` | `14/12/10-bit CRX lossless` | `12-bit CRM (lossy)` |
| Compression | none | prediction + short codes | wavelet, rounding, then short codes |
| Canon encoder mode | not used | 0 | 13 |
| Decoded data | original | same numbers as went in [V] | close to the original, not the same |
| File | `.MLV` | `.MLV` | `.CRM` |
| Size at 25p | 1080p: 90.7 MB/s, fixed | 1080p 14-bit: 32 to 46 MB/s in our clips [V] | 31 to 32 MB/s in the two clips on the card, at the size the file declares (3840 wide) [V] |
| Bitrate setting | none | none, it can't have one | none in mode 13, see section 4 |
| Opens in | any MLV software | [MLV App fork](https://github.com/DangLamTung/MLV-App) | the same fork opens R8 `.CRM` (see section 7); Premiere and others [U] |
| State on the R8 | records | records and decodes | **records on the camera** (first clips 2026-12-24); a 118 s clip exists, quality not yet judged [I] |

Container and compression are two different things. CRX is the compression; `.MLV`, `.CRM` and `.CR3` are boxes around it.
Our `.CRM` holds CRX frames too, only the lossy kind.

## 2. How each one works

**Uncompressed.** Every pixel takes 14 bits, whatever the scene.

**CRX lossless.** Each pixel is predicted from its neighbours and only the difference is stored:

    pixels   5000   5003   5001   5004      4 x 14 = 56 bits
    stored   5000     +3     -2     +3      about 26 bits

Adding the differences back gives the same four numbers. Nothing is thrown away, as in a ZIP file. Neighbours are usually
alike, so the differences are small. Noise and fine detail make them larger, and the file grows.

**CRM (lossy CRX).** A 3-level wavelet splits the picture into coarse and fine parts, then the values are rounded. The
rounding is what loses data, not the wavelet: an integer 5/3 wavelet can be reversed exactly.

**Proof that mode 0 is lossless [V].** All 15 CRX clips on the card say in their stream headers: 0 wavelet levels, 0 rounded
bits in all four colour planes. They cover 14, 12 and 10 bits. Not done: a byte comparison with an uncompressed frame
of the same moment.

**12 and 10 bits.** The sensor DMA drops the 2 or 4 lowest bits before CRX sees the data. CRX keeps all of the rest.

## 3. Measured sizes [V]

Average of the first 400 frames or fewer of each clip on the card. "Ratio" compares with uncompressed data of the same bit
depth. The scenes differ, so the rows can't be ranked against each other.

| Clip | Size, bits | MB/frame | Ratio | MB/s at 25p | Uncompressed MB/s |
|---|---|---|---|---|---|
| M14-1241 | 1920x1080, 14 | 1.29 | 36% | 32 | 91 |
| M13-2346 | 1920x1080, 14 | 1.46 | 40% | 37 | 91 |
| M14-1322 | 1920x1080, 14 | 1.69 | 47% | 42 | 91 |
| M23-1128 | 1920x1080, 14 | 1.85 | 51% | 46 | 91 |
| M16-0006 | 2560x1440, 14 | 3.16 | 49% | 79 | 161 |
| M23-1133 | 1920x1080, 12 | 1.32 | 42% | 33 | 78 |
| M23-1135 | 2560x1440, 12 | 2.34 | 42% | 59 | 138 |
| M23-1443 | 2560x1440, 12 | 2.73 | 49% | 68 | 138 |
| M23-1136 | 3520x1980, 12 | 4.72 | 45% | 118 | 261 |
| M23-1134 | 1920x1080, 10 | 0.75 | 29% | 19 | 65 |
| M23-1409 | 6016x2516, 10 | 4.21 | 22% | 105 | 473 |

The camera writes 48 to 50 MB/s to the current card. Below that a clip can run on; above it, recording stops when memory is
full. So 1080p CRX fits at every bit depth in these scenes, and 1440p and up does not.

CRM estimate [I], now wrong: the R6 port reports about 65 MB/s at 4352x2448 25p, which is 2 bits per pixel. The same figure
would give 13 MB/s at 1080p and 51 MB/s at 3840x2160. The real clips below are lower at 4K (see 3b).

## 3b. Measured CRM sizes [V]

Read from the `.CRM` index (`stsz`, `mdhd`) of two clips on the card, recorded 2026-12-24. Sizes and timing are read from the
file; the picture size is only what the file header declares, not what a decoder returned [I].

| Clip | Declared size | Frames | Length | MB/frame | MB/s | File |
|---|---|---|---|---|---|---|
| M24-1218 | 3840x2560 | 31 | 1.24 s | 1.24 | 31 | 56 MB |
| M24-1338 | 3840x2160 | 2944 | 117.8 s | 1.30 | 32 | 3.94 GB |

- Both are 25 fps and about 1.25 bits per declared pixel at 3840x2160: well under the 2 bits of the R6 port. [V for the
  numbers, I for what the scene did to them]
- 32 MB/s is below the 48 to 50 MB/s the card takes, and the 118 s clip ran to its end, so the card was not the limit here.
- Not shown by these numbers: how much the lossy step changed the picture. That needs a frame compared with an uncompressed
  frame of the same moment, which has not been done [U].
- M24-1216 and M24-1341 sit at the 4 GiB file limit (4294967295 bytes on the card listing); whether they play to the end
  was not checked [U].

## 4. Can the CRM bitrate be set?

Yes in Canon's own CRM recorder, no in the mode we use now.

| | Mode 13 (our CRM, R6 way) | Mode 0x10 to 0x16 (Canon's movie recorder) |
|---|---|---|
| ROM setup code | `E088280C` | `E0882946` |
| Reads a bitrate | no [V] | yes, passed to `E0881D5E` [V] |
| File size | follows the scene [I] | held near the set rate [I] |
| Runs on the R8 | not tried yet | never got a frame through |

- `E0881D5E` has one caller in the ROM, the movie setup [V]. The setup used by modes 0 to 13 never calls it and never reads
  the bitrate fields of the job.
- The movie recorder accepts only 56 fixed rates; any other value asserts (`AlgsMgrExec.c`, line 0x47D) [V].
- Canon's rates at 25p are 900 and 2000 Mbps, that is 112 and 250 MB/s [V]. Both are far above what the card takes. The
  useful ones are 210, 250, 287 and 344 Mbps, or 26 to 43 MB/s.
- Whether mode 13 has a hidden quality level that could be changed is [U].
- Until then the size of a CRM clip is controlled by resolution and frame rate. The two clips in 3b came out at 1.24 and 1.30
  MB/frame, so the size does not swing much between those two scenes [I, two clips only].
- Lossless can't have a bitrate: the size is whatever the scene needs.

## 5. Which one to use

- **Normal shooting now:** CRX lossless 12-bit or 14-bit at 1080p.
- **Long clips above 1080p:** CRM. It now records on the camera (118 s at 32 MB/s); judge the picture before relying on it.
- **Uncompressed:** short reference clips, or software that can't read CRX.

## 6. 4K without the crop

Today a RAW size smaller than 6016 is cut out of the 1:1 readout, so 3840x2160 has a 1.57x crop. Another sensor readout
does not help: the R8 has only 1:1, 3x3 and 3x6 for RAW, no 2x2.

The camera does have a hardware RAW scaler (`Engine::RawPro.c`, blocks `RashBl` and `RashRebayer`), and stock 4K uses it [V]:

| Table entry | Stock use | Input | Output (still Bayer) | Crop |
|---|---|---|---|---|
| `E2243C8C` | 4K, full width | 6024x3384 | 4016x2256, ratio 2:3 | none |
| `E2243F98` | none found on the R8, probably HDMI RAW of the R6 Mark II [I] | 6024x3388 | 3856x2168, ratio 16:25 | none |

- The tap `mlv_lite` uses lies before this scaler, so it never sees the small picture.
- The second output of RawPro is selected by one value (cfg +0x1C, `E0C08A14`): 1 or 3 = before the scaler, 2 = after it,
  4 = off [V]. Stock 4K has 4. Value 3 wrote real 12-bit frames to memory on this camera in the CRM test "bisect 6" [V].
- So value 2 with our own buffer should give a full-width 4016x2256 Bayer frame [I]. No Canon table entry uses value 2 for
  this output, so it is untested [U].
- CRM at 4016x2256 needs about 53 MB/s at 24p and 55 MB/s at 25p [I]. The current card writes 48 to 50.

Details, limits, patches and risks: `RAW_4K_FULL_WIDTH.md`.

Steps: first CRM clip at 1080p; then one frame with value 2 written to memory and saved, checked on a computer; then
recording.

## 7. Opening `.CRM` on a Mac: the MLV App fork

My fork of MLV App, [github.com/DangLamTung/MLV-App](https://github.com/DangLamTung/MLV-App), reads the CRX clips from the R8
(branch `claude/crx-r8`). Two more patches open the `.CRM` files; they are kept in this repo, not yet pushed to the fork:

- `analysis/mlvapp_crm/0001-r8-colour.patch`: R8 colour matrices, the white balance recorded in the clip, clip date.
- `analysis/mlvapp_crm/0002-open-crm.patch`: opens `.CRM` files recorded by Magic Lantern on the R8.

Apply with `git am` on top of `a145c6bd` (the fork's CRX commit). Built on macOS 26 with Qt 5.15 and Homebrew llvm, no
errors; the warnings are in `video_mlv.c` and `crx_decoder.cpp`, none in `crm_file.c`.

Test on 2026-12-24: the built app opened M24-1218.CRM and then M24-1338.CRM, kept running, and left no crash report [V].
Whether the picture on screen is right was not checked in this test [U].

## Sources

- Code and ROM addresses: `docs/RAW_CRAW_CRX.md`, sections 3 and 4, same branch.
- Bitrates of Canon's recorder: `CRM_FINISH_PLAN.md`, B4 and P3.
- R6 port: github.com/simoneluconi/magiclantern-eosr, `modules/crmraw`.

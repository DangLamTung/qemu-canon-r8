# 4K RAW / CRM with the full field of view on the R8

2026-12-24, firmware 1.5.0. Read from the ROM; nothing here has run on the camera unless the line says so.
[V] = verified in ROM or on the camera, [I] = inferred, [U] = unknown.

## 1. Answer

- Another sensor readout does not help. For RAW the R8 has only 1:1, 3x3 and 3x6 [V].
- The camera shrinks the RAW picture in hardware during stock 4K: 6024x3384 to 4016x2256, still Bayer, full width [V].
- That small picture never reaches memory in stock 4K, because the RAW block's second output is off [V].
- Canon's driver contains complete code for sending the *shrunk* picture to that second output [V]. No table entry on the R8
  uses it, so whether the hardware does it correctly is [U]. One captured frame answers that.
- If it works: 4016x2256 at about 1.0x crop, instead of 3840x2160 at 1.57x.
- The limit is then the card. Only CRM fits, and at 24/25p only up to about 4016x2008 (section 5).

## 2. The path

```
sensor 6192x3496 (1:1) --+--> tap used by mlv_lite today, DMA channel 8 (0xD2430200)
                         |
                         +--> RawPro: crop 6024x3388 --+--> first output, DMA channel 1 --> Canon's 4K development
                                                       |
                                                       +--> RashHwh > RashBl > RashRebayer --> 4016x2256 Bayer
                                                                (shrink)      (Bayer again)       |
                                                                                                  +--> RawShrink (2008x1128, 1004x564)
                                                                                                  +--> second output, DMA channel 3: OFF
```

- The shrinking block is `RashBl.c` (E0C5D700). `RashRebayer.c` (E0C5F854) follows it and makes the result Bayer again [V].
- The first output (picture before the shrink, 6024 wide) is what Canon develops into 4K video. The shrunk picture feeds
  only the small-image path [V for the wiring, I for "only"].
- Consequence: taking the shrunk picture on the second output leaves the picture Canon develops alone [I].

## 3. Evidence for the second output

Config block at RAM 0x181550, copied by E0C076B0 when LiveView starts:

| Field | Meaning | Values |
|---|---|---|
| +0x18 | source of the first output | 1 before shrink, 2 after, 3 off |
| +0x1C | source of the second output | 1 or 3 before shrink, **2 after**, 4 off |

Value 2 in +0x1C is handled in every RawPro function that tests this field [V]:

| Function | What it does for value 2 |
|---|---|
| E0C0772A | opens the DMA channel, same branch as 1 and 3 |
| E0C08A14 | uses the size and Bayer phase *after* the shrink (E0C08B9C) |
| E0C09246 | selects source 0xD, the same source the first output uses for "after shrink" |
| E0BE2F02 | marks the second output as in use, same branch as 1 and 3 |
| E0C08BCC, E0C08CEA | enables the channel and loads its address for each frame |
| E0C07B58, E0C07CCC, E0C07E72 | start and stop, same branch as 1 |

Canon's own table (E22434E0, record = word 3 of each 40-byte entry):

| Entry | First output | Second output | Size after shrink | Reached on R8? |
|---|---|---|---|---|
| 0 | 6024x3388, not shrunk | off | 4016x2256 (2:3) | yes, stock full-width 4K |
| 4 | 6024x3388, not shrunk | on, not shrunk | 4016x2256 | by a factory mode only |
| 3 | **shrunk** 3856x2168 (16:25) | on, not shrunk | 3856x2168 | no path found |
| 5 | 3760x2116, not shrunk | on, not shrunk | - | no path found |
| 6 | **shrunk** 1928x1084 | on, not shrunk | 1928x1084 | no path found |

Entries 3 to 6 match HDMI RAW output: 6K full width and 3.7K crop, with a "shrink" option whose name is in the ROM
(`IsHdmiRawShrink`) [I]. Canon lists HDMI RAW for the R6 Mark II and says the R8 does not have it (source below). So the
code is most likely shared with that body. In entries 3 and 6 the shrunk picture is the main picture, so Canon does send
it to memory, but through the first output.

On the camera [V]: in the CRM test "bisect 6" (2026-12-20) the second output wrote six real 12-bit frames, 3760x2116,
through channel 3. That was the picture before the shrink. The channel, the per-frame address and the 12-bit packing work.

## 4. Limits

| Item | Finding |
|---|---|
| Width out of the shrink | 28 to 6116, multiple of 4 (check E0C5D83C). 4016 is fine [V] |
| Ratio | set by the record; 2:3 is Canon's own setting for this mode, so filter weights exist [V] |
| Bit depth | 12-bit is a constant in the movie path (E0C1AF54). 10-bit has a code path; 14-bit is refused (assert at E0BE35CC) [V] |
| Line length | 4016 x 12 / 8 = 6024 bytes, a multiple of 8 like the 5640 that worked [V] |
| Bayer order | record 0 gives phase 0 after the shrink, the same code as before the crop [V]. Same colour order as today's RAW [I] |
| Tone | the second output passes `RashYgamma`. The setup call (E0BE3930) turns its curve off, and only the RAW-job flag turns it on per frame [V]. So the data should be linear [I] |
| Memory traffic | 13.6 MB per frame, 340 MB/s more at 25p [V arithmetic]. Whether 4K LiveView keeps up is [U] |
| CRX encoder | 4016 and 2256 are multiples of 16 [V]. Sizes above 1080p are untested on the R8 [U] |

It is real downscaling by a filter, not line skipping, so expect less noise and moire than a crop [I].

## 5. What the card allows

CRM uses 1.95 bits per pixel, measured on R6 files. The R8 figure is [U], and a shrunk picture holds more detail per pixel,
so it may be larger. The current card writes 48 to 50 MB/s in the camera.

| Size | CRM 24p | CRM 25p | Current card |
|---|---|---|---|
| 4016x2256 (16:9) | 53 MB/s | 55 MB/s | too much, stops when the buffer is full |
| 4016x2008 (2:1) | 47 | 49 | borderline |
| 4016x1696 (2.37:1) | 40 | 42 | fits |

CRX lossless 12-bit at 4016x2256 needs roughly 143 to 166 MB/s at 25p (42 to 49 % of raw size): short bursts only.

## 6. Smallest change

Only in stock 4K full width, with Standby: Low res off.

| # | Where | Change | Why |
|---|---|---|---|
| 1 | E2243C90 | 4 to 2 | record 0: second output = after the shrink |
| 2 | E0BE2ED8 | 0xD032 to 0xE032 | use that value without the RAW-job flag |
| 3 | E0840548 | 0xD007 to 0xE007 | skip `BoomerSelector.c:358`, so channel 3 can change source. Used in bisect 6 |
| 4 | E2243CB8 | 0 to 2 | DMA setting (bits 8-9 of register +0xC4) that Canon's RAW entries use for this output |
| 5 | hook on E0CA4044 | return our buffer address | Canon then enables and loads channel 3 for each frame itself |

- Leave E2243CBC at 0. With 1, Canon asks channel 3 for a DMA mode it does not have and asserts (E0847F88) [V].
- The guard at E0C09094 (patched in bisect 6) needs no patch: it asserts only when the second output is off (value 4) [V].
- All five are applied once at boot, never while movie LiveView runs. With no address from the hook Canon switches the
  second output off again for that frame (E0C1B3AA, E0C08BCC) and does not wait for it: the list of outputs to wait for is
  built after that, from the ones that are on (E0C07ADC) [V]. So the patches are idle until a capture is started [I].

Other ways, not recommended:

| Way | Why not |
|---|---|
| First output = shrunk (as entry 3) | Canon would then develop 4K from the small picture; other tables have to match |
| Shrink on the CPU or in post | the camera must first store or read 6024x3388 frames; the card cannot, and the CPU has no measured headroom [U] |

## 7. Risks

| Risk | Sign | What to do |
|---|---|---|
| Source 0xD does not work for the second output | black, repeated or torn frame | stop this route |
| Our address is also copied into Canon's frame information (E0CA161E, +0x110), which is 0 in stock 4K; its readers were not all traced [U] | LiveView stops during the capture | trace the readers |
| The skipped assert hides a real user of channel 3 | LiveView stops, or another picture is corrupted | find that user, or switch channel 3 only while recording |
| Memory traffic too high | LiveView stutters, Err70, late frames | 24p, or 10-bit |
| While capturing, frame completion waits for both outputs (mask 6) | freeze if channel 3 never finishes | take a battery pull into account; results on the LCD |
| Our buffer is late | old frame overwritten | at least three buffers |

## 8. Test plan

Module `rawfull` (branch `claude/r8-raw-fullwidth`, build in `crx/rawfull_build/`) does steps 1 to 3. It loads in QEMU and
all patches are in place there; it has NOT run on the camera. Menu: Movie > RAW full width test. Choose a test, restart for
steps 2 and 3, press Run, leave the menu, wait for DONE, take a photo. RAW video must be off. Log: `ML/LOGS/RAWFULL.LOG`,
frame: `ML/LOGS/RAWFnnnn.BIN`. If LiveView no longer starts, delete `ML/SETTINGS/rawfull.en` on a computer.

1. **Read only.** Stock 4K 25p, no patches. Show the config at 0x181550 and the state of channels 1 and 3.
   Expected: first = 1, second = 4, shrink on, 6024x3388 in, 4016x2256 out.
2. **One frame.** The five changes, 8 frames into 3 buffers (41 MB), the sixth is saved to the card.
   Pass: 4016x2256, right colours, linear black level, same field of view as a Canon 4K clip of the same scene.
3. **Many frames in memory.** 100 frames into the same 3 buffers, count missing ones, check that LiveView stays smooth.
4. **Record.** Add it to `mlv_lite` as a 4K full-width source: CRX lossless burst first, then CRM at 4016x1696 24p.

Step 1 can run before the 1080p CRM test. Step 4 depends on it, because it uses the same encoder mode.

## 9. Sources

- ROM 1.5.0. Table and records: E22434E0, E2243C8C to E2244FD8. Mode selection: E07308C0 and its tables (no row gives modes 13 to 16, the ones for entries 3 to 6).
- Canon, R6 Mark II and R8 compared: https://snapshot.asia.canon/en/article/eos-r6-mark-ii-vs-eos-r8-which-to-choose
- Bisect 6: `CRM_STATUS_AND_PLAN.md`, section 17. Sizes and rates: `RAW_CRX_CRM_COMPARISON.md`.

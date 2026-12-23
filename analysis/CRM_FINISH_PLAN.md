# CRM on EOS R8 1.5.0: plan to finish it

Date: 2026-12-23. ROM: `gang100.bin`, base 0xE0000000. Background and history: `CRM_FINAL_REVIEW_AND_PLAN.md`.
This file replaces section 5 of that document.
Tags: **[V]** read in ROM, in a camera log, or by running Canon's ROM code in an emulator. **[I]** inferred. **[U]** unknown.
Nothing here has been run on the camera, and no CRM build has been made for it yet.

## 1. Where CRM stands

The chain is: sensor -> Bayer slots -> recorder (MVR) -> encoder manager -> CRX encoder -> writer -> card.
Bayer slots are proven on the camera. Every later step has at least one known obstacle:

| # | Obstacle | Proof | Fix |
|---|---|---|---|
| B1 | The frames stop somewhere between the slots and the encoder. No run ever reached the encoder. | [V] no `StartQEncode` and no assert 890 in any log | Unknown. E1 finds it |
| B2 | The encoder asks for work memory 97, which R8 does not have: assert `RscMgrWorkMem.c:890` | [V] ROM + emulator | P1 |
| B3 | **New.** Our recordings use codec 18 with 12-bit data. Canon's code accepts codec 18 only with 14-bit data: assert `CRawEnc.c`, line 0x6CC | [V] ROM + emulator; log `algsmgrPrepareEncode 18`, `StartupEncoder [5][9c4][1]`, `bpp=12` | P2 |
| B4 | **New.** At 25p the encoder is set to 900 Mbps = 112 MB/s (2000 Mbps at the higher quality). The card was measured at 40-43 MB/s | [V] rates in ROM; speed from our tests | P3 |
| B5 | 6 slots last 240 ms at 25p, the file needs about 295 ms to open, so Canon stops the recording ("bayer full") | [V] bisect 6 timing | P4 |

B2, B3 and B4 would have hit one after the other, even with B1 solved. That is why fixing one thing per run was not converging.

### Patches

| ID | Address | Stock | New | Effect |
|---|---|---|---|---|
| P1 | E05E2B08 | `movs r0,#0x61` (0x2061) | `movs r0,#0xE3` (0x20E3) | Encoder memory from id 227: 44.6 MB at IBus 0x3_3B83A000 |
| P2 | E05B0520 | `movs r0,#0x12` (0x2012) | `movs r0,#0x10` (0x2010) | Codec 16. It has no 14-bit rule, and it is the codec Canon's own 12-bit test uses |
| P3 | E05B05AA (25p, 29.97p) | `mov.w r1,#900` | `movw r1,#287` | 287 Mbps = 35.9 MB/s |
| P4 | E05B081C, E05B0C38 | 6 slots of 0x16D4DE0 | 12 slots of 0xB6A6F0 | 480 ms instead of 240 ms, same total memory |

- **P3 values.** The encoder accepts only 56 fixed rates; anything else asserts (`AlgsMgrExec.c`, line 0x47D) [V]. The useful ones:

  | Mbps | MB/s | Compression of 3760x2116 12-bit 25p |
  |---|---|---|
  | 900 (stock) | 112.5 | 2.7:1 |
  | 344 | 43.0 | 6.9:1 |
  | **287** | 35.9 | 8.3:1 |
  | 250 | 31.3 | 9.5:1 |
  | 210 | 26.3 | 11.4:1 |

  Image quality at these rates is [U].
- **P1 limit.** Id 227 overlaps a region used for still photos, so no photo may be taken while it is held.
- **P2 alternative.** Keep codec 18 and capture 14-bit. It also needs descriptor word 12 = 1 [V]. Use it only if codec 16 fails.
- Check: `rom_emulation/emulate_crm_encinit.py` runs Canon's setup code on ROM data. With codec 16, 12-bit, 250, 344 or 900 Mbps every
  parameter check passes, up to the first hardware register write. It does not show that the hardware encodes.

## 2. Experiments

Each one needs your "làm đi" (build) and "cài đi" (install). Every run: battery pull first, Movie 4K Crop 25p, no MP4 and no
photo before it, battery pull after it.

### E0. Encoder alone (first, because it can end the project in 5 minutes)
Question: **can the R8 encoder make a CRM frame at all?** No recorder, no slots, no file writer.
- Build: small module. It captures one 12-bit LiveView RAW frame and calls `ALGSMGR_StartEncode` (E0A2D0EC) with codec 16,
  bit depth 12, rate in word 10, fps 2500 in word 11, P1 on. The calling code already exists in PR #20 (`craw_crx.c`).
- Runs: (a) one frame at 900, (b) one frame at 287, (c) 25 frames at 287.
- Read: finished or not, time per frame, bytes per frame, first 64 bytes of the header. Save the frame to the card.

| Result | Meaning | Next |
|---|---|---|
| Finished, about 1.4 MB at 287, under 40 ms | The hardware does CRM at a rate the card can take | E1 |
| Finished, but size ignores the rate | Rate control is not active this way | Compare 900 and 287, then E1 with 900 only for a few frames |
| Finished, over 40 ms per frame | Too slow for 25p | Smaller frame height |
| Assert | The file and line name the check | Fix that check, one retry with codec 18 + 14-bit |
| No completion (150 ms assert, `AlgsMgrExec.c` 0x8C6) in both codecs | Not possible with this firmware | **Stop CRM.** Keep CRX |

Canon has a hidden command for the same purpose, `mrunagsrec` (5472x2886, 12-bit, codec 16). It cannot be used as it is: its
rate is 0, which asserts on line 0x47D [V], and it reads fixed memory instead of a real picture.

### E1. Where the frames stop (measurement only, no patch)
Question: B1. MVR is a state machine and it drops events silently in some states [V] (table E1383718):

| Event | Accepted in states | Otherwise |
|---|---|---|
| 3 first exposure (opens the file) | 1, 2, 4 | |
| 4 encode this slot | 2, 4, 8 | Slot released. State 1 logs `mvrIgnoreWithEncode Input` |
| 10 start the encoder | 4, 5, 8, 10 | **Dropped without any log** |
| 1 stop (what "bayer full" sends) | 1->6, 2->6, 4->5, 8->5 | |

Build: `crm_exp` with counters on events 1, 3, 4, 10 together with the state at that moment, samples at 0.3, 0.5, 1.0 and 1.5 s, and
these lines from the Canon log. Fix the known errors in `crm_exp.c` first: probes SR/SE/CV never installed, MVR manager pointer
is `*(0x82FC)`, and the `al=` counter misses `StartQEncode` and `EncStart`.

| Last thing seen | Cause | Fix for E2 |
|---|---|---|
| No event 4 | LiveView never hands the slot over (`StartRawEncode`, E0A9E706) | Its gates: start frame `[ctrl+0x10]`, started flag `[ctrl+0x18]` |
| `SkipStartEncode` | Frame number is below the first-exposure frame `[inst+0x2368]` | Correct the start frame number |
| Event 4 in state 1 | Slots arrive before first exposure | Send event 3 first |
| Event 4 in state 6 | "Bayer full" stopped the recorder first (B5) | P4 now |
| `ForceStop(CreateCvram)` | Canon believes the card is full (`[inst+0x2748]`) | Card/space check |
| Event 10 dropped | State changed between events 4 and 10 | P4, then the order of events |
| Event 10 runs, no `StartQEncode` | Encoder manager holds the job: `[algs+0x220]` or `[algs+0x2B8]` | Find who set it |
| `StartQEncode`, then assert 890 | B1 is not a real obstacle, we are at B2 | E2 |

### E2. Join both halves
- Build: E1 plus P1, P2, P3 and the fix E1 names.
- Pass: `AlgsEncCompCBR` appears and the file is larger than 0 bytes. A clip of about 6 frames is a pass, because B5 can still stop it.

### E3. Keep recording
- Build: E2 plus P4 (already checked in the emulator, `rom_emulation/emulate_edw_slots.py`).
- Pass: 5 s with no "bayer full", slots return to state 1, frame count = seconds x 25.

### E4. A usable clip
- 5 s, 30 s, then until stop. Clean stop, name ends in `.CRM`, opens in DaVinci Resolve, no dropped frames.
- Compare 287, 250 and 344 Mbps on the same detailed scene and choose one.
- [U] The writer may label the file with the quality of codec 18 while the data is codec 16. If Resolve refuses the file, check this first.

## 3. Order, cost and when to stop

| Session | Content | Camera time |
|---|---|---|
| 1 | E0 and E1 (separate boots, same card) | about 20 min |
| 2 | E2, then E3 if E2 passes | about 20 min |
| 3 | E4 | about 30 min |

**Stop CRM if:** E0 fails with both codecs, or E2 still has no finished frame after two fixes. CRX in `mlv_lite` stays as the
compressed RAW mode.

Already tested separately, so not to be repeated: Bayer capture to the slots (bisect 6).
Not a goal here: 6K, non-crop modes, 50p.

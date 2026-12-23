# CRM on EOS R8 1.5.0: experiments to find the exact point of failure

Date: 2026-12-23. ROM: `gang100.bin`, base 0xE0000000. Replaces experiment E1 of `CRM_FINISH_PLAN.md`; its patches P1-P4 are used here.
Tags: **[V]** read in ROM, in a camera log or in source, or by running Canon's own ROM code in an emulator. **[I]** inferred. **[U]** unknown.
Nothing in this plan has been built or run on the camera yet.

## 1. What the work so far shows

Read for this: `CRM_STATUS_AND_PLAN.md` to 17.18, `CRM_DEEP_TRACE.md` to 2.13, the final review, `crm_exp.c` (6128 lines, with the
uncommitted changes), and all CRM logs on the Mac and on the card.

| Fact | Tag |
|---|---|
| Bisect 6 (Dec 20, 23:28): 6 real 12-bit Bayer frames of 3760x2116 were written to the 6 slots | [V] |
| The recorder opened the file (`mvrStartWriteStreamCBR`) 55 ms **after** the slots were already full (`bayer full`) | [V] |
| At 312 ms all 6 slots were still full and the encoder had received nothing. The file stayed at 0 bytes, with no crash log | [V] |
| That screen photo is the only observation of the consumer side. It was taken 0.3 s into the recording | [V] |
| The last run (Dec 21, 13:45) proves nothing: an MP4 had been recorded first, so the recorder was in MP4 state and no encoder was created | [V] |

### Why the failure point was never found

1. **The logger hid the messages that matter.** Canon's log drops every message below the threshold of its class [V, E086A8D8]. The
   logs kept level 3 and up. The messages for "slot sent", "slot received" and "encode ordered" are level 1 and 2.
   In the two full log dumps that exist (bisect 4, Dec 21), classes 33, 34, 63 and 156 never show a level below 3 [V], and bisect 6 has
   no full dump at all. A missing line was read as "never ran".
2. **The logger threw the values away.** The log keeps the arguments of each message at the end of its 80-byte entry [V, E011FEB4]. `crm_exp`
   prints only the text, so we got `bayer full [%d](%d)` without the numbers.
3. **The 1.5 s dump reads the wrong pointer.** `crm_hang_task` takes the recorder from 0x15ACC; it is at 0x82FC [V, source]. The dump
   still happens, but its condition does not test what it says.
4. **Known later obstacles were left in place.** Even if the frames had arrived, work memory 97 (B2) and codec 18 with 12-bit (B3) would
   have asserted next.

So the claims "`StartRawEncode` never sends" and "the recorder is stuck" are both unproven.

## 2. The new logger

- **Thresholds, no ROM patch.** One byte per class at `[0x4D80] + 0x38 + class*3`. Set classes 33 (recorder, encoder manager), 34 (file writer),
  63 (AlgsMgr, encoder) and 156 (LiveView side) to 1, classes 47 and 149 to 3, the rest to 6. `ogate.c` already does the same on the camera.
- **Raw ring dump.** Copy the whole ring (128 KB) to RAM at 0.6, 1.5 and 3.0 s, or at once on an assert. Write the copies to the card only
  after the last one. Decode on the PC with `rom_emulation/crm_ring_decode.py`; its self-test agrees with Canon's packer on 5 messages. In long
  messages the ROM itself drops the last values.
- **Timeline.** Every 10 ms for 3 s, into RAM: recorder state, its queue length, 6 slot states, encoder job count `[edw+0x2FE30]`, `[algs+0x220]`,
  `[algs+0x2B8]`, card-full flag `[inst+0x2748]`, first frame `[inst+0x2368]`. This covers the drops that write no log.
- The screen stays unchanged until the end, then shows `CRM LOG SAVED`. **Do not pull the battery before that.**

## 3. Checkpoints

The failure is after the last line that appears. All addresses, levels and texts are [V].

| # | Step | Line that proves it (level) | If it fails, this shows instead |
|---|---|---|---|
| C1 | LiveView starts exposure | `First StartExposure ON` (3), `StartExposure Count` (1) | |
| C2 | A slot is handed out | `MVR_GetInputBufferCRM addr` (2) | `MVR_GetInputBufferCRM Bayer 21`, `bayer full` |
| C3 | The filled slot is sent | `send StartRawEncode Count` (1) | `error StartRawEncode` (slot address 0), `cannot StartRawEncode`, `RawEncode Waiting` |
| C4 | The recorder API gets it | `StartEncCRM: addr frame` (2) | |
| C5 | The file is opened | `FirstExposure` (5), `mvrStartWriteStreamCBR` (3) | `FirstExposure Ignore`, `mvrFirstExposure : Card Full` |
| C6 | The recorder accepts the frame | `mvrCreateCvram` (2) | `mvrIgnoreWithEncode` (wrong state), `SkipStartEncode` (frame too early), `ForceStop` |
| C7 | The encoder manager accepts it | `Identify` lines (2), job count goes up | `RAW Identify Input 0 ?`, assert `EncDrvWrapperRaw.c` |
| C8 | Encode is ordered | `mvrEncode` (2) | **No line at all**: the event was dropped by state. The timeline shows the state |
| C9 | AlgsMgr gets the job | `StartEncode` (1) | |
| C10 | AlgsMgr starts it | `StartQEncode` (3) | `Wait BuffFullExceptRecomp`, `Nothing to do`, or silent if `[algs+0x220]` is not 0 |
| C11 | Work memory | `algsmgrAddEncBuffer` (3) | assert `RscMgrWorkMem.c:890` (B2) |
| C12 | Encoder set-up | `algsmgrEncInit`, `EncStart` (1-3) | assert `CRawEnc.c` 0x6CC (B3), `AlgsMgrExec.c` 0x47D (rate) |
| C13 | Encoder finishes | `EndEncode`, `AlgsEncCompCBR` (3) | assert `AlgsMgrExec.c` 0x8C6 (150 ms without an answer) |
| C14 | Data reaches the card | `mvrFrameWrite` (2), `BufferWriteCompleteCBR` (2), file size | 0-byte file |

### What to expect [I]

The recorder opens the file for about 300 ms and handles nothing else meanwhile. The 6 frames and the stop order from "bayer full" would then
wait in its queue, and it should encode the 6 frames afterwards and stop at C11 with assert 890. Bisect 6 left no crash log,
so either something stops between C6 and C10, or the battery came out first. R1 decides this.

## 4. Runs

One build holds all runs. A menu item "CRM test" selects R0 to R5, is saved, and applies at the next start. A second build is needed only if
R1 finds a cause that P1-P4 do not cover.

| Run | Patches on top of bisect 6 | Question | When |
|---|---|---|---|
| **R0** | None, CRM off. Plain MP4 4K Crop 25p, 3 s | Does the logger work? | Always first |
| **R1** | None | Where do the frames stop? | Always |
| **R2** | P1 + P2 + P3 (memory, codec 16, 287 Mbps) | Does the encoder finish a frame in the recorder? | R1 reached C10 or later |
| **R3** | P4 (12 smaller slots) | Is "bayer full" what kills it? | R1 stopped at C6 or C8 with the state changed by the stop order |
| **R4** | P1 + P2 + P3 + P4 | Does it record continuously? | R2 finished a frame, or R3 got past C8 |
| **R5** | P1 only, encoder alone (E0 of `CRM_FINISH_PLAN.md`) | Can the encoder make a 12-bit CRM frame at all? | Always, independent of R1 |

**R0 pass rule:** the log must hold level 1 or 2 lines of class 33 with sensible values (frame numbers that count up by 1). If not, stop: the
logger is wrong and R1 would prove nothing.

### Reading R1

| Last checkpoint | Part at fault | Next step |
|---|---|---|
| C1 | Slot allocation | Values in the `GetInputBufferCRM` line |
| C2 | LiveView side, `StartRawEncode` E0A9E706 | Start frame `[ctrl+0x10]`, started flag `[ctrl+0x18]`, slot address |
| C3, C4 | Recorder queue | Queue grows and state is fixed: the recorder task is blocked. The timeline shows since when |
| C5 with `Card Full` | File or space check | Error code in the log |
| C5 with `mvrIgnoreWithEncode` | Order of events | State 1: exposure event is late. State 6: stopped by "bayer full", go to R3 |
| C5 with `SkipStartEncode` | Frame number | Compare its number with `[inst+0x2368]` |
| C6 | Encoder manager | Slot address against its table |
| C7 | Recorder state changed before the encode order | R3 |
| C8, C9 | AlgsMgr holds the job | Which of `[algs+0x220]`, `[algs+0x2B8]` is set, and since when |
| C10, C11, C12 | Known obstacles B2, B3 | R2 |
| C13 | File writer | Compare with the MP4 lines of R0 |

## 5. On the camera

About 15 minutes for R0, R1 and R5; about 5 more for each further run.

1. Pull the battery for 10 s before **every** run. Movie mode, 4K Crop 25p.
2. No photo and no MP4 before a CRM run. The Dec 21 run was lost to this.
3. Choose the run in the menu, switch off, pull the battery again, switch on.
4. R1-R4: run `Setup`, press REC once, and touch nothing until `CRM LOG SAVED` appears (about 10 s). If it has not appeared after 30 s,
   take a photo of the screen and pull the battery.
5. The logs have the run number in their names, so nothing is overwritten.

## 6. Build list

- `crm_exp.c`: the new logger; menu item for R0-R5; P1-P4 as switches that check the stock word first; fix 0x15ACC to 0x82FC.
- R5 uses the encoder call that already works for CRX (`craw_crx.c`, PR #20).
- Remove from this build: the on-screen numbers during recording and the old 0.5 s and 1.5 s reports. They cost time while recording.
- Before the camera: build, start it in QEMU, and check that every patch address holds its stock word. QEMU does not run the encoder, so this
  shows only that the build loads.

## 7. When to stop

- R5 never finishes a frame, with codec 16 at 12-bit and with codec 18 at 14-bit: the encoder cannot do it. **Stop CRM.**
- R2 has no finished frame after two fixes: **stop CRM.** CRX in `mlv_lite` stays as the compressed RAW mode.
- R1 names a cause: only that cause is fixed in the next build.

# CRM on EOS R8 1.5.0: experiments to find the exact point of failure

Date: 2026-12-23. ROM: `gang100.bin`, base 0xE0000000. Replaces experiment E1 of `CRM_FINISH_PLAN.md`; its patches P1-P4 are used here.
Tags: **[V]** read in ROM, in a camera log or in source, or by running Canon's own ROM code in an emulator. **[I]** inferred. **[U]** unknown.
State: R0 passed. R1 stopped too early to answer its question, and the first R5 session asserted before the test started, see section 5. The corrected
logger is built but not yet run on the camera.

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
- **Raw ring copy.** Copy every new entry of the task and interrupt rings to RAM (up to 6144). Write them to the card only at the end.
  Decode on the PC with `crm_ring_decode.py` (`analysis/rom_emulation/`); its self-test agrees with Canon's packer on 5 messages. In long messages the ROM itself
  drops the last values.
- **Timeline.** Every 10 ms, into RAM: recorder state, its queue length, all slot states, encoder job count `[edw+0x2FE30]`, `[algs+0x220]`,
  `[algs+0x2B8]`, card-full flag `[inst+0x2748]`, first frame `[inst+0x2368]`. This covers the drops that write no log.
- **Screen.** In earlier runs the camera froze after REC, and a photo of the LCD was all that was left. The logger draws at 100, 200, 300,
  400, 600, 1000 and 2000 ms and when an assert appears. One drawing takes 20-40 ms [V, R0]; it is done on CPU 1 so that Canon's tasks on
  CPU 0 are not delayed. The screen shows elapsed time, recorder state, queue, slots, encoder jobs,
  the assert, one cell per checkpoint (`C8 3@412` = 3 hits, last one 412 ms after REC), the recorder's last events (`4/10@295` = event 10 in
  state 4 at 295 ms), the busiest tasks, the last 8 checkpoint or error messages and the last 3 other messages, with their values.
- **Reading a freeze.** `RUN1 READY, PRESS REC` stays: the logger stopped before its first drawing at 100 ms. `t` stands still: it stopped before
  the next drawing. `SAVING...` stays: only the card is blocked. `CRM LOG SAVED`: the files are on the card as well.
  A stopped logger does not say by itself whether the CPU hangs or a task of higher priority keeps it from running.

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

One build holds all runs. The menu item Movie > CRM RAW > Run selects R0 to R5, is saved, and applies at the next start. The setup is Gemini's:
module `crm_exp` with the bisect 6 settings (`outw=3728 outh=2100 rawpath=1 rawpro_unlock=1 rawpro_bisect=6 small_p20=1 quiet=2`), no other
module enabled, result shown on the screen for a photo, one run folder per test. A second build is needed only if R1 finds a cause that P1-P4
do not cover.

| Run | Patches on top of bisect 6 | Question | When |
|---|---|---|---|
| **R0** | None; same menu setting as R1, but record MP4 **without** `Start CRM Setup`, 3 s | Does the logger work? | Always first |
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

## 5. First runs, 2026-12-23 21:19

Logger that redrew the screen every 50 ms. Photos and logs: `analysis/runs/run_20261223_crm_trace/`.

| Run | Result | Tag |
|---|---|---|
| R0 (MP4) | Pass. Level 1-2 messages with frame numbers 388, 389, 390. The log buffer was full after 1.5 s | [V] |
| R1 (CRM) | Last drawing at 93 ms. Recorder state 2 (file step reached), first slot handed out at 81 ms (C2), one `cannot StartRawEncode Count:2 Frame:0`, which MP4 also shows. No C3, C4 or C6, no assert, 0-byte file, no log on the card | [V] |

R1 stopped more than 200 ms earlier than bisect 6, which still drew its screen at 312 ms with 6 full slots [V]. Suspects, none proven:

1. The logger's task was kept from running [I, strongest]. It had priority 0x15. In run 44 a task of priority 0x1E stood still from about REC
   on, and the build of bisect 6 (commit bebcd71) drew its screen at 312 ms with priority 0x0A. The camera itself may then have stopped later.
2. The logger's own drawing every 50 ms starved Canon's tasks, as in run 54 [I].
3. The lower log thresholds, or the newer ML core on the card (656945da) [U].

The logger counts every 10 ms which tasks are ready to run. A task that keeps a core busy
appears there by name with a count near the number of samples. `gap 45@120` means the logger itself was kept waiting for 45 ms at 120 ms.

**R5 session, 21:42** (`analysis/runs/run_20261223_crm_r5_crash/`). Assert `KerTask.c` 209 in `GuiMainTask` 12.4 s after the start: Canon's
`task_create` got no task [V]. The ML menu had been opened 3.7 s before and not again [V, CRDM02], so the likely moment is the press on
`R5: start encoder test` [I]. `create_task_internal` fails there without a free task entry or without stack memory [V, E011A4CC]; the kernel
stack pool is the likely one [I]. The three asserts `SensorDriverState.c` 2858 follow in the same session. The encoder was not reached, so R5 is
still open. Both tasks now take their stack from the ML heap and only show a message on failure; the log holds the free size of the pool.

**Second runs, 23:45** (`analysis/runs/run_20261223_crm_r1_r5_2345/`), logger at priority 0x0A.

- R1: `MVI_7823.DAT` has 0 bytes, no log and no crash log, no photo. Nothing is concluded from it [U].
- R5: not started, the encoder was not called [V]. The test asked for the RAW geometry once; `raw_update_params()` always fails on the first
  call after a change of size [V, raw.c]. It now retries for 2 s.
- R5 also ended in `SensorDriverState.c` 2858 [V]. Timeline [V]: the logger's drawing began right after 21.019 s and took about 30 ms; the
  LiveView job due at 21.022 s ran at 21.041 s; at 21.062 s the sensor driver found it unfinished (`Prev-Job is Not Complete`). So the
  drawing at high priority very likely caused the assert [I]. Gemini's screen at 312 ms was drawn the same way and may have ended those runs
  too [I].
- Free kernel stack pool on the camera: 17.9 KB, largest block 16.4 KB [V]. This supports the stack explanation of the 21:42 assert.

Canon runs all but a few tasks on CPU 0 [V, task table in QEMU]. The logger now samples and draws on CPU 1 and files are written from CPU 0.
The camera's CPU 1 runs ML tasks [V]: ML's boot task `cpu1_ready` is pinned to CPU 1; in QEMU, which has no CPU 1, it stays ready
forever (59 of 59 samples), while on the camera it is not among the ready tasks (R5 log), so it has run and ended. Sleeping and waking there
work too [V, next run]; drawing is not proven yet [U]. The logger therefore reads the core number, needs 20 finished naps of 10 ms and draws `READY` itself;
if one of these fails, the screen says `NO CPU1, DO NOT REC`. The menu status shows `CPU1` or `CPU0`.

**Third R5, 2026-12-24 00:05** (`analysis/runs/run_20261224_crm_r5_err70/`), module 192f7734.

- The logger ran on CPU 1 and passed its check of 20 naps: `CRM.LOG` says `ready, CPU1` [V]. Whether it drew is not known [U].
- Two starts, two asserts [V]: `ImgScheStateShootNormal.c` 1350 (CRASH08), reached through Canon's `PathErrorCBR` (E0C68214), and
  `SensorDriverCommon.c` 862 (CRASH09), Canon's `HEAD ERROR >>> BUFFER FULL ERROR`. Both report a broken sensor data path. 1350 also ended
  earlier CRM recordings (`CRM_STATUS_AND_PLAN.md` 17.13).
- No R5 log was saved and both `CRDM` files are cut off, so it is not known which step caused the asserts, nor whether the encoder was called
  [U]. Suspects [I]: starting the CRM encoder while LiveView runs, or switching the RAW stream on or to 12 bit.
- R5 now has 1.5 s between its steps and writes the name of each step to `CRM.LOG` before running it. The last `R5 ... ms:` line names the
  step that stopped the camera. Steps: RAW stream on, 12 bit, logger on, PrepareEncode, one frame 900 Mbps, one frame 287 Mbps, 25 frames, end.

If `READY` stays on the screen in the next R1, repeat with Run = OFF, Gemini's old screen without the new logger and its thresholds.

## 6. On the camera

About 15 minutes for R0, R1 and R5; about 5 more for each further run. Only `crm_exp` is enabled on the card.

1. Movie > CRM RAW > Run: choose the run. Switch off, pull the battery for 10 s, switch on **in Photo mode**.
2. Switch to Movie, 4K Crop 25p. Wait 5 s. No photo and no MP4 before a CRM run: the Dec 21 run was lost to this.
3. **R1-R4:** Movie > CRM RAW: the status must show `md=*/3` and not `STALE`. Press `Start CRM Setup`, close the menu with the Trash button.
   **R0:** skip this step.
4. Wait for `RUN<n> READY, PRESS REC`, shown after the menu is closed. Press REC once and touch nothing until `CRM LOG SAVED` appears (about 10 s). Take a photo of the screen. R0: then stop the recording.
   If the screen stands still for 30 s, **take a photo first**, then pull the battery. The photo is the result of the run.
5. **R5:** no Setup and no REC. Press `R5: start encoder test`, close the menu, wait for `CRM LOG SAVED`, take a photo.
6. Each run writes `ML/LOGS/CRMR<run>_<nn>.TXT` (checkpoints, patched words, assert, timeline) and `.BIN` (raw log entries for
   `crm_ring_decode.py`). R0 and R1 both carry run number 1 and differ in `<nn>`. Copy them to `analysis/runs/run_*` with the photo.

## 7. The build

Source: `modules/crm_exp` (`crm_trace.c` is new) on branch `claude/crm-trace` of qemu-canon-r8. Files: project-files `crm/build_trace/`.

- The logger copies the log rings every 10 ms from the start of the recording for 3.5 s, or until 0.3 s after an assert. It writes
  nothing to the card in that time. The start is the recorder leaving state 0; only event 0 (REC) does that [V, table E1383718].
- The old on-screen numbers and hang watch are off, except with Run = OFF.
- P1-P4 are applied at start, and only if every address holds its stock word. The log repeats the words as the CPU reads them.
- R5 loads P1 only and none of the recorder patches. It encodes one frame at 900 Mbps, one at 287, then 25 at 287, from the 12-bit LiveView
  buffer.

Current module: `crm_exp.mo` md5 90e60e66. Checked in QEMU with the core that is on the card (656945da) [V]: runs 1 and 5 load without an
assert; a self-test build ran the logger for 3.5 s, drew its screen and saved a log with 0 lost entries; the R5 task started, got
the RAW geometry and saved its log. QEMU does not run CPU 1, so there the logger used its fallback on CPU 0; CPU 1 is first tested on the camera. Runs R1-R5
and the patches P1-P4 together with bisect 6 were checked with the previous module; the patch code has not changed since. **Not** checked, because
QEMU has no recorder or encoder: `Start CRM Setup`, REC, and the R5 encode.

## 8. When to stop

- R5 never finishes a frame, with codec 16 at 12-bit and with codec 18 at 14-bit: the encoder cannot do it. **Stop CRM.**
- R2 has no finished frame after two fixes: **stop CRM.** CRX in `mlv_lite` stays as the compressed RAW mode.
- R1 names a cause: only that cause is fixed in the next build.

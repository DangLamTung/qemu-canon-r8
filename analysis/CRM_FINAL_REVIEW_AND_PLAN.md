# CRM (Cinema RAW Light) on EOS R8 1.5.0: final review and plan

Status as of 2026-12-22 (sections 1, 4 and 5 corrected after a second ROM and log review). CRM is paused because Open Gate and Gyroflow have priority. This file
records what is proven and where the work is blocked. **The current plan is `CRM_FINISH_PLAN.md` (2026-12-23).**

Tags: **[V]** verified in ROM (`qemu_model/flash/gang100.bin`, base 0xE0000000, Thumb-2) or in a
camera log named next to it; **[I]** inferred; **[U]** unverified.

Related: `analysis/CRM_STATUS_AND_PLAN.md` (§17 has the full test history),
`analysis/CRM_PHASE1_STATIC_DIG.md`, `analysis/R8_CRM_RAW_MOVIE_RE.md`, `analysis/CRAW12_REMAINING_RE.md`.

---

## 1. Summary

| Stage | State | Evidence |
|---|---|---|
| CRM path in ROM (MVR, encoder, writer) | present | §2 [V] |
| RawPro front end, `md1=3`, 4K Crop 25p | works | bisect 6, §3 [V] |
| Bayer 12-bit 3760×2116 into Pool 10 | works, 6 slots filled with scene data | `runs/run_bisect6_bayer` [V] |
| `mvrRecStart CRM`, `.DAT` file opened | works | `MVI_7776.DAT` [V] |
| Bayer pool survives until the file is open | **fails by about 55 ms** | §4 [V] timing, [I] cause |
| MVR takes Bayer slots and queues them for encode | seen in Test #57e (`BY st=422243`), not yet in bisect 6 | §4.2 [V] slot states |
| Encoder reports a finished frame | **never seen** | `ec=0`, `al=0` in every run read |
| Work memory for the CRM encoder output (id 97) | **not defined on R8; the first encode asserts** | §4.4 [V] |
| Codec 18 with 12-bit data | **refused by the encoder library; asserts after id 97 is fixed** | `CRM_FINISH_PLAN.md` B3 [V] |
| CRX/CRM encode, `.CRM` written | not reached | — |

The first proven failure is a timing one: the 6-slot Bayer pool fills before the SD card file is
open, and Canon then stops the recording. An earlier run (Test #57e) shows MVR does take slots.
No run has shown the encoder finishing a frame. The ROM contains a certain second blocker: the CRM encoder
start asks for work memory 97, which R8 does not define (§4.4).

---

## 2. Native chain in ROM [V]

### 2.1 Writer
- `MovieRecorder/MovCrxWriter.c` (string E06944F4), `MovieDS::MovCrxWriter.c` (E06902F8).
- `movwc_CreateCrmMoov` (log adr E05D543A), `movwc_CreateCrmDummyHeader` (E05D53BE).
- Brands `CanonCRM0001` / `CanonCRM0002` (E0787D90 / E0787DA0).
- `mvrCrxWriteCBR` (E05397F4) is the per-frame write callback.

No custom writer is needed. The earlier detours are obsolete: `tools/mlv2crm`, a port of the R6
`crm_writer.h`, and `wip/crx-lossy`, CRX lossy in MLV.

### 2.2 Bayer feed API
| Function | Address | Behaviour |
|---|---|---|
| `MVR_GetInputBufferCRM(out24)` | E07BB412 | Instance `E07BAF18(3)`; refuses if `E07BAEA8(3)` (stop-wait) or `inst+0x267C`==0. Calls EDW GetBuffer `E05CEBCE`; out+0 = u64 IBus addr; out+0x10 always 0 (`str r7` at E07BB4AA). Return 0x15 → `E053AC5E` (= "bayer full"). |
| `MVR_StartExposure(u64 frame)` | E07BB1A6 | Called by LvEnc at E0A9ED24 and by Canon's test loop. |
| `StartEncCRM(req)` | E07BAF68 | Reads u64 frame at +0 and u64 addr at +8. Posts MVR event 4 with a 40 B copy, or event 30 if `E07BAEA8(3)`. |
| LvEnc `SetFrame` | E0A9E8AA | Called from E0CA40BC (wrapper E0CA4044, branch A). Needs rawflag bit0. Ping-pong slots at 0x108C78 (40 B: +0 frame, +8 addr); `[0x8E78]` = next, `[0x8E7C]` = last (2 = none). |
| LvEnc `StartRawEncode` | E0A9E706 | Called from E0CA4254. Needs `ctrl+8==0`, `ctrl+0x18!=0`, slot frame ≥ `ctrl+0x10`, addr≠0; then `StartEncCRM`. |
| Arm | E0A9E032 | Sets `ctrl+0x18=1` once frame ≥ `ctrl+0x10` (record start frame). |

`ctrl` = `[0x8E60]`.

### 2.3 Canon's own test harness
- MVR registers event procs at init, unconditionally (E07C0200 → E07BD1B2). They include
  `mrrecstart`, `mrcrx`, `mrcrxpre`, `mrass`, `mrunitrec`, `mrunagsrec`, `mrunagsstop`.
- `mrcrx` sets `[0x82E4]+0x24`.
- The test frame loop E07BBE50 ("test Loop %d") then calls `GetInputBufferCRM` → `MVR_StartExposure` →
  `StartEncCRM` itself (E07BBFA4..E07BBFD0).
- Canon's only 12-bit CRM vector is `testAlgsUnitRecord` E07C1E5E: 5472×2886, bpp 12,
  stride 5648 px, 59.94p (type 0x10, sequence id 0x11). Its bitrate is 0, which asserts in E0881D5E (`AlgsMgrExec.c`
  line 0x47D), so `mrunagsrec` cannot run unmodified on R8.

### 2.4 Log-counter caveat
The HUD counter `we` matches three different strings:

| String | Address | Meaning |
|---|---|---|
| "Encode Waiting For ExposureFrame[%lld:%lld]" | E0A9E3CC | Arm: frame < start frame |
| "RawEncode Waiting For ExposureFrame[%d:%lld]" | E0A9EA2C | StartRawEncode is waiting |
| "RawEncode Waiting For ExposureFrame[%d]" | E0A9EA5C | No slot has been filled yet |

`se=0` does not prove that `StartRawEncode` never ran. "send StartRawEncode" logs at level 1, and
the DM ring keeps only level ≥ 3.

---

## 3. Front end: what works [V]

The configuration is `crm.rawpro_bisect = 6`, preset 3728x2100, `bpool=10`, `rawpath=1`,
`small_p20=1`, `quiet=2`.

It needs four patches:

| Address | Change | Purpose |
|---|---|---|
| E0BE2ED8 | md1b | `md1` = 3 |
| E0C09094 | grd | guard |
| E22444B0 | `desc[8]+4` = 3 | descriptor |
| E0840548 | `beq` → `b` | skips the `BoomerSelector.c:358` assert, so RawPro can take `MUX_ch3` (stock 0x2D) |

Main LV stays on DMA ch1. Bayer goes on ch3.

Two other routes were ruled out:
- DMA ch2 does not work on R8 in either role (bisect 4/5).
- `r7[1]`, which puts the main LV on ch3, hangs the screen (Bisect A).

Run `MVI_7776` (`runs/run_bisect6_bayer/`):
- **Frames:** 6 Bayer frames, 5640 B × 2116 lines = 11.93 MB each, landed in Pool 10.
- **Content:** B0/B1/B2 hold scene data with means of about 69/73/68, not the 0xFF fill.
- **Stability:** no assert, no `PathErrorCBR`.

---

## 4. Blocker: the Bayer pool overflows while the file is being created

### 4.1 bisect 6 timeline
Sources: `CARD_INFO.txt`, HUD at t=312 ms, 25p = 40 ms per frame.

| Time (ms) | Event | Tag |
|---|---|---|
| ~23745 | Start frame 493 (`exp=493`), back-computed from frame 499 | [I] |
| 23745..23945 | Frames 493..498 take the 6 slots (6 x 40 = 240 ms) | [I] |
| 23985.541 | Frame 499: no free slot, "bayer full", stop event posted | [V] log |
| 24025.529 | Frame 500: "bayer full" again | [V] log |
| 24040.393 | `mvrStartWriteStreamCBR`: file ready, about 295 ms after the start frame | [V] log |
| same moment | HUD snapshot: `st=222222`, `e30=0`, `.DAT` 0 B | [V] log |

The last ring entry in the snapshot is the file becoming ready.

- `mvrFirstExposure` (E053D594) opens the file inside the MVR task. Every `StartEncCRM` event posted
  meanwhile waits in the queue behind it [V].
- So `st=222222` and `e30=0` are what a healthy MVR would also show at that instant. They do not
  prove that MVR is stuck.
- `GetInputBufferCRM` posts the stop through `mvrForceStopEvent` E053AC5E on the first overflow [V].

### 4.2 Corrections to the previous version
- "`StartEncCRM` is never called" holds only for frames 499 and later, where the slot address is 0.
  For 493..498 it is [U]: its log is level 2, below the ring's level 3 threshold.
- "Pre-exposure frames eat the pool" is weak: the six slots match 493..498, the frames from the start frame on [I].
- MVR is able to consume. Test #57e showed `BY st=422243` and five `I:%llx` lines. State 3 is written only by
  the submit function E05B016A. State 4 is written only by the release function E05AEEFA (E05AF242, E05AF2E2,
  E05AF30A) while a submitted frame still waits for encode-complete [V]. So three slots had been submitted.
  That run also hit "bayer full" twice, its Bayer content was 0xFF, and `ec=0`. Its photo is not archived;
  the values come from `CRM_DEEP_TRACE.md` lines 8-13.
- The state after 312 ms in bisect 6 is [U]. `.DAT` stayed at 0 B, and STATUS §17.18 reports that `act` stayed 1
  after the stop event. That is compatible with a second problem in MVR, the encoder or the writer.

### 4.3 Run 2026-12-21 13:45 (card, read directly) [V]
- The session recorded `MVI_7787.MP4` (31 MB), then `MVI_7788.DAT` (0 B).
- `CRM.LOG` has two FULL SETUP dumps. In the second, `ctx[0] kind(+2A8)=1 bpp=8 +25C=3 +274=9C4`:
  an MP4 context is left over. In bisect 6, `ctx[0]` was all zero before REC.
- `CRM_B0.LOG`: `edw=00000000`, `ED e4=0`, `BY (no arr)`, `MVR st=0 fn=51`, `s0=184:00000000`.
  `CRMDM2.LOG` has only `[NotRec]GetRawMovieBuffer`. There is no "bayer full", and EDW was never built.
- [I] This is a procedure artefact, not a regression of bisect 6. Recording MP4 before the second
  Setup leaves the MVR context in MP4 state. Comparable runs must cold boot → Setup → REC.

### 4.4 Work memory 97 does not exist on R8 [V]
Before the first codec 18 job, `StartQEncode` (E05E2A46) requests work memory 97 (E05E2B08) for its two output buffers.
- The allocator E0122CEC looks the id up in the table of the current memory map, then in map 0. The tables are at
  E0F3D218 (map 0, 151 entries), E0F42708 (map 1, 19), E0F431B8 (map 2, 19) and E0F43C68 (map 3, 1), 144 B per entry.
  Id 97 is in none of them.
- A missing id logs `NotFoundMemUser` (class 47, level 6) and asserts `Resource::RscMgrWorkMem.c:890`.
- Running the ROM code confirms it (`rom_emulation/emulate_res97.py`, Unicorn): id 97 asserts in maps 0, 1 and 2.
- So the encoder does not hang waiting for memory, as the previous version suspected. It asserts on its first frame.
- None of the archived crash logs has this assert, and no log has `StartQEncode`. So no archived run got this far:
  the frames stopped earlier, between the slots and `StartQEncode`. Where exactly is [U]; experiment E1 measures it.

Candidate fix (not run on camera): change E05E2B08 from `movs r0, #97` (0x2061) to `movs r0, #227` (0x20E3).
- Id 227 is `USER_MEM1_CH3_A`: one region, IBus 0x33B83A000, 0x2A94000 B (44.6 MB). In the ROM table it does not
  overlap the movie LV, REC, writer, CVRM or Sitter areas [V].
- In the emulator the request is granted and two buffers of 0x154A000 B (22.3 MB) are added [V].
- [U] Whether a still-photo user holds that area during movie REC, and whether the encoder accepts this buffer size.

---

## 5. Plan to resume

See `CRM_FINISH_PLAN.md`: E0 encoder alone, E1 measurement in the recorder, E2 join, E3 slot pool, E4 usable clip.

---

## 6. State of branches and files

| Item | State |
|---|---|
| `wip/crm-experiment` (local) | `7a0d7c62` (bisect 6, Bayer DMA live), `e4aa8cd1` (MVR consumer HUD row, 2 s stall auto-dump). Not on GitHub at the time of writing. |
| `wip/crx-lossy` (local) | `d6ef9141` mlv_lite CRX lossy knobs, `87f12dd8` `tools/mlv2crm`. Obsolete for CRM (native writer exists). |
| `tmp/crm_feed/` | Own Bayer feed through `GetInputBufferCRM`, gitignored, not applied. |
| Run archives | `analysis/runs/run_bisect4*`, `run_bisect5`, `run_bisect6_bayer`, `run_mmio_ch3`. |

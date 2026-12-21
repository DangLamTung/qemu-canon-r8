# CRM (Cinema RAW Light) on EOS R8 1.5.0: final review and plan

Status as of 2026-12-21. CRM is paused because Open Gate and Gyroflow have priority. This file
records what is proven, where the work is blocked, and the exact plan to resume.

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
| MVR consumes Bayer slots, starts encode | **blocked** | §4 [V] |
| CRX/CRM encode, `.CRM` written | not reached | — |

The only open blocker is the consumer side inside MVR. Everything after `StartEncCRM` is
Canon code that has never been reached on R8.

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
  stride 5648 px, 59.94p (type 0x10, profile 0x11).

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

## 4. Blocker: MVR never consumes the slots

### 4.1 bisect 6 run [V]
- `BY st=222222`: all 6 Pool 10 slots stay in state 2. `e30=0`, `CRW=0`, `DM ec=0 bw=0 al=0`.
- MVR event 4 (`mvrSendRawEncode`) moves a slot 2→3 through `mvrCreateCvram` E053DE9D → E05B0950
  (states s2/s4/s8), or 2→1 through `mvrIgnore` E053DE17 → E05CFD18 (other states).
  Neither transition ever happened (`CRM_STATUS_AND_PLAN.md` §17.18, state table E1383718).
- The LvEnc ring holds address 0: `CARD_INFO.txt` shows `s0=500:00000000 s1=499:00000000`.
- Chain:
  1. `GetInputBufferCRM` → EDW GetBuffer returns 0x15. This is the "bayer full" that the DM log shows twice.
  2. The pool is exhausted, so `SetFrame` stores addr 0.
  3. `StartRawEncode` takes its error branch.
  4. `StartEncCRM` is never called for those frames.

### 4.2 Open questions
1. Why are the first 6 slots never released? [I] Two candidates:
   - **Pre-exposure frames.** `SetFrame` may start once `ctrl+0x60` is set (E0A9D61A), before the start frame (E0A9D620: exposure frame = cur+n-1). Buffers taken that early would be held and never handed back. Reported from another thread's ROM read; not re-verified here.
   - **Stalled MVR task.** The task may not pull event 4 or event 1. `act` stayed 1 even after "bayer full" sent event 1.
2. Is `StartEncCRM` reached at all for the first frames (addr ≠ 0) before the pool runs out? [U]
   The DM ring cannot show it (level 1/2).

### 4.3 Run 2026-12-21 13:45 (card, read directly) [V]
- The session recorded `MVI_7787.MP4` (31 MB), then `MVI_7788.DAT` (0 B).
- `CRM.LOG` has two FULL SETUP dumps. In the second, `ctx[0] kind(+2A8)=1 bpp=8 +25C=3 +274=9C4`:
  an MP4 context is left over. In bisect 6, `ctx[0]` was all zero before REC.
- `CRM_B0.LOG`: `edw=00000000`, `ED e4=0`, `BY (no arr)`, `MVR st=0 fn=51`, `s0=184:00000000`.
  `CRMDM2.LOG` has only `[NotRec]GetRawMovieBuffer`. There is no "bayer full", and EDW was never built.
- [I] This is a procedure artefact, not a regression of bisect 6. Recording MP4 before the second
  Setup leaves the MVR context in MP4 state. Comparable runs must cold boot → Setup → REC.

---

## 5. Plan to resume

Each step has one goal and a pass/fail line. Do not run the next step before the previous one
has a log.

### Step 0: reproduce bisect 6 cleanly
- Cold boot, Movie 4K Crop 25p, `Start CRM Setup`, REC once. Do not record MP4 in the session.
- Pass: `edw≠0`, `BY st=222222`, "bayer full" in CRMDM2, as in `run_bisect6_bayer`.

### Step 1: see every buffer handoff (read-only)
Add a HUD/`CRM_B0.LOG` line, sampled every LV frame for the first 30 frames after REC, with:
- `GetInputBufferCRM` return value (r5) and out addr for each `SetFrame` call. Hook E0A9E926
  read-only, or poll slots 0x108C78/+40 together with `[0x8E78]`/`[0x8E7C]`.
- `ctrl+0x10` (start frame), `ctrl+0x18`, `ctrl+0x60`, and the current LV frame.
- MVR StateObject `+0x1C` (state) at the moment event 4 is posted. The state decides `mvrCreateCvram`
  vs `mvrIgnore` (§4.1).
- Counters for E053DE9D (CreateCvram), E053DE17 (Ignore), E05CFD18 (release).

Pass: we know for frames 0..5 whether addr≠0, whether `StartEncCRM` was posted, and which MVR
state received it.

### Step 2: pick the fix from Step 1
| Step 1 shows | Fix |
|---|---|
| Slots taken before `ctrl+0x18`/start frame, never posted | Gate `SetFrame` (E0A9E8AA) until `ctrl+0x18==1`, or route those frames through `CancelRawEncode` (log E0A9E7D8) so they are released. |
| Event 4 posted, MVR state not in {2,4,8} → `mvrIgnore`, but no release | Find why E05CFD18 does not return the slot; check the EDW pool counter it decrements. |
| Event 4 posted, state 2/4/8, but `e30` stays 0 | Back end: `mvrCreateCvram` → E05B0950 → `ALGSMGR_StartEncode` E0A2D0EC; read AlgsMgr / CRaw (Sitter) state. |
| Event 4 never pulled (MVR task stuck) | Dump the MVR task stack (`MVT` line already exists) and find what it waits on. |

### Step 3: first encoded frame
- Pass: `e30>0`, `mvrCrxWriteCBR` in the DM log, and `.DAT` size > 0.
- Then stop cleanly, check that the file is renamed to `.CRM`, and open it in DaVinci Resolve.

### Step 4: own Bayer feed (only if needed)
`tmp/crm_feed/` (`crm_feed.h`, `feed_hook.diff`; not applied, not run) mirrors Canon's test loop:
1. `GetInputBufferCRM`
2. `MVR_StartExposure`
3. `edmac_copy_rectangle_ibus` copies the LV RAW frame into the buffer
4. `StartEncCRM`

It goes through the same `GetInputBufferCRM`, so it **cannot** bypass the §4 blocker. Use it only
after Step 3, to feed a custom crop or geometry. Its open points [U]:
- Canon's expected input geometry on R8.
- Calling `raw_lv_request()` during REC.
- Frame numbering.
- Start with `crm.feed_h` small, for example 64.

### Step 5: product decisions (after Step 3)
- Resolution and rate:
  - The Bayer front end gives 3760×2116 at 12 bit, 25p.
  - Check card throughput against the measured CRM bitrate.
- Decide whether 4K Crop is enough, or whether a non-crop mode is worth the RawPro descriptor
  work (`desc[4]`, 6024×3388 geometry [U]).

---

## 6. State of branches and files

| Item | State |
|---|---|
| `wip/crm-experiment` (local) | `7a0d7c62` (bisect 6, Bayer DMA live), `e4aa8cd1` (MVR consumer HUD row, 2 s stall auto-dump). Not on GitHub at the time of writing. |
| `wip/crx-lossy` (local) | `d6ef9141` mlv_lite CRX lossy knobs, `87f12dd8` `tools/mlv2crm`. Obsolete for CRM (native writer exists). |
| `tmp/crm_feed/` | Bayer feed (§5 Step 4), gitignored, not applied. |
| Run archives | `analysis/runs/run_bisect4*`, `run_bisect5`, `run_bisect6_bayer`, `run_mmio_ch3`. |

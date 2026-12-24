# CRM deep ROM trace (static only) — 2026-12-19

Scope: Pha A (back-end: `EncDrvWrapperRaw -> ALGSMGR -> CRaw core`) and Pha B (front-end).
No code change / no `.mo` rebuild / no card write while producing this trace.

ROM: `qemu_model/flash/gang100.bin`, base `0xE0000000`.

Test #57e facts used as ground truth (image `CRM[EXP] t=312ms`):
- `BY st=422243`, `B0/B1/B2 = FFFFFFFF`, `bf=2`, `gb=1`, `id=5` (`I:%llx` x5)
- `DM se=0 ce=1 we=1 ws=0 gb=1 cr3=0 ec=0 bw=0 bf=2 al=0 af=0`
- `LV cur=0 prv=1 fc=511 exp=505 lf=511 s0=511:00000000 s1=510:00000000`
- `SR r0=1 m=018245C4 b=1 a=0`, `IH=3016/12`, `SIT=107F0249`, `CRW=0`
- `C:` `mvrStartWriteStreamCBR`, `bayer full`, `I:%llx` x5, `crxwCMTADataWriteCBR`, `Rcv/Ack ImgConvEvnt`
- `se=0` is NOT proof StartRawEncode did not run: `"send StartRawEncode"` is level 1 and filtered from DM.

---

## §1 Pha A — Back-end

### A1. `0xE05B016A` (EncDrvWrapperRaw frame/queue handler)
Entry: `0xE05B016A` (`push.w {r4..fp,lr}`), `r0 = edw`, `r1 = request/frame struct`,
`r5 = edw + 0x2F000`, `r8 = edw`, `r4 = r1`.
- `0xE05B0176`: `r0 = [edw+0x2F000+0xF3C]` = `work`; `[work+0x48]` = Bayer array `arr`.
- `0xE05B01A4`: jumps to body `0xE05B02C8`.
- `0xE05B02D4..0xE05B02EA`: compares current `[work+0x40]` vs incoming frame id at `r4+0x28`; mismatch logs and calls `0xE05AE...` (frame change bookkeeping).
- Loop `0xE05B0322..0xE05B03A6`: scans `work->count` (`[work+0x2c]`) slots, slot stride = `0x28`? (`r7 = 7*r6`, `sl = 0x28 + r7*8`); compares frame ids/QWORD at slot.
- **State 3 write**: `0xE05B03E0..0xE05B03F0`:
  - `ldr r1,[work+0x48]` (`arr`), `r2 = 56*r6` (`rsb r2, r6, r6, lsl #3` = `7*8*r6`), `movs r0,#3`, `str r0,[arr + r2]` -> **sets `arr[i].state = 3`**.
  - then copies `[r4+0x60]` -> `arr+0x18`; `[r4+0x58]` -> `arr+0x10`; increments `arr+0x30` counter.
- No call to `ALGSMGR_StartEncode` (`0xE0A2D0EC`) from `0xE05B016A`; tail returns at `0xE05AFF20` (`pop.w {r4..fp,pc}`).
- **State meanings (from observed + code)**:
  - `0` = free/unused (not directly dumped; inferred).
  - `1` = allocated (Test #55 `BY st=111111` at t=12ms, `B0`.. `FF`).
  - `2` = filled / acquired (`BY st=222222` after `GetRawMovieBuffer`; still `FF`).
  - `3` = **set by `0xE05B03E8` in `0xE05B016A`** (frame queued/handed toward encode).
  - `4` = observed in Test #57e (`BY st=422243`), **writer not yet located in this pass**; likely completion/write-back state (TODO A1-4).
- Next step in this handler: no direct `ALGSMGR_StartEncode`; the Algs start must come from the `MovieRecorder`/`AlgsEncCompCBR` path below.

### A2. Function containing `0xE05AF904` (`ALGSMGR_StartEncode` call)
- Function start: **`0xE05AF624`** (`push.w {r4,r5,r6,r7,r8,lr}`); `0xE05AF65A` branches to `0xE05AF7C4` (same function).
- Arguments/flow:
  - `0xE05AF630`: `bl 0xE05AF35E`; `r4 = r0`.
  - `0xE05AF64A..0xE05AF65A`: checks `[r4+0x84]`, `[r4+0x40]`; branches to `0xE05AF7C4` (normal) or `0xE05AF7BC`.
  - `0xE05AF7C4`: checks `[edw+0x2F000+0xF2C]`; if 0 -> `bl 0xE05AF3A6`; then builds a 0xB0-byte stack parameter block (`sp`) from EDW/ctx fields.
  - `0xE05AF878`: `ldr r1,[edw+4]; cmp r1,#2; bne 0xE05AF8F2` -> only **type-2/CRM-specific** parameter fill; does NOT skip StartEncode.
  - `0xE05AF8F2`: `movs r0,#0; bl 0xE05F35A8`; store `[r4+0x654]`; `r1=r7; r0=sp; bl 0xE0A2D0EC` at **`0xE05AF904`**.
  - `0xE05AF908`: `lsls r0,#0x1f; beq 0xE05AF91E`; else assert path.
- **Gates before `0xE05AF904`**: none that return early; only type==2 special fields. So if `0xE05AF624` is called, `ALGSMGR_StartEncode` is called.
- **Callers of `0xE05AF624`** (BL scan entire ROM): **only `0xE05AFA3E`**, which is inside **`AlgsEncCompCBR` (`0xE05AF926` ..)**.
  - `0xE05AFA2E`: `inc [r5+0xe30]`; `ldrd r2,r3,[r0+0x60]`; `mov r0,r6`; `bl 0xE05AF624`; `dec [r5+0xf28]`.
  - Conclusion: **the EDW path calls `ALGSMGR_StartEncode` only after an `AlgsEncCompCBR` completion** (next-frame start), not for the first frame.
- **Other caller of `ALGSMGR_StartEncode`**: **`0xE07B50CE`** (in `MovieRecorder.c`, function start **`0xE07B4FF2`**, strings `Algs StartEncRequest FrameNo` `0xE07B5370`, `Algs StartEncRequest MainAddr` `0xE07B5390`).
  - `0xE07B4FF2` has **only one direct caller**: **`0xE07BC2AA`** (in `MovieDS::MovieRecorder.c`, near `testUnitRecord`/`MVR` record paths).
- **Implication for Test #57e/58b**: `I:%llx` x5 proves `EncDrvWrapperRaw` receives frames; `BY st=422243` (state 4) + `crxwCMTADataWriteCBR` proves some CRX-writer callback path ran; but if `0xE07B4FF2`/`0xE07B50CE` never runs for the normal CRM REC, there is **no first `ALGSMGR_StartEncode`** -> `ALGSMGR_PrepareEncode`/CRaw core never start (`al=0`, `CRW=0`). This is the prime back-end candidate to verify next.

### A3. `ALGSMGR_PrepareEncode` (`0xE0A2D946`) & `ALGSMGR_StartEncode` (`0xE0A2D0EC`)
- `ALGSMGR_PrepareEncode 0xE0A2D946`: only caller **`0xE05B0BB0`** (in function **`0xE05B0B60`**).
  - `0xE05B0B60`: `push {r4,r5,r6,lr}`, `r5 = edw`, `r4 = edw + 0x2F000`; resets `[+0xe30..+0xe3c]`.
  - **`0xE05B0BA4`: `ldr r0,[edw+4]; cmp r0,#3; bne 0xE05B0BC8`** -> **only when EDW type == 3** does it fall into `0xE05B0BA8..` and call `ALGSMGR_PrepareEncode` at `0xE05B0BB0`.
  - `0xE05B0B60` has **no direct BL/literal caller** -> invoked indirectly (function pointer/table); likely the CRX/CRM startup path (`ENCDRWRAP_StartupEncoder` region `0xE05B06A8`/string `0xE05B0778`).
  - Test #57b had `I: algsmgrPrepareEncode` + `crxuInitializeCrxLibParam`/`CreateSC`; Test #57e/58b **did not** show these in `C:`; **EDW type or startup path is a strong candidate for the missing switch**.
- `ALGSMGR_StartEncode 0xE0A2D0EC`:
  - `0xE0A2D0F2`: `sb = [pc,#0xd8]`; `[sb]` non-null assert; `r1`/`r7` must be <= 3 (`cmp r7,#3`); alloc 0x70 via `0xE086A0A0`; copies 0x58 bytes.
  - callers: `0xE05AF904` (above) and `0xE07B50CE` (`MovieRecorder` `0xE07B4FF2`).
- MMIO / CRaw core candidates (literal scan):
  - `0xD2711000` at `0xE05F41AC`, `0xE05F4444` (VCodecGvCme; Sitter top/check; not CRaw core).
  - `0xD2721008` at `0xE08D6CA8`.
  - `0xD2720008` at `0xE089BBF4`, `0xE089BEF4`.
  - No literal for `0xD2721000`/`0xD272101C` (likely computed offset); no literal `0xD2710074` (version reg; accessed via computed index).
  - `0x2BEC8` (Algs ctx pointer seen `gC8=0x21E0000`) has literal refs at `0xE088DC34`, `0xE088E0B8`, `0xE088E830`, `0xE088ED94`, `0xE088F0FC`, `0xE088F52C`, `0xE088F9CC`, `0xE089009C`, `0xE0890540`, `0xE08907F0`, `0xE0890958`, `0xE089B808`, `0xE089BA74`, `0xE08D1F88`, `0xE08D247C`, `0xE08D2A3C`, `0xE08D2F1C`, `0xE08D3298`, ... (Algs region).
- Buffer release:
  - `AlgsEncCompCBR` (`0xE05AF926`) is a callback; `BufferWriteCompleteCBR` (`0xE05AF518`) callers `0xE05B0500`/`0xE05B0D9E`; `AlgsFreeEncBuff` (`0xE07C1E0E`) is stop/test-only. No per-frame `arr[i].state = 1` writer found yet (TODO A3-4).

### Pha A open items (must finish before any Test #59)
1. **A1-4**: locate writer of `ARR[i].state = 4` (scan `0xE05AF000..0xE05B1000`/`0xE05AFF24` and callbacks).
2. **A2-5**: verify whether normal CRM REC reaches `0xE07B4FF2`/`0xE07BC2AA`; inspect `0xE07BC2AA` function start and its conditions (test vs normal).
3. **A3-5**: trace indirect callers of `0xE05B0B60`; identify `ENCDRWRAP_StartupEncoder` (`0xE05B06A8`) -> `0xE05B0B60` link; determine what sets `[edw+4] = 3` (vs 2) and when; inspect `0xE08D6CA8` / `0xE089BBF4` for CRaw clock/power enable.
4. **A3-6**: find `arr[i].state = 1` per-frame release path (if none, back-end will stay `bayer full` even after `CRW` starts).

### Pha A preliminary conclusion
- **Not** a gate inside `edw_raw_do_start_encode`; that function calls `ALGSMGR_StartEncode` unconditionally when invoked.
- **First start** must come from `MovieRecorder` `0xE07B4FF2`/`0xE07B50CE` (only direct caller `0xE07BC2AA`), or from `0xE05B0B60`/`ALGSMGR_PrepareEncode` startup (only when `[edw+4] == 3`).
- `0xE05B016A` (frames) does not directly start Algs; it only updates slots (state 3) and returns.
- **Likely missing switches**: (a) `MovieRecorder` Algs start trigger (`0xE07B4FF2`), (b) EDW type==3 / `0xE05B0B60` PrepareEncode startup, (c) CRaw core power/clock init at `0xE08D6CA8`/`0xE089BBF4`; confirm with static + one HUD `E4`/counter test.

---

## §2 Pha B — Front-end (not yet traced; next round)
Target:
- `0xE0CA40C0` (`GetRawMovieMainAddr`) -> `0xE0CA40C4: strd r0,r1,[r4]`: identify `[r4]` job offset and all readers.
- `0xE08E9730` consumer of `[job+0x1C4]` (`cmp r1,#2; bls 0xE08E9778`) and `[job+0x314]` readers.
- `0xE0BFC90A`/`0xE0BFCE0C` (SensorDriver) and `0xE01536E0` (Prima/MovieCtrl).
- `I2iDmac` fallback formats.

## Sources / method
- `scripts/rom_dis_thumb.py` + Python capstone on `qemu_model/flash/gang100.bin` (base 0xE0000000).
- BL caller scan: Thumb `BL` (0xF000/0xD000) across 0xE0000000..0xE0E00000.
- No card writes, no QEMU, no `crm_exp.c` edits in this pass.


---

## §1.1 Round 22 additions (still static only; no code/card)

### A2-5: `0xE07B4FF2` caller context
- `0xE07B4FF2` (`Algs StartEncRequest` block) has one direct caller: `0xE07BC2AA`.
- `0xE07BC2AA` is inside function `0xE07BC0A2` (event/record handler in `MovieRecorder.c`); nearby strings:
  `MVR_StopPreRecord` `0xE07BC204`, `test MVR_StopRecord` `0xE07BC254`, `testUnitRecord Start` `0xE07BC284`.
- The call at `0xE07BC2A8: mov r0,r4; bl 0xE07B4FF2` sits in the `testUnitRecord` branch (`0xE07BC280..0xE07BC2AA`).
- So **first `ALGSMGR_StartEncode` via `0xE07B50CE` is reached only through this testUnitRecord/MVR branch**; normal CRM REC must reach that branch or the first start must come from another (indirect) path. `0xE07B4FF2` has **no literal pointer** in ROM.
- Still open (A2-5): trace dispatch into `0xE07BC0A2` event for normal REC; confirm whether `testUnitRecord` is the actual record path for R8.

### A3-5: `ENCDRWRAP_StartupEncoder` → `0xE05B0B60` → `ALGSMGR_PrepareEncode`
- `ENCDRWRAP_StartupEncoder` function starts at **`0xE05B069E`** (`push {r2,r3,r4,r5,r6,lr}`); string `ENCDRWRAP_StartupEncoder` at `0xE05B0778` is its log.
- `0xE05B069E` has **no direct BL caller** and **no literal code pointer in ROM** -> indirect (callback/table) invocation.
- Inside `0xE05B069E`, **`0xE05B07B0: bl 0xE05B0B60`** is the only direct caller of `0xE05B0B60`.
- `0xE05B0B60` (`encdrwrapCRX...` startup) only calls `ALGSMGR_PrepareEncode 0xE0A2D946` when **`[edw+4] == 3`** (`0xE05B0BA4: ldr r0,[edw+4]; cmp r0,#3; bne 0xE05B0BC8`).
- Therefore the full startup chain is:
  `ENCDRWRAP_StartupEncoder 0xE05B069E` (indirect) -> `0xE05B07B0` -> `0xE05B0B60` -> (if `[edw+4]==3`) `ALGSMGR_PrepareEncode 0xE0A2D946`.
- Evidence from Test #57e/58b: `I: algsmgrPrepareEncode` absent, `CreateSC`/`crxuInitializeCrxLibParam` absent -> either `ENCDRWRAP_StartupEncoder` not invoked, or `[edw+4]` is not 3 (2 = CRM getter works, but not type 3).
- Next (A3-5): find indirect registration/caller of `0xE05B069E` (e.g., `ENCDRWRAP_StartupEncoder` callback in `MovWriter`), and determine where `[edw+4]` is set to 2 vs 3.

### A3-6: CRaw MMIO literal observations (correction of earlier pointer scan)
- Raw literal scan: `0xD2721008` at `0xE08D6CA8`; `0xD2720008` at `0xE089BBF4`/`0xE089BEF4`; `0xD2711000` at `0xE05F41AC`/`0xE05F4444`.
  - `0xE08D6CA8` and `0xE089BBF4` are **literal-pool/data sites adjacent to functions `0xE08D6C64` and `0xE089BB84`**, not instruction addresses; verify actual `ldr` xrefs before designing any patch.
  - `0xE089BB84` calls `0xE08D627C`/`0xE08D6286` and touches `0xD2720008` pool; likely CRaw/Sitter clock helper but not confirmed.
  - `0xE05F41AC`/`0xE05F4444` belong to `VCodecGvCme`/Sitter top (`0xD2711000`), not CRaw core.
- CRaw core clock/init function **not yet identified**; keep as open item before Test #59a.

### A1-4 still open
- State `4` writer for `BY st=422243` not located in this pass; scan `0xE05AF000..0xE05B1000` and `0xE05AFF24` callback body next.
- `arr[i].state = 1` per-frame release path also not found.

### Pha B status
- Not started yet; next round after closing A1-4/A2-5/A3-6.

---

## §2 Pha B — Front-end (partial, Round 23)

### B1. `0xE0CA4044` (wrapper around GetRawMovieBuffer/MainAddr) — caller + output pointer
- Function **`0xE0CA4044`** (`push {r4,r5,lr}`), `r0` = ??, **`r1` = caller output pointer**, `r4 = r1`.
- Flow:
  - `0xE0CA4074: bl 0xE0731028` + `0xE0CA4078 cbz` (patched to nop by rawpath) -> sensor DMA gate.
  - `0xE0CA4080: bl 0xE073103E` + `0xE0CA4084 cbz` (patched to nop) -> second gate.
  - `0xE0CA4086: bl 0xE0774336; cbnz r0, 0xE0CA40C0` -> if nonzero, skip `GetRawMovieBuffer` and go directly to `GetRawMovieMainAddr`.
  - fallback path `0xE0CA408C..0xE0CA40BC`: builds 3 args (`sp[0..8]`) and calls **`GetRawMovieBuffer 0xE0A9E8AA`**.
  - `0xE0CA40C0: bl 0xE0A9EC0C` (`GetRawMovieMainAddr`).
  - **`0xE0CA40C4: strd r0,r1,[r4]`**: `[out+0] = 64-bit buffer address` (e.g. `0x1393EC00`).
  - `0xE0CA40CC: strd r0,r0,[r4,#8]` and `0xE0CA40D0: strd r0,r1,[r4,#0x10]` -> zeroes at `out+8` and `out+0x10`.
- **Correction:** `[r4]` at `0xE0CA40C4` is **NOT a job field**; it is a **caller-supplied output buffer**.
- **Caller**: only **`0xE0C9E4C6`** (function region `0xE0C9E...`), with:
  - `r0 = r4` (current job), `r1 = sp + 0x98` (output struct on caller stack);
  - after call, `0xE0C9E4CA..` calls `0xE0773890`/`0xE0731382`; output at `sp+0x98` is consumed later in this function (must trace reads of `sp+0x98` / copy into `job`).
- Next (B1): find all reads/writes of the `sp+0x98` struct and where its `+0` address is copied into `job` fields / ISP MainRaw DMA setup.

### B2. `0xE08E9730` — consumer of `[job+0x1C4]`
- `0xE08E9730: ldr.w r1,[r4,#0x1c4]; cmp r1,#2; bls 0xE08E9778; movs r5,#1; mov.w r1,#0x264; b 0xE08E98d4`.
  - Meaning: if `[job+0x1C4] <= 2`, branch to `0xE08E9778`; if `> 2`, return error code `0x264` (r5=1).
- `0xE08E9778: ldr.w r1,[r4,#0x1c4]; cmp r1,#0x10; blo 0xE08E9788` (if `< 0x10` continue; else further check).
- Therefore **`[job+0x1C4] = 1` (forced by our `0xE0CA1F2E` hook) is accepted**; this consumer is not the current blocker.
- Remaining B2: scan readers of `job+0x314` and `job+0x1C0` in `0xE08E0000..0xE0CAFFFF`, plus `0xE08E9788..0xE08E98D4` full body.

### Pha B open items
- B1: `0xE0C9E4C6` output `sp+0x98` -> where written to job/ISP DMA; gate checks on that path.
- B2: `job+0x314`, `job+0x1C0`, `job+0x30C` readers; full `0xE08E9788..98D4`.
- B3: SensorDriver `0xE0BFC90A`/`0xE0BFCE0C` and Prima `0xE01536E0` semantics.
- B4: `I2iDmac` format vs `crxwInitializeCrxLibParam` expectations.

---

## §2.1 Round 24 additions — Pha B (B1/B2/B3)

### B1-2: output `sp+0x98` from `0xE0CA4044` is consumed by `0xE0C9E348`
- Caller function start: **`0xE0C9E348`** (`push.w {r4..fp,lr}`), `r4 = job`.
- `0xE0C9E4C2: add r1,sp,#0x98; 0xE0C9E4C6: bl 0xE0CA4044` -> output struct at `sp+0x98`.
- Later:
  - `0xE0C9E5E2: ldrd r0,r1,[sp,#0x98]` -> `0xE0C9E5E6: strd r0,r1,[sp,#0x50]`.
  - `0xE0C9E5D6: bl 0xE0CA42B8` -> `strd r0,r1,[sp,#0x40]` (another buffer/addr pair).
- So B1 must continue from `sp+0x50` (`[sp+0x98]` copy) into the **job/path** passed to the next helper; `0xE0C9E348` is the actual ImgSche job builder; `r4` = job at entry.

### B2-2: `job+0x314` / `job+0x1c0` readers (real `ldr.w`, not `[pc,#...]`)
- `job+0x314`:
  - `0xE08E150A: ldr.w r0,[r0,#0x314]` -> `str r0,[sp]` then log `movw r0,#0x6078` (`0xE086A...` style); likely **logging/diagnostic only**.
  - `0xE095AAA4: ldr.w r0,[r2,#0x314]` -> `str r0,[sp]` then log; also **logging**.
  - No DMA-register consumer found for `+0x314` in the scan window; `J314` likely affects a different path/branch, not direct DMA load.
- `job+0x1c0`:
  - `0xE08E232A: ldr.w r0,[r0,#0x1c0]; adds r1,r0,r4; subs r0,r7,r0` -> arithmetic/address math (candidate pointer).
  - `0xE08E9B92: ldr.w r0,[r4,#0x1c0]; cbz r0,0xE08E9B9C; mov.w sl,#1` -> flag/branch if `[job+0x1c0] != 0`.
  - Need trace caller of `0xE08E232A`/`0xE08E9B92` and whether these are **MainRaw DMA path** or **PathDriver**.
- `[job+0x1C4]`: **1 accepted** (`<=2` -> `0xE08E9778`; `<0x10` -> continue); not blocker.

### B3: `Prima:EncodeMovie 0xE01536E0` — **PROP 0x0A == 1 selects the RAW-movie branch**
- `0xE01536D0..0xE01536F2`:
  - reads PROP 0x0A (`0xE0845C3A`/`0xE08519EE`) -> `r5 = *prop`.
  - `0xE01536EE: cmp r5,#1; bne 0xE015371E`.
  - **if `PROP 0x0A == 1`** -> falls through `0xE01536F2..` (RAW path); **if !=1** -> branch `0xE015371E` (other path).
- Current `p0a_mask` used in Test #58a/58b:
  - #58a `134` = bits 1,2,7 (J314 gated) — **no Prima (bit5=32)**.
  - #58b `390` = 6+128+256 (bits 1,2,7,8) — **still no Prima (bit5=32) or gated Prima**.
- Therefore **`Prima:EncodeMovie` still sees `PROP 0x0A = 0` during REC** in Test #58a/58b; **this is a strong missing-switch candidate** (bit5 direct or a new REC-gated bit e.g. bit9=512).
- `SensorDriver` (`0xE0BFC8F8`/`0xE0BFCE0C`) likewise reads PROP 0x0A into `sp+0x64`/`r7`; further use still needs trace.
- **Do NOT enable bit5 direct without review** (LV-idle risk like J314); prefer a **REC-gated Prima bit** in the same `crm_in_rec_crm()` style.

### Pha B next
1. Trace `0xE0C9E348` `sp+0x50` consumers -> ISP MainRaw DMA registers.
2. Trace `0xE08E232A`/`0xE08E9B92` callers to map `job+0x1c0` to DMA path.
3. Finish `0xE0BFC8F8`/`0xE0BFCE0C` (`sp+0x64`/`r7` usage) and confirm whether REC-gated Prima bit5/9 is required before Test #59.

---

## §2.2 Round 25 additions

### B1-3: `sp+0x98` -> `sp+0x50` copied, then `0xE0CA315A`
- `0xE0C9E5E2: ldrd r0,r1,[sp,#0x98]` -> `0xE0C9E5E6: strd r0,r1,[sp,#0x50]`;
  `0xE0C9E5EA/EE: [sp,#0xa0] -> [sp,#0x58]`; `0xE0C9E5F2/F6: [sp,#0xa8] -> [sp,#0x60]`.
- `0xE0C9E5FA: add r0,sp,#0x10; 0xE0C9E5FC: bl 0xE0CA315A`.
- `0xE0C9E600..0xE0C9E61C`: `0xE0C9710E`, `0xE0C9671C`, `0xE0C9716E`, `0xE0C9F53C`, `0xE0CA4366`.
- No direct `[sp,#0x50]` read in the tail; likely the `sp+0x10` structure passed to `0xE0CA315A` carries the address (or `0xE0CA315A` consumes job fields written earlier). Next: disasm `0xE0CA315A` + trace `sp+0x10` construction.

### B3-2: `Prima:EncodeMovie` PROP0A==1 branch confirmed
- `0xE01536D0`: reads PROP0A; `0xE01536EE: cmp r5,#1; bne 0xE015371E`.
- `0xE01536F2..`: RAW-movie branch; `0xE01536F2: ldr r0,[r4,#0x40]; ldr.w r1,[r4,#0x18c]; cmp r0,#0; ...`.
- Current p0a masks:
  - #58a `134` = 6+128 (no 32/512).
  - #58b `390` = 6+128+256 (no 32/512).
  => **Prima `PROP0A` still 0** in both tests; **candidate missing switch = REC-gated Prima bit** (e.g. new bit9=512) to make `0xE01536E0` take the `PROP0A==1` branch.

### A1-4 / state 4
- `0xE05AF35E` scans frame table matching `(r2,r3)`; `0xE05AF3A6` handles arriving frame; neither found writing `arr[i].state = 4` yet.
- `BY st=422243` at Test #57e remains an observed state-4 write from an unidentified callback (likely CRX writer/`AlgsEncCompCBR` tail) — still open.

### Pha B next
- `0xE0CA315A` / `sp+0x10` (B1).
- `0xE0BFC8F8`/`0xE0BFCE0C` consumers (`sp+0x64`/`r7`) (B3).
- B4 `I2iDmac` input layout.

---

## §2.3 Round 26 additions

### B1-4: `0xE0CA315A` job builder & `job+0x40`
- `0xE0C9E5FA: add r0,sp,#0x10; bl 0xE0CA315A`: `sp+0x10` is the **job struct** (base at `sp+0x10`).
- `sp+0x50` (copied from `sp+0x98` buffer address) = **`job + 0x40`**.
- `0xE0CA315A`: pushes `r4=r0`; reads `[job+4]` (type); if type==2 special; calls **`0xE0CA1E3A`** (job builder) on `r0=job`.
- `0xE0CA1E3A` writes job fields: `+0x188` (`0xE0CA1E70`), `+0x18C` (`0xE0CA1E86`), `+0x1C0` (`0xE0CA1F22`), `+0x1C4` (`0xE0CA1F36`), `+0x1C8`/`+0x1CC` (`0xE0CA1F3E/F44`), `+0x30C` (`0xE0CA214C`) — **does not write `job+0x40`**.
- So **`job+0x40` is the buffer address field** populated by `0xE0C9E5E6`; its consumer must be a **later/other** job consumer (not `0xE0CA1E3A` itself). Next: scan `0xE08E0000..0xE0CAFFFF` for `[rX,#0x40]` readers with job base, especially PathDriver/SensorDriver/ISP DMA.

### B3-3: SensorDriver stores PROP0A into `[sensor_ctx+0x508]`
- `0xE0BFC8F8..0xE0BFC91A`: reads PROP0A (`0xE0845C3A`/`0xE08519EE`) -> stores pointer in `sp+0x64`.
- `0xE0BFCC86: ldr r0,[sp,#0x64]; cbz; ldr r0,[r0]; str.w r0,[r4,#0x508]` -> **SensorDriver context field `+0x508` = value of PROP0A**.
- `0xE0BFCC7C: [sp+0x68]` -> `[r4+0x4f8]`; `0xE0BFCC90: [sp+0x60]` -> `[r8+0x1cc]`; multiple PROP/property values mapped into sensor ctx.
- `p0a_mask` #58b=390 includes bit8 (gated SensorDriver), so SensorDriver should see 1; **Prima (bit5/32) still not included**, so `0xE01536E0` still takes `PROP0A!=1` branch (`0xE015371E`).
- Next B3: trace `[sensor_ctx+0x508]` readers and `0xE0BFCE0C` (`r7`), and confirm whether `Prima` bit5/bit9 is required for the 12-bit MainRaw path.

### Still open
- A1-4: state 4 writer / state 1 release.
- A2-5: normal REC vs testUnitRecord path.
- A3-6: `ENCDRWRAP_StartupEncoder` indirect caller, `[edw+4]=3`, CRaw clock.
- B1: consumer of `job+0x40`; B2: `job+0x1c0` callers; B3: `[sensor_ctx+0x508]`; B4: I2iDmac.

---

## §2.4 Round 27 additions (eliminations)

- `0xE0CA19D8` called from `0xE0CA1E4E` (`ldr r0,[r4]`) is a **zero-initializer/memset** (writes zeros to `[r0+0..0x58]`), not a job consumer; `job+0x40` is not consumed inside `0xE0CA1E3A`/`0xE0CA315A`.
- `0xE08E99A0: ldrd r0,r1,[r4,#0x40]` is surrounded by log setup (`movw r0,#0x2b0` + `subw r3,pc,...` + `str r0,[sp]` + `bl 0xE0756B0C`), i.e. **log/format call**, not DMA.
- `0xE05AF926` (`AlgsEncCompCBR`) and `0xE05B0950` (`I:%llx` handler) contain **no `movs #4` / `str ... lsl #3` state-write**; state-4 writer is not in either; still open.
- `0xE0C9E348` job struct: `0xE0CA315A` -> `0xE0CA1E3A`; `0xE0CA1E3A` zero-init/field writes only; `job+0x40` (buffer addr) consumer not inside builder.
- Confirmed strongest front-end lead remains **Prima bit5/bit9 missing** (`PROP0A` for `0xE01536E0`).

---

## §1.2 Round 28 — A3 upstream `CreateSC` / `MovWriter`
- Strings:
  - `ENCDRWRAP_StartupEncoder [%lx][%lx][%lx]` at `0xE05B0778`; function `0xE05B069E`.
  - `CreateSC /%s` at `0xE0557831`; `CreateSC` at `0xE0852C9C`.
  - `MovWriter_1` / `MovWriter_2` at `0xE22EE970`/`0xE22EE97C`; literal ref at `0xE231CB74`.
- `0xE05B069E` (`ENCDRWRAP_StartupEncoder`) has **no direct BL caller and no literal code pointer** in the ROM image; invocation is indirect.
- `0xE05B07B0` inside `0xE05B069E` calls `0xE05B0B60`, which requires **`[edw+4] == 3`** for `ALGSMGR_PrepareEncode`.
- Observation from tests: Test #57b had `gMovWriter_1 CreateSC` + `crxuInitializeCrxLibParam` + `algsmgrPrepareEncode`; Test #57e/58b did not show these in the last `C:` window. `CreateSC`/`MovWriter` is therefore a **strong upstream candidate** for why `ENCDRWRAP_StartupEncoder` (and `PrepareEncode`) never runs.
- Still open: find `CreateSC` function body/callers (around `0xE055...` / `0xE0852C9C` string refs) and its connection to `0xE05B069E`; verify whether `CreateSC` actually ran earlier in #57e (DM ring 600 may have rolled it out).

## §3 Proposed Test #59 (design only; NOT executed; requires review)
Prerequisite: user approval after Pha A/B. No code change in this round.
- **#59a (front-end candidate):** add a **REC-gated Prima bit** (new mask bit, e.g. bit9=512) so `[edw+4]`/`PROP 0x0A` is 1 for `Prima:EncodeMovie 0xE01536E0` only during CRM REC; keep LV idle off. Expected if this is the missing front-end switch: `[job+0x508]`/Prima branch changes and `B0/B1` stop being all `FF`.
- **#59b (back-end candidate):** add HUD `E4=[edw+4]` + counters for `StartupEncoder`/`PrepareEncode`/`StartEncode`; if `E4 != 3` or `StartupEncoder` absent, force/trigger the `CreateSC`/`ENCDRWRAP_StartupEncoder` path before `GetRawMovieBuffer`. Expected: `CRW != 0`, `ec>0`, `bw>0`, no `bayer full`.
- Checklist unchanged: addr%4, verify OLD from `gang100.bin`, build 0 warning, md5 match, SYM_OK, one change per test, `arm=0/lv_stop=0`.

---

## §2.5 Round 29 eliminations (static only)

- `CreateSC` strings (`0xE0557831`, `0xE0852C9C`): no `ADR`/`LDR literal` reference found in the ROM image by simple 16-bit ADR / literal-pool scans; references are likely wide-ADR/relative or through a data table/callback. **`CreateSC -> ENCDRWRAP_StartupEncoder 0xE05B069E` link remains open** (C: log evidence only: #57b has CreateSC/algsmgrPrepareEncode, #57e/58b do not).
- State-4 write: raw pattern scan in `0xE05A0000..0xE05C0000` for `movs rN,#4` followed within 60 bytes by `str ..., lsl #3` found **no match**. `BY st=422243` writer is not a simple immediate-4 store in that region; could be `strb`/computed value/callback. Still open.
- State-1 release: same; not found as simple immediate store; still open.
- No change to code/build/card/QEMU.

---

## §1.3 Round 30 — exact back-end gate at `0xE05B0BA6` (static verified)

Bytes in `gang100.bin`:
- `0xE05B0BA4: 68 68` = `ldr r0,[r5,#4]`  (`r5 = edw`)
- **`0xE05B0BA6: 03 28` = `cmp r0,#3`**
- `0xE05B0BA8: 0e d1` = `bne 0xE05B0BC8`

Flow in `0xE05B0B60`:
- if `[edw+4] == 3` -> fall through to `0xE05B0BAA...` -> `ALGSMGR_PrepareEncode` call at `0xE05B0BB0`;
- if `[edw+4] != 3` -> `bne 0xE05B0BC8` -> **PrepareEncode skipped**.

Consequence:
- `0xE05CEBCE` treats EDW types **2 and 3** both as CRM getter (`0xE05B08CC`); type 2 is sufficient for `I:%llx`/`bayer full`.
- But `0xE05B0B60` requires **type == 3** for `ALGSMGR_PrepareEncode`; so if Test #57e/58b EDW type is **2** (or `0xE05B0B60` was not invoked at all), `PrepareEncode` never runs -> `al=0`, `CRW=0`.
- Candidate minimal static patch (NOT applied): `0xE05B0BA6` `03 28` -> `02 28` (`cmp r0,#2`), letting type-2 EDW enter `PrepareEncode`.
- But first must distinguish:
  (a) `[edw+4] == 2` and `0xE05B0B60` ran -> cmp patch is enough;
  (b) `[edw+4] == 3` but `0xE05B0B60` never ran (StartupEncoder/CreateSC absent) -> need trigger startup, not cmp patch;
  (c) `[edw+4] == 0/1` -> wrong encoder type, more upstream.
- Proposed Test #59a (design only): HUD `E4=[edw+4]` + counters for `0xE05B069E` (`StartupEncoder`), `0xE05B0B60`, `PrepareEncode`; then, if `E4==2` and `0xE05B0B60` hit, apply `0xE05B0BA6` cmp #3->#2 (verify OLD bytes at runtime) and check `al>0`, `CRW!=0`, `ec>0`, `bw>0`.

---

## §1.4 Round 31 — important correction: `s0/s1=0` (#57e) is likely `bayer full`, not MVR getter failure

Evidence from `analysis/CRM_STATUS_AND_PLAN.md`:
- Test #57c (`sr_bypass=1`, `BY st=222222`, `bf=0`):
  `LV ... s0=442:1A867200 s1=441:19492400` -> **s0/s1 addresses valid**.
- Test #57e (`sr_probe=1`):
  `BY st=422243`, `bf=2`, `gb=1`, `id=5` (`I:%llx` x5), `s0=511:00000000`, `s1=510:00000000`.

Implication:
- `s0/s1=0` in #57e is **not necessarily** `MVR_GetInputBufferCRM`/EDW-type failure; when 3 buffers are held in **state 4 (0,4) / state 3 (5)** and `bf=2` (`bayer full`), `GetRawMovieBuffer` for frames 510/511 can return 0 because **no free Pool 10 buffer**, then `StartRawEncode` sees address 0 -> `error StartRawEncode`.
- **State-4 writer and state-1 release are therefore the critical back-end link**; EDW type/StartupEncoder (`[edw+4]==3`, `ALGSMGR_PrepareEncode`) remains a second strong candidate because `al=0, ec=0, bw=0, CRW=0`.
- The earlier hypothesis (B/A) that `s0/s1=0` was primarily `MVR_GetInputBufferCRM` failure is downgraded: it is likely a consequence of buffers stuck in state 4/3.
- Next static priority: find writer of `arr[i].state = 4` and release `state = 1` (callback CRX writer / `BufferWriteCompleteCBR` tail / `AlgsEncCompCBR` tail); if `state4` is set before `ALGSMGR_StartEncode` and never released, that also explains `bf=2`/`s0/s1=0`/`StartRawEncode error`.

---

## §1.5 Round 32 — state writes located (partial table)

Scan of functions in `0xE05A0000..0xE05C0000` for `str ... lsl #3` to `[work+0x48]` (Bayer array):

| state | writer | context |
|---|---|---|
| 1 | `0xE05AF0B8` (`movs r0,#1`) | inside function `0xE05AEEFA` (state-1 release / write complete) |
| 1 | `0xE05AF2CA` (`movs r0,#1`) | same function, second release branch |
| 2 | `0xE05AFE12` (`movs r0,#2`) | inside `AlgsEncCompCBR` (`0xE05AF926`..) — **after encode completion, slot returns to state 2** |
| 3 | `0xE05B03E8/03EC` (`movs r0,#3`) | inside `0xE05B016A` — frame queued |
| 4 | **not found** | `BY st=422243` writer still open |

Notes:
- `0xE05AF226` writes `0x64`; `0xE05AF242`/`0xE05AF2E2`/`0xE05AF30A` write `lr`/address values, not state 1/2/3/4.
- State-4 is not written by any `str ... lsl #3` in the scanned region; likely written via a precomputed offset or `strb`, or in a different callback.
- `0xE05AEEFA` function (state-1 release) is the next function to identify (likely `BufferWriteCompleteCBR`/CRX write-complete path); `state 2` release is at `AlgsEncCompCBR` (`0xE05AFE12`).

Implication:
- `bf=2` / `s0/s1=0` at Test #57e means some slots are in state 4/3; state-2 release at `AlgsEncCompCBR` only runs if encode completes; state-4 writer must be identified to know what holds slots before `ALGSMGR_StartEncode`.
- Still open: `arr[i].state = 4` writer; state-1 release caller path (`0xE05AEEFA`); `[edw+4]==3`/StartupEncoder; Prima bit9.

---

## §1.6 Round 33 — state-1 release is on the CRXRel path

Strings around `0xE05AEEFA`/`0xE05AF0B8` (`EncDrvWrapperRaw.c`):
- `ENCDRWRAP_GetInputBuffer` `0xE05AE6E4`; `GetInputBuffer NULL` `0xE05AE704`; `ENCDRWRAP_GetInputBuffer NULL %d` `0xE05AE718`; `ReleaseInputBuffer NULL !` `0xE05AE73C`.
- `ENCDRWRAP_FreeEncodeData` `0xE05AEB7C`; `encdrwrapH26XEmptyStream` `0xE05AED14`.
- `CRXRel (%llx %llx)(%llx %llx) [%d]` `0xE05AF1B4`; `CRXRel %lld %d` `0xE05AF210`; `CRXRel C/L/F` `0xE05AF65C/680/6A4`; `CRXGetState` `0xE05AF700`; `StateTable` `0xE05AF734`; `BufferWriteCompleteCBR : ...` `0xE05AF760`; `Usage Algs:%d Jpeg:%d` `0xE05AF7A0`.

Interpretation:
- Function `0xE05AEEFA` (state-1 writes at `0xE05AF0B8` and `0xE05AF2CA`) is in the **CRXRel / buffer-release** area; not `BufferWriteCompleteCBR` (string `0xE05AF760` is later, around `0xE05AF518`/`0xE05AF6D0`).
- `0xE05AFE12` (`AlgsEncCompCBR`) sets state **2** after encode completion.
- `0xE05B03EC` (`0xE05B016A`) sets state **3** on frame queue.
- State 4: still not located; neither `str ... lsl #3` immediate-4 nor `0xE05AEEFA`/`AlgsEncCompCBR` contains it.

Revises A1-4 priority:
1. Identify `0xE05AEEFA` via CRXRel log call (`0xE05AF1B4`/`0xE05AF210` xref) and its callers.
2. State 4 likely set on the **CRX/Algs queue** path before `AlgsEncCompCBR`; search non-`lsl #3` stores to `arr` (precomputed `56*i` offset/`strb`) in `0xE05A0000..0xE05C0000`.

---

## §1.7 Round 34 — negative results
- Searched all functions in `0xE05A0000..0xE05C0000` for arr writes via base loaded from `[work+0x48]` (non-`lsl #3`) with `str`/`strb`/`strh`: no state-4 writer surfaced.
- `AlgsEncCompCBR` (`0xE05AF926`) has no `strb`/`strh`/`movs #4` state write; only `0xE05AFE12` (`state 2`).
- Therefore `BY st=422243` state-4 writer is likely in a different callback/region or uses a fully precomputed pointer; static search from the EncDrvWrapperRaw side is saturated.
- Recommendation: stop blind static for state-4; move to **instrumented Test #59a** (HUD E4 + counters for StartupEncoder/PrepareEncode/state-4; then cmp patch / Prima gated bit depending on readings).

---

## §1.8 Round 35 — CRaw core / CRX API map (strings)

Strings found (base `0xE0000000`):
- CRX wrapper / raw params:
  - `crxwInitializeCrxLibParam %d %d` `0xE0695718`
  - `RawWidth[%d] RawHeight[%d] dwCrxLibFrameRate[%d]` `0xE0695748`, also `0xE0663F14`
  - `InitializeCrxLibParam %d %d %d` `0xE0663EE4`
- CRaw core (`CRaw/AHD/CRaw*.c`, `CRaw/ALD/AlgsRcApi.c`):
  - `CRawInit` `0xE219F3E4`; `CRawTerminate` `0xE219F3F0`; `CRawChangeMode` `0xE219F400`; `CRawBitNum` `0xE2301F2A`
  - `CRawDirectEncInit` `0xE1D18F20`; `CRawDirectEncSetParam` `0xE1D191E8`; `CRawDirectEncStart` `0xE1D1269C`/`0xE1D19F24`
  - `CRawSSInit` `0xE1D1283C`; `CRawSSTaskTopExeEnc` `0xE1D128FC`; `CRawSSTaskTopResultEnc` `0xE1D1291C`
  - `CRawDirectEncInit BitDepth < 8 ERR` `0xE1D190D4`; `CRawDirectEncInit TileWidth/TileHeight ERR` `0xE1D190F8/0xE1D1911C`
- `CRaw` region `0xE088xxxx` (`CRaw.c`, `CRawCRX.c`, `CRawEnc.c`, `CRawResource.c`, `CRawInternal.c`); `0xE08D1F60` `CRawCRX1.c`; `0xE08D2A18` `CRawCRX2.c`.
- `0xE1D1xxxx` is the Sitter/CRaw fw blob (`SITTER fw start 0xE1D11ECC`); `0xE219F3E4` is a CRaw API/function table pointer; `0xE1D11ECC` version `0xD2710074` area.

Next (A3):
- Trace callers of `CRawChangeMode` / `CRawInit` / `CRawSSInit` / `CRawDirectEncStart`; determine whether the ARM side ever calls `CRawChangeMode`/`CRawInit` during our Test #57e/58b sequence.
- Map `SITTER ALGS : ChangeMode to S` (`0xE1D18580`) to `CRawChangeMode` and check its required mode/state.
- B4: `crxwInitializeCrxLibParam 0xE0695718` / `RawWidth` `0xE0695748` get actual raw format (width/height/bit-depth/tile) for I2iDmac fallback comparison.

---

## §1.9 Round 36 — CRaw API pointer / raw-format xref scan

- `0xE219F3E4` (`CRawInit` table entry) has **one literal reference: `0xE088D684`** (in `CRaw.c` region `0xE088...`); `0xE219F3F0`/`0xE219F400`/`0xE1D1283C`/`0xE1D19F24` have **no literal refs** in the ROM image.
- `0xE088D684` sits in a data/literal area (near `0xE088D660` data), so CRaw API invocation is through the Sitter/CRaw table, not direct ARM BL.
- `crxwInitializeCrxLibParam` (`0xE0695718`) / `RawWidth` (`0xE0695748`) strings have **no direct 4-byte literal refs** either (likely ADR/relative; not resolved in this pass).
- A3 remains: trace CRaw table caller from `0xE088...` / Sitter fw; B4 raw format still needs ADR xref of `0xE0695718` or reading `crxwInitializeCrxLibParam` args at runtime.

---

## §2.6 Round 38 — soi `0xE0AB572A`: KHÔNG phải sensor mode CRM (IRNAVI)

- `0xE0AB572A` **chỉ có 1 caller: `0xE0BDC2C2`** (`BL`; không literal).
- Function `0xE0AB572A` nằm trong vùng **`Prima::ImageRecoveryNavigator.c`** (`0xE0AB5398`; `IRNAVI_Initialize` `0xE0AB5458`), tail-call `0xE0AB5546`.
- Callee graph `0xE0AB5546` chỉ gọi:
  `0xE086C6C0` (memset), `0xE086C580` (getter), `0xE083709A`, `0xE08370F2`, `0xE0AB54F8`, `0xE0AB54BC`, `0xE0772638` — **không có hàm sensor/MMIO nào**.
- Tham số: `r1 = [sensor_ctx+0x508]` (PROP0A); `r2 = [sensor_ctx+0x500]`; `r3 = r6`; `r0` lấy từ `0xE0AD15C2`; `0xE0AB572A` `cmp r6,#2`, đọc `[r4+0x98]`. **Không ghi thanh ghi sensor, không đổi sensor readout mode.**

Chuỗi `0xE0BDC2B0` (context):
- Nằm vùng **`ModeChg`/LV movie header** (`0xE0BDB63C ModeChg Wait`, `0xE0BDB67C Retry ModeChange`, `0xE0BDBB24 LVNotifySelector`, `0xE0BDC498 pLvMovieHdrFrameParam`).
- `0xE0BDC2B0: cmp r0,#0xB` -> nếu mode 0xB: `bl 0xE0AD15C2` -> `r2=[+0x500]`, `r3=r6`, `r1=[+0x508]` -> `bl 0xE0AB572A` (IRNAVI).
- **Đây là đường high-level (movie header/IRNAVI), không phải lập trình sensor mode.**

`+0x508` refs:
- write: `0xE0BDB0FE` (`str.w r6,[r4,#0x508]`; cùng block `0xE0BDB0E0` ghi `+0x4fc/+0x500/+0x522/+0x524/+0x528/+0x52c` — frame-param setter), `0xE0BFCC8C` (PROP0A).
- read: `0xE0BCF898` (ldrh -> `[r1+0x14]`), `0xE0BD0998` (add address), `0xE0BDC2BE` (IRNAVI arg).
- **Không thấy ghi thanh ghi sensor.**

`Prima:EncodeMovie 0xE01536E0`:
- Vẫn chỉ là high-level: đọc PROP0A; `cmp r5,#1`; nếu ==1 -> `0xE01536F2`; không có sensor register trực tiếp trong đoạn đã soi.
- `p0a_mask` #58a=134 / #58b=390 không có bit5/bit9 -> Prima vẫn thấy `PROP0A=0`.

**Kết luận:** **Không có bằng chứng nào sensor đang ở mode CRM.** `PROP0A` trong SensorDriver/IRNAVI chỉ là cờ high-level; `0xE0AB572A` là IRNAVI, **không ghi sensor register**. Muốn xác nhận sensor mode CRM phải soi/lấp thanh ghi mode của sensor (không phải `0xE0AB572A`/`0xE01536E0`); hiện `B0/B1/B2 = FFFFFFFF` vẫn là bằng chứng ngược lại: **chưa có Bayer thật**.

---

## §2.7 Round 39 — ModeChg/SensorDriver map (chưa thấy sensor CRM mode)

- `ModeChg` strings: `0xE06846B4 "ModeChgAbort..."`, `0xE06846E8 "ModeChg %d -> 1"`, `0xE068478A "ModeChg 1 -> 2"`, `0xE0684720 "ModeChgStart fResModeChg:%d"`.
- Function chứa `0xE06845F8` (`push.w ...`): mode-change state machine, `r1` mode, `cmp r1,#9`, `tbb` jump table; constants `r6=0xc`, `sb=0x280`, `sl=0x1e0`. Không phải sensor register writer trực tiếp (dữ liệu jump table/state).
- SensorDriver files:
  - `SensorDriver.c` `0xE0BC34F7`; `SensorDriverState.c` `0xE0C68AD3`; `SensorDriverIF.c` `0xE0C96EA5`/`0xE0C97E91`; `SensorDriverCommon.c` `0xE0C9B3FF`/`0xE0C9B4C7`; `SensorDriver` `0xE0C9B4DC`.
- `PROP 0x0A` path đã soi (`0xE0AB572A` IRNAVI; `0xE0BDC2B0` ModeChg/LV movie header; `0xE0BFCC8C` store; `0xE0BCF898`/`0xE0BD0998`/`0xE0BDC2BE` read) **không ghi sensor register**.
- **Chưa tìm thấy** nơi sensor thực sự nhận mode CRM/RAW (sensor register/table). Cần soi `SensorDriverState.c` (`0xE0C68AD3`) / `ModeChg 0xE06845F8` / sensor I2C/register writer, hoặc đọc sensor mode register runtime.
- **Kết luận:** chưa có bằng chứng sensor đang gửi mode CRM; `B0/B1/B2=FF` vẫn là bằng chứng ngược lại.

---

## §2.8 — SensorDriverState: biến sensor mode thật (`SMode`) là `[0x1392BC + 0x10]`

- `SensorDriverState.c` `0xE0C68ACC`; log `EvDispatch State=%d Event=%d` `0xE0C68AAC`.
- Log `VSize:ESHUT(%d) NOP1(%d) NOP2(%d x %d) SMode(%d)` tại `0xE0C69BC4`; code log tại `0xE0C697FC`.
- Tại `0xE0C697E4`: `r5 = [0xE0C69BC0]` -> literal **`0x1392BC`** (global Sensor state struct);
  `r1 = [r5+0x10] - 1` -> chính là **`SMode`** truyền vào log.
- Literal refs tới `0x1392BC`: chỉ `0xE0C69BC0` (log) và `0xE0C6A06C` (đọc/khác); **không có writer trực tiếp bằng literal**.
- `0xE0C69C4C`: `SR CVOB(%d) NOP1(%d) NOP2(%d x %d) Mode(%d:%d)` (sensor readout/state debug; ref `0xE0C69AF8`).
- **Đây là chỗ thực sự cần đọc để xác nhận sensor mode CRM:** `*(uint32_t*)(0x1392BC + 0x10)` (`SMode`), không phải `PROP0A`/`0xE0AB572A`/IRNAVI.
- Chưa tìm thấy writer của `SMode` bằng static (chỉ 2 literal refs; còn lại qua con trỏ/event); cần runtime đọc `SMode` hoặc trace `SensorDriverState` event.

---

## §2.9 — `SMode` writer vẫn chưa thấy; `0xE0C6A06C` chỉ là data/jump table

- `0x1392BC` literal refs: `0xE0C69BC0` (SMode log) và `0xE0C6A06C`.
- `0xE0C6A06C` nằm trong **data/jump table** (disasm quanh đây là dữ liệu, không phải code); không phải writer.
- Function gần đó: `0xE0C69F66` (`push.w ...`) là init/state-setup của `SensorDriverState`; writes `[r7+0x20]`, `[r7+0x24]`, `[r7+0x30]` (không phải `+0x10`), gọi `0xE0CAB7E0/A840/A89A/A8F4/A974`, `0xE0CAAEAA`, `0xE0BF6402`, `0xE0CAAEE4`, `0xE0CAB094`...
- Chưa tìm được chỗ ghi `[0x1392BC+0x10]` (`SMode`) bằng static; `SMode` cần đọc/ghi runtime hoặc trace event `SensorDriverState`.

---

## §2.10 — `SMode` writer chưa lộ; `r7=0x16030` (không phải 0x1392BC)

- `0xE0C69F66` (`SensorDriverState` init):
  - `0xE0C69F7C: ldr r7,[pc,#0xf0]` -> literal `0xE0C6A070 = 0x16030` (global khác, không phải `0x1392BC`).
  - writes `[r7+0x20]`, `[r7+0x24]`, `[r7+0x30]` (struct `0x16030`), calls `0xE0CAB7E0/A840/A89A/A8F4/A974`, `0xE0CAAEAA`, `0xE0BF6402`, `0xE0CAAEE4`, `0xE0CAB094`.
- `0xE0CAB7E0`: `movs r0,#0x10; bl 0xE084542C`; `subs r0,#0x20; bl 0xE0797CEA`; `str 0,[r1]` — property/init helper, **không ghi `[0x1392BC+0x10]`**.
- `0x1392BC` literal refs vẫn chỉ `0xE0C69BC0` (SMode log) + `0xE0C6A06C` (data/jump table). `SMode` writer vẫn **chưa tìm thấy**.
- Chưa có xác nhận sensor mode CRM; `B0/B1/B2=FF` vẫn là bằng chứng ngược lại.

---

## §2.11 — Các helper `SensorDriverState` đã soi: không ghi `SMode`

- `0xE0BF6402`: getter đơn giản (`ldr r0,[pc,#0x144]; ldr r0,[r0,#0x1c]; bx lr`); **không ghi**.
- `0xE0CAAEE4`: handshake/bit-clear loop (`ldrh [r5+2]`, `bic`, so sánh) — **không ghi `0x1392BC+0x10`**.
- `0xE0CAB094`: state/table lookup (`r4=[pc,#0x148]`, `ldrh`, index `*12`, `ldr`, `cmp #1`) — **không ghi**.
- `0xE0CAB7E0`: property/init (`movs r0,#0x10; bl 0xE084542C`; `subs #0x20; bl 0xE0797CEA`; `str 0,[r1]`) — **không ghi**.
- `0xE0C69F66` chỉ ghi `[0x16030+0x20/+0x24/+0x30]`.
- **Kết luận:** `SMode` (`[0x1392BC+0x10]`) writer vẫn chưa lộ; cần trace event/writer trực tiếp hoặc đọc runtime. Chưa xác nhận sensor CRM mode; `B0/B1/B2=FF`.

---

## §2.12 — Store `[+0x10]` ở SensorDriverState là `0x16030`, KHÔNG phải `0x1392BC`

- `0xE0C68C34: ldr.w r8,[pc,#0x2e0]` -> literal `0xE0C68F18 = 0x16030`.
- `0xE0C68C3C: str r1,[r8,#8]`; **`0xE0C68C40: str r1,[r8,#0x10]`** -> ghi `[0x16030+0x10]`, không phải `[0x1392BC+0x10]` (`SMode`).
- `0xE0C69F66` cũng dùng `r7=0x16030`; ⇒ `0x16030` là global `SensorDriverState` (state riêng), còn `0x1392BC` (SMode) là object khác.
- `0xE0C68CC8`/`0xE0C68E02` cũng nằm trong vùng store `[+0x10]` của các struct khác; chưa chứng minh là `SMode`.
- **SMode writer vẫn chưa tìm thấy**; chưa xác nhận sensor CRM mode; `B0/B1/B2=FF`.

---

## §2.13 — `0xE0C69F66` đọc `[r4+0x10]` (SMode), không ghi

- `0xE0C69F66` (`SensorDriverState` init/event): `r4 = r0`, `r5 = r1`, `r7 = [0xE0C6A070] = 0x16030`.
- `0xE0C69FD0: ldr r0,[r4,#0x10]; cmp r0,#0; beq 0xE0C6A068`: đọc field `+0x10`; nếu khác 0 đi nhánh assert/error (`0xE0C69FD6...`); nếu =0 mới tiếp.
- Nhiều khả năng `r4` là object `0x1392BC` (nơi có `SMode` +0x10); nhưng `0xE0C69F66` chỉ **đọc**, không ghi `+0x10`.
- `0xE0C69F66` không có caller BL/B.W trực tiếp trong vùng `0xE0C60000..0xE0C70000` (gọi gián tiếp).
- **SMode writer vẫn chưa tìm thấy**; chưa xác nhận sensor mode CRM; `B0/B1/B2=FF`.

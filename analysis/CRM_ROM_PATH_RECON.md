# CRM (Cinema RAW Light) on EOS R8 1.5.0: ROM reconstruction of the record path

> NOTE (2026-12-20): sections 5.3-5.4 ("job kind 3 = raw job") and the M+4 / PROP 0x0A meanings are superseded by CRM_BAYER_MODE_DEEP_DIG.md (v2.1), which tags every claim [V]/[I]/[U] and closes U2 & U8.

Date: 2026-12-20. Scope: static only (no code, card or QEMU change).
ROM: `qemu_model/flash/gang100.bin`, base `0xE0000000`, Thumb-2.
Method: `objdump -D -b binary -marm -Mforce-thumb --adjust-vma=0xE0000000`, plus a full-ROM
xref index (every Thumb-2 `BL`/`BLX`/`B.W` and every aligned 32-bit literal in `0xE0000000..0xE2400000`).
Run logs cross-checked: `analysis/runs/run4..run54` (DM dumps, Canon `log0NN.log`).

Labels: **[ROM]** = read directly from instructions/data at the cited address.
**[LOG]** = seen in a real camera log. **[INF]** = inference; reason given. **[OPEN]** = not resolved.

---

## 0. Answer in one page

| Question | Answer | Evidence |
|---|---|---|
| Does the camera enter the CRM record path? | **Yes.** MovieRecorder selects container CRM, codec 13/15, creates EDW type 3. | §2, [ROM]+[LOG] |
| Does the CRM encoder back-end get set up? | **Yes, up to `ALGSMGR_PrepareEncode`.** | §3, [ROM]+[LOG] run19-42, run51 |
| Is the `cmp r0,#3` gate at `0xE05B0BA6` a blocker? | **No.** EDW type is already 3. Patching it to `#2` is pointless. | §3.3 |
| Does any frame reach the CRaw codec? | **No.** In stock state, `GetRawMovieMainAddr` returns 0. When `crm_exp` forces `rawflag` + `PROP 0x0A` (Tests #55, #57c, #57e), Pool 10 addresses **do** reach `EncDrvWrapperRaw`, but their contents remain `0xFFFFFFFF` (no Bayer DMA). | §4, v2.1 §1.2 |
| Does the sensor/ISP write Bayer into the CRM buffers? | **Not yet.** `Gmt row[2] + 0x6C` (`isRawMovieSize`, set by `0xE071B532` when `MovieSize == 10`) drives ISP `[job + 0x1C0]` and `[job + 0x2A8]`. Note: `M+0x50 == 2` / job kind 3 is **RAW burst**, not CRM. | v2.1 §2.1 |
| Is there a dedicated "CRM sensor mode" in R8 ROM? | **No separate CMOS readout table found for `MovieSize == 10` [V].** All 4 ROM readers are enumerated in v2.1 §2.1 (`0xE071B532` → `M+0x6C`, `0xE0A9D6E2`, `0xE0A9E12A`, `0xE09EA3D8`). Read-only `crm_bp` probe is implemented in `crm_exp.c`. | v2.1 §2.1, §8 |

The previous trace (`CRM_DEEP_TRACE.md`) got the addresses mostly right, but four of its conclusions are wrong
(§8). The most important correction: the missing piece is on the **front-end mode record**, not on the EDW type.

---

## 1. Object map

| Object | Where it lives | Key fields |
|---|---|---|
| MVR context (`mvr`) | MovieRecorder; `r4` in `mvrRecStart` | `+0x3CC` codec id; `+0x267C` current EDW handle; `+0x2A8` container (row kind) |
| EDW (EncDrvWrapper) | allocated by `0xE05CF0FE`, 0x120-byte param copied in | `+4` **type** (0..4); `+0x128` started flag; `+0x2F000+0xF3C` = `work` (Bayer slot array at `work+0x48`) |
| Bayer slot array | `work+0x48`, element stride 56 B | `+0` state, `+0x10/+0x18` frame id/time, `+0x28/+0x40` buffer address pairs |
| ImgSche mode record `M` | `0xE0773890(1)` | `M[0]`, `M+4`, `M+0x50`, `M+0x6C` (see §5) |
| ImgSche job param `P` | stack block 0x58 B in `0xE0C9E348`, built from template | `P+4` job kind, `P+0x50` raw buffer address |
| ImgSche job | `P[0]` | `+0x188..+0x1D0` flags, `+0x1C4` = `M[0]==1`, `+0x168` engine handle |

---

## 2. Stage A: MovieRecorder picks CRM

### 2.1 SetIns: container to codec id

`0xE07B7F58` reads the record row kind `[r4+0x2A8]` and writes the codec id `[r5+0x3CC]` **[ROM]**:

```
e07b7f58: ldr.w r3,[r4,#0x2a8]      ; row kind (crm_exp writes this byte in RAM)
e07b7f60: cmp r3,#1 ; beq MP4        ; "SetIns MP4 %d %d %d"     -> codec 5/7/8/..
e07b7f64: cmp r3,#4 ; beq MXF        ; "SetIns MXF %d %d %d"
e07b7f68: cmp r3,#3 ; beq CRM        ; "SetIns CRM %d %d %d"  @0xE07B8290
e07b7f74: cmp r3,#5 ; beq WAVE       ; "SetIns WAVE" -> codec 16
default:  "SetIns STREAMING" -> codec 9
CRM branch:
e07b8122: ldr r0,[sp,#0x20] ; cbz r0 -> 0xe07b816c
e07b8126: movs r0,#13                ; or #15 at 0xe07b816c
e07b812c: str.w r0,[r5,#0x3cc]
```

[LOG] run42 `log025.log`: `SetIns CRM 3 2500 5`.

### 2.2 mvrRecStart: codec id to EDW type

In `mvrRecStart` (function around `0xE053B600..0xE053BC40`) **[ROM]**:

```
e053b780: ldr.w r0,[r4,#0x3cc]
e053b788: cmp r0,#13 ; beq 0xe053b7cc     ; CRM
e053b78c: cmp r0,#15 ; beq 0xe053b7cc     ; CRM
e053b790: cmp r0,#10 ; beq 0xe053b814     ; CR3
e053b794: cmp r0,#11 ; beq 0xe053b814     ; CR3
...
e053b7d0: adr r2,"mvrRecStart CRM"        ; @0xE053B904
e053b7d6: movs r0,#3
e053b7d8: str  r0,[sp,#0x254]             ; EDW param+4 = 3
e053b81e: str.w fp,[sp,#0x254]            ; CR3: fp=2 (set at 0xe053b762)
e053b988/98c: str r7|r6,[sp,#0x254]       ; MP4/HEVC: r6/r7 by width>=7680 or [r4+0x380]
```

EDW creation **[ROM]**: `0xE053BBAE bl 0xE05CF0FE` with `r0 = sp+0x250`. `0xE05CF0FE` allocates the EDW and
`memcpy`s the 0x120-byte param into it (`0xE05CF17C blx 0xE086C580`, length `0x120`), so **`edw+4 = param+4 = 3`**.
It is created only if `[r4+0x7C0]==0` and `[r4+0x6D0]==0`; otherwise `mvrRecStart` reuses `[r4+0x6EC]`
and skips create/startup (`0xE053BB70..0xE053BB80`).

[LOG] run42: `mvrRecStart CRM`, `EDW Create [3,2500,0,5,1,48,12]`, `Bayer:Num=6 Size=0x16d4de0`.
`mvrRecStart CRM` appears in pre-test2, run2, run4..run28, run32..run37, run39..run42.

Other EDW creators (for completeness) **[ROM]**: `0xE05CF5A2` (template `0xE05D05D0`, type 0),
`0xE05CF62E` (inline, type 3), `0xE05CF67A` (template `0xE05D0584`, type 1), `0xE07B64C2` (type 4,
MovieRecorder; log `EDW Create [4,0,0,0,0,0,0]` right after the CRM EDW), `0xE097B53E`.

---

## 3. Stage B: EDW start-up and `ALGSMGR_PrepareEncode`

### 3.1 Dispatcher by type

`0xE05CEFDE` **[ROM]** (7 callers: `0xE053BBC4`, `0xE054102C`, `0xE05CF5C0`, `0xE05CF64C`, `0xE05CF698`,
`0xE07B64CE`, `0xE097B554`):

```
e05ceff8: ldr r0,[r4,#4] ; cmp r0,#5 ; bcs assert
e05ceffe: tbb [pc,r0]     ; table 03 03 08 08 0e
  type 0/1 -> e05cf00e b.w 0xe05adf78
  type 2/3 -> e05cf01a b.w 0xe05b069e   ; ENCDRWRAP_StartupEncoder
  type 4   -> e05cf024 b   0xe05cef24
```

### 3.2 StartupEncoder

`0xE05B069E` **[ROM]**: logs `ENCDRWRAP_StartupEncoder [%lx][%lx][%lx]` (`0xE05B0778`); if
`[edw+0x128]!=0` it returns; else (if arg `r1==0`) calls `0xE05AF472`, then **`bl 0xE05B0B60`**
(`0xE05B07B0`), then sets `[edw+0x128]=1`.

### 3.3 PrepareEncode gate

`0xE05B0B60` **[ROM]**:

```
e05b0b8a: bl 0xe0a2d02e                 ; ALGSMGR handle check (assert on fail)
e05b0ba4: ldr r0,[r5,#4]                ; edw type
e05b0ba6: cmp r0,#3
e05b0ba8: bne 0xe05b0bc8                ; skip
e05b0baa: ldr.w r0,[r4,#0xf3c] ; ldr r0,[r0,#0x1c]
e05b0bb0: bl 0xe0a2d946                 ; ALGSMGR_PrepareEncode (only caller in ROM)
```

The EDW is type 3 (§2.2), so this gate passes. [LOG] Canon ALGS log in run42:
`17740.915 [ALGS] algsmgrPrepareEncode 18`, 0.4 ms after `ENCDRWRAP_StartupEncoder [5][9c4][1]`.
`algsmgrPrepareEncode` appears in run19..run28, run32..run37, run39..run42, run51.
Later runs (quiet HUD, no DM dump) simply have no log to show it.

**Conclusion:** the "Test #59b: patch `cmp #3` to `#2`" idea in `CRM_DEEP_TRACE.md §1.3/§3` is moot.

A sibling type-3-only call: `0xE05B07BC` -> `cmp [r4+4],#3` -> `b.w 0xE0A2D78E` (ALGSMGR side, likely
stop/terminate) **[ROM]**.

---

## 4. Stage C: per-frame encode start

### 4.1 Call chain

```
mvrEncode                       0xE053E8C4   ; "mvrEncode %lld", "mvrEncode : ENCDRWRAP_StartEncode"
  (reached through a function-pointer table: literals at 0xE1383AAC, 0xE1383AB4, 0xE1383ADC)
  -> ENCDRWRAP_StartEncode     0xE05CE854   ; bl at 0xE053E8F2 with edw=[mvr+0x267C]
       ldr r0,[r4,#4]          ; type
       0/1 -> bl 0xE05AE096
       2/3 -> bl 0xE05B07E8    ; 0xE05CE8AC
  -> 0xE05B07E8: if [edw+0x110]!=0 b.w 0xE05B0CE0 else b.w 0xE05AF624
  -> 0xE05AF624 (edw_raw_do_start_encode)
  -> ALGSMGR_StartEncode       0xE0A2D0EC   ; bl at 0xE05AF904
```
All edges **[ROM]**. Other callers of `ENCDRWRAP_StartEncode`: `0xE05CECFE`, `0xE097C0CE`.
Other callers of `0xE05AF624`: `0xE05AFA3E` (inside `AlgsEncCompCBR`, i.e. the *next* frame after a
completion). Other callers of `ALGSMGR_StartEncode`: `0xE07B50CE` (MovieRecorder, `Algs StartEncRequest`),
tail-call at `0xE0C7AB9A`.

### 4.2 The gate that matters inside `0xE05AF624`

```
e05af630: bl 0xe05af35e ; r4 = frame/slot record (assert if NULL)
e05af64a: ldr.w r0,[r4,#0x84] ; cbz -> normal
e05af650: ldrd r0,r1,[r4,#0x40] ; orrs ; bne -> normal
e05af7bc: ldrd r0,r1,[r4,#0x28] ; orrs ; beq 0xe05af7d0
e05af7d0: ldr r3,[r5,#0x30] ; ... blx r3 ; b 0xe05af91e   ; callback, NO StartEncode
normal:
e05af7c8: ldr.w r0,[r6,#0xf2c] ; cbz -> bl 0xe05af3a6 (assert if fails)
e05af878: ldr r1,[r5,#4] ; cmp r1,#2 ; bne 0xe05af8f2   ; type-2-only extra fields (type 3 skips)
e05af904: bl 0xe0a2d0ec                                  ; ALGSMGR_StartEncode
```
`ALGSMGR_StartEncode` itself asserts if `[sb]==0` (Algs not initialised) and if `r1>3`, then allocates
0x70 B (`0xE0A2D124 movs r0,#0x70; bl 0xE086A0A0`) **[ROM]**.

**Meaning:** when the frame record has no buffer address (`+0x40` and `+0x28` both zero), the codec is
not started for that frame. With every Bayer slot full or the address 0, the CRaw core never runs, which
matches the HUD `al=0 ec=0 bw=0 CRW=0`.

---

## 5. Stage D: the front-end (ImgSche) and why Bayer never lands

### 5.1 Where the raw buffer is requested

ImgSche function `0xE0C9E348` builds the per-frame job. At `0xE0C9E4C6` it calls the
`GetRawMovieBuffer` wrapper `0xE0CA4044(ctx, out=sp+0x98)` (only caller) **[ROM]**.

### 5.2 The wrapper `0xE0CA4044`

```
e0ca404a: bl 0xe0773cbe          ; = [[0xE077408C]+0x14]  (ImgSche override/state word)
e0ca404e: and r0,#15 ; cmp r0,#4 ; beq -> return {0,0}
e0ca4058: bl 0xe0773e98(1)       ; mode-record sub-struct (+0x1CC)
e0ca405c: ldrh r0,[r0,#0x28] ; lsls #20 ; bpl ...     ; bit 11 set -> 0xe08e588a path
e0ca4070: bl 0xe0773890(1) ; bl 0xe0731028 ; cbz -> 0xe0ca40d8   ; GATE 1: M[0]==1   (crm_exp nops this cbz)
e0ca407c: bl 0xe0773e04(1) ; bl 0xe073103e ; cbz -> 0xe0ca40d8   ; GATE 2: PROP0A==1 (crm_exp nops this cbz)
e0ca4086: bl 0xe0774336 ; cbnz -> 0xe0ca40c0
e0ca408c..0ca40b6: build request (PROP 0x1B data +0x1460/+0x1464, 0x400), bl 0xe0a9e6de
e0ca40bc: bl 0xe0a9e8aa          ; RawMovie buffer API (MVR_GetInputBufferCRM side)
e0ca40c0: bl 0xe0a9ec0c
e0ca40c4: strd r0,r1,[r4]        ; out[0..7] = buffer address
e0ca40cc: strd 0,0,[r4,#8]
```
Helper semantics **[ROM]**:
- `0xE0731028(p)`: `return *p==1`. 23 callers.
- `0xE073103E(x)`: `return x==1`. 4 callers.
- `0xE0773E04(n)`: returns **property 0x0A of mode record `n`**:
  `bl 0xE0773866(n)` (handle) -> `bl 0xE0845BA2(h,10)` (key) -> `bl 0xE08519EE(10,key)` -> `ldr r0,[r0]`.
- `0xE0773890(n)`: returns the mode record struct `M` (`0xE0845ECC(handle)`), or a static override
  (`0xF590`) when `[0xF4DC]!=0`.

So both gates are **properties of the current LV mode record**, not of MovieRecorder.

### 5.3 The job kind decision (not touched by crm_exp)

Back in `0xE0C9E348` right after the wrapper **[ROM]**:

```
e0c9e3ba: bl 0xe073134a(M)       ; M+4 in {13,15,16} ?   (result used earlier in the function)
e0c9e4cc: bl 0xe0773890(1)
e0c9e4d0: bl 0xe0731382          ; return M+0x50 == 2
e0c9e4d4: cbz -> r5=1 ; else r5=3
e0c9e4f2: memcpy(P, template, 0x58)
e0c9e506: strd r0,r5,[sp,#0x10]  ; P+0 = ctx->slot ; P+4 = KIND (1 or 3)
e0c9e5e2: ldrd [sp,#0x98] -> strd [sp,#0x50]   ; P+0x40.. gets the raw buffer address
e0c9e5fc: bl 0xe0ca315a(P)       ; job builder
```

`0xE0CA315A` dispatches on `P+4` **[ROM]**:

```
kind 0 -> 0xe0774cc6 ? 0xe0ca25aa : 0xe0ca2256
kind 2 -> 0xe0ca2f12 ; 0xe0ca1822(P,1)
else (1 or 3) -> 0xe0ca1e3a(P,1) ; 0xe0ca1822(P,1)
then 0xe07745fc(job+0x324, job+0x328) ; b.w 0xe0c98b6e(job)
```

Inside `0xE0CA1E3A` **[ROM]**, the job flags are filled from `M`, not from the request:

```
e0ca1e70: str job+0x188 = f(M,...)          (0xe0731256)
e0ca1e86: str job+0x18c = f(...)            (0xe0731280)
e0ca1ea8: str job+0x190 ; job+0x194 = 1 ; job+0x198 = (kind!=2)
e0ca1f18: ldr r0,[M,#0x6c] ; job+0x1c0 = (M+0x6C == 1)
e0ca1f2e: bl 0xe0731028(M) ; str job+0x1c4      ; job+0x1C4 = (M[0]==1)
e0ca1f3e: job+0x1c8 = P[4..7] ; job+0x1cc = job+0x1d0 = 0
```

### 5.4 What this means for crm_exp **[INF]**

`crm_exp` makes ImgSche *ask* for a raw buffer (gates nopped, PROP 0x0A faked for the
`0xE0CA4080`/`0xE0CA13E8` callers with `p0a_mask=6`). But:

1. The job kind is `3` only if `M+0x50 == 2`; otherwise `1`. Nothing in `crm_exp` sets `M+0x50`.
2. The job's raw-movie flags (`job+0x1C0`, `+0x1C4`, the `M+4 in {13,15,16}` check) come from the same
   mode record `M`.
3. So in our runs the job is very likely built as a **normal LV/YUV job that happens to carry a raw
   buffer address**. The ISP has no reason to DMA Bayer into it. That explains, without any extra
   assumption: `B0/B1/B2 = FFFFFFFF`, slots fill up (`bayer full`, `BY st=422243`), later
   `GetRawMovieBuffer` returns 0 (`s0/s1=0`), and `0xE05AF624` skips `ALGSMGR_StartEncode` (§4.2).

Why the gates were not already open in 4K movie mode: gate 1 (`M[0]==1`) would be true in any movie mode
if `M[0]` meant "movie"; the fact that `crm_exp` had to nop it means `M[0]` is **not** set in our mode,
which supports reading `M[0]` as a raw-movie (or raw-capable) mode flag. **[INF]**

### 5.5 Where `M` comes from **[ROM]**, and what is still open

- ImgSche init `0xE07738AC`: `S = 0xE079ED7A()` (mode table descriptor) stored at `[0xF4C8+0x58]`;
  PROP 0x0F read; `0xE07738F8`: handle `h0 = 0xE0845A92(S,0)` stored at `[0xF4C8+0x60]`.
  `0xE0773866(n)` returns `[0xF4C8+0x60]` (n=0) or `[0xF4C8+0x64]` (n=1).
- `0xE0845ECC(h)` returns `T[4]` of `T = 0xE08459BC(h)`; `0xE0845BA2(h,id)` returns the per-property key
  `T[0x10+id*4]` (ids < 0x53, `0xFFFF` = absent).
- `0xE08519EE(id,key)` indexes a **RAM** property table at `[[0xE0851A10]+4] + id*16`.
  This table is filled at boot, so the R8's actual mode rows and their PROP 0x0A / `M+0x50` values cannot
  be listed from ROM code alone. **[OPEN]**
- The SensorDriver consumer that `crm_exp` labels "Sensor" (`0xE0BFCE0C` inside `0xE0BFCDF8`) copies
  PROP 0x0A into a descriptor `+0x10`, but `0xE0BFCDF8` has a single caller `0xE0C157B8` in
  `Prima::ShootPreDevelopPath.c` (still-image pre-develop). It is **not** the sensor readout path, so
  `p0a_mask` bit 16 does not switch the sensor. **[ROM]**

---

## 6. Bayer slot state machine (EDW side)

Element = 56 B at `work+0x48`; state at offset 0. Writers found **[ROM]**:

| State | Writer | Function | Meaning |
|---|---|---|---|
| 1 | `0xE05AF0B8`, `0xE05AF226` (r0=1 from `0xE05AF140`), `0xE05AF2CA` | `0xE05AEEFA` (CRXRel / release) | released / free-for-ISP |
| 2 | `0xE05AFE12` | function starting `0xE05AFC56` (input-buffer getter; zeroes or fills the caller's out-pointers) | handed out to ISP |
| 3 | `0xE05B03E8/03EC` | `0xE05B016A` (frame handler) | frame queued for encode |
| var | `0xE05AF242`, `0xE05AF2E2`, `0xE05AF30A` (`str lr,[arr+56*i]`, `lr=sl`) | `0xE05AEEFA` | **[OPEN]** may be the state-4 writer |

`0xE05AEEFA` is a common slot-update routine with a mode in `[sp+8]` **[ROM]**:
mode 1 from `0xE05B08FE` (`0xE05B0916`), mode 2 from the frame handler (`0xE05B0316`), mode 3 from
`0xE05B0D32`, and from `AlgsEncCompCBR` (`0xE05AFA5E`, mode from `r0` at `0xE05AFA4E`, `r0=3` set at
`0xE05AF9A6` on the "nothing queued" path).

`0xE05CEBCE` (getter dispatcher) sends types 2 and 3 to `0xE05B08CC` and types 0/1 to `0xE05AE462` **[ROM]**.

---

## 7. What to measure next (read-only, one build)

Add to the HUD, sampled at REC + ~30 ms and once per heartbeat (reads only, no writes):

| Value | How to read | Expected for a working raw-movie job (v2.1) |
|---|---|---|
| `M` pointer | `M = ((void*(*)(int))0xE0773891)(1)` | non-NULL |
| `M[0]` | `*(u32*)M` | `1` (movie usage) |
| `M+4` | `*(u32*)(M+4)` | normal FrameRate code (e.g. `0/1/2/3/4/10/11`; `13..16` unidentified) |
| `M+0x50` | `*(u32*)(M+0x50)` | `0` (`2` is **RAW burst**, not CRM) |
| `M+0x6C` | `*(u32*)(M+0x6C)` | `1` when `MovieSize == 10` (drives `[job+0x1C0]`, `[job+0x2A8]`, `0xE0A9E12A`) |
| real PROP 0x0A | raw RAM table `[0x12A84] + 10*16` (bypasses any `0xE08519EE` hook) | `1` in non-RAW-burst movie recording |
| job kind | hook or log `P+4` at `0xE0C9E506` | `1` (`3` is **RAW burst**, not CRM) |
| `[0xF4DC]` | override flag in `0xE0773890` | `0` |

Note: the read-only `crm_bp` probe implementing these reads (plus MovieParam / CamCon #61 and LvEncode rawflag/slots) is already in `ml_build_r8_150/modules/crm_exp/crm_exp.c`.

Decision:
- If `M+0x6C == 0` while `MovieSize != 10`: confirmed missing `isRawMovieSize` flag. Next test is forcing `Gmt row[2] + 0x6C = 1` (and checking `[job+0x1C0]` / `[job+0x2A8]`).
- If `M+0x6C == 1`, `M[0] == 1`, `PROP 0x0A == 1` and Bayer buffers remain `0xFFFFFFFF`: the problem moves downstream to the engine handle `job+0x168` (`0xE0756B0C(job+0x168, 1)` at `0xE08E9A40`) and ISP output DMA.

---

## 8. Corrections to `CRM_DEEP_TRACE.md`

| Claim | Verdict | Evidence |
|---|---|---|
| First `ALGSMGR_StartEncode` must come from MovieRecorder `0xE07B4FF2` or PrepareEncode | **Wrong** | `mvrEncode 0xE053E8C4 -> 0xE05CE854 -> 0xE05B07E8 -> 0xE05AF624` (§4.1) |
| `ENCDRWRAP_StartupEncoder` has no direct caller | **Wrong** | `b.w` at `0xE05CF01A` in dispatcher `0xE05CEFDE` (§3.1) |
| `0xE05AF624` has no early return before StartEncode | **Wrong** | `0xE05AF7D0` callback path when the frame has no address (§4.2) |
| State 2 is written by `AlgsEncCompCBR` after encode | **Wrong** | `0xE05AFE12` is in `0xE05AFC56` (getter); `AlgsEncCompCBR` is `0xE05AF926..0xE05AFA8E` |
| `0xE05AF226` writes 0x64 | **Wrong** | the `0x64` was string data decoded as code; real value is 1 (`0xE05AF140`) |
| EDW type is the back-end switch; patch `cmp #3->#2` | **Moot** | EDW type is 3 by construction and by log (§2.2, §3.3) |
| `[job+0x1C4]` = isRawMovie | **Confirmed** as `M[0]==1` (§5.3) | `0xE0CA1F2E` |
| `0xE0731028` = `*ptr==1`, 23 callers | **Confirmed** | §5.2 |
| `Prima::EncodeMovieAction` reads PROP 0x0A and `==1` selects the raw branch | **Confirmed** | `0xE01536CE`: `bl 0xE08519EE(10,..)`, `cmp r5,#1`, `bl 0xE0A9D99E/0xE0A9DA6E` |
| `0xE08E9A40` writes hardware | **Partly**: it calls `0xE0756B0C(job+0x168, 1)` which resolves a handle and calls `0xE0923800`; a register-set helper, not a raw store | `0xE0756B0C` |
| MMIO literal list (`0xD2711000`, `0xD2721008`, `0xD2720008`; none for `0xD2710074/0xD2721000/0xD272101C`) | **Confirmed**; also `0xD2710000` has 6 literal sites (`0xE0537048`, `0xE05E13DC`, `0xE05E749C`, `0xE05F43B4`, `0xE088D67C`, `0xE08E94F4`) | literal index |

Note: `analysis/runs/run51/CRASH07.LOG` + `CRDM07.LOG` (2026-12-17) confirmed that `Prima::SensorDriverState.c:2858` (`Prev-Job Not Complete 0x56`) was caused by forcing `PROP 0x0A = 1` at `0xE0CA2152` (`J314` bit0) during idle 4K LV; masking `p0a_mask=6` eliminated `:2858` in Tests #52/#53/#55.

---

## 9. Not covered in this pass

- `CRM_DEEP_TRACE.md §2.6..§2.13` (IRNAVI, `SMode` writer): not re-verified.
- Decoding the RAM property table / LV mode rows (needs a RAM dump or the boot-time loader).
- The exact value written into the state field by `str lr` in `0xE05AEEFA`.

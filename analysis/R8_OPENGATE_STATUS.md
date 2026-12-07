> ⚠️ **TÀI LIỆU LỊCH SỬ — KHÔNG DÙNG LÀM HƯỚNG DẪN.**
> Trạng thái và quy trình hiện hành nằm ở:
> - **`analysis/OGATE_STATUS_NOW.md`** — bức tranh toàn cảnh (6 nhóm patch, bằng chứng)
> - **`analysis/OGATE_M8_HARDWARE_TEST.md`** — kịch bản test trên máy R8
>
> File này giữ lại để tra cứu lịch sử/quá trình RE; nội dung bên dưới **có thể đã lỗi thời**
> (ví dụ chỉ nói 4 patch, hoặc mô tả quy trình "B1..B6" đã bỏ).

# R8 1.5.0 — Open Gate / MMU: current status

**This file is the entry point.** It states what is *proven*, what has been *disproved*,
and the exact work that is left. The long history with every disassembly lives in
[`R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md`](R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md); do not
re-derive anything below without contradicting it with evidence.

Last updated: round 43.

---

## 1. The goal

Port the EOS **R6** open-gate stack (`simoneluconi/magiclantern-eosr`,
`modules/opengate/`) to the EOS **R8 1.5.0**, on top of a dynamic multi-page MMU.
A read-only copy of the R6 sources is kept in [`r6_reference/`](r6_reference/).

R6 open gate is **not** one constant. It moves six coupled layers together:

| R6 anchor | layer |
|---|---|
| `OG_IMGCTRL 0x17658` | sensor slot (+8), VD (+0x10) |
| `OG_LVCAP 0x1200C` | capture-mode → sensor-slot map (+0x3C) |
| `OG_TIMING_INFO 0x11EA8` | timing table (+0x20), fps index (+0x24) |
| `OG_BLOB_PTRS 0x375B4` | live CMOS / DIGIC blobs (+0x18/+0x1C) |
| `OG_MEMNAV 0xA000` | MemoryNavigator object, active sub-map (+8) |
| `OG_SAP_TBL`, `OG_MVRAW_*`, `OG_OBI_*`, `OG_DEV_PTR`, `OG_POST_PTR`, `OG_DFMK_*` | SAP / MvRawPro / OBI / develop / post-develop / Defmark |
| `OG_PB_JUMPS`, `OG_PB_REFUSE` | player / ORCA size gate |

⛔ **R6 constants must never be copied to R8.** Proof in §4.

---

## 2. DONE — dynamic multi-page MMU works on R8 1.5.0

Files: `ml_build_r8_150/src/patch_mmu.{c,h}`, `platform/R8.150/internals.h`,
`platform/R8.150/features.h`.

**Design.** `CONFIG_MMU_REMAP 1`, `CONFIG_MMU_RUNTIME_PAGES 0`,
`CONFIG_MMU_RUNTIME_PAGES_MAX 16`, `CONFIG_MMU_RUNTIME_L2_TABLES 12`,
`CONFIG_MMU_RUNTIME_PAGES_PER_BLOCK 4`, `CONFIG_MMU_RUNTIME_SPACE 0x18000`.
The remap space comes from Canon's `AllocateMemory`, so `.bss` stays small and
`user_mem_len` never falls below `MINIMUM_USER_MEM_LEFT`.

**The one non-obvious fix.** `mmu_init()` must **defer**: at init-task time Canon's
allocator is not usable, and `_AllocateMemory` lands in the assert loop at
`0xE086C648` (`"\nAssert: File %s Line %d (%s)\n"`). With
`CONFIG_MMU_RUNTIME_SPACE` set, `mmu_init()` returns 0 immediately and
`mmu_late_init()` (an `INIT_FUNC`) does the real setup.

**Evidence.** `mmu_trace` after boot: `inited=1`, `L1_table=0x019D0000`,
`phys_pages=0x019C0000`, `maxL2=13`, `sgi_idx=9`, `alloc_raw=0x019B76FC`,
`calc_res=0`, `late=0x200`. `mmutest` remapped **3 ROM pages in 3 different 1 MB
sections** (`0xE1F00000`, `0xE2200000`, `0xE2300000`) with `bad_after_apply=0` and
`bad_after_unpatch=0`. Full suite `PASS=7 FAIL=0`.

**Status:** verified in QEMU only. **Never booted on the camera with this design** —
the earlier hardware attempt used the old boot-time MMU.

---

## 3. DONE — two patch experiments, both verified in QEMU

Module `ml_build_r8_150/modules/ogate/` — menu **`Movie`**. All patches go through the
MMU pool, are opt-in, and are reverted by reboot (applied flags are plain statics).

**Experiment 1 — vertical-size constant.**
`0xE0C9C110` is `mov.w r4,#4096` (bytes `4F F4 80 54`) in
`Prima::ShootVsizeSetting.c`, the `mode 2 / subarg 6` branch of a pure lookup
`0xE0C9C0EA`. The caller (`0xE0C9C15E`) passes `mode = ctx[+0x10]`,
`subarg = ctx[+0x08]`, and derives `X = ceil(200000 / A)` with `0xE0C9BD7C`.
Verified: `vsize 4096 -> 5440`, `ceil` `49 -> 37`, and **only mode 2 moves**.

**Experiment 2 — movie recording-size table.**
`0xE1F80BAC` holds **41 records of 20 bytes** `{width, height, code, idx_a, idx_b}`.
Records 7..13 are the `3840x2160` UHD family. The module rewrites those seven height
words at once. Verified: `rec[7..13] @0xE1F80C3C..0xE1F80CB4: 2160 -> 2736`,
`mmu_reserve=0`, `apply=0`, read-back correct, GUI healthy, `0` asserts.

`Target height` defaults to **2736** (3840 x 3/2 = open gate 3:2 UHD).

**`Movie -> Revert all patches`** undoes every applied patch via `unpatch_memory()`, so one
boot can apply, record, observe and revert repeatedly. Verified: all eight patches
(1 instruction + 7 table words) restored to stock bytes, `vsize(2,6)` back to 4096 and
`rec[7]` back to `3840 x 2160`, without a reboot.

**Why both:** one hardware trip then distinguishes "the encoder reads the table" from
"the shoot-vsize path decides" from "neither, so it is decided deeper".

---

## 4. DISPROVED — do not repeat these

| Claim | Why it is false |
|---|---|
| R6 offsets apply to R8's driver block | `0x869C + 0x08` is `fn[1]` and `+0x10` is `fn[3]` — **code pointers**. Writing a slot there destroys the handler table. |
| `0xE137D1D0` is the `SensorDriverState` matrix | it has **zero references** in the ROM and its bytes are ASCII text |
| `ctx+0x0C` (=13) is the sensor slot | identical in LiveView and menu, and `13` appears in **neither** `code` nor `idx` of the 41-record table |
| `ctx+0x08` (=155) is a video mode code | constant in both states, `155` absent from the table |
| `0xE0B1690C` is R6's `OG_PB_REFUSE` | those bytes are the tail of `"MovInfo:W=%ld,H=%ld,FR=%ld"` in the **movie-file metadata parser** |
| Frame height is an immediate | `movw #2160` occurs **nowhere** in `gang100.bin` |
| Open-gate sizes exist in the ROM | `(4096,2736)` and `(3840,2880)` occur **0 times** — a new shape must be *introduced* |
| The descriptor banks can be found by static search | `0xE116xxxx` and `0xE138Axxx` are reached by `base + index` at run time; two independent attempts dead-ended |
| `0xE0F3AA58` is the capture-mode → sensor-slot map | its consumer `0xE05033B2` uses `ldrsh` + chained table compares: it is a **decoder**, and the `0xFFFF` "sentinel" is a `-1` entry |
| Memory-block sizes sit next to their names | checked at `0xE1F2EB80` and `0xE22EB548` — only counts and code pointers |

---

## 5. What is proven about the R8 sensor layer

**`Prima::SensorDriver` API (the R8 home of `OG_IMGCTRL`).**

* Global block **`0x0000869C`**: `+0x00` = driver object; `fn[i]` at `+0x04 + 4i`,
  `ctx[i]` at `+0x6C + 4i`, `i = 0..23`.
* Registration `0xE0C67F60(ctx)` walks the literal table `0xE0C6832C` and installs all
  24 handlers against one shared context.
* Dispatch: `ldr r2,[block+4]; beq lr; ldr r0,[block+0x6C]; bx r2`.
* Handlers: `0xE0C677AF … 0xE0C67F31`.
* Wrappers `0xE0C68042` / `0xE0C680BA` assert the context, use `+0x04`, `+0x08`,
  `+0x58` (callback), `+0x5C`; the second also calls `0xE0C9F68C`.
* **Verified live:** `fn[0..5]` match the static table exactly; every `ctx[i]` is the
  same pointer.

**Object naming.** A Canon object's first word points at a ROM ASCII type name, and a
`StateObject` header carries its class name in the next word:

* `0xE22E8818` → `"StageClass"`
* `0xE22EB35C` → `"StateObject"`, and `0xE22F1EF0` → `"ImageSchedulerState"`

`ctx[0] + 0x04` is therefore a **`StateObject` / `ImageSchedulerState`** — the sensor
driver links to the image-sequence layer object-to-object, not through a global.
Heap pointers move between boots (`ctx[0]+0x00` was `0x01956384` then `0x019563C0`), so
**always dereference, never cache**.

**Assert helper:** `0xE086C5FC(file_ptr, 0, line)`; prologue `0xE086C6BC`. The camera's
own crash `ImgSche:e0ca65ef` resolves to `movw r3,#1350` + `bl 0xE086C5FC` at
`0xE0CA65F2`, inside the getter `0xE0CA65D4` (`return state->[+4]`) of
`ImgScheStateShootNormal.c` — the path that hung on the earlier hardware attempt.

---

## 6. Still OPEN

1. **Sensor slot / `OG_LVCAP` equivalent.** The round-44 candidate at `0xE0F3AA58` was
   **FALSIFIED** (round 45): its consumer at `0xE05033B2` loads it with `ldrsh` (signed)
   and chains it through two more tables with compares — it is a **decoder** lookup, and
   the `0xFFFF` "sentinel" was really a `-1` table entry. A refined scan found **54**
   slot-shaped tables. (Round 46 corrected an over-strict count here: searching only the
   **exact** base address gave "0 referenced", but searching ±0x400 gives **33 of 54**
   referenced — so static identification fails because there are *too many* referenced
   candidates, not too few.) Needs the camera: read `ctx[0]`, its sub-objects and the descriptor
   at `sub_b+0x10` in **Photo LV / 4K 25p / 4K 30p / 4K crop** and see which field
   tracks the mode.
2. **Does the recorded movie height follow experiment 1 or experiment 2?**
3. **R8's `OG_PB_REFUSE` analogue** — not located; height is compared against a table
   value, not an immediate.
4. **Two sensor-driver wrappers store 23 / 24 into `obj+0x80`** (`0xE0BC2F1A`,
   `0xE0BC2F6A`, object obtained via `0xE0C14310`, then `0xE084B680` is queued). Only a
   lead: 60 sites across the ROM use the same field with other values, and 23/24 fit
   frame-rate codes as well as slot indices. The object is resolved as
   `0xE084C7D0(manager, 0, ID = 0xE7B8)` (via `0xE0C14310` → `0xE0C651B8`/`0xE0C651F2`),
   so **component ID `0xE7B8`** is the concrete handle for this layer. Note: that
   component is **not** `*(0x869C)` — reading `*(0x869C)+0x80` shows a pointer
   (`0x12E4A0A8` in QEMU), which must not be read as "the slot did not change".
5. **Per-block sizes** for the DIGIC X memory names (see
   [`R8_MEMORY_BLOCK_NAMES.md`](R8_MEMORY_BLOCK_NAMES.md), 264 entries) — they live in
   runtime-resolved descriptors.
6. **First camera boot with the deferred-MMU design** — never done.

---

## 7. Hardware procedure (one trip, maximum information)

```bash
./scripts/deploy_ogate.sh --check   # dry run, reports the symbol audit only
./scripts/deploy_ogate.sh --eject   # deploy everything and eject
```

The script refuses to run without a mounted card, audits every module's unresolved
symbols, copies `autoexec.bin` + `R8_150.sym` + all modules, enables only
`ogate.en`/`ogprobe.en`, clears stale `OGATE.LOG`/`OGPROBE.LOG`/`LOADING.LCK`, verifies
`autoexec.bin` is byte-identical afterwards, and **verifies by sha1 that
`ML/SOUNDS/UIA.WAV` and `TREX_BW.BIN` were not touched** (it also never touches
`ML/CROPMKS`). Verified end to end against a simulated card.

1. **Boot check first:** confirm the camera boots normally with the deferred-MMU
   `autoexec.bin` and boots *without* any patch applied.
2. `Debug -> OG probe dump` in **photo LV**, then **4K 25p**, then **4K 30p**, then
   **4K crop** -> one appended `ML/LOGS/OGPROBE.LOG` (self-labelled with mode/fps/crop,
   and every object named).
3. In 4K 25p: `Movie -> Target vsize` = 5440, `Apply vsize patch`, `Report vsize`.
4. Then `Movie -> Target height` = 2736, `Patch 4K table height`, `Report 4K table`.
5. Record a 5 s clip; `ffprobe` it.
6. Send back `OGPROBE.LOG`, `OGATE.LOG`, the `ffprobe` line, and any `CRASH*.LOG`.

---

## 8. Module / tool inventory

| path | what |
|---|---|
| `modules/ogate` | the two patch experiments (§3) |
| `modules/ogprobe` | read-only dumper: SensorDriver block, ctx + named sub-objects, ImgSche state, trace rings, 41-record size table |
| `modules/mmutest` | 3-page / 3-section remap verification (kept out of the shipped set) |
| `scripts/r8_find_module.py` | locate any Canon module's functions from its assert string (ADR is ±4 KB) |
| `scripts/test_og_modules.sh` | headless regression test for `ogprobe` + `ogate` (asserts on their logs) |
| `scripts/deploy_ogate.sh` | guarded SD-card deploy for the open-gate experiment |
| `scripts/r8_bank_access.py` | show how code reaches/uses a ROM address; `--window` avoids the exact-match trap |
| `analysis/R8_MODULE_MAP.md` | 499 pipeline modules with addresses |
| `analysis/R8_MEMORY_BLOCK_NAMES.md` | 264 DIGIC X block / work-buffer names |
| `analysis/r6_reference/` | the real R6 sources this port targets |

Shipped set: 12 modules, `audit 24/24`, suite `PASS=7 FAIL=0`.
`crop_rec` (2), `mlv_lite` (7) and `silent` (6) still have unresolved symbols from the
upstream port; they are **not** enabled on the card and are unrelated to open gate.

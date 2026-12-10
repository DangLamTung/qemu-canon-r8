# R8 `1.5.0` Magic Lantern port — bug review

Review of the `magic-lantern-r8_build150` port (HEAD `998c037`, 115 commits, clean tree).
Scope: the ML port only. QEMU emulation is out of scope.

Every finding below was checked against the source, the ROM dump
(`qemu_model/flash/gang100.bin`), or the built core's symbol table
(`sd_card/ML/MODULES/R8_150.sym`). Nothing here is inferred from a comment alone;
where a comment is wrong, that is stated with the code that contradicts it.

Severity: **S1** = wrong behaviour or silent failure reachable by a user,
**S2** = misleading/wrong documentation that will lead the next maintainer astray,
**S3** = fragility / latent, **S4** = cosmetic or packaging.

---

## Summary

**3 core defects (S1), 1 module defect (S1), 2 documents that contradict the code (S2),
4 `ogate` state-machine findings (D1-D5, one S1), 10 fragilities (S3),
5 cosmetic/packaging items (S4), and 12 things verified clean**
(including the whole `xpan_mmu` arithmetic and the `ogate` patch engine).**

The three that actually change what the camera does:

| # | Finding | Who it hits |
|---|---|---|
| **S1-1** | The eleven EDMAC entry points are **empty functions**, and `silent.mo` is linked against them (`lossless.c:390` calls `SetEDmac`) | users of the `silent` module: the lossless-DNG path fails without an error |
| **S1-2** | `MVR_190_STRUCT` is a **guessed pointer** (`*(void**)0x1ed8`, a 190D offset) but `MVR_BYTES_WRITTEN` / `MVR_FRAME_NUMBER` dereference it, and `MVR_BUFFER_USAGE` is the literal `70` | everyone: the H.264 buffer indicator always reads 70 % and movie-path frame-number checks are meaningless |
| **S1-3** | `cfn_get_af_button_assignment()` returns `0`, which equals `AF_BTN_HALFSHUTTER`, so AF-button-dependent menu items always resolve to the "back button" branch and `lens.c`'s AF-button override is inert while reporting success | everyone who uses the ML menu's AF-button dependencies |

The two documentation contradictions (S2) are worth fixing early because they actively
mislead: `features.h` claims `sgi.c` is not compiled for R8 and that MMU remap is
inactive for that reason, but `CONFIG_DIGIC_X` derives `CONFIG_DIGIC_678X`
(`internals-common.h:32`), so `sgi.c` **is** compiled and `register_wake_handler` is in
the built core.

## Coverage and method

Reviewed:

- every file in `platform/R8.150/` (`internals.h`, `features.h`, `consts.h`,
  `function_overrides.c`, `cfn.c`, `afma.h`, `afma-dx.c`, `gui.h`,
  `fps-engio_per_cam.{c,h}`, `property_whitelist.h`, `modules.{included,hidden}`,
  `include/platform/{state-object,mmu_patches,lens,mvr}.h`);
- all 118 `THUMB_FN` entries in `stubs.S` (address audit, see the clean list);
- the R8-conditional blocks in `src/` that change behaviour
  (`init.c`, `gui.c`, `lens.c`, `menu.c`, `raw.c`, `bitrate.c`, `shoot.c`,
  `fps-engio.c`, `zebra.c`, `audio-ak.c`, `patch.c`, `patch_mmu.c`, `cpu.c`,
  `dryos_rpc.c`, `gui-common.c`, `sgi.c`, `internals-common.h`);
- all 25 `.mo` staged on the card, cross-referenced against the symbols behind
  S1-1/S1-2/S1-3/S3-9 (see the blast-radius table).

Every claim was checked against one of: the source itself, the ROM dump
`qemu_model/flash/gang100.bin`, or the built core's `sd_card/ML/MODULES/R8_150.sym`.
Where a comment is wrong, the contradicting code is quoted. Nothing is inferred from a
comment alone.

Not reviewed (out of scope / not R8-specific): upstream ML modules that do not touch any
of the broken paths, and QEMU emulation.


---

## S1-1. EDMAC API is a set of **no-op stubs**, and `silent.mo` is built against them

`platform/R8.150/function_overrides.c` (from `/** WRONG: temporary overrides to get
CONFIG_HELLO_WORLD working **/`) defines eleven EDMAC entry points as empty functions:

```c
void SetEDmac(unsigned int channel, void *address, struct edmac_info *ptr, int flags) { return; }
void ConnectWriteEDmac(unsigned int channel, unsigned int where) { return; }
void ConnectReadEDmac(unsigned int channel, unsigned int where) { return; }
void StartEDmac(unsigned int channel, int flags) { return; }
void AbortEDmac(unsigned int channel) { return; }
void RegisterEDmacCompleteCBR(...) { return; }
void UnregisterEDmacCompleteCBR(...) { return; }
void RegisterEDmacAbortCBR(...) { return; }
void UnregisterEDmacAbortCBR(...) { return; }
void RegisterEDmacPopCBR(...) { return; }
void UnregisterEDmacPopCBR(...) { return; }
```

**Verified in the built core:** `SetEDmac` @ `0x001b78bd`, `ConnectWriteEDmac`
@ `0x001b78bf`, `StartEDmac` @ `0x001b78c3`, `RegisterEDmacCompleteCBR` @ `0x001b78c7`
(all in `R8_150.sym`).

**Why this is a live bug:** `modules/silent/Makefile` links `silent.o` **and**
`lossless.o`, and `sd_card/ML/MODULES/silent.mo` (31504 B) is staged on the card.
`silent.mo`'s dependency file lists `SetEDmac`, and the module strings include
`save_lossless_dng` / `Lossless DNG` / `DecodeLossless_ReadCBR`, i.e. the lossless DNG
path is compiled in. `lossless.c:390` calls
`SetEDmac(TTL_Args.RD1_Channel, ...)` — on R8 that is the empty function. The DNG
lossless path therefore never sets up its DMA: it returns without moving any data and
without a clear error, instead of failing loudly.

`CONFIG_EDMAC_RAW_SLURP` is deliberately **not** defined on R8
(`platform/R8.150/include/platform/state-object.h:42`), and R8 uses
`CONFIG_EDMAC_MEMCPY_DX` → `src/edmac-memcpy-dx.c`. So the legacy API should either be
removed (link error is better than a silent no-op) or implemented to return an error.

Same class, smaller blast radius: `modules/raw_twk` and `modules/lv_rec` call
`SetEDmac`/`StartEDmac` too, but neither is built for R8.

## S1-2. Guessed "MVR" pointers are dereferenced in the movie-recording path

`platform/R8.150/consts.h:262-272` marks the block itself:

```
#define MVR_190_STRUCT (*(void**)0x1ed8) // look in MVR_Initialize for AllocateMemory call;
                                         // decompile it and see where ret_AllocateMemory is stored.
#define MVR_BUFFER_USAGE 70 /* obviously wrong, don't try and record video
#define MVR_FRAME_NUMBER (*(int*)(220 + MVR_190_STRUCT))
#define MVR_BYTES_WRITTEN MEM((212 + MVR_190_STRUCT))
```

`0x1ed8` is the **190D** offset; the R8 address was never found (the comment is a TODO).
These macros are nevertheless used by compiled R8 code:

| File | Use |
|---|---|
| `src/bitrate.c:399` | `uint32_t bytes_written = MVR_BYTES_WRITTEN;` inside `measure_bitrate()`, called once per second while recording |
| `src/bitrate.c:467,481` | `MVR_BUFFER_USAGE` compared with the configured warning level and printed as `%3d%%` |
| `src/shoot.c:5388` | `RECORDING && MVR_FRAME_NUMBER < 10` |
| `src/fps-engio.c:1920,1948` | `MVR_FRAME_NUMBER < 1`, and a `while (RECORDING && MVR_FRAME_NUMBER < video_mode_fps)` loop |
| `src/zebra.c:3228` | `MVR_FRAME_NUMBER > 10` on a GUI event |
| `src/audio-ak.c:637` | `MVR_FRAME_NUMBER < 30` selects a semaphore timeout |

`is_mvr_buffer_almost_full` @ `0x001b42d1` and `show_mvr_buffer_status` @ `0x001b4305`
are in the built core, so this code is live.

Consequences on R8:
- `MVR_BYTES_WRITTEN` / `MVR_FRAME_NUMBER` read from `*(0x1ed8) + const`. Whatever
  `0x1ed8` holds on R8 is unrelated to the movie recorder, so these return meaningless
  values. They land in mapped memory in practice (no fault observed in the movie tests
  already run on this port), so the failure is **silent, not a crash**.
- `MVR_BUFFER_USAGE` is the literal `70`, so the H.264 buffer percentage indicator
  always shows `70%`, and `is_mvr_buffer_almost_full()` compares a constant against the
  user's `buffer.warning.level` (default also 70, so it only misbehaves when the user
  lowers the level).
- `platform/R8.150/property_whitelist.h:32` blacklists `PROP_MVR_REC_START` with the
  note *"probably related to MVR stubs being all wrong"* — the port already knows.

This is the single most user-visible correctness issue in the port after S1-1.

## S1-3. CFn AF-button getter always returns 0 while callers use it to pick behaviour

`platform/R8.150/cfn.c`:
```c
/* kitor: not sure what to do? Leaving nerfed for now. */
int cfn_get_af_button_assignment() { return 0; }
void cfn_set_af_button(int value) { return; }
```
Returning 0 is not a neutral stub: `AF_BTN_HALFSHUTTER` is **also 0** on this port
(`consts.h:250`, see S3-3), so the expression `cfn_get_af_button_assignment() != AF_BTN_HALFSHUTTER`
is **always false** and `== AF_BTN_HALFSHUTTER` is **always true**. Live users:

| Site | Effect on R8 |
|---|---|
| `src/menu.c:2422` | `DEPENDS_ON(DEP_CFN_AF_HALFSHUTTER) && ... != AF_BTN_HALFSHUTTER` - branch never taken |
| `src/menu.c:2425` | `... == AF_BTN_HALFSHUTTER` - branch **always** taken, so menu items gated on `DEP_CFN_AF_BACK_BUTTON` always think back-button AF is configured |
| `src/menu.c:2471,2474` | same two decisions for "works best in" hints |
| `src/focus.c:1062` | `!= AF_BTN_HALFSHUTTER` - never true |
| `src/shoot.c:5760` | `!= 0` - never true |
| `src/lens.c:997-1011` | saves `orig_af_button_assignment = 0`, then "reassigns" by calling the no-op setter, and later "restores" 0 - the whole override is inert while the code believes it worked |

Severity is S1 rather than S4 because the result is not a missing feature but **wrong
menu availability and an inert override that reports success**. Either implement the
getter from Canon's CFn data (`GetCFnData(0, n)` exists on R8 per the file's own comment),
or make the dependency checks treat "unknown" explicitly instead of encoding it as 0.

### Blast radius on the staged modules

Every `.mo` staged on the card was grepped for the symbols behind S1-1/S1-2/S1-3/S3-9
(`MVR_*`, the eleven EDMAC entry points, the two `cfn_*` AF-button calls, the five
diagonal/UDLR button codes). Result:

| Module | Affected by |
|---|---|
| `silent` | **S1-1** (`SetEDmac` in `lossless.c:390`) |
| `mlv_lite`, `mlv_play`, `mlv_snd`, `mlv_rec` (under `modules/raw_video/`) | none |
| `adv_int`, `audiose`, `autoexpo`, `batt_v`, `bench`, `bulb_nd`, `craw_rec`, `deflick`, `dot_tune`, `ettr`, `file_man`, `fsgui`, `fspost`, `img_name`, `lua`, `lvlut`, `mmutest`, `mvtest`, `ogate`, `ogprobe`, `pic_view`, `xpan_mmu` | none |

So of the 25 shipped modules, **exactly one** (`silent`) reaches a known-broken binding.
S1-2, S1-3 and S3-9 live in the **core** (`src/`), not in modules, which is why they hit
every user regardless of which modules are enabled.

## S2-1. `features.h` states the opposite of what the code does (SGI / MMU remap)

`platform/R8.150/features.h:36-45`:

> *"src/sgi.c is compiled only for CONFIG_DIGIC_678X, but R8 defines CONFIG_DIGIC_X, so
> register_wake_handler()/the SGI sleep-wake pair is not actually implemented on R8 …
> Port sgi.c to DIGIC X (real GIC SGI …) before enabling these again."*

That is **not true for this tree**:

- `src/internals-common.h:32` derives the family automatically:
  ```c
  #if defined(CONFIG_DIGIC_VI) || ... || defined(CONFIG_DIGIC_VIII) || defined(CONFIG_DIGIC_X)
    #define CONFIG_DIGIC_678X
  #endif
  ```
  so `CONFIG_DIGIC_X` **implies** `CONFIG_DIGIC_678X`.
- `src/sgi.c:14` guard is `#if defined(CONFIG_DIGIC_678X) && defined(CONFIG_SGI_HANDLERS)`
  → both true → `sgi.c` **is** compiled.
- The built core proves it: `R8_150.sym` contains `register_wake_handler` @ `0x00196d13`,
  `sgi_wake_pending` @ `0x001d4f50`, `sgi_wake_handler_index` @ `0x001d4f54`.
- Consequently the fallback stub in `src/patch_mmu.c:17`
  (`#if !defined(CONFIG_SGI_HANDLERS)`) is **not** used, and the comment at
  `src/patch_mmu.c:286` — *"because CONFIG_SGI_HANDLERS is off and CPU1 is never
  TLB/cache synced"* — states the wrong reason, because `CONFIG_SGI_HANDLERS` is **on**.

Risk: the next maintainer will either (a) spend time "porting sgi.c to DIGIC X" that is
already done, or (b) misdiagnose a future boot hang as SGI-related. The actual current
state is: SGI handlers exist; MMU remap runs with **one boot page**
(`CONFIG_MMU_REMAP_PAGES 1`) and **zero** runtime pages
(`CONFIG_MMU_RUNTIME_PAGES 0`) — which is what "stays inactive" was trying to say.

## S2-2. Stale firmware-version references

- `platform/R8.150/internals.h:2` — *"Camera internals for EOS R8 **1.4.0**"*, while
  `platform/R8.150/Makefile` sets `FW_VERSION = 150`.
- `platform/R8.150/function_overrides.c:2` — *"Function overrides needed for R8 **1.4.0**"*.
- `platform/R8.150/consts.h` has 3 blocks explicitly *"Measured on R8 1.4.0"*
  (RscMgr pools at :195, DRAM3 WorkMem areas at :209) and 6 marked 1.5.0.
  The 1.4.0 tables are used to size real allocations (`shoot_malloc_suite`,
  `exmem_dram3_alloc`), so they carry risk if 1.5.0 moved the pools.

## S3-1. Placeholder stub address `0xe9999999`

`platform/R8.150/stubs.S:209`:
```c
THUMB_FN(0xe9999999,  PlayMovieGuideApp_handler)   // PlayMovieGuideApp DNE on R8
```
R8 has no such app, so there is nothing to bind. It is currently harmless **only**
because the single user compares the address instead of calling it
(`src/gui-common.c:847`). Any future caller jumps into unmapped memory. A dedicated
`#define ... 0` with a documented "do not call" would be safer than a magic address.

## S3-2. Hard-coded RAM-module addresses with no validation

`platform/R8.150/stubs.S:90-91`:
```c
/* RPC: RAM code (module at 0xdffc5000). */
THUMB_FN(0xdffc750e, _request_RPC)
THUMB_FN(0xdffc752e, clear_RPC_request)
```
These are addresses inside a **Canon RAM module**, not ROM. They are used by
`src/dryos_rpc.c` (inter-core RPC, also referenced from `patch_mmu.c`). If Canon loads
or relocates that module differently in another mode (or in a future firmware), the call
goes to whatever happens to be mapped there. There is no runtime sanity check.

## S3-3. Constants copied from the 50D, explicitly marked wrong

`platform/R8.150/consts.h:235-262` groups them under
*"Definitely wrong / hacks / no testing at all"* and *"this block all copied from 50D,
and probably wrong, though likely safe"*:

`IMGPLAY_ZOOM_LEVEL_ADDR (0x2CBC)` (marked `//wrong`), `FOCUS_CONFIRMATION 0`
(*"wrong, but safe, no focus lock"*), `LV_BOTTOM_BAR_DISPLAYED 0x0` (*"wrong, fake
bool"*), `FASTEST_SHUTTER_SPEED_RAW 160`, `MAX_AE_EV 2`, `FLASH_MAX_EV 3`,
`FLASH_MIN_EV -10`, `COLOR_FG_NONLV 80`, `AF_BTN_HALFSHUTTER 0`, `AF_BTN_STAR 2`,
`GUIMODE_WB 5`, `GUIMODE_FOCUS_MODE 9`, `GUIMODE_DRIVE_MODE 8`,
`GUIMODE_PICTURE_STYLE 4`, `GUIMODE_Q_UNAVI 0x18`, `GUIMODE_FLASH_AE 0x22`,
`GUIMODE_PICQ 6`.

These feed menu/GUI logic; because they are guesses, any ML UI that depends on Canon's
GUIMODE identity is unreliable on R8. `FOCUS_CONFIRMATION 0` also means ML cannot report
focus confirmation.

## S3-4. LVAE fields unknown

`platform/R8.150/consts.h:96-97`:
```c
//#define LVAE_ISO_HIS    (*(uint8_t* )(LVAE_STRUCT+0xXX)) // no idea, not referenced in ./src?!
//#define LVAE_ISO_SPEED  (*(uint8_t* )(LVAE_STRUCT+0xXX)) //WRONG, not sure how to follow
```
Consequence is already documented in `features.h`: `FEATURE_EXPO_OVERRIDE` stays off
because it would rely on an unverified `CONTROL_BV` offset (`LVAE_STRUCT+0x28` vs
`+0x40`). Exposure override / display gain are therefore unavailable.

## S3-5. Faked GUI internals

`platform/R8.150/function_overrides.c`:
- `gui_init_end()` — empty.
- `GUI_Control()` — reimplemented on `gui_enqueue_message(0, bgmt_code, obj, arg)`.
- `winsys_bmp_dirty_bit_neg` — a plain `int` in ML's own `.bss`
  (`consts.h:240` calls it *"faked via function_overrides.c"*).

These are honest workarounds, but they mean ML's redraw bookkeeping does not track
Canon's real dirty bit. Symptom class: stale or torn overlay regions.

## S3-6. The movie-recorder config struct is 50D's, marked wrong

`platform/R8.150/include/platform/mvr.h` starts with

```c
/* WRONG! Copy from 50d! */
struct mvr_config { ... } __attribute__((aligned,packed));
SIZE_CHECK_STRUCT( mvr_config, 0x30 );
```

So the *structure* consumed by anything reading Canon's MVR config (qscale, optimal
sizes, `actual_qscale_maybe`) is a 50D layout with a hard size check. Combined with
S1-2 (the `MVR_190_STRUCT` pointer is also a 190D guess), the whole MVR layer is
unverified on R8. Feature impact: anything that reports or controls Canon's H.264
bitrate via MVR - the "buffer %" indicator, `is_mvr_buffer_almost_full()`, and the
`PROP_MVR_REC_START` handler that is already blacklisted.

## S3-7. All four MMU patch tables are empty: no early ROM hooks on R8

`platform/R8.150/include/platform/mmu_patches.h` declares
`early_data_patches[]`, `normal_data_patches[]`, `early_code_patches[]` and
`normal_code_patches[]` - **all four are empty**.

They are consumed by `src/patch_mmu.c:876-910`, so ML's standard early-boot ROM hooks
(what upstream cams use to intercept Canon functions before userspace runs) do not
exist on R8. Consequence: **every ROM modification must be applied at runtime by a
module** - which is exactly why `ogate` has to carry its own patch tables and its own
MMU page requests. This is not a defect in itself (nothing is registered, so nothing
can be wrong), but it is the architectural reason the R8 port cannot host upstream
features that expect a patch table, and it should be stated in `features.h` so nobody
looks for the missing hooks.

## S3-8. `LVAE_ISO_MIN` has an operator-precedence bug (currently unused)

`platform/R8.150/consts.h:94`:
```c
#define LVAE_ISO_MIN    (*(uint8_t* )LVAE_ISO_STRUCT + 0x0E )
```
The cast binds to the base only, so this expands to *"read the byte at `0x117854`, then
add 14"* - not *"read the byte at `0x117854 + 0x0E`"*, which is what the trailing comment
(`// via string: ISOMin:%d`) intends. The correct form is
`(*(uint8_t *)(LVAE_ISO_STRUCT + 0x0E))`.

It is harmless today because a full-tree grep finds **no use** of `LVAE_ISO_MIN` in
`src/` or `modules/`. It is listed so the first user does not inherit a wrong ISO floor
silently.

## S3-9. The button map is an unverified R5 copy, and six codes its own header calls non-existent are live triggers

`platform/R8.150/gui.h` says so on line 4:

```c
/* Copied from R5, no idea if it correct */
```
and again further down:

```c
// Copied from R5, doesn't exist on R8
#define BGMT_UNPRESS_UDLR            0x76
#define BGMT_PRESS_UP_RIGHT          0x78
#define BGMT_PRESS_UP_LEFT           0x79
#define BGMT_PRESS_DOWN_RIGHT        0x7C
#define BGMT_PRESS_DOWN_LEFT         0x7D
...
#define GMT_OLC_INFO_CHANGED         0xBB // not sure
```

They are not leftovers — they are used as **live event triggers**:

| Code | Uses in `src/` | Where |
|---|---|---|
| `BGMT_UNPRESS_UDLR` | 24 | `menu.c:5136,6253,6265` - including `.short_btn_unpress = BGMT_UNPRESS_UDLR` (with an upstream `/* fixme: still needed? */`) |
| `BGMT_PRESS_UP_LEFT` | 17 | `menu.c:5126,5264,6461` - diagonal-combo shortcuts |
| `BGMT_PRESS_UP_RIGHT` | 12 | same `case` labels |
| `BGMT_PRESS_DOWN_RIGHT` | 11 | diagonal-combo shortcuts |
| `BGMT_PRESS_DOWN_LEFT` | 11 | diagonal-combo shortcuts |
| `GMT_OLC_INFO_CHANGED` | 8 | OLC info change handling |

So exactly one of these must be true: either R8 **does** emit these codes (in which case the
header comment is wrong and should be deleted), or it does not (in which case every
diagonal shortcut is dead and `short_btn_unpress` waits for an event that never arrives).
Nothing in the tree decides which. This is verifiable in one QEMU/hardware session by
logging `event->param` while pressing UP+LEFT etc.; until then the menu button state
machine on R8 is unverified at the trigger level.

`BGMT_LV -0xF3` (marked *"Codes below are WRONG: DNE in R5"*) is **not** in this group:
it is only ever posted by `fake_simple_button(BGMT_LV)` (`movtweaks.c:235,266,270`) and
consumed by `menu.c:5278 case BGMT_LV:`, so producer and consumer agree and the negative
value is safe.

## S4-1. Packaging list does not match what is staged

`platform/R8.150/modules.included` lists only `bench`, `file_man`, `mlv_lite`, while
`sd_card/ML/MODULES/` holds 25 `.mo` files (including `ogate.mo`, `ogprobe.mo`,
`craw_rec.mo`, `silent.mo`, `lua.mo`). A `magiclantern.zip` built from this tree would
ship 3 modules; the card the port is actually tested from has 25. Not a runtime bug, but
it makes "what is part of this port" ambiguous.

## S4-2. Our own modules (added in this project, not upstream)

Not part of the port proper, but they ship on the same card and were reviewed here for
completeness:

- `modules/craw_rec/craw_rec.c` — log line uses `%p` (`snprintf(..., "obj=%p ...")`),
  which ML's `vsnprintf` does not support: it prints `obj=p`. Should be `0x%x`.
- `modules/craw_rec/craw_rec.c` — the `craw_arm == 2` path dereferences
  `*(volatile uint32_t *)ctx` and then `ctx + 0x28` **without** the range check that
  `ogprobe.c` uses (`ctx >= 0x4000 && ctx < 0x3F000000`). A garbage `*(0x2BEC4)` would
  fault.
- MLV CRX flag: `craw_rec`/`ogprobe`/`tools/crx_pack.py` use `0x10`; the EOS R fork's
  working `crx2mlv.py` expects **`0x1000`**. Files written by this port are rejected by
  that converter.
- `src/init.c` also carries project-added R8 diagnostics (`r8_diag_log`/`r8_diag_task`
  at boot, and the assert-message enrichment that dumps `comp/wait/miss`, `row/slot`,
  `sdrs` and the live `r6` timing words). These are ours, not upstream; they add one
  small task (`0x1000` stack) and one file write per boot. Worth knowing when bisecting
  a boot-time file-I/O problem.

---


## S4-3. Exposure shims — correctly degraded, worth knowing

`src/lens.c:3100-3124` replaces the DIGIC 4/5 exposure path for R8:

- `expo_override_active()` returns `0`, so Auto ETTR falls back to
  `lens_set_raw*` + `hdr_set_raw*` and clamps movie shutter to `1/30`. Documented as
  intentional, and it is the safe route while `LVAE_STRUCT` is unmapped (S3-4).
- `bv_toggle()` does **not** fail silently — it shows
  *"BV override is not available on R8; ETTR uses property writes."*
- Exposure lock is `#undef FEATURE_EXPO_LOCK` (`features.h:81`) and has no menu entry,
  so the empty `expo_lock_update_value()` is never user-reachable. Correctly disabled,
  not a bug.

These three are examples of the port doing the right thing: either warn the user or make
the feature unreachable. That is the standard S1-1 and S1-2 should be brought to.

---

## S4-4. Stale guard comment in `mmu_patches.h`

```c
#if CONFIG_FW_VERSION == 150          // ensure our hard-coded patch addresses ...
...
#endif // R8 FW_VERSION 140
```
The closing comment says 140 while the guard requires 150. Harmless, but it is the same
class of drift as S2-2 and makes a grep for "140" misleading.

## S4-5. `run_test` leaks its stack by design

`src/menu.c:7206-7213`: because R8's kernel stack pool is too small for a `0x8000`
stack (`task_create` would assert), the port allocates the stack from the ML heap with
`task_create_own_stack()` and **never frees it** - the comment says "~32 KB stays used
per run". Only reachable through Debug > Don't Click Me > run_test, so it is a
documented, bounded leak rather than a bug; worth listing so it is not mistaken for a
regression when free memory drops after debugging.


---

## Module review — the features that matter (ogate, raw video, xpan, film sim)

The findings above are core/port infrastructure. This section is the other half: the
four feature modules a user actually runs. Sizes: `ogate.c` 5030 lines,
`mlv_lite.c` 4928, `fsgui.c` 1835, `fspost.c` 641, `xpan_mmu.c` 535.

### M1 (S1) — `mlv_lite` asserts instead of clamping, and ML's ASSERT is **not fatal**

`modules/raw_video/mlv_lite/mlv_lite.c:775-779`:

```c
if (!OUTPUT_COMPRESSION)
{
    /* check EDMAC restrictions (W * H multiple of 16 bytes) */
    ASSERT((res_x * BPP / 8 * res_y) % 16 == 0);
}
```

`res_x` is a multiple of 8 (`left_margin`/`right_margin` are rounded to 8-pixel
boundaries) and `res_y` is even (`raw_info.jpeg.height & ~1`). Write
`res_x = 8a`, `res_y = 2b`:

| BPP | frame bytes | `% 16 == 0` needs |
|---|---|---|
| 14 | `8a·2b·1.75 = 28ab` | always (28 is a multiple of 4·7, and 16 divides 28·2) |
| 12 | `8a·2b·1.5 = 24ab` | `2 | 3ab` - always true |
| **10** | `8a·2b·1.25 = 20ab` | **`4 | ab`** - false whenever `a` and `b` are both odd |

`a = res_x/8` odd means `res_x ≡ 8 (mod 16)`; `b = res_y/2` odd means
`res_y ≡ 2 (mod 4)`. Both are reachable through the resolution / aspect-ratio menus
(`res_x_fine`, and the aspect presets feed `calc_res_y`). When it happens:

- the frame size handed to EDMAC violates the 16-byte rule it was just checked against;
- **nothing stops**: `ASSERT(x)` is `{ if (!(x)) ml_assert_handler(...); }`
  (`src/dryos.h:216`) and `ml_assert_handler` (`src/init.c:860`) **only** formats a
  message, `uart_printf`s it and calls `request_crash_log(2)`. It does not halt, does not
  return an error and does not abort the recording.

So the visible symptom is a `CRASH*.LOG` entry plus a corrupt/short frame, not a clear
refusal. For comparison, the same file *does* clamp `res_x` to `max_res_x` for the 7D2 -
the R8 path just trusts the assert. The fix pattern is already used elsewhere in this
port: compute the next valid size instead of asserting.

### M2 (verified clean) — `xpan_mmu` numerics reproduce Canon's stock table exactly

This is the most load-bearing arithmetic in the port, so it was recomputed by hand for
all 7 presets and all 9 frame rows.

Still-pipeline gate (`xpan_mmu.c:60-61`): `y0 = 316 + (3368 - h_l)/2`, `h_l` a multiple
of 16. Every preset satisfies it (`2208 -> 896`, `2512 -> 744`, `2560 -> 720`,
`3008 -> 496`, `3248 -> 376`, `2000 -> 1000`), and `M1/S1/S2 = round16(stock·h_l/3368)`
matches each row.

LiveView rows (`lv_write_row`, `xpan_mmu.c:233-256`): with `h_l = 3368` the formula
`raw_h = (win_w·h_l + 3000)/6000` reproduces **every** stock value in
`lv_rows_main[]` / `lv_rows_alt[]`:

| row | computed | table |
|---|---|---|
| LCD 1 (900x600) | raw 505 -> y_area 48, win 504 | stock 48 / 504 |
| LCD 6 (848x600) | raw 475 -> y_area 62, win 476 | stock 62 / 476 |
| EVF1 11 (1024x682) | raw 574 -> y_area 54, win 574 | stock 54 / 574 |
| EVF1 16 (964x682) | raw 541 -> y_area 70, win 542 | stock 70 / 542 |
| EVF2 21 | y_area 48, y_vram 84+48 = 132 | stock 48 / 132 |
| EVF2 26 | y_area 62, y_vram 84+62 = 146 | stock 62 / 146 |
| alt LCD 4 | raw 505 -> win 506, y_area 47 | stock 506 / 47 |
| alt EVF1 14 | raw 575 -> win 576, y_area 53 | stock 576 / 53 |
| alt EVF2 24 | raw 505 -> win 506, y_vram 84+47 = 131 | stock 506 / 131 |

Every stock-value gate therefore holds on a stock camera, and the writes are backed up
into `lv_backup_addr/val` (max 32 slots; worst case 6x3 = 18) before being overwritten,
so a revert restores the table. The patch engine call order is also sound:
`mmu_reserve_pages_for_patches()` -> `apply_patches(10)` -> `apply_patches(8)`, with a
10-entry rollback if the second batch fails, and `RECORDING` is checked *before* the
restore.

### M3 (verified clean) — `ogate`'s grouped-patch engine has no buffer overrun

`ogate_apply_cells()` (`ogate.c:2169-2266`) merges nearby cells into one multi-byte patch
and builds `old_values`/`new_values` in a single `malloc(2*len)`. The read
`memcpy(&cur, oldb + off, 4u)` cannot pass the end of the buffer: by construction
`end` is always the last cell's `addr + 4`, so `off = addr - start <= len - 4`. The
`malloc` is NULL-checked, and freeing `bufs[]` right after `apply_patches()` is safe
because `apply_patches()` **copies** `old_values`/`new_values` into its own allocation
(`src/patch.c:176-177`) instead of keeping the caller's pointer.

### M4 (verified clean) — the film-simulation modules

- `fsgui.c:209` reads a `.REC` file into `char buf[FSGUI_REC_MAX + 1]` after refusing
  `fsz > FSGUI_REC_MAX`, so `buf[rd] = 0` with `rd <= 256` is in bounds - the `+1` is
  exactly right, this is the off-by-one that *would* be there in a careless version.
- `fsgui.c:143-145` documents why it uses an 83 KB static capture buffer instead of
  `fio_malloc`: a 400+ KB `fio_malloc` in the property-manager context starves
  `AllocateMemory` and crashed the camera (`ASSERT: nullptr at
  Prima::SensorDriverState.c`). That is the right call, and it is the same failure mode
  the Open Gate work hit.
- `fspost.c` checks every `fio_malloc` for NULL (`:227`, `:258`, `:262`) and every
  `FIO_ReadFile`/`FIO_WriteFile` return value (`:146-176`).

### M5 (S3) — `mlv_lite` uses `strcpy` for the first chunk name

`mlv_lite.c:3659`: `strcpy(chunk_filename[card_index], raw_movie_filename);` while every
later chunk goes through `get_next_chunk_file_name(..., chunk_filename[card_index], ...)`
which takes a size (`:3449`, `:3516`). It is safe **today** only because
`get_next_raw_movie_file_name()` returns a buffer no longer than
`chunk_filename[card_index]` (`char[CARD_COUNT][FIO_MAX_PATH_LENGTH]`). Using the sized
helper for the first chunk too would remove the dependency on that invariant.


---

## Deep pass — `ogate` state machine and bookkeeping

The earlier `ogate` pass checked the patch engine's memory safety (M3, clean). This pass
went after the state machine, where the real long-term risk lives.

### D1 (S1) — `ogate_live_repatch()` writes RAM **without** recording a backup once the array is full

`ogate_record_ram_write()` (`ogate.c:1512-1524`) silently drops the backup at capacity:

```c
for (j = 0; j < *n; j++) if (addrs[j] == addr) return;
if (*n < max_n) { addrs[*n] = addr; olds[*n] = oldv; (*n)++; }
/* else: nothing - the caller is not told */
```

The one-shot `ogate_live_apply()` handles that correctly (`ogate.c:1416`):

```c
if (!nv || og_live_n >= 8) continue;      /* ← skips the write when it cannot back it up */
```

but the **1 Hz / REC-keypress** path `ogate_live_repatch()` (`ogate.c:1536-1561`) does not:

```c
ogate_record_ram_write(og_enclive_addr, og_enclive_old, &og_enclive_n, 16, a + 4u, OG_ENC_LIVE_H);
og_enclive_applied = 1;
*(volatile uint32_t *)(uintptr_t)(a + 4u) = th;      /* ← writes even if the backup was dropped */
...
ogate_record_ram_write(og_live_addr, og_live_old, &og_live_n, 8, a, v);
og_live_applied = 1;
*(volatile uint32_t *)(uintptr_t)a = nv;             /* ← same */
```

`ogate_revert_impl()` restores **only** from `og_enclive_addr[]` / `og_live_addr[]`
(`ogate.c:4457-4472`). So any match found after the 16th (resp. 8th) slot is patched
every second, during recording, and **is never restored** - "Disable / Revert all"
reports success while Canon RAM stays modified until reboot.

Reachability: the arrays are filled with *distinct addresses*, and they are only reset by
`ogate_live_apply()`/revert. A normal run finds far fewer than 16 (the QEMU harness sees
5 pairs), so this is latent rather than certain - but the asymmetry with
`ogate_live_apply()` is a defect and the fix is one `continue`.

### D2 (S2) — "Verify patches" checks 5 of 27 groups and reports "5/5 PATCHED"

`ogate_verify()` (`ogate.c:3778`) logs:

```
==== OGATE VERIFY (5 patch groups) ====
...
==== VERIFY: %d/5 groups PATCHED ====
```

It only looks at `pbidx`, `enccls`, the seven 4K records, `imgsz`, and one more. The
module applies **27** groups (`og_sblob`, `og_timing`, `og_sapall`, `og_mvraw`,
`og_sapio`, `og_obi`, `og_shditg`, `og_cshd`, `og_mnav`, `og_postdev`, `og_encpool`,
`og_canvas`, `og_ae`, `og_orcap`, `og_orcactl`, `og_devpath`, ...).

This matters because "Verify patches (log)" is the **only** on-camera diagnostic a user
has after a failed take: it can say *"5/5 PATCHED"* while 22 groups never applied. The
per-group `*_applied` flags already exist and would be trivial to print.

### D3 (S3) — 28 `*_applied` flags maintained by hand; one is already missing

The "nothing applied" guard at `ogate.c:4169-4178` is a 32-term `if (!a && !b && ...)`
chain, and each group must also be reverted in the body and again in `ogate_deinit()`.
Comparing the flags the module declares against the ones in that chain:

- 28 `static int og_*_applied` flags are declared;
- **27** appear in the guard chain;
- **`og_lv_win_applied` is missing.**

Today that is benign only by accident: `ogate_lv_win_apply()` has exactly one caller,
`ogate_postdev_apply()` (`ogate.c:2614`), which sets `og_postdev_applied` immediately
before it - so the chain is satisfied through the other flag, and
`ogate_lv_win_revert()` is reached at `ogate.c:4369`. Any future standalone caller (a
menu item, a partial-apply retry) would make "Disable / Revert all" answer *"OG: nothing
applied"* and leave Canon's LiveView window rewritten.

This is the structural problem behind D2 as well: adding one patch group means editing
four places correctly, with no compile-time check that they agree. Encoding the groups as
a table (`{flag_ptr, revert_fn, name}`) and iterating would make D2 and D3 impossible.

### D4 (S3) — ~97 KB of heap is held permanently, never freed

Eight cached copy buffers are allocated on first use and **never freed**, not even in
`ogate_deinit()` (9 `malloc` sites, 1 `free` - the temporary `bufs[]` in
`ogate_apply_cells`):

| buffer | bytes |
|---|---|
| `og_dev_copy` = `OG_DEV_COUNT(32) * OG_DEV_STRIDE(0x57C)` | 44 928 |
| `og_md_copy` = `OG_MD_SIZE(0x1428)` | 5 160 |
| `og_mvraw_copy` = `OG_MVRAW_HI - OG_MVRAW_LO` (0x2E20) | 11 808 |
| `og_devpath_copy` = `85 * 0x190` | 34 000 |
| `og_post_copy` + `og_crop_copy` = `5*0x110 + 2*0xA0` | 1 680 |
| `og_sapio_copy` + `og_obi_copy` = `50*12*2 + 86*8` | 1 888 |
| **total** | **~99 464 B (~97 KB)** |

Every one of the eight `malloc`s *is* NULL-checked, so this is a footprint issue, not a
crash. But this port already fights for memory (its own notes: an 86 KB `.bss` growth
trips `MINIMUM_USER_MEM_LEFT`; a 400+ KB `fio_malloc` in the property-manager context
crashed the camera), and the copies are only needed while a patch group is applied.
Freeing them in `ogate_revert_impl()`/`ogate_deinit()` would hand ~97 KB back.

### D5 (S4) — stale count in a comment
`ogate.c:2099` still says *"Verify ALL 7 DIGIC cells + **5** CMOS cells"*; the array and
all three loops (verify, write, restore at `:1921/:1930`, `:2100/:2114`, `:2129/:2135`)
were correctly updated to **9** when the four extra ModeInit words were added. Only the
comment is stale - the code is consistent, which was worth checking because a
verify-N-write-M mismatch would be exactly the bug this design is meant to prevent.

## What is *not* a bug (checked and clean)

- **`CONFIG_R8` is defined.** `platform/Makefile:52` passes `-DCONFIG_$(MODEL)=1`, so all
  56 `#ifdef CONFIG_R8` blocks in `src/` are live (the R8 LiveView readout table in
  `src/raw.c:933` is compiled).
- **No duplicate or out-of-ROM stubs.** All 118 `THUMB_FN` entries have unique addresses
  and names; the only two outside the ROM range are the documented RAM-module RPC pair,
  and the only odd address is the documented `0xe9999999` placeholder.
- **`apply_patches()` size guard** works on R8 via the family macro: `CONFIG_DIGIC_X`
  implies `CONFIG_DIGIC_678X`, so the `size < 4` rejection at `src/patch.c:103` applies.
- **Every `stubs.S` address was audited.** Of the 118 `THUMB_FN` entries:
  no duplicate address, no duplicate name, none falls outside the ROM range except the
  two documented RAM-module RPC entries, none points into string/data (0 hits with a
  >=75 % printable-byte heuristic), no pair is closer than 4 bytes, and the four pairs
  closer than `0x20` are genuine tiny wrappers verified by disassembly
  (`_alloc_dma_memory` @`0xe086b94c` = `mov r1,r0; movs r0,#32; b.n ...`,
  `_free_dma_memory` @`0xe086b952` = `b.n ...`, and the four `MemToMemE1_*` helpers
  @`0xe0dd1296..12c6`).
- **`platform/R8.150/fps-engio_per_cam.c` is complete and consistent with its header:**
  all three declared getters are defined, and `FPS_REGISTER_A 0xD2408198` /
  `+4 = 0xD240819C` match the sensor line-time registers the Open Gate work already
  touches, so the fps-override backend reads the right words.
- **The boot breakpoints in `consts.h:9-18` are accurate.** `BR_BR_CSTART 0xe01000b0`
  really is `ldr r0,[pc,#56]; orr r0,#1; bx r0` - an *indirect* branch, exactly as the
  comment says (hence "we must patch"), and `BR_BZERO32 0xe010013c` really is
  `bl 0xe086c6c0`, which is the same `bzero32` bound in `stubs.S:39`. The boot-patching
  table therefore points at the instructions it claims to.
- **`platform/R8.150/afma.h` + `afma-dx.c` are accurate.** I re-disassembled the two
  claimed entry points and the literal pool: `0xE0826776` really is
  `push {r4,lr}; cbz r0; ldr r4,=0x15130; movs r2,#17; ldr r0,[r4,#4]; adds r0,#0x98;
  blx memcpy; movs r0,#2; strb.w r0,[r1,#0xA8]; ldr r0,=0x8004001B; adds r0,#12;
  b.w 0xE085AFDE`, and `0xE08267AE` is the 17-byte copy back out. The literals at
  `0xE0826914`/`0xE0826918` are `0x00015130` and `0x8004001B`, so `+12 = 0x80040027` is
  the right property id. The header's 17-byte map matches what the code writes. This is
  the best-verified piece of the port and the model the rest should follow.
- **`get_mlu()` returning 0 is correct, not a stub:** R8 is mirrorless, so there is no
  mirror lock-up; the only users (`lightsensor.c`, `flexinfo.c`) treat 0 as "no MLU",
  which is the right answer.
- **The R8 GUI/REC shims are documented, not silent:** `gui.c:88` swallows unhandled
  ML-menu events on purpose, `GUI_MSG_DONE` hands the event back to `GuiMainQueue`
  (`gui.c:129`), and the `msg_queue_550d` field name is reused for R8's `GuiMainQueue`
  (`gui.c:150`, comment says so).
- **Property writes are gated correctly**: `is_prop_allowed()` is checked before any
  length/assert work, and the whitelist holds exactly two properties, each with a
  read-back story.

---

## Suggested order of work

1. **S1-1** — make the EDMAC stubs return an error (or `#undef` them and let the link
   fail). Today a user can enable `silent` and get a silent failure.
2. **D1** — make `ogate_live_repatch()` skip the write when `ogate_record_ram_write()` cannot
   record the backup (same `continue` the one-shot path already uses), so a revert is
   always complete.
3. **M1** — clamp `res_x`/`res_y` so the EDMAC 16-byte rule always holds for
   10/12-bit uncompressed recording, instead of asserting (the assert does not stop the
   recording, so today the failure is silent).
4. **S1-3** — implement `cfn_get_af_button_assignment()` from Canon's CFn data, or
   make the menu dependency checks treat "unknown" explicitly instead of 0.
5. **S1-2** — either find the real MVR struct (decompile `MVR_Initialize`, as the
   comment says) or compile the MVR-dependent blocks out for R8; at minimum stop
   printing a hard-coded `70%` and stop dereferencing `*(0x1ed8)`.
6. **S3-6 / S3-7** — say in `features.h` that the MVR layer is unverified and that the
   MMU patch tables are intentionally empty (no early ROM hooks on R8). Both currently
   look like omissions rather than decisions.
7. **S2-1** — rewrite the `features.h` SGI/MMU comment to match the code (or `#undef`
   `CONFIG_SGI_HANDLERS` if SGI is genuinely unwanted).
8. **S2-2 / S4-4** — re-verify the three 1.4.0 tables on 1.5.0 and fix the stale
   version headers and guard comments.
9. **S3-1/S3-2** — replace the two magic addresses with explicit, validated bindings.
10. **S3-9** — log `event->param` for the diagonal presses once, then either delete the
   "doesn't exist on R8" comment or `#undef` those six codes so the dead `case` labels go
   away with the compiler's help.
11. **S4-1** — make `modules.included` match the set that is actually tested.

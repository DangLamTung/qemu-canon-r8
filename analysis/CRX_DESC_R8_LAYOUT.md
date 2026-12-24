# R8 1.5.0 — `ALGSMGR_StartEncode` 0x58-byte descriptor: field map

Scope: `qemu_model/flash/gang100.bin`, base `0xE0000000`, Thumb-2.
Function: `ALGSMGR_StartEncode = 0xE0A2D0EC`.
Canon callers analysed:

* caller 1: `0xE05AF904` inside `0xE05AF624` (the `MovieDS::EncDrvWrapperRaw.c` module; see
  the file-name string at `0xE05AF14C`).
* caller 2: `0xE07B50CE` inside `0xE07B4FF2` (the `MovieDS::MovieRecorder.c` module; file-name
  string at `0xE07B4D64`).

This document is static RE only. No ROM/byte was changed. Every row below cites at least one
instruction address. Guesses are explicitly marked **GUESS**.

---

## 0. TL;DR

* The descriptor is **22 words / 0x58 bytes**. `StartEncode` copies it verbatim and only looks at
  word 0 (a type selector); it does **not** validate width/height/bpp/address. Those are checked
  later by `algsmgrEncInit` (`0xE088280C`) / `CRawEncIni` (`0xE088F4BC`).
* The 64-bit field at **+0x18/+0x1C is the input frame's IBus address**, not an output buffer.
  Proof: caller 2 patches exactly `+0x18/+0x1C` from a table of 64-bit addresses
  (`0xE07B5032..0xE07B503C`, table `0xE102F220`, entries e.g. `0x000000031F850000`).
  Output rings are created by algsmgr and returned through the callback (`GetRingList`), so a
  descriptor normally contains **no output address**.
* The layout is compatible with the EOS R 11-word descriptor for the first 0x2C bytes:
  `{type, width, height, 0, 0, bpp, addr_lo, addr_hi, stride_pixels, ...}`.
  R8 appends tile/stride/profile words at `+0x2C..+0x54`.
* For **C-RAW** specifically, `CRawEncIni` requires: `desc[0]` in `0x0D..0x0F`,
  `desc[0x14] == 14`, `desc[0x2C] == 0x13`; for plain lossless use `desc[0] <= 0x0C` and
  `desc[0x2C] == 0` (`0xE08828CA..0xE08828DE`, `0xE088F596..0xE088F5B2`).

---

## 1. Caller 1 — who is r4 / r5 / r6, and who calls it

### 1.1 Function and arguments

`0xE05AF624` is the function that builds the descriptor on the stack:

```
E05AF624  push.w {r4,r5,r6,r7,r8,lr}
E05AF628  mov    r7, r2              ; not a count; overwritten below
E05AF62A  sub    sp, #0xb0
E05AF62C  mov    r8, r3
E05AF62E  mov    r5, r0              ; r5 = this/object
E05AF630  bl     0xE05AF35E          ; r4 = frame-record lookup
```

* **r5 = the object** (`MovieDS::EncDrvWrapperRaw`). Confirmed at `0xE05AF62E`.
* **r6 = r5 + 0x2F000**, a large embedded sub-struct:
  `0xE05AF7C4 add.w r6, r5, #0x2f000`.
  `[r6+0xF3C]` is therefore `[obj+0x2FF3C]`, a pointer to the raw/frame-info object
  (`0xE05AF802 ldr.w r0,[r6,#0xf3c]`).
* **r4 = frame record + 0x130**, found by `0xE05AF35E`. That helper scans 0x78 records of
  stride **0x1E0** at `obj+0x130`, compares the 64-bit key at record+0x190, and returns
  `obj + index*0x1E0 + 0x130`:
  `0xE05AF362`, `0xE05AF36A`, `0xE05AF394..0xE05AF3A0`.
  So in the descriptor sources, `r4+0x28` means `record+0x158`, `r4+0x68` means
  `record+0x198`, etc.
* **n is not an argument**: `0xE05AF806 movs r7,#1`; if `[r5+4] == 2` it becomes 2 at
  `0xE05AF882`. That is why the function can pass n = 1 or n = 2. The second descriptor starts
  at `sp+0x58` (`0xE05AF886`, `0xE05AF88E`, ...).
* `r8` (arg3) is only stored; it does not contribute to the descriptor.
* Explicit signature of `0xE05AF624`: `r0 = obj`; `r1` is not read by this function;
  `r2:r3` is the 64-bit key compared against `record+0x190` by `0xE05AF35E`
  (`0xE05AF36E..0xE05AF376`: `ldrd r5,r4,[r4,#0x190]; eors r5,r2; eors r4,r3; orrs; beq`).
  `0xE05AF926` itself takes `r0 = obj`, `r1 = pointer to a 16-byte request/key block`
  (`0xE05AF952 ldrd r2,r3,[r7]`); its remaining arguments are passed through to the inner
  function (`0xE05AF92C`, `0xE05AF962 str r8,[sp,#0xc]`).

### 1.2 Who calls it

* `0xE05AF624` is called from **`0xE05AFA3E`**, inside `0xE05AF926`:
  `0xE05AFA3C mov r0,r6` / `0xE05AFA3E bl 0xE05AF624`.
* `0xE05AF926` has **no direct BL caller**; its address appears only in a literal/vtable slot at
  `0xE05AFCF4` (`... e05af927 ...`). It is a virtual/registered method of
  `MovieDS::EncDrvWrapperRaw`:
  `0xE05AF92A movs r6,r0`, `0xE05AF92C mov r7,r1`, `0xE05AF94E blx 0xE0772638` (modulo 0x78
  record index), `0xE05AF978..0xE05AF980` (log), `0xE05AF9E0..0xE05AF9FC` (copy record fields),
  `0xE05AFA70..0xE05AFA7C` (bump counters).
* The caller's caller is the movie recorder / encoder-wrapper class, not a still-photo-only
  path. The module’s own strings are `MovieDS::EncDrvWrapperRaw.c` (`0xE05AF14C`) and
  `Current/MovieDriverWrapper/Prima/EncDrvWrapperRaw.c` (`0xE05AF168`).

### 1.3 What record+0x158 really is

`record+0x158` (descriptor `+0x18/+0x1C`) is a **64-bit memory handle allocated for the frame**:

```
E05AC4E2  movw r0,#0x35f
E05AC4E6  ldr  r1,[sp,#0xc]        ; size
E05AC4EA  str  r0,[sp]             ; tag/id
E05AC4EC  movs r0,#0xb
E05AC4EE  mov.w r2,#0x10000
E05AC4F2  bl   0xE0771168          ; allocator returning 64-bit IBus handle
E05AC4F6  strd r0,r1,[r4,#0x158]   ; record+0x158 = 64-bit address
```

Later the record is copied and the address is carried forward:
`0xE05AF9E0 ldrd r1,r2,[r4,#0x28]` / `0xE05AF9EC strd r1,r2,[r0,#0x158]`.
So `+0x18/+0x1C` is a **frame/input buffer address**, not a counter and not an output ring.

---

## 2. Caller 2 — the object at `obj+0xAA20`

### 2.1 The caller

`0xE07B4FF2` is the `Algs StartEncRequest` method (strings `Encode(RAW)` at `0xE07B5364`,
`Algs StartEncRequest FrameNo:%d` at `0xE07B5370`, `Algs StartEncRequest MainAddr:...` at
`0xE07B5390`).

```
E07B4FF2  push.w {r3,r4,r5,r6,r7,r8,sb,lr}
E07B4FF6  add.w  r6,r0,#0xa000
E07B4FFA  mov    r5,r0
...
E07B50C8  movw   r0,#0xaa20
E07B50CC  add    r0,r5                ; r0 = obj+0xAA20
E07B50CE  bl     0xE0A2D0EC            ; StartEncode(desc=obj+0xAA20, n=1, cb, ctx)
```

`r1` is set to 1 at `0xE07B50BA`, the callback is loaded at `0xE07B50B8` (literal
`0xE07B53BC` -> `0xE07B4F6B`, the `testAlgsEncCompleteCBR`/completion callback), and `r3` is
`[slot+0xA7C]` (`0xE07B50C4`). So this is a **one-descriptor request at a fixed member offset**.

### 2.2 The object and its default descriptor

* The object is a **0xAAF0-byte allocation**:
  `0xE07BC2E6 movw r5,#0xaaf0` / `0xE07BC2EA mov r0,r5` / `0xE07BC2EC bl 0xE086A0A0`
  (malloc) / `0xE07BC2F4 bl 0xE086C6C0` (bzero). The global holding it is `[r4+0x20]`
  (`0xE07BC2E0`).
* The descriptor block is at **obj+0xAA20** and is exactly 0x58 bytes. It is initialised by
  `0xE07C1E5E`, which is called from the MovieRecorder dispatcher at `0xE07BC2A2`:

```
E07C1E8C  movw r0,#0xaa10
E07C1E90  movs r1,#0x58
E07C1E92  adds r4,r5,r0             ; r4 = obj+0xAA10
E07C1E94  add.w r0,r4,#0x10         ; r0 = obj+0xAA20
E07C1E98  bl   0xE086C6C0           ; bzero(desc, 0x58)
E07C1E9C  movs r0,#0x10
E07C1E9E  str  r6,[r4,#0x34]        ; +0x24 = 0
E07C1EA0  str  r0,[r4,#0x10]        ; +0x00 = 0x10
E07C1EA2  movs r0,#0xc
E07C1EA4  str  r0,[r4,#0x24]        ; +0x14 = 12
E07C1EA6  movw r0,#0x176a
E07C1EAA  strd r6,r0,[r4,#0x38]     ; +0x28 = 0, +0x2C = 0x176A
E07C1EAE  movw r0,#0xb46
E07C1EB2  str  r0,[r4,#0x18]        ; +0x08 = 0x0B46
E07C1EB4  mov.w r0,#0x1560
E07C1EB8  str  r0,[r4,#0x14]        ; +0x04 = 0x1560
E07C1EBA  movw r0,#0x1610
E07C1EBE  str  r6,[r4,#0x1c]        ; +0x0C = 0
E07C1EC0  str  r6,[r4,#0x20]        ; +0x10 = 0
E07C1EC2  str  r0,[r4,#0x30]        ; +0x20 = 0x1610
```

So caller 2 leaves `+0x0C, +0x10, +0x18, +0x1C, +0x24, +0x28, +0x30, +0x34, +0x38,
+0x3C, +0x40, +0x44, +0x48..+0x54` at zero at init, except the constants listed above.
Because `+0x00 = 0x10`, this block is a **different codec family** (not the CRaw/CRX path:
if type > 0x0F reached `algsmgrEncInit` it would assert at `0xE08828E0..0xE08828EC`). Do not copy its numeric
constants as raw geometry without checking the type.

### 2.3 The only per-frame patch: +0x18/+0x1C

Before every `StartEncode` call the code fills the 64-bit address from a ring table:

```
E07B502C  ldr  r0,[pc,#0x31c]       ; -> 0xE102F220, table of 64-bit frame addresses
E07B502E  add.w r0,r0,r7,lsl #3
E07B5032  ldrd r1,r0,[r0]           ; r1 = low32, r0 = high32
E07B5036  str.w r1,[r2,#0xa38]      ; r2 = obj+0xA000 -> desc+0x18
E07B503A  str.w r0,[r2,#0xa3c]      ; desc+0x1C
```

The table at `0xE102F220` contains real 64-bit IBus addresses, e.g.
`0x000000031F850000`, `0x0000000322550000`, `0x0000000325250000`.
This is direct proof that **desc+0x18/+0x1C = input frame address in 64-bit IBus form**.

`+0x24` is never patched by caller 2 after the init (`0xE07C1E9E` writes 0). The
`E07B4FF2` path only patches `+0x18/+0x1C`.

---

## 3. Field table (22 words; sub-fields called out)

Notation: `obj` = caller 1 `r5`; `rec` = caller 1 `r4 - 0x130` (the 0x1E0-stride frame
record); `[F3C]` = `[obj+0x2FF3C]`.
Confidence is about the **meaning**, not about the source offset (the source offsets are
high-confidence instruction reads).

| Offset | Caller 1 source | Caller 2 source | Meaning | Confidence | Evidence (instruction addresses) |
|---|---|---|---|---|---|
| `+0x00` | `[F3C]+0x1C` | `0x10` | **Type / codec profile selector.** `StartEncode` dispatches on it: 0..12 -> request+0x50=0xBE; 13..22 -> 0x64. | high (type), low (enum) | `E05AF80C..E05AF812`; `E07C1E9C..E07C1EA0`; TBB `E0A2D1C4..E0A2D1CA`, table `E0A2D38C..E0A2D3A2`; `E0A2D3A8` (0xBE), `E0A2D3F8` (0x64) |
| `+0x04` | `obj+0xD0` | `0x1560` | **Image width in pixels** (first width input to algsmgr/EncIni); also divided by request+0x24 to form the tile-width count. | high | `E05AF814..E05AF818`; `E07C1EB4..E07C1EB8`; `E088283C..E0882854`; `E088F3F0..E088F3FA`; `E089BF10..E089BF18` |
| `+0x08` | `obj+0xD4` | `0x0B46` | **Image height in pixels** (second dimension); EncIni cfg+0x04/+0x0C, copied to hardware sp+2/sp+6. | high | `E05AF81A..E05AF81E`; `E07C1EAE..E07C1EB2`; `E088F3F0..E088F3FE`; `E089BF1E..E089BF22` |
| `+0x0C` | `obj+0xD8` | `0` (bzero) | **Horizontal offset / padding added to width** in the EncSet layer. Set 0 for a packed full-width frame. | med | `E05AF820..E05AF824`; bzero `E07C1E98`; width formula `E088232E..E0882344` (`mla r0,r0,r2,r1`, `strh [r4,#0xa]`) |
| `+0x10` | `obj+0xDC` | `0` (bzero) | **Height as consumed by the EncSet layer** (`EncSet+0x0C`). For CRaw also set to H; this is the second, hardware-facing height. | med | `E05AF826..E05AF82A`; bzero `E07C1E98`; `E0882346..E088234C` (`strh r1,[r4,#0xc]`) |
| `+0x14` | `obj+0xE8` | `0x0C` | **Bit depth / bpp (byte field).** `CRawEncIni` reads it with `ldrb` and requires 8..14; line bytes = width*bpp/8. | high | `E05AF82C..E05AF830`; `E07C1EA2..E07C1EA4`; `E0882862..E0882866`; `E088F554..E088F566`; `E08828A4..E08828B6` |
| `+0x18` | `rec+0x158` low32 (`r4+0x28`) | low32 of 64-bit ring-table entry | **Input frame IBus address, low 32 bits.** | high | `E05AF832..E05AF836`; `E05AC4F2..E05AC4F6`; `E07B5032..E07B5036`; table `E102F220` |
| `+0x1C` | `rec+0x158` high32 | high32 of the same entry | **Input frame IBus address, high 32 bits** (e.g. `0x00000003`). | high | `E05AF832..E05AF836`; `E07B5032..E07B503A`; `E07B50CE` call |
| `+0x20` | `obj+0xE0` | `0x1610` | **Line stride in pixels** (not bytes). The encoder computes line bytes = `desc[0x20] * bpp / 8`. Set to W for a packed frame. | high | `E05AF83A..E05AF83E`; `E07C1EBA..E07C1EC2`; `E08828A4..E08828B6` (`muls r0,r2,r0; lsrs r0,r0,#3; strh [sp,#0x7c]`) |
| `+0x24` | `[F3C]+0x18` | `0` (bzero) | **Image/allocated height for the header path** (EncIni cfg+0x30). Not validated by EncIni; usually H. | med | `E05AF802..E05AF80A`; `E07C1E9E`; `E08828BE..E08828C2` |
| `+0x28` | `[F3C]+0x20` | `0` (bzero) | Unknown extra (tile count / buffer id / row group). Not read by the traced EncIni/EncSet builders; leave 0 unless copying a Canon dump. | low | `E05AF840..E05AF846`; bzero `E07C1E98`; no read in `E088280C..E0882934` or `E088223E..E0882360` |
| `+0x2C` | `[F3C]+0x24` | `0x176A` | **Codec profile/version.** For C-RAW it must be `0x13`; for plain lossless it must **not** be `0x13` (set 0, otherwise EncIni enters the C-RAW validation branch and demands mode 3). Caller 2's value belongs to another codec. | high (CRaw profile), low (caller 2) | `E05AF848..E05AF84E`; `E07C1EA6..E07C1EAA`; `E08828C2`; `E088F596..E088F5B2` |
| `+0x30` | `rec+0x198` (`r4+0x68`) | `0` (bzero) | **Packed tile geometry / tile size.** Low 16 bits and high 16 bits are written together from the frame geometry table; the next field `rec+0x19A` is multiplied with `rec+0x198`. Best guess: `(tile_h << 16) \| tile_w`. | med (it is tile-related), low (exact packing) | `E05AF850..E05AF852`; `E05B1A88..E05B1A8E` (writes rec+0x198); `E05B1A20..E05B1A2E` (`muls r0,r1,r0`); bzero `E07C1E98` |
| `+0x34` | `rec+0x1A0` (`r4+0x70`), u16 | `0` (bzero) | **Line offset / stride word 4** for EncSet (`EncSet+0x14`). 0 for one packed plane. | med | `E05AF860..E05AF864` (u16 load); `E08822FA..E0882306` (`strh r0,[r4,#0x14]`) |
| `+0x36` | `rec+0x19C` (`r4+0x6C`), u16 | `0` (bzero) | **Line offset / stride word 5** for EncSet (`EncSet+0x16`). 0 for one packed plane. | med | `E05AF858..E05AF85C` (u16 load); `E0882308..E088230E` (`strh r0,[r4,#0x16]`) |
| `+0x38` | `rec+0x19C` (`r4+0x6C`), u32 | `0` (bzero) | Same value as +0x36 but as a 32-bit word; consumed as a low-u16 stride/offset by the traced path. | low | `E05AF854..E05AF856`; `E0882308..E088230E` |
| `+0x3C` | `rec+0x1A4` (`r4+0x74`) | `0` (bzero) | **Line offset / stride word 0** for EncSet (`EncSet+0x0E`). 0 for one packed plane. | med | `E05AF868..E05AF86A`; `E08822B0..E08822C2` (`strh r3,[r4,#0xe]`) |
| `+0x40` | `rec+0x1A8` (`r4+0x78`), u16 | `0` (bzero) | **Line offset / stride word 1** for EncSet (`EncSet+0x10`); if negative it is replaced by 0. 0 for one packed plane. | med | `E05AF86C..E05AF870`; `E08822C4..E08822CC` (`strh r0,[r4,#0x10]`) |
| `+0x44` | `0` | `0` (bzero) | **Reserved / flags.** Both Canon callers write zero; `StartEncode` only logs it. | low | `E05AF874..E05AF876`; bzero `E07C1E98`; log `E0A2D18A..E0A2D18E` |
| `+0x48` | not written (bzero) | not written (bzero) | **Manager-owned completion callback pointer.** algsmgr loads it and calls it after the job. | high (manager-owned) | bzero `E05AF7FE`, `E07C1E98`; `E08841F2..E0884204` (`ldr r6,[entry+0x48]; blx r6`) |
| `+0x4C` | not written | not written | **Manager-owned callback context for +0x48.** | high (manager-owned) | `E0884206..E088420C` (`ldr r7,[entry+0x4c]`) |
| `+0x50` | not written | not written | **Manager-owned callback pointer 2** (per-buffer/ready callback). | high (manager-owned) | `E088418E..E08841A0` (`ldr r6,[entry+0x50]`) |
| `+0x54` | not written | not written | **Manager-owned callback context for +0x50.** | high (manager-owned) | `E08841A2..E08841A8` (`ldr r7,[entry+0x54]`) |

Notes:

* `+0x34` and `+0x36` are two u16 values inside one 32-bit word; `+0x40` is a u16 and
  `+0x42` is its padding. They are listed separately above because Canon writes them
  separately (`lsrh`/`strh` at `0xE05AF858` and `0xE05AF860`).
* The manager callback slots `+0x48..+0x54` are not part of the caller-supplied value. They are
  filled/used by algsmgr after the descriptor is copied (the table is also the internal
  per-request array; stride 0x58 at `E0884190..E08841A0`).
* **Caveat for `+0x30..+0x40`:** the EncSet builder at `0xE088223E` runs on an internal
  algsmgr copy of the 0x58 entry, after algsmgr has processed the request. It proves that
  those words are *consumed as* line offsets/sizes by the lower layer, but it does not prove
  that the exact values Canon puts there in caller 1 are already final at the `StartEncode`
  boundary. Treat the `+0x30..+0x40` meanings as **medium/low** and prefer a Canon descriptor
  dump for those words.

### 3.1 Negative results — where the sources are *not* written

A full-ROM scan for `STR`/`STRH` to offsets `+0xD0..+0xE8` found no store in the
`EncDrvWrapperRaw` module that writes caller 1's `obj+0xD0..0xE8`. The only nearby clusters
are:

* `0xE05AC2B8`, `0xE05AC2CA`, `0xE05AC2D4`, `0xE05AC2E8` write `+0xE0/+0xE4/+0xE8`, but the
  value written to `+0xE8` is `1` or `2` (`0xE05AC2D4 mov.w r8,#1`; `0xE05AC2E8 movs r6,#2`),
  which cannot be the 8..14 bpp that `CRawEncIni` reads from `desc+0x14`. That cluster is a
  different frame/record class, not caller 1's object.
* `0xE0B27BEC..0xE0B27C28` writes `+0xD0..+0xE8` from sensor crop registers, but the same
  function also writes `+0xF0`, `+0xF4`, `+0xF8`, `+0xFC` and `+0xA000+0x234..`; this is a
  RawPro/crop object, not the `MovieDS::EncDrvWrapperRaw` object. Its `+0xE8` is a 15-bit crop
  value, not bpp.
* `0xE09E98AC..0xE09E98E4` and `0xE0D92D26..0xE0D92D40` are also other classes (they write
  `+0xE0..+0xE8` as part of large object copies, not the movie encoder wrapper).

So `obj+0xD0..0xE8` in caller 1 is populated by code outside this module (a parent-class
setter or a bulk copy). The **consumer** side is fully traced (the 22 `ldr`/`ldrh` reads at
`0xE05AF814..0xE05AF86C`); the producer side is a remaining unknown. This is why the meanings
of `+0x0C/+0x10/+0x28/+0x30..+0x40` are marked below high confidence only where a second
consumer (`0xE088223E`, `0xE088280C`, `0xE088F4BC`) independently confirms them.

Likewise, no static writer was found for the `[F3C]` object fields `+0x18/+0x1C/+0x20/+0x24`
used at `0xE05AF802..0xE05AF84E`; only reads are present in this module. The `[F3C]` pointer
itself is `[obj+0x2FF3C]` (`0xE05AF802`), and access to it is via a 32-bit pointer, so a bulk
copy/setter elsewhere is the likely producer.

---

## 4. `StartEncode` body after `0xE0A2D1C6` (what is actually validated)

`0xE0A2D0EC` is a thin IPC wrapper. It does **not** validate geometry:

```
E0A2D0F2  ldr.w sb,[pc,#0xd8]        ; sb = &MEM(0x12938) (algsmgr manager)
E0A2D0FE  ldr r0,[sb]; E0A2D102 cbnz ; assert line 0xB2 if manager == 0
E0A2D112  cmp r7,#3
E0A2D114  bls ...                    ; n <= 3, else assert line 0xB3
E0A2D124  movs r0,#0x70
E0A2D126  bl   0xE086A0A0            ; malloc(0x70) request
E0A2D12A  movs r1,#0x70
E0A2D12E  bl   0xE086C6C0            ; bzero(request,0x70)
E0A2D132  movs r1,#0x58
E0A2D134  mul  r0,r7,r1              ; n * 0x58
E0A2D13A  bl   0xE086A0A0            ; malloc(n*0x58)
E0A2D140  mov  r1,r8
E0A2D144  bl   0xE086C580            ; memcpy(copy, caller_desc, n*0x58)
E0A2D1B2  strd r0,r7,[r5,#0x14]      ; request+0x14=0, request+0x18=n
E0A2D1B8  str  r0,[r5,#0x20]         ; request+0x20=0
E0A2D1BA  strd sl,fp,[r5,#0xc]       ; request+0x0C=callback, +0x10=ctx
E0A2D1BE  ldr  r0,[r5,#8]            ; r0 = copied descriptor array
E0A2D1C0  ldr  r1,[r0]               ; r1 = desc[0]
E0A2D1C2  movs r0,#0xbe
E0A2D1C4  cmp  r1,#0x17
E0A2D1C6  bhs  0xE0A2D1CA
E0A2D1C8  b    0xE0A2D38C            ; TBB [pc,r1], table at 0xE0A2D390
```

The TBB table at `0xE0A2D390` is:

```
0xE0A2D390: 0c 0c 0c 0c 0c 0c 0c 0c 0c 0c 0c 0c 0c 34 34 34 34 34 34 34 34 34 34 ...
```

Therefore:

* type **0..12** -> `0xE0A2D3A8` (r0 remains `0xBE`);
* type **13..22** -> `0xE0A2D3F8` (`movs r0,#0x64; b 0xE0A2D3A8`);
* type **>= 23** -> `0xE0A2D3A8` directly (`0xBE`).

At `0xE0A2D3A8` the value goes into **request+0x50** (`str r0,[r5,#0x50]`), then:

```
E0A2D3AE  movs r2,#2
E0A2D3B0  ldr.w r1,[sb]
E0A2D3B8  ldr  r0,[r1,#4]            ; manager queue
E0A2D3BA  bl   0xE0845720            ; post message (event type 2, payload request, size 0x70)
```

On post failure it frees the request/copy and asserts at line `0x100`
(`E0A2D3C4..E0A2D3EC`). On success it returns the post status (`E0A2D3F0..E0A2D3F4`).

**Consequence:** a descriptor with a wrong width/height/bpp still returns success from
`StartEncode`; the rejection/assert happens later inside the algsmgr worker, when
`algsmgrEncInit` / `CRawEncIni` runs. The only immediate descriptor check is `desc[0]`
(used as a class selector, not rejected) and `n <= 3`.

### 4.1 Where the real geometry validation happens

`algsmgrEncInit` (`0xE088280C`) reads the descriptor entry at `index*0x58`:

```
E088283C  ldr  r0,[desc+0x04]        ; width
E0882848  ldr  r0,[desc+0x08]        ; height
E088284C  ldr  r1,[request+0x24]     ; divisor (horizontal tile count)
E0882850  blx  0xE0772638            ; quotient/remainder
E0882854  str  r0,[sp,#0x20]         ; cfg+0x08 = width/divisor
E0882864  ldrb r0,[desc+0x14]        ; bpp
E0882866  strb r0,[sp,#0x28]         ; cfg+0x10 = bpp
E08828A4  ldr  r0,[desc+0x20]        ; stride in pixels
E08828AE  ldrb r2,[sp,#0x28]         ; bpp
E08828B2  muls r0,r2,r0
E08828B4  lsrs r0,r0,#3              ; line bytes = stride*bpp/8
E08828B6  strh r0,[sp,#0x7c]         ; cfg+0x3C
E08828BE  ldr  r0,[request+0x2c]
E08828C2  str  r0,[sp,#0x4c]         ; cfg+0x34 = desc+0x2C (profile)
E08828CA  ldr  r0,[desc+0x00]        ; type/mode
E08828CE  cmp  r0,#0xc
E08828D0  bhi  ...
E08828D2  str  r1,[sp,#0x44]         ; <=0xC -> mode 0
E08828DA  movs r0,#3
E08828DC  str  r0,[sp,#0x44]         ; 0xD..0xF -> mode 3
E08828E8  mov.w r3,#0x608
E08828EC  bl   0xE086C690            ; >0xF -> ASSERT
```

Then `CRawEncIni` (`0xE088F4BC`) validates the generated cfg:

```
E088F554  ldrb r0,[cfg+0x10]; cmp #8  ; bpp >= 8
E088F56A  ldr  r0,[cfg+8];   cmp #0x2c; bpp/tile-width < 44
E088F580  ldr  r0,[cfg+0xc]; cmp #0x2c; tile-height < 44
E088F596  ldr  r0,[cfg+0x34]; cmp #0x13
E088F59C  ldr  r0,[cfg+0x2c]; cmp #3
E088F5A2  ldrb r0,[cfg+0x10]; cmp #0xe  ; 14-bit required in the C-RAW branch
E088F5A8  ldr  r0,[cfg+0x38]; cmp #0x10
E088F5AE  ldr  r0,[cfg+0x50]; cmp #1
```

So the real descriptor contract for CRaw is:

* `desc[0x14]` = 14 for the C-RAW branch (8/10/12 are accepted by the generic bpp check,
  but the `cfg[0x34]==0x13` branch forces 14);
* `desc[0x2C]` = 0x13 for C-RAW, otherwise not 0x13;
* `desc[0x04] / tile_count < 44` and `desc[0x08] < 44` after the cfg build (this is why
  Canon’s tile count / height values are small enough);
* `desc[0x00]` in 0..0xC (lossless mode 0) or 0xD..0xF (mode 3 / C-RAW).

---

## 5. What our C-RAW recorder must put in each field

Assumptions for this section:

* frame `W x H`, packed Bayer, little-endian;
* 14-bit or 10-bit input (`bpp` = 14 or 10);
* 64-bit Canon IBus address `addr` (low32/high32), e.g. `0x000000031F850000`;
* one descriptor, `n = 1`;
* callback and context are passed to `StartEncode`, **not** inside the descriptor.

### 5.1 Minimum / known-good prefix (first 0x2C bytes, EOS R layout)

This is the part confirmed both by the EOS R port and by the R8 instruction trace.

| Offset | Value for W x H, bpp | Why |
|---|---|---|
| `+0x00` | `0` for lossless; `0x0D`, `0x0E` or `0x0F` for C-RAW | `CRawEncIni` maps <=0xC to mode 0 and 0xD..0xF to mode 3 (`E08828CA..E08828DE`). |
| `+0x04` | `W` | image width (`E088283C`, `E088F3F0..E088F3FA`). |
| `+0x08` | `H` | image height (`E0882848`, `E088F3F0..E088F3FE`). |
| `+0x0C` | `0` | added to width in the EncSet layer (`E088232E..E0882344`); must be 0 or the width becomes `W + x`. |
| `+0x10` | `H` (recommended; 0 also worked on EOS R) | hardware-facing height (`E0882346..E088234C`). |
| `+0x14` | `14` or `10` | bit depth byte; `ldrb` at `E0882864`, checks at `E088F554`. |
| `+0x18` | `addr & 0xFFFFFFFF` | input frame address low; patched from a 64-bit table in caller 2 (`E07B5032..E07B5036`). |
| `+0x1C` | `addr >> 32` | input frame address high (`E07B503A`). |
| `+0x20` | `W` | line stride in **pixels**; line bytes = `W*bpp/8` (`E08828A4..E08828B6`). |
| `+0x24` | `H` | EncIni cfg+0x30; for the header path (`E08828BE..E08828C2`). |
| `+0x28` | `0` | not consumed by the traced path; leave 0. |

### 5.2 R8 extension (`+0x2C..+0x54`)

Canon caller 1 fills these; caller 2 leaves most at 0. For our first hardware test, use the
following conservative values and mark the uncertain ones as knobs.

| Offset | Value | Notes |
|---|---|---|
| `+0x2C` | `0` for lossless; **`0x13` for C-RAW** | C-RAW validation path (`E088F596..E088F5B2`). |
| `+0x30` | `0` or `((uint32_t)H << 16) \| W` | **GUESS** packed tile geometry (caller 1 takes it from `rec+0x198`; `E05B1A8A`, `E05B1A20..E05B1A2E`). Start with 0; if the encoder rejects/uses a wrong tile, try `(H<<16)\|W`. |
| `+0x34` | `0` | line offset/stride word 4 (`E08822FA..E0882306`). 0 for one packed plane. |
| `+0x36` | `0` | line offset/stride word 5 (`E0882308..E088230E`). 0 for one packed plane. |
| `+0x38` | `0` | same as +0x36 widened to 32 bits (`E0882308..E088230E`). |
| `+0x3C` | `0` | line offset/stride word 0 (`E08822B0..E08822C2`). 0 for one packed plane. |
| `+0x40` | `0` | line offset/stride word 1 (`E08822C4..E08822CC`). 0 for one packed plane. |
| `+0x44` | `0` | reserved / flags; both callers write 0. |
| `+0x48` | `0` | manager-owned callback; must be zero in the caller’s descriptor. |
| `+0x4C` | `0` | manager-owned callback context. |
| `+0x50` | `0` | manager-owned callback 2. |
| `+0x54` | `0` | manager-owned callback 2 context. |

### 5.3 Concrete C initialisation

```c
/* 22 words = 0x58 bytes.  All fields are little-endian. */
struct craw_desc {
    uint32_t type;       /* +0x00 */
    uint32_t width;      /* +0x04 */
    uint32_t height;     /* +0x08 */
    uint32_t x_offset;   /* +0x0C */
    uint32_t height2;    /* +0x10 */
    uint32_t bpp;        /* +0x14, only low byte read */
    uint64_t addr;       /* +0x18 / +0x1C, Canon IBus 64-bit */
    uint32_t stride_px;  /* +0x20 */
    uint32_t height3;    /* +0x24 */
    uint32_t reserved28; /* +0x28 */
    uint32_t profile;    /* +0x2C: 0 lossless, 0x13 C-RAW */
    uint32_t tile_wh;    /* +0x30, GUESS packed tile geometry */
    uint16_t stride34;   /* +0x34 */
    uint16_t stride36;   /* +0x36 */
    uint32_t stride38;   /* +0x38 */
    uint32_t stride3c;   /* +0x3C */
    uint16_t stride40;   /* +0x40 */
    uint16_t flags42;    /* +0x42 padding */
    uint32_t flags44;    /* +0x44 */
    uint32_t mgr48;      /* +0x48 manager-owned */
    uint32_t mgr4c;      /* +0x4C manager-owned */
    uint32_t mgr50;      /* +0x50 manager-owned */
    uint32_t mgr54;      /* +0x54 manager-owned */
};

static void fill_desc(struct craw_desc *d, int W, int H, int bpp,
                      uint64_t ibus_addr, int craw)
{
    memset(d, 0, sizeof(*d));
    d->type      = craw ? 0x0E : 0;   /* 0x0D..0x0F = C-RAW mode, 0..0x0C = lossless */
    d->width     = W;
    d->height    = H;
    d->x_offset  = 0;
    d->height2   = H;                 /* recommended; EOS R proved 0 too */
    d->bpp       = bpp;               /* 14 or 10 */
    d->addr      = ibus_addr;         /* 64-bit Canon IBus address */
    d->stride_px = W;                 /* line bytes = W*bpp/8 */
    d->height3   = H;
    d->reserved28= 0;
    d->profile   = craw ? 0x13 : 0;   /* C-RAW requires 0x13 */
    d->tile_wh   = 0;                 /* GUESS: try ((H<<16)|W) if needed */
    /* all stride words / callbacks stay 0 for one packed frame */
}
```

Call with `ALGSMGR_StartEncode(desc, 1, completion_cb, ctx)`; `n` must be 1..3
(`E0A2D112..E0A2D114`).

### 5.4 10-bit note

For 10-bit, `bpp=10` and `stride_px=W` gives line bytes `W*10/8`. If `W*10` is not divisible
by 8, Canon rounds inside the pack unit; the descriptor itself stores the pixel stride, not a
rounded byte pitch. The encoder-init flag (the `+0x1A8+4*id` cache) must be cleared before the
first 10-bit job, otherwise Canon keeps the bpp it configured first (this is outside the
descriptor; see `analysis/CRAW_MLVLITE_NEXT_STEPS.md` and `analysis/CRX_PORT_FROM_EOSR.md`).

### 5.5 What **not** to put in the descriptor

* Do **not** put an output buffer address in `+0x18/+0x1C`. Canon’s own movie path patches it
  with the **input frame** address from `0xE102F220` (`E07B5032..E07B503A`), and the EOS R
  known-good descriptor puts the raw source there.
* Do **not** put an output size or ring count in `+0x44`. Both Canon callers write 0; the
  output ring is produced by the encoder and retrieved through the callback / `GetRingList`
  (`0xE0A2D59C`, `algsGetRingList Signature` at `0xE0A2D86C`).
* Do **not** fill `+0x48..+0x54`; algsmgr installs its own callbacks there.

---

## 6. Open questions / explicit guesses

1. **`+0x30` exact packing** — caller 1 loads a 32-bit value from `rec+0x198` and also uses
   `rec+0x19A` as a multiplier (`E05B1A20..E05B1A2E`). It is tile-related; whether the low
   half is tile width, tile height, or a byte size is **not proven**. `(H<<16)|W` is a guess.
2. **`+0x0C` / `+0x10` exact crop semantics** — `+0x0C` is added to width in the EncSet layer
   (`E088232E..E0882344`), `+0x10` is stored as EncSet height (`E0882346..E088234C`). Whether
   they are absolute crop origin or padded dimensions is **not proven**; both are 0 in caller 2
   and are derived from `obj+0xD8`/`obj+0xDC` in caller 1.
3. **`+0x04` vs `+0x08` as tile vs image dimensions** — `algsmgrEncInit` treats both as frame
   dimensions and divides `+0x04` by request+0x24; `EncIni` then computes `ceil(width/tile)`
   in `0xE089BF10..0xE089BF22`. For a one-tile frame, `desc[0x04]=W`, `desc[0x08]=H` is the
   sane choice. If the algsmgr request sets a divisor other than 1, `+0x04` must be the full
   image width and the divisor is supplied outside the descriptor.
4. **`+0x2C` for plain lossless** — EOS R’s 11-word descriptor passes 0 and works. Caller 1
   takes it from `[F3C]+0x24`; that value is not proven to be 0 for lossless. Keep 0 for
   lossless and 0x13 for C-RAW.
5. **caller 2’s constants** (`0x1560`, `0x0B46`, `0x1610`, `0x176A`, type 0x10) are from a
   different codec family. If type 0x10 ever reached `algsmgrEncInit` it would hit the >0xF assert path
   (`E08828E0..E08828EC`), so they are **not** a template for CRaw. They are useful only as evidence that `+0x04`,
   `+0x08`, `+0x14`, `+0x20`, `+0x2C` are dimension/depth/profile slots in the common 0x58
   layout.
6. **Second descriptor (`n=2`)** in caller 1 is a second `sp+0x58` block filled from
   `obj+0xEC..0x104` (`E05AF890..E05AF8AE`, `E05AF8CC..E05AF8EE`). We only need `n=1` for a
   single C-RAW frame; the second block is for a dual-output (main + thumbnail/preview) case.

---

## 7. Evidence index (most useful addresses)

| Address | What it proves |
|---|---|
| `0xE05AF624` | caller 1 function prologue; builds descriptor at `sp` |
| `0xE05AF62E` | `r5 = obj` |
| `0xE05AF7C4` | `r6 = obj + 0x2F000` |
| `0xE05AF802..0xE05AF812` | `+0x24` = `[F3C]+0x18`; `+0x00` = `[F3C]+0x1C` |
| `0xE05AF814..0xE05AF83E` | `+0x04/+0x08/+0x0C/+0x10/+0x14/+0x18/+0x1C/+0x20` sources |
| `0xE05AF840..0xE05AF876` | `+0x28/+0x2C/+0x30/+0x34/+0x36/+0x38/+0x3C/+0x40/+0x44` sources |
| `0xE05AF9E0..0xE05AF9FC` | record fields copied; `+0x158` is carried forward |
| `0xE05AFA3C..0xE05AFA3E` | outer method calls `0xE05AF624` |
| `0xE05AFCF4` | literal/vtable slot holding `0xE05AF927` (indirect method) |
| `0xE05AC4F2..0xE05AC4F6` | `record+0x158` allocated by `0xE0771168` (64-bit handle) |
| `0xE05B1A88..0xE05B1A8E` | `record+0x198` written from tile table |
| `0xE05B1A20..0xE05B1A2E` | `record+0x198 * record+0x19A` (tile geometry product) |
| `0xE07B4FF2` | caller 2 function prologue |
| `0xE07B50C8..0xE07B50CE` | descriptor = `obj+0xAA20`, `n=1`, call StartEncode |
| `0xE07B5032..0xE07B503C` | 64-bit frame address written to `desc+0x18/+0x1C` |
| `0xE102F220` | table of 64-bit input addresses (e.g. `0x31F850000`) |
| `0xE07BC2E6..0xE07BC2F4` | 0xAAF0-byte object allocation + bzero |
| `0xE07C1E8C..0xE07C1EC2` | caller 2 descriptor default initialisation |
| `0xE0A2D0EC` | StartEncode entry |
| `0xE0A2D112..0xE0A2D120` | `n <= 3` |
| `0xE0A2D132..0xE0A2D144` | `malloc(n*0x58)` + `memcpy` |
| `0xE0A2D1B2..0xE0A2D1BA` | request fields / callback / context |
| `0xE0A2D1C4..0xE0A2D1CA` | `desc[0]` TBB dispatch |
| `0xE0A2D38C..0xE0A2D3A2` | TBB table and targets |
| `0xE0A2D3A8..0xE0A2D3BA` | request+0x50 = 0xBE/0x64, post event type 2 |
| `0xE088280C` | `algsmgrEncInit` |
| `0xE088283C..0xE0882866` | width/divisor, height, bpp mapping |
| `0xE08828A4..0xE08828B6` | line bytes = stride*bpp/8 |
| `0xE08828CA..0xE08828EC` | type -> mode 0/3, assert >0xF |
| `0xE088223E..0xE0882360` | EncSet parameter builder (width/height/address/stride) |
| `0xE088F4BC` | `CRawEncIni` |
| `0xE088F554..0xE088F5B2` | bpp >= 8, tile < 0x2C, profile/C-RAW validation |
| `0xE089BF10..0xE089BF22` | hardware tile counts = ceil(width/tile-width) |

---

## 8. Bottom line for the recorder

1. Fill `+0x00, +0x04, +0x08, +0x14, +0x18/+0x1C, +0x20, +0x24, +0x2C` exactly as in
   §5.1/§5.2. Those are the fields with direct instruction proof.
2. Keep `+0x0C, +0x10, +0x28, +0x30, +0x34, +0x36, +0x38, +0x3C, +0x40, +0x44,
   +0x48..+0x54` at 0 for the first test, except `+0x10 = H` and `+0x2C = 0x13` for C-RAW.
3. `+0x18/+0x1C` is the **input** IBus address, not an output buffer. Output rings come from
   the encoder callback.
4. `StartEncode` returning 0 only means “queued”. Geometry errors surface later in
   `algsmgrEncInit` / `CRawEncIni`; log the 22 words before every call so a failure can be
   compared against the Canon caller-1 values.

---

## 9. ĐÍNH CHÍNH của orchestrator (đã tự disassemble, 2026-12-10)

**§0/§4.1/§5.2 sai ở `+0x2C`.** Tại `0xE08828BE` lệnh là `ldr r0,[r4,#0x2c]` với `r4 = request`
(descriptor nằm ở `[r4+8]`), tức đọc **request+0x2C**, không phải desc+0x2C.
`request+0x1C` (encoder id) và `request+0x2C` (profile) được sinh bởi
`0xE088263A(mgr+0x114, desc.type, &req+0x1C, &x, &req+0x2C)` gọi ở `0xE05E25EC`:

| desc.type | encoder id (req+0x1C) | profile (req+0x2C) |
|---|---|---|
| 0 | 0 | 1 |
| 1 | 1 | 1 |
| 2 | 2 | 3 (→5) |
| 3 | 3 | 3 (→5) |
| 4 | 8 | 1 |
| 5 | 0x0A | 1 |
| 6 | 0x0B | 1 |
| 7 | 0x0C | 3 (→5) |
| 8 | 0x0D | 3 (→5) |
| 9 | 0x12 | 1 |
| 0xA | 0x13 | 3 (→5) |
| 0xB | 0x14 | 1 |
| 0xC | 0x15 | 3 (→5) |
| 0xD | 0x16 | 3 (→5) |
| 0xE | 0x17 | 3 (→5) |
| 0xF | 0x18 | 3 (→5) |
| 0x10/14/15/16 | 0x1B | 0x11 |
| 0x11 | 0x1C | 0x11 |
| 0x12 | 0x1B | 0x13 |
| 0x13 | 0x1C | 0x13 |
| khác | ASSERT `AlgsMgr` line 0x577 (`0xE08826B0`) | |

(`profile == 3` được đổi thành 5 ở `0xE08826CC..D4`.) Hệ quả:
- **Cờ init phải là `mgr + 0x1A8 + 4*id(type)`**, không cố định `+0x1A8` khi đổi `craw.desc_type`.
- `desc.type > 0xF` vào `algsmgrEncInit` → ASSERT `0xE08828E0..EC` ⇒ recorder phải **từ chối**.
- `desc+0x2C`: không có bằng chứng nó là profile; giữ **0** (EOS R cũng 0 ở vị trí tương ứng).
- `request+0x24 = desc.width / 0x2110 + 1` phải ∈ {1,2} (`0xE05E2630..2652`) ⇒ W < 16928.

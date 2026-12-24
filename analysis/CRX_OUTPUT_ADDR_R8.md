# R8 1.5.0 — converting the encoder's 32-bit output addresses to 64-bit IBus

Task T6. ROM `qemu_model/flash/gang100.bin`, base `0xE0000000`, Thumb-2.
All instruction addresses below were read with `scripts/rom_dis_thumb.py` / a
local linear-sweep disassembler; all string addresses were resolved from the
actual `adr`/`ldr` literal in the instruction that uses them.

Read-only analysis: this file is the only artefact of this task.

---

## 0. TL;DR

| # | Question | Answer | Confidence |
|---|---|---|---|
| 1 | What is Canon's 32-bit-address → 64-bit-IBus primitive on R8? | `MemifWindow::GetIBusAddress` @ **`0xE0930F3C`**: `win=A>>28; reg=*(u32*)(0xD2044080+4*win); ibus=((u64)(reg&7)<<32) \| ((reg&0xF0000000)\|(A&0x0FFFFFFF))` | **verified** (instruction level) |
| 2 | What are the 12 window registers on R8? | Programmed once by boot code `0xE000A884..0xE000A8C6` (literals `0xE000AC84..0xE000AC90`); see §2 | **verified** |
| 3 | Does `FIO_WriteFileIBus` convert anything? | **No.** It stores the 64-bit value verbatim into the EDMAC chain table (`0xE0244F58`, `strd r8,sb,[r1]`). It also **rejects (returns -1) any address with `hi == 0`** — `"BufferAddr is CPUAddr"` — so a bare CPU address can never be written by accident. | **verified** |
| 4 | What is `handle+0x08` (GetMainHeader addr)? | A **32-bit CPU address** of an encoder-internal header buffer (`mgr+0x2C0+8*id`), allocated by `PermanentMemory` *uncached* (`0xE0841882`). Not an IBus, not a bus offset. | **high** |
| 5 | What is `handle+0x1C` (GetRingList addrs)? | An array of **8-byte** entries (`stride 8`), not `u32`. `handle+0x20` sizes are `stride 4`. Entry 0 is the "Sub" header written by Canon as `{cpu_addr, 0}` (high word **forced to 0**); entries 1.. are copies of 64-bit values that may already carry a DRAM channel. | **verified for the layout**, channel semantics **medium-high** |
| 6 | So what must ML pass to `FIO_WriteFileIBus`? | `hi!=0` → use the u64 verbatim; `hi==0` → run the memif conversion on `lo`. See §5.3 for a robustness check. | **high** |
| 7 | Is the current ML guess (`(2<<32) \| (a & 0x7FFFFFFF)`) right? | Only by accident for `0xAxxxxxxx..0xBFFFFFFF`. It is **wrong for windows 0,1,2,3,4..7,8,9** (wrong channel and/or wrong bus offset). The observed `0xBB990000` happens to land in window 11, which is one of the two windows where the guess coincides with the truth. | **verified** |

Consequence in one sentence: **the current log line cannot distinguish "right"
from "wrong"**, because for `raw=0xBB990000` both the guess and the correct
formula print `0x000000023B990000`. §7 gives the log line that can.

---

## 1. The conversion primitive — `MemifWindow::GetIBusAddress` `0xE0930F3C`

```
e0930f3c: push {r4, r5, r6, lr}
e0930f3e: cmp.w r0, #-0x40000000      ; assert(cpu_addr < 0xC0000000)
e0930f42: mov r4, r0
e0930f44: blo #0xe0930f54
e0930f46: ... bl 0xe086c6bc / 0xe086c5fc   (assert, string @0xE0931050
                                            "Peripheral::MemifWindow.c")
e0930f54: ldr r5, [pc, #0x118]        ; r5 = 0x00128C84  (12-entry RAM copy
                                      ;                 of the window regs)
e0930f56: ldr r0, [r5, #0x2c]
e0930f58: cbnz r0, #0xe0930f60
e0930f5a: mov r0, r5
e0930f5c: bl #0xe0930f10              ; MemifWindow::Update() -> copies the HW regs
e0930f60: lsrs r0, r4, #0x1c          ; r0 = addr >> 28        (window index)
e0930f62: bic r2, r4, #0xf0000000     ; r2 = addr & 0x0FFFFFFF (offset in window)
e0930f66: ldr.w r0, [r5, r0, lsl #2]  ; r0 = window_reg[idx]
e0930f6a: and r1, r0, #7              ; r1 = window_reg & 7    = DRAM CHANNEL
e0930f6e: bic r0, r0, #7              ; r0 = window_reg & ~7   = IBus base
e0930f72: orrs r0, r2                 ; r0 = base | offset     = IBus low 32
e0930f74: pop {r4, r5, r6, pc}        ; returns (r0 = bus, r1 = channel)
```

`MemifWindow::Update` (`0xE0930F10`) shows where the table comes from:

```
e0930f24: ldr r0, [pc, #0x144]        ; 0xD2044000
e0930f28: add.w r2, r0, r1, lsl #2
e0930f2c: ldr.w r2, [r2, #0x80]       ; r2 = *(u32*)(0xD2044080 + 4*i)
e0930f30: str.w r2, [r4, r1, lsl #2]  ; table[0x00128C84 + 4*i] = r2
e0930f34: adds r1, r1, #1
e0930f36: cmp r1, #0xc                ; 12 windows only
e0930f38: blo #0xe0930f28
```

So the register format is exactly: **bits[2:0] = DRAM channel, bits[31:3] = IBus
base for that 256 MB window** (bits[31:28] survive the `&~7`, i.e. the bus
address's top nibble).

> Note: `src/ibus.h` (comment only) cites `0xe092f20c` / `0xe092f246` as Canon's
> MemifWindow functions. Those two addresses are **not** MemifWindow — they are in
> `Meta::MetaMgrTimeCode.c` (`0xE092F27C`) and do something unrelated. The real
> pair is `0xE0930F3C` (cpu→ibus) and `0xE0930F76` (ibus→cpu, channel passed in
> `r1`, searches windows 4..11 only, i.e. Ch1/Ch2). The ROM code is authoritative.

The same primitive is what `GetIBusAddressOfMemoryChunk` (`0xE084A43E`, the ML
import) uses for a normal memory chunk:

```
e084a484: ldr r0, [r4, #0x18]     ; chunk->cpu_addr
e084a486: bl 0xe045e718           ; System::MemifApiWrapper.c
e045e736: b.w 0xe0930f3c          ; -> MemifWindow::GetIBusAddress
```

---

## 2. The R8 window table (from this ROM, not from a doc)

Boot code programs all five register blocks (`0xD2044080`, `0xD2045080`,
`0xD2046080`, `0xD2047080`, `0xD2048080`) with the same 12 values:

```
e000a884: ldr r0, [pc, #0x3f8]   ; 0xD2044000        (lit @0xE000AC84)
e000a886: movs r1, #1
e000a88a: str.w r1, [r0, #0x80]  ; win0  = 0x00000001
e000a88e: ldr r2, [pc, #0x3f8]   ; 0x10000001        (lit @0xE000AC88)
e000a890: str.w r2, [r0, #0x84]  ; win1  = 0x10000001
e000a894: movs r3, #2
e000a896: str.w r3, [r0, #0x88]  ; win2  = 0x00000002
e000a89a: adds r4, r2, #1
e000a89c: str.w r4, [r0, #0x8c]  ; win3  = 0x10000002
e000a8a0: str.w r1, [r0, #0x90]  ; win4  = 0x00000001
e000a8a4: str.w r2, [r0, #0x94]  ; win5  = 0x10000001
e000a8a8: str.w r3, [r0, #0x98]  ; win6  = 0x00000002
e000a8ac: str.w r4, [r0, #0x9c]  ; win7  = 0x10000002
e000a8b0: ldr r5, [pc, #0x3d8]   ; 0x20000001        (lit @0xE000AC8C)
e000a8b2: str.w r5, [r0, #0xa0]  ; win8  = 0x20000001
e000a8b6: ldr r6, [pc, #0x3d8]   ; 0x30000001        (lit @0xE000AC90)
e000a8b8: str.w r6, [r0, #0xa4]  ; win9  = 0x30000001
e000a8bc: lsls r7, r2, #1        ; 0x20000002
e000a8be: str.w r7, [r0, #0xa8]  ; win10 = 0x20000002
e000a8c2: add.w ip, r6, #1       ; 0x30000002
e000a8c6: str.w ip, [r0, #0xac]  ; win11 = 0x30000002
```

Resulting R8 mapping (CPU window → IBus):

| win | CPU range | reg | channel | IBus bus range | cache |
|---|---|---|---|---|---|
| 0 | `0x00000000-0x0FFFFFFF` | `0x00000001` | 1 | `0x00000000-0x0FFFFFFF` | cached |
| 1 | `0x10000000-0x1FFFFFFF` | `0x10000001` | 1 | `0x10000000-0x1FFFFFFF` | cached |
| 2 | `0x20000000-0x2FFFFFFF` | `0x00000002` | 2 | `0x00000000-0x0FFFFFFF` | cached |
| 3 | `0x30000000-0x3FFFFFFF` | `0x10000002` | 2 | `0x10000000-0x1FFFFFFF` | cached |
| 4-7 | `0x40000000-0x7FFFFFFF` | same as 0-3 | 1/1/2/2 | `0x0/0x1` | **uncached** alias |
| 8 | `0x80000000-0x8FFFFFFF` | `0x20000001` | 1 | `0x20000000-0x2FFFFFFF` | uncached only |
| 9 | `0x90000000-0x9FFFFFFF` | `0x30000001` | 1 | `0x30000000-0x3FFFFFFF` | uncached only |
| 10 | `0xA0000000-0xAFFFFFFF` | `0x20000002` | 2 | `0x20000000-0x2FFFFFFF` | uncached only |
| 11 | `0xB0000000-0xBFFFFFFF` | `0x30000002` | 2 | `0x30000000-0x3FFFFFFF` | uncached only |
| 12-15 | — | — | — | no fixed window (DRAM Ch3) | — |

Two independent consequences, both important:

* **Ch1 and Ch2 each own exactly the bus range `0x00000000-0x3FFFFFFF`** (the
  eight windows 0-3, 8-11 cover exactly those 8 quadrants). So a
  "bus address" ≥ `0x40000000` **cannot** belong to Ch1 or Ch2.
* **DRAM Ch3 has no fixed window** (hence ML's `ibus_to_cpu()` returns 0 for
  Ch3), and the ROM table at `0xE102F220` proves Canon really does use Ch3 for
  large RAW buffers (`0x00000003_1F850000`).

`r8.c`'s emulation (`r8_memif_cur[12]`) uses exactly these 12 values, so QEMU and
ROM agree.

---

## 3. Where each returned address actually comes from

### 3.1 `GetMainHeader` `0xE0A2D656`

```
e0a2d696: ldr r0, [r4, #8]
e0a2d698: str r0, [r6]        ; *addr = handle+0x08
e0a2d69a: ldr r0, [r4, #0xc]
e0a2d69c: str r0, [r5]        ; *size = handle+0x0C
```
`handle+0x08/+0x0C` is filled by `algsmgrCreateHandle` `0xE0883BC0`:

```
e0883bf2: ldr.w r0, [r8, #4]  ; r8 = arg5 = {addr,size}
e0883c0e: ldr.w r0, [r8, #4]
e0883c12: cbz r0, 0xe0883c20
e0883c14: ldr.w r0, [r8]
e0883c18: str r0, [r4, #8]    ; handle+8  = main.addr  (32-bit load!)
e0883c1a: ldr.w r0, [r8, #4]
e0883c1e: str r0, [r4, #0xc]  ; handle+0xC = main.size
```

`arg5` is the out-parameter of `0xE0881514` (called from
`algsmgrEncCreateHeader` `0xE08843FA`), which returns **manager fields**:

```
e0881616: ldr.w r1, [r4, #0x2c0]
e088161a: movs r0, #0
e088161c: str.w r1, [r8]        ; *out = mgr+0x2C0 + 8*id
e0881620: ldr.w r1, [r4, #0x2c4]
e0881624: str.w r1, [r8, #4]    ; *out+4 = mgr+0x2C4 + 8*id
```
(`r4 = mgr + 8*id`, `id = request+0x1C`)

and those two fields are created right there with the **uncached
PermanentMemory allocator**:

```
e088152a: ldr.w r0, [r4, #0x2c0]
e088152e: cbnz r0, 0xe088153c
e0881530: movs r1, #0x80
e0881532: movs r0, #0x3f
e0881534: bl #0xe0841882          ; System::PermanentMemory.c  (UNCACHED)
e0881538: str.w r0, [r4, #0x2c0]
```

`0xE0841882` asserts with the string `"[MEM] Over Permanet Memory Uncache %d %d"`
(`0xE0841A48`) and its module string is `"System::PermanentMemory.c"`
(`0xE0841980`), i.e. it is the *uncached* variant of `0xE0841800` (cached).

**Conclusion:** `handle+0x08` is a 32-bit CPU pointer into uncached
PermanentMemory → **CPU window 8..11** (`0x80000000-0xBFFFFFFF`), i.e. Ch1 or Ch2,
bus `0x2xxxxxxx/0x3xxxxxxx`. It is *not* an IBus offset: an IBus offset of
`0xBB990000` would be > `0x3FFFFFFF` and therefore outside both Ch1 and Ch2.

### 3.2 `GetRingList` `0xE0A2D59C`

```
e0a2d5e2: ldr r0, [r4, #0x18]
e0a2d5e4: str r0, [r7]        ; *n     = handle+0x18
e0a2d5e6: ldr r0, [r4, #0x1c]
e0a2d5e8: str r0, [r6]        ; *addrs = handle+0x1C
e0a2d5ea: ldr r0, [r4, #0x20]
e0a2d5ec: str r0, [r5]        ; *sizes = handle+0x20
```

**The address array is 8 bytes per entry.** Three independent proofs:

1. `algsmgrCreateHandle` allocates it as `count*stride*8 + 8` bytes and the sizes
   array as `count*stride*4 + 4`:
   ```
   e0883c70: lsls r0, r0, #3       ; *8
   e0883c72: adds r0, #8
   e0883c74: bl 0xe086a0a0
   e0883c78: str r0, [r4, #0x1c]   ; handle+0x1C
   e0883c7e: lsls r0, r0, #2       ; *4
   e0883c80: adds r0, r0, #4
   e0883c82: bl 0xe086a0a0
   e0883c86: str r0, [r4, #0x20]   ; handle+0x20
   ```
2. The copy loop stores `strd` (8 bytes) per ring, starting at slot 1, from a
   24-byte source record (`+8` = u64 address, `+0x10` = u32 size):
   ```
   e0883cb4: add.w r2, r0, r0, lsl #1   ; 3*i
   e0883cba: add.w fp, r7, r2, lsl #3   ; 0x10 + 24*i
   e0883ccc: add r1, r2                 ; src + 8 + 24*i
   e0883cd2: ldrd r2, r7, [r1]          ; 64-bit ring address
   e0883cd6: add.w r1, ip, sl, lsl #3   ; 8 + 8*(slot)
   e0883cdc: strd r2, r7, [r1]          ; 8-byte store
   e0883cf0: str.w r7, [lr, r1]         ; sizes: 4 + 4*(slot)
   ```
3. Canon's own dump (`algs_dump`, registered at `0xE0A2E038`) walks it with an
   **8-byte** stride for addresses and a 4-byte stride for sizes:
   ```
   e0a2dff8: ldr.w r1, [r1, r4, lsl #2]   ; sizes[i]
   e0a2dffc: ldr.w r0, [r0, r4, lsl #3]   ; addrs[i]   <-- stride 8
   e0a2dff6: adr r2, 0xE0A2E0E0 "Handle[%3d]%#08x %#08x"
   ```
   and prints entry 0 separately as `" Sub %#08x %#08x"` (`0xE0A2E0CC`),
   `"Main %#08x %#08x"` (`0xE0A2E0B8`).

**Slot 0 is special.** In `algsmgrCreateHandle` the "Sub" pair is written with a
hard-zero high word:

```
e0883c20: mov.w r8, #0
e0883c24: ldr.w r0, [sl, #4]     ; sub.size != 0 ?
e0883c28: cbz r0, 0xe0883c3c
e0883c2a: ldr r0, [r4, #0x1c]
e0883c2c: ldr.w r2, [sl]         ; sub.addr (32-bit)
e0883c30: strd r2, r8, [r0]      ; addrs[0] = { sub.addr, 0 }
e0883c34: ldr r1, [r4, #0x20]
e0883c36: ldr.w r0, [sl, #4]
e0883c3a: str r0, [r1]           ; sizes[0] = sub.size
```

The "Sub" buffer itself is a **cached** heap allocation of `0x600` bytes —
`0xE086B954` is `SystemIF::Cache.c` (assert strings `"SystemIF::Cache.c"`
`0xE086B97C`, `"Size: %ld"` `0xE086B990`), i.e. CPU windows 0..7, *not* the
uncached PermanentMemory used for the main header:

```
e0884418: mov.w r7, #0x600
e088441a: mov r4, r6                 ; r4 = out3 = {addr,size}
e088441e: mov r0, r7
e0884420: bl 0xe086b954              ; SystemIF::Cache.c alloc(0x600)
e0884424: strd r0, r7, [r4]          ; {cached CPU addr, 0x600}
```

So both header kinds are **CPU addresses** (main = uncached 8..11, sub = cached
0..7), and both must go through the MEMIF conversion. Neither is an IBus.

The remaining slots (1..) are copies of the encoder buffer pool records, whose
64-bit values are built by splitting a registered pool base
(`0xE08807B2: strd sl,sb,[rec]`, then `0xE0880812: adds.w sl, ip, sl` /
`0xE088081A: adc sb, sb, #0`, i.e. `sl:sb` is a running 64-bit address that is
advanced by each sub-buffer size), and the pool base itself is a genuine
64-bit value that Canon received from the resource manager:

```
e05e2866: bl 0xe084c7e0          ; ExtractWorkSize  -> 0xE0122706
e05e2872: bl 0xe084c7d4          ; ExtractWorkIbusAddr -> 0xE01226D2
e01226d2:  ... r4 = table + 24*index
e01226e2:  ldrd r5, r6, [r4, #0x10]   ; the entry's 64-bit IBus address
e01226f4:  adr r2, "ExtractWorkIbusAddr:%d,%d,%d,%d"  (@0xE0122A20)
e05e2888: bl 0xe05e142c          ; algsmgrAddEncBuffer(mgr,..,ibus64,..)
e05e151e: strd r5, r6, [r3, #0x10]    ; node+0x10 = the 64-bit IBus base
```

So data-ring entries *can* legitimately carry a DRAM channel in the high word —
Canon never truncates them anywhere. (ML's `ibus.h` notes that RscMgr WorkMem is
where DRAM Ch3 memory comes from, and `algsmgrCreateEncBuffer` `0xE0880656`
literally selects level **3** vs level **0**:

```
e0880690: cbz r7, 0xe088069c
e0880692: movs r0, #3            ; level 3 (DRAM3)
e0880694: bl 0xe088057c
e0880698: movs r1, #0x28
...
e088069c: movs r0, #0             ; level 0 (normal memory)
e088069e: bl 0xe088057c
e08806a2: movs r1, #4
```
and the accounting counters printed by the dump as
`"=== AlgsBuf Lv0 = %d, Lv3 = %d ==="` (`0xE0A2DE04`) are exactly
`mgr+0x18C` (Lv0) and `mgr+0x190` (Lv3):

```
e0880716: ldr.w r0, [r6, #0x190]   ; Lv3 ++
e088071a: adds r0, r0, #1
e088071c: str.w r0, [r6, #0x190]
...
e0880732: ldr.w r0, [r6, #0x18c]   ; Lv0 ++
```
`r0=3` as "level" is an interpretation, but it is the only value besides 0 that
is ever passed, and it matches the Lv3 counter.)

Log strings for the record: `"algsmgrCreateEncBuffer %#08x %d %#08x"`
(`0xE0880A5C`), `"algsmgrAddEncBuffer %#llx %#x %d %d"` (`0xE05E1818`),
`"algsAddEncBuffer Insert %#x %#llx"` (`0xE05E183C`),
`"algsmgrCreateHandle %d (%#x) %#x %#x %d"` (`0xE0883DD0`).

### 3.3 `f(handle+0x18)` = `arg3 * (*req+0x38) + 1`

```
e0883c90: ldr r1, [r5]        ; r5 = arg7 = request+0x38  -> {n, addrs, sizes}
e0883c92: muls r1, r7, r1     ; r7 = arg3
e0883c94: adds r1, r1, #1     ; +1 slot
e0883c98: str r1, [r4, #0x18] ; handle+0x18 = *n
```
`request+0x38` is the same `{n, addrs, sizes}` triple that `GetRingList` later
returns; it is filled by `0xE0884B38` (`ldr r2,[r4,#4] … strd r0,r1,[r2]`), which
copies the 64-bit pool addresses and their sizes.

⚠ The `+1` means **the returned `n` includes the "Sub" slot 0**, so a writer that
loops `i=0..n-1` writes the 1536-byte sub-header first. The one real card log we
have (`analysis/CRAW_TEST_PROTOCOL.md` §6) shows `n=3` with chunk sizes
`48213,47120,46002` and `hs=1536` — no 1536-byte entry. Either that build's
`n`/slot-0 semantics differ, or the sample line is illustrative. **This must be
settled by logging the u64 pairs (see §7) before touching the writer.**

---

## 4. The consumers: what Canon does with those values

`GetMainHeader` has exactly three `BL` callers, all inside `0xE08D87BA`
(§4.2). `GetRingList` has **no** `BL` caller and the literal `0xE0A2D59C` /
`0xE0A2D59D` does not exist anywhere in the ROM (raw 32-bit scan, and no veneer
`BLX` either), so it is reached through a computed API pointer — see §9. Its
only in-ROM trace is the error signature string `"algsGetRingList Signature"`
(`0xE0A2D86C`) used by the handle-type check:

```
e0a2d5c6: ldr r0, [pc, #0x21c]     ; 0x00012938 (mgr)
e0a2d5c8: ldr r1, [r4]             ; handle->type tag
e0a2d5ca: ldr r0, [r0]
e0a2d5cc: ldr r2, [r0]             ; mgr->type tag
e0a2d5ce: cmp r1, r2
e0a2d5d0: beq 0xe0a2d5e2           ; ok -> return the triple
e0a2d5d6: adr r2, 0xE0A2D86C "algsGetRingList Signature"
e0a2d5dc: movs r0, #7              ; -> returns 7 on a bad handle
```

The consumer side therefore had to be reconstructed from the **producer**
(`algsmgrCreateHandle` / `0xE0884B38`, §3) and from Canon's own handle dump
(`algs_dump`, §3.2), which is exactly the code that formats the same triple.

### 4.1 `FIO_WriteFileIBus` `0xE08530B8` — no conversion, expects a real IBus

ABI (AAPCS, 64-bit arg in `r2:r3`):

```
e08530bc: mov r4, r2            ; ibus low
e08530c0: mov r5, r3            ; ibus high
e08530c2: mov r8, r0            ; fd
e08530cc: ldr r7, [sp, #0x50]   ; size (on the stack)
```
i.e. `FIO_WriteFileIBus(int fd, uint64_t ibus, uint32_t size)`.

Validation (this one matters a lot):
```
e08530ee: cmp.w r8, #0          ; fd < 0  -> err
e08530f6: blt 0xe08530fc
e08530f8: cmp r7, #0            ; size < 0 -> err
e08530fa: bge 0xe085310c
...
e085310c: adds r0, r4, #1       ; 64-bit (ibus + 1)
e085310e: sbcs r0, r5, #0
e0853112: bhs 0xe0853128        ; C==1 -> proceed (0xE0853128 -> 0xE08532A8)
e0853114: movs r2, #6
e0853116: strd r5, r4, [sp]
e085311a: adr r3, 0xE0853284 "BufferAddr is CPUAddr[%#x:%#08x]"  (line 0x527)
e0853122: bl 0xe0851dc4         ; log
e0853126: b 0xe08532d0          ; return -1, nothing written
```

The `adds/sbcs` pair computes `(uint64_t)ibus + 1` and takes the error branch
when the carry is clear, which happens **iff `hi == 0` and `lo != 0xFFFFFFFF`**:

| `ibus` | err? |
|---|---|
| `0x00000000_xxxxxxxx` (any channel-0 / CPU address) | **yes** |
| `0x00000000_FFFFFFFF` | no (sentinel) |
| `0x00000001_xxxxxxxx` / `0x00000002_xxxxxxxx` / `0x00000003_xxxxxxxx` | no |

So `FIO_WriteFileIBus` **hard-rejects any address whose high word is 0** — it
literally names the failure `BufferAddr is CPUAddr`. Two consequences:
* the value ML passes *must* carry a channel (1..3), never a bare CPU address;
* the **return code is a free self-check**: `-1` means "you passed hi==0", which
  turns the wrong-formula case into a visible, logged failure instead of silent
  corruption. Log it.

Path to hardware (nothing rewrites the address):
```
e08532ee: strd r7, r0, [sp]     ; {size, dev}
e08532f2: mov r0, r8
e08532f4: bl 0xe0140918         ; efat_owritefile(fd, lo=r2, hi=r3, size)
e0140972: mov r2, r4            ; ibus low
e0140974: mov r3, r7            ; ibus high
e0140976: strd r6, r0, [sp]     ; {size, 1}
e014097c: bl 0xe0244f58         ; _ChainTableSetIbusAddress(tbl,1,lo,hi,{size,1})
e0245002: strd r8, sb, [r1]     ; <-- stored verbatim in the EDMAC chain entry
e0244ffe: strd r3, r2, [r1, #8] ; size
```

**Therefore the (channel, bus) pair must already be right when ML calls
`FIO_WriteFileIBus`; nothing downstream can fix it.**

### 4.2 `File::FcsCraw.c` — Canon's only `GetMainHeader` callers

Function `0xE08D87BA` (module strings `"File::FcsCraw.c"` `0xE08D76CC`,
`"Current/Fcreate/FcsCraw.c"` `0xE08D80C8`) calls it three times:

| call site | outputs | then used for |
|---|---|---|
| `0xE08D91B8` | `ctx+0x20C` (addr), `ctx+0x210` (size) | descriptor at `ctx+0x214` built by `0xE08D83FC` (0x6C-byte CRX plane record) |
| `0xE08D920A` | `ctx+0x414`, `ctx+0x418` | descriptor at `ctx+0x41C`; note `0xE08D91F4: mov.w r0,#0x20000000; str.w r0,[r5,#0x410]` — `+0x410` is a **flag/type word**, not part of an address |
| `0xE08D933A` | `ctx+0x824`, `ctx+0x828` | descriptor at `ctx+0x82C` (only when `job+0x6EC != 0`) |

Before each call the handle comes from a job getter
(`0xE0862B14` / `0xE0862AA4` / `0xE0862ADC`, module `"MainFrame::Job.c"`), i.e.
Canon caches the encoder handle in the job object and reads it back.

The write itself is prepared as a chain of **16-byte `{u64 IbusAddr, u32 size}`**
records and Canon logs every one of them before use:

```
e08d9436: adr r2, 0xE08D956C " [%3d] IbusAddr: 0x%016llx Size: 0x%08x Loop:%3d"
e08d9438: ldrd r1, r0, [r0]        ; u64 at record+0
e08d943c: strd r1, r0, [sp]
...
e08d944c: ldr r2, [r1, r7]         ; size
e08d9454: ldrd r0, r1, [r0]        ; ibus
e08d9458: bl 0xe084ab7a            ; map the IBus
e08d9468: bl 0xe084b034            ; read/compare it
```
i.e. Canon itself **validates the IBus addresses** (via
`0xE084AB7A`/`0xE084B034`) before handing them to the file layer, and prints them
as 64-bit values. This is the same shape `FIO_WriteFileIBus` consumes.

Note: the "main header" is written by `algsmgrCreateMainHeader` from the
descriptor's `+0x28/+0x2C` pair, which for Canon's recorder is
`[obj+0xF3C]+0x20 / +0x24` (`0xE05AF840..0xE05AF84E`). The *sub* header is the
`0x600`-byte allocation at `0xE0884424`.

### 4.3 `MovieDS` recorder — the `"Algs StartEncRequest MainAddr:"` line

`0xE07B4FF2` (function start; logs `"Algs StartEncRequest FrameNo:%d"`
`0xE07B5370`):

```
e07b5028: add.w r2, r5, #0xa000
e07b502c: ldr r0, [pc, #0x31c]      ; 0xE102F220  <-- ROM table of u64 IBus
e07b502e: add.w r0, r0, r7, lsl #3  ; + 8*frame_index
e07b5032: ldrd r1, r0, [r0]
e07b5036: str.w r1, [r2, #0xa38]    ; rec+0xA038 = ibus low
e07b503a: movs r1, #0x3c
e07b503c: str.w r0, [r2, #0xa3c]    ; rec+0xA03C = ibus high
...
e07b5096: ldr.w r0, [r6, #0xa38]
e07b509c: adr r2, 0xE07B5390 "Algs StartEncRequest MainAddr:0x%08x%08x"
e07b509e: str r0, [sp]
e07b50a2: ldr.w r3, [r6, #0xa3c]
e07b50ce: bl 0xe0a2d0ec              ; StartEncode(n=1, desc=rec+0xAA20,
                                     ;             cb=0xE07B4F6B, ctx=frame no)
```

**Important:** in this recorder `MainAddr` is the **input** RAW frame address and
it is a genuine 64-bit IBus taken straight from the static ROM table
`0xE102F220` (e.g. `0x000000031F850000` = Ch3) — it is *not* the output header
from `GetMainHeader`. So this line tells us how Canon handles *input* frames
(precomputed 64-bit IBus), not how the output header is converted.

Callback `0xE07B4F6A` (`"testAlgsEncCompleteCBR Call(Frame:%d) 0x%08x"`
`0xE07B52F4`, `"... ParaSize:%d"` `0xE07B5324`):

```
e07b4f6c: mov r4, r1                 ; r1 = handles[] from the encoder
...
e07b4fc2: ldr r1, [r4]               ; handles[0]  (32-bit load!)
e07b4fc4: str r1, [sp]
e07b4fce: bl 0xe086a8d8              ; log " 0x%08x"
e07b4fd2: ... "ParaSize:%d" with r3 = r2 (ctx)
e07b4fe0: ldr r1, [r4]               ; handles[0] again
e07b4fea: str.w r1, [r0, #0xa80]     ; store only the LOW 32 BITS
```
Canon stores **only the low 32 bits of `handles[0]`** and uses it as an opaque
token (the `MainAddr:` that was logged is the input IBus, a different field).
That is consistent with `handles[0]` being the 32-bit CPU-address main header
described in §3.1 — if it carried a channel, Canon would have had to keep the
high word.

---

## 5. (a) The exact formula

### 5.1 CPU/window address → IBus (the one Canon uses)

```c
/* Canon: Peripheral::MemifWindow.c 0xE0930F3C  (asserts A < 0xC0000000) */
static uint64_t r8_cpu_to_ibus(uint32_t a)
{
    uint32_t win = (a >> 28) & 0xF;
    uint32_t reg = *(volatile uint32_t *)(0xD2044080u + 4u * win);
    uint32_t ch  = reg & 7u;
    uint32_t bus = (reg & 0xF0000000u) | (a & 0x0FFFFFFFu);
    return ((uint64_t)ch << 32) | bus;
}
```

For a window whose register is `0` (not RAM) this returns `hi == 0`, which
`FIO_WriteFileIBus` will reject — a useful, loud failure rather than silent
corruption.

For R8's fixed table this reduces to:

| `a >> 28` | result |
|---|---|
| 0 | `1 : (a & 0x0FFFFFFF)` |
| 1 | `1 : 0x10000000 \| (a & 0x0FFFFFFF)` |
| 2 | `2 : (a & 0x0FFFFFFF)` |
| 3 | `2 : 0x10000000 \| (a & 0x0FFFFFFF)` |
| 4..7 | same as 0..3 (uncached aliases) |
| 8 | `1 : 0x20000000 \| (a & 0x0FFFFFFF)` |
| 9 | `1 : 0x30000000 \| (a & 0x0FFFFFFF)` |
| 10 | `2 : 0x20000000 \| (a & 0x0FFFFFFF)` |
| 11 | `2 : 0x30000000 \| (a & 0x0FFFFFFF)` |
| 12..15 | not a CPU address (dynamic windows / DRAM3) — must not happen |

### 5.2 Applying it to the two kinds of handle value

```c
/* main header: always a 32-bit CPU address (see 3.1) */
hdr_ibus = r8_cpu_to_ibus(hdr_addr);

/* ring entry i: 8-byte slot, low = lo, high = hi */
if (hi == 0)                       /* Canon's "Sub" header: CPU address */
    ring_ibus = r8_cpu_to_ibus(lo);
else
    ring_ibus = ((uint64_t)hi << 32) | lo;   /* already an IBus, use verbatim */
```

### 5.3 Robust variant that cannot be fooled by a mislabelled slot

A value with `hi ∈ {1,2}` and `lo ≥ 0x40000000` cannot be a Ch1/Ch2 bus address
(§2). A value with `hi == 3` and `lo ≥ 0x80000000` cannot be a Ch3 bus address
either (Ch3 is 2 GB in ML's `ibus.h` and the ROM table stays below `0x80000000`).
So:

```c
static uint64_t r8_make_ibus(uint32_t lo, uint32_t hi)
{
    if (hi == 1 || hi == 2) { if (lo < 0x40000000u) return ((uint64_t)hi << 32) | lo; }
    else if (hi == 3)       { if (lo < 0x80000000u) return ((uint64_t)hi << 32) | lo; }
    /* hi==0, or an out-of-range "bus": it is a CPU address -> MEMIF */
    return r8_cpu_to_ibus(lo);
}
```

This is the function to ship. It is correct under every candidate in §6 except
"the 32-bit value is a bare Ch3 bus address", which §6 rejects on range grounds.

### 5.4 Confidence and the instruction evidence

| Claim | Evidence | Confidence |
|---|---|---|
| window register layout `[31:3]=base, [2:0]=channel` | `0xE0930F60..0xE0930F74` + `0xE0930F24..0xE0930F38` | **certain** |
| the 12 R8 values | `0xE000A884..0xE000A8C6`, literals `0xE000AC84..0xE000AC90` | **certain** |
| `handle+8` is a 32-bit CPU pointer from PermanentMemory(uncached) | `0xE0881616..0xE0881624`, `0xE088152A..0xE0881538`, `0xE0841882` (`"System::PermanentMemory.c"`) | **high** |
| `handle+0x1C` stride is 8, `handle+0x20` stride is 4 | `0xE0883C70..0xE0883C86`, `0xE0883CD2..0xE0883CF0`, dump `0xE0A2DFFC` | **certain** |
| slot 0 ("Sub") high word is forced 0 | `0xE0883C20` + `0xE0883C30` (`strd r2,r8` with `r8=0`) | **certain** |
| data-ring entries may already carry a channel | `0xE05E2872` → `0xE01226D2` (`ldrd r5,r6,[r4,#0x10]`) → `0xE05E151E` (`strd r5,r6,[r3,#0x10]`) → pool split `0xE088081E` | **medium-high** |
| `0xBB990000` (real card log) ⇒ `2:3B990000` | window 11 reg `0x30000002` ⇒ ch2, bus `0x30000000\|0x0B990000`; and as a bare bus address it exceeds Ch2's 1 GB | **high** |
| whether slot 0 in a real CRX run is the 1536-byte Sub header | unresolved (§3.3, §7) | **open** |

---

## 6. (b) Alternative candidates

| id | candidate | formula | verdict |
|---|---|---|---|
| **A** | **MEMIF window conversion** (recommended) | §5.1 | Matches every ROM path Canon uses to turn a 32-bit pointer into an IBus (`0xE0930F3C`, `0xE045E718`, `0xE01226D2`), and the only self-consistent reading of `0xBB990000`. |
| B | the 32-bit value is *already* a bus address; only the channel is missing → force Ch2 | `(2<<32) \| a` | Rejected for the header: `0xBB990000 > 0x3FFFFFFF`, outside Ch2's bus range. Cannot be excluded in general for the *ring* slots, where the value is a real u64 and the high word is the channel — but then no guess is needed at all. |
| C | current ML code: Ch2 + strip bit31 | `(2<<32) \| (a & 0x7FFFFFFF)` | Coincides with A **only** for `a` in `0xA0000000..0xBFFFFFFF` (windows 10, 11). Wrong channel for windows 0,1,4,5,8,9; wrong bus offset for windows 2,3,6,7. |
| D | force DRAM Ch3 (encoder pools live in DRAM3) | `(3<<32) \| a` | Not derivable from a 32-bit value at all: Ch3 has no fixed CPU window, so a 32-bit Ch3 address would be information-lossy. Canon avoids this by always carrying Ch3 as a 64-bit IBus (ROM table `0xE102F220`). Only valid if the ring slot's `hi` really is 3 — in which case use it verbatim (B/hi≠0 rule). |
| E | the address is a `memChunk*` and must go through `GetIBusAddressOfMemoryChunk` | `chunk->ibus` | Structurally excluded: `handle+8` is a raw buffer pointer (`mgr+0x2C0+8*id`), not a chunk descriptor. `0xE084A43E` first does `ldr r0,[r0]` / `cmp` against the global at `0x4E6C+4` and asserts (`"System::PackMem.c"`, `0xE084A6A8`) if `chunk->[0]` is not the `PackMem` type tag; a bare buffer pointer would fail there. |

Why the current guess *looks* right: the only hardware value we have,
`raw=0xBB990000`, is window 11. For window 11 `reg=0x30000002`, so
`A = 2:3B990000`, and `C = 2:(0xBB990000 & 0x7FFFFFFF) = 2:3B990000` — the same
number. **One different window and they diverge.**

---

## 7. (c) Log lines that decide it in one card run

### 7.1 What to log

Add (or replace the existing `first_hdr`/`first_chunk0` line with) this, once per
clip, from `craw_crx.c`:

```c
/* hdr */
uint32_t win = (hdr_raw >> 28) & 0xF;
uint32_t reg = *(volatile uint32_t *)(0xD2044080u + 4u*win);
uint32_t ch  = reg & 7u;
uint32_t bus = (reg & 0xF0000000u) | (hdr_raw & 0x0FFFFFFFu);
uint64_t A = ((uint64_t)ch << 32) | bus;
uint64_t C = ((uint64_t)2 << 32) | (hdr_raw & 0x7FFFFFFFu);

snprintf(line, sizeof line,
  "ADDR hdr raw=0x%08X win=%2d memif=0x%08X "
  "A=0x%08X%08X C=0x%08X%08X bytes=%02X%02X%02X%02X\n",
  hdr_raw, win, reg,
  (unsigned)(A>>32), (unsigned)A,
  (unsigned)(C>>32), (unsigned)C,
  ((uint8_t*)hdr_raw)[0], ((uint8_t*)hdr_raw)[1],
  ((uint8_t*)hdr_raw)[2], ((uint8_t*)hdr_raw)[3]);

/* ring list: log BOTH words of every slot, plus the size */
for (i = 0; i < n; i++) {
    uint32_t lo = ((uint32_t*)addrs)[2*i];      /* NOTE: 8-byte stride! */
    uint32_t hi = ((uint32_t*)addrs)[2*i + 1];
    snprintf(line, sizeof line,
      "ADDR ring[%d] lo=0x%08X hi=0x%08X size=%d verbatim=0x%08X%08X "
      "memif=0x%08X%08X\n",
      i, lo, hi, (int)sizes[i],
      (unsigned)((((uint64_t)hi<<32)|lo)>>32), (unsigned)(((uint64_t)hi<<32)|lo),
      (unsigned)(r8_cpu_to_ibus(lo)>>32), (unsigned)r8_cpu_to_ibus(lo));
}
```

Also log the **return code of the first `FIO_WriteFileIBus`** for the header
and for `chunk[0]`: a `-1` plus `BufferAddr is CPUAddr` in the ML log means the
value handed over had `hi == 0` (nothing written at all), which is a different
failure mode from "wrong channel, wrote garbage".

The `bytes=%02X%02X%02X%02X` field is the ground truth: `hdr_raw` is an
**uncached** CPU address (window 8..11), so a plain CPU read is valid and gives
the first 4 bytes of the real CRX header. Compare those 4 bytes with the first 4
bytes of the `.CRX`/`.CRXV` on the PC after the clip:
* they match → the header was written from the right place;
* zeros/garbage → wrong bus or wrong channel.

### 7.2 How the four candidates print

Header (`first_hdr`), for the observed and for a few synthetic raws:

| `raw` | A (MEMIF) | B (`2:raw`) | C (current: `2:raw&0x7FFF_FFFF`) | D (`3:raw`) |
|---|---|---|---|---|
| `0xBB990000` (real) | **`0x000000023B990000`** | `0x00000002BB990000` | `0x000000023B990000` | `0x00000003BB990000` |
| `0x9B990000` | `0x000000013B990000` | `0x000000029B990000` | `0x000000021B990000` | `0x000000039B990000` |
| `0x8B990000` | `0x000000012B990000` | `0x000000028B990000` | `0x000000020B990000` | `0x000000038B990000` |
| `0xABB90000` | `0x000000022BB90000` | `0x00000002ABB90000` | `0x000000022BB90000` | `0x00000003ABB90000` |
| `0x0BB99000` | `0x000000010BB99000` | `0x000000020BB99000` | `0x000000020BB99000` | `0x000000030BB99000` |
| `0x2BB99000` | `0x000000020BB99000` | `0x000000022BB99000` | `0x000000022BB99000` | `0x000000032BB99000` |
| `0x4BB99000` | `0x000000010BB99000` | `0x000000024BB99000` | `0x000000020BB99000` | `0x000000034BB99000` |

So the reading rules are:

* `A == C` (as for `0xBB990000`): **inconclusive** — windows 10/11 only. The
  run must be repeated until a raw outside `0xA..0xB` appears, or the
  `memif=`/`win=` fields must be logged (they already distinguish).
* `A != C` and the first 4 file bytes match `bytes=` → **A is right**.
* `C` gives `0x02xxxxxxxx` with `xxxxxxxx ≥ 0x40000000` (see the
  `0x9B990000` / `0x8B990000` / `0x2BB99000` rows above) → C is producing an
  impossible Ch2 bus address; A is right.
* header still garbage but `hi != 0` on the rings → the header is not a CPU
  address; fall back to E (chunk/IBus) and re-derive.

Ring slot expectations:

| observed slot | reading | what it means |
|---|---|---|
| `lo=0xBB9A0000 hi=0x00000000 size=48213` | CPU address → A | keep the `hi==0 → MEMIF` rule; **and** this slot is a data chunk, not the Sub header (`size != 1536`) |
| `lo=0xBB9A0000 hi=0x00000002` | already IBus, but out of range (`≥0x40000000` for Ch2) → A on `lo` | Canon's RscMgr stored the CPU-form address together with the channel; the `hi==0` test alone is not enough, use §5.3 |
| `lo=0x3B9A0000 hi=0x00000002` | IBus verbatim (healthy) | the pool base was already MEMIF-normalised. Note this row alone does **not** distinguish "already IBus" from "CPU address": `MEMIF(0xBB9A0000)` also equals `0x3B9A0000`. The `hi != 0` field is what tells them apart |
| `lo=0x3B9A0000 hi=0x00000003` | IBus verbatim, Ch3 | rings really are DRAM3; header (32-bit, Ch1/Ch2) is still A |
| `lo=0xBB9A0000 hi=0x00000003` | contradictory (Ch3 bus > 2 GB) | RscMgr returned a non-normalised IBus → A on `lo` and report |

`size=1536` at `i==0` would prove that slot 0 is the Sub header and that the
writer must skip it (`for i = 1; i < n; i++`).

---

## 8. Bugs this analysis exposes in the current ML code

`ml_build_r8_150/modules/raw_video/mlv_lite/craw_crx.c`:

```c
typedef uint32_t (*alg_ring_t)(uint32_t h, uint32_t *n,
                               uint32_t **addrs, uint32_t **sizes);   /* line 58 */
...
out->chunk_raw[i] = addrs[i];        /* ~line 467 — 4-byte stride! */
out->chunk_fio[i] = crx_ibus_to_fio(addrs[i]);   /* ~line 468 */
```

1. **`addrs` must be `uint64_t *`.** The ROM stride is 8 (`0xE0883CD6`
   `add.w r1, ip, sl, lsl #3`, dump `0xE0A2DFFC` `ldr.w r0,[r0,r4,lsl#3]`).
   With the current `uint32_t*`, `addrs[1]` reads the **high word of slot 0**
   (usually 0), `addrs[2]` reads the low word of slot 1, and so on — every odd
   index is a channel number, not an address. It only looks correct because
   `first_chunk0` prints index 0.
2. **`CRX_DEFAULT_DRAM_CH 2` + `& 0x7FFFFFFF`** is only right for windows 10/11
   (§6). Replace with §5.1/§5.3. Because it always forces a non-zero high word,
   it never trips `FIO_WriteFileIBus`'s "BufferAddr is CPUAddr" check — the bug
   is silent: the write succeeds, from the wrong DRAM channel.
3. The `fio=0x%08X%08X` sample in `analysis/CRAW_TEST_PROTOCOL.md` §6
   (`0x02000000BB990000`) cannot be produced by the current code (which masks
   bit 31), so that sample is from an older build — do not use it as evidence.
4. `alg_ring_t`'s `sizes` is correct as `uint32_t*` (stride 4).

No other file was modified; these are recommendations only.

---

## 9. Reproduction commands

```bash
python3 scripts/rom_dis_thumb.py E0A2D656 160     # GetMainHeader
python3 scripts/rom_dis_thumb.py E0A2D59C 200     # GetRingList
python3 scripts/rom_dis_thumb.py E0883BC0 200     # algsmgrCreateHandle
python3 scripts/rom_dis_thumb.py E0881514 130     # main-header out params
python3 scripts/rom_dis_thumb.py E08843FA 70      # algsmgrEncCreateHeader
python3 scripts/rom_dis_thumb.py E0880656 100     # algsmgrCreateEncBuffer (Lv0/Lv3)
python3 scripts/rom_dis_thumb.py E088057C 100     # 24-byte record split
python3 scripts/rom_dis_thumb.py E05E142C 120     # algsmgrAddEncBuffer (u64 IBus)
python3 scripts/rom_dis_thumb.py E05E2710 60      # AddEncBuffer call site
python3 scripts/rom_dis_thumb.py E01226D2 40      # ExtractWorkIbusAddr
python3 scripts/rom_dis_thumb.py E084A400 60      # GetIBusAddressOfMemoryChunk
python3 scripts/rom_dis_thumb.py E045E718 30      # MemifApiWrapper -> 0xE0930F3C
python3 scripts/rom_dis_thumb.py E0930F10 70      # MemifWindow::Update + GetIBusAddress
python3 scripts/rom_dis_thumb.py E000A884 70      # R8 boot: program the 12 windows
python3 scripts/rom_dis_thumb.py E08530B8 90      # FIO_WriteFileIBus ABI + checks
python3 scripts/rom_dis_thumb.py E0244F58 60      # _ChainTableSetIbusAddress
python3 scripts/rom_dis_thumb.py E08D91AA 80      # FcsCraw: GetMainHeader x2
python3 scripts/rom_dis_thumb.py E08D9428 40      # "IbusAddr:" chain log
python3 scripts/rom_dis_thumb.py E07B5028 0xB0    # recorder MainAddr + StartEncode
python3 scripts/rom_dis_thumb.py E07B4F6A 90      # completion callback
python3 scripts/rom_dis_thumb.py E0A2DFD4 40      # Canon handle dump (stride 8)
python3 scripts/rom_find_bl.py E0883BC0 E0000000 E1800000   # CreateHandle callers
python3 scripts/rom_find_bl.py E0880656 E0000000 E1800000   # CreateEncBuffer callers
```

`python3 scripts/rom_find_bl.py E0A2D59C E0000000 E1800000` finds **no** `BL`
caller of `GetRingList`, and the literal `0xE0A2D59C`/`0xE0A2D59D` does not occur
anywhere in the ROM (raw 32-bit scan) — it is reached through a computed API
pointer, which is why the consumer side had to be reconstructed from the
producer (`algsmgrCreateHandle` / `0xE0884B38`) instead.

---

## 10. Open items one card run must close

1. `hi` word of every ring slot (§7) — decides whether slots are IBus verbatim
   or CPU addresses, and whether the slot-0 Sub header is included (`size=1536`).
2. One `raw` value outside `0xA0000000..0xBFFFFFFF` for the header (or simply the
   logged `win=`/`memif=` fields), to separate A from C.
3. The first 4 bytes at `hdr_raw` vs the first 4 bytes of the file on the PC —
   the end-to-end proof that channel and bus are both right.

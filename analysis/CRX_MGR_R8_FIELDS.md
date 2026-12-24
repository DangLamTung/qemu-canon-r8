# R8 1.5.0 algsmgr manager — event 4 / outstanding-result field

ROM: `qemu_model/flash/gang100.bin`, base `0xE0000000`, Thumb-2.
Manager: `mgr = *(volatile uint32_t *)0x00012938`.
All addresses below are ROM/RAM virtual addresses. Instructions were read with
`scripts/rom_dis_thumb.py`; the event tables were read as raw words.

## 0. TL;DR

| Question | Answer |
|---|---|
| Event code posted by `FreeEncBuffer` | **4**, to the queue object at **`mgr+0x04`** |
| Event-4 handler | **`0xE05E1A66`** (state 1 or 2 of the encode state machine) |
| Scalar "outstanding result" counter equivalent to EOS R `mgr+0x108` | **NOT FOUND.** There is no field at `mgr+0x108` (no code in the algsmgr regions even accesses it), and the manager is only `0x3B8` bytes. |
| How R8 represents "results handed out but not yet freed" | A circular doubly-linked list of output-buffer/handle nodes: sentinel/head at **`mgr+0x120`**, tail at **`mgr+0x124`**. Nodes are inserted immediately before the client callback runs and removed by the event-4 handler. |
| Practical wait condition | `*(u32 *)(mgr+0x120) == mgr+0x120` (and `*(u32 *)(mgr+0x124) == mgr+0x120`) = no outstanding handles. Optionally also `*(u32 *)(mgr+0x2B8) == 0`. |
| `algsmgrEncInit` arg0 == `*(0x12938)`? | **Yes** (verified from the event-2 path and the flag address it uses). |

Scalar candidates that were checked and rejected for the exact EOS-R semantics are listed in §4.

---

## 1. `FreeEncBuffer` — event 4, queue `mgr+0x4`

`FreeEncBuffer @ 0xE0A2D6A2`:

```asm
0xE0A2D6A8  ldr  r6, [pc, #0x138]   ; r6 = 0x00012938
0xE0A2D6AE  ldr  r0, [r6]           ; r0 = mgr
0xE0A2D6B0  cbnz r0, ...
...
0xE0A2D6E4  movs r0, #0xC           ; 12-byte request
0xE0A2D6E6  bl   0xE086A0A0         ; malloc(0xC)
0xE0A2D6EC  movs r0, #0xC
0xE0A2D6EE  movs r2, #4             ; <-- EVENT ID = 4
0xE0A2D6F0  mov  r3, r4             ; request = { handle, cb, ctx }
0xE0A2D6F2  stm.w r4, {r5, r7, r8}  ; request[0]=handle, [4]=cb, [8]=ctx
0xE0A2D6F6  str  r0, [sp]           ; payload size = 0xC
0xE0A2D6F8  ldr  r1, [r6]           ; r1 = mgr  (message owner)
0xE0A2D6FA  ldr  r0, [r1, #4]       ; r0 = *(mgr+4) = encode queue object
0xE0A2D6FC  bl   0xE0845720         ; PostEvent(queue, owner=mgr, event=4, data, size)
```

`0xE0845720` stores the arguments into the message as
`msg[0]=owner (r1)`, `msg[4]=event (r2)`, `msg[8]=data (r3)`, `msg[0xC]=size ([sp])`
(`0xE084574E str.w r8,[r4]`; `0xE0845752 strd r7,r6,[r4,#4]`).
So the message owner is the manager pointer, not the queue pointer.

For comparison, `FreeAllEncBuffer @ 0xE0A2D730` posts event **7** to the same queue
(`0xE0A2D75C movs r2,#7`, `0xE0A2D760 ldr r0,[r1,#4]`, `0xE0A2D762 bl 0xE0845720`),
matching the earlier notes.

---

## 2. Where events 2/3/4/7/10 are dispatched

### 2.1 The manager has two queues and two event-table objects

`ALGSMGR_Initialize` (the large function at `0xE0A2CE94`; note `0xE0A2CE58` is a
separate small function) initializes the manager as follows:

```asm
0xE0A2CE9A  ldr.w r8, [pc, #0x330]  ; r8 = 0x00012938 (literal at 0xE0A2D1CC)
0xE0A2CEAA  mov.w r7, #0x3B8        ; manager size = 0x3B8
0xE0A2CEC4  bl    0xE0841800        ; allocate 0x3B8 bytes
0xE0A2CEC8  mov   r4, r0            ; r4 = mgr
0xE0A2CECC  bl    0xE086C6C0        ; zero(ptr, 0x3B8)
0xE0A2CED8  str   r0, [r4]          ; mgr+0x00 = type/name tag (= *(0xE134987C) = "AlgsMgr" ptr)
0xE0A2CEDE  str   r0, [r4, #0xC]    ; mgr+0x0C = encode event-table object
0xE0A2CEF4  str   r0, [r4, #0x4]    ; mgr+0x04 = encode queue object ("AlgsMgr")
0xE0A2CF04  str   r0, [r4, #0x10]   ; mgr+0x10 = decode event-table object
0xE0A2CF20  str   r0, [r4, #0x8]    ; mgr+0x08 = decode queue object ("AlgsMgrDec")
0xE0A2CF78  str.w r4, [r8]          ; *(0x00012938) = mgr
```

The two event-table objects are built by:

* `0xE05E21C8` -> `mgr+0x0C` (encode): table base **`0xE1DD863C`**, 13 events, 3 states/event
  (args to `E08452D6`: `r2=0xE1DD863C`, `r3=0xD`, stack `3`).
* `0xE05E21F2` -> `mgr+0x10` (decode): table base **`0xE1DD8774`**, 3 events, 2 states/event
  (`r2=0xE1DD8774`, `r3=3`, stack `2`).

The dispatcher `0xE084526E` (installed as `obj+0xC` by `E08452D6`) uses:
`event = r2`, `count = [obj+0x14]`, `table = [obj+0x10]`, `stride = [obj+0x18]`,
`state = [obj+0x1C]`. It picks entry `table + (event*stride + state)*8`, writes
`entry[0]` back to `[obj+0x1C]` (next state), then calls `entry[1]` with
`(arg0, arg2, arg3)`.

### 2.2 Encode event table (`mgr+0x0C`, base `0xE1DD863C`)

Each event row has 3 `(next_state, handler)` pairs. Relevant rows:

| Event | state 0 | state 1 | state 2 |
|---|---|---|---|
| 0 | `(1, 0xE05E221D)` | `(1, 0)` | `(2, 0)` |
| 2 StartEncode | `(0, 0)` | `(2, 0xE05E2BD1)` | `(2, 0xE05E33E7)` |
| 3 EndEncode | `(0, 0)` | `(1, 0)` | `(1, 0xE05E2D2B)` |
| 4 FreeEncBuffer | `(0, 0)` | `(1, 0xE05E1A67)` | `(2, 0xE05E1A67)` |
| 7 FreeAll | `(0, 0)` | `(1, 0xE05E39DF)` | `(2, 0)` |
| 10 NotifyEndEncode | `(0, 0)` | `(1, 0xE05E3A2D)` | `(2, 0xE05E3A61)` |

Raw rows (addresses are table entries; second word is the handler):

```
0xE1DD866C: 00000000 00000000   event 2 / state 0
0xE1DD8674: 00000002 0xE05E2BD1 event 2 / state 1  <-- StartEncode
0xE1DD867C: 00000002 0xE05E33E7 event 2 / state 2
0xE1DD8684: 00000000 00000000   event 3 / state 0
0xE1DD868C: 00000001 00000000   event 3 / state 1
0xE1DD8694: 00000001 0xE05E2D2B event 3 / state 2  <-- EndEncode
0xE1DD869C: 00000000 00000000   event 4 / state 0
0xE1DD86A4: 00000001 0xE05E1A67 event 4 / state 1  <-- FreeEncBuffer
0xE1DD86AC: 00000002 0xE05E1A67 event 4 / state 2
```

State cycle for one encode + free:

```
initial state 0
  event 0 (manager init event)      -> state 1
  event 2 (StartEncode)             -> state 2, handler 0xE05E2BD0
  event 3 (EndEncode)               -> state 1, handler 0xE05E2D2A
  event 4 (FreeEncBuffer)           -> state 1, handler 0xE05E1A66
```

This is why the event-4 handler is `0xE05E1A66`: after EndEncode the state is 1,
and the event-4 row for state 1 is `(1, 0xE05E1A67)` (Thumb bit set).

---

## 3. The outstanding-result set is a list at `mgr+0x120`

### 3.1 Result path: node inserted, then `cb(ctx, handles)` is called

`EndEncode @ 0xE05E2D2A` is the handler that produces the client result
(event 3, state 2). Key sequence:

```asm
0xE05E3042  ldr  r0, [r4, #8]       ; request+0x08 = descriptor array copy
0xE05E3044  ldr.w r1, [r0, r7, lsl #3]
0xE05E3048  mov  r0, r5             ; r5 = mgr
0xE05E304A  ldrd r2, r3, [r4, #0x20]
0xE05E304E  bl   0xE0883BC0         ; create output buffer / handle node for this descriptor
0xE05E3052  str  r0, [r1, #0x64]    ; request+0x64[descriptor] = handle  (handles[] array)
...
0xE05E308E  ldr  r2, [r4, #0x14]    ; completed-descriptor counter
0xE05E3090  adds r2, r2, #1
0xE05E3092  str  r2, [r4, #0x14]
0xE05E3094  ldr  r0, [r4, #0x18]    ; n
0xE05E3096  cmp  r2, r0
0xE05E3098  bne  ...
0xE05E309A  ldr  r3, [r4, #0xC]     ; request+0x0C = client callback cb
0xE05E309C  cbz  r3, ...
0xE05E309E  ldr  r0, [r4, #0x10]    ; request+0x10 = ctx
0xE05E30A0  add.w r1, r4, #0x64     ; handles[] array
0xE05E30A4  blx  r3                 ; <-- cb(ctx, handles)
```

`0xE0883BC0` creates the node and inserts it into `mgr+0x120`:

```asm
0xE0883D26  movs r0, #0x10
0xE0883D28  bl   0xE086A0A0         ; malloc(0x10) node
0xE0883D2C  str  r4, [r0, #8]       ; node[8] = output buffer object == handle returned to client
...
0xE0883D52  ldr.w r0, [r6, #0x120]  ; r6 = mgr
0xE0883D56  str  r0, [r5, #0]       ; node->next = old head.next
0xE0883D58  ldr.w r0, [r6, #0x120]
0xE0883D5C  str  r5, [r0, #4]       ; old head.next->prev = node
0xE0883D5E  str.w r5, [r6, #0x120]  ; mgr+0x120 = node (head.next)
0xE0883D62  add.w r6, r6, #0x120
0xE0883D66  str  r6, [r5, #4]       ; node->prev = &mgr+0x120 (sentinel)
```

Node layout (0x10 bytes):

| Offset | Meaning |
|---|---|
| `+0x00` | next |
| `+0x04` | prev |
| `+0x08` | output buffer object / handle (this is what `FreeEncBuffer` matches) |
| `+0x0C` | auxiliary object used when the buffer is released (free-done callback holder) |

### 3.2 Event-4 handler removes the matching node

`FreeEncBuffer handler @ 0xE05E1A66`:

```asm
0xE05E1A6E  ldr  r6, [r1]           ; r1 = event-4 payload; r6 = payload[0] = handle
0xE05E1A74  ldr.w r5, [r0, #0x124]  ; r5 = tail (sentinel.prev)
0xE05E1A7E  add.w sl, r0, #0x120    ; sl = &mgr+0x120 (sentinel)
loop:
0xE05E1A9A  ldr  r0, [r5, #8]       ; node->handle
0xE05E1A9C  cmp  r0, r6
0xE05E1A9E  beq  found
0xE05E1AA0  ldr  r5, [r5, #4]       ; node = node->prev
0xE05E1AA2  cmp  r5, sl
0xE05E1AA4  bne  loop
```

After releasing the encoder resources, the node is unlinked at
`0xE05E1E98..0xE05E1EAC`:

```asm
0xE05E1E98  ldr  r5, [r5, #4]
0xE05E1E9A  ldrd r0, r1, [r4]       ; node->next, node->prev
0xE05E1E9E  str  r1, [r0, #4]       ; next->prev = prev
0xE05E1EA4  str  r0, [r1]           ; prev->next = next
0xE05E1EA6  movs r0, #0
0xE05E1EA8  str  r0, [r4, #4]
0xE05E1EAA  str  r0, [r4]
0xE05E1EAC  mov  r0, r4
0xE05E1EAE  bl   0xE0869B9A         ; free(node)
```

The empty-list test is also used by Canon itself in the same handler:

```asm
0xE05E1F5C  ldr.w r1, [r8, #0x124]
0xE05E1F60  cmp  r1, sl             ; sl = mgr+0x120
0xE05E1F62  bne  ...
```

### 3.3 Conclusion for the counter

The number of "encode results handed to the client callback but not yet freed" is
**the number of nodes in the list headed by `mgr+0x120`**, not a scalar at
`mgr+0x108`. Empty means:

```c
#define MGR  (*(volatile uint32_t *)0x12938u)

static int crx_results_pending(void)
{
    uint32_t m = MGR;
    if (!m) return 0;                          /* manager not up yet */
    return *(volatile uint32_t *)(m + 0x120) != (m + 0x120);
}
```

A belt-and-braces version can also check the tail:

```c
return *(volatile uint32_t *)(m + 0x120) != (m + 0x120) ||
       *(volatile uint32_t *)(m + 0x124) != (m + 0x120);
```

After `FreeEncBuffer(h,0,0)`, wait until this is false, then keep the existing
~10 ms settle delay.

**Why not `mgr+0x108`:** the manager is allocated/zeroed with length `0x3B8`
(`0xE0A2CEAA mov.w r7,#0x3B8`; allocate `0xE0A2CEC4`; zero `0xE0A2CECC`), and a
scan of the three algsmgr code regions (`0xE0A2C000..0xE0A2E500`,
`0xE05E1400..0xE05E3C00`, `0xE0880000..0xE0884000`) found **no direct
`ldr/str [reg,#0x108]`** (a computed `mgr+0x108` cannot be ruled out by this
scan alone, but no code in those regions forms that base either). There is no
evidence for the EOS R field in the R8 manager layout.

---

## 4. Scalar candidates checked and rejected

These are the only scalar fields in `mgr` that are written in the encode
start/end/free paths. None of them matches "increment when `cb()` is called,
decrement when `FreeEncBuffer` is processed".

| Offset | What it really is | Evidence |
|---|---|---|
| `mgr+0x2B8` | encoder-busy / hold flag, not a count | set to 1 only in the `desc[0] >= 0x10` start path at `0xE05E2A22`; cleared to 0 in EndEncode at `0xE05E30F6`; tested by event-4 handler at `0xE05E1F1A` and EndEncode at `0xE05E3180`. It is **not** changed by `FreeEncBuffer`. |
| `mgr+0x2BC` | multi-pass/descriptor counter | reset to 0 by event 0 handler at `0xE05E2238`; incremented at `0xE05E2C00`/`0xE05E2C06` when a descriptor's `+0x44` word is `1`; decremented at `0xE05E30E0`/`0xE05E30E8` when `+0x44` is `2`. Increment is in StartEncode, not in the result callback. |
| `mgr+0x220` | "request queued/held" flag | set to 1 at `0xE05E3148` in EndEncode; cleared at `0xE05E1F0A` (event-4) and `0xE05E3172` (EndEncode) when the current request is released. Binary, not a count. |
| `mgr+0x1A0` | pointer to the current request being closed | freed/cleared at `0xE05E1EFC..0xE05E1F0A` and `0xE05E3166..0xE05E3172`. |
| `mgr+0x3B4` | unknown flag set together with `+0x220` in the `desc[0] >= 0x10` path | `0xE05E2BAA str.w sl,[r5,#0x3b4]`; read at `0xE05E177A`. Not touched by event 4. |
| CBR object `+0x1C` (not mgr) | state index 0/1/2 of the event table | `0xE084526E` writes `entry[0]` into `[obj+0x1C]`; `0xE0845384` sets it. |

If a single scalar must be polled for the `desc[0] >= 0x10` families, `+0x2B8`
is the closest "encoder idle" flag; for CRX `desc[0] = 0` the list at `+0x120`
is the authoritative condition.

---

## 5. Is `algsmgrEncInit`'s first argument the same `mgr` as `*(0x12938)`?

**Yes.**

Chain of evidence:

1. `StartEncode @ 0xE0A2D0EC` loads `sb = 0x00012938` (`0xE0A2D0F2 ldr.w sb,[pc,#0xD8]`,
   literal at `0xE0A2D1CC`), then:
   ```asm
   0xE0A2D3AE  movs r2, #2            ; event 2
   0xE0A2D3B0  ldr  r1, [sb]          ; r1 = *(0x12938) = mgr  (message owner)
   0xE0A2D3B6  mov  r3, r5            ; request
   0xE0A2D3B8  ldr  r0, [r1, #4]      ; queue = *(mgr+4)
   0xE0A2D3BA  bl   0xE0845720        ; PostEvent(queue, owner=mgr, event=2, request, 0x70)
   ```
2. `PostEvent` stores `owner` into `msg[0]` (`0xE084574E str.w r8,[r4]`).
3. The encode event dispatcher `0xE0A2CE58` forwards its four arguments to the
   encode CBR object `mgr+0x0C` (`0xE0A2CE6A ldr r0,[r0,#0xC]`,
   `0xE0A2CE6C bl 0xE0845254`), which calls `mgr+0xC`'s handler
   `0xE084526E` with those arguments. The first argument is the manager.
4. Event 2 (state 1) calls `0xE05E25B6` with `r0 = mgr`:
   `0xE05E2D1A bl 0xE05E25B6`.
5. `0xE05E25B6` keeps `r0` in `r4` (`0xE05E25BA mov r4,r0`) and calls the
   initializer at:
   ```asm
   0xE05E265C  bl 0xE088280C          ; algsmgrEncInit(mgr, ..., request)
   ```
6. `algsmgrEncInit @ 0xE088280C`:
   ```asm
   0xE0882810  mov  r4, r2            ; r4 = request
   0xE0882818  mov  r8, r0            ; r8 = arg0 = mgr
   0xE088281E  ldr  r1, [r4, #0x1C]   ; id = request[0x1C]
   0xE0882820  add.w r0, r8, r1, lsl #2
   0xE0882824  ldr.w r0, [r0, #0x1A8] ; flag = mgr + 0x1A8 + 4*id
   0xE0882828  cmp  r0, #0
   0xE088282A  bne  done
   ...
   0xE0882938  ldr  r1, [r4, #0x1C]
   0xE088293A  add.w r0, r8, r1, lsl #2
   0xE088293E  str.w r7, [r0, #0x1A8] ; flag = 1
   ```
   `r8` is `arg0`, and the same register is used both for the flag base and for
   the rest of the manager fields (`[r8+0x18C]`, `[r8+0x190]`, `[r8+0x274]`,
   `[r8+0x2A8]`, ...), confirming it is the `0x3B8`-byte manager.

The exact "message owner -> arg0" step (3) is the only inferred link, but it is
strong: every handler reached through this table dereferences fields that
`ALGSMGR_Initialize` set on the object stored at `0x12938` (`+0x114`, `+0x118`,
`+0x120`, `+0x12C`, `+0x18C`, `+0x1A8`, `+0x2B8`, `+0x3B4`), and `PostEvent`
explicitly records the manager as the message owner.

So the flag for encoder id `N` is:

```c
uint32_t mgr = *(volatile uint32_t *)0x12938u;
uint32_t *flag = (uint32_t *)(mgr + 0x1A8 + 4 * id);   /* id = request[0x1C], 0 for CRX type 0 */
```

and clearing it before `StartEncode` does force a re-init (same mechanism as
EOS R, different offset).

---

## 6. Other manager fields identified

Confidence: **verified** = seen written/read with matching init code and use;
**guess** = inferred from context only.

| Offset | Meaning | Confidence | Evidence |
|---|---|---|---|
| `+0x00` | type/name tag (`*(0xE134987C)` = ptr to `"AlgsMgr"`) | verified | written `0xE0A2CED8`; compared with `handle[0]` at `0xE05E1AAE..0xE05E1AB4` |
| `+0x04` | encode queue object (`"AlgsMgr"`) | verified | created/stored `0xE0A2CEF0/CEF4`; used by StartEncode `0xE0A2D3B8`, FreeEncBuffer `0xE0A2D6FA`, FreeAll `0xE0A2D760` |
| `+0x08` | decode queue object (`"AlgsMgrDec"`) | verified | created/stored `0xE0A2CF1C/CF20`; destroyed at `0xE0A2CFE0` |
| `+0x0C` | encode event-table object / CBR (table `0xE1DD863C`, 13x3) | verified | created `0xE05E21C8`, stored `0xE0A2CEDE`; used `0xE0A2CE6A` |
| `+0x10` | decode event-table object / CBR (table `0xE1DD8774`, 3x2) | verified | created `0xE05E21F2`, stored `0xE0A2CF04`; used `0xE0A2CDEE` |
| `+0x14` | `ALGSMGR_Initialize` arg0 (heap/config selector) | verified | `0xE0A2CED0 strd r5,r6,[r4,#0x14]` |
| `+0x18` | `ALGSMGR_Initialize` arg1 | verified | same `strd` |
| `+0x1C` | binary semaphore (created with name `"AlgsMgr"`; probably `hEncInitSem`) | verified object, name guess | `0xE0A2CF38 str r0,[r4,#0x1C]` after `E086B848("AlgsMgr",0)` |
| `+0x20` | binary semaphore (created with name `"AlgsMgrNotify"`) | verified | `0xE0A2CF42 str r0,[r4,#0x20]` after `E086B848("AlgsMgrNotify",0)` |
| `+0x28`, `+0x2C` | initialized to 7 (initial state/event masks) | verified | `0xE0A2CF7C/CF7E` |
| `+0xE0`, `+0xE4` | optional notify callback + ctx | verified | `0xE0A2D020 ldr [mgr+0xE0]; 0xE0A2D026 strd r5,r4,[mgr+0xE0]` |
| `+0x114` | 0 at init; read as encoder-related value in event-2 path | verified / meaning guess | init zero at `0xE0A2CF82`; `0xE05E25E8 ldr r0,[mgr+0x114]` |
| `+0x118` / `+0x11C` | list sentinel #1 (next/prev), used for pending work | verified | `0xE0A2CF44..CF4A`; iterated at `0xE05E1458`, `0xE0880C42` |
| `+0x120` / `+0x124` | **outstanding encode result/handle list** (head.next / tail) | verified | init `0xE0A2CF4C..CF52`; insert `0xE0883D52..D5E`; remove `0xE05E1E98..EAC`; empty test `0xE05E1F60` |
| `+0x128` / `+0x12C` | pending `StartEncode` request queue | verified | init `0xE0A2CF54..CF5A`; enqueue on busy/failure `0xE05E2C3E..2C4E`, `0xE05E2CBC..2CC8`, `0xE05E28C0..28CA`; dequeue `0xE05E1404` |
| `+0x130` / `+0x134` | list sentinel #4 (decode/sub-buffer related) | verified | init `0xE0A2CF5C..CF62`; iterated at `0xE05E368A` |
| `+0x18C` / `+0x190` | 64-bit processed-byte counter | verified | read as a pair by `0xE08808D8` (`ldrd r1,r0,[r0,#0x18C]; add r0,r1`), logged at `0xE05E2660..2676` |
| `+0x194`, `+0x198` | last callback progress values | verified | written at `0xE0880F72/0F78`, read at `0xE0880EE0/0EF0` |
| `+0x1A0` | pointer to the request currently being closed | verified | written in event-2 path `0xE05E24D0`, `0xE05E253E`, `0xE05E2596`; freed/cleared `0xE05E1EFC..1F0A`, `0xE05E3166..3172` |
| `+0x1A8 + 4*id` | "encoder id `id` already initialized" flags | verified | read `0xE0882824`, set `0xE088293E`; `id = request[0x1C]` |
| `+0x220` | request hold/queued flag | verified | set 1 `0xE05E3148`; cleared `0xE05E1F0A`, `0xE05E3172`; tested `0xE05E2CD8`, `0xE0880C30` |
| `+0x2A0` | total / expected size (compared with `+0x18C/+0x190`) | guess | `0xE05E2792 ldr r2,[mgr+0x2A0]` then compared with `E08808D8(mgr)` |
| `+0x2A4`, `+0x2A8` | work-memory list/pointer (allocated/freed) | guess (usage verified) | `0xE05E158A/15A8/15AE`, `0xE05E268A`, `0xE05E2700/270E` |
| `+0x2B8` | encoder busy / hold flag | verified (meaning) | set `0xE05E2A22`; clear `0xE05E30F6`; tested `0xE05E1F1A`, `0xE05E3180` |
| `+0x2BC` | multi-pass / descriptor counter | verified (mechanism) | reset `0xE05E2238`; inc `0xE05E2C00/06`; dec `0xE05E30E0/E8` |
| `+0x2C0 + 8*id` | per-encoder work-buffer pointer | verified | `0xE088152A..1560` (`ldr [mgr+id*8+0x2C0]`, alloc if NULL) |
| `+0x2C4 + 8*id` | per-encoder work-buffer size | verified | `0xE088153C..1552` |
| `+0x3B4` | unknown flag set with `+0x220` in the `desc[0] >= 0x10` path | guess | set `0xE05E2BAA`; read `0xE05E177A` |

---

## 7. Suggested wait after `FreeEncBuffer`

```c
#define MGR  (*(volatile uint32_t *)0x12938u)

static int crx_mgr_results_pending(void)
{
    uint32_t m = MGR;
    if (!m) return 0;
    /* empty iff both ends of the circular list point at the sentinel */
    return (*(volatile uint32_t *)(m + 0x120) != (m + 0x120)) ||
           (*(volatile uint32_t *)(m + 0x124) != (m + 0x120));
}

/* after StartEncode + callback has handed us the handle(s): */
FreeEncBuffer(handle, 0, 0);

uint64_t t0 = get_us_clock();
while (crx_mgr_results_pending() && get_us_clock() - t0 < 500000)
    msleep(2);
msleep(10);
```

Notes:

* The sentinel address is `m + 0x120` (not a magic value). The list can contain
  more than one node if several handles are outstanding (e.g. two pipelined
  encodes), so do not compare against a previously cached head pointer.
* If the timeout fires, log `*(u32*)(m+0x120)`, `*(u32*)(m+0x124)` and
  `*(u32*)(m+0x2B8)`; a stuck list means the event-4 handler never released a
  buffer (same failure mode as EOS R).
* For CRX type 0, `mgr+0x2B8` is usually 0; it is only set by the
  `desc[0] >= 0x10` start path. The list at `+0x120` is the general condition.

---

## 8. Reproduction commands

```bash
python3 scripts/rom_dis_thumb.py E0A2D6A2 160     # FreeEncBuffer (event 4)
python3 scripts/rom_dis_thumb.py E0A2CE94 300     # ALGSMGR_Initialize
python3 scripts/rom_dis_thumb.py E05E2BD0 220     # event 2 handler (StartEncode)
python3 scripts/rom_dis_thumb.py E05E2D2A 600     # event 3 handler (EndEncode + cb)
python3 scripts/rom_dis_thumb.py E05E1A66 700     # event 4 handler (FreeEncBuffer)
python3 scripts/rom_dis_thumb.py E088280C 340     # algsmgrEncInit (flag +0x1A8)
python3 scripts/rom_dis_thumb.py E0883BC0 200     # node insert into mgr+0x120
```

Raw event table dump (13 rows x 3 states, 8 bytes per entry) from
`0xE1DD863C`; the decode table is 3 rows x 2 states at `0xE1DD8774`.

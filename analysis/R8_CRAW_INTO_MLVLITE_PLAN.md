# Kế hoạch: C-RAW (lossless CRX) recording cho R8 `1.5.0` — tích hợp vào `mlv_lite`

Mục tiêu: `mlv_lite` ghi **RAW lossless bằng encoder CR3 của Canon** (như EOS R fork đã
làm), thay vì chỉ ghi RAW không nén. Tham chiếu: repo `rizmarino/magiclantern-eosr`
(firmware EOS R 1.8.0, camera-verified), đối chiếu với ROM R8 `gang100.bin`.

---

## 1. Vì sao đường này khả thi (bằng chứng từ EOS R fork)

EOS R fork đã chứng minh trên máy thật (doc `docs/eos-r/raw-video.md`):

| Nội dung | Số đo của họ |
|---|---|
| Lossless 4K Full frame `4104x2168` 10-bit 23.98p | clean (99/99, 244/245 frame) |
| Lossless `3840x2160` 10-bit 23.98p / 29.97p | clean (29.97p: rớt 3/483 frame) |
| Lossless `3840x2160` 12-bit 23.98p | clean (373/374) |
| 4K tall/wide **kể cả Open Gate 3:2** 10-bit 23.98p | clean |
| Tỷ lệ nén | **2.6–3.9 bits/px** (25–38 % của raw) |
| Tốc độ thẻ đo được | V90 ~170–180 MiB/s; Lexar 1667x ~110 MiB/s |

Điểm mấu chốt: họ **không** gọi `CRawEncInit/EncSet` như nhánh CRaw-internals mà mình từng
thử (đã kẹt ở `CRaw.c:256` → `KerRLock.c:205` → `DengenApi.c:643`). Họ gọi **algsmgr** —
encoder manager đã chạy sẵn — nên toàn bộ ngữ cảnh task/lock/power do Canon lo.

---

## 2. Hợp đồng API của EOS R (để đối chiếu)

```c
uint32_t desc[11] = { 0, w, h, 0, 0, bpp, addr, line, 0, 0, 0 };  /* desc[0]=0: lossless CR3 */
ALGSMGR_StartEncode(desc, 1, cb, 0);   /* 0xE066B032 */
/* cb(ctx, handles): handles[0] = encoder handle, chạy trên task algsmgr */
GetMainHeader(h, &addr, &size);        /* 0xE066B4E4 */
GetRingList(h, &n, &addrs, &sizes);    /* 0xE066B49C */
FreeEncBuffer(h, 0, 0);                /* 0xE066B522 */
```
Kèm 3 bí quyết bắt buộc (nếu thiếu là treo/hỏng):

1. **`mgr+0x124` = cờ "encoder id 0 đã init"**. Canon chỉ init 1 lần rồi set cờ và không ai
   clear ⇒ phải **clear trước khi encode** để Canon init lại theo descriptor của mình
   (sai depth ⇒ 10-bit treo máy), và **clear lại khi xong** để ảnh tĩnh của Canon init lại.
2. **Output buffer là `physical + 0x80000000`** (vd `0xBB990000`), CPU đọc vùng
   `0x8…–0xB…` = open bus (`0xFF`). Chỉ main header đọc được qua alias `|0x40000000`;
   **chunk phải copy bằng HPCopy/XDMAC** hoặc ghi thẳng ra thẻ bằng FIO IBus.
3. **Free bất đồng bộ** (event 4) + codec dùng ring 8 slot ⇒ sau `FreeEncBuffer` phải
   chờ `mgr+0x108` (số result đang chờ) về 0 rồi mới `StartEncode` tiếp, nếu không sẽ treo
   khi encode back-to-back.

---

## 3. Bản đồ R8 `1.5.0` — cái đã tìm được (từ `gang100.bin`)

Đã xác định bằng disassembly trong phiên này:

| Vai trò | EOS R | **R8 `1.5.0`** | Bằng chứng |
|---|---|---|---|
| `ALGSMGR_StartEncode(desc,n,cb,ctx)` | `0xE066B032` | **`0xE0A2D0EC`** | kiểm `MEM(0x12938)!=0` (assert dòng 178), `n<=3` (dòng 179), `malloc(0x70)` request + copy `n*0x58` descriptor từ `desc` |
| algsmgr manager pointer | RAM `0x5A80` | **RAM `0x00012938`** | literal `0xE0A2D1CC → 0x00012938`, dùng bởi cả 22 hàm API |
| `GetRingList(h,&n,&addrs,&sizes)` | `0xE066B49C` | **`0xE0A2D59C`** | 4 tham số; ghi `h+0x18 → *n`, `h+0x1C → *addrs`, `h+0x20 → *sizes`; trả `0` ok / `7` handle sai |
| `GetMainHeader(h,&addr,&size)` | `0xE066B4E4` | **`0xE0A2D656`** | 3 tham số; ghi `h+0x08 → *addr`, `h+0x0C → *size`; `0` ok / `7` |
| `FreeEncBuffer(h,cb,ctx)` | `0xE066B522` | **`0xE0A2D6A2`** | log `FreeEncBuffer : %#x` + `TryPostEvent` |
| `FreeAllEncBuffer()` | `0xE066B592` | **`0xE0A2D730`** | log `FreeAllEncBuffer` |
| `SubEncBuffer` | — | `0xE0A2DB28` | log `SubEncBuffer : %#x` |
| `NotifyEndEncode` | — | `0xE0A2D78E` | log `NotifyEndEncode : TryPostEvent` |
| `PrepareEncode` | — | `0xE0A2D946` | log `PrepareEncode : TryPostEvent` |
| `EncodeEnd` / `EndEncodeInterrupt` | — | `0xE0A2D9B0` / `0xE0A2DA24` | |
| `ALGSMGR_Initialize` / `Terminate` | — | `0xE0A2CE58` / `0xE0A2CFBC` | |
| `Regist` / `Unregist` (CBR) | — | `0xE0A2D02E` / `0xE0A2D08E` | |

**Khác biệt quan trọng so với EOS R:** trên R8, `StartEncode @0xE0A2D0EC` copy
**`n * 0x58` byte** cho mỗi descriptor (`mul.w r0, r7, #0x58`) và **assert `n <= 3`**, còn
`desc[0]`/`desc[1..]` được đọc theo nhiều offset tới `+0x44`. Code EOS R chỉ khai báo
`uint32_t desc[11]` (44 byte) rồi truyền `n = 1`, nên với R8 phải cấp **struct 0x58 byte
(zeroed)** — cấp 11 word là không đủ cho vùng mà hàm sẽ copy/đọc.

⚠️ Các field offset dưới đây **suy ra từ lệnh trong log call** của chính R8
(`ldr` tại `+0x08`, `+0x14`, `+0x18`, `+0x1C`, `ldrh` tại `+0x34/+0x36`, `ldr` tại
`+0x3C/+0x44`), nên **chưa được coi là đã chứng minh**; Phase 0 xác nhận bằng cách so
`bits/px` thu được với giá trị mong đợi.

Các field đã thấy trong log call của `StartEncode` (R8): `desc[2]` (+0x08), `desc[5]`
(+0x14), `desc[6]` (+0x18), `desc[7]` (+0x1C), `u16` tại `+0x34/+0x36`, `u32` tại `+0x3C/+0x44`.

### Cái còn phải tìm (Phase 0)
| # | Cần | Cách tìm |
|---|---|---|
| 1 | ~~Offset cờ init encoder~~ **ĐÃ TÌM RA: `MEM(0x12938) + 0x1A8 + 4*id`** (mục 3c) | Phase 0 chỉ cần xác nhận `MEM(0x12938) != 0` trong Movie LV và đọc cờ |
| 2 | Offset "outstanding results" (EOS R: `+0x108`) — **chỉ cần nếu muốn tự biết khi nào free xong**; cách chắc chắn hơn là dùng chính **callback** (mục 3d) | dump `manager[0x00..0x200]`, hoặc đơn giản: chờ callback rồi mới `StartEncode` frame kế |
| 3 | ~~HPCopy~~ **ĐÃ TÌM: 7 overload ở `0xE02BEB2A..0xE02BEDDE`, helper `0xE02BEAEE`** — nhưng **không bắt buộc**, `FIO_WriteFileIBus` đủ | (mục 3g) |
| 4 | Pack config Mem1Path R8 (`+0x18` width field, `+0x64` pack[5] trên EOS R) | R8 đã có `RAW_LV_IMGC_STATE 0x16078` (+0x54 bpp, +0x58 width) trong `consts.h`; cần dump thêm vùng +0x60..+0x74 để xác định pack words |
| 5 | ~~`ALGSMGR_Initialize` có chạy lúc boot?~~ **ĐÃ XÁC NHẬN: có** — đăng ký subsystem id `100 (0x64)` ở bảng `0xE0A2D288` (mục 3d), nên manager tồn tại sau boot | chỉ cần đọc `MEM(0x12938)` trong probe để chắc chắn |
| 6 | Alias đọc được của main header trên R8 | thử `addr & 0x3FFFFFFF` + `0x40000000` (như EOS R) và `addr + 0x80000000` |
| 7 | **DRAM channel** của chunk encoder | **đã có khuôn mẫu**: `consts.h:154-175` ghi `state[0xa0]` = DRAM channel (`0x22` = Ch2) cho buffer RAW LV, và địa chỉ IBus dạng `ch:addr` (`2:10080000`). Phase 0 đọc `state[0xa0]` cho frame nguồn; cho chunk encoder thì đọc cùng field trên object tương ứng, hoặc fallback: ghi thử rồi so SHA-256 với bản copy |

⇒ **Phase 0 chính là một probe read-only**, không gọi encode.

---

### 3b. Bằng chứng mạnh: **Canon dùng chính `ALGSMGR_StartEncode` cho movie trên R8**

`0xE0A2D0EC` có **2 caller trong ROM**, cả hai đều thuộc đường encoder:

| Caller | Vùng | Ý nghĩa |
|---|---|---|
| `0xE05AF904` | `0xE05Axxxx` = `EncDrvWrapper`/MVR | đường **quay movie** của Canon |
| `0xE07B50CE` | `0xE07Bxxxx` = Algs/encoder | đường encode ảnh |

Disassembly của caller movie (`0xE05AF8F2..0xE05AF91E`):

```asm
0xE05AF8F2  movs r0, #0
0xE05AF8F4  bl   0xE05F35A8        ; chuẩn bị tham số
0xE05AF8FA  mov  r3, r5            ; ctx  = r5
0xE05AF8FC  str.w r0, [r4, #0x654]
0xE05AF900  mov  r1, r7            ; n    = r7
0xE05AF902  mov  r0, sp            ; desc = buffer trên stack
0xE05AF904  bl   0xE0A2D0EC        ; ALGSMGR_StartEncode(desc, n, cb, ctx)
0xE05AF908  lsls r0, r0, #31       ; ★ kiểm bit0
0xE05AF90A  beq  ok                ; bit0 = 0 -> OK
0xE05AF90C  ... assert (dòng 432)  ; bit0 = 1 -> FAIL
```

Ba kết luận dùng được ngay:

1. **`StartEncode` trả `0` = OK, `bit0` = 1 = lỗi** — xác nhận đúng như EOS R dùng
   (`if (rc & 1) fail`). Không cần đoán.
2. **Descriptor = `0x58` byte** và Canon ghi field tới **`+0x44`** (các `str` ở
   `sp+0x64, +0x6C, +0x70, +0x78, +0x80, +0x88, +0x90, +0x98, +0x9C` khi `n = 2`, tức
   descriptor thứ hai ở `sp+0x58` + offset `0x0C…0x44`). ⇒ cấp **struct 0x58 zeroed** là
   đúng, và các field ngoài `desc[0..7]` là **tuỳ chọn** (EOS R bỏ trống vẫn chạy).
3. **`n` có thể > 1** — caller movie truyền `n = r7` (suy ra `n = 2` từ kích thước frame
   stack `0xB0`). Với CRX Bayer 1 plane thì `n = 1` là điểm khởi đầu hợp lý, nhưng nếu
   `StartEncode` trả lỗi thì thử `n = 2`.

Điểm quan trọng nhất: **algsmgr là API mà chính Canon dùng trong movie mode.** Khác hẳn nhánh
`CRawEncInit/EncSet` (chỉ đường ảnh tĩnh), nên khả năng gọi được từ `mlv_lite` trong movie
LiveView là **cao**, và cũng giải thích vì sao EOS R fork làm được.


### 3c. Cờ "encoder id đã init" trên R8 — **đã tìm ra địa chỉ**

Đây là bí quyết #1 của EOS R (`mgr+0x124+4N`): Canon chỉ init encoder một lần rồi set cờ và
**không ai clear**, nên muốn encode theo descriptor của mình thì phải clear cờ trước, rồi
clear lại khi xong.

Trên R8, chuỗi là:

```
0xE05E2D1A  (method)  ->  0xE05E25B6(chan, obj)  ->  0xE088280C(chan, arg, obj)  = algsmgrEncInit
```

Disassembly `algsmgrEncInit @0xE088280C`:

```asm
0xE0882812  ldr  r5, [r2, #20]        ; id = obj[20]
0xE088281E  ldr  r1, [r4, #28]        ; id (khác) từ obj[28]
0xE0882820  add.w r0, r8, r1, lsl #2  ; r8 = chan  ⇒  r0 = chan + id*4
0xE0882824  ldr.w r0, [r0, #0x1A8]    ; ★ ĐỌC CỜ
0xE0882828  cmp  r0, #0
0xE088282A  bne  done                 ; cờ != 0 -> KHÔNG init lại, bỏ qua
   ... build cfg trên stack, rồi:
0xE0882934  bl   0xE088F4BC           ; EncIni(id, cfg)
0xE0882938  ldr  r1, [r4, #28]        ; id
0xE088293A  add.w r0, r8, r1, lsl #2
0xE088293E  str.w r7, [r0, #0x1A8]    ; ★ SET CỜ = 1  (r7 = 1)
```

⇒ **Cờ nằm ở `chan + 0x1A8 + id*4`**, và `chan` chính là manager object mà
`ALGSMGR_StartEncode` kiểm tra qua `MEM(0x12938)` (hàm `0xE088280C` là con của
`0xE05E25B6`, một method của chính lớp manager đó — cùng dùng `[chan+0x114]`,
`[chan+0x18c]`, `[chan+0x190]`, `[chan+0x274]`).

**Hệ quả cho kế hoạch:**

| Việc | Cách làm trên R8 |
|---|---|
| Ép Canon init lại encoder theo descriptor của mình | ghi `MEM(MEM(0x12938) + 0x1A8 + 4*id) = 0` **trước** `StartEncode` |
| Trả encoder về cấu hình cho ảnh tĩnh của Canon | ghi lại `0` (hoặc để Canon tự set) khi kết thúc clip |
| Biết chắc việc init đã xảy ra | đọc cờ đó sau `StartEncode` → phải bằng 1 |

Nghĩa là **Phase 0 không còn phải "tìm" offset này nữa** — chỉ cần xác nhận
`MEM(0x12938) != 0` trong Movie LV và dump `manager[0x00..0x200]` để tìm nốt offset
"outstanding results" (tương đương `mgr+0x108` của EOS R).

⚠️ Lưu ý an toàn: nếu cờ bị clear mà `StartEncode` không thành công (timeout), encoder có
thể ở trạng thái nửa init — phải giữ nguyên tắc timeout 8 s + cảnh báo restart.


### 3d. Cơ chế hoàn tất & free trên R8 — và vì sao CRX **không cần patch ROM**

Disassembly `FreeEncBuffer @0xE0A2D6A2` và `FreeAllEncBuffer @0xE0A2D730`:

```asm
; FreeEncBuffer(handle, cb, ctx)
0xE0A2D6A8  ldr r6,=0xE0A2D7E4   ; r6 = &MEM(0x12938)
0xE0A2D6AE  ldr r0,[r6]; cbnz r0 ; assert manager != 0 (dòng 428)
0xE0A2D6C4  ldr r0,[r6]; ldrb r0,[r0,#20]   ; log level ở mgr+0x14
0xE0A2D6E4  malloc(12)           ; request {handle, cb, ctx}
0xE0A2D6F8  ldr r1,[r6]; ldr r0,[r1,#4]     ; r0 = mgr+0x4  = QUEUE
0xE0A2D6FA  bl  0xE0845720       ; post event id = 4  → task algsmgr xử lý
```

```asm
; FreeAllEncBuffer()
0xE0A2D75C  movs r2,#7          ; post event id = 7
0xE0A2D760  ldr r0,[r1,#4]      ; cùng queue mgr+0x4
```

`NotifyEndEncode @0xE0A2D78E` post **event 10** trên cùng queue.

⇒ **Giao thức đầy đủ trên R8:**

| Bước | Cơ chế |
|---|---|
| Gọi encode | `ALGSMGR_StartEncode(desc,1,cb,ctx)` — trả ngay, `bit0`=lỗi |
| Callback hoàn tất | `cb(ctx, handle)` chạy **trong task algsmgr** (không phải context của mình) |
| Đọc header/ring | `GetMainHeader(handle,&addr,&size)` / `GetRingList(handle,&n,&addrs,&sizes)` — **chỉ hợp lệ trong/sau callback** |
| Trả buffer | `FreeEncBuffer(handle,0,0)` → post **event 4**; `FreeAllEncBuffer()` → post **event 7** |
| Queue giao tiếp | **`mgr+0x4`** |

**algsmgr được đăng ký lúc boot** — bảng đăng ký subsystem ở `0xE0A2D288`:

```
0xE0A2D28C: 0x00000064   ; id = 100 (0x64)
0xE0A2D290: 0xE134987C
0xE0A2D294: 0xE0A2CE59   ; ALGSMGR_Initialize | 1
0xE0A2D298: 0xE0A2CDE1   ; algsmgrDecEventDispatch | 1
0xE0A2D29C: "AlgsMgrNotify"
0xE0A2D2AC: "ALGSMGR_Initialize: ..."
```

⇒ **manager tồn tại sau boot**, không cần ML khởi tạo gì.

Sửa lại caller map (theo rule 23 của skill: phải quét cả `B.W`, không chỉ `BL`):
`StartEncode` **3** refs (`0xE05AF904` BL, `0xE07B50CE` BL, `0xE0C7AB9A` B.W), `GetMainHeader` **4**,
`FreeEncBuffer` **8**, `FreeAllEncBuffer` **5**. `ALGSMGR_Initialize` và `GetRingList` **0 refs
trực tiếp** — `Initialize` đến từ bảng đăng ký ở trên, còn `GetRingList` sẽ được xác nhận ở
Phase 0 bằng cách gọi trực tiếp.

### 3e. Ưu thế lớn so với `ogate`: **CRX không cần patch ROM, không cần MMU**

`ogate` phải patch ROM/RAM và do đó bị chặn bởi `MAX_PATCHES = 32`
(`src/patch.h`; rule 22 của skill: hết budget thì **cả batch bị từ chối** với
`E_PATCH_TOO_MANY_PATCHES`), cộng thêm rủi ro MMU remap.

Đường CRX thì **chỉ gọi API**: `StartEncode` → callback → `GetMainHeader/GetRingList` →
`FreeEncBuffer`, cộng với clear cờ init trong RAM `MEM(0x12938)`.

**⇒ 0 patch, 0 MMU page, 0 đụng code Canon** — giảm hẳn cả lớp rủi ro mà `ogate` đang mang.
Đây là lý do nên ưu tiên CRX cho phần RAW lossless, và để `ogate` lo phần khung hình.


### 3f. `StartEncode` là **IPC**: post event 2 vào queue `mgr+0x4` — và bảng type của `desc[0]`

Phần cuối của `ALGSMGR_StartEncode @0xE0A2D0EC` (đọc trực tiếp từ ROM) cho biết toàn bộ đường đi:

```asm
; r5 = request 0x70 byte vừa cấp; đã set:
;   [r5+0x08] = bản copy descriptor, [r5+0x0C] = cb, [r5+0x10] = ctx,
;   [r5+0x14] = 0, [r5+0x18] = n, [r5+0x20] = 0
0xE0A2D1BE  ldr r0,[r5,#8]        ; desc copy
0xE0A2D1C0  ldr r1,[r0,#0]        ; r1 = desc[0] = ENCODE TYPE
0xE0A2D1C2  movs r0,#190          ; 0xBE
0xE0A2D1C4  cmp  r1,#23
0xE0A2D1C6  bcs  (type >= 23)
0xE0A2D38C  tbb  [pc, r1]         ; ★ bảng nhảy theo TYPE (23 entry, mỗi entry 1 byte)
   ; type 0..12  -> 0x0C -> 0xE0A2D390 + 2*0x0C = 0xE0A2D3A8   (giữ r0 = 190)
   ; type 13..   -> 0x34 -> 0xE0A2D3F8: movs r0,#100 ; b 0xE0A2D3A8
0xE0A2D3A8  str  r0,[r5,#0x50]    ; request[0x50] = 190 (hoặc 100)
0xE0A2D3AE  movs r2,#2            ; ★ EVENT ID = 2
0xE0A2D3B0  ldr  r1,[r9]          ; r1 = MEM(0x12938)
0xE0A2D3B8  ldr  r0,[r1,#4]       ; r0 = mgr+0x4  = queue
0xE0A2D3BA  bl   0xE0845720       ; post event 2, arg = request r5
   ; nếu lỗi (bit0): free request + desc copy, rồi assert
```

**Kết luận:**

1. `ALGSMGR_StartEncode` **không encode** — nó dựng một request `0x70` byte rồi **post event 2**
   vào queue `mgr+0x4`; task của algsmgr làm việc thật. Vì vậy hàm trả về **rất nhanh** và
   mọi việc nặng (kể cả gọi callback) xảy ra trong task đó.
2. **`desc[0]` là encode type**, hợp lệ `0..22`. `tbb` chia 2 nhóm: **0..12** (nhóm của chúng
   ta, `request[0x50] = 190`) và **≥13** (`request[0x50] = 100`). `type = 0` (lossless CR3 theo
   EOS R) nằm an toàn trong nhóm đầu.
3. Request layout (để debug/verify): `+0x08` desc copy, `+0x0C` cb, `+0x10` ctx, `+0x14` 0,
   `+0x18` n, `+0x20` 0, `+0x50` 190.

**Bảng event đầy đủ trên R8** (đều trên queue `mgr+0x4`):

| Event | Nghĩa | Nguồn |
|---|---|---|
| **2** | StartEncode | `0xE0A2D3AE` |
| **4** | FreeEncBuffer | `0xE0A2D6FA` |
| **7** | FreeAllEncBuffer | `0xE0A2D762` |
| **10** | NotifyEndEncode | `0xE0A2D7B4` |

### 3g. `HPCopy` trên R8 — có, nhưng **không bắt buộc** cho CRX

`"System::HPCopy.c"` @ `0xE02BEEE4`; có **7 hàm** tham chiếu: `0xE02BEB2A`, `0xE02BEBAC`,
`0xE02BEC0E`, `0xE02BEC7E`, `0xE02BECEC`, `0xE02BED68`, `0xE02BEDDE` (các overload
copy đồng bộ/async/khối), tất cả gọi helper chung `0xE02BEAEE`.

Với CRX **không cần** HPCopy nếu dùng `FIO_WriteFileIBus` (đã có trên R8) để ghi chunk thẳng
ra thẻ — đây là đường EOS R cũng chọn. HPCopy chỉ cần nếu muốn copy chunk vào slot DRAM3 của
`mlv_lite` (cách A ở Phase 2).


## 4. R8 đã có sẵn gì (không phải viết lại)

| Thành phần | Trạng thái trên R8 |
|---|---|
| `FIO_WriteFileIBus` (ghi từ địa chỉ IBus ra thẻ, không qua CPU) | **đã bind**: `stubs.S:63 → 0xE08530B8` (EOS R phải tự xử lý) |
| Raw LV source | `RAW_LV_IMGC_STATE 0x16078`, EDMAC ch 8 `0xD2430200`, bật bằng `call("imgc_save_raw", 1)`; kích thước 2064x688 / 2064x1168 / 6192x3496 / 6192x4120 theo mode |
| DRAM3 (IBus-only) cho ring buffer | `exmem_dram3_alloc()` — `mlv_lite` **đã dùng** (`use_dram3_memory` default 1, `slot_ibus()` + `exmem_dram3_read32/write32`) |
| Khung MLV + VIDF + DRAM3 staging | `mlv_lite` đã có; chỉ cần thêm một "compressor task" |
| **Đường ghi DRAM3 (IBus-only) ra thẻ** | **đã có sẵn và đúng dạng cần**: `mlv_lite.c:3435` → `FIO_WriteFileIBus(f, ((u64)dram_ch<<32) \| (u32)ptr, size)`, cùng lớp `slot_ibus()/slot_read32()/slot_write32()` (`:368-394`) cho slot "CPU không đọc được". Comment `:368-374` mô tả đúng mô hình CRX cần: *data vào bằng EDMAC, ra bằng FIO_WriteFileIBus, vài word CPU đụng thì đi qua slot_read32/write32* |
| Container CRX | `tools/crx_pack.py` của mình đã đặt khung; **phải đổi cờ CRX `0x10` → `0x1000`** để khớp `crx2mlv.py` |

---

---

## 4b. Tình trạng `mlv_lite` hiện tại trên R8 (điểm tích hợp)

Đọc `mlv_lite.c` trong phiên này:

- Menu **Data format** có 6 lựa chọn (`mlv_lite.c:4356-4367`):
  `14-bit`, `12-bit`, `10-bit`, `14-bit lossless`, `12-bit lossless`, `11...8-bit lossless`.
- `#define OUTPUT_COMPRESSION (output_format > 2)` (`:193`) ⇒ 3 lựa chọn lossless là **LJ92**,
  dùng `silent/lossless.h` (`:77`, `:2196`) — **không phải CRX**.
- **Trên DIGIC X, đường lossless đó chết**: comment tại `:1583-1585` ghi rõ
  *"lossless compression is not ported to DIGIC X, and its output path needs a CPU address
  (CreateMemorySuite)"*. Và `alloc_dram3()` (`:1589-1600`) **bỏ qua DRAM3 khi
  `OUTPUT_COMPRESSION`**:
  ```c
  if (dram3_mem || !use_dram3_memory || OUTPUT_COMPRESSION) return;
  ```
  ⇒ hiện chỉ 3 format **không nén** là dùng được trên R8, và chúng **không** dùng DRAM3.

**Hệ quả cho kế hoạch:**
1. CRX là **một chế độ nén thứ ba**, không thay LJ92. Nên thêm `output_format` index 6/7
   ("10-bit CRX", "12-bit CRX") hoặc một toggle riêng, và định nghĩa tách bạch:
   `OUTPUT_COMPRESSION` (LJ92) vs `OUTPUT_CRX`.
2. Phải sửa điều kiện của `alloc_dram3()` thành
   `if (dram3_mem || !use_dram3_memory || (OUTPUT_COMPRESSION && !OUTPUT_CRX)) return;`
   — CRX **cần** DRAM3 vì output đi ra bằng IBus (`FIO_WriteFileIBus`), giống hệt lý do
   `alloc_dram3()` tồn tại.
3. `setup_buffers()`/`max_frame_size` phải biết frame CRX **không** có kích thước cố định:
   cấp staging theo `sum(chunk sizes) + hs + CRXV header`, không theo `res_x*res_y*BPP/8`.
4. Assert EDMAC 16-byte (`:775-779`) chỉ áp cho đường **không nén** — đường CRX tự do kích
   thước, nên đừng để nó rơi vào nhánh đó.

## 5. Kế hoạch theo phase

### Phase 0 — Probe (read-only, 1 lượt máy) · ~1 ngày
Đã biết trước (mục 3b), nên Phase 0 chỉ còn phải tìm **offset trong struct manager**:
- `MEM(0x12938)` (manager ptr), và nếu khác 0 thì dump `manager[0x00..0x140]` (để tìm
  offset cờ init + outstanding count).
- `MEM(0x16078)[0x40..0x80]` (pack config + width/bpp/base/addr của Mem1Path).
- Thử decode descriptor: build `desc[22]` zeroed, set `desc[0]=0, desc[2]=w, desc[6]=addr,
  desc[7]=line`, gọi **thử** `StartEncode` với `n=1` và một callback chỉ `give_semaphore`,
  **timeout 8 s**; nếu có handle → `GetMainHeader` + `GetRingList`, đọc `size`, rồi
  `FreeEncBuffer`. Mọi bước log; nếu timeout thì cảnh báo "restart camera".

**Acceptance:** log cho biết (a) manager có sẵn sau boot không, (b) offset cờ init,
(c) encode 1 frame có trả handle trong < 8 s không, (d) `GetMainHeader/GetRingList` trả
`hs`/`n`/tổng size, (e) frame bytes / (w*h) → bits/px.

⚠️ Rủi ro đã biết từ EOS R: nếu resource manager không cấp output memory, task algsmgr
**treo vĩnh viễn** → phải restart máy. Probe phải có timeout và không chạy khi RECORDING.

### Phase 1 — Encode 1 frame + verify trên PC · ~1 ngày
**Deliverable:** probe ghi `ML/CRXRAW.BIN` (frame raw) + `ML/CRXTEST.BIN` (CRXV: 'CRXV' +
ver + n + hs + sizes + CMP1 + chunks).
**Acceptance:** `tools/crx_pack.py` đọc được; so `hs` với CMP1 thật; bits/px nằm trong
2–4 (nếu ~14 bpp ⇒ encoder đang chạy profile 14-bit ⇒ cờ init chưa clear đúng).

### Phase 2 — Compressor task trong `mlv_lite` (Copy path) · ~3–4 ngày
Thêm vào `mlv_lite` một task riêng (không đụng task ghi thẻ hiện có):
1. `alloc_dram3()` → ring staging 16 MB (đã có hạ tầng).
2. Task A (sau frame-end, ưu tiên cao): `ALGSMGR_StartEncode` với `addr = MEM1` **hoặc**
   bản copy trong staging (khuyến nghị **Copy** trước, Direct sau) → trả về ngay.
3. Task B (compressor): chờ semaphore từ callback → `GetMainHeader`+`GetRingList` →
   đóng gói `CRXV` vào buffer staging (RAM CPU) → `FreeEncBuffer` → báo writer.
4. Writer: `FIO_WriteFile` cho header/CRXV (CPU RAM) + **`FIO_WriteFileIBus`** cho chunks.
   Có 2 cách, chọn sau khi đo ở Phase 0/1:
   - **(A) copy vào slot của mình**: HPCopy/EDMAC chunk của algsmgr → slot DRAM3 của
     `mlv_lite`, rồi ghi bằng đường đã có (`mlv_lite.c:3435`). An toàn, nhưng tốn 1 lần copy.
   - **(B) ghi thẳng địa chỉ của encoder**: algsmgr trả `physical + 0x80000000`; phải đổi
     sang dạng `((u64)dram_ch << 32) | addr` mà `FIO_WriteFileIBus` của R8 cần
     ⇒ **cần xác định DRAM channel** của buffer encoder (1 phép đo). Đây là cách EOS R làm
     (truyền thẳng địa chỉ encoder cho FIO), nhanh nhất, không copy.

   Header `CRXV` + `CMP1` luôn phải dựng trong RAM CPU rồi `FIO_WriteFile`, vì
   `FIO_WriteFileIBus` chỉ nhận địa chỉ IBus.
5. `MLVI.vclass = 1 | 0x1000`; mỗi `VIDF` chứa 1 `CRXV` (đúng định dạng
   `crx2mlv.py` của EOS R đọc được: `'CRXV' + ver + n + hs`, sizes ở `+32`, CMP1 ở `+192`).
6. Clear cờ init khi bắt đầu và khi kết thúc clip (trả encoder cho Canon).

**Acceptance:** clip 1080p 10-bit 25p ghi **không rớt frame** 60 s; `crx2mlv.py` convert
được và frame decode bit-identical.

### Phase 3 — Direct source + 4K · ~2–3 ngày
Bỏ bước copy: encode thẳng `MEM1` ngay sau frame-end IRQ (như `crx_rec_start` của EOS R),
chờ ở task compressor. Đo thời gian encode; nếu > 60 % chu kỳ frame thì quay lại Copy.
**Acceptance:** `3840x2160` 10-bit 23.98p clean ≥ 10 s; `6192x3496` (4K full) nếu thẻ đủ nhanh.

### Phase 4 — Ghép Open Gate + HFR · ~2 ngày
- Open Gate 3:2: encode `6192x4120` (hoặc `4000` rows sau khi ogate patch) — dùng chung
  hạ tầng `ogate` đã có.
- HFR: encode theo fps Canon (100/119.88) — EOS R đã làm, nhưng R8 cần đo lại.
**Acceptance:** Open Gate C-RAW 10-bit 23.98p clean; báo cáo bits/px và MB/s.

### Phase 5 — Tooling & docs
`crx2mlv.py` (port từ EOS R, dùng LibRaw CRX) + `crxdec`; cập nhật `tools/crx_pack.py`
sang cờ `0x1000`; viết `docs/eos-r8/raw-video.md`.

---

## 6. Rủi ro & cách giảm

| Rủi ro | Mức | Giảm thiểu |
|---|---|---|
| algsmgr treo vĩnh viễn khi hết output memory | **cao** | timeout 8 s + log từng stage + cảnh báo restart; không chạy khi RECORDING |
| Đoán sai offset cờ init ⇒ 10-bit treo (EOS R đã bị) | **cao** | Phase 0 dump manager; thử 14-bit trước (an toàn), chỉ chuyển 10/12-bit sau khi xác nhận cờ |
| Descriptor R8 0x58 byte bị set sai field | trung bình | zero toàn bộ, chỉ set 4 field đã biết; so `hs` với CMP1 thật |
| Output buffer không đọc/ghi được | trung bình | dùng `FIO_WriteFileIBus` (đã có trên R8) thay vì copy CPU |
| Thẻ không đủ nhanh | trung bình | đo MB/s; 1080p ~23 MB/s (thẻ 45 MB/s đủ), 4K ~90 MB/s cần V60/V90 |
| Nhiệt | trung bình | đọc `PROP_TEMP_BAR`/`PROP_TEMP_STATUS` và dừng trước ngưỡng (đã decode trong phiên này) |
| Đụng LiveView timing | thấp | encode chạy ở task riêng sau frame-end; không chạm sensor timing |

---

## 7. Kiểm chứng

1. **QEMU**: chỉ kiểm được đường dữ liệu thuần ML (CRXV đóng gói, sizes, ghi file, revert).
   ROM Canon trong QEMU không có encoder thật ⇒ **không** kiểm được `StartEncode`.
2. **Máy thật**: mỗi phase có acceptance riêng; log `ML/LOGS/CRXTEST.LOG`.
3. **PC**: `crx2mlv.py` → `mlv_dump` → DNG → LibRaw, so **bit-identical** với frame raw
   (`CRXRAW.BIN`) như EOS R đã làm.

---

## 8. Thứ tự làm ngay

1. **Phase 0 probe** (read-only, an toàn) — đây là bước gỡ chốt: biết manager có sẵn, offset
   cờ init, và encode 1 frame có chạy không.
2. Nếu Phase 0 OK → Phase 1 (verify bitstream) → Phase 2 (compressor task).
3. Nếu Phase 0 timeout → dừng, báo cáo; không đốt thêm lượt máy.

**Không làm:** nhánh `CRawEncInit/EncSet` (đã chứng minh kẹt ở `DengenApi.c:643`), và không
tự dựng object CRaw (đã chứng minh `CRaw.c:256`).


---

## 9. Phụ lục A — Đặc tả probe Phase 0 (để implement là máy móc)

Đặt trong `modules/ogprobe/ogprobe.c` như một mục menu riêng: **"CRX probe (read-only)"**.
Ràng buộc bắt buộc:

- **Không chạy khi `RECORDING`** (return sớm + NotifyBox).
- **Timeout 8 s** cho mỗi lần chờ callback; quá hạn thì log + cảnh báo restart, **không** chờ tiếp.
- Chỉ đọc/ghi **đúng 1 word RAM**: cờ init `MEM(0x12938)+0x1A8+4*id` (và khôi phục giá trị cũ).
- Không ghi file trong `MODULE_INIT` (rule 20 của skill) — chạy theo menu.

### A.1 Các hằng số (đã xác minh, mục 3)

```c
#define R8_ALGSMGR_PTR_GLOBAL   0x00012938u   /* MEM() = manager object */
#define R8_FN_START_ENCODE      0xE0A2D0ECu
#define R8_FN_GET_MAIN_HEADER   0xE0A2D656u
#define R8_FN_GET_RING_LIST     0xE0A2D59Cu
#define R8_FN_FREE_ENC_BUFFER   0xE0A2D6A2u
#define R8_FN_FREE_ALL_ENC_BUF  0xE0A2D730u
/* MEM(0x12938) IS the manager object (StartEncode does `ldr r9,=0x12938; ldr r0,[r9]`),
 * so this is ONE dereference, not two. */
#define R8_MGR_INIT_FLAG(id)    (MEM(R8_ALGSMGR_PTR_GLOBAL) + 0x1A8u + 4u * (id))
#define R8_RAWLV_STATE          0x00016078u   /* +0x54 bpp, +0x58 width, +0x80 base, +0x88 addr, +0xa0 DRAM ch */

typedef uint32_t (*start_encode_fn)(const void *desc, uint32_t n,
                                    void (*cb)(void *, uint32_t *), void *ctx);
typedef uint32_t (*get_main_header_fn)(uint32_t handle, uint32_t *addr, uint32_t *size);
typedef uint32_t (*get_ring_list_fn)(uint32_t handle, uint32_t *n,
                                     uint32_t **addrs, uint32_t **sizes);
typedef uint32_t (*free_enc_buffer_fn)(uint32_t handle, void *cb, void *ctx);
```

### A.2 Trình tự

1. **Gate**: `if (RECORDING) { NotifyBox(3000,"CRX probe: stop recording"); return; }`
2. **Manager**: `uint32_t mgr = MEM(MEM(0x12938));` → log `mgr`. Nếu `mgr == 0`:
   log `"manager NULL"` và **dừng** (không thử StartEncode).
3. **Dump**: `manager[0x00..0x200]` (128 word) + `MEM(0x16078)[0x40..0x80]` vào
   `ML/LOGS/CRXPROBE.LOG` — đây là dữ liệu để tìm offset "outstanding".
4. **RAW LV source**: đọc `state[0x54]` (bpp), `state[0x58]` (width), `state[0x88]` u64
   (IBus address frame hiện tại), `state[0xa0]` (DRAM channel). Nếu không có địa chỉ →
   `call("imgc_save_raw", 1)` để bật stream, chờ 1 frame rồi đọc lại.
5. **Descriptor**: `uint32_t desc[22] = {0};`
   ```c
   desc[0] = 0;                 /* type = lossless CR3 */
   desc[2] = width;             /* w  */
   /* desc[5]/desc[6]/desc[7]: thử mapping của EOS R trước (bpp / addr / line) */
   desc[5] = bpp;
   desc[6] = (uint32_t)ibus_addr;   /* low 32 bit */
   desc[7] = width * bpp / 8;       /* line stride */
   ```
6. **Semaphore + callback**:
   ```c
   static volatile uint32_t probe_handle;
   static struct semaphore *probe_sem;
   static void probe_cb(void *ctx, uint32_t *handles) {
       probe_handle = handles ? handles[0] : 0;
       give_semaphore(probe_sem);
   }
   ```
7. **Clear cờ init** (giữ giá trị cũ để khôi phục):
   ```c
   uint32_t *flag = (uint32_t *)R8_MGR_INIT_FLAG(0);
   uint32_t old_flag = *flag;
   *flag = 0;
   ```
8. **Gọi**: `rc = ((start_encode_fn)R8_FN_START_ENCODE)(desc, 1, probe_cb, 0);`
   log `rc` (bit0 = lỗi).
9. **Chờ** `take_semaphore(probe_sem, timeout)` — dùng timeout tổng ≤ 8 s.
   - Nếu hết hạn: log `"TIMEOUT"`, **khôi phục `*flag = old_flag`**, NotifyBox cảnh báo
     restart camera, dừng.
10. **Đọc kết quả** (trong/sau callback):
    ```c
    uint32_t hdr_addr = 0, hdr_size = 0, n = 0, *addrs = 0, *sizes = 0;
    ((get_main_header_fn)R8_FN_GET_MAIN_HEADER)(probe_handle, &hdr_addr, &hdr_size);
    ((get_ring_list_fn)R8_FN_GET_RING_LIST)(probe_handle, &n, &addrs, &sizes);
    ```
    log `handle`, `hdr_addr`, `hdr_size`, `n`, `addrs[0..n]`, `sizes[0..n]`,
    `sum(sizes)`, và **`bits_per_px = sum(sizes) * 8 / (w*h)`**.
11. **Giải phóng**: `((free_enc_buffer_fn)R8_FN_FREE_ENC_BUFFER)(probe_handle, 0, 0);`
12. **Khôi phục**: `*flag = old_flag;`
13. **Phán đoán tự động** (ghi vào log như kết luận):
    - `bits_per_px` trong `2.0..4.0` ⇒ encoder chạy đúng lossless ✅
    - `bits_per_px` ≈ 14 ⇒ cờ init/descriptor chưa đúng (đang 14-bit thô) ❌
    - `n == 0` hoặc `hdr_size == 0` ⇒ `GetRingList`/`GetMainHeader` sai handle/offset ❌
    - timeout ⇒ treo resource manager ⛔ (restart)

### A.3 Điều probe này **cố tình không làm**

- Không ghi chunk ra thẻ (Phase 1 mới làm) — giảm rủi ro.
- Không patch ROM/patch table.
- Không đụng `ogate` state (log `ogate` đang applied hay không để dữ liệu sạch).

### A.4 Tiêu chí ĐẠT của Phase 0

| # | Điều kiện |
|---|---|
| 1 | `MEM(0x12938) != 0` trong Movie LV |
| 2 | Cờ init đọc được, clear/set/toggle được (log 2 giá trị) |
| 3 | `StartEncode` trả `bit0 == 0` |
| 4 | Callback chạy trong ≤ 8 s, `handles[0] != 0` |
| 5 | `GetMainHeader` + `GetRingList` trả số hợp lý (`hdr_size > 0`, `n >= 1`) |
| 6 | `bits_per_px` ∈ `[2.0, 4.0]` |
| 7 | `FreeEncBuffer` không assert, log không có `ASSERT` của Canon |

Đạt 7/7 ⇒ sang Phase 1. Trượt bất kỳ mục nào ⇒ dừng, gửi log `ML/LOGS/CRXPROBE.LOG`.

---

## 10. Trạng thái triển khai

**Phase 0 probe: ĐÃ IMPLEMENT** — `modules/ogprobe/ogprobe.c`, mục menu
**Debug → "CRX algsmgr probe (Phase 0)"**.

- Biên dịch sạch với `-Werror` (0 warning), module 46 388 B.
- 4 symbol mới (`create_named_semaphore`, `give_semaphore`, `take_semaphore`,
  `take_semaphore_now`) đều có trong `R8_150.sym`.
- `scripts/test_og_modules.sh` **PASS** toàn bộ (bao gồm "no ASSERT/CRASH in the QEMU log"
  và "staged SD pairs a matching autoexec.bin + R8_150.sym").
- Chạy **menu-only** (không có hook `MODULE_INIT`) vì đây là một lần encode thật: chỉ chạy
  khi người dùng chủ động bấm, và bị từ chối nếu `RECORDING`.

**Đã sửa một lỗi trong chính kế hoạch:** macro trong Phụ lục A viết
`MEM(MEM(0x12938))` (dereference 2 lần) — sai. `MEM(0x12938)` **chính là** manager object
(`StartEncode` làm `ldr r9,=0x12938; ldr r0,[r9]`), nên chỉ 1 lần. Code đã implement đúng.

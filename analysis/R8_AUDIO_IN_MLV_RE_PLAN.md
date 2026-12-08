# R8 1.5.0 — Audio trong MLV (#3): RE tầng ASIF DIGIC X + đường tắt H.264 proxy

> Trạng thái: **RE đang mở**. Tài liệu này ghi lại (a) những gì đã xác minh được về tầng audio DIGIC X,
> (b) vì sao `mlv_snd` không port thẳng được, (c) đường thay thế **đã có sẵn trong code và dùng được ngay**.

---

## 1. Vì sao `mlv_snd` không build/link được trên R8

`mlv_snd` cần 10 symbol, chia 2 nhóm:

| Nhóm | Symbol | Tình trạng trên R8 1.5.0 |
|---|---|---|
| API ghi slot MLV | `mlv_rec_get_free_slot`, `mlv_rec_get_slot_info`, `mlv_rec_release_slot`, `mlv_rec_set_rel_timestamp`, `mlv_rec_skip_frames` | Do module `mlv_rec` (bản RAW recorder đầy đủ) cung cấp. `mlv_lite` **không** export các hàm này → không link được (ML không hỗ trợ module gọi module) |
| DMA audio Canon | `StartASIFDMAADC`, `SetNextASIFADCBuffer`, `StopASIFDMAADC`, `SetSamplingRate` | **Không tồn tại** trong ROM R8 dưới dạng API cũ (DIGIC 4/5). DIGIC X dùng tầng `AStrm_*` khác hẳn (§2) |

⇒ Muốn có audio trong MLV phải **viết lại đường audio** cho DIGIC X, không phải "bật cờ".

---

## 2. Tầng audio DIGIC X trong ROM R8 (đã xác minh)

Chuỗi debug của tầng ASIF nằm ở `0xE02C9980..0xE02CA3FC`; các **hàm** tương ứng nằm ngay trước đó
(tìm bằng cách quét lệnh `ADR` trỏ tới từng chuỗi):

| Hàm | Địa chỉ code | Bằng chứng |
|---|---|---|
| `AStrm_RecStart` | **`0xE02C973C`** | ADR tới string `AStrm_RecStart` tại `0xE02C9770` |
| `AStrm_RecStop` | ~`0xE02C98xx` | ADR tại `0xE02C98A6` |
| `AStrm_SetPlayParam` | ~`0xE02C9Exx` | ADR tại `0xE02C9EA2` |
| `AStrm_PlayStart` | ~`0xE02C9Fxx` | ADR tại `0xE02C9F76` |
| `AStrm_PlayStop` | ~`0xE02CA0xx` | ADR tại `0xE02CA03C` |

### 2.1 `AStrm_RecStart` — chữ ký suy ra từ disassembly

```
0xE02C9760: movs r0, #0xC4 ; malloc(196)          <- struct nội bộ, 196 byte
0xE02C9786: ldr  r0,[r5,#12] ; str r0,[r4,#32]    <- param+0x0C -> ctx+0x20
0xE02C9790: ldr  r0,[r5,#8]  ; str r0,[r4,#0]     <- param+0x08 -> ctx+0x00
0xE02C9794: ldr  r0,[r5,#24] ; str r0,[r4,#36]    <- param+0x18 -> ctx+0x24
0xE02C9798: ldr  r0,[r5,#28] ; str r0,[r4,#40]    <- param+0x1C -> ctx+0x28
0xE02C979C: ldr  r0,[r5,#32] ; str r0,[r4,#44]    <- param+0x20 -> ctx+0x2C
0xE02C97A0: ldr  r0,[r5,#36] ; str r0,[r4,#48]    <- param+0x24 -> ctx+0x30
0xE02C97A4: memcpy(r4+0x5C, r5+0x28, 0x68)        <- param+0x28..0x90 -> ctx+0x5C
0xE02C97B8: bl   0xE0845720 (engine start, r2=5, size=196)
```

⇒ `AStrm_RecStart(const struct asif_start_param *)`, tham số **tối thiểu 0x90 byte**:
`+0x08`, `+0x0C`, `+0x18`, `+0x1C`, `+0x20`, `+0x24` là các word cấu hình,
`+0x28..+0x90` là **sub-struct 104 byte** (gần như chắc chắn là buffer list / sample format).

**Còn thiếu để port:** ngữ nghĩa 6 word đầu + layout sub-struct 104 byte + ai điền PCM vào buffer
(callback nào được engine gọi khi buffer xong). Cần disassemble `AStrm_RecStop` + tìm caller của
`AStrm_RecStart` (Canon AudioTask) để thấy buffer được luân chuyển thế nào.

---


---

## 2.2 Vòng 4 — đã tìm được **caller** của `AStrm_RecStart` (đường buffer)

Quét lệnh `BL` 32-bit trong toàn ROM tới `0xE02C973C`: **đúng 1 call-site**, tại **`0xE02CD95E`**,
nằm trong hàm `0xE02CD940`:

```
e02cd948: bl   0xE02C84D4            ; -> r7 = trạng thái/mode stream (6 hoặc 7 = ???)
e02cd95a: add.w r0, r4, #0x5C        ; param = ctx + 0x5C
e02cd95e: bl   0xE02C973C            ; AStrm_RecStart(param)
e02cd964: cbz  r0, ...               ; nếu lỗi -> log + 0xE02CCA20(err handling)
e02cd984: movs r1,#0
e02cd986: add.w r0, r4, #0x84
e02cd98a: bl   0xE02C9384            ; -> r6 = id (so khe buffer/stream, 0..n; ==2 là case đặc biệt)
e02cd9b4: add.w r0, r6, r6, lsl #2   ; r0 = r6
e02cd9b8: add.w r0, r0, r6, lsl #3   ; r0 = r6*13   (stride 13 words = 52 byte / khe)
e02cd9c0: add.w r0, r4, r0, lsl #2   ; r0 = ctx + r6*52
e02cd9c4: ldr  r2, [r4, #0x5C]       ; r2 = param[0]
e02cd9c6: ldr.w r3, [r0, #0x98]      ; r3 = buffer ptr của khe r6 (ctx + r6*52 + 0x98)
e02cd9cc: bl   0xE02E0202            ; start stream(1, r1, r2, r3, ...) -> DMA/channel
```

**Suy ra cấu trúc dữ liệu (độ tin cậy: cao cho layout, trung bình cho ngữ nghĩa):**

| Thành phần | Ý nghĩa suy luận |
|---|---|
| `ctx` (r4) | context của audio record task; `ctx+0x5C` = **ASIF_START_PARAM 0x90 byte** |
| `param+0x00` | được copy vào `ctx+0x5C`? và đọc lại làm `r2` khi start stream → **có thể là sample rate / format word** |
| `ctx+0x84` | bảng/id các khe buffer, `0xE02C9384(ctx+0x84, 0)` trả về **index khe** |
| `ctx + r6*52 + 0x98` | **con trỏ buffer PCM** của khe `r6` |
| `0xE02E0202` | hàm start DMA/stream nhận `(1, r1, r2=param[0], r3=buffer, ...)` |
| `0xE02C84D4` | đọc trạng thái stream (trả 6/7 trong nhánh đặc biệt) |

⇒ Buffer PCM **xoay vòng qua các khe 52 byte**, mỗi khe có con trỏ buffer ở `+0x98`.
Để port cần: (a) đọc hàm `0xE02C9384` để biết cách lấy khe trống, (b) đọc `0xE02E0202` để biết
callback hoàn buffer, (c) đọc `0xE02C84D4` cho state machine. Đó là 3 hàm tiếp theo cần RE.

---

---

## 2.3 Vòng 6 — giải mã 2 hàm còn lại: **layout khe buffer + kích thước DMA**

### `0xE02C9384` = `get_slot(slots_base, state)` — tìm khe theo trạng thái
```asm
e02c9384: mov r2, r0                 ; r2 = slots_base
e02c9386: movs r0, #0                ; i = 0
e02c9388: add.w r3, r0, r0, lsl #2   ; r3 = i*5
e02c938c: add.w r3, r3, r0, lsl #3   ; r3 = i*5 + i*8 = i*13   (stride 13 words = 52 byte)
e02c9390: add.w r3, r2, r3, lsl #2   ; slot = slots_base + i*52
e02c9394: ldr  r3, [r3, #24]         ; slot->state (+0x18)
e02c9396: cmp  r3, r1                ; == wanted state?
e02c939a: adds r0, r0, #1
e02c939c: cmp  r0, #2                ; lặp i = 0..1
```
⇒ **đúng 2 khe PCM**, stride **52 byte**, trường **state ở `slot+0x18`**.

### Caller (`0xE02CD940`) dùng khe như thế nào
```
get_slot(ctx + 0x84, 0)                       -> r6 (khe)
buf = *(ctx + r6*52 + 0x98)                   -> chính là slot+0x14 (0x84+0x14 = 0x98)
start_stream(1, ?, param[0], buf) @0xE02E0202
```
⇒ mỗi khe: **`slot+0x14` = con trỏ buffer PCM**, **`slot+0x18` = state**.

### `0xE02E0202` = `start_stream(mode, arg1, fmt, buf, ...)` — kích thước DMA
```asm
e02e0202: push {..., lr}                     ; 6 tham số (4 thanh ghi + 2 trên stack)
e02e0220: ldr r4, [pc]      -> busy flag global
e02e0244: bl  0xE03102E6                     ; kiểm tra engine rảnh?
e02e0256: cmp r8, #1                         ; mode == 1 ?
e02e025c: mov.w r7, #0x6000                  ; 24576 byte
e02e0260: ldr r1, [pc, #844]                 ; nguồn (mẫu im lặng?)
e02e0266: blx 0xE086BE38                     ; memset(buf, src, 0x6000)
```
⇒ **buffer DMA PCM = 24576 byte (0x6000)**. Ở 48 kHz/16-bit/mono: `24576 / 2 = 12288 mẫu`
= **256 ms** mỗi buffer; với 2 khe ⇒ ~512 ms đệm.

### Tổng hợp đủ để viết `mlv_audio.c` cho DIGIC X
| Thông số | Giá trị | Trạng thái |
|---|---|---|
| Số khe buffer | 2 | ✅ verified |
| Stride khe | 52 byte | ✅ verified |
| `slot+0x14` | con trỏ PCM | ✅ verified |
| `slot+0x18` | state | ✅ verified |
| Kích thước buffer | 24576 byte | ✅ verified |
| `AStrm_RecStart(param)` | `param` = `ctx+0x5C`, ≥ 0x90 byte | ✅ verified (layout còn 6 word + sub-struct 104 B chưa rõ nghĩa) |
| Callback hoàn buffer | chưa xác định | ❌ cần RE engine `0xE0845720` |

Bước còn lại duy nhất: xác định **ai gọi lại khi buffer đầy** (engine `0xE0845720` → task nào → CBR nào).
Sau đó viết được vòng lặp: chờ buffer đầy → đóng gói PCM thành block `AUDF` → đẩy vào `mlv_block_queue`.

---


---

## 2.4 Vòng 7 — `0xE0845720` là **AStream job dispatcher**, không phải nơi có callback

```asm
e0845720: push {r4..r9, sl, lr}
e0845726: ldr r1,[pc]        -> con trỏ tới magic handle
e0845736: cmp *r0, *r1       ; kiểm tra magic; sai -> trả 7
e0845740: bl  0xE01FE40C      ; cấp phát job struct
e084574a: str.w r9,[r4,#12]   ; job+0x0C = kích thước (0xC4 từ AStrm_RecStart)
e084574e: str.w r8,[r4,#0]    ; job+0x00 = arg1
e0845752: strd r7,r6,[r4,#4]  ; job+4 = r2 (5), job+8 = r3 (= ctx, tức ASIF ctx)
e0845756: ldr r0,[r5,#16]     ; handle engine
e0845758: bl  0xE083F5AE       ; đẩy job vào AStream manager
```

Kết luận: đây chỉ là **hàm đẩy job** vào AStream manager task. Việc "buffer đầy" do **chính Canon audio
task** xử lý qua CBR nội bộ của nó — không có callback nào lộ ra ở tầng API này.

### ⇒ Thiết kế khả thi cho ML (không cần hook)

Canon đã cấp **2 khe PCM** (stride 52 B, `slot+0x14` = buffer, `slot+0x18` = state, mỗi buffer 24576 B
≈ 256 ms @48 kHz/16-bit/mono). Vì vậy ML có thể **poll** thay vì hook:

1. Định kỳ (20–50 ms, thừa vì buffer 256 ms) đọc `state` của 2 khe.
2. Khi một khe chuyển sang trạng thái "đầy", copy 24576 B PCM (hoặc phần hợp lệ) ra buffer riêng.
3. Đóng gói thành block `AUDF` (48 kHz/16-bit), đẩy vào `mlv_block_queue` của `mlv_lite`.
4. Bật `audioClass`/`audioFrameCount` trong `mlv_fill_mlvi()` (hiện đang bị set 0).

**Điều kiện tiên quyết:** Canon phải đang **chạy audio recording** (tức là đang REC H.264). Vì vậy đường này
chỉ có nghĩa khi dùng kèm **H.264 proxy** — và khi đó tiếng đã có sẵn trong file `.MP4` (§3).
⇒ **Giá trị tăng thêm của việc nhét PCM vào MLV là thấp** so với rủi ro đọc buffer DMA của Canon.

### Rủi ro nếu vẫn làm
- Đọc buffer DMA khi Canon đang ghi đè ⇒ PCM rác/lệch, dễ gây drop hoặc treo audio task.
- Cần biết chính xác giá trị `state` (chưa có) và thời điểm buffer "đã xong" (do DMA, cần cache invalidate).
- Sai một bước trong vùng ASIF có thể làm **mất tiếng vĩnh viễn** cho tới khi khởi động lại.

---
## 3. Đường thay thế dùng được NGAY: **H.264 proxy (RAW + tiếng)**
`mlv_lite` đã có sẵn tính năng **`H.264 proxy`** (`raw.h264.proxy`, menu advanced) và đã hook CBR
`snd_rec_enabled` (`h264_proxy_snd_rec_cbr`, dòng 4883) — nghĩa là:

- ML ghi **H.264 (có audio của Canon) đồng thời với MLV RAW** trong cùng một take.
- Điều kiện hoạt động ([mlv_lite.c:1402](../ml_build_r8_150/modules/raw_video/mlv_lite/mlv_lite.c#L1402)):
  `raw_info.width <= 2080` và không ở `lv_dispsize == 5`.
  → **Chế độ đang ghi của R8 là `2064×688` (rộng 2064) ⇒ hợp lệ**.
- Hệ quả thực tế: có **file `.MP4` kèm tiếng** để đồng bộ với `.MLV` trong hậu kỳ (dual-system sound).

**Cách dùng trên R8:** `Movie → RAW video` (mở submenu advanced) → `H.264 proxy = ON` → REC.
Băng thông: `1920×540` 14-bit ≈ 13 MB/s + H.264 1080p ≈ 4 MB/s ⇒ vừa thẻ 43 MB/s.
Ở chế độ FHD/6K (Standby low-res OFF) proxy sẽ **vượt băng thông thẻ** → chỉ dùng khi quay low-res,
hoặc chấp nhận drop.

**Giới hạn:** tiếng nằm trong `.MP4`, **không** nằm trong `.MLV`; `aframes` trong header MLV vẫn = 0.
Muốn `aframes > 0` (audio thật trong MLV) thì phải làm §2.

---

## 4. Việc cần làm để có audio *trong* MLV

1. Disassemble `AStrm_RecStop` (`~0xE02C98xx`) và caller của `AStrm_RecStart` → xác định
   struct buffer list + callback hoàn buffer.
2. Viết `mlv_audio.c` mới cho DIGIC X: cấp N buffer PCM, đăng ký với `AStrm_RecStart`,
   khi callback trả buffer thì đóng gói thành block `WAVI`/`AUDF` và đẩy vào `mlv_block_queue`
   của `mlv_lite` (đã có sẵn hàng đợi block và writer).
3. Cập nhật `mlv_fill_mlvi()` cho `audioClass`/`audioFrameCount` (hiện bị set 0 ở dòng 3292-3294).
4. Test: quay 5 s, kiểm tra `aframes > 0` và giải mã PCM khớp 48 kHz.

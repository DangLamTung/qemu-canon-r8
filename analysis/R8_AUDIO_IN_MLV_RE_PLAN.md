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

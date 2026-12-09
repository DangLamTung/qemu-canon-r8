# R8 1.5.0 — CRX / CRaw (lossless & cRAW) — decode & kế hoạch dùng cho MLV

> Mục tiêu: dùng **encoder CRX sẵn có của Canon** để nén từng frame MLV → quay RAW vượt giới hạn thẻ.
> Mọi địa chỉ dưới đây đọc trực tiếp từ `qemu_model/flash/gang100.bin` (R8 1.5.0).

---

## 1. Phân biệt tên gọi (quan trọng)

| Tên | Vai trò | Bằng chứng ROM |
|---|---|---|
| **CRX** | **Codec nén** bên trong file `.CR3` (dùng cho *cả* RAW lossless *và* C-RAW lossy) | `crxReadOpenTimedMeta`, `crxParseTHMBox`, `CRXLib_Parse`, `FCS_GetCR3CreatorVersion` (`0xE0545458…0xE05E5414`) |
| **CRaw** | Module codec RAW của Canon: `CRaw/AHD/CRaw.c`, **`CRawEnc.c`**, `CRawDec.c`, `CRawCRX.c` | `0xE088D6A0`, `0xE088D818`, `0xE088DC50`, **`0xE088F508`** |
| **Direct** | Chế độ encoder tự đọc/ghi buffer do caller cấp (không copy thêm) | `CRawDirectCreateMainHeader` `0xE08819E0`, `CRawDirectCreateSubHeader` `0xE0884810`, `CRawDirectDecInit/SetParam` `0xE0885280…` |

⇒ Không có "API video CRX". Có **encoder CRX/CRaw** (Direct mode) mà phần mềm Canon dùng cho ảnh tĩnh;
việc của mình là gọi nó **theo từng frame video**.

---

## 2. Chuỗi gọi thật của CRX Direct (đã decode)

### 2.1 Bảng record theo `id` (id = loại ảnh/định dạng)
```
CRX global  = *(0x0002BEC4)
table       = *(global + 0x28)
record(id)  = table + (61 * id) * 8        ; stride 488 byte
mode        = *(u8 *)(record + 0x1BF)      ; ★ 1 = codec A, 2 = codec B
```
`0xE088D6D4` (main header) và `0xE088D73A` (sub header) đều dùng đúng công thức này để chọn codec.

### 2.2 Tạo **main header**
```asm
; CRawDirectCreateMainHeader (code ~0xE0881560, log tại 0xE08815F6)
e0881598: bl   0xE088D6D4        ; ★ id, a1..a4  -> main header
e088159e: str.w r0,[r4,#0x2C4]   ; size (<= 128) lưu vào ctx+0x2C4
e0881616: ldr.w r1,[r4,#0x2C0]   ; giá trị cặp (ctx+0x2C0, ctx+0x2C4)
e088161c: str.w r1,[r8]          ;   -> *out   (caller nhận 2 word)
e0881624: str.w r1,[r8,#4]
```
```asm
; 0xE088D6D4(id, a1, a2, a3, a4)
mode = *(u8*)(record(id) + 0x1BF)
if (mode == 1) bl 0xE08D1B9E(id, a1, a2, a3, a4)   ; codec A
if (mode == 2) bl 0xE08D2788(id, a1, a2, a3, a4)   ; codec B
```

### 2.3 Tạo **sub header** (Canon tự malloc 1536 byte)
```asm
; CRawDirectCreateSubHeader @0xE08843FA
r7 = 0x600 (1536)
r0 = 0xE086B954(1536)        ; ★ malloc 1536 byte
strd r0, r7, [r4]            ; *out = {ptr, 1536}
r1 = r4 ; uxtb r0, id
bl 0xE088D73A                ; ★ fill sub header
; nếu trả về 0 -> log "CRawDirectCreateSubHeader Size=0" và free
```
`0xE088D73A` dispatch giống main header: mode 1 → `0xE08D1EA0`, mode 2 → `0xE08D2BCE`.

### 2.4 Chuẩn bị **tham số** trước khi encode
```asm
; 0xE088D794(buf, arg1, arg2)
r2*10000/64 -> ... (scaling 1/64 đơn vị)   ; kích thước / bitrate?
buf[0..1] = {x, 0}
buf[2..3] = {x, flag}   flag = (arg1 == 0 || arg1 == 1) ? 0 : 1
buf[4]    = 1001
tbb [pc, arg1]  (arg1 = 0..5)              ; ★ bảng tham số theo "gear"/chất lượng
```

---

## 3. Việc còn thiếu để nén được 1 frame video

| # | Cần xác định | Cách làm |
|---|---|---|
| 1 | **Hàm encode 1 frame** (nhận src buffer + dst buffer + size) | decode tiếp họ `0xE08D1B9E` / `0xE08D2788` (codec A/B) và tìm entry nhận con trỏ ảnh |
| 2 | **Giá trị `id`** ứng với "raw video 10-bit" | đọc `record(id)+0x1BF` cho từng `id = 0..15` trên QEMU/máy → chọn id có mode ≠ 0 |
| 3 | Định dạng **input** mà codec A/B chấp nhận (Bayer 10/12/14-bit pack?) | từ `0xE08D1*` sẽ thấy các phép đọc bit-depth |
| 4 | **Callback khi nén xong** (để MLV ghi ra thẻ) | tìm CBR trong nhóm `0xE08D1xxx` (giống `imagerMem1PathWrDmacCompleteCBR`) |
| 5 | Bộ giải mã PC | dùng lại `crx2mlv.py` + **LibRaw** của dự án EOS R (định dạng CR3 chung) |

---

## 4. Vì sao đáng làm (số liệu)

Nén CRX 10-bit đo trên dự án EOS R: **1.9–3.9 bit/px** (25–38% RAW thô). Với **thẻ 45 MB/s** hiện tại:

| Độ phân giải | MiB/frame @1.9 b/px | fps trên thẻ 45 MB/s |
|---|---|---|
| 2064×688 (Standby Low-res) | 0.32 | ~113 |
| 2064×1168 (FHD readout) | 0.55 | ~67 |
| 2256×1268 (FHD full frame) | 0.65 | ~56 |
| 2688×1512 (2.7K) | 0.92 | ~40 |
| 3840×2160 (4K) | 1.88 | ~19 |
| 3840×2560 (Open Gate 3:2) | 2.23 | ~16 |
| 6192×3496 (OG full frame) | 4.90 | ~7 |

⇒ So với RAW 14-bit không nén (4K chỉ **2.5 fps**), CRX lossless cho **4K ~19 fps** và **1080p full-frame ~56 fps** — gấp ~7–8 lần.

---

## 5. Kế hoạch thực thi (đề xuất)

1. **Bước A (không cần máy ảnh):** decode nốt 5 mục ở §3, đặc biệt entry encode 1 frame.
2. **Bước B (test trong QEMU R8):** gọi chuỗi `0xE088D794` (tham số) → `CRawDirectCreateMainHeader` → `CRawDirectCreateSubHeader` → encode **1 frame giả** trong RAM, xuất file ra thẻ ảo; kiểm tra header hợp lệ. QEMU đã chạy được R8 nên có thể test trước khi ra máy thật.
3. **Bước C (máy thật):** encode 1 frame thật từ `raw_info.buffer`, so kích thước với dự đoán, giải mã trên PC bằng LibRaw.
4. **Bước D:** ghép vào `mlv_lite` — nén mỗi frame trước khi ghi; thêm menu `Compression: OFF/Lossless` như EOS R.

**Rủi ro chính:** codec A/B có thể yêu cầu buffer theo định dạng nội bộ (không phải Bayer thô) → khi đó phải chèn bước chuyển đổi, làm giảm lợi ích. Bước B sẽ trả lời sớm.

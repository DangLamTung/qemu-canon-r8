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

---

## 6. ✅ ĐÃ TÌM RA HÀM ENCODE (Track 2 bước A hoàn thành)

### 6.1 API thật của module `CRaw/AHD/CRawEnc.c`
| Chuỗi log (tự in) | Địa chỉ | Ý nghĩa |
|---|---|---|
| `AlgsRcInit` | `0xE088F538` | init resource |
| `EncIni:Id%dF%d/%dT%d/%d` | `0xE088F9B4` | init encoder (Id, F, T) |
| `Bit%dDwt%dCo%dCt%d` | `0xE088F9D0` | **Bit = bit depth**, Dwt = số mức wavelet, Co, Ct |
| **`EncSet:Id%dT%dDup%dAddr0x%09llx`** | **`0xE088F9E8`** | **★ đặt frame + địa chỉ buffer** |
| `Sta AlgsEncSetStatic` | `0xE088FA28` | nạp tham số tĩnh |
| `Sta AlgsEncSetDynamic` | `0xE0890084` | nạp tham số động |
| `Sta AlgsEncStart` | `0xE08900A4` | **chạy encode** |
| `Sta AlgsEncGetIrqReg` / `EncRes Irq0x%08x` | `0xE08900B8` / `0xE08900D0` | chờ/đọc kết quả |
| `Sta AlgsEncGetErrReg` | `0xE08900E4` | đọc lỗi |
| `EncAbort` / `Sta AlgsEncTerminate` | `0xE0890534` / `0xE0890548` | huỷ / kết thúc |
| `QueEncIni Id%d` / `QueEncReq Id%d` / `QueEncRdyCb` | `0xE0890588…0xE08905A8` | đường queue + callback xong |

### 6.2 HÀM ENCODE 1 FRAME: `EncSet` @ **`0xE088F66C`**
```asm
e088f66c: stmdb sp!, {r4-r11, lr}
e088f670: r9 = r0                       ; ★ arg0 = Id
e088f676: r4 = r1                       ; ★ arg1 = con trỏ struct tham số
e088f67e: r0 = 61*Id ; r7 = *(*(0x0002BEC4)) ; table = *(r7+0x28)
e088f68e: r6 = table + 61*Id*8          ; record(codec) ; r5 = r6 + 0x130 (sub-block)
e088f6a0: if (Id > *(u8*)(global+26)) error
e088f6b6: if (!arg1) error              ; "...NULL"
e088f6c8: ldrd r0, r1, [r4, #24]        ; ★ 64-bit tại params+0x18 = ADDR
e088f6d2: log "EncSet:Id%dT%dDup%dAddr0x%09llx"
e088f6da: T = *(u8*)(params+0x00) ; Dup = *(u32*)(params+0x20)
e088f6ee: M/X/Y = *(u16*)(params+0x02), *(u16*)(params+0x0A), *(u16*)(params+0x0C)
e088f758: param block nội bộ:  [sp+0x28] = (global->0 != 0) ? 6 : 2
e088f772:                      [sp+0x30] = ★ (u64)params+0x18  (ADDR)
e088f778:                      [sp+0x40..0x43] = *(u8*)(sub+0x14), *(u8*)(sub+0x60), *(u8*)(sub+0x10)
e088f784:                      [sp+0x3C] = *(u16*)(params+0x0A), [sp+0x3E] = *(u16*)(params+0x0C)
e088f77a: bl 0xE089B3D0   ; -> AlgsEncSetStatic
```

### 6.3 Struct tham số của `EncSet` (layout đã decode)
| Offset | Field | Lấy từ đâu (trong Canon) |
|---|---|---|
| `+0x00` | `T` (u8) | `*(u8*)(job+0x20)` |
| `+0x02` | u16 (M0) | job |
| `+0x04`,`+0x06`,`+0x08` | u16 | job |
| `+0x0A` | **X** (u16) | job |
| `+0x0C` | **Y** (u16) | job |
| `+0x0E`,`+0x10` | u16 | job |
| **`+0x18`** | **ADDR (u64) = buffer frame** | **`*(job+8)` → array → `record[idx] + 0x18`** (stride 88 byte) |
| `+0x20` | `Dup` (u32) | 0 |

### 6.4 Hàm bao ngoài: `0xE0882B4E(job)`
```asm
e0882b4e: push {r4,lr} ; r4 = r2 (job)
e0882b56: bl 0xE088223E      ; dựng param block 40 byte trên stack từ job
e0882b5a: r0 = *(u8*)(job+0x1C)   ; ★ Id
e0882b5c: r1 = sp                 ; param block
e0882b5e: bl 0xE088F66C           ; ★ EncSet(Id, params)
```
Và `0xE088223E(job, ?, ?, parambuf)` chính là chỗ nạp **ADDR**:
```asm
e0882290: r0 = *(job+8)                 ; mảng record (stride 88 byte)
e0882298: r1 = 24 + (11*idx)*8          ; offset tới field
e088229e: ldrd r1, r0, [r0 + r1]        ; ★ địa chỉ 64-bit của frame
e08822a2: strd r1, r0, [parambuf, #24]  ; -> params+0x18
```

### 6.5 Kết luận Track 2 bước A
**Đã tìm ra đúng hàm cần gọi:**
- `0xE088223E` → dựng param (T, X, Y, **ADDR**, Dup)
- **`0xE088F66C` = `CRawEnc::EncSet(Id, params)`** → nạp frame vào codec
- `EncIni` (`0xE088F580`) với `Bit` = bit depth, `Dwt` = wavelet levels
- `AlgsEncStart` (`0xE08900A4`) → chạy, `AlgsEncGetIrqReg` (`0xE08900B8`) → chờ xong

⇒ ML chỉ cần: dựng struct param (điền ADDR = frame buffer của ML) → `EncSet` → `AlgsEncStart` → chờ IRQ → ghi bitstream ra thẻ.

### 6.6 Việc còn lại (bước B/C)
1. Xác định **Id** đúng cho "raw video 10-bit": đọc `*(u8*)(global+26)` (số Id) và `record(id)+0x1BF` (mode 1/2) trên QEMU.
2. Xác định **kích thước buffer đích** mà `AlgsEncStart` cần + cách đọc bitstream ra (thanh ghi IRQ trả `EncRes Irq0x%08x`).
3. Test trong QEMU: dựng 1 frame giả, gọi chuỗi trên, xuất file → so với `crx2mlv.py`.

---

## 7. ✅ `CRawEnc::EncIni` — hàm init đầy đủ (0xE088F4BC) và **bảng tham số chuẩn**

### 7.1 Code
```asm
e088f4bc: stmdb sp!, {r0-r8, lr}
e088f4c0: r6 = r0                     ; ★ arg0 = Id
e088f4c2: r0 = *(0xE088F534) = 0x0002BEC4 ; CRX global
e088f4c4: r4 = r1                     ; ★ arg1 = params
e088f4d2: r5 = table + 61*Id*8        ; record(Id)
e088f4d8: str.w r1(=0), [r5,#0x198]   ; reset trạng thái
e088f4e0: assert(Id < *(u8*)(global+26))          ; dòng 617
e088f4f0: assert(params != NULL)                  ; dòng 618
e088f4fe: assert(*(u32*)(params+0x18) >= 4)       ; dòng 619
e088f554: assert(*(u8 *)(params+0x10) >= 8)       ; dòng 620  ★ BIT DEPTH >= 8
e088f56a: assert(*(u32*)(params+0x08) >= 44)      ; dòng 621  ★ WIDTH  >= 44
e088f580: assert(*(u32*)(params+0x0C) >= 44)      ; dòng 622  ★ HEIGHT >= 44
e088f596: if (params[0x34]==19 && params[0x2C]==3 && params[0x10]==14
              && params[0x38]==16 && params[0x50]==1)  ; dòng 626 - nhánh 14-bit
e088f5c4: log "EncIni:Id%dF%d/%dT%d/%d"           ; F = params+0x14, T = params+0x18
e088f5e6: log "Bit%dDwt%dCo%dCt%d"                ; Bit = *(u8*)(params+0x10)
e088f5f6: bl 0xE088F100 / 0xE088F1E6              ; sub-init
e088f604: bl 0xE088F3B0                           ; init thật
e088f608: mode = *(u8*)(record+0x1BF)             ; 1 hoặc 2 -> nhánh size khác nhau
```

### 7.2 Bảng tham số `EncIni` (đã decode + assert của Canon)
| Offset | Field | Ràng buộc Canon |
|---|---|---|
| `+0x08` | **width** | `>= 44` |
| `+0x0C` | **height** | `>= 44` |
| **`+0x10`** | **bit depth (u8)** | `>= 8`; nhánh đặc biệt cần **== 14** |
| `+0x14` | F (u32) | |
| `+0x18` | T (u32) | `>= 4` khi còn là EncIni param |
| `+0x2C` | 3 (nhánh 14-bit) | |
| `+0x34` | 19 (nhánh 14-bit) | |
| `+0x38` | 16 (nhánh 14-bit) | |
| `+0x50` | 1 (nhánh 14-bit) | |

Và **`EncSet`** dùng struct riêng: `+0x18` = **ADDR 64-bit của frame**, `+0x00` = T, `+0x0A/+0x0C` = X/Y,
`+0x20` = Dup.

### 7.3 Chuỗi hoàn chỉnh để nén 1 frame (từ decode)
```c
CRawEnc_EncIni(Id, params);        // 0xE088F4BC  -> validate + init (bit depth ở +0x10)
CRawEnc_EncSet(Id, set_params);    // 0xE088F66C  -> set_params+0x18 = địa chỉ frame
AlgsEncStart();                    // 0xE08900A4  -> chạy
AlgsEncGetIrqReg();                // 0xE08900B8  -> chờ, trả "EncRes Irq"
// đọc bitstream ở buffer đích; EncAbort (0xE0890534) / AlgsEncTerminate (0xE0890548)
```

### 7.4 Probe đã có (đọc-only, an toàn)
`Debug → CRX probe` (và tự chạy khi có `ML/SETTINGS/CRX.RUN` lúc LV bật):
- đọc `CRX global *(0x2BEC4)` → `table = *(global+0x28)`, `max_id = *(u8*)(global+26)`
- quét `id = 0..max_id-1`, in `mode = record+0x1BF` (1/2 = dùng được), `+0x04`, `+0x148`, `+0x160`,
  và block `+0x130..0x14C`

### 7.5 Giới hạn của việc test trong QEMU
QEMU R8 boot sạch (**ASSERT=0, CRASH=0**) nhưng **không thực thi module ML từ thẻ** (log QEMU
không có dòng nào của `ogprobe`, và không có `ML/LOGS/OGPROBE.LOG`), nên probe chỉ chạy được trên
**máy thật**. Vì vậy bước C (encode 1 frame thật) cần thẻ + máy.

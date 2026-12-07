> ⚠️ **TÀI LIỆU LỊCH SỬ — KHÔNG DÙNG LÀM HƯỚNG DẪN.**
> Trạng thái và quy trình hiện hành nằm ở:
> - **`analysis/OGATE_STATUS_NOW.md`** — bức tranh toàn cảnh (6 nhóm patch, bằng chứng)
> - **`analysis/OGATE_M8_HARDWARE_TEST.md`** — kịch bản test trên máy R8
>
> File này giữ lại để tra cứu lịch sử/quá trình RE; nội dung bên dưới **có thể đã lỗi thời**
> (ví dụ chỉ nói 4 patch, hoặc mô tả quy trình "B1..B6" đã bỏ).

# Open Gate 4K trên Canon EOS R8 `1.5.0` — trạng thái & kế hoạch

Tài liệu chốt cho mục tiêu **Open Gate** (quay movie ở chiều cao đầy đủ của cảm biến
thay vì 2160). Mọi mục ghi rõ **ĐÃ CHỨNG MINH** hay **SUY LUẬN**, kèm nguồn.

Cập nhật tới round 105. Chi tiết từng bước: `analysis/R8_MENU_CLEANUP_PLAN.md` §49–§56.

---

## 1. Nền tảng đã có (chạy thật trên R8)

| Thành phần | Trạng thái |
|---|---|
| Dynamic Multi-Page MMU (`mmu_reserve_pages_for_patches`) | ✅ chạy thật, scale tới 20 trang, từ chối sạch khi quá tải |
| Sửa nhiều trang ROM không crash | ✅ đã dùng cho pipeline ảnh 6000×2208…2560 |
| **Symbol table 4322 hàm Canon** | ✅ `analysis/qemu_symbols.txt`, tool `tools/canon_sym.py` |
| **Bảng 102 LVCAP mode** | ✅ `analysis/qemu_imager_modes.txt` |
| **Map mode id → tên LVCAP (12 cặp)** | ✅ `analysis/qemu_lvcap_ids.txt` |
| `ogprobe` thu đủ dữ liệu trong 1 lần chạy | ✅ 6 nhóm (xem §4) |

---

## 2. ĐÃ CHỨNG MINH (có bằng chứng trong repo)

1. **R8 dùng họ tên `LVCAP_*`** giống R6 `LvCapMode` — 75 chuỗi trong ROM.
2. **Có 102 mode**, mỗi mode là `stub ImagerModeChangeTo<X>` → `b.w` → `impl`
   trong `Imager::Imager.c` (`0xE02F90FA..0xE02FBC12`), xếp liền nhau giảm dần
   ⇒ index = thứ tự mode.
3. **Hàm full-height của Canon** = `ImagerModeChangeToMovFULL_BASE_FPS`
   - stub `0xE036772C` → impl `0xE02FA54E`
   - log ra `"IMAGER_ModeChangeToMovFULL_BASE_FPS"` / `"MovFULL_BASE_FPS"` /
     `"Imager::Imager.c"` (xác nhận bằng chuỗi, không suy đoán)
4. **Trạng thái mode nằm ở RAM**
   - `*(0x00107550)` = mode LVCAP hiện tại, `*(0x00107554)` = sub
     (chỉ có 6 literal trỏ tới, **tất cả là `ldr`** trong các hàm in tên mode)
   - `*(0x00004FE4)` = Imager object
   - `*(0x00008868)` = mode object, `+0x28` là giá trị so sánh "equipped"
5. **Worker kiểm "mode có được trang bị"** = `0xE035FD7E`:
   so `*(0x107550) == 55 (0x37)` và `*(0x107554) == *(0x8868)+0x28`;
   trả `31 (0x1F)` nếu khớp, `17 (0x11)` nếu không.
6. **Họ FULL = mode 53 / 55 / 56**
   - `mode 53 = LVCAP_MOV_FULL_LO_FPS` (ghép trực tiếp từ chuỗi "Not Equipped")
   - `mode 55` dùng bởi `MOV_FULL_BASE_FPS` (từ worker)
   - `mode 56` = `MOV_FULL_HI_FPS` theo thứ tự bảng 102 mode
7. **Canon có API property sẵn** (không cần patch):
   - `int lv_set_multi_aspect(int*)` @ `0xE07231EC` → ghi
     `PROP_IMAGE_ASPECT_RATIO = 0x80040054` (nhận 0..15)
   - `property_write(prop, buf, size)` @ `0xE085AFDE`
   - `prop_get_value` @ `0xE085B5FA` (đã verify: `0x04010001` trả đúng 83036 B)
   - `lv_changemoviemode` @ `0xE04C22AA` dùng property `0x80050037`, `0x8003007C`, `0x80070007`
8. **Bảng size movie** @ `0xE1F80BAC`, 41 entry × 20 B (4096×2160 … 720×480).

---

## 3. SUY LUẬN (chưa chứng minh — KHÔNG dùng để ghi)

- ~~Đặt `*(0x107550) = 55` (hoặc gọi `0xE02FA54E`) sẽ đưa camera vào chế độ full-height.~~
  **ĐÃ KIỂM LẠI VÀ LOẠI (round 108):** các hàm `IMAGER_ModeChangeTo<X>` **chỉ là truy vấn**,
  không phải setter. Bằng chứng:
  - độ dài mỗi hàm chỉ **0x3A (58) byte** (`0xE02FA54E` → `0xE02FA588`), vừa đủ
    phần "check mode + log + return";
  - mọi nhánh đều dẫn tới `pop {r4, pc}`:
    `0xE02F925C`, `0xE035F600`, `0xE035EF2E` đều là epilogue;
  - worker `0xE035FD7E` chỉ so `*(0x107550)==55` rồi trả `31` hoặc `17` qua `b 0xE035F600`.
  ⇒ Gọi `0xE02FA54E` **không** đổi mode. Setter thật **chưa tìm ra**; nó không dùng
  literal trực tiếp tới `0x107550` (đã kiểm: 6 literal, tất cả là `ldr`).
- 7 buffer DRAM `0x4152xxxx` (ctx+0x64..+0x80 của SensorDriver) chứa blob CMOS/DIGIC.
  **Chưa** đọc được nội dung trên máy nên chưa biết buffer nào là gì.
- Bảng map `LvCapMode → sensor slot` (R6: `0xE0FEEF00`, `0x1B → slot 9`) **chưa tìm ra**
  trên R8. Đã thử dò mảng byte 102 phần tử → 96 577 ứng viên, vô dụng.



### 2.9 Bảng size movie — phân tích cấu trúc (round 112)

`0xE1F80BAC`, **41 entry × 20 byte = 820 byte**, mỗi entry 5 × u32:
```
[res_w, res_h, code, idx1, idx2]
```
Dump đầy đủ:

| entry | size | code | idx1/idx2 |
|---|---|---|---|
| 0–6 | **4096×2160** | 102,101,100,99,198,98,197 | 17…24 |
| 7–12 | 3840×2160 | 97,96,95,94,193,93 | 25…31 |
| 13 | 3840×2160 | 316 | 56/56 |
| 14–20 | 2048×1080 | 216,231,332,232,233,234,116 | 57…63, 40 |
| 21–30 | 1920×1080 | 16,105,5,31,20,132,32,33,34,104 | 40…48 |
| 31–37 | 1280×720 | 4,19,160,60,61,62,2 | 49…55, 81 |
| 38–40 | 720×480 / 576 | 17,7,22 | 90,81,90 |

**Đã chứng minh:**
1. **KHÔNG có entry nào cao hơn 2160** (max = 2160). Cũng **không có entry 3:2**
   (2560/2880). ⇒ Canon R8 `1.5.0` **không** xuất video cao hơn 2160 ở bất kỳ mode nào;
   Open Gate **buộc** phải sửa/thay một entry.
2. Bảng có **đúng 41 entry**, kết thúc tại `0xE1F80EE0`; ngay sau là **một cấu trúc khác**
   (`0xE1F80EE0` chứa 0x2D0/0x240 rồi chuỗi `DlphLine_ClOnDevo` / `DlphLine_OfDevo`).
   ⇒ **không có chỗ trống** để thêm entry thứ 42; muốn đổi phải **repurpose một entry có sẵn**
   (đúng cách `ogate` đang làm với "Patch 4K table height").
3. Width tối đa **4096** (7 entry đầu) ⇒ nếu sau này muốn open gate rộng hơn 3840 thì
   có tiền lệ 4096.

**Giả thuyết ĐÃ BỊ BÁC BỎ:** "`idx` là LVCAP mode id". Phản chứng: entry `[34] 1280×720`
có `idx=55`, mà mode 55 = `MOV_FULL_BASE_FPS` — một mode 4K không thể là 1280×720.
⇒ `idx` là **mã video size của Canon**, không phải LVCAP mode. Ghi lại để không dùng lại.

### 3.1 Chuỗi `FA_ModeChange` — ĐÃ TRUY HẾT, và nó cũng chỉ là API KIỂM TRA (round 110)

Truy đủ chuỗi (không còn điểm mờ):

```
FA_ModeChange(int *mode)                      0xE03037D2
    ldr  r4,[r0]        ; r4 = *mode
    ... log ...
    mov  r0,r4
    bl   0xE02FBC12     ; dispatcher
0xE02FBC12  (dispatcher)
    cmp  r0,#101        ; 0x65  -> đúng bằng số mode (101 dùng được)
    bcs  other
    tbb  [pc,r0]        ; *** JUMP TABLE THEO MODE ID ***
0xE02FBE70  (bảng byte-offset, 101 entry)
    mode 53 -> 0xE02FC038 -> b 0xE02FC08A -> bl 0xE02FA514 (MOV_FULL_HI_FPS)
    mode 54 -> 0xE02FC036 -> b 0xE02FC090 -> bl 0xE02FA588 (MOV_FULL_LO_FPS)
    mode 55 -> 0xE02FC034 -> b 0xE02FC096 -> bl 0xE02FA54E (MOV_FULL_BASE_FPS)
    mode 56 -> 0xE02FC032 -> b 0xE02FC09C -> bl 0xE02FA514 (MOV_FULL_HI_FPS)
    ...
    (mỗi stub: bl <impl> ; b 0xE02FBEE0)
0xE02FBEE0  = đuôi chung:  mov r4,r0 ; b 0xE02FC1C6
FA_ModeChange sau khi dispatcher trả về:
    lsls r1,r0,#31 ; beq ok        ; bit0 = 0 -> OK
    cmp  r0,#31    ; 0x1F          ; hoặc == 31 -> OK
    else return 1  (lỗi)
```

⇒ **Kết luận:** `ImagerModeChangeTo*`, dispatcher `0xE02FBC12` và `FA_ModeChange` **đều là
API KIỂM TRA khả dụng** — trả `31 (0x1F)` = "mode này có sẵn", `17 (0x11)` = "không".
**Không hàm nào trong chuỗi này đổi mode hay ghi phần cứng.** Gọi `FA_ModeChange(&55)`
**sẽ không** đưa camera vào full-height; nó chỉ trả lời "mode 55 có dùng được không".

**CẢNH BÁO — KHÔNG gọi `FA_ModeChange` từ module (round 111):**
đã thử thêm probe gọi `FA_ModeChange(&53..57)` vào `ogate`, chạy QEMU:
log chỉ ghi `mode-probe: start` rồi **dừng** — tức lời gọi **KHÔNG TRẢ VỀ**.
Không có PANIC nhưng treo. ⇒ **đã gỡ hẳn probe khỏi module**; tuyệt đối không đưa
đường này lên thẻ daily-driver. Muốn thử trên máy thì phải là module riêng, chấp nhận
rủi ro treo và có cách tắt máy.

Vì vậy KHÔNG còn phép thử "miễn phí" nào cho câu hỏi "R8 có trang bị full-height không".
Cách duy nhất còn lại: lấy dữ liệu thật qua `ogprobe` (đọc blob CMOS/DIGIC + mode id)
rồi suy ra từ số liệu.

**Bảng tra đầy đủ mode id → handler:** `0xE02FBE70` (101 byte), mỗi byte × 2 + 0xE02FBE70
= địa chỉ stub, stub `b` tới `bl <impl>`.

---

## 4. `ogprobe` đã thu gì (1 lần chạy máy)

Mục `OG probe dump` trong menu Debug. Log `ML/LOGS/OGPROBE.LOG` có:

1. `-- SensorDriverState global block 0x16030 --` (+3 trace ring)
2. `-- Prima::SensorDriver block 0x869C --` (24 slot handler/ctx + object)
3. `-- ctx buffers (ctx+0x64, 7 entries) --` → 7 buffer `0x4152xxxx`
   (mỗi buffer: 12 word đầu + đếm từ khoá lệnh `d2=` / `w04=`)
4. `-- LVCAP / Imager state --` → `*(0x107550)` mode, `*(0x107554)` sub,
   `*(0x4FE4)` Imager object, `*(0x8868)` mode object
5. `-- candidate R8 state globals (10) --`
6. `-- Canon properties (prop_get_value 0xE085B5FA) --` → 6 property gồm
   aspect `0x80040054` + 3 movie prop
7. `-- movie size table @0xE1F80BAC (41 x 20 bytes) --`

**Quy trình lấy dữ liệu (không cần thao tác đặc biệt):**
bật máy ở từng chế độ → `Debug → OG probe dump` → mỗi lần tạo một block mới.
Cần 4 lần: **Photo LV 3:2**, **4K 29.97p**, **4K 23.98p**, **4K 59.94p**.

---

## 5. Việc tiếp theo (theo thứ tự)

| # | Việc | Cần máy? |
|---|---|---|
| 1 | Chạy `ogprobe` ở 4 chế độ, lấy log | ✔ |
| 2 | So `*(0x107550)` giữa 4 chế độ ⇒ biết **mode id thật** của từng chế độ | ✔ |
| 3 | So 7 buffer `0x4152xxxx` giữa Photo LV 3:2 và 4K 30p ⇒ tìm **blob CMOS/DIGIC** và các word `ModeInit`/`ROD`/`HD` | ✔ |
| 4 | Từ (3) suy ra công thức full-height cho cảm biến 24 MP (`6000×4000`), đối chiếu 6 tầng R6 trong `analysis/r6_reference/og_r6_190.h.txt` | — |
| 5 | Tìm **setter mode thật** (không dùng literal trực tiếp tới `0x107550`): rà 24 slot
  handler/ctx của bảng `0x869C`, tìm hàm nhận mode id rồi ghi vào state object | — |
| 6 | Viết `ogate.mo` nấc 1 (sensor + timing) và thử trên máy | ✔ |

---

## 6. Bài học từ các lần đọc sai (ghi để không lặp)

| Lần | Sai | Sửa |
|---|---|---|
| §50 | Disassemble từ địa chỉ lẻ (bit Thumb) | dùng `addr & ~1` |
| §52 | Đọc `b.n` thành "nhánh thành công" | kiểm đích đến: `0xE02F925C` là `pop {r4,pc}` = return |
| §56 | Chỉ quét `r2` cho chuỗi log | nhánh lỗi dùng **r1** qua ADR 16-bit |
| §56 | Ghép lệch 1 ở 3 nhóm mode | đánh dấu "lệch 1", chỉ dùng cặp chắc |
| §53/§106 | Filter mảng byte quá lỏng (96 577 ứng viên) | bỏ hướng, không chọn bừa |

Nguyên tắc: **chỉ ghi vào bộ nhớ Canon những địa chỉ đã xác nhận bằng chuỗi/disassembly**,
và mỗi lần ghi đều kiểm giá trị stock trước.

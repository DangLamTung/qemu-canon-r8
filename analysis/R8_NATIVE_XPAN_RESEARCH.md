# Research — Native XPan `2.71:1` Trên `gang100.bin` (`1.5.0`) — Task 1

> Phiên này **Read-Only**: không sửa `r8.c`, `cpu-exec.c`, hay bất kỳ file `.c/.h/.S` nào.
> Mọi địa chỉ dưới đây đều kèm bằng chứng disassembly/hex dump từ `qemu_model/flash/gang100.bin`
> (base `0xE0000000`, 64 MiB).

---

## 1. Chuỗi log Aspect Ratio — bằng chứng chuỗi thô

`hex dump` vùng `0xE04C3E80..0xE04C3F60`:

```
0xE04C3E80: Asp  4:3 [%d %d] (%d %d)
0xE04C3E9C: Asp  1:1 [%d %d] (%d %d)
0xE04C3EB8: Asp 16:9 [%d %d] (%d %d)
0xE04C3ED4: Asp  3:2 [%d %d] (%d %d)
0xE04C3EF0: Mlt  4:3 [%d %d] (%d %d)
0xE04C3F0C: Mlt  1:1 [%d %d] (%d %d)
0xE04C3F28: Mlt 16:9 [%d %d] (%d %d)
0xE04C3F44: Mlt  3:2 [%d %d] (%d %d)
```

Hai họ log: **`Asp`** (single-shot aspect) và **`Mlt`** (multi-aspect) — Canon tách riêng
đường hiển thị mask cho ảnh tĩnh và cho chế độ đa tỷ lệ.

Chuỗi liên quan khác (cùng module):
```
0xE0158211: Trimming
0xE015821F: MultiAspect
0xE33691C8: 1.6x (crop)   (bảng tên đa ngôn ngữ của tỷ lệ crop 1.6x)
0xE33693B8: 1:1 (aspect ratio)
```

---

## 2. Hàm xuất log (`0xE04C3AAC`) — lộ ra **ratio ID** và **hàm tính mask**

Disassembly `0xE04C3AAC` (rút gọn, chỉ giữ phần thiết yếu):

```asm
e04c3aac: stmdb sp!, {r0, r4-r11, lr}
e04c3ab0: mov.w r4, #720            ; <-- width  = 720
e04c3ab6: mov.w r5, #480            ; <-- height = 480   (đúng độ phân giải LiveView R8)
e04c3ac0: movs  r6, #2              ; ratio id 2
e04c3ac4: stmia.w sp, {r4, r5, r6}  ; args: w, h, ratio_id
e04c3ace: bl    0xE066CB6C          ; <-- HÀM TÍNH MASK
e04c3ad8: adr    r0, 0xE04C3E80     ; log "Asp  4:3 ..."     -> ratio 2 = 4:3
...
e04c3ae2: mov.w  r8, #3
e04c3afc: adr    r0, 0xE04C3E9C     ; log "Asp  1:1 ..."     -> ratio 3 = 1:1
...
e04c3b06: movs   r0, #1
e04c3b20: adr    r0, 0xE04C3EB8     ; log "Asp 16:9 ..."     -> ratio 1 = 16:9
...
e04c3b2a: mov.w  r9, #0
e04c3b44: adr    r0, 0xE04C3ED4     ; log "Asp  3:2 ..."     -> ratio 0 = 3:2
...
e04c3b4e: movs   r0, #9
e04c3b68: adr    r0, 0xE04C3EF0     ; log "Mlt  4:3 ..."     -> ratio 9  = Mlt 4:3
e04c3b72: mov.w  sl, #10
e04c3b8c: adr    r0, 0xE04C3F0C     ; log "Mlt  1:1 ..."     -> ratio 10 = Mlt 1:1
e04c3b96: movs   r7, #8
e04c3b9e: adr    r0, 0xE04C3F28     ; log "Mlt 16:9 ..."     -> ratio 8  = Mlt 16:9
```

### Bảng ratio ID (suy trực tiếp từ ngay trên, không suy đoán)
| Ratio ID | Tỷ lệ |
|---|---|
| **0** | 3:2 |
| **1** | 16:9 |
| **2** | 4:3 |
| **3** | 1:1 |
| **8** | Mlt 16:9 |
| **9** | Mlt 4:3 |
| **10** | Mlt 1:1 |

*(Không thấy ID cho `1.6x`; chuỗi `1.6x (crop)` ở `0xE33691C8` nằm trong bảng tên đa ngôn ngữ,
không đi qua hàm mask này.)*

---

## 3. Hàm tính mask `0xE066CB6C` — công thức đã giải mã

```asm
e066cb6c: stmdb sp!, {r0-r3, r4-r11, ip, lr}
e066cb70: mov   r7, r1                  ; arg1
e066cb74: mov   r8, r0                  ; arg0
e066cb76: ldrd  r4, r5, [sp, #56]       ; r4 = width, r5 = height
e066cb7c: mov   sl, r3                  ; arg3
e066cb7e: mov   fp, r2                  ; arg2
...
e066cb90: cmp.w r8, #0                  ; 4 con trỏ ra phải khác NULL
e066cb98: cbz   r7, assert
e066cb9a: cmp.w fp, #0
e066cba0: cmp.w sl, #0
e066cbc2: movw  r3, #5089               ; ASSERT line 5089 nếu NULL
...
e066cbec: ldr   r0, [sp, #64]           ; r0 = ratio_id (arg thứ 7)
e066cbee: bl    0xE066E502              ; phải MultiAspect?
e066cbf2: cbz   r0, ...
e066cbf4: ldr   r6, [pc, ...]           ; r6 = *(0xE066CDF0)
e066cbf6: adds  r6, #44                 ; r6 = base + 0x2C   (bảng MULTI)
...
e066cc02: ldr   r6, [pc, ...]           ; r6 = *(0xE066CDF0)
e066cc04: adds  r6, #48                 ; r6 = base + 0x30   (bảng SINGLE)
...
e066cc08: ldrh  r0, [r6, #0]            ; num = table[k].num
e066cc0a: lsls  r0, r0, #1              ; 2*num
e066cc0c: muls  r0, r4                  ; 2*num*width
e066cc0e: blx   0xE0772638              ; phép chia
e066cc12: subs  r0, r4, r0              ; width - (2*num*width)/den
e066cc16: uxth.w r9, r0                 ; -> output #1
e066cc1a: ldrh  r0, [r6, #2]            ; den
e066cc1c: lsls  r0, r0, #1              ; 2*den ... (tương tự cho height)
e066cc1e: muls  r0, r5
e066cc20: blx   0xE0772638
e066cc24: subs  r0, r5, r0
e066cc26: uxth  r6, r0                  ; -> output #2
```

### Công thức suy ra (bằng chứng: `lsls #1` + `muls` + `subs` ngay trên)
```
offset(dim) = dim - (2 * num * dim) / den
```
⇒ tỷ lệ vùng ảnh trên màn hình = `(2*num)/den`.

Kiểm chứng ngược với các tỷ lệ Canon đã biết (màn hình LiveView `3:2` = `1.5`):
| Tỷ lệ ảnh | `h_img/h` | `2*num/den` | `(num, den)` |
|---|---|---|---|
| 3:2 (`1.5`) | 1.0 | 1 | **(1, 2)** |
| 4:3 (`1.333`) | 1.125 | 9/8 | **(9, 16)** |
| 16:9 (`1.778`) | 0.84375 | 27/32 | **(27, 64)** |
| 1:1 (`1.0`) | 1.5 | 3/2 | **(3, 4)** |

---

## 4. Kết luận trung thực — đã chứng minh gì, CHƯA chứng minh gì

### ✅ ĐÃ CHỨNG MINH (bằng disassembly trong tài liệu này)
1. Tồn tại **hàm tính mask** `0xE066CB6C` với công thức `dim - (2*num*dim)/den`.
2. **Bảng ratio ID** `0/1/2/3` (3:2, 16:9, 4:3, 1:1) và `8/9/10` (Mlt 16:9, Mlt 4:3, Mlt 1:1).
3. Mask được tính cho **`720×480`** trong hàm log ⇒ đây đúng là đường **hiển thị LiveView**.
4. Có **2 bảng riêng**: `base+0x2C` cho **Multi-aspect** và `base+0x30` cho **single-aspect**.

### ❌ CHƯA CHỨNG MINH (không được bịa)
1. **Bảng `(num,den)` nằm ở RAM, không phải bảng tĩnh trong ROM.**
   `r6 = *(0xE066CDF0) + 0x2C / +0x30` — `*(0xE066CDF0)` là **con trỏ toàn cục cấp phát lúc chạy**,
   nên **không thể đọc giá trị bảng bằng cách hex dump ROM**. Đã thử tìm bảng tĩnh
   `(1,2)(9,16)(27,64)(3,4)` liên tiếp trong 64 MiB ROM: **không có kết quả đúng** (mọi hit đều
   là dữ liệu ảnh/LUT, kiểm chứng bằng ngữ cảnh xung quanh).
2. **Chưa xác định code nào ghi bảng `(num,den)` vào RAM lúc khởi tạo.** Đây là bước bắt buộc
   tiếp theo nếu muốn patch kiểu `canon-r5-mod` (patch ROM 1 trang 4 KB chứa hàm/khởi tạo bảng).
3. **Chưa xác định mask EVF.** Hàm `0xE066CB6C` nhận `w,h` từ tham số ⇒ nếu Canon gọi lại với
   `1024×768` cho EVF thì cùng 1 bảng `(num,den)` phục vụ cả hai (rất khả dĩ, khớp quan sát
   thực tế: XCM[0] đo được `2048×1080` không đổi giữa LCD/EVF, nên mask do Canon tự tính theo
   kích thước đích).

---

## 5. Hướng triển khai Native XPan `2.71:1` (khi có thêm dữ liệu)

XPan `2.71:1` = `65:24` (`2.70833`). Trên màn `3:2` (`1.5`):
```
2*num/den = 1.5 / 2.70833 = 0.553846 = 36/65   ->  (num, den) = (18, 65)
```
Hai cách, xếp theo độ an toàn:

| Cách | Việc làm | Rủi ro | Đánh giá |
|---|---|---|---|
| **A. Patch bảng runtime (khuyến nghị)** | Hook/ghi đè entry `16:9` của bảng `(num,den)` thành `(18,65)` sau khi Canon khởi tạo (payload ML ghi 8 byte vào RAM) | **Thấp** — chỉ 8 byte RAM, tháo pin là hết | Cần tìm địa chỉ bảng runtime (log `0xE066CDF0` khi chạy) |
| **B. Patch ROM 1 trang 4 KB** | Remap trang chứa code khởi tạo bảng để nạp `(18,65)` thay `(27,64)` | Trung bình — phải chắc chắn trang không chứa code khác đang chạy | Giống triết lý `canon-r5-mod` |
| **C. Vẫn vẽ bằng `XCM[2]`** | Giữ nguyên cách ML hiện tại (đã chạy được trên R8 thật) | 0% | Không cần research thêm, nhưng lệch EVF |

**Điều kiện cần trước khi làm A/B:** dump runtime `*(0xE066CDF0)` (và +0x2C/+0x30) trên máy R8
thật để lấy địa chỉ + nội dung bảng thực. Đây là 1 lần đọc RAM ~16 byte, có thể làm bằng chính
`fsgui.mo` (thêm 1 mục `Dump Aspect Table -> SD`) hoặc qua PTP.

---

## 6. Task 3 — Thiết kế Film Shelf 1 chạm (chưa sửa code)

Hiện trạng `ml_build_r8_150/modules/fsgui/fsgui.c`:
* `fsgui` chỉ tự mở khi có file `ML/SETTINGS/fsgui.auto` (cố ý, để máy thật boot sạch).
* Có 3 màn: `0` = Film Shelf, `1` = Colour Creator, `2` = White Balance; `Q` xoay vòng.
* `MENU` (`MODULE_KEY_MENU`) đặt `fsg_run = 0` để thoát về LiveView.

Thiết kế đề xuất (khi được phép sửa code):
1. **Bắt phím cứng toàn cục:** dùng `MODULE_PROPHANDLER` / callback bàn phím của module
   (`CBR_KEYPRESS`) để bắt **`BGMT_PLAY` giữ lâu** hoặc **`BGMT_RATE`** → gọi `fsgui_open(0)`
   trực tiếp, **không** đi qua `menu_task` (tránh ML Menu clunky).
2. **Giữ đường thoát rõ ràng:** `MENU` = thoát `fsgui`; `TRASH` = vẫn mở ML Menu 8 tab như cũ.
3. **Kết hợp Native XPan:** khi đã có XPan native (Task 1), tắt hẳn `livev_hipriority_task`
   trên R8 → máy chỉ còn `fsgui` vẽ `XCM[2]` khi người dùng mở, LiveView giữ 120 fps zin.

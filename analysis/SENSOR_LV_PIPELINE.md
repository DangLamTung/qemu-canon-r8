# Virtual Sensor → LiveView pipeline (QEMU Canon EOS R8)

Trạng thái sau khi bắt đầu plan mô phỏng dữ liệu cảm biến ra LiveView.

---

## 1. Kiến trúc thật trên EOS R8 (DIGIC X)

```
Cảm biến ──ISP──> ImageVRAM (YUV422 8-bit)
                        │
Zico (OSD) ─────────────┼──> VMIX alpha-blend ──> LCD 720×480 (3:2)
   └─> MARV (ARGB)      │
```

* **MARV** = lớp OSD (chữ/icon), ARGB, Canon clear bằng `0x00994499` (alpha = 0).
* **ImageVRAM** = lớp ảnh cảm biến, YUV422.
* **VMIX** trộn 2 lớp; pixel nào OSD có alpha 0 thì lộ ảnh cảm biến.

---

## 2. Đã làm — composite trong `r8_gfx_refresh()`

Vì QEMU không có pipeline cảm biến, ta sinh khung hình ở host rồi **trộn đúng
ngữ nghĩa VMIX** vào bản copy `DisplaySurface` (không ghi vào VRAM của guest):

* `R8_SENSOR=1` → bật virtual sensor.
* Thứ tự blend cho từng pixel:
  * `MARV alpha == 0` → dùng pixel cảm biến.
  * `MARV alpha == 255` → giữ nguyên OSD.
  * alpha trung gian → source-over thật.

### Bộ sinh khung hình (`r8_sensor_frame`)
| Chế độ | Cách dùng | Nội dung |
|---|---|---|
| Ảnh tĩnh | `R8_SENSOR_IMG=/path/anh.ppm` | nạp 1 lần, scale lấp đầy 720×480 |
| Procedural (mặc định) | — | trời/đất gradient, **ngắm nét crosshair ở giữa**, **thang xám 11 bậc** ở 40 dòng cuối (để test phơi sáng), và **thanh sáng quét ngang** chứng minh hình đang sống |

Ảnh nghiệm thu: `analysis/frame_lv_sensor.png` (720×480).

---

## 3. Bug thật đã tìm ra và sửa: blend sai trong `r8_zico_fill_rect()`

Code cũ:

```c
uint32_t r = (sr * sa + dr * ia + 127u) / 255u;   /* dr lấy từ clear colour */
...
rowbuf[x] = 0xFF000000u | (r << 16) | (g << 8) | b;  /* ép alpha = 255 */
```

Hai lỗi:
1. **Không premultiplied**: `dr` lấy từ màu clear `0x00994499` dù alpha của nó = 0,
   nên sắc magenta của màu clear rò vào kết quả.
2. **Ép alpha thành `0xFF`**: lớp phủ 50% (`0x80000000`, thanh đen trên cùng LiveView)
   trở thành **đục hoàn toàn** và che mất lớp ảnh bên dưới.

Đã sửa thành premultiplied source-over và **giữ alpha tổng hợp**:

```c
uint32_t dw = (da * ia + 127u) / 255u;
uint32_t r  = (sr * sa + dr * dw + 127u) / 255u;
uint32_t oa = sa + dw;                 /* clamp 255 */
rowbuf[x] = (oa << 24) | (r << 16) | (g << 8) | b;
```

---

## 4. Nghiệm thu

| Màn hình | ASSERT4 | nonzero_rgb | Ghi chú |
|---|---|---|---|
| Menu | 0 | 241117 | không đổi so với trước khi sửa blend |
| Quick Control | 0 | 205498 | không đổi |
| LiveView | 0 | 5845 | không đổi |
| **LiveView + `R8_SENSOR=1`** | **0** | — | ảnh cảm biến hiện dưới HUD |

⇒ Sửa blend **không gây regression** ở 3 màn hình.

---

## 5. Còn lại

| Hạng mục | Trạng thái |
|---|---|
| Thanh đen trên cùng LiveView vẫn đục | Cần kiểm tra tiếp nguồn vẽ (nghi `DrawStringCore` tô nền hộp chữ, hoặc `op#4` phủ lên vùng rộng hơn toạ độ khai báo) — thuộc nhóm "sửa icon/HUD" sẽ làm sau |
| Ghi ảnh vào **ImageVRAM thật trong guest RAM** để firmware/ML cùng thấy | Chưa làm; chưa xác định được địa chỉ ImageVRAM (xem mục 6) |
| Mô phỏng phơi sáng (ISO/Tv/Av làm sáng/tối ảnh) | Chưa làm |
| Hiện `Tv / Av / ISO / khung AF` | Phụ thuộc tham số ống kính (`GuiParam(0x12B)` / `0x12F`) |

---

## 6. Ghi chú điều tra ImageVRAM (chưa xong)

Đã thử và **không** tìm được địa chỉ ImageVRAM bằng các cách sau:

* `Disp_VramMgr_GetImageVram` (`0xE019B28C`) và `VMIX_InitializeScreen` (`0xE02599F8`)
  là **vùng chuỗi**, không phải entry code.
* Không có `ldr`-literal nào trỏ tới các chuỗi đó trong `gang100.bin`.
* `analysis/mlsrc/.../platform/R8.140/stubs.S` chỉ có `bmp_vram_info` bị comment
  (`//DATA_PTR(0xF938, bmp_vram_info)` — "Bilal: No longer used?!") và
  `_rgb_vram_info` = `0x18ab0` (đã dùng, runtime = `0x27394200`).

Hướng tiếp theo nếu muốn làm chuyện "firmware cùng thấy ảnh": quét RAM runtime tìm
buffer có kích thước ~`720*480*2` (YUV422) hoặc bám theo `_rgb_vram_info` (WINSYS)
để lấy con trỏ layer ảnh.

---

## 7. ✅ TÌM RA ImageVRAM THẬT — và đã bơm ảnh vào đó

### 7.1 Vì sao lần trước tìm không ra
Lần trước chỉ quét lệnh **`ldr rX,[pc,#imm]`**. Trên Thumb-2, trình biên dịch Canon
tham chiếu chuỗi bằng **`ADR` (`add r2, pc, #imm`)**. Quét `ADR` là ra ngay:

| Hàm / bảng | Địa chỉ thật | Ref |
|---|---|---|
| `Disp_VramMgr_GetImageVramRAW` | **`0xE019A8E0`** | `ADR @0xE019A938` |
| `Disp_VramMgr_GetImageVram` | **`0xE019AE58`** | `ADR @0xE019AE96` |
| `VMIX_InitializeScreen` | — | `ADR @0xE0259624` |

> **Bài học:** khi trace chuỗi trong ROM DIGIC X phải quét **cả `ADR`/`ADR.W`**,
> không chỉ `ldr`-literal.

### 7.2 Bảng `0x0011AF80` KHÔNG phải buffer pixel
Probe runtime cho thấy 8 con trỏ 32-bit cách nhau đúng **`0xD8` (216 byte)** và
nội dung **toàn 0** ⇒ đây là **pool struct mô tả**, không phải vùng ảnh.
`0x0011AF60` (`ImageVramRAW[4]`) cũng toàn 0.

### 7.3 NƠI THẬT: các layer XCM
```
XCM[0]: marv=0x26b24100 bmp=0x262b4100 2048x1080 nz=395302   <- lớp OSD (HUD)
XCM[1]: marv=0x27394200 bmp=0x26b24200 2048x1080 nz=0         <- lớp ẢNH cảm biến
```
⇒ **Lớp ảnh cảm biến là `XCM[1]`**, bitmap ARGB8888 `2048×1080`, stride `8192 B`,
firmware đã cấp phát nhưng **chưa ai ghi gì vào** (`nz = 0`).

### 7.4 Đã bơm ảnh vào buffer thật (`R8_SENSOR_RAM=1`)
Địa chỉ được **resolve động lúc chạy** (không hardcode):
```
pxcm   = [0x00145950]              ; _pXCM
lmarv  = [pxcm + 0x1658 + 1*0x24]  ; XCM[1] MARV
lbmp   = [lmarv + 4]               ; bitmap
stride = [lmarv + 0x1C] * 4        ; width * 4
```
rồi ghi từng dòng khung hình cảm biến vào `lbmp` tại offset viewport `(152, 30)`.

### 7.5 Nghiệm thu
| Chế độ | ASSERT4 | nonzero_rgb | `XCM[1].nz` |
|---|---|---|---|
| Menu | 0 | 241117 | 0 |
| Quick Control | 0 | 205498 | 0 |
| LiveView | 0 | 5845 | 0 |
| **LiveView + `R8_SENSOR` + `R8_SENSOR_RAM`** | **0** | 5845 | **162720** |

⇒ Ảnh cảm biến giờ **nằm trong buffer thật của firmware**, nên Magic Lantern
(đọc cùng bảng XCM/VMIX) cũng thấy — không còn chỉ là lớp giả của QEMU.
Log: `[r8] SENSOR_RAM: XCM[1] layer 0x27394200 bmp 0x26b24200 2048x1080 <- live frame at (152,30)`

---

## 8. Aspect ratio thay đổi như thế nào

### 8.1 Ba tầng độc lập
| Tầng | Kích thước | Có đổi khi đổi aspect? |
|---|---|---|
| **Canvas phần cứng (MARV)** | `2048×1080`, stride `8192 B`, ARGB8888 | **KHÔNG** — luôn cố định |
| **Viewport hiển thị** | `(152, 30)` `720×480` = **3:2** | **KHÔNG** — cố định |
| **Rect ảnh active bên trong viewport** | thay đổi theo aspect | **CÓ** |

Nghĩa là đổi aspect **không bao giờ đổi kích thước buffer** — chỉ đổi **vùng ảnh
active** nằm trong viewport (letterbox/pillarbox) và **vị trí icon OSD**.

### 8.2 Cơ chế trong firmware
Aspect ratio là một **property**, không phải tham số vẽ:

```
PROP_IMAGE_ASPECT_RATIO.aspect_ratio   : %d     (chuỗi @0xE04665D8)
PROP_IMAGE_ASPECT_RATIO.aspect_control : %d     (chuỗi @0xE0466604)
```
Lưu trong struct GUI param dưới dạng **2 byte liền nhau**:
* `[struct + 232]` = `aspect_ratio`
* `[struct + 233]` = `aspect_control`

Đọc bằng `0xE0A1E570`, ghi bằng `0xE076CCA8(5, 3)`
(ref: `ADR @0xE04662D6` và `ADR @0xE04662EE`).

Khi property này đổi, firmware:
1. Tính lại **rect ảnh** trong viewport (3:2 đầy đủ → 16:9 thêm 2 dải đen trên/dưới;
   1:1 thêm 2 dải đen trái/phải).
2. **Re-layout OSD**: icon/chữ dịch vào theo rect ảnh mới.
3. **Không** cấp lại buffer, **không** đổi canvas.

### 8.3 Trong QEMU hiện tại
`r8_gfx_refresh()` crop **cứng** `(152, 30, 720, 480)` ⇒ góc nhìn luôn là **3:2**.
Muốn aspect đổi theo máy thật thì phải:
* lấy rect từ chính `DrawRect` mà Canon gửi (`cmd1`, op#1 trong dump), **hoặc**
* đọc `[struct + 232]` (`aspect_ratio`) rồi map sang rect tương ứng.

Cả hai đều **chưa làm** — hiện là hằng số.

---

## 9. ✅ SỬA XONG thanh đen trên LiveView — bug cộng dồn alpha

### 9.1 Triệu chứng
Thanh thông tin trên LiveView (`DrawShape (198,34 628×48) argb=0x80000000`, tức 50% đen)
hiện ra **đục hoàn toàn** thay vì bán trong suốt.

### 9.2 Nguyên nhân gốc (đo bằng debug trong `r8_zico_fill_rect`)
Canon **vẽ lại thanh đó ở MỖI lần repaint**, còn alpha thì bị cộng dồn:

```
lần 1: dst=0x00000000 -> 0x80000000
lần 2: dst=0x80000000 -> 0xC0000000
lần 3: dst=0xC0000000 -> 0xE0000000
lần 4: dst=0xE0000000 -> 0xF0000000
lần 5..: -> 0xF8000000 -> 0xFC000000 -> ... -> 0xFF000000  (ĐỤC)
```

Vì công thức cũ là `oa = sa + dw` (cộng alpha nguồn vào alpha đích).

### 9.3 Cách sửa
Không cho alpha vượt quá alpha nguồn:
```c
uint32_t oa = (sa > da) ? sa : da;   /* thay cho sa + dw */
```
Giữ nguyên phần blend màu premultiplied.

> Đã thử cách khác là coi `sa == 0` (lệnh clear `0x00994499`) là **xoá thật** — nhưng
> cách đó **xoá luôn nội dung Menu** (Menu `nonzero_rgb` từ 241117 → **0**), vì lệnh
> clear được phát sau khi nội dung đã vẽ. Đã revert, giữ `sa == 0` là no-op.

### 9.4 Nghiệm thu
| Chế độ | ASSERT4 | nonzero_rgb |
|---|---|---|
| Menu | 0 | 241117 (không đổi) |
| Quick Control | 0 | 205498 (không đổi) |
| LiveView | 0 | 5845 (không đổi) |
| LiveView + Sensor | 0 | 5845 |

Đo pixel thanh: trong thanh `(19,45,76)`, ngoài thanh `(39,91,153)`
⇒ đúng **50% tối hơn**, tức bán trong suốt như máy thật.
Ảnh: `analysis/frame_lv_sensor.png`.

---

## 10. EVF có ảnh hưởng / nối vào pipeline này không?

**Không.** EVF là **output riêng**, không đi qua lớp ảnh `XCM[1]` của LCD.

Bằng chứng trong `gang100.bin`:
```
0xE017DAC4  VramAddr(Evf)(%d_%d)
0xE017DADC  VramAddr(Evf) NULL
0xE01815E4  [OrcaDS_Set] Evf_OutputVramWidth(%d)
0xE018160C  [OrcaDS_Set] Evf_OutputWidth(%d)
0xE0181630  [OrcaDS_Set] Evf_OutputHeight(%d)
0xE0181654  [OrcaDS_Set] Evf_OutputOffsetX(%d)
0xE0181678  [OrcaDS_Set] Evf_OutputOffsetY(%d)
0xE0181B80  [OrcaDS_Start] OutEvfVram(%x_%x)
0xE01961D0  Disp_DevCtrl_EvfStandby %d
0xE0196214  Disp_DevCtrl_SetEvfNotifyTurnOnCBR
0xE0166F44  lv_test_Ta10ResizeYuv_lpEVF
0xE01D3388  Display::DispDeviceCtrlEvf.c
```

Kết luận:
* EVF có **VRAM riêng** (`OutEvfVram`) và **display device riêng**
  (`DispDeviceCtrlEvf`), điều khiển qua khối `OrcaDS`.
* Nguồn ảnh **dùng chung** cảm biến, nhưng qua bước **resize riêng**
  (`lv_test_Ta10ResizeYuv_lpEVF`) rồi mới ra VRAM EVF.
* `r8.c` hiện **không mô phỏng gì về EVF** (`grep -i evf` = 0 kết quả).

⇒ Việc bơm ảnh vào `XCM[1]` **không** làm EVF có ảnh, và ngược lại. Muốn EVF có ảnh
phải mô phỏng thêm `OrcaDS` + `DispDeviceCtrlEvf` (việc riêng, khá lớn).

---

## 11. Muốn làm aspect ratio: hướng nào khả thi?

| # | Hướng | Khả thi | Ưu / Nhược |
|---|---|---|---|
| **A** | **Lấy rect từ `DrawRect` (`cmd1`) Canon gửi** | **CAO — làm ngay được** | Không hardcode; viewport luôn khớp firmware. Hiện `op#1` = `(152,30 720x480)` đúng bằng hằng số đang dùng ⇒ thay bằng động là an toàn. Nhược: chỉ cho biết **viewport**, không cho biết tỉ lệ ảnh bên trong |
| **B** | **Hook getter/setter aspect** `0xE0A1E570` / `0xE076CCA8(5,3)` | **TRUNG BÌNH** | Bắt được giá trị thật (`[struct+232]=aspect_ratio`, `[struct+233]=aspect_control`) ⇒ log ra là biết mapping giá trị ↔ 3:2/4:3/16:9/1:1. Nhược: cần xác định đúng struct + context gọi |
| **C** | **Ép aspect + letterbox ảnh sinh ra** | **TRUNG BÌNH–KHÓ** | Ghi đè `[struct+232]` rồi tự letterbox khung ảnh (16:9 → thêm dải đen trên/dưới; 1:1 → trái/phải). Nhược: phải chắc firmware không tự tính lại |

### Đề xuất thứ tự
1. **A trước** — bỏ hằng số `(152,30,720,480)`, đọc rect từ `op#1 cmd1 DrawRect`.
   Rủi ro thấp, làm viewport luôn đúng dù Canon đổi gì.
2. **B tiếp** — hook để biết giá trị aspect thật, ghi vào log.
3. **C sau** — khi đã biết mapping thì ép aspect và letterbox.

**Điều quan trọng:** đổi aspect **không** đổi canvas `2048×1080` và **không** đổi
viewport `720×480` — chỉ đổi **rect ảnh active bên trong** và **vị trí icon OSD**.

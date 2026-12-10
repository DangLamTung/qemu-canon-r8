# Astro focus trên R8 — có chạy được CV/AI trên máy không?

Câu hỏi: có thể chạy **model AI** hoặc **computer vision** ngay trên máy để tự lấy nét vào sao không?

Trả lời ngắn:

| | Khả thi? | Vì sao |
|---|---|---|
| **CV cổ điển trên máy** | ✅ **Có** | ảnh LV truy cập được (`get_yuv422_vram`), đã có tiền lệ per-pixel trên R8 (zebra/falsecolor/histogram) |
| **Model AI trên máy** | ❌ **Không thực tế** | ML không có runtime inference; module `yolo` hiện có **chạy model trên PC** rồi stream kết quả về |
| **Điều khiển focus** | ⚠️ **Có code nhưng bị whitelist chặn** | `lens_focus()` dùng `PROP_LV_LENS_DRIVE_REMOTE` (0x80050013) — **không có** trong `property_whitelist.h` của R8 |

---

## 1. Cái đã có sẵn trong port (bằng chứng từ code)

### 1.1 Ảnh LiveView — dùng được ngay

`src/vram.h`:
```c
struct vram_info { uint8_t *vram; int width; int pitch; int height; };
struct vram_info * get_yuv422_vram();
```
Đã dùng per-frame trên R8:
- `src/zebra.c:533` — `get_yuv422_vram()->vram` để vẽ zebra
- `src/falsecolor.c:61` — đọc cả buffer để tô màu
- `src/histogram.c:437,553` — histogram

⇒ **Đọc luma từng pixel mỗi frame là việc port này đã làm được.**

### 1.2 Điều khiển focus — có API, nhưng…

`src/lens.c:789`:
```c
int lens_focus(int num_steps, int stepsize, int wait, int extra_delay);
```
- `stepsize` ∈ −3..3 (3 tốc độ), `wait=1` chờ xác nhận qua `PROP_LV_FOCUS_DONE`
- Guard: `is_manual_focus()` / `is_continuous_af()` → không lái khi lens MF hoặc AF-C
- Có thêm `lens_focus_enqueue_step()` và config `focus.stepsize`, `focus.delay.ms10`, `focus.wait` (`src/focus.c:57-59`)

**Nhưng** nó ghi `PROP_LV_LENS_DRIVE_REMOTE = 0x80050013`, và whitelist R8 **không có** property này
(chỉ có ISO/SHUTTER/APERTURE/AE/WB/DRIVE…). Ghi bị chặn = **no-op im lặng** ⇒
`lens_focus()` hiện **không di chuyển được lens** trên R8.

### 1.3 Tiền lệ "AI trên máy" — thực ra là **AI trên PC**

`modules/yolo/` (457 dòng C + `yolo_server.py` 282 dòng):
```c
#include "ml_socket.h"
static void get_screen(...)   { struct vram_info *v = get_yuv422_vram(); ... }
static void get_detections(int socket, uint8_t *server_data) { socket_recv(...) }
```
⇒ Camera **gửi frame LV qua socket** cho PC chạy YOLO, PC trả toạ độ, camera vẽ lên màn hình.
Không có inference nào chạy trong máy.

---

## 2. Vì sao **không nên** chạy model AI trên máy

1. **Không có runtime.** ML chỉ có C + TCC + Lua; không có ONNX/TFLite/NCNN.
2. **Ngân sách CPU/RAM.** DIGIC X ARM chạy pipeline Canon song song; ML heap rất hạn chế
   (bài học `.bss` core < 86 KB). Một CNN int8 dù nhỏ cũng ăn hàng trăm KB + ms/frame.
3. **Không cần.** Bài toán focus sao là **tối ưu một đại lượng vô hướng** (độ "nhọn" của
   điểm sáng), không cần ngữ nghĩa ảnh ⇒ CV cổ điển làm tốt hơn và rẻ hơn.

---

## 3. Thiết kế đề xuất: `astrofocus` module (CV cổ điển)

### 3.1 Ảnh đầu vào
- Lấy **luma** từ `get_yuv422_vram()` (Y là plane 0 của YUV422, `pitch` cho bước dòng).
- **Downsample 2× hoặc 4×** (ví dụ ROI giữa 320×240) để giảm 16× khối lượng tính.
- Nếu muốn nhạy hơn: dùng **raw LV 14-bit** (mlv_lite đã tap được, 2064×688 hoặc lớn hơn) —
  không qua nén YUV, hợp với sao mờ.

### 3.2 Metric (chọn 1 trong 2, đều rất rẻ)

**A. Star-selective sharpness (không cần Bahtinov):**
1. Tính `mean`, `sigma` của ROI.
2. Ngưỡng `T = mean + k*sigma` (k≈3..5) → mask các pixel nghi là sao.
3. Với mỗi cụm (connected component) đủ nhỏ (≤ ~30 px), tính **đường kính FWHM** (mô men bậc 2).
4. Metric `S = 1 / mean(FWHM)` — sao càng nhỏ ⇒ S càng lớn.

**B. Bahtinov mask (khuyến nghị cho astro thật):**
- Đeo mask Bahtinov: ảnh sao thành 3 tia; focus đúng khi **tia giữa nằm chính giữa 2 tia kia**.
- Metric: vị trí đỉnh tia giữa theo trục dọc (tính bằng chiếu sáng có trọng số) — **rất ổn định,
  gần như tuyến tính**, dễ làm hơn blob FWHM nhiều.
- Chỉ cần lấy ngưỡng + centroid theo 2 dải → cực nhẹ.

### 3.3 Vòng lặp hội tụ
```
đo S0
dir = +1
for step in [8,4,2,1]:                 // thô → mịn
    lens_focus(1, dir*step, wait=1)
    settle(N frame)                    // bỏ 3-5 frame đầu cho lens dừng
    S = median(metric trên M frame)
    nếu S < S_prev: dir = -dir; quay lại
    nếu S ≈ S_prev (trong sai số): dừng
```
- Chạy trong **module task** ở ~5 Hz (KHÔNG dùng `CBR_VSYNC` — comment trong `module.h:53`
  ghi rõ "must not do any heavy processing").
- Log từng bước `step, S` ra `ML/LOGS/ASTROFOCUS.LOG` để tinh chỉnh trên máy.

### 3.4 An toàn
- Giới hạn `max_steps`, timeout, dừng khi `RECORDING`.
- Thoát menu → dừng, không để lens chạy tiếp.
- Yêu cầu: lens **focus-by-wire** (STM/USM), `is_manual_focus()==0`, tắt AF-C.

---

## 4. Chặn thật sự — và cách gỡ

| # | Chặn | Cách gỡ | Rủi ro |
|---|---|---|---|
| 1 | `PROP_LV_LENS_DRIVE_REMOTE` không có trong whitelist R8 | thêm vào nhóm extra (mode 2) trong `platform/R8.150/property_whitelist.h`, test trên máy | **trung bình** — whitelist tồn tại vì ghi bừa từng gây treo; phải test từng property |
| 2 | Ảnh LV ban đêm tối | ISO cao (whitelist đã cho ISO) + khẩu lớn; có thể cần override exposure LV | thấp |
| 3 | Lens có backlash / bước quá thô | hiệu chuẩn `focus.stepsize`, đo backlash 1 lần rồi bù | thấp |
| 4 | Canon AF tranh | tắt AF-C, dùng MF + `lens_focus` | thấp |
| 5 | Nhiễu cao ở ISO lớn | dùng metric có lọc (blur nhẹ + ngưỡng k·σ), hoặc Bahtinov (miễn nhiễm nhiễu tốt hơn) | thấp |

**Việc đầu tiên phải làm trên máy** (rẻ, quyết định tất cả): thêm `PROP_LV_LENS_DRIVE_REMOTE`
vào whitelist, bật `prop.mode=2`, chạy `lens_focus(10, 1, 1, 0)` và xem lens có chạy + máy có
treo không. Nếu OK thì phần CV chỉ là việc còn lại.

---

## 5. Nếu vẫn muốn dùng AI

Chỉ nên làm **theo mô hình `yolo` module có sẵn**: camera gửi ROI nhỏ (320×240) qua socket
cho PC, PC chạy model (ví dụ phân loại "đúng nét / trước / sau") rồi trả về. Nhưng:
- cần PC + cáp mạng khi chụp astro (thường ở nơi xa) ⇒ **không thực dụng**
- với sao, metric cổ điển đã đủ chính xác hơn

⇒ **Khuyến nghị: CV cổ điển trên máy; không dùng AI.**

---

## 6. Kết luận

| Hạng mục | Kết luận |
|---|---|
| CV trên máy | ✅ khả thi, có đủ API + tiền lệ |
| AI trên máy | ❌ không thực tế (không có runtime, không cần) |
| Điều khiển focus | ⚠️ code có, **whitelist đang chặn** — gỡ được, cần test máy |
| Ảnh ban đêm | ⚠️ là hạn chế thực tế lớn nhất, không phải thuật toán |
| Ước lượng công | **1–2 ngày** cho prototype CV + 1 lượt máy để tinh chỉnh ngưỡng |

> Toàn bộ kết luận trên rút từ code trong repo (`vram.h`, `lens.c`, `focus.c`,
> `property_whitelist.h`, `modules/yolo/`). **Chưa có thử nghiệm nào trên máy.**

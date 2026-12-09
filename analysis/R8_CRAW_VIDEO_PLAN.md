# Canon EOS R8 `1.5.0` — CRAW / CRX Lossless RAW Video Research Plan

## 1. Mục tiêu
Quay **RAW video 10-bit / 12-bit / 14-bit nén phần cứng CRX (C-RAW)** trên EOS R8 `1.5.0` (ghi trực tiếp xuống thẻ SD tốc độ 45 MB/s, mở khoá dải động tối đa & hậu kỳ C-Log 2 / ACES / DaVinci Resolve mà không bị giới hạn 8-bit hay tràn băng thông thẻ).

---

## 2. Tài nguyên phần cứng & địa chỉ ROM R8 `1.5.0` ĐÃ XÁC MINH

| Thành phần | Địa chỉ / Giá trị đã kiểm chứng | Trạng thái |
|---|---|---|
| **Live RAW buffer (`MEM1`)** | `0xE08488AC(1)` (đã xác nhận sống trong Movie LiveView) | ✅ Đã verify |
| **CRX Codec Global** | `*(0x0002BEC4)` → `table = *(global + 0x28)` (`0x013CD7C0`, 30 slot × 488 B) | ✅ Đã verify trên máy thật |
| **CRX Hardware Encoder API** | `EncIni` / `EncSet(id, params)` `@0xE088F66C` (`params + 0x18 = u64 src_raw_addr`) | ✅ Đã verify trong ROM |
| **Loại bỏ nghẽn thẻ 45 MB/s** | 1 frame 4K/6K RAW không nén = ~22–38 MB/frame (`550–950 MB/s` ❌); nén CRX phần cứng (~3:1–5:1) đưa 4K 24/25p xuống **`~30–42 MB/s`** (vừa thẻ SD UHS-I/II) | 🎯 Mục tiêu chính |

---

## 3. Lộ trình 4 bước (không đoán mò — mỗi bước đều verify trước khi sang bước sau)

### Bước 1 — Static RE & giải mã trọn vẹn `EncIni` / `EncSet` / `EncStart` / `EncWait` trong `gang100.bin`
- Disassemble đầy đủ caller của `0xE088F66C` (`EncSet`) trong `gang100.bin` để lấy:
  1. Layout chính xác của struct `params` (`width`, `height`, `bit_depth`, `src_addr`, `dst_addr`, `dst_max_size`, `quant/lossless_flag`).
  2. Hàm khởi động nén (`EncStart`) + hàm đợi hoàn thành / callback (`EncCompCBR`) + hàm đọc kích thước bitstream sau nén (`out_bytes`).
  3. Xác nhận `slot id` nào trong 30 slot tại `0x013CD7C0` là **CRX Lossless** vs **CRX Lossy (C-RAW)**.

### Bước 2 — Test nén **1 frame tĩnh (`1-frame CRX bench`)** trong `ogprobe` (read-only tới cảm biến, 0 sửa ROM)
- Lấy 1 frame RAW từ `MEM1` (`0xE08488AC(1)`), cấp buffer đích tạm (`8 MB` trong ExMem/SRM), gọi `EncIni → EncSet → EncStart → EncWait`.
- Đo 3 con số thật trên máy:
  1. **Thời gian nén phần cứng (ms/frame):** phải `< 35 ms` cho 24/25p (`40 ms/frame`).
  2. **Tỷ lệ nén & dung lượng thật (MB/frame):** xác nhận có vừa thẻ **45 MB/s** ở 24/25p (`<= 1.8 MB/frame` ở 25p, hoặc 4K crop / 10-bit).
  3. **Giải mã kiểm chứng trên Mac:** lưu ra file `.CRX` / `.MLV`, mở bằng `dcraw` / `libraw` / `mlv_app` xác nhận ảnh RAW sạch, đúng Bayer RGGB, không rác pixel.

### Bước 3 — Ring-buffer streaming & tích hợp vào `mlv_lite` (hoặc module `craw_rec.mo` gọn nhẹ)
- Dùng `EDMAC` / `MEM1` double-buffer (`2` slot RAW đầu vào) → nén CRX phần cứng liên tục theo ngắt khung hình (`vsync` / `RAW_READY`) → đẩy vào vòng bitstream `ExMem` (`64–128 MB`) → luồng ghi `FIO` nền ghi file `.MLV` (block `VIDF` chứa trực tiếp payload CRX hoặc container `.CRM` chuẩn Canon Cinema RAW Light!).
- **Điểm cộng lớn của container `.CRM` / `.MLV`:** nếu gói header chuẩn Canon **`.CRM` (Cinema RAW Light)** thì **DaVinci Resolve / Premiere / Canon RAW Development mở trực tiếp** mà không cần tool convert!

### Bước 4 — Kết hợp với Open Gate (`3840×2560` / `6000×4000` 3:2)
- Chạy song song cùng `ogate` (`slot 0` 3:2 `6192×4120`, `24/25p`):
  - Kiểm tra tổng RAM (`ExMem` + `SRM` + heap ML) đảm bảo không đụng `mnav m7`.
  - Tối ưu tỷ lệ nén C-RAW (Lossy nhẹ 4:1 vs Lossless 2.5:1) theo tốc độ thẻ SD (UHS-I 45 MB/s vs UHS-II V60/V90).

---

## 4. Các điểm mở cần theo dõi
- **Open point Open Gate 50/60p:** giữ nguyên dữ liệu RAM thật `OGPROBE_2026-12-10_hfr50_hw.log`; cần thêm bộ đếm dòng `MvRawPro`/`ShadingItg` + timestamp `µs` nếu quay lại mở khoá `slot 6` sau này.
- **Màu ám vàng Open Gate:** đã đặt mặc định `HIVSHD bypass = OFF` trong `ogate.c` (`7dbffcb`) để kiểm chứng trên máy thật.

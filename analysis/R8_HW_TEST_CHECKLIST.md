# Hướng dẫn Test Phần Cứng R8 1.5.0 (1 lần cắm thẻ lấy đủ mọi dữ liệu)

> Áp dụng cho build: ML repo `bc0524d` · `qemu-r8` `bd8a133` (`autoexec.bin` + 24 `.mo`, `prop.mode = 2`, `ogprobe` 100% read-only an toàn).

---

## 0. Chuẩn bị trên máy tính (trước khi rút thẻ)

1. Cắm thẻ SD vào Mac → nhắn **`cài`** để chạy:
   ```bash
   ./scripts/deploy_sd.sh --probes --extra-writes
   ```
   Lệnh này tự động:
   - Copy `autoexec.bin` + đủ 24 `.mo` (có `ogate`, `ogprobe`, `ettr`, `autoexpo`, `adv_int`, `lua`…)
   - Ghi `prop.mode = 2` vào `ML/SETTINGS/magic.cfg` (giữ nguyên các setting cũ & `UIA.WAV`)
   - Bật `ogprobe.en` và xoá `OGPROBE.LOG` cũ
   - Kiểm tra SHA-256 rồi eject thẻ an toàn.

---

## 1. Thiết lập máy Canon trước khi bấm probe (RẤT QUAN TRỌNG)

1. Gạt công tắc sang **Movie mode** (chế độ quay phim, **M** hoặc **Fv**).
2. Vào **Menu Canon**:
   - **Movie rec. size** → chọn **4K 25p IPB** (170 Mbps — an toàn cho thẻ 45 MB/s).
   - **Standby: Low res.** → đặt **OFF** *(bắt buộc! Nếu để ON thì sensor chạy low-res, 10-bit & Open Gate sẽ bị lệch)*.
   - **HDR PQ settings** → **OFF**, **Canon Log settings** → **OFF** *(bắt đầu từ 8-bit)*.
   - **ISO** → đặt cố định **ISO 100** (không để Auto).

---

## 2. Chạy Probe trong ML Menu (mở bằng nút `TRASH` → tab `Debug`)

> Mọi probe dưới đây đều **tự ghi nối tiếp** vào `ML/LOGS/OGPROBE.LOG`. Chỉ cần đợi `NotifyBox` hiện xong (~2 giây) rồi bấm bước tiếp theo.

### Phần A — Chốt `CONFIG_PROP_REQUEST_CHANGE` (ở Movie mode)
1. Đang ở **Movie mode 4K 25p 8-bit**:
   - Bấm **`Debug → Prop write test (all)`**
   - *(Test 4 property an toàn: Standby `0↔1`, WB Kelvin `5200↔4800`, ISO dx `3840↔4608`, Drive `0↔1` — tự khôi phục về giá trị gốc).*

### Phần B — Lấy diff **8-bit vs 10-bit** (cho **Open Gate 10-bit** & **RAW path**)
2. **Trạng thái 1 — 4K 25p 8-bit** (HDR PQ OFF, C-Log3 OFF):
   - Bấm **`Debug → RAW path probe`**
   - Bấm **`Debug → OG 10-bit RAM probe`**
3. **Trạng thái 2 — 4K 25p HDR PQ 10-bit**:
   - Thoát ML menu → vào Menu Canon bật **HDR PQ = ON** → thoát menu Canon, đợi LiveView ổn định ~2 giây.
   - Mở ML menu → bấm **`Debug → RAW path probe`**
   - Bấm **`Debug → OG 10-bit RAM probe`**
4. **Trạng thái 3 — 4K 25p Canon Log 3 10-bit**:
   - Thoát ML menu → vào Menu Canon tắt **HDR PQ = OFF**, bật **Canon Log 3 = ON** (`Shooting` tab đỏ, trang 5/6 → `Canon Log settings` → `Canon Log: ON`) → đợi LiveView ổn định ~2 giây.
   - Mở ML menu → bấm **`Debug → RAW path probe`**
   - Bấm **`Debug → OG 10-bit RAM probe`**

### Phần C — Lấy ID cho **CRX Lossless** (giải bài toán thẻ 45 MB/s)
5. Đang ở LiveView:
   - Bấm **`Debug → CRX probe`**
   - *(Đọc bảng `CRX global *(0x2BEC4)` xem `Id` nào có `mode = 1/2` để gọi `EncIni`/`EncSet`).*

### Phần D — (Tuỳ chọn) Test **Dual ISO** + **Open Gate auto-off** + **ETTR / AutoExpo**
6. **Dual ISO probe** (nếu còn tiện):
   - Đặt **ISO 100** → bấm **`Debug → Dual ISO probe`**
   - Đổi sang **ISO 1600** → bấm **`Debug → Dual ISO probe`** lần 2.
7. **Test `ogate` tự tắt Standby Low res** (chỉ thử sau khi xong bước 1–6):
   - Bật lại Canon *Standby: Low res. = ON* → vào ML menu bật Open Gate → xem máy có tự tắt được Standby mà không báo lỗi không.
8. **Test `ettr` / `autoexpo` / `adv_int`** (tuỳ chọn):
   - Bật module tương ứng trong `Modules` → khởi động lại máy → thử chỉnh 1 bước ISO/Shutter ở M mode.

---

## 3. Kết thúc & gửi log

1. Tắt máy ảnh, rút thẻ SD cắm vào Mac.
2. Nhắn **`đọc log`** → mình sẽ đọc `ML/LOGS/OGPROBE.LOG`, `ML/LOGS/R8DIAG.LOG` và kiểm tra `CRASH*.LOG`, backup vào `analysis/`, rồi chốt luôn code cho:
   - **Open Gate 10-bit** (từ diff Phần B)
   - **CRX Lossless 1-frame test** (từ `Id` Phần C)
   - **ETTR / AutoExpo / `ogate` auto-off** (từ Phần A & D).

> **Xử lý sự cố (nếu chẳng may treo máy):** Tháo pin 5 giây rồi lắp lại. Nếu treo lúc boot, cắm thẻ vào Mac sửa `ML/SETTINGS/magic.cfg` đổi `prop.mode = 2` thành `prop.mode = 0`.

# Plan Thực Thi Cho DeepSeek — Giả Lập EVF Thật (Firmware R8 `1.5.0`) + Vẽ Thân Máy Canon EOS R8 Trên Web GUI

> **Mục tiêu:**
> 1. **Phần 1 (Firmware EVF thật):** Tìm đúng cơ chế chuyển **LCD ↔ EVF** (cảm biến mắt / display output) trong `gang100.bin` (`1.5.0`), nối vào phím `V` (`0x2F`) của QEMU `r8.c` để test thật xem Canon GUI + Magic Lantern (`XCM[2]`, XPan, `fsgui`) có chuyển mượt LCD ↔ EVF mà không `ASSERT` hay vỡ layout không.
> 2. **Phần 2 (Vẽ thân máy Canon EOS R8 chuẩn trên Web GUI):** Nâng cấp giao diện [scripts/r8_gui.py](scripts/r8_gui.py) vẽ đúng hình dáng mặt sau **Canon EOS R8** (gù EVF + eyecup cao su ở đỉnh giữa, báng cầm phải, đầy đủ nút cứng đặt đúng vị trí thật của R8, click thẳng vào **ống ngắm EVF** ở đỉnh máy để đưa mắt vào/ra gọi lệnh chuyển EVF thật của Phần 1).

---

## 0. Luật Thép Bắt Buộc (Đọc `.dsh/skills/r8-qemu-ml/SKILL.md` trước khi chạy)

1. **KHÔNG dùng Python regex để sửa `r8.c`** — luôn dùng tool `read` rồi `edit`, sau đó build bằng:
   ```bash
   export PATH="/Users/tungdl/Documents/qemu-r8/.mesonvenv/bin:/opt/homebrew/bin:$PATH"
   ninja -C /Users/tungdl/Documents/qemu-r8/qemu-eos-master/build qemu-system-arm
   ```
   Bắt buộc `0` lỗi, `0` warning mới.
2. **KHÔNG chạm `R8_NO_GRAB=1` trong `ui/cocoa.m`**, **KHÔNG phá crop `720×480` `(152, 30)`** trong `r8_gfx_refresh()`.
3. **KHÔNG lưu ảnh debug vào `analysis/`** — mọi `.ppm`/`.png` test đặt trong `/tmp/`.
4. **KHÔNG để sót tiến trình `qemu-system-arm` chạy ngầm** — kiểm tra `ps aux | grep -c '[q]emu-system-arm'` sau mỗi test.
5. **KHÔNG dùng `stdout=subprocess.PIPE`** khi chạy QEMU từ Python.
6. **KHÔNG sửa `sd_card/ML/SETTINGS/MAGIC.CFG`**, không chép `fsgui.mo` vào `sd_card/` gốc.
7. **KHÔNG tự ý `git commit` / `git push`**.
8. **Bắt buộc giữ `./scripts/test_r8_suite.sh` đạt `PASS=7 FAIL=0`** sau khi hoàn thành.

---

## 1. Phần 1 — Reverse & Giả Lập EVF Thật Trên `gang100.bin` (`1.5.0`)

### Bước 1.1 — Quét ROM `gang100.bin` tìm đường chuyển LCD ↔ EVF (Read-Only)
Chạy script Python đọc `qemu_model/flash/gang100.bin` (base `0xE0000000`):
1. Tìm các chuỗi liên quan EVF / Eye Sensor / Display switch:
   - `EvfOut`, `ChangeDisplay`, `DispDev`, `EyeSensor`, `Proximity`, `EVF_STATE`, `LCD_OUT`, `SetDisplayDevice`, `PROP_LV_OUTPUT_DEVICE`, `VMIX_ChangeOutput`.
2. Kiểm tra các property liên quan trong `ml_build_r8_150/src/property.h` và đếm số ref trong `gang100.bin`:
   - `PROP_LV_OUTPUT_DEVICE` (tìm ID trong `property.h`, vd `0x80050001` / `0x80050003` / `0x8004xxxx`)
   - `PROP_DISPLAY_SENSOR` / `PROP_DISPSENSOR_CTRL` / `PROP_HDMI_CHANGE`
3. Tìm event GUI `GMT_GUICMD_*` / `BGMT_*` cho cảm biến mắt (eye sensor near/far) hoặc nút chuyển màn hình:
   - Kiểm tra bảng event của `GuiMainTask` (`0xE0474644`) và `LiveViewApp` xem event nào kích hoạt chuyển `LCD ↔ EVF`.
4. Kiểm tra xem trong `gang100.bin`, chế độ EVF dùng kích thước `XCM` / `VRAM` bao nhiêu (vd `1024×768` hay `900×600` hay `720×480`), và `ml_build_r8_150/src/compositor.c` + `bmp.c` xử lý khi `XCM` đổi kích thước thế nào.

**Tiêu chí dừng Bước 1.1:**
- Có bảng rõ ràng: **tên hàm / property ID / event code / địa chỉ ROM** tìm được trên `gang100.bin`.
- Nếu cơ chế EVF trên R8 `1.5.0` cần phần cứng cảm biến/display controller riêng không có trong `r8.c` (vd không chuyển được chỉ bằng 1 event/property) → **báo cáo trung thực lý do kỹ thuật** và mô phỏng đúng phần chuyển được (vd đổi `PROP_LV_OUTPUT_DEVICE` hoặc `LV_OVERLAYS_MODE` + log rõ).

### Bước 1.2 — Nối phím `V` (`0x2F`) trong `r8.c` để chuyển LCD ↔ EVF (Nếu Bước 1.1 tìm ra event/property sạch)
1. Đọc `qemu-eos-master/hw/arm/r8.c` quanh `mlmap__[]` (dòng `7055..7085`).
2. Thêm xử lý riêng cho scancode `0x2F` (`V` — phím `sendkey v` từ Web GUI):
   - Gửi đúng event cảm biến mắt / lệnh chuyển `LCD ↔ EVF` tìm được ở Bước 1.1 (hoặc cập nhật property/state tương ứng) và in log `[r8] EVF_TOGGLE: mode=%s (cmd=0x%02x)`.
   - Đảm bảo **không ảnh hưởng** bất kỳ phím hay đường chạy nào khi không bấm `V`.
3. Build lại `qemu-system-arm` bằng `ninja` → xác nhận `0` error, `0` warning mới.

### Bước 1.3 — Verify EVF Toggle Trên QEMU
1. Chạy `ml-menu` với `R8_AUTO_BTN` hoặc gửi `sendkey v` qua monitor socket sau khi `ml_started == 1` (`>= 12s`).
2. Dump 2 ảnh vào `/tmp/evf_before.ppm` và `/tmp/evf_after.ppm`, convert sang PNG trong `/tmp/`, kiểm tra bằng `read_image`:
   - `ASSERT=0`
   - Ghi rõ thay đổi thực tế của `XCM[0]` / `XCM[2]` / `LV_OVERLAYS_MODE` / độ phân giải khi bấm `V`.
3. Chạy `./scripts/test_r8_suite.sh` → bắt buộc **`PASS=7 FAIL=0`**.

---

## 2. Phần 2 — Vẽ Thân Máy Canon EOS R8 Chuẩn Trên Web GUI (`scripts/r8_gui.py`)

**Mục tiêu:** Thay layout khung chữ nhật hiện tại trong `scripts/r8_gui.py` bằng **bản vẽ mặt sau máy ảnh Canon EOS R8 thật** (HTML/CSS + SVG sắc nét, hoàn toàn self-contained, không cần thư viện ngoài, **0% lock chuột**).

### Bố cục mặt sau Canon EOS R8 cần vẽ đúng vị trí thật
```
                     ╭───────────────────────╮
                     │   [  EVF EYECUP 👁 ]   │  <-- Click trực tiếp để bật/tắt EVF thật (sendkey v)
        ┌────────────┴───────────────────────┴────────────┐
        │ [MENU] [RATE]      Canon EOS R8    [●REC] [DIAL]│  <-- Vai trên máy ảnh
  ┌─────┴─────────────────────────────────────────────────┴─────┐
  │                                                   [AF-ON][★]│  <-- Báng cầm phải (thumb grip)
  │    ┌─────────────────────────────────────────┐    [Q] [INFO]│
  │    │                                         │              │
  │    │         720×480 LIVE LCD SCREEN         │      [▲]     │
  │    │       (chuyển tối khi EVF đang bật      │   [◄][SET][►]│  <-- D-Pad + SET + Rear Dial
  │    │        hoặc hiện ngay trong EVF!)       │      [▼]     │
  │    │                                         │              │
  │    └─────────────────────────────────────────┘   [▶]  [🗑ML]│  <-- PLAY & TRASH (Mở ML)
  │                    Canon                                    │
  └─────────────────────────────────────────────────────────────┘
```

### Yêu cầu kỹ thuật cụ thể cho `scripts/r8_gui.py`
1. **Thân máy R8 chân thực:**
   - Vỏ magie đen nhám (`radial-gradient` + viền vát bo góc kiểu R8), có **gù EVF nhô lên ở giữa đỉnh máy** với viền eyecup cao su.
   - Báng cầm tay phải bo tròn, có **vân cao su (grip texture)** nhẹ và phần lồi kê ngón cái.
   - Các nút bấm đặt đúng vị trí công thái học của R8, có hiệu ứng nhấn lún (`active` / `pressed`) và tooltip hiện phím tắt:
     - **Gù EVF (click được):** bật/tắt **EVF Mode** (gửi `sendkey v` vào QEMU nếu Phần 1 hỗ trợ + chuyển luồng video lên khung ngắm EVF / kính ngắm lớn để soi dễ!).
     - **Vai trái:** `MENU` (`esc`), `OV/DISP` (`o`), `Canon Menu` (`m`), `Canon LV` (`l`).
     - **Vai phải:** `● REC` (`r`), `HALF` (`h`), `MAIN DIAL ◄ / ►` (`bracket_left` / `bracket_right`), `🔍 +` (`z`).
     - **Cụm tay phải:** `Q` (`q`), `INFO` (`i`), `WHEEL ▲ / ▼` (`equal` / `minus`), **D-Pad (`▲ ▼ ◄ ►`) + `SET` (`ret`)**, `▶ PLAY` (`p`), **`🗑 TRASH (ML)`** (`t`).
2. **Giữ nguyên các tính năng đã chạy tốt:**
   - `hold_ms = 350` cho 4 phím mũi tên (`up`/`down`/`left`/`right`) để không bị `0x76` ghi đè.
   - **Status Bar trực tiếp** (`LCD / EVF`, giai đoạn boot/chạy, `Last key`, `PID`, `FPS`, `Uptime`, `ASSERT=0`).
   - **Restart & Mode Switch** (`ml-menu`, `fsgui`, `lv`, `menu`, `olc`) hoạt động sạch, tự reconnect `/stream.mjpg?t=...`, không để sót tiến trình `qemu-system-arm`.
   - Khung log trực tiếp thu gọn bên dưới + nút `📷 Screenshot`.
3. **Verify giao diện & chức năng:**
   - Khởi động `r8_gui.py` trên cổng test (vd `8789`), kiểm tra `/`, `/api/status`, `/api/key` (`t`, `ret`, `down`, `v`), `/api/mode` (Restart đổi PID sạch), và kiểm tra tắt server xong `ps aux | grep -c '[q]emu-system-arm'` phải bằng `0` (không tính server cũ nếu đang chạy).
   - Mở thử 1 lần để xác nhận HTML/CSS không lỗi syntax JS.

---

## 3. Tiêu Chí Hoàn Thành (Definition of Done)

1. **Phần 1:** Kết quả RE EVF trên `gang100.bin` ghi vào `analysis/R8_150_AUDIT.md` (kèm địa chỉ ROM, event/property ID, và kết luận trung thực). Nếu nối vào `r8.c` → build `0` error/warning + verify chuyển EVF với `ASSERT=0`.
2. **Phần 2:** `scripts/r8_gui.py` vẽ thân máy Canon EOS R8 đẹp, đầy đủ nút cứng bấm được, gù EVF click được, không lock chuột, Restart & Status Bar hoạt động mượt.
3. **Regression Gate:** `./scripts/test_r8_suite.sh` đạt **`PASS=7 FAIL=0`**, không có file ảnh rác trong `analysis/`, không có tiến trình QEMU zombie.

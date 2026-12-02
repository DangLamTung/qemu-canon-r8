# Runbook Cho DeepSeek — Research Native XPan `2.71:1` (Kiểu `canon-r5-mod`) + Chuẩn Hóa Bộ Chuyển Đổi `.pf3 → .BIN` Cho Canon EOS R8 (`1.5.0`)

> **Mục tiêu của phiên DeepSeek này (100% Read-Only Research + Tooling, KHÔNG đụng `r8.c` / `cpu-exec.c` / `sd_card/`):**
> 1. **Task 1 (Trọng tâm — Native XPan `2.71:1` trên `gang100.bin` `1.5.0`):** Tìm chính xác **toàn bộ bảng Aspect Ratio (`3:2`, `1.6x`, `1:1`, `4:3`, `16:9`)** trong `qemu_model/flash/gang100.bin` (base `0xE0000000`) gồm:
>    - Bảng **LiveView Display Mask (LCD & EVF)** mà Zico vẽ DƯỚI control Canon.
>    - Bảng **JPEG / RAW Crop Size** (`6000×4000`, `3744×2496`, `4000×4000`, `5328×4000`, `6000×3368`…).
>    - Property ID **`PROP_ASPECT_RATIO`** (hoặc `PROP_CROPPING_INFO`) và các hàm xử lý/validation.
>    - Thiết kế chính xác **1-page (4 KB) MMU ROM patch** biến slot `16:9` (hoặc `1:1`) thành **XPan `2.71:1` (`65:24`, `6000×2216`)** khít 100% cả LCD và EVF.
> 2. **Task 2 (Phân tích cấu trúc `.pf3` & viết sẵn tool `scripts/pf3_to_r8bin.py`):**
>    - Kiểm chứng cấu trúc nhị phân của file **Canon Picture Style `.pf3`** (header, magic, name, tone curve, 6-color HSL, specific color tables) và đối chiếu với `PTP_SetPictureStylePCFlavorParam` (`0xE048E41E` trong `gang100.bin` — đã biết gửi `buf+8`, `len-8` vào `0x04010001`).
>    - Viết `scripts/pf3_to_r8bin.py` có 2 mode:
>      - `--inspect <file.pf3>`: giải mã & in toàn bộ cấu trúc header/offset/size/checksum của file `.pf3`.
>      - `--diff <file.pf3> <FLAVOR1.BIN>`: tự động so từng byte giữa file `.pf3` gốc và file `ML/LOGS/FLAVOR1.BIN` dump từ máy R8 thật để chốt 100% header/offset ngay khi anh chụp dump xong.
>      - `--convert <file.pf3> -o <out.BIN>`: xuất `.BIN` (có test unit offline `PASS`).
> 3. **Task 3 (Thiết kế kiến trúc Film Shelf 1-chạm không qua ML Menu clunky):**
>    - Đọc `ml_build_r8_150/modules/fsgui/fsgui.c` + `src/gui.c` để viết thiết kế ngắn (chưa sửa code ML) cho phương án bấm 1 nút cứng (vd `RATE` hoặc `TRASH`) mở **thẳng Film Shelf (`fsgui`)** bỏ qua ML Menu 8 tab.

---

## 0. Luật Thép Bắt Buộc (Đọc `.dsh/skills/r8-qemu-ml/SKILL.md` trước khi chạy)

1. **KHÔNG sửa** `qemu-eos-master/hw/arm/r8.c`, `cpu-exec.c`, `ml_build_r8_150/src/*`, `ml_build_r8_150/platform/R8.150/*`, hay `sd_card/*`. Phiên này là **Research + Tooling độc lập**.
2. **Mọi khẳng định địa chỉ ROM phải có bằng chứng disassembly / hex dump trực tiếp từ `gang100.bin`** (base `0xE0000000`). Nếu tìm không thấy hoặc có nhiều ứng viên → **ghi trung thực từng ứng viên và lý do**, tuyệt đối KHÔNG bịa.
3. **Mọi file tạm (`.bin`, `.ppm`, `.png`) đặt trong `/tmp/`**, không xả rác vào `analysis/`.
4. **KHÔNG để sót tiến trình `qemu-system-arm`** (`ps aux | grep -c '[q]emu-system-arm'`).
5. **KHÔNG tự ý `git commit` / `git push`**.
6. **Cổng dừng:** Nếu có chạy QEMU kiểm chứng thì kết thúc bằng `./scripts/test_r8_suite.sh` đạt **`PASS=7 FAIL=0`**.

---

## 1. Task 1 — Reverse Bảng Aspect Ratio & Display Mask Trên `gang100.bin` (`1.5.0`)

### Bước 1.1 — Tìm `PROP_ASPECT_RATIO` & chuỗi Aspect / Crop Mask trong `gang100.bin`
Chạy Python quét `qemu_model/flash/gang100.bin` (`base = 0xE0000000`):
1. Tìm chuỗi liên quan:
   - `Aspect`, `ASPECT`, `CropMask`, `MaskLine`, `MultiAspect`, `StillCrop`, `16:9`, `4:3`, `1:1`, `1.6x`, `Trimming`, `FrameMask`, `LiveViewMask`.
2. Quét bảng giá trị kích thước chuẩn của **Canon EOS R8 (cảm biến 24.2 MP = `6000 × 4000`)** dưới dạng cặp `uint16_t` (`<HH`) và `uint32_t` (`<II`) liên tiếp trong toàn ROM 64 MB:
   - `3:2` Full: `(6000, 4000)` (`0x1770, 0x0FA0`)
   - `1.6x` APS-C: `(3744, 2496)` (`0x0EA0, 0x09C0`) hoặc `(3728, 2480)`
   - `1:1`: `(4000, 4000)` (`0x0FA0, 0x0FA0`)
   - `4:3`: `(5328, 4000)` (`0x14D0, 0x0FA0`)
   - `16:9`: `(6000, 3368)` (`0x1770, 0x0D28`) hoặc `(6000, 3376)` (`0x1770, 0x0D30`)
3. Quét **bảng tỷ lệ hiển thị LiveView** (tỷ lệ `900×600`, `720×480`, `1024×768`, `1920×1080`, `600×600`, `800×600`, `900×506`, `1024×576`…) dưới dạng `<HH` và `<II`, và tìm các cặp tỷ số `(3, 2)`, `(1, 1)`, `(4, 3)`, `(16, 9)` đứng gần nhau trong cùng một bảng struct!
4. Kiểm tra trong `ml_build_r8_150/src/property.h` các property liên quan Aspect Ratio (vd `PROP_ASPECT_RATIO`, `PROP_STILL_CROP`, `0x800000xx`, `0x0205xxxx`) và đếm số ref trong `gang100.bin`.

### Bước 1.2 — Disassemble hàm vẽ Mask LiveView (LCD + EVF) & hàm tính Crop Size
Từ các bảng/chuỗi tìm được ở Bước 1.1:
1. Tìm **tất cả tham chiếu (ADR / literal pool)** tới các bảng đó trong `gang100.bin`.
2. Disassemble bằng `arm-none-eabi-objdump -D -b binary -m arm -M force-thumb --adjust-vma=...` để xác nhận:
   - **Bảng 1 (Display Mask — quan trọng nhất cho XPan):** Canon truyền tọa độ mask (`x, y, w, h` hoặc `top, bottom, left, right`) vào **Zico / `XCM` / `Ximr` / `DispMask`** như thế nào?
   - **Kiểm tra đặc biệt cho EVF:** Canon có dùng **chung 1 bảng tỷ số (vd `16:9`)** rồi tự tính ra tọa độ cho cả **LCD (`900×600`) lẫn EVF (`1024×768`)**, hay có **2 bảng riêng** (1 cho LCD, 1 cho EVF)?
   - **Bảng 2 (Capture / JPEG / RAW Crop):** Nếu chỉ sửa **Bảng 1** thì ảnh RAW vẫn giữ nguyên `6000×4000` (crop khung ngắm cực đẹp); nếu sửa cả **Bảng 2** thì JPEG/EXIF cắt luôn thành `6000×2216` (`2.71:1`). Xác định rõ xem Canon có kiểm tra `ASSERT` kích thước bội số 8/16/32 (`2216 % 8 == 0`, `2208 % 16 == 0`, `2208 % 32 == 0`) ở Bảng 2 không!

### Bước 1.3 — Lập Bản Thiết Kế Patch 1-Trang MMU (4 KB) Cho Native XPan `2.71:1`
Ghi đầy đủ vào **`analysis/R8_NATIVE_XPAN_RESEARCH.md`**:
- Bảng tổng hợp toàn bộ địa chỉ ROM (căn trang 4 KB: `addr & ~0xFFF`) cần patch để biến slot **`16:9`** (hoặc **`1:1`**) thành **XPan `2.71:1`** (`6000 × 2208` hoặc `6000 × 2216`, tỷ lệ `2.717:1` / `2.708:1` — bội số 16/32 an toàn cho codec JPEG/DIGIC X).
- Đánh giá rõ:
  1. Cần remap bao nhiêu trang 4 KB?
  2. Có ảnh hưởng gì đến quay video hoặc chụp liên tiếp không?
  3. So sánh độ an toàn giữa **chỉ patch LiveView Mask** (an toàn nhất, RAW giữ nguyên 3:2) vs **patch cả Capture Crop**.

---

## 2. Task 2 — Phân Tích Format `.pf3` & Viết Tool `scripts/pf3_to_r8bin.py`

### Bước 2.1 — Đối chiếu `PTP_SetPictureStylePCFlavorParam` (`0xE048E41E`) với định dạng `.pf3`
1. Đọc lại phần đã reverse trong `analysis/PF3_FILM_PLAN.md` về `PTP_SetPictureStylePCFlavorParam` (`0xE048E41E..0xE048E494`) và kiểm tra thêm consumer của `0x04010001` (`PROP_PC_FLAVOR1_PARAM`) trong `gang100.bin` (xem các hàm đọc `0x04010001` ở `0xE06D2E34` hoặc quanh đó có đọc magic/version/length tại offset cố định nào không — ví dụ `"PF3 "` hoặc `0x00000003` hoặc tên Picture Style ASCII tại offset nào).
2. Ghi rõ những trường nào **đã chứng minh từ ROM `gang100.bin`** và những trường nào **phải chờ `ML/LOGS/FLAVOR1.BIN` từ máy R8 thật**.

### Bước 2.2 — Viết `scripts/pf3_to_r8bin.py`
Tạo `scripts/pf3_to_r8bin.py` (Python 3 thuần stdlib, executable `chmod +x`):
- `python3 scripts/pf3_to_r8bin.py inspect <file.pf3>` — phân tích & in thông tin header, dung lượng, các chuỗi ASCII (tên Picture Style, base style), checksum/hash SHA-256.
- `python3 scripts/pf3_to_r8bin.py diff <file.pf3> <FLAVOR1.BIN>` — so khớp tự động giữa file `.pf3` gốc và file `ML/LOGS/FLAVOR1.BIN` dump từ R8 thật:
  - Tìm tự động xem `FLAVOR1.BIN` có phải là `pf3[offset : offset+len]` (hoặc có thêm header prefix `N` byte) không.
  - Báo cáo chính xác `match_offset`, `prefix_bytes`, `suffix_bytes`, và tỷ lệ byte khớp (`%`).
- `python3 scripts/pf3_to_r8bin.py convert <file.pf3> -o <out.BIN> [--strip N]` — xuất file `.BIN` sẵn sàng chép vào `ML/FILM/`, mặc định cắt header theo kết quả đã xác nhận (mặc định `strip=0` hoặc tham số `--strip`, kèm cảnh báo rõ nếu chưa đối chiếu với `FLAVOR1.BIN`).
- `python3 scripts/pf3_to_r8bin.py self-test` — chạy test offline tự kiểm chứng `inspect`, `diff`, `convert` trên fixture trong `/tmp/` và in `ALL PASS`.

---

## 3. Task 3 — Thiết Kế Kiến Trúc Film Shelf 1-Chạm (Bỏ Qua ML Menu Clunky)

Đọc `ml_build_r8_150/modules/fsgui/fsgui.c` và `ml_build_r8_150/src/menu.c` (chỉ đọc, chưa sửa code), ghi vào cuối `analysis/R8_NATIVE_XPAN_AND_PF3_PLAN.md` (hoặc `analysis/R8_NATIVE_XPAN_RESEARCH.md`):
- Cách gắn 1 nút vật lý trên R8 (ví dụ bấm **`TRASH`** hoặc **`RATE` / `PLAY` giữ lâu**) mở **thẳng `fsgui` Film Shelf** mà **không** cần mở ML Menu 8 tab (vẫn giữ cách mở ML Menu khi cần, vd bấm `TRASH` lần 2 hoặc giữ `SET+TRASH`).
- Cách kết hợp sạch giữa **Native XPan `2.71:1`** (Task 1) + **Film Shelf 1-chạm + WB Shift (`PROP_WBS_BA/GM`)** (Task 2) sao cho máy R8 mượt 120 fps, không còn task `zebra` vẽ đè `XCM[2]` liên tục.

---

## 4. Tiêu Chí Hoàn Thành (Definition of Done)

1. **`analysis/R8_NATIVE_XPAN_RESEARCH.md`**: đầy đủ bảng địa chỉ ROM `gang100.bin` (`1.5.0`) cho Aspect Ratio Display Mask (LCD + EVF) và Capture Crop, kèm disassembly kiểm chứng và bản thiết kế 1-page MMU patch XPan `2.71:1`.
2. **`scripts/pf3_to_r8bin.py`**: chạy `python3 scripts/pf3_to_r8bin.py self-test` đạt **`ALL PASS`**.
3. **Không sửa bất kỳ file `.c/.h/.S` nào** (`git status --porcelain | grep -E "\.(c|h|S)$"` rỗng hoặc giữ nguyên các sửa cũ trước phiên này).
4. **Không có ảnh/file rác trong `analysis/`**, không có tiến trình `qemu-system-arm` zombie mới sinh ra.

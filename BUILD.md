# Build & chạy QEMU Canon EOS R8

Repo này chứa **QEMU 6.1.93 fork (`qemu-eos-master`) + machine model `canon-r8`**
để chạy firmware Canon EOS R8 1.5.0 (`gang100.bin`).

---

## 1. Yêu cầu

### Windows (MSYS2) — cấu hình đã dùng để phát triển

```bash
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-pkgconf \
  mingw-w64-x86_64-glib2 mingw-w64-x86_64-pixman \
  mingw-w64-x86_64-python meson ninja make diffutils
```

### Linux (Debian/Ubuntu)

```bash
sudo apt install build-essential ninja-build pkg-config \
  libglib2.0-dev libpixman-1-dev python3 python3-venv
```

---

## 2. Lấy QEMU base và áp machine model

Repo này **không chứa toàn bộ source QEMU** (130 MB). Chỉ chứa **5 file cần thiết**
để thêm machine `canon-r8` vào QEMU base.

### 2.1. Clone QEMU base

```bash
git clone https://github.com/reticulatedpines/qemu-eos.git qemu-eos-master
cd qemu-eos-master
```

(QEMU 6.1.93, đúng bản đã dùng để phát triển.)

### 2.2. Copy 5 file từ repo này vào

```bash
# chạy từ thư mục gốc của repo này
cp qemu-eos-master/hw/arm/r8.c                       <qemu-base>/hw/arm/
cp qemu-eos-master/hw/arm/meson.build                <qemu-base>/hw/arm/
cp qemu-eos-master/hw/arm/Kconfig                    <qemu-base>/hw/arm/
cp qemu-eos-master/configs/devices/arm-softmmu/default.mak <qemu-base>/configs/devices/arm-softmmu/
cp qemu-eos-master/accel/tcg/cpu-exec.c              <qemu-base>/accel/tcg/
```

> `default.mak` chỉ cần thêm dòng `CONFIG_CANON_R8=y` nếu bản base chưa có.

### 2.3. Build

```bash
cd <qemu-base>
mkdir -p build && cd build

# Windows (MSYS2 mingw64)
../configure --target-list=arm-softmmu --cross-prefix= --disable-werror

# Linux
../configure --target-list=arm-softmmu --disable-werror

ninja qemu-system-arm
```

Kết quả: `build/qemu-system-arm.exe` (Windows) hoặc `build/qemu-system-arm` (Linux).

> Machine `canon-r8` được bật qua `configs/devices/arm-softmmu/default.mak`
> (`CONFIG_CANON_R8=y`) và đăng ký trong `hw/arm/meson.build`.


---

## 3. Chuẩn bị firmware

Firmware **không có trong repo** (bản quyền Canon). Bạn cần tự dump từ máy ảnh,
hoặc dùng bản backup sẵn có.

Đặt file vào:

```
qemu_model/flash/gang100.bin     ← 64 MB, ROM0 (map tại 0xE0000000)
qemu_model/flash/gang200.bin     ← 32 MB, ROM1 (map tại 0xF0000000)
```

Trong code, QEMU nạp:
- `gang100.bin` → `0xE0000000` (64 MB)
- `gang200.bin` → `0xF0000000` (32 MB)

Đường dẫn được tìm tương đối từ thư mục chạy — nên **chạy QEMU từ
`qemu_model/flash/`** hoặc copy hai file này cạnh binary.

---

## 4. Chạy

### Boot cơ bản

```bash
cd qemu_model/flash

R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_SEED_XCM=1 \
R8_HWTIMER=1 R8_INTC_TICK=32 R8_INTC_TICK_MS=10 \
R8_A000_ID=27 R8_MEMIF_MASK=1 \
../../qemu-eos-master/build/qemu-system-arm -M canon-r8 -m 1G \
  -display none -vnc :99
```

Xem màn hình qua VNC tại `localhost:5999`, hoặc đổi `-vnc :99` thành
`-display gtk` / `-display sdl` để xem trực tiếp.

### Chạy kèm Magic Lantern và xuất ảnh framebuffer

```bash
cd qemu_model/flash

R8_FIO_EMU=1 R8_FONTS_REAL=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 \
R8_SEED_XCM=1 R8_IDXFB=1 R8_DUMPFB=1 R8_FB_STRIDE_WORDS=900 \
R8_HWTIMER=1 R8_INTC_TICK=32 R8_INTC_TICK_MS=10 \
R8_A000_ID=27 R8_MEMIF_MASK=1 \
R8_ML_BIN=../../build_R8_150_helloworld/autoexec_new.bin \
../../qemu-eos-master/build/qemu-system-arm -M canon-r8 -m 1G \
  -display none -vnc :99
```

Kết quả: `analysis/frame_final.png` — ML vẽ **"Hello, World!"** và
`firmware signature = 0x65478373`.

---

## 5. Biến môi trường

### Hiển thị / framebuffer

| Biến | Tác dụng |
|---|---|
| `R8_IDXFB=1` | Đọc buffer indexed `0x03400000` (pitch 960) → ARGB `0x03100000` |
| `R8_DUMPFB=1` | Xuất `analysis/frame_ml.ppm` tại frame 700 |
| `R8_FB_STRIDE_WORDS=900` | Stride framebuffer ARGB |
| `R8_SEED_XCM=1` | Cấp XCM + MARV để firmware thấy VRAM |
| `R8_TESTFB=1` | Vẽ 8 thanh màu SMPTE để kiểm chứng pipeline hiển thị |

### ML / FIO

| Biến | Tác dụng |
|---|---|
| `R8_FIO_EMU=1` | Giả lập 5 hàm FIO, phục vụ `analysis/mini.rbf` |
| `R8_FONTS_REAL=1` | Không stub `_load_fonts` (để ML nạp font thật) |
| `R8_STUB_FONTS=1` | Bật khối patch muộn (VRAMFIX, MLCARD…) |
| `R8_ML_BIN=<path>` | Nạp Magic Lantern (`autoexec_new.bin`) |

### Debug / đo đạc

| Biến | Tác dụng |
|---|---|
| `R8_PCRING=1` | Vòng đếm PC, dump định kỳ |
| `R8_IDLECNT=1` | Đếm số lần vào `wfi` |
| `R8_SEMDBG=1` | Log `take_semaphore` / `give_semaphore` |
| `R8_PROPDBG=1` | Log các hàm property |
| `R8_STUBLOG=1` | Log truy cập MMIO qua stub |
| `R8_GUIDBG=1`, `R8_GUIWATCH=1` | Theo dõi đối tượng GUI tại `0x4ED8` |
| `R8_GUIINIT=1` | Log nhánh quyết định khởi tạo GUI |
| `R8_STUBTRACE=1` | Log stub `gui_boot` và `queue_create` |
| `R8_KICK=1` | Đánh thức CPU bằng `CPU_INTERRUPT_HARD` |
| `R8_NO_HALT=1` | Bỏ chặn `cpu_handle_halt` |
| `R8_LATE_GUI=<addr>` | Vá lệnh tại `0xE0276478` thành `BL <addr>` |
| `R8_GUI_TARGET=<addr>` | Đích cho stub `R8_STUB_GUI` tại `0xE0100562` |
| `R8_GUIFORCE=1` | Vá `cbz` tại `0xE04748A0` để ép nhánh init GUI |

**Quan trọng**: hook trong QEMU chỉ chạy ở **ranh giới translation-block**.
Muốn bắt từng lệnh phải thêm `-singlestep`.

---

## 6. Cấu trúc repo

```
FINDINGS.md                  ← tổng hợp toàn bộ kết quả đo đạc
BUILD.md                     ← file này
qemu-eos-master/             ← CHỈ 5 file cần copy vào QEMU base
  hw/arm/r8.c                ← toàn bộ machine model (135 KB, nhiều env knob)
  hw/arm/meson.build         ← đăng ký build
  hw/arm/Kconfig             ← config CANON_R8
  configs/devices/arm-softmmu/default.mak  ← CONFIG_CANON_R8=y
  accel/tcg/cpu-exec.c       ← hook debug (PCRING, IDLEJUMP, LATE_GUI…)
analysis/                    ← script đo, ảnh, font, stub assembly
  mini.rbf                   ← font RBF 971 byte (header 116)
  fio_inline.S               ← stub FIO 172 byte
  gui_boot.S                 ← stub tạo queue + gọi GUI init
  frame_final.png            ← bằng chứng ML "Hello, World!"
```

---

## 7. Tình trạng

| Hạng mục | Trạng thái |
|---|---|
| QEMU boot firmware R8 | ✅ |
| Magic Lantern nạp và chạy | ✅ |
| ML vẽ "Hello, World!" | ✅ |
| Canon menu (GUI gốc) | ❌ — xem `FINDINGS.md` mục 2 |

Chi tiết đầy đủ về những gì đã đo, địa chỉ hàm, giả thuyết bị bác bỏ:
xem **`FINDINGS.md`**.

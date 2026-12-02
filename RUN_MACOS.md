# Chạy QEMU Canon EOS R8 trên macOS (Apple Silicon)

Bản dựng đã hoàn tất trên máy này:

```
qemu-eos-master/build/qemu-system-arm      # QEMU 6.1.93, arm64
$ ./qemu-system-arm -M help | grep canon-r8
canon-r8    Canon EOS R8 (DIGIC X, dual Cortex-A9)
```

## 1. Chạy nhanh

```bash
# 1) đặt firmware (xem mục 3)
# 2) boot firmware, xem qua VNC tại vnc://127.0.0.1:5999
./scripts/run_r8.sh

# hoặc cửa sổ Cocoa trực tiếp trên Mac
R8_DISPLAY=cocoa ./scripts/run_r8.sh

# boot + Magic Lantern, xuất framebuffer ra analysis/frame_ml_run.png
./scripts/run_r8_ml.sh
```

Mặc định `run_r8.sh` bật đúng bộ biến trong `BUILD.md` mục 4
(`R8_STUB_FONTS`, `R8_STUB_DBG`, `R8_SEED_XCM`, `R8_HWTIMER`,
`R8_INTC_TICK=32`, `R8_INTC_TICK_MS=10`, `R8_A000_ID=27`, `R8_MEMIF_MASK=1`).
Mọi biến đều override được từ môi trường, tham số thêm được chuyển thẳng cho QEMU:

```bash
./scripts/run_r8.sh -singlestep -d unimp,guest_errors -D /tmp/r8.log
```

## 2. Build lại từ đầu

```bash
./scripts/bootstrap_macos.sh          # idempotent
./scripts/bootstrap_macos.sh --clean  # xoá build/ rồi build lại
```

`bootstrap_macos.sh` xử lý 3 chỗ fork `qemu-eos` không build được "trần" trên macOS:

| Vấn đề | Cách xử lý trong script |
|---|---|
| QEMU 6.1 cần meson < 1.x, máy chỉ có Python 3.14 (không còn `distutils`) | venv `.mesonvenv/` với `meson==0.63.3` + `setuptools` |
| Thiếu submodule `dtc`/`libfdt` nhưng `arm-softmmu` bắt buộc có fdt | tự build `libfdt.a` từ dtc 1.7.0 vào `third_party/dtc-install/` + tạo `libfdt.pc` |
| `pc-bios/` thiếu vài blob nhị phân (repo không kèm) | tạo file placeholder rỗng cho các blob ARM không dùng |

Ngoài ra repo commit các script ở mode 644 nên `configure` không chạy được —
script `chmod +x` cho `configure`, `scripts/git-submodule.sh`, `tests/tcg/configure.sh`.

## 3. Firmware (bắt buộc phải tự cung cấp)

Firmware Canon **không có trong repo** (bản quyền). QEMU cần:

```
qemu_model/flash/gang100.bin   64 MB  → ROM0 @ 0xE0000000
qemu_model/flash/gang200.bin   32 MB  → ROM1 @ 0xF0000000
```

Trên máy này đã lấy bản dump có sẵn ở
`~/Documents/Tornado/tornado-eos-research/rom_out/` (`rom0.bin` 64 MB, `rom1.bin` 32 MB):

```bash
./scripts/prepare_flash.sh ~/Documents/Tornado/tornado-eos-research/rom_out/rom0.bin \
                           ~/Documents/Tornado/tornado-eos-research/rom_out/rom1.bin
```

Đã kiểm tra dump khớp hằng số của machine model:

| Kiểm tra | Kết quả |
|---|---|
| Byte đầu boot00 (file `0x100000`) | `09 48` = `ldr r0,[pc,#0x24]` ✔ khớp `R8_ENTRY 0xE0100001` |
| Literal VBAR tại `0xE0100028` | `0xE034D6A0` ✔ khớp `R8_VBAR_VALUE` |
| Chuỗi version trong ROM | `5.7.9` / `1.5.0` / `K487` ✔ đúng firmware 1.5.0 |

Không có firmware thì QEMU vẫn khởi động machine nhưng in
`WARNING: gang100.bin not found` rồi CPU nhảy vào flash rỗng.

## 4. Thay đổi so với bản Windows

`hw/arm/r8.c` có 2 đường dẫn Windows hard-code cho `R8_DUMPFB`. Đã đổi sang
biến môi trường `R8_OUT_DIR` (mặc định thư mục hiện tại):

```
frame_ml.ppm  →  $R8_OUT_DIR/frame_ml.ppm
idx_raw.bin   →  $R8_OUT_DIR/idx_raw.bin
```

`scripts/run_r8_ml.sh` đặt `R8_OUT_DIR=analysis/` và tự convert PPM → PNG bằng Pillow.

Ngoài ra script truyền `-L qemu-eos-master/pc-bios`: build tree không có
`pc-bios/` cạnh binary nên VNC không tìm thấy `keymaps/en-us` và thoát với
`could not read keymap file: 'en-us'`. Thêm `-L` là đủ (flash `gang100.bin` vẫn
được tìm theo đường dẫn tương đối trước).

## 5. Kết quả chạy thử trên máy này

Boot firmware (`./scripts/run_r8.sh`), log:

```
[r8] gang100: 67108864 bytes @ 0xe0000000
[r8] cpu0 -> 0xe0100001 (Thumb, SCTLR.TE=1)
' arg1='K487' arg2=' '          ← banner ICU Firmware Version 1.5.0 ( K487 )
[r8] pc0=0xe0276480 ... (halt)  ← hết init, CPU ngủ trong vòng idle (đúng FINDINGS.md)
```

Chạy ML (`./scripts/run_r8_ml.sh`):

```
[r8] ML loaded: build_R8_150_helloworld/autoexec_new.bin (219680 bytes) @ 0x00800000
[r8] DUMPFB: ghi frame_ml.ppm + idx_raw.bin xong
[run_r8_ml] da ghi .../analysis/frame_ml.png
```

Ảnh `analysis/frame_ml_run.png` (900×600) có "Hello, World!" + 2 dòng
`firmware signature = 0x65478373`, khớp `analysis/frame_final.png`
(khác duy nhất màu viền đỏ `200,0,0` vs `234,0,1` do LUT; nội dung chữ giống hệt).
Log không có `ASSERT/UDEF/PANIC/NULLHIT`.

Frame 700 (lúc dump) đến sau ~25 s; script mặc định chạy tới khi Ctrl+C,
đặt `R8_ML_TIMEOUT=60` để tự dừng.

## 6. Trạng thái

| Hạng mục | Trạng thái |
|---|---|
| Build QEMU + machine `canon-r8` trên macOS arm64 | ✅ |
| Machine khởi động, map RAM/GIC/flash/timer đúng log thiết kế | ✅ |
| Boot firmware R8 1.5.0, in banner `K487` | ✅ |
| ML nạp, vẽ "Hello, World!" + signature | ✅ (`analysis/frame_ml_run.png`) |
| Canon menu gốc | ❌ như `FINDINGS.md` mục 2 (firmware không init RscMgr/prop/GUI) |

Chi tiết kỹ thuật và giới hạn của model: `FINDINGS.md`.

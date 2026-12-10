# Thẻ SD — bản đã ghi ngày 2026-12-10 (sau khi sửa lỗi menu lvlut)

Thẻ: `/Volumes/EOS_DIGITAL`

## Đã ghi

| Mục | Chi tiết |
|---|---|
| `autoexec.bin` | **273 440 B** — build 2026-12-10 10:00 UTC (khớp `build_R8_150_menu/`) |
| `ML/MODULES/R8_150.sym` | 35 996 B, cùng build với autoexec (đã `cmp` khớp) |
| `ML/MODULES/*.mo` | **21 module** vừa build, đã `cmp` khớp từng file |
| `ML/LUT/` | `clog2.prof` (2 064 B), `clog2_tone.bin` (2 048 B), `clog2.lut` (187 500 B), `look.lut` |
| Cấu hình C-RAW | `ML/SETTINGS/mlv_lite.cfg`: `raw.output_format = 6` (10-bit CRX), `craw.direct = 0` |
| Module bật | audiose, batt_v, ettr, file_man, **fsgui**, **fspost**, **lvlut**, **mlv_lite**, ogate, xpan_mmu |

## Đã dọn

- Xoá `ML/MODULES/LOADING.LCK` (do crash lần trước để lại → lần boot sau sẽ bỏ qua mọi module)
- Xoá `ML/SETTINGS/OGPROBE_SCAN.RUN` (hook probe cũ chạy lúc boot)
- Module cũ không build được cho core mới → chuyển sang `ML/MODULES/STALE/`:
  `craw_rec.mo`, `dot_tune.mo`, `img_name.mo`, `mmutest.mo`
- Log crash cũ → `ML/LOGS/OLD_2026-12-10_deploy/`
- Settings cũ → `ML/SETTINGS/BACKUP_2026-12-10_deploy/`
- Xoá toàn bộ file AppleDouble `._*`

## Đã kiểm tra trước khi ghi

- QEMU, đúng 9 module + đúng `mlv_lite.cfg` của thẻ: **0 assert, 0 crash log**
- `MENUS.CFG` cũ không chứa mục lvlut (lưu theo hash tên) → không ảnh hưởng
- Build đầy đủ: core + 21 module, ROM audit 24/24, harness PASS

## Việc cần thử trên máy

1. Boot, bấm **Trash** mở ML Menu → tab **Movie** phải thấy **2 mục**:
   `CLog2 profile` và `Realtime 3D LUT` — **không crash** (đây là lỗi vừa sửa).
2. Bật quay C-RAW: **REC** vài giây rồi dừng → kiểm tra `ML/LOGS/CRAW_TEST.LOG`
   (log v3: `frames total/ok/fail/timeout/takenover`, `encode_ms`, `first_hdr`, `first_chunk0`).
3. Nếu không muốn quay CRX nữa: sửa `ML/SETTINGS/mlv_lite.cfg` → `raw.output_format = 0`.

## Còn tồn tại (đã sửa trong code, cần xác nhận trên máy)

- `CRASH00.LOG` cũ: `INT-10h` tại `Prima::SensorDriverState.c:2858` (lvlut đọc FIO trong
  `MODULE_INIT`) → đã chuyển sang `CBR_SECONDS_CLOCK`
- Nếu vẫn còn crash, log mới (`ASSERT*.LOG` / `CRASH*.LOG`) sẽ chỉ ra module tiếp theo

## Film sim (cập nhật sau khi ghi thẻ)

| | Trạng thái |
|---|---|
| `fsgui.mo` (Film Shelf + live film look) | ✅ bản mới, **đang bật** |
| `fspost.mo` (post crop + grain + halation) | ✅ bản mới, **đang bật nhưng `fspost.auto = 0`** (không tự xử lý ảnh) |
| `ML/FILM/` | ✅ 15 profile `.BIN` (83 036 B đúng định dạng module mới) + 15 `.REC` |
| `ML/LUT/` | ✅ clog2.prof, clog2_tone.bin, clog2.lut, look.lut |

Profile có sẵn: GOLD200, CINE800T, EKTAR100, PORTRA4, PRO400H, SUPERIA4, TRIX400, VELVIA50,
TUNG64T, TREX_BW, FJ_CCHRM, FJ_CLNEG, FJ_ETERN, FJ_NSTLG, FJ_REALA, FJ_VELVA.
`FSGUI.CFG` đang chọn `active_name=GOLD200`.

`fspost` để `auto = 0` cho an toàn: bật auto thì **sau mỗi ảnh** nó tự tạo `XP_xxxx.JPG`
(crop + grain + halation). Bật bằng menu **Film > Auto after shot**.

Pre-flight QEMU với đúng 10 module + config của thẻ: **0 assert, 0 crash log**.

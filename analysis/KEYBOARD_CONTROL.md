# Điều khiển Canon EOS R8 trong QEMU bằng bàn phím Mac

## 1. Chạy cửa sổ live

```bash
cd /Users/tungdl/Documents/qemu-r8/qemu_model/flash

R8_KB=1 R8_OPEN_MENU=1 R8_CCINIT_FEED=1 R8_BOOTREASON=1 R8_SKIP_AKASHI=1 \
R8_HPCOPY_EMU=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_HWTIMER=1 \
R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
../../qemu-eos-master/build/qemu-system-arm -M canon-r8 -m 1G -display cocoa
```

Chờ ~6 giây → cửa sổ hiện Menu Canon.

## 2. Phím đã kiểm chứng (có ảnh chứng minh)

| Phím Mac | Tác dụng | Ảnh |
|---|---|---|
| `1` … `9`, `0` | chọn thẳng tab 1–10 | — |
| `[` | **tab trước** | `analysis/frame_kb_tab_prev.png` |
| `]` | **tab kế** | `analysis/frame_kb_tab_next.png` |
| `Enter` | **SET** — mở submenu / panel cài đặt | `analysis/frame_kb_movie_size.png` |
| `Esc` | **BACK** — đóng panel | — |
| `,` | sub-tab kế | — |
| `.` | mở panel chi tiết | — |

Ví dụ một chuỗi thao tác thật:
`]` (sang tab AF) → `Enter` (mở panel) → `Esc` (quay lại) → `3` (về tab 3).

## 3. Chưa làm được — `↑`/`↓` (đã thử toàn bộ, kết quả âm tính)

| Chiều thử | Phạm vi | Kết quả |
|---|---|---|
| `p1` (code) | `0x01..0x41` chẵn + lẻ | chỉ tab/SET/BACK/sub-tab |
| `p1` | `0x42..0x7E` chẵn | chỉ đổi trang/sub-tab |
| `type` | `0`, `1`, `2` | chỉ `type=0` có tác dụng |
| `p2` (value) | `0`, `1` | không khác biệt |
| Mã phím HW `0x809..0x822` + `type=2,value=1` | 26 mã | **26/26 frame giống hệt** |
| dropdown đang mở + `0x08`/`0x09` | — | không đổi |
| lặp `SET` ×4 | — | chỉ đóng/mở dropdown |

⇒ **UP/DOWN không đi qua `PostEventToGuiMainTask`.** Nhiều khả năng widget danh sách
đọc property/thanh ghi nút trực tiếp, hoặc do DIAL điều khiển.

---

## 3b. Chi tiết kỹ thuật (bản cũ)

**`↑` / `↓`** (di chuyển thanh chọn giữa các dòng trong một trang) — **chưa tìm ra mã**.

Đã quét toàn dải GUI command `0x01..0x41` (cả chẵn và lẻ) với `type = 0/1/2`,
`p2 = 0/1`; đã thử lặp `SET`. Kết quả:

| Dải | Kết quả |
|---|---|
| `0x08` / `0x09` | tab trước / kế ✅ |
| `0x0A` | SET ✅ |
| `0x0C` | BACK ✅ |
| `0x3C` / `0x3E` | sub-tab kế / panel chi tiết ✅ |
| `0x02–0x07`, `0x10–0x3A`, `0x3D`, `0x3F–0x41` | không đổi gì |
| `0x0E` | chỉ tác dụng trong một số ngữ cảnh |

⇒ UP/DOWN nhiều khả năng **không đi qua `PostEventToGuiMainTask`** mà qua kênh khác
(property hoặc DIAL). Muốn tìm phải trace hàm xử lý phím của widget danh sách.

## 4. Vì sao các phím này hoạt động

Luồng thực tế:

```
phím Mac
  → qemu_add_kbd_event_handler  (r8_kbd_event)
  → queue r8_kb_want_cmd / r8_kb_want_tab
  → r8_gfx_refresh (30 Hz) ghi:
        0xE004560C = mã GUI command
        0xE0045700 = 1  (wake)
  → stub tại 0xE0276478 gọi PostEventToGuiMainTask(0, cmd, 0, 0)
  → GuiMainTask xử lý → firmware vẽ lại
```

**Bài học quan trọng:** phải **queue rồi áp từ tick 30 Hz**.
Ghi trực tiếp trong input handler thì **mất 3/4 số lần bấm đầu** (đã đo được).

## 5. Công cụ gỡ lỗi

```bash
R8_KB=1 R8_TABID=9      # cố định tab xuất phát
R8_KEYSWEEP=1 R8_KEY_CODES="0x08,0x0A"   # bơm lệnh từ host, tự lưu PPM từng lệnh
R8_ML_BIN=<file>        # nạp autoexec.bin
R8_ML_CHECK=1           # quét chữ ký ML trong RAM
R8_MLTRACE=1            # đo vùng PC ML thực thi
R8_TASKMODEL=1          # in [0x100C]/req_id khi tra task (cần -singlestep)
```

## 6. Ghi chú an toàn

`R8_KB` cài stub vào `0xE0276478` và `0xE04746C4`. Khi chạy cùng Magic Lantern
(`R8_ML_BIN`), model **tự động tắt** stub này vì ML dùng cùng địa chỉ
(xem `analysis/ROM_PROGRESS.md`, phần "xung đột ML ↔ stub injection").
Ép bật bằng `R8_KB_FORCE=1` **sẽ gây crash** — chỉ dùng khi chẩn đoán.

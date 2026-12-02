# Tổng kết — QEMU Canon EOS R8: điều khiển bằng bàn phím Mac

Cập nhật sau 34 vòng. Mọi kết luận đều kèm **cách đo** để tự kiểm chứng.

---

## 1. Chạy trong 1 lệnh

```bash
./scripts/run_r8_live.sh          # vào Menu
./scripts/run_r8_live.sh olc      # vào màn hình chụp ảnh (Quick Control)
```

Cửa sổ macOS, ~30 FPS, 2048×1080.

## 2. Bảng phím — ĐÃ VERIFY bằng ảnh

| Phím Mac | Canon cmd | Tác dụng | Ảnh |
|---|---|---|---|
| `↑` | `0x02` | con trỏ lên 1 dòng (wrap) | — |
| `↓` | `0x01` | con trỏ xuống 1 dòng | `frame_kb_arrow_down.png` |
| `←` | `0x05` | **giảm / lùi giá trị** | `frame_kb_leftright.png` |
| `→` | `0x04` | **tăng / tiếp giá trị** | `frame_kb_leftright.png` |
| `Enter` | `0x0A` | SET — mở panel | `frame_kb_movie_size.png` |
| `Esc` | `0x0C` | BACK | — |
| `[` `]` | `0x08` / `0x09` | tab trước / kế | `frame_kb_tab_prev/next.png` |
| `Q` | StartShootOlcApp | **màn hình chụp ảnh** | `frame_kb_quickcontrol.png` |
| `M` | StartMenuMain | **Menu** | `frame_kb_menu_after.png` |
| `1`…`9`, `0` | — | nhảy thẳng tab | — |
| `F12` | — | **chụp ảnh màn hình** → `/tmp/r8_shot_<n>_0x<sig>.ppm` | — |

## 2b. Nghiệm thu workflow

Ảnh lưới `frame_kb_workflow.png`: `↓↓` chọn dòng → `Enter` mở panel
("ISO speed settings / Max for Auto 6400") → `Esc` về Menu. 0 assert.

`→`/`←` đổi giá trị thật đã chứng minh riêng trên panel "Movie rec. size"
(4K ↔ FHD) — xem `frame_kb_leftright.png`.

## 3. Thành phần kỹ thuật

| Thành phần | Ở đâu | Ghi chú |
|---|---|---|
| Bàn phím → GUI command | `r8.c` `r8_kbd_event()` | xử lý `0xE0` prefix của phím mũi tên |
| Ring buffer 16 phím | `r8.c` `r8_kb_push/pop` | bấm nhanh không mất phím |
| Áp lệnh từ tick 30 Hz | `r8.c` `r8_gfx_refresh()` | ghi `0xE004560C` + wake |
| Chuyển app | stub `wake__` @ `0xE0045200` | gọi `StartMenuMain` / `StartShootOlcApp` |
| Chụp màn hình | `r8.c` `r8_kb_dump()` | PPM 2048×1080 |

## 4. Graphic

| Hạng mục | Trạng thái | Bằng chứng |
|---|---|---|
| Menu 10 tab, icon sắc nét | ✅ | `frame_menu_icons.png` |
| Quick Control (OLC) không overlap | ✅ | `frame_olc_v4.png` |
| Sprite `0x000C9999` (OpenVG 1.1) | ✅ | canvas `hdr[9]/hdr[10]`, `paints[]`/`paths[]`, `AAAC` |

## 4b. INFO — đã tìm ra (có giới hạn)

`0x3D` / `0x7E` / `0x3E` = 3 chế độ hiển thị HUD trên màn hình chụp
(HUD-bright 167 / 667 / 822). Phím `I` xoay vòng 3 chế độ.
**Hạn chế:** hiệu ứng **tạm thời** — firmware repaint và reset về đầy đủ sau ~1 giây.

## 5. Chưa làm được (đã đo, không phải phỏng đoán)

| Hạng mục | Lý do |
|---|---|
| `TRASH` | 5 hướng đều âm tính (xem `ROM_PROGRESS.md` Vòng 40). Nguyên nhân gốc: TRASH chỉ có tác dụng trong **chế độ xem lại ảnh**, mà model không có ảnh và không vào được playback |
| Ảnh nền từ cảm biến | Cần mô phỏng pipeline ảnh YUV — ngoài phạm vi |
| `PLAY` / `Shutter` | Không tìm được địa chỉ hàm app trong ROM |

## 6. Tài liệu

| File | Nội dung |
|---|---|
| `analysis/KEYMAP.md` | Bản đồ GUI command đầy đủ (giải mã từ ROM + verify) |
| `analysis/KEYBOARD_CONTROL.md` | Hướng dẫn dùng bàn phím |
| `analysis/ROM_PROGRESS.md` | Nhật ký từng vòng, mọi số đo |
| `analysis/DEBUG_PLAYBOOK.md` | Bài học debug |
| `scripts/run_r8_live.sh` | Script chạy |

## 7. Nghiệm thu cuối
```
Menu: nonzero_rgb=240453 | 0 assert
OLC : nonzero_rgb=346110 | 0 assert
build: 0 warning
```

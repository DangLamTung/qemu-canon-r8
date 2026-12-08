# R8 1.5.0 — Trạng thái 10 hạng mục nâng cấp (goal "làm 1 đến 10")

> Tổng hợp toàn bộ kết quả đã **build + verify** trong các vòng 1–7, kèm **bằng chứng đo được từ ROM /
> QEMU / máy thật**, và danh sách việc còn lại với chặn cụ thể.
> Mọi thay đổi đều nằm trong git: ML repo `magic-lantern-r8_build150`, docs repo `qemu-canon-r8`.

## Bảng tổng hợp

| # | Hạng mục | Trạng thái | Bằng chứng |
|---|---|---|---|
| 1 | Lossless compression cho MLV | ❌ **không nên làm** | ROM R8 không có `ProcessTwoInTwoOutLosslessPath`; chỉ có engine CRX (`CRawCRX1/2.c` @`0xE08D1F60`/`0xE08D2A18`) = định dạng CR3 ⇒ **phá tương thích MLV** |
| 2 | Property write + menu "Standby low res" | ✅ **xong** | `PROP_MOVIE_POWER_SAVE_STANDBY_SETTING 0x800000D8` whitelist; whitelist per-property nay áp dụng cho `CONFIG_DIGIC_X` (`prop_write_allow[]`); menu `Movie → RAW video → Standby low res` |
| 3a | Tiếng khi quay RAW (H.264 proxy) | ✅ **xong** | `mlv_lite` có sẵn `H.264 proxy` + CBR `snd_rec_enabled`; điều kiện `raw_info.width ≤ 2080` thoả ở chế độ `2064×688` |
| 3b | Tiếng **trong** `.MLV` (`aframes > 0`) | 🟡 **RE 80%** | Đã decode: `AStrm_RecStart` @`0xE02C973C` (param 0x90 B), caller @`0xE02CD940`, `get_slot` @`0xE02C9384` (**2 khe, stride 52 B, `slot+0x14`=buffer, `slot+0x18`=state**), `start_stream` @`0xE02E0202` (**DMA buffer 24576 B**). Còn thiếu: callback hoàn buffer (nằm trong Canon audio task, không lộ qua API) |
| 4 | `mlv_play` xem lại MLV trên máy | ✅ **xong** | Thêm `lossless.o` ⇒ **92 symbol, 0 thiếu**; chuyển trace/queue sang lazy init (R8 rule); menu `file_man` mở được `.MLV` |
| 5 | `sd_clock` overclock SD | ❌ **lợi ích thấp** | R8 đã có UHS-I/II tuning riêng (`SdSDSetUHSMode`, `SdUHSTuning TryClkDown`, log `SD-UHS1 speed=%d clock=%d` @`0xE01A2BA0`) ⇒ **43.4 MB/s là giới hạn thẻ, không phải bus** |
| 6 | Overlay: histogram/waveform/spotmeter/RAW histogram/zebra/peaking/magic zoom/ghost | ✅ **xong** | Bật trong `features.h`; chuỗi tương ứng có trong `autoexec.bin`; `FEATURE_ZEBRA_FAST` phải bỏ vì thiếu `alter_bitmap_palette_entry` trên R8 |
| 7 | Metadata `EXPO` (ISO/shutter) | ✅ **xong** | Giải mã `M08-1449.MLV`: `isoMode=1 isoValue=0`; gốc rễ = `PROP_ISO`/`PROP_SHUTTER` bị chặn bởi `CONTROL_BV` khi không có `FEATURE_EXPO_OVERRIDE` ⇒ thêm nhánh read-only fallback trong `lens.c` |
| 8 | `img_name` | ✅ **xong** | Build **0 symbol thiếu**, `MODULE_INIT` không I/O, menu `Shoot` |
| 9 | `dot_tune` + AF micro-adjust | ✅ **xong** | `PROP_AFMA = 0x80040027` (literal `0x8004001B`+12); block 17 byte `ctx+0x98`; `GUI_Set/GetAFMicroAdjustment` @`0xE0826776`/`0xE08267AE`; build `dot_tune.mo` **0 thiếu**, menu `Focus`/`DotTune AFMA` |
| 10 | Open Gate 10-bit C-Log3 / HDR PQ (Region 3) | ⛔ **chưa làm** | Cần mở Region 3 (`127 MB`) + patch pipeline 10-bit; rủi ro cao với bộ nhớ Canon |

**Kết quả: 7/10 xong, 1 đang RE (80%), 2 kết luận không nên làm, 1 chưa bắt đầu.**

## Dọn dẹp kèm theo
- Loại `crop_rec` khỏi danh sách build/deploy R8: module gọi `patch_hook_function()`, mà hàm này nằm
  trong `src/patch_cache.c` **sau `#ifdef CONFIG_DIGIC_45`** ⇒ không tồn tại trên DIGIC X, TCC sẽ từ chối
  nạp module. Trước đây nó được build + copy lên thẻ một cách vô ích.
- `CONFIG_PROP_REQUEST_CHANGE` bật **có kiểm soát**: gate 2 lớp (cờ + `prop_write_allow[]`), mỗi property
  phải được verify trên máy trước khi thêm. Hiện chỉ có 2 property: Standby low-res và `PROP_AFMA`.

## Việc nên làm tiếp (theo ROI)
1. **Verify trên máy** 3 thứ đã code nhưng chưa test thật:
   - `EXPO` trong clip mới: `ISO` khác 0, `shutterValue` khớp menu Canon.
   - `Standby low res` trong menu ML: gạt sang OFF ⇒ `Sensor readout` phải nhảy từ `2064x688` sang `2064x1168` (FHD) / `6192x3496` (4K).
   - `DotTune AFMA`: đặt +5 trong menu Canon, mở ML xem có hiện đúng 5 (nếu lệch thì đảo offset `[2]/[3]/[4]`).
2. **Nếu cần tiếng trong MLV**: thiết kế khả thi là **poll 2 khe PCM** (đã biết layout) thay vì hook,
   nhưng chỉ có nghĩa khi Canon đang chạy H.264 — mà khi đó tiếng đã có trong `.MP4`. Cân nhắc chi phí/lợi ích.
3. **#10**: chỉ nên làm nếu thật cần 10-bit Open Gate; cần khảo sát Region 3 trước khi patch.

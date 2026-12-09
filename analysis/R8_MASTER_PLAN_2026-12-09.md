# Canon EOS R8 (1.5.0) Magic Lantern — Review, Kiến trúc đã xác minh & Plan Next Step

> Cập nhật: 2026-12-09 · Repo ML: `magic-lantern-r8_build150` · Repo QEMU/docs: `qemu-r8`

---

## 1. Kết quả Review & Sửa lỗi (trước khi chạy phần cứng)

### 🔴 Lỗi nghiêm trọng đã bắt được và sửa ngay
1. **`og_dump_raw_path()` gọi `IMAGER_SaveRawWithMem1Addr(0x0BAD0001, 0xA)` (`0xE02F8D3E`)** — **NGUY HIỂM**:
   - Disassembly `0xE02F8D3E..0xE02F8D7E` cho thấy sau khi ghi `ctx 0x8818 + 0x30`, hàm này còn gọi **`bl 0xE0845720` để post event `#5` vào IMAGER state machine**, có thể kích hoạt DMA ghi RAW vào địa chỉ giả `0x0A:0BAD0001` → **treo/lỗi bộ nhớ ngay trên máy thật**.
   - **Đã sửa:** Chuyển `og_dump_raw_path()` thành **100% read-only** (bỏ lệnh gọi `0xE02F8D3E`, bỏ block `if (0)` chết, cho phép dump an toàn ngay cả khi đang `RECORDING` hoặc bật `RAW LV`).
2. **`Prop write test (all)` ghi giá trị ML raw `72/80` thay vì đơn vị Canon dx cho `PROP_ISO`**:
   - Log phần cứng round 2 cho thấy `PROP_ISO` đọc `orig=6912` (`0x1B00` = ISO 1600), ghi `72` → Canon clamp/chuyển thành `3840` (`0x0F00` = ISO 100) khiến probe báo `IGNORED` giả.
   - **Đã sửa:** Đổi sang `3840` (ISO 100) ↔ `4608` (ISO 200) đúng đơn vị Canon dx.
3. **Đính chính khái niệm `CRX` vs `cRAW` (từ EOS R `rizmarino/magiclantern-eosr` + R8 ROM):**
   - Trong hệ `.CR3` của Canon, **CRX chính là codec nén** (wavelet + Golomb-Rice) dùng cho **cả RAW lossless (`RAW`) lẫn RAW nén có mất dữ liệu (`C-RAW`)**.
   - Trong ROM R8 (`0xE088D6A0..0xE08909A0`), cụm **`CRaw/AHD/CRawEnc.c` + `CRawCRX.c` + `CRawDirectCreateMainHeader` (`0xE08819E0`)** chính là **encoder CRX/C-RAW phần cứng của Canon** (cùng cơ chế *Direct* mà dự án EOS R đã gọi theo từng frame để quay 4K 10-bit lossless ~1.9–3.9 b/px, giải mã bằng `crx2mlv.py` + LibRaw).
   - Lưu ý: repo `rizmarino/magiclantern-eosr` là **EOS R (DIGIC 8, FW 1.8.0)**, không phải R6 (DIGIC X). Nhưng kiến trúc gọi **CRawEnc Direct** là hướng khả thi nhất để quay RAW trên thẻ chậm.

---

## 2. Những gì đã xác minh chắc chắn (phần cứng + ROM)

### A. `CONFIG_PROP_REQUEST_CHANGE` — **ĐÃ CHẠY THẬT TRÊN R8 1.5.0**
- Boot sạch 2 lần liên tiếp trên máy thật (**0 CRASH mới**, `R8DIAG.LOG` sạch, `registered=122 / handlers=145`, deny-list DIGIC X hoạt động).
- **Ghi property thật đã `ACCEPTED`:**
  - `0x8000000E` (WB Kelvin PH, 4B): `4700 → 5200 ACCEPTED → restored 4700`.
  - `0x80000007` (ISO, 4B, đơn vị dx): `6912 (ISO 1600) → 3840 (ISO 100) → restored 6912`.
- **Toán đổi đơn vị DIGIC X (`lens_raw_to_dx` / `lens_dx_to_raw`) khớp máy thật 3/3:**
  - `ISO 1600` (`raw 104`) ↔ `6912` (`0x1B00`), `ISO 100` (`raw 72`) ↔ `3840` (`0x0F00`)
  - `SHUTTER` (`raw 115`) ↔ `5632` (2 byte)
  - `APERTURE` (`raw 32`) ↔ `2304` (`0x0900`, 2 byte)
- Core đã có `iso_toggle` / `shutter_toggle` / `aperture_toggle` → **`adv_int.mo` đã link sạch (51 deps, 0 missing)**, tổng **19 module build / 22 `.mo` staged**.

### B. Đường đi RAW & DevPath của Canon R8 1.5.0 (chi tiết tại `analysis/R8_RAW_PATH.md`)
```
CMOS 24.2MP (6000×4000)
 └─ IMAGER_ModeChangeTo<Stl|Mov>* + IMAGER_SetCmosSkipPoint (0xE02FC5DC)
 └─ MEM1 (RAW Bayer): địa chỉ 64-bit tại IMAGER ctx 0x00008818 + 0x30
      - API đặt: IMAGER_SaveRawWithMem1Addr @0xE02F8D3E → core 0xE035E710 (lưu ý: 0xE02F8D3E post event #5!)
      - Bảng descriptor 32-byte: *(*(0x00007488) + 4) + idx*32 + 8 (BW/W/H/X/Y/BaseW)
      - Công thức frame: frame_bytes = (W × BW / 8) × H
      - DMA xong: imagerMem1PathWrDmacCompleteCBR @0xE034DF8E
 └─ ISP: đọc MEM1 từ *(ISP_obj + 0x08) → StartPath: ObIntegPath → LtkidsParam → StlOrca → RawProCBR/DAFRawComp
 └─ DevPath: ImgDevelop → PostDev (EIS) → SubPostDev → Cumulo YUV (8/10-bit)
 └─ OrcaDS (0x000239F8) / movie ctx (0x00016E18 → +4 → +0x210 = enc cfg)
      - Công tắc 8/10-bit: 4 cờ RAM tại ctx 0x0000AC44 (+0x44/+0x48/+0x74/+0x78) → 13 (8-bit) / 18 (10-bit)
      - Cấp phát RAM pipeline: DevPathMemory (DEVPATHMEM_AllocatePermanent*)
      - MemoryNavigator sống: *(0x000088BC) = 0x019701A8/04F8 (id=3 dịch +120 MB khi vào Movie)
 └─ Video: H.264 (8-bit) / H.265 HEVC (10-bit C-Log3 hoặc HDR PQ) → FIO → SD
 └─ Ảnh tĩnh: MEM1DEV/CMD_DEV → CRawEnc/CRX (0xE088D6A0..0xE08909A0) → .CR3 (RAW lossless hoặc C-RAW)
```

### C. Giới hạn băng thông thực tế (thẻ 45 MB/s hiện tại)
- **RAW 14-bit uncompressed:** chỉ chạy được ~14.5 fps @2064×688, ~8.5 fps @2064×1168, ~2.5 fps @4K.
- **Nếu gọi được CRX Lossless (như EOS R, ~1.9–3.1 b/px ở 10-bit):**
  - Thẻ 45 MB/s: **FHD full-frame (2256×1268) ~35–56 fps**, **2.7K ~24–40 fps**, **4K ~12–19 fps**.
  - Thẻ V90 (150 MiB/s): **4K UHD ~41–68 fps**, **Open Gate 3840×2560 ~35–57 fps**.
- **Video 10-bit H.265 (Canon Log 3 / HDR PQ):** thẻ 45 MB/s quay an toàn **4K 25p IPB (170 Mbps = 21.3 MB/s)**; tránh 4K 50p 340 Mbps (42.5 MB/s, sát trần).

---

## 3. Plan Next Step (theo thứ tự ưu tiên hiệu quả nhất)

### Track 1 — Hoàn thiện nhóm Exposure / Shooting (**NHANH NHẤT, GIÁ TRỊ CAO NGAY**)
Vì `CONFIG_PROP_REQUEST_CHANGE` + `lens_raw_to_dx()` đã xác nhận trên máy thật:
1. **`ettr.mo` (Auto-ETTR):**
   - Gỡ phụ thuộc `FEATURE_EXPO_OVERRIDE` (không đụng thanh ghi DIGIC 4 `ISO_PUSH_REGISTER_D4`).
   - Cho `ettr` chỉnh exposure trực tiếp qua `lens_set_rawiso()` / `lens_set_rawshutter()` (đi qua `prop_write_int` + `lens_raw_to_dx`).
   - Dọn 4 symbol phụ (`bv_auto`, `bv_toggle`, `expo_lock_update_value`, `expo_override_active`).
2. **`autoexpo.mo`:**
   - Implement `get_bv()` / `get_ae_state()` từ `lens_info` (`raw_iso`, `raw_tv`, `raw_av`, `ae` — không cần LVAE vì phần cứng chứng minh LVAE không đổi theo ISO).
3. **`adv_int.mo`:** Đã link sạch (0 missing) — chỉ cần test thực tế trên máy ở `prop.mode = 2`.

### Track 2 — **CRX Lossless cho MLV RAW trên R8** (**GIẢI BÀI TOÁN THẺ 45 MB/s**)
Làm trên máy tính (RE ROM `gang100.bin`, không cần thẻ):
1. Disassemble **`CRaw/AHD/CRawEnc.c`** (`0xE088F508`) và **`CRawDirectCreateMainHeader` (`0xE08819E0`) / `CRawDirectCreateSubHeader` (`0xE0884810`)**.
2. Tìm struct input của `CRawEnc` (buffer nguồn, width, height, bpp, chế độ lossless vs lossy C-RAW, buffer đích, callback xong).
3. Kiểm chứng bằng 1 test nén 1 frame từ `raw_info.buffer` ra file `.CRX` trên thẻ → giải mã trên PC bằng `LibRaw` / `crx2mlv.py` để xác nhận **bit-identical**.
4. Nếu chạy 1 frame sạch → ghép vào `mlv_lite.mo` (nén lossless trước khi ghi thẻ).

### Track 3 — **Open Gate 10-bit (HDR PQ / C-Log3)**
1. **1 lần test phần cứng duy nhất** với bản `ogprobe.mo` đã sửa an toàn:
   - Tắt Canon *"Standby: Low res."* (`standby_lr=0`).
   - Chạy `Debug → RAW path probe` + `OG 10-bit RAM probe` ở 3 trạng thái:
     1. Movie **4K 25p 8-bit** (HDR PQ OFF, C-Log3 OFF)
     2. Movie **4K 25p HDR PQ ON** (10-bit)
     3. Movie **4K 25p Canon Log 3 ON** (10-bit)
   - Chạy thêm `Prop write test (all)` ở Movie mode (để xác nhận `ISO 3840↔4608` báo `ACCEPTED`) và `Dual ISO probe` ở ISO 100 vs 1600.
2. Từ diff 3 trạng thái: chốt đúng cờ `0xAC44` (`+44/+48/+74/+78`) + `InputBitDepth` + `DevPathMemory` / `MemoryNavigator` để nới RAM cho Open Gate 10-bit.

### Track 4 — **Dual ISO** (ưu tiên thấp nhất, rủi ro phần cứng cao nhất)
- Đọc log `Dual ISO probe` (`*(0x107550) + 0x2C`) ở ISO 100 vs 1600 trước khi đầu tư thêm RE vào `0xE0B71B60` / cảm biến.

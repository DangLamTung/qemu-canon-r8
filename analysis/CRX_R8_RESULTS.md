# CRX (C-RAW) trên Canon EOS R8 1.5.0 — KẾT QUẢ ĐO ĐƯỢC

> Xem tài liệu tổng hợp & Plan Test C-RAW hiện hành tại [`analysis/R8_CRAW_STATUS_AND_TEST_PLAN.md`](R8_CRAW_STATUS_AND_TEST_PLAN.md).

Trạng thái: **CHẠY ĐƯỢC**. Đây là bản ghi các con số đo từ máy thật, không phải kế hoạch.

- Code: `a111b15` (module `mlv_lite.mo` 98 740 B đã dùng cho lượt chạy thành công;
  bản hiện tại 99 552 B thêm knob, không đổi đường encode)
- Clip mốc: `DCIM/100CANON/M11-0959.MLV` — 96 660 352 B, **131 frame**
- Cấu hình: `output_format=6`, `craw.direct=1`, `craw.ndesc=1`, 1920×540, 25.00 fps,
  `raw.write.speed=4286`

## 1. Thông lượng encode (DIGIC X, encoder CR3 dùng chung với ảnh tĩnh)

| Chỉ số | Giá trị |
|---|---|
| Frame encode thành công | **131/131** (`ok=131`, `fail=0`, `timeout=0`, `takenover=0`) |
| `skipped` / `buffer_full` | 0 / 0 |
| Thời gian encode | frame 0: 366 ms (warmup); steady **1–3 ms**, avg 15 ms |
| Frame budget @25p | 40 ms |
| `free_wait` (chờ callback free) | 0–3 ms, `timeouts=0`, list rỗng sau mỗi frame |
| Treo / crash | **không** (`LOADING.LCK` không xuất hiện, không ASSERT) |

## 2. Dung lượng và bit depth

| Chỉ số | CRX | RAW thường |
|---|---|---|
| Byte/frame | **737 865** | 1 814 533 |
| Bitrate @25p | **18.4 MB/s** | 45.4 MB/s |
| Nén so với 14-bit | **2.46×** | 1× |
| bits/px | **5.69** (cảnh tối, ít chi tiết) | 14 |

CMP1 header (52 B) trong file: `marker 0xFF00`, `w=1920`, `h=540`, `nBits=14`,
`nPlanes=4`, `encType=0`, `imageLevels=0`. Với `desc[5]=14` ⇒ **file là 14-bit
lossless**, KHÔNG phải 10-bit như nhãn menu. Thử 12/10-bit bằng `craw.enc_bpp`.

## 3. Decode trên PC (xác nhận bitstream hợp lệ)

Dùng LibRaw 0.22.1 + `crxdec.cpp` (từ port EOS R):
```
/tmp/crxdec f0_cmp1.bin f0_sample.bin f0.u16
→ 1920 540 14 4 0 0 mdatHdr 112
```
Ảnh giải mã ra đúng nội dung thật (bàn phím + đèn LED), không shear, không lệch hàng.
- [analysis/craw_hw/crx_frame0_r8.png](craw_hw/crx_frame0_r8.png) — frame CRX demosaic
- [analysis/craw_hw/raw_frame0_baseline.png](craw_hw/raw_frame0_baseline.png) — RAW không nén (đối chứng, chữ đọc được)
- [analysis/craw_hw/crx_frame0_cmp1.bin](craw_hw/crx_frame0_cmp1.bin) — 52 B CMP1 gốc

## 4. Dynamic range đo được

Black level 2048 (RAWI), white 16200; σ = std trong 10 block 32×32 tối nhất.

| | RAW thường | **CRX** |
|---|---|---|
| Black level | 2049 | 2050 |
| σ nền nhiễu | 7.60 DN | **7.68 DN** |
| DR/pixel | 10.87 EV | **11.33 EV** |
| DR chuẩn hoá 8 MP | 12.34 EV | **12.80 EV** |

**σ chênh <1% ⇒ codec không thêm nhiễu lượng tử ⇒ lossless** (lossy sẽ bơm σ lên rõ).
DR thấp hơn trần máy vì (a) raw tap LiveView video, (b) cảnh thiếu sáng
(max 12 254/16 200, chưa chạm highlight).

## 5. Trần kích thước: 4K **không khả thi** trên R8

`MB/s = Mpx × bits_per_px / 8 × fps`; 4K 16:9 = 8.29 Mpx ⇒ 5.9 MB/frame.

| Thẻ | 14-bit | 12-bit* | 10-bit* |
|---|---|---|---|
| 43 MiB/s (hiện tại) | **7.6 fps** | 8.9 | 10.7 |
| 100 MB/s (V90) | **17 fps** | 20 | 24 |
| 150 MB/s (CFexpress — R8 không có) | 25 fps | 30 | 36 |

*chỉ khi Canon nhận `craw.enc_bpp` (chưa test).
Encoder không phải nút thắt: 4K ≈ 8–24 ms < 40 ms.
Ngoài ra **tap mode 4K chưa được probe** — chưa biết kích thước.

Trần thực tế nên nhắm (thẻ hiện tại):

| Cấu hình | Mpx | @25p | Kết luận |
|---|---|---|---|
| 1920×540 (đã chạy) | 1.04 | 18.4 MB/s | ✅ |
| 2064×688 (full tap 1080p) | 1.42 | 25.2 MB/s | ✅ |
| 2064×1032 (1:1) | 2.13 | 37.9 MB/s | ✅ sát trần |
| 3840×2160 | 8.29 | 147 MB/s | ❌ ~7 fps |

## 6. Còn chưa biết / việc tiếp theo

1. **Tap mode 4K**: quay 1 clip 4K25 với `output_format=0`, đọc `RAWI` → biết w/h/pitch.
2. **12/10-bit**: đặt `craw.enc_bpp=12` rồi `10`; kiểm CMP1 `nBits` + byte/frame.
3. **Lossless bit-exact**: quay cùng một cảnh tĩnh 2 lần (RAW rồi CRX) → so từng pixel.
4. **50p**: vẫn bị từ chối do assert `SensorDriverState.c:2841` (CRASH01).
5. **DR theo ISO**: mỗi ISO 1 clip 2 s để có đường DR.

Toàn bộ knob để test: [CRX_TEST_OPTIONS.md](CRX_TEST_OPTIONS.md).

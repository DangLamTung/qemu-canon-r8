# CRX / RAW 6K trên EOS R8 — khả thi đến đâu, kể cả UHS-II

Cập nhật: 2026-12-23. Số đo body: 1080p 14-bit 7,12 bpp; 1080p 12-bit 5,08 bpp; 1080p 10-bit 2,91 bpp; 1440p 12-bit 5,08 bpp; 3520×1980 12-bit 5,45 bpp. Thẻ hiện tại ghi ~49,5 MB/s. UHS-II V90 giả định ~90–100 MB/s.

## Các chế độ 6K

| Chế độ | Trạng thái | Ghi chú |
|---|---|---|
| **CRX 6016×3400 (6K 16:9)** | Có trong PR #20, chưa quay body | RAW 1:1, crop ngang ~1,0×, dọc ~1,18× so với 6000×4000 |
| **6K Open Gate HEVC** | Chưa có; chỉ có plan 6K 5952×2496 | Không phải RAW; chưa test |
| **CRM 6K** | Chưa chạy; MVR còn chặn | ROM có test vector 5472×2886 12-bit; chưa có file |
| **DCI 6K (6144×3240)** | Không; sensor chỉ 6000 ngang | DCI 4K 4096×2160 thì có |

## Băng thông 6K CRX (6016×3400 = 20,45 Mpx)

| Bit depth | bpp đo | @25p | Thẻ 49,5 MB/s | UHS-II 100 MB/s |
|---|---:|---:|---|---|
| 14-bit | 7,12 | **~455 MB/s** | ❌ ~3,7 s buffer | ❌ ~4,2 s |
| 12-bit | 5,08 | **~325 MB/s** | ❌ ~5,4 s | ❌ ~6,6 s |
| 10-bit | 2,91 | **~186 MB/s** | ❌ ~10,9 s | ❌ ~17 s |

Thời gian là ước tính đến khi đầy buffer ~1,49 GB; sau đó phải xả. **Không có mức nào giữ 25p bền, kể cả UHS-II 100 MB/s.** Muốn 6K 25p bền cần thẻ >186 MB/s (10-bit) hoặc >325 MB/s (12-bit); R8 chỉ có 1 khe UHS-II, không có CFexpress.

## Kết luận

- **6K CRX** chỉ quay được **burst ngắn** trên thẻ hiện tại, lâu hơn chút với UHS-II; không bền 25p.
- **6K 10-bit** là lựa chọn hợp lý nhất nếu muốn 6K: ~17 s với UHS-II, ~11 s với thẻ hiện tại; chưa test body.
- **6K Open Gate HEVC** có thể nhẹ hơn nhiều nếu làm được, nhưng chưa có mode/test.
- **CRM 6K** chưa dùng được; không giải quyết bây giờ.
- **DCI 6K** không có trên R8.
- 4K DCI/4K CRX 12-bit ~141 MB/s, 10-bit ~75 MB/s; 10-bit 4K có thể bền trên UHS-II.

## 6K DCI và 6K CinemaScope RAW

### 6K DCI 6144×3240
- **Không khả thi native**: sensor active chỉ 6000 ngang; readout 1:1 là 6192×3496 có cả viền đen. 6144 vượt active area, không phải DCI native.
- Nếu crop 6144 từ readout (kèm viền) thì không phải ảnh full active; không nên gọi là 6K DCI RAW.

### 6K CinemaScope 2.39:1 (6016×2517)
- Crop từ 1:1 6192×3496; cùng FOV ngang với 6K 16:9, cắt bớt chiều cao.
- Mpx = 15,14.
- Ước tính @25p: 14-bit 7,12 bpp = **~337 MB/s**; 12-bit 5,08 bpp = **~240 MB/s**; 10-bit 2,91 bpp = **~138 MB/s**.
- Lưu trữ: 14-bit ~20,2 GB/phút; 12-bit ~14,4 GB/phút; 10-bit ~8,3 GB/phút.
- Buffer ~1,49 GB: thẻ 49,5 MB/s: 12-bit ~7,8 s, 10-bit ~16,8 s; UHS-II 100 MB/s: 12-bit ~10,6 s, 10-bit ~39 s.
- Vẫn không bền 25p ở 12-bit; 10-bit có thể bền nếu thẻ >138 MB/s (UHS-II 100 chưa đủ).

### So sánh 6K 16:9 (6016×3400)
- 12-bit ~325 MB/s (~19,5 GB/phút); 10-bit ~186 MB/s (~11,2 GB/phút); 14-bit ~455 MB/s (~27,3 GB/phút).
- Buffer: 12-bit ~5,4 s (thẻ) / 6,6 s (UHS-II); 10-bit ~10,9 / ~17,3 s.

### OGATE XPan video khác RAW
- OGATE/XPan là patch đường **video** (scaler/crop/aspect/encoder); không phải đổi RAW sensor readout.
- OGATE có thể cho 3840×2560 video; XPan still/video dùng crop video.
- RAW CRX vẫn chỉ lấy từ RAW tap 1:1/3×3/3×6; muốn size khác chỉ crop trong readout.

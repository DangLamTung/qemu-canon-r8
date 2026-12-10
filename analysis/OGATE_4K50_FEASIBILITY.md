# 4K 50fps + Open Gate trên R8 — có khả năng không?

Câu hỏi: có thể quay **3840×2560 (Open Gate 3:2) ở 50 fps** trên EOS R8 1.5.0 với `ogate` không?

Kết luận ngắn:

| Mục tiêu | Khả năng | Vì sao |
|---|---|---|
| **4K 50p Open Gate 3:2** (`3840×2560`) | **THẤP — ~10–20 %** | readout 3:2 đã tốn **18.28 / 20 ms** ⇒ còn **1.7 ms** cho develop+encode; và **không có** timing 50p cho readout 3:2 trong ROM |
| **4K 50p HFR crop** (không phải OG) | **CAO — đã có hạ tầng** | `ogate` đã có timing row 6 cho 50/60p + record encoder 50p; chỉ cần bật `ogate.hfr` và test |
| **4K 60p Open Gate** | **KHÔNG** | readout 3:2 = 18.28 ms **> 16.67 ms** frame 60p ⇒ không bao giờ kịp |

---

## 1. Hai readout mode khác nhau — đây là gốc của mọi thứ

R8 có nhiều "row" readout trong bảng sensor timing (`0xE138D1xx` / `0xE138D5xx`). Hai row liên quan:

| | **row 12/col 13** — Open Gate 3:2 | **row 6** — HFR crop |
|---|---|---|
| Dùng cho | photo 3:2 LV; ogate lấy timing này cho 3840×2560 | 4K 50/60p của Canon |
| T2 (số dòng readout) | 2068 | 1060 → 1120/1240 (ogate patch) |
| T6 (thời gian readout) | 11686 µs gốc, **ogate nâng lên 18281 µs** | 10843 → **13000 µs** (patch cho 50/60p) |
| fps slot có trong ROM | **chỉ 2/3/4 = 30/25/24p** | **0/1 = 60/50p** |

Bằng chứng ROM (`objdump` + đọc bytes):

```
; col 13 (3:2) tại 0xE138D180 / 0xE138D184
0xE138D180: 0x08CF0000   ; fps0 = 0        (KHÔNG có 60p)
0xE138D184: 0x0B020A8F   ; fps3=2703 fps4=2818   (25p / 24p)

; row 6 (HFR) tại 0xE138D518
0xE138D518: 0x04240424   ; fps0 = 1060, fps1 = 1060   (60p / 50p)  ← chỉ row này có
```

⇒ **Canon chỉ làm 50/60p cho readout crop (row 6), không làm cho readout 3:2 full-sensor.**
Muốn 50p OG phải **tự chế** toàn bộ T0..T6 cho col 13 ở slot fps0/1 — chưa ai đo, và mỗi
thông số sai dẫn đúng hai lỗi đã gặp: **INT-10h** hoặc **400 dòng dưới rác**.

---

## 2. Ngân sách thời gian: đây là con số quyết định

```
frame 50p = 20000 µs
frame 60p = 16667 µs

readout 3:2 (col13, T6 hiện tại) = 18281 µs
   → 50p: còn 1719 µs  cho develop + encode + ghi  (quá sát)
   → 60p: THIẾU 1614 µs ngay từ readout             (bất khả thi)

readout HFR crop (row6, T6) = 13000 µs
   → 50p: còn 7000 µs                                (thoải mái)
```

Điểm mấu chốt: **18281 µs không phải "readout thuần"** — đó là con số `ogate` phải **nâng lên**
để pipeline (`RawProPath 0x02` + `ShadingItgPath 0x10`) kịp chạy mà không bắn INT-10h
(xem comment `ogate.c:2741`). Tức **toàn bộ pipeline** đang cần ~18.3 ms/frame.
Ở 50p chỉ có 20 ms ⇒ còn 1.7 ms cho develop 3840×2560 + H.264 encode + ghi thẻ.
**Không khả thi trên thực tế** trừ khi pipeline được tối ưu mạnh (không có kế hoạch nào như vậy).

---

## 3. Encoder: về lý thuyết thì chịu được

`3840×2560 = 38 400 macroblock/frame`

| fps | MB/s | Level cần |
|---|---|---|
| 25p | 960 000 | L6.0 đủ (MaxMBPS 1 835 008) |
| **50p** | **1 920 000** | **L6.1 bắt buộc** (L6.0 chỉ 1 835 008) |
| 60p | 2 304 000 | L6.1 |

`ogate` **đã có** group patch này (`og_r8_enc_hfr_cells`, `ogate.c:2669`) — nâng record
UHD 50p/60p từ level 52 → **61** cho cả H.264 và HEVC:

| Record | Bitrate có sẵn |
|---|---|
| H.264 UHD 50p IPB | **230 Mbps** |
| H.264 UHD 50p IPB Light | 120 Mbps |
| HEVC UHD 50p IPB | **340 Mbps** |
| HEVC UHD 50p IPB Light | 170 Mbps |

⇒ Phần encoder **không phải nút cổ chai**: 50p OG cần ~1.92 M MB/s, L6.1 cho 3.67 M.
Bitrate 230–340 Mbps đủ (25p đã đạt 118–137 Mbps thực tế).

---

## 4. Ngân sách patch: còn chỗ

- `MAX_PATCHES = 96` (`src/patch.h:127`) — các tài liệu cũ ghi 32/64 đều **lỗi thời**
- `ogate` hiện dùng khoảng **63** slot (19 nhóm `ogate_apply_cells/ogate_apply`)
- Vẫn còn ~30 slot ⇒ thêm 1–2 group cho timing 50p là **về mặt kỹ thuật làm được**

---

## 5. Ba đường, xếp theo khả năng

### Đường A — 4K 50p HFR **crop** (khuyến nghị thử trước) · khả năng **cao**
Đã có sẵn cả hai mảng:
- timing row 6 cho 50/60p: `0xE138D518` (T2), `0xE138DE28` (T6) — `ogate.c:2765`
- encoder record 50p L6.1: `og_r8_enc_hfr_cells`

Việc cần: bật `ogate.hfr`, chọn 4K 50p trong menu Canon, quay thử. Đây là **mode Canon
có sẵn**, không phải OG ⇒ rủi ro thấp nhất.

### Đường B — 4K 50p Open Gate (**đúng câu hỏi**) · khả năng **thấp**
Cần làm **tất cả** những việc sau, mỗi cái đều chưa có cơ sở:
1. Chế timing col13 fps0/1 (T0..T6) — không có số tham chiếu nào trong ROM
2. Chứng minh pipeline vừa 20 ms (hiện cần 18.3 ms chỉ cho readout+paths)
3. Patch 4K50p record từ 2160 → 2560 dòng (giống đã làm cho 25p)
4. Fix bug **400 dòng dưới rác** ở 25p trước — nếu 25p còn hỏng thì 50p vô nghĩa
5. Kiểm tra nhiệt: R8 thân nhỏ, Canon không cho 4K50 full-sensor có lý do

### Đường C — 4K 60p Open Gate · **bất khả thi**
Readout 3:2 = 18.28 ms > 16.67 ms. Không có cách nào bù.

---

## 6. Kết luận

- **4K 50p OG: khả năng ~10–20 %.** Không phải vì encoder (đủ sức) mà vì **thời gian readout
  + pipeline** chỉ còn 1.7 ms biên, và **không có timing 50p cho readout 3:2**.
- **4K 50p crop (HFR): khả năng cao**, hạ tầng đã có, nên thử trước để lấy số đo thật
  (T6 thực tế, nhiệt, có tụt frame không).
- **4K 60p OG: không thể.**

### Thứ tự đề xuất
1. Test **4K 50p crop** (đường A) — rẻ, chứng minh sensor + encoder + thẻ chịu được 50p
2. Fix **400 dòng rác** ở 25p OG — bug đang chặn chính Open Gate
3. Chỉ khi (1) và (2) sạch mới thử chế timing 50p cho col13 (đường B)

> Mọi con số ở trên lấy từ ROM (`gang100.bin`) và code `ogate.c`; **chưa có lượt máy nào**
> cho 50p. Các kết luận về "khả năng" là suy luận từ ngân sách thời gian, không phải quan sát.

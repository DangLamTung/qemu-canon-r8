# 4K 50fps + Open Gate trên R8 — có khả năng không?

Câu hỏi: có thể quay **3840×2560 (Open Gate 3:2) ở 50 fps** trên EOS R8 1.5.0 với `ogate` không?

Kết luận ngắn:

| Mục tiêu | Khả năng | Vì sao |
|---|---|---|
| **4K 50p Open Gate 3:2** (`3840×2560`) | **THẤP — ~20–30 %** | readout 3:2 đã tốn **18.28 / 20 ms** ⇒ còn **1.7 ms** cho develop+encode; và **không có** timing 50p cho readout 3:2 trong ROM |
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

Điểm mấu chốt — **đọc đúng nguồn của 18281 µs:** đó là timing **Photo 3:2 LV của Canon**,
`ogate` **copy nguyên** (comment `ogate.c:2741`: "copy Canon factory row 12 (Photo 3:2 LV,
Slot #0) timing verbatim ... T6=18281 us"). Nó **không phải** do `ogate` thổi lên.

⇒ 18.28 ms chính là **thời gian readout gốc của cảm biến ở chế độ 3:2 full-sensor**.
Nghĩa là cảm biến đọc 3:2 được **~54.7 fps** (1000/18.28) — đây là **trần thật của sensor**,
không phải giới hạn do firmware.

Ở 50p (20 000 µs) ⇒ cảm biến bận **91.4 %** thời gian, còn 1 719 µs cho blanking/exposure
overhead. Sát nhưng **nằm trong khả năng đã được chứng minh của sensor** (photo LV 3:2 vẫn
chạy được ở ~50 fps).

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

### Đường A — 4K 50p **crop** · KHÔNG phải Open Gate
Nói rõ để khỏi nhầm: crop 50p **không phải** Open Gate. Open Gate = đọc **toàn bộ** cảm biến
(3:2, 6000×4000 → 3840×2560). Crop = Canon chỉ đọc một cửa sổ (row 6, 4120 dòng), bỏ phần
trên/dưới ⇒ **góc nhìn hẹp hơn, không phải 3:2**.

Nên đường này **không thể tính là "đi đến OG 50p"**. Giá trị duy nhất của nó:
- đo xem thân máy có chịu được 50p ở quy mô 4K không (encoder L6.1, thẻ, nhiệt)
- xác nhận record 230/340 Mbps + L6.1 patch hoạt động

Hạ tầng đã có (timing row 6 cho 50/60p + `og_r8_enc_hfr_cells`), nên chạy được ngay — nhưng
kết quả **không** chứng minh OG 50p khả thi, vì readout khác hẳn (13.0 ms so với 18.28 ms).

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

- **4K 50p OG: khả năng ~20–30 %.** Sensor **về lý thuyết đủ** (readout 3:2 = 18.28 ms
  ⇒ trần ~54.7 fps, photo LV đã chứng minh), encoder đủ (491 Mpix/s ≈ 4K60). Cái thiếu là:
  (a) **không có timing 50p cho col13** phải tự chế, (b) biên chỉ 1.7 ms, (c) nhiệt.
- **4K 50p crop (HFR): khả năng cao**, nhưng **không phải Open Gate** — chỉ là phép đo
  khả năng phần cứng ở 50p, không chứng minh OG 50p khả thi.
- **4K 60p OG: không thể.**

### Thứ tự đề xuất (đã sửa sau khi bỏ nhầm lẫn crop = OG)
1. **Fix bug 400 dòng rác ở 25p OG** — Open Gate hiện **chưa sạch ở 25p**; 50p vô nghĩa khi 25p còn hỏng
2. Đo **T2/T6 thật** khi quay 25p OG sạch ⇒ biết còn bao nhiêu dư địa cho 50p
3. Chế timing col13 fps0/1 (T0..T6) cho 50p, thử 1 clip 3 giây, đọc INT-10h
4. (tuỳ chọn) 4K 50p crop chỉ để kiểm tra nhiệt/thẻ, **không** dùng làm bằng chứng cho OG

> Mọi con số ở trên lấy từ ROM (`gang100.bin`) và code `ogate.c`; **chưa có lượt máy nào**
> cho 50p. Các kết luận về "khả năng" là suy luận từ ngân sách thời gian, không phải quan sát.

---

## 7. "Vì sao Canon chạy được 4K60 mà timing ghi 18 ms?" — không mâu thuẫn

Đây là chỗ dễ nhầm nhất, và câu trả lời nằm ở **số dòng readout**, không phải fps.

Đọc 3 cặp `(T2, T6)` từ bảng timing trong ROM (`0xE138D5xx` / `0xE138DFxx`):

| Mode | T2 (số dòng đọc) | T6 (thời gian) | **µs/dòng** | Trần fps |
|---|---|---|---|---|
| `col13` native — 4K 30p của Canon | 1174 | 11 686 µs | 9.95 | 85.6 |
| `row12` — Photo 3:2 LV (**full sensor**) | **2068** | 18 281 µs | 8.84 | **54.7** |
| `row6` — HFR 50/60p (**crop**) | **1060** | 10 843 µs | 10.23 | 92.2 |
| `row6` patched 60p | 1120 | 13 000 µs | 11.61 | 76.9 |
| `row6` patched 50p | 1240 | 13 000 µs | 10.48 | 76.9 |

⇒ **T6 ≈ số dòng × ~9.5 µs.** Line rate gần như **hằng số**; thời gian readout chỉ phụ thuộc
**đọc bao nhiêu dòng**.

Vậy:

- **4K60 của Canon đọc ~1060 dòng** (crop: bỏ phần trên/dưới cảm biến) → **10.8 ms** ⇒ thừa
  chỗ trong frame 16.67 ms ⇒ chạy 60p được.
- **Open Gate đọc 2068 dòng** (toàn bộ chiều cao 3:2, binning 2×2 của 4000 dòng) →
  **18.3 ms** ⇒ 60p (16.67 ms) **không thể**, 50p (20 ms) **vừa đủ**.

### Ngân sách dòng ở line-rate ~9.5 µs

| fps | Frame | Số dòng đọc được tối đa |
|---|---|---|
| 60p | 16 667 µs | **~1754 dòng** ⟵ OG cần 2068 ⇒ **thiếu 314 dòng** |
| 50p | 20 000 µs | **~2105 dòng** ⟵ OG cần 2068 ⇒ **vừa đủ, dư 37 dòng (~1.7 ms)** |

**Kết luận:** con số 18.28 ms **chỉ đúng cho readout full-sensor 3:2** (2068 dòng). Nó không
mâu thuẫn với 4K60, vì 4K60 không đọc full sensor. Đây cũng chính là lý do Canon chỉ làm
50/60p ở dòng `row6` (1060 dòng) chứ không làm ở `row12` (2068 dòng).

Và nó cho thấy mức độ sát sao của OG 50p: **dư đúng 37 dòng (~1.7 ms)** — mọi overhead
(blanking, exposure, INT) đều phải nằm trong đó.

---

## 8. Tham chiếu quan trọng: 5D3 Full 4K RAW (có **overclock cảm biến** thật)

Repo: [`pawelzduniak-design/Canon-5d3-MagicLantern-4K`](https://github.com/pawelzduniak-design/Canon-5d3-MagicLantern-4K)
(README + `docs/TECHNICAL.md`). Đây là dự án đã **chạy thật** 3840×2160 12-bit lossless trên 5D3.

### 8.1 Overclock cảm biến — có thật, và làm được bằng phần mềm

Từ `docs/TECHNICAL.md` §1 (clock block `0xC0400000`):

| | Giá trị |
|---|---|
| Bật | ghi `0x1800` vào `0xC0400028`, rồi divider qua GPClk1: `0xC0400088`, `0xC040008C = 1` |
| Divider Canon | `/16` = `0x0001080F` |
| **Divider nhanh** | **`/12` = `0x0001060B` (32 MHz)**, chu kỳ × 12/16 |
| Trả lại | `0x028 = 0xFB`, `0x08C = 0`, `0x088 = 0` |
| ⛔ Cấm ghi | `0x0001060F`, `0x00010A0F` — **màn hình đen vĩnh viễn tới khi tắt máy** |
| Giới hạn | không dưới `/12`; **tối đa 3 phút/lần**, clip dừng ở **160 s hoặc 60 °C** |
| Tác dụng phụ | 8 kênh readout trôi lệch ±4.6 % ⇒ **sọc dọc**, phải sửa trên PC |

⇒ Tăng tốc readout **1.333×**, và đó là thứ khiến 5D3 quay được 4K (ở /16 thì không kịp).

### 8.2 Nhưng mode 4K của họ **là crop 1:1**, không phải open gate

`crop_rec` preset 15 "UHD 1:1 x5 (clock /12)": đọc **1:1 pixel** trong chế độ zoom x5,
raw frame **4000×2220**, ghi ra 3840×2160 từ (cột 152, dòng 60).

⇒ Họ **tránh** readout full-sensor bằng cách crop cửa sổ. Không có gì mâu thuẫn với phân tích
18.28 ms ở §7: full-sensor 3:2 vẫn là 2068 dòng, chậm hơn nhiều so với cửa sổ 2220 dòng 1:1.

### 8.3 Bài học lớn nhất cho R8: **encoder** mới là nút cổ chai tiếp theo

Họ đo được encoder lossless của Canon (chính engine `silent`/`mlv_lite` dùng):

```
5.038 ns/pixel + 0.231 µs/dòng + 128 µs/frame
= 42.42 ms cho 3840×2160  (frame period 23.976p = 41.71 ms)  ->  chậm 2 %
```

⇒ Phải **chia frame**: encoder nén 2096 dòng trên, capture channel ghi thô 64 dòng dưới
(tag `ROW2`), PC ghép lại (`row2conv`).

**Áp vào R8 OG 50p:**

| | Pixel/frame | Tải @fps | So với 4K60 (đã chứng minh được) |
|---|---|---|---|
| 4K UHD @60p | 8 294 400 | **497.7 Mpix/s** | 100 % (đây là mức R8 đã làm được) |
| **OG 3:2 @50p** | 9 830 400 | **491.5 Mpix/s** | **98.8 %** ⚠️ |
| OG 3:2 @60p | 9 830 400 | 589.8 Mpix/s | 118.5 % ❌ |

⇒ Nếu R8 nén lossless **nhanh hơn 5D3 khoảng 2.1×** thì OG 50p vừa đúng ngưỡng (98.8 % tải đã
chứng minh). Nếu không, **cần đúng trick chia frame như dự án 5D3** (nén phần lớn, ghi thô
phần còn lại). Đây là **giới hạn mới, độc lập với readout**.

### 8.4 Ngân sách mới cho OG 50p trên R8 (nếu tìm được clock divider của DIGIC X)

| Nút thắt | Trước | Sau khi overclock 1.333× |
|---|---|---|
| Readout full-sensor 3:2 | 18.28 ms (91 % của 20 ms) | **13.71 ms (69 %)** ✅ thoải mái |
| **Encoder** | ~? | **98.8 % tải 4K60** ⚠️ sát |
| Nhiệt | — | **60 °C / 3 phút** như 5D3 (thân R8 còn nhỏ hơn) |
| Sọc dọc | — | có, phải sửa trên PC |

⇒ **Kết luận điều chỉnh:** overclock cảm biến **làm readout hết thành vấn đề**, nhưng đẩy
encoder thành nút cổ chai (98.8 %) và nhiệt thành giới hạn cứng.

### 8.5 Việc phải làm nếu muốn đi hướng này trên R8

1. **Tìm clock block của DIGIC X** — R8 không dùng `0xC0400000` như DIGIC 5. Cần quét ROM tìm
   các write vào vùng clock (giống cách 5D3 tìm ra `0xC0400028` + GPClk1).
2. Xác định word divider tương ứng (cấu trúc `0x00010X0Y` của DIGIC 5 chưa chắc giống DIGIC X).
3. **Đo nhiệt** trước: R8 thân nhỏ, Canon giới hạn 4K60 ở crop có lý do nhiệt.
4. Chỉ sau đó mới bàn tới 50p.

> Rủi ro: đây là mức hack sâu nhất (đổi clock phần cứng). Dự án 5D3 ghi rõ có thể **treo máy
> phải tháo pin**, và một số word divider làm **hỏng hình vĩnh viễn tới khi tắt máy**.

---

## 9. Đối chiếu quyết định: R6 (cùng DIGIC X) đã làm Open Gate 4K — và **loại 50p**

Nguồn: [`simoneluconi/magiclantern-eosr`](https://github.com/simoneluconi/magiclantern-eosr),
[`docs/r6/OPEN-GATE-INTERNALS.md`](https://github.com/simoneluconi/magiclantern-eosr/blob/main/docs/r6/OPEN-GATE-INTERNALS.md)
(R6 firmware 1.9.0, cùng thế hệ DIGIC X). Đây là port ML **đầu tiên đổi được hình học readout
cảm biến trên DIGIC 6/7/8/X** — tức đúng bài toán của `ogate` nhưng đã chạy thật.

### 9.1 Họ làm được gì

| | R6 open gate |
|---|---|
| Frame | 3:2 **4096×2736** (toàn bộ vùng 5472×3648) hoặc 4:3 3840×2880 |
| fps | **25p / 29.97p / 23.98p — CHỈ vậy** |
| Codec | HEVC 10-bit 4:2:2 hoặc H.264, **level 6.1**, bitrate ×1.267 |
| Ghi rõ là KHÔNG có | "**50p and up**", crop modes, ALL-I, 24.00p, RAW video, Movie digital IS |

### 9.2 Cách họ làm — **không overclock**, mà dùng slot readout nhanh có sẵn

> "Stock 4K ≤30p uses **slot 10**, with a line time (HD) of 1140 ticks of 27 MHz (42.2 µs). …
> **Slot 9 (Canon's 4K 50/59.94p) reads at HD 524 (19.4 µs).** … slot 9 can read all 3768 rows …
> using only Canon register values."

⇒ Trên DIGIC X **đã có sẵn một readout slot nhanh gấp đôi** (slot của 4K50/60p). Họ mượn slot
đó để đọc toàn chiều cao, rồi **giảm tốc line time** (HD 524 → 576) để tránh tràn FIFO.
Không cần đổi clock.

### 9.3 Vì sao **50p không thể** — đúng bằng số của chúng ta

Toàn chiều cao = **3768 dòng**, đọc 4 dòng mỗi HD ⇒ **942 HD**.
- Ở HD 576 (21.3 µs): readout = 942 × 21.3 = **20.1 ms**
- Frame 25p = 40 ms ⇒ **thoải mái**
- Frame 50p = **20 ms** ⇒ readout **đã bằng/vượt** frame period ⇒ **không thể**

Đây chính là kết luận mình đưa ra ở §7 cho R8 (2068 dòng × 8.84 µs = 18.28 ms, 50p còn 1.7 ms),
nhưng giờ có **bằng chứng từ một body DIGIC X đã chạy thật**: họ cũng dừng ở 25/30p và ghi rõ
50p là không có.

### 9.4 Hệ quả cho R8

| | R6 (đã chứng minh) | R8 (suy ra) |
|---|---|---|
| Open gate 4K ở 25/30p | ✅ chạy được | khả thi (ogate đã đi đúng hướng) |
| Open gate 4K ở 50p | ❌ **bị loại** | ❌ **gần như chắc chắn không** |
| Cần overclock sensor? | **không** — dùng slot HFR có sẵn | cũng **không cần** cho 25/30p |
| Giới hạn thật | readout time vs frame period | y hệt |

⇒ **Hạ ước lượng OG 50p từ ~20–30 % xuống < 5 %.** Không phải vì code mà vì
readout full-height đã xấp xỉ frame period của 50p, và một body DIGIC X mạnh hơn R8 đã thử và loại.

### 9.5 Bài học tích cực để port sang R8

R6 chứng minh **đường đúng cho Open Gate trên DIGIC X không phải overclock** mà là:
1. Tìm **slot readout nhanh** (của 4K50/60p) — trên R8 tương ứng `row 6` (`T6=10843 µs`, 1060 dòng)
2. Dùng **giá trị register của Canon** ở một mode đọc toàn chiều cao (R6 dùng "still mode 3")
3. Giảm tốc line time để tránh HEAD BUFFER FULL
4. Sửa các "cửa sổ kết thúc sớm" (AE window, AF grid, shading) — trên R6 đây là nguyên nhân
   cuối cùng của lỗi Err 70 ngẫu nhiên

Và: **R6 cũng dùng Canon CRM encoder** cho RAW video (23.98–59.94p) — xác nhận hướng C-RAW của
mình là đúng hướng trên DIGIC X.

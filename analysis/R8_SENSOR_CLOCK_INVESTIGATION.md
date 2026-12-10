# R8 — đào vào tầng clock cảm biến (kết quả vòng 1)

Mục tiêu: tìm tầng clock của cảm biến trên R8, theo cách dự án 5D3 đã làm
([Canon-5d3-MagicLantern-4K](https://github.com/pawelzduniak-design/Canon-5d3-MagicLantern-4K)),
để xem có thể overclock readout và mở đường cho Open Gate 50p hay không.

Trạng thái: **chưa tìm ra register divider của cảm biến**, nhưng đã giải mã được **format word
clock** và tìm được **bảng clock-period lớn** trong ROM. Ghi lại chính xác cái gì đã biết,
cái gì chưa, để vòng sau đi tiếp không lặp lại.

---

## 1. Cách 5D3 làm (để đối chiếu)

Từ `docs/TECHNICAL.md` §1 của dự án 5D3:

| | Giá trị |
|---|---|
| Clock block | `0xC0400000` |
| Bật | `*(0xC0400028) = 0x1800`, rồi GPClk1: `*(0xC0400088)`, `*(0xC040008C) = 1` |
| Word `/16` (Canon) | `0x0001080F` |
| Word `/12` (fast) | `0x0001060B` |
| Trả lại | `0x028 = 0xFB`, `0x08C = 0`, `0x088 = 0` |

---

## 2. Đã giải mã **format word clock** — và kiểm chứng được

Giả thuyết: `word = 0x00010000 | period`, trong đó `period` (12 bit thấp) tỉ lệ nghịch với
tần số.

Kiểm chứng bằng chính cặp word của 5D3:

| Word | period (12 bit) | Tỉ lệ |
|---|---|---|
| `0x0001080F` (/16) | **2063** (`0x80F`) | |
| `0x0001060B` (/12) | **1547** (`0x60B`) | 2063 / 1547 = **1.3335** |

So với 16/12 = **1.3333** ⇒ **khớp**. Vậy encoding đã chốt:

```
word = 0x00010000 | period        (period càng nhỏ = clock càng nhanh)
```

Đây là kết quả quan trọng nhất của vòng này: **nếu R8 dùng cùng format, overclock = ghi một
word có period nhỏ hơn.**

---

## 3. R8 có **bảng clock-period** trong ROM

Quét `gang100.bin` tìm mọi word dạng `0x0001xxxx` (mask `0xFFFFF000 == 0x00010000`):

| | |
|---|---|
| Vùng | **`0xE0E89FFC` .. `0xE0E8D3E0`** (≈ 13 KB) |
| Số entry | **268** word period (134 record × 2 word/record) |
| Stride record | **40 byte (0x28)** |
| Period | **2 .. 4053**, 131 giá trị khác nhau |
| Entry period lớn nhất | `0xE0E8C760` (period 4053) |
| Entry period nhỏ nhất | `0xE0E8CFCC` (period 2) |

### Cấu trúc record (40 byte) — đọc từ ROM

```
+0x00: period word        vd 0x00010675
+0x04: id/count           vd 0x000000A1
+0x08: 0x00007FFF
+0x0C: 0
+0x10: 0
+0x14: id                 vd 0x00000159
+0x18: id (lặp lại)
+0x1C: 0
+0x20: checksum/hash      vd 0x00009A8A
```
id tăng dần theo record (0x159, 0x15A, …) ⇒ đây là **bảng có kiểm tra/đánh số**, nhiều khả
năng là bảng cấu hình clock/PLL được duyệt tuần tự.

### ⚠️ Đã kiểm tra: vùng này là **DATA thuần**, không phải code

Lần đầu thấy 19 literal trỏ vào vùng với **địa chỉ lẻ** (`0xE0E8A251`, `0xE0E8B981`,
`0xE0E8BF81`) nên tưởng là Thumb function. Disassemble tại đúng các địa chỉ đó:

```
e0e8a250: 984f  ldr r0,[sp,#316]     ; rồi toàn 0x0000 (padding)
e0e8b980: 7fff  ldrb ...             ; rồi toàn 0x0000
e0e8bf80: 010a  lsls ...             ; rồi toàn 0x0000
```

⇒ **không có code**. Vùng `0xE0E89FFC..0xE0E8D3E0` là **một bảng dữ liệu lớn**, các "địa chỉ
lẻ" chỉ là giá trị dữ liệu tình cờ trông giống pointer.

### ⚠️ Bảng có dấu hiệu là **blob tham số đã serialize/kiểm tra** (có thể mã hoá)

Bằng chứng:
- mỗi record 40 byte có **id tăng dần** (0x159, 0x15A, …) và **checksum** (`0x9A8A`, `0x53C6`,
  …) — không phải bảng C thông thường
- magic `0x55AA` xuất hiện ở đầu một số record
- không có **bất kỳ** tham chiếu code nào tới base (không literal, không `ADR`, không
  `MOVW/MOVT`)

⇒ Khả năng cao đây là **blob tham số được Canon giải mã/kiểm tra lúc boot**, không phải bảng
tra cứu trực tiếp. Nếu vậy muốn sửa phải tìm **code giải mã** — khó hơn nhiều so với 5D3
(5D3 ghi thẳng một word vào GPClk).

### Hệ quả cho mục tiêu overclock
Đường "đọc bảng → tìm word chậm/nhanh → ghi" **không đi thẳng được**. Cần:
1. tìm code giải mã blob (hàm nào đọc vùng `0xE0E8xxxx`), hoặc
2. bỏ qua blob, đi thẳng vào **hàm setup mode** (`0xE060BB40`) và các helper `0xE07Fxxxx`
   để tìm chỗ ghi clock của sensor.

---

## 4. Đã tìm được bảng **sensor timing** và hàm setup mode

| Vùng | Vai trò |
|---|---|
| `0xE138CFC4, 0xE138D208, 0xE138D44C, 0xE138D690, 0xE138D8D4, 0xE138DB18` | **6 block timing**, mỗi block 0x244 byte |
| `0xE0B27074` | **bảng 6 con trỏ** trỏ tới 6 block trên |
| `0xE060BB40` | **hàm setup sensor mode**: switch trên mode id `0x33/0x34/0x41..0x44/0x841…`, gọi các helper `0xE07F5CD2`, `0xE07FB884`, `0xE07FC90A`, `0xE07F5BD2` |

Đây là nơi **gần nhất** với việc lập trình clock: hàm setup mode là chỗ Canon chọn timing
(T0..T6) và nhiều khả năng cũng chọn clock cho mode đó.

Các entry timing đã biết từ `ogate`:
- `0xE138D180/0xE138D184` — T0 VTOTAL (col13, fps2/3/4)
- `0xE138D518` — T2 60p/50p (row6)
- `0xE138DF18/0xE138DF1C` — T6 readout µs

---

## 5. **Không** port được thẳng từ 5D3: LCLK `0xC0400008` không dùng được trên DIGIC X

ML hiện tại (`src/debug.c:2028`) chỉ đọc LCLK trên DIGIC 4/5:

```c
#else // Digic 45 (3?)
    if (!(MEM(0xC0400008) & 0x2)) return; // this routine requires LCLK enabled
#endif
```

và comment ở trên: *"Most likely, all D678X cams don't want this read."* ⇒ **DIGIC X không
dùng `0xC0400008`** (hoặc đọc vào là không an toàn) ⇒ clock block của R8 **không** ở cùng chỗ
như 5D3, hoặc có layout khác.

Kiểm tra thêm trong ROM R8:
- **Không có** `MOVW/MOVT` nào tạo ra `0xC040xxxx`.
- 37 literal nằm trong `0xC0400000..0xC0400FFF` nhưng kiểm tra từng cái đều là **dữ liệu
  float** (vd `0xC0400000` = float −3.0) hoặc **false positive do lệch alignment** trong
  pointer table. ⇒ **không có truy cập clock block `0xC040xxxx` thật** trong code R8.

---

## 6. Việc cần làm tiếp (theo thứ tự)

1. **Tìm register divider của sensor trên R8.** Cách rẻ nhất: trace hàm setup mode
   `0xE060BB40` → các helper `0xE07Fxxxx` (nhiều khả năng là read/write sensor register) →
   tìm chỗ ghi một word dạng `0x00010xxx` hoặc một period value.
2. **Tìm consumer của bảng `0xE0E89FFC..`**: disassemble các hàm quanh `0xE0E8A251`,
   `0xE0E8B981`, `0xE0E8BF81` (các Thumb function nằm trong cùng vùng) — một trong số đó
   gần như chắc chắn là hàm tra bảng.
3. **Xác định đơn vị của `period`**: 2063 ↔ /16 trên 5D3. Nếu R8 dùng cùng thang, tìm word
   period mặc định của sensor (có thể nằm trong bảng trên) rồi thử giảm ~1.33×.
4. **Đo nhiệt và rủi ro trước khi ghi**: dự án 5D3 ghi rõ có word làm **đen hình tới khi tắt
   máy**, và treo máy phải tháo pin.

---

## 7. Trạng thái tổng hợp

| Hạng mục | Trạng thái |
|---|---|
| Format word clock | ✅ **đã giải mã + kiểm chứng** (`0x00010000 \| period`) |
| Bảng clock-period trong ROM R8 | ✅ tìm thấy (`0xE0E89FFC..0xE0E8D3E0`, 268 entry, stride 40B) |
| Sensor timing table + hàm setup mode | ✅ tìm thấy (`0xE0B27074`, `0xE138CFC4…`, `0xE060BB40`) |
| Register divider của sensor R8 | ❌ **chưa tìm ra** |
| Consumer của bảng clock | ❌ chưa xác định |
| Clock block `0xC0400000` trên R8 | ❌ không tồn tại / không truy cập được (khác 5D3) |
| Thử trên máy | ❌ chưa (và chỉ nên thử sau khi có bước 1–2) |

> Mọi kết luận trên là từ `objdump` + đọc bytes `gang100.bin`, **chưa có lượt máy nào**.

---

## 8. KẾT LUẬN TẦNG: DIGIC X **không có clock divider kiểu 5D3** — "clock sensor" = **line time**

Đây là kết quả quyết định của vòng 2, lấy từ tài liệu R6 (cùng DIGIC X) + đối chiếu ROM R8.

### 8.1 Trên DIGIC X, tốc độ readout được đặt bằng **line time**, không phải GPClk

Từ [`magiclantern-eosr/docs/r6/OPEN-GATE-INTERNALS.md`](https://github.com/simoneluconi/magiclantern-eosr/blob/main/docs/r6/OPEN-GATE-INTERNALS.md):

> "Stock 4K ≤30p uses **slot 10**, with a line time (HD) of **1140 ticks of 27 MHz (42.2 µs)** …
> **Slot 9 (Canon's 4K 50/59.94p) reads at HD 524 (19.4 µs)**."

Và bảng register của họ:

| Register | Ý nghĩa |
|---|---|
| **CMOS 0x041 / 0x043** | **line time** (sensor nhận qua I2C) |
| **DIGIC D2408198 / D240819C** | line time phía HEAD |
| CMOS 0x027–0x02E | Canon tự dựng lại từ timing cells |
| D2413064 | readout HD − 1 |
| D24124C0 / D2412B04 | cửa sổ readout HEAD |

⇒ **Không có "GPClk divider" như 5D3.** Trên DIGIC X, "clock cảm biến" trong thực tế =
**line time (số tick HD của 27 MHz)**; muốn readout nhanh hơn thì **giảm line time**, tức ghi
**CMOS 0x041/0x043** (= register PLL/line của chính cảm biến) và mirror xuống HEAD.

Điều này giải thích vì sao dò `0xC040xxxx` trên R8 **không có kết quả**: đúng là không có
clock block đó để dùng.

### 8.2 R8 dùng **cùng block HEAD D24xxxx** — đã xác nhận bằng literal

| Register | R6 | R8 | Bằng chứng trên R8 |
|---|---|---|---|
| readout HD − 1 | `0xD2413064` | **có** | literal `0xD2413064` @ `0xE0B70CE8` |
| BUF_A | `0xD2410500` | **có** | literal `0xD2410500` @ `0xE055B050` |
| EDMAC | `0xD243xxxx` | có | `RAW_LV_EDMAC_CHANNEL_ADDR = 0xd2430200` |
| Số literal trong `0xD2400000..0xD24FFFFF` | — | **6182** | quét ROM |

⇒ **R8 và R6 chung kiến trúc HEAD/sensor interface** ⇒ mọi kết luận về cơ chế từ R6
**áp được sang R8**.

### 8.3 Hàm lập trình timing readout trên R8

`0xE0B70C10` — nhận `(rows, ...)`, tính chuỗi giá trị dòng và gọi helper `0xE0B70598` để ghi
xuống HEAD; literal pool của nó chứa **`0xD2413064`** (readout HD−1) ⇒ đây chính là hàm đặt
**line time + số dòng readout** cho một mode. Đây là nơi "clock sensor" thực sự được lập trình
trên R8.

### 8.4 Vậy muốn "overclock" cảm biến R8 thì làm gì

1. Tìm **giá trị line time hiện tại** của từng slot: đọc CMOS `0x041/0x043` và HEAD
   `D2408198/0x19C` lúc chạy (runtime), hoặc tìm blob FIX property mà Canon copy vào DRAM
   lúc boot (R6: **0x10003 = CMOS, 0x10004 = DIGIC/HEAD**).
2. So các slot: trên R6 chênh **1140 vs 524 tick (2.18×)**. Trên R8, bảng timing ROM cho thấy
   `row6` (HFR) đọc 1060 dòng trong 10843 µs (10.2 µs/dòng) vs `row12` (photo 3:2) 2068 dòng
   trong 18281 µs (8.84 µs/dòng) — **line rate xấp xỉ nhau**, khác biệt chủ yếu là **số dòng**.
3. Thử giảm line time = ghi số tick nhỏ hơn vào CMOS 0x041/0x043 + HEAD tương ứng, trong giới
   hạn cảm biến chấp nhận. Đây là phép thử **có rủi ro**: sai sẽ **đen hình tới khi tắt máy**
   (bài học 5D3) hoặc treo.

### 8.5 Trạng thái goal

| Hạng mục | Trạng thái |
|---|---|
| "Clock sensor" trên DIGIC X là gì | ✅ **đã xác định**: line time (HD ticks), không có divider kiểu 5D3 |
| Register điều khiển | ✅ CMOS `0x041/0x043`, HEAD `D2408198/0x19C`, `D2413064` |
| R8 có cùng kiến trúc? | ✅ xác nhận bằng literal (`0xD2413064`, `0xD2410500`) |
| Hàm lập trình timing trên R8 | ✅ `0xE0B70C10` + helper `0xE0B70598` |
| **Giá trị line time thực tế của R8** | ❌ cần **runtime** (DRAM blob FIX property 0x10003/0x10004) |
| Thử giảm line time | ❌ chưa — cần máy + cực kỳ thận trọng |

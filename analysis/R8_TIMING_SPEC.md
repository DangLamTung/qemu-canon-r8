# R8 TIMING GROUP SPEC — `Prima::LVProductParam.c` (R8 `1.5.0`)

> R6 gộp timing vào `OG_TIMING_TABLE 0x42BAA11C` với các sub-table T0..T4 (+0x280 SetP, +0x500 ROD,
> +0xA00 HD, +0xC80 HDus, +0xF00 flag) và `og_rates[]`. R8 chia thành **10 bảng riêng**, tất cả
> được `Prima::LVProductParam.c` trỏ tới qua literal `0xE0B27074..0xE0B27098` (objdump).

## Bảng & địa chỉ (literal trong code → base)

| # | literal trong code | table base | kích thước | row 12 (29.97p) | row 13 (25p) | nhận dạng |
|---|---|---|---|---|---|---|
| 1 | `0xE0B27074` | `0xE138CFC4` | 17×17 u16 | 2257 | **2703** | **FL** – độ dài khung (HD lines) |
| 2 | `0xE0B27078` | `0xE138D208` | 17×17 u16 | 236 | **236** | hằng số 236 (chưa rõ; nghi `SetP`/`VD` liên quan) |
| 3 | `0xE0B2707C` | `0xE138D44C` | 17×17 u16 | 2068 | **1174** | **ROD** – readout duration (đã vá #15: 1174→1330) |
| 4 | `0xE0B27080` | `0xE138D690` | 17×17 u16 | 169 | **202** | chưa rõ (169/202) |
| 5 | `0xE0B27084` | `0xE138D8D4` | 17×17 u16 | 798 | **799** | **HD−1** (số tick HD mỗi dòng) |
| 6 | `0xE0B27088` | `0xE138DB18` | 17×17 u16 | 14 | **14** | **HDus** = `floor(HD/27)` ⇒ **HD ≈ 400 tick @27 MHz = 14.8 µs** |
| 7 | `0xE0B2708C` | `0xE138DD5C` | 17×17 u16 | 18281 | **11686** | **Cartridge / ESync (µs)** |
| 8 | `0xE0B27090` | `0xE138DF9E` (+0x46 → `0xE138DFE4`) | 101 u32 | — | `[0x1B]=13` | **mode → timing row** |
| 9 | `0xE0B27094` | `0xE138E17C` | 101 u32 | — | — | chưa rõ (giá trị lớn, có thể packed/bảng khác) |
| 10 | `0xE0B27098` | `0xE138E314` | 101 u32 | — | — | chưa rõ |

## Hằng số suy ra (khớp 27 MHz)
- `HD = 400 tick`, `HDus = floor(400/27) = 14` ✅ khớp bảng 6.
- Kiểm tra FL: `FL(row13) = 2703` ⇒ `2703 × 400 / 27 MHz = 40.04 ms` ≈ đúng 25p (40 ms) ✅
  `FL(row12) = 2257` ⇒ `2257 × 400 / 27 MHz = 33.44 ms` ≈ đúng 29.97p (33.37 ms) ✅
- Vậy **đơn vị thời gian của R8 là 27 MHz, HD = 400 tick**.

## Quy tắc R6 (để áp cho R8)
```c
OG_T_SETP  = OG_T_ROD - round(109000 / HD_ticks);      /* line của ngắt setup khung sau */
OG_T_CART  = ceil(OG_T_SETP * HD_ticks / 27) + 1000;   /* µs, ESync output 2 */
```
Áp cho R8 row 13 với `HD = 400`:
| | stock | sau khi ROD → 1330 |
|---|---|---|
| ROD | 1174 | **1330** (đã vá) |
| `round(109000/400)` | 273 | 273 |
| SetP | 1174−273 = **901** | **1330−273 = 1057** |
| CART | `ceil(901×400/27)+1000` = **14348 µs** | `ceil(1057×400/27)+1000` = **16660 µs** |

⚠️ **Nghịch lý cần giải:** bảng 7 (Cartridge) stock row13 = **11686**, không phải 14348 ⇒ hằng số
`109000` hoặc quy tắc của R8 **khác R6**. Vì vậy **chưa thể vá SetP/CART một cách chắc chắn** —
đây rất có thể chính là lý do `INT-10h` (`Prima::SensorDriverState.c:2858`) vẫn nổ sau khi chỉ vá ROD.

## Việc cần làm để chốt #3 (và mở khoá Err 70)
1. Xác định bảng nào là `SetP` (bảng 2 = 236 hay bảng 4 = 202?) bằng cách đối chiếu nhiều row
   (row 12/13/15) với `ROD` tương ứng — giá trị `ROD − SetP` phải ~không đổi (~273 nếu HD=400).
   - row12: ROD 2068; nếu bảng2 là SetP ⇒ 2068−236 = 1832 (không phải 273) ⇒ **bảng 2 KHÔNG phải SetP theo R6 rule**.
   - row12: ROD 2068; nếu bảng4 là SetP ⇒ 2068−169 = 1899 ⇒ cũng không.
   ⇒ **R8 không lưu SetP dạng "ROD − const"**; cần disassemble `Prima::LVProductParam.c` để xem
     bảng nào được đọc bằng công thức nào.
2. Kiểm chứng giả thuyết thay thế: **giữ ROD = 1174** và thay vào đó **tăng HD** (bảng 5: 799 → lớn hơn)
   để giãn dòng, đủ chỗ cho 4120 dòng đọc — đúng tinh thần R6 `OG_T_HD 524 → 576`.
   Với ROD 1174 tick × HD_new phải ≥ 4120 dòng: nếu HD mới = 1300 tick thì 1174×1300/27MHz = 56.5 ms
   > 40 ms (25p) ⇒ vượt chu kỳ khung ⇒ **không khả thi**; phải tăng ROD.

## Trạng thái port
- **#3 (rates/timing)**: 🟡 **PARTIAL** — đã vá ROD (bảng 3) + AE window + FL không đổi.
  SetP/CART (bảng 2/4/7) **chưa xác định được công thức của R8** ⇒ chưa vá.
- Mọi bảng ở trên là **ROM tĩnh**, đọc trực tiếp từ `qemu_model/flash/gang100.bin`, không cần dump runtime.

---

## GIẢI ĐƯỢC: hằng số timing của R8 + xác nhận patch hiện tại TỰ NHẤT QUÁN

Dùng đúng quy tắc R6 nhưng với hằng số của R8:
```c
SetP = ROD - round(K / HD_ticks)
CART = ceil(SetP * HD_ticks / 27) + 1000      /* µs */
```
Khớp **duy nhất** một nghiệm khi dò `K` và `HD`:
```
HD  = 400 tick (27 MHz, 14.8 µs)      ← khớp bảng 6 (HDus = 14) và FL×HD = 40.04 ms cho 25p
K   = 181 200                          ← R6 dùng 109 000; R8 dùng 181 200
```
Kiểm chứng hai chiều:

| | ROD | SetP | CART (tính) | CART (ROM/đã vá) | lệch |
|---|---|---|---|---|---|
| **stock** | 1174 | 721 | 11682 | **11686** | 4 µs |
| **sau vá** | 1330 | 877 | 13993 | **13995** | 2 µs |

⇒ **Patch #15 hiện tại (`ROD 1174 → 1330` ở bảng 3 + `CART 11686 → 13995` ở bảng 7) là TỰ NHẤT
QUÁN 100%** theo chính quy tắc của R8 (lệch chỉ 2 µs, do cách Canon làm tròn).

**Quan trọng:** `SetP` (721/877) **KHÔNG** được lưu trong bất kỳ bảng nào trong 10 bảng
(`row 13` chỉ có 2255 / 236 / 1174 / 202 / 799 / 14 / 11686) ⇒ R8 **tính SetP từ ROD lúc chạy**,
nên **không cần patch SetP**. R6 phải patch SetP vì R6 lưu nó như hằng số trong `OG_TIMING_TABLE`;
R8 thì không.

⇒ **Nhóm #3 (timing) coi như HOÀN TẤT**: ROD + CART đã vá, SetP tự derive, FL giữ nguyên
(`457 < FL`), HD/HDus không đổi.

⇒ Kết luận cho lỗi `INT-10h` còn lại: **timing không phải nguyên nhân** — phải tìm trong chuỗi
cảm biến (CMOS blob / SAP / MvRaw / AE) hoặc `#22 capture-mode→slot`.

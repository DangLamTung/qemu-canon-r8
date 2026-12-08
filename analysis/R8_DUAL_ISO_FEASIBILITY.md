# Dual ISO trên Canon EOS R8 1.5.0 (DIGIC X) — khảo sát tính khả thi

> Mục tiêu: chụp **Dual ISO** (nửa số dòng cảm biến ở ISO thấp, nửa ở ISO cao) để tăng DR thật ~2 stop,
> rồi merge bằng `cr2hdr`/`mlv_snd`... (thực tế: `cr2hdr` cho ảnh, `dualisovideo` cho MLV).
> **Trạng thái: khảo sát tĩnh xong. Chưa patch gì.**

---

## 1. Vì sao `dual_iso` upstream không chạy được trên R8

`modules/dual_iso/dual_iso.c` (1657 dòng) **không** bị gate bởi `CONFIG_DUAL_ISO`; nó biên dịch được
và module link **0 symbol thiếu**, nhưng **không làm gì** vì thiếu các macro nền tảng:

| Macro cần | Ý nghĩa | R8 có? |
|---|---|---|
| `FRAME_CMOS_ISO_START / _SIZE / _COUNT` | địa chỉ + kích thước + số phần tử của **mảng ISO cho movie** | ❌ |
| `PHOTO_CMOS_ISO_START / _SIZE / _COUNT` | như trên cho ảnh | ❌ |
| `CMOS_ISO_BITS`, `CMOS_FLAG_BITS`, `CMOS_EXPECTED_FLAG` | layout bit của "gói lệnh" ADTG (ví dụ 200D: `unk | ADTG reg | ISO3..0 | flags`) | ❌ |

Nghĩa là: code có sẵn, nhưng **chưa ai tìm ra địa chỉ mảng ISO và format gói lệnh của DIGIC X**.

---

## 2. R8 có "tương đương ADTG" — và nó trông thế nào (đã xác minh)

DIGIC X không có ADTG. ISO/gain được nạp bằng **danh sách ghi CMOS dạng {địa chỉ, giá trị}**
mà driver SensorMode dựng ra trước mỗi frame:

### 2.1 Chuỗi hàm (từ log string → code)
| Hàm | Địa chỉ | Vai trò |
|---|---|---|
| `IMAGER_GetCmosGainAddr` (I/O wrapper) | `0xE02FC51E` | log + tail-call impl |
| impl | **`0xE0B718B2`** | `mode < 17` else "ILLEGAL SensorMode"; `TBB` 17 nhánh; trả con trỏ gain structure |
| nơi **dựng danh sách ghi** | **`0xE0B71B60`–`0xE0B71C40`** | copy từng entry {addr, value} vào output list |
| `IMAGER_SetCmosSkipPoint` | `0xE02FC5D2` (wrapper) | đặt điểm skip dòng |
| `FA_GetCmosGainAddr`, `GetCmosGainData` | `0xE02FFEB4`, `0xE0BF6390` | API factory (đọc) |

### 2.2 Cấu trúc entry (đọc từ disassembly `0xE0B71BEA`–`0xE0B71C3E`)
```asm
ldrd r3,r2,[r1]           ; r3 = địa chỉ thanh ghi, r2 = giá trị thô
ubfx r2,r2,#0,#20         ; chỉ giữ 20 bit thấp  <-- GIÁ TRỊ 20 BIT
orr  r2,r2,#0x400000      ; gắn tag (bank/sequence)
strd r3,r2,[r4]           ; thêm vào danh sách ghi
ldrd r3,r2,[r1,#0x50]     ; entry kế tiếp, STRIDE = 0x50 = 80 byte
ldrd r3,r2,[r1,#0xA0]
...
```
⇒ **gain structure = mảng entry stride 80 byte, mỗi entry là cặp {addr, value-20bit}**.

### 2.3 Bảng thật trong ROM (đã dump)
| Bảng | Địa chỉ | Nội dung mẫu |
|---|---|---|
| CMOS write table A | **`0xE103B820`** | 10 entry `addr=0x00910100 val=0x00300` rồi 8+ entry `addr=0x00010006 val=0` |
| CMOS write table B | **`0xE1036320`** (=`0xE10362D8+0x48`) | cùng dạng: 8 entry `0x00910100 = 0x300` |
| RAM copy A | **`0x14D00000`** | literal @`0xE0B71D44` |
| RAM copy B | **`0x14F00000`** | literal @`0xE0B71D48` |

**Điểm quan trọng:** các entry **lặp theo nhóm** (10 dòng cùng `0x00910100=0x300`, rồi nhiều dòng
cùng `0x00010006=0`) — đúng hình thái **một chuỗi ghi theo dòng/khối dòng**. Đây chính là thứ Dual ISO cần:
nếu thay giá trị ở các entry lẻ/chẵn bằng 2 mức gain khác nhau ⇒ **hai nửa số dòng ở hai ISO khác nhau**.

---

## 3. Kết luận khả thi (mức tin cậy)

| Câu hỏi | Kết luận | Chắc chắn |
|---|---|---|
| R8 có cơ chế ghi gain theo dòng? | **Có** — bảng {addr, 20-bit value} lặp theo nhóm dòng | ✅ (disasm + dump) |
| Dual ISO khả thi về mặt cấu trúc? | **Có khả năng** — cùng nguyên lý "patch dữ liệu, không patch code" như DIGIC 4/5 | ⚠️ trung bình |
| Đã biết entry nào là **ISO/gain**? | **Chưa** — `0x00910100` và `0x00010006` chưa được xác định vai trò | ❌ |
| Đã biết ai **cập nhật** bảng khi đổi ISO? | **Chưa** — cần tìm code ghi vào `0x14D00000`/`0x14F00000` | ❌ |

---

## 4. Việc cần làm tiếp (theo thứ tự)

1. **Xác định vai trò `0x00910100` / `0x00010006`**: tìm code đọc/ghi 2 địa chỉ này; đối chiếu với log
   `[OrcaDS_Init] InputBitDepth(%d)`, `CMOS` … Hoặc thực nghiệm: đổi ISO trên máy, dump bảng
   (`ogprobe`-style) xem entry nào đổi giá trị ⇒ đó là entry gain.
2. **Tìm updater**: quét lệnh `STR`/`STRD` tới `0x14D00000` và `0x14F00000` để thấy hàm nào ghi bảng
   theo ISO. Nếu Canon copy template ROM → RAM rồi patch giá trị, thì Dual ISO chỉ cần patch **giá trị
   trong RAM copy** tại thời điểm trước khi frame được nạp (giống `patch_cmos_iso_values_200d()`).
3. **Điền macro cho R8** trong `platform/R8.150/dual_iso.h`:
   ```
   PHOTO_CMOS_ISO_START  = <địa chỉ RAM copy, vd 0x14D00000 + offset>
   PHOTO_CMOS_ISO_SIZE   = 8        /* 8 byte/entry {addr, value} */
   PHOTO_CMOS_ISO_COUNT  = <số entry theo chiều dọc>
   CMOS_ISO_BITS / CMOS_FLAG_BITS / CMOS_EXPECTED_FLAG = <layout 20-bit + tag>
   ```
4. **Test an toàn**: bật Dual ISO ở mức ±1 stop, chỉ **ảnh tĩnh**, LV tắt nếu có thể; kiểm tra ảnh ra
   có 2 mức sáng xen kẽ theo dòng (dấu hiệu đúng) trước khi thử merge.

---


---

## 6. Kết quả vòng 1 (bổ sung bằng chứng)

### 6.1 Mỗi bảng ROM chỉ được tham chiếu từ **2 chỗ**
Quét literal trong toàn ROM:

| Bảng | Số tham chiếu | Vị trí |
|---|---|---|
| `0xE103B820` (write table A) | **2** | `0xE0B71D4C` (trong builder) + `0xE0B735DC` (literal pool của hàm setup) |
| `0xE10362D8` (write table B) | **2** | `0xE0B71D40` (builder) + `0xE0B735D4` (cùng literal pool) |
| `0x14D00000` (RAM copy A) | **46** | nhiều module dùng (cả sensor lẫn các path khác) |
| `0x14F00000` (RAM copy B) | **45** | nhiều module dùng |

⇒ Có **đúng một hàm "setup"** (kết thúc quanh `0xE0B735CA`, literal pool ngay sau đó) đăng ký/patch 2 bảng
write template, và **một hàm builder** (`0xE0B71B60`–`0xE0B71C40`) đọc bảng để dựng danh sách ghi.

### 6.2 Hệ quả cho cách patch
Hai khả năng, phân biệt bằng **một lần dump trên máy thật**:
- **(a)** Setup copy template ROM → **RAM copy** rồi patch giá trị theo ISO.
  ⇒ Dual ISO chỉ cần patch **giá trị trong RAM copy** (như `patch_cmos_iso_values_200d()`), **rủi ro thấp**.
- **(b)** Builder đọc thẳng ROM template mỗi frame.
  ⇒ Phải patch **ROM** bằng MMU runtime pages (hạ tầng đã có từ `ogate`/`xpan_mmu`), rủi ro trung bình.

**Cách phân biệt nhanh trên máy:** bật `ogprobe`, đổi ISO 100 → 1600, dump 0x14D00000 (vài trăm byte)
ở 2 mức ISO:
- Nếu byte đổi ⇒ (a) — patch RAM copy.
- Nếu không đổi ⇒ (b) — patch ROM.

### 6.3 Đã có đủ để viết `platform/R8.150/dual_iso.h` (khung)
```c
/* giả thuyết, điền sau khi xác định entry gain */
#define PHOTO_CMOS_ISO_START   (RAM copy base + offset của entry gain)
#define PHOTO_CMOS_ISO_SIZE    8      /* {addr(u32), value(u32) & 0xFFFFF} */
#define PHOTO_CMOS_ISO_COUNT   <số dòng/khối>
#define CMOS_ISO_BITS          10     /* ??? chưa xác định */
#define CMOS_FLAG_BITS         4
#define CMOS_EXPECTED_FLAG     0x4
```
Các giá trị `???` **phải** lấy từ việc xác định entry gain — không được đoán.

## 5. Rủi ro
- Ghi sai entry ⇒ ảnh bị sọc ngang, thậm chí **sai gain toàn frame** (không hỏng máy nhưng ảnh vô dụng).
- Nếu bảng được nạp bằng DMA từ ROM template (không qua RAM copy) thì patch RAM sẽ **không có tác dụng** —
  khi đó phải patch ROM (dùng MMU runtime pages, đã có sẵn hạ tầng từ `ogate`/`xpan_mmu`).
- Không ảnh hưởng flash; mọi thứ revert được khi tắt module.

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


---

## 7. Vòng 2 — builder đọc **thẳng ROM** (không qua RAM copy) + công cụ probe đã sẵn sàng

### 7.1 Địa chỉ entry được tính **số học từ bảng ROM**
`0xE0B73410`–`0xE0B73446`:
```asm
add.w r0, r6, r6, lsl #4        ; r0 = mode*17
add.w r1, r0, r0, lsl #2        ; r1 = mode*85
ldr   r0, [pc]                  ; = 0xE10362D8   (write table B, ROM)
adds  r0, #0x48                 ; + 0x48
add.w r0, r0, r1, lsl #4        ; + mode*85*16 = mode*1360
add.w r0, r0, r5, lsl #3        ; + index*8   (mỗi entry 8 byte)
ldrd  r3, r1, [r0, #0x370]!     ; {addr, value}
ubfx  r1, r1, #0, #20
orr   r1, r2                    ; gắn tag (tham số)
strd  r3, r1, [r4]              ; ghi vào write list
```
Ở nhánh khác (`r8==1 && r9==1`) base đổi thành **`0xE103B820`** (`ldr r0,[pc]` @`0xE0B73446`).

⇒ **Hai bảng ROM đều nằm trong cùng một trang 64 KB: `0xE1030000`.**
⇒ Nếu entry gain nằm trong các bảng này thì Dual ISO chỉ cần **patch 1 trang ROM** bằng MMU runtime pages
— và trang `0xE1030000` **đã được `ogate` remap thành công trên R8 thật** (ogate vá `0xE10349D0/0xE10349D4`
trong chính trang này). Đây là hạ tầng đã kiểm chứng, không phải thử nghiệm mới.

### 7.2 Công cụ probe đã viết xong (an toàn, chỉ đọc)

Thêm vào `ogprobe` mục menu **`Debug → Dual ISO probe (read only)`**, dump:
- `lens_info.{raw_iso, iso, raw_iso_auto, iso_auto, iso_analog_raw}` (để ghép 2 lần chạy)
- bảng con trỏ gain theo sensor mode: `0x0010D0F8` ± `0x78 / 0x50 / 0x28 / 0x00 / 0x28`
- **4 gain structure đầu tiên** (follow con trỏ)
- write table A `0xE103B820` (64 word), write table B `0xE1036320` (64 word)
- RAM đích `0x14D00000`, `0x14F00000` (32 word mỗi vùng)

Cũng chạy được tự động khi có file `ML/SETTINGS/DUALISO_PROBE.RUN` (dùng cho CI/không cần bấm menu).
Đã test trong QEMU: **`ASSERT=0`**, log ghi đủ mục `---- dual ISO probe ----`.

### 7.3 Quy trình trên máy thật (2 phút, chỉ đọc)
1. Chụp ảnh ở **ISO 100** (M, LV bật) → `Debug → Dual ISO probe` → log ghi vào `ML/LOGS/OGPROBE.LOG`.
2. Đổi sang **ISO 1600**, chạy lại probe.
3. Copy `OGPROBE.LOG` ra, tách 2 mục `dual ISO probe`, diff:
   - Entry nào **đổi giá trị theo ISO** ⇒ đó là **entry gain** → điền `PHOTO_CMOS_ISO_START/SIZE/COUNT`
     và `CMOS_ISO_BITS` cho `platform/R8.150/dual_iso.h`.
   - Nếu **không entry nào đổi** ⇒ gain được nạp bằng đường khác (không phải 2 bảng này) → cần đổi hướng RE.

Kết quả probe chính là dữ kiện duy nhất còn thiếu để viết `dual_iso` thật cho R8.


---

## 8. Vòng 3 — tìm ra **API đặt ISO của Canon** và **nơi lưu mã ISO**

### 8.1 `IMAGER_SetIsoValue` — API gọi được, không cần property write
| | |
|---|---|
| Hàm | **`0xE02FC234`** (`IMAGER_SetIsoValue(u32 iso)`) |
| Thân hàm | `0xE035ED84(iso)` → `*(uint16_t*)(ctx + 0x10) = iso; *(0x00008868 + 8) = 1;` |
| `ctx` | **`ctx = *(uint32_t*)0x00107550 + 0x1C`** ⇒ ISO nằm ở **`*(*(0x107550) + 0x2C)`** (u16) |
| Log | `IMAGER_SetIsoValue` @`0xE02FC5C8` |

**Hệ quả quan trọng:** ML có thể **đổi ISO bằng cách gọi thẳng `0xE02FC234`**, không cần
`CONFIG_PROP_REQUEST_CHANGE` cũng không cần whitelist property. Đây là năng lực mới dùng được cho:
- Dual ISO kiểu **alternate theo frame** (đặt ISO A cho frame chẵn, ISO B cho frame lẻ),
- điều khiển ISO từ ML nói chung (mở khoá ETTR/AutoExpo sau này).

### 8.2 Ai đọc mã ISO đó?
Quét literal `0x00107550` và `0x00008868`: **chỉ 6 vị trí, tất cả nằm trong module ImagerDS
(`0xE035EF30`–`0xE0360D90`)** — đều là literal pool của các hàm dispatcher.
⇒ Chuỗi là: `IMAGER_SetIsoValue` → lưu ISO vào ctx → **ImagerDS queue command** →
`0xE05B8C30` (notify) → module SensorMode (`0xE0B7xxxx`) mới là nơi **ISO → gain** thật sự.

Vòng sau cần: bám từ `0xE05B8C30` (hoặc `0xE034E316` mà `IMAGER_SetIsoValue` gọi ở bước cuối)
sang `0xE0B7xxxx` để thấy bảng ISO→gain được đọc ở đâu.

### 8.3 Probe đã nâng cấp
`ogprobe` giờ in thêm:
```
ImagerDS ctx=<ptr>  iso_u16=0x<XXXX> (<n>)  flag@0x8868+8=0x<...>
-- ImagerDS ctx (iso at +0x10) @0x... --   (dump 16 word quanh ctx)
```
⇒ Khi chạy probe trên máy ở ISO 100 và ISO 1600, ta thấy **đúng mã ISO mà Canon dùng**
(chính là index của bảng gain). Đây là mảnh ghép còn thiếu để map sang entry gain.

Đã test QEMU: `ASSERT=0` (trong QEMU `0x00107550` = NULL nên probe in "not a pointer" — trên máy thật
sẽ là con trỏ hợp lệ).


---

## 9. Vòng 4 — hai giả thuyết còn lại, và vì sao cần dữ liệu máy thật

### 9.1 `GetCmosGainData` đi vào **cùng một hàm** với `IMAGER_GetCmosGainAddr`
```
GetCmosGainData(mode, arg) @0xE0BF6388
   log(140, 22, "GetCmosGainData", ...)
   b.w 0xE0B718B2          <-- chính là impl của IMAGER_GetCmosGainAddr
```
⇒ API "gain address" chỉ chọn **theo sensor mode**, **không** nhận tham số ISO. Vậy giá trị gain theo ISO
**không** đi qua API này.

### 9.2 Firmware của cầu cảm biến (Relax, `0xE3E00000`+) **không** xử lý ISO/gain
Quét toàn vùng `0xE3E00000`–`0xE3F40000` tìm `ISO|Iso|gain|Gain`: **chỉ có 1 chuỗi** `GyroGainMultiply`
(không liên quan). ⇒ ISO→gain **không** nằm ở firmware Relax.

### 9.3 Hai giả thuyết còn lại — chỉ phân biệt được bằng dữ liệu máy thật
| Giả thuyết | Hệ quả cho Dual ISO |
|---|---|
| **(H1)** Các structure do `0x0010D0F8` trỏ tới **có chứa giá trị gain theo ISO**, được cập nhật mỗi khi ISO đổi | **Khả thi**: patch giá trị trong structure (RAM) theo dòng ⇒ dual ISO row-interleaved |
| **(H2)** Giá trị gain được **tính trong lúc dựng write list** từ một nguồn khác (vd. thanh ghi cảm biến hoặc biến nội bộ chưa tìm ra) | **Khó**: phải patch code hoặc tìm đúng nguồn, rủi ro cao hơn nhiều |

Ba vòng (2, 3, 4) đều dừng ở **cùng một điểm**: phân tích tĩnh **không thể** phân biệt (H1)/(H2), vì nội dung
các structure là dữ liệu **runtime**. Cần **dump từ máy thật ở 2 mức ISO** (đã có sẵn công cụ: `ogprobe →
Dual ISO probe`, hoặc tự chạy qua `ML/SETTINGS/DUALISO_PROBE.RUN`).

### 9.4 Trạng thái goal: **BLOCKED** cho tới khi có dữ liệu probe
Không phải "khó" mà là **thiếu dữ kiện vật lý**: mọi kết luận tiếp theo (entry nào là gain, patch RAM hay
patch ROM) đều phụ thuộc vào việc entry nào **thay đổi khi đổi ISO** — chỉ quan sát được trên máy.

## 5. Rủi ro
- Ghi sai entry ⇒ ảnh bị sọc ngang, thậm chí **sai gain toàn frame** (không hỏng máy nhưng ảnh vô dụng).
- Nếu bảng được nạp bằng DMA từ ROM template (không qua RAM copy) thì patch RAM sẽ **không có tác dụng** —
  khi đó phải patch ROM (dùng MMU runtime pages, đã có sẵn hạ tầng từ `ogate`/`xpan_mmu`).
- Không ảnh hưởng flash; mọi thứ revert được khi tắt module.

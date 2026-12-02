# R8 XPan — Bản đồ khảo sát (Giai đoạn 1)

Mục tiêu: tìm các điểm tương đương R8 của kiến trúc XPan trong
[canon-r5-mod](https://github.com/WhiteAvocad0/canon-r5-mod) (R5 2.2.1).

> Mọi địa chỉ dưới đây là của `gang100.bin` (R8 firmware, nạp tại `0xE0000000`).
> **Không** dùng địa chỉ R5 cho R8.

---

## 1. ✅ ĐÃ XÁC LẬP (có bằng chứng disassembly)

### 1.1 Property aspect giống hệt R5
`PROP_IMAGE_ASPECT_RATIO = 0x80040054` — có trong ROM R8:
* 28 lần xuất hiện, trong đó **6 lần là code thật** (có `ldr rX,[pc,#imm]` trỏ tới literal):

| Literal | Được load bởi | Ghi chú |
|---|---|---|
| `0xE0130C44` | `ldr @0xE0130AB4` | chuỗi property trong một loạt `bl 0xE01317EC` |
| `0xE04ADC98` | `ldr @0xE04ADB70` | wrapper gọi `0xE085AFDE` (property API) |
| `0xE04B01A4` | `ldr @0xE04B00BA` | nằm trong bảng nhảy trả về các chuỗi nhãn |
| `0xE0718D28` | `ldr @0xE0718CF2` | dùng `0xE085B5FA`, truy vấn `0x80040054-0x50` |
| `0xE071D118` | `ldr @0xE071CF1E` | dispatcher so sánh property ID |
| `0xE0B5778C` | `ldr @0xE0B5766A` | **dispatcher property của GUI** |

### 1.2 Handler aspect của R8 — `0xE0B576DA`
```
e0b576da: ldr  r1, [r0, #12]
e0b576dc: cmp  r1, #0
e0b576de: beq  0xe0b57652      ; không có dữ liệu -> bỏ qua
e0b576e0: ldr  r0, [r0, #4]
e0b576e2: ldrb r1, [r0, #0]    ; aspect_ratio
e0b576e4: strb r1, [r2, #2]    ; -> out+2
e0b576e6: ldrb r0, [r0, #1]    ; aspect_control
e0b576e8: strb r0, [r2, #3]    ; -> out+3
```
⇒ **Giá trị aspect là 2 byte liền nhau** `(aspect_ratio, aspect_control)`, đúng như R5
dùng `[struct + 232]` / `[struct + 233]`.

### 1.3 API property của R8
| API | Địa chỉ | Tên chính thức (ML stub R8.150) | Dùng ở |
|---|---|---|---|
| Property change (SET) | **`0xE085AFDE`** | **`_prop_request_change`** | `0xE04ADB72` |
| Property get (biến thể) | **`0xE085B5FA`** | (chưa đối chiếu) | `0xE0718CF8`, `0xE0718CC8` |
| Register slave | `0xE085AF08` | `prop_register_slave` | — |

> ⚠️ **Đính chính**: `0xE085AFDE` là **setter** (`_prop_request_change`), không phải
> getter. Vậy chỗ `0xE04ADB72` đang **ghi** `PROP_IMAGE_ASPECT_RATIO = 0x80040054`.
> Xem `analysis/ML_VS_R5_COMPARISON.md`.

### 1.4 Hàm tính geometry theo aspect — `0xE066CB6C`
* Được gọi từ hàm in debug `Asp 3:2 / 16:9 / 4:3 / 1:1` và `Mlt ...`
  (chuỗi tại `0xE04C3E80..0xE04C3F44`).
* Tham số: `r0..r3` + 2 word trên stack; **trả về cặp (w,h) và rect crop** qua con trỏ.
* Dùng bảng con trỏ nằm ở **RAM `0x00008F20`** (literal `0xE066CDF0` = `0x8F20`).

### 1.5 Nhãn aspect trong ROM R8
| Địa chỉ | Chuỗi |
|---|---|
| `0xE0620A8C` | `3:2` |
| `0xE0620A90` | `16:9` |
| `0xE0620A9C` | `4:3` |
| `0xE0620AA0` | `1:1` |

---

## 2. ❌ CHƯA XÁC LẬP (đã thử, chưa ra)

### 2.1 `[0x00008F24] = 7` **không phải** nguồn aspect sống
Probe runtime (`R8_ASPECT=1`) đọc struct tại `0x8F20`:
```
01aa0280 00000007 00000000 00000000 00000000 00000000 00000000 00000000
```
Ép `[0x8F24]` về `0 / 2 / 3 / 5` bằng `R8_ASPECT_VAL` (ghi mỗi 100 ms):

| Giá trị ép | nonzero_rgb | Kết luận |
|---|---|---|
| mặc định (7) | 5845 | — |
| 0 | 5845 | **không đổi** |
| 2 | 5845 | **không đổi** |
| 3 | 5845 | **không đổi** |
| 5 | 5845 | **không đổi** |

⇒ Giá trị 7 ở `+0x04` là **thứ khác** (version/bản ghi), không phải aspect đang dùng.
Cần tìm đúng biến aspect mà `0xE0B576DA` đọc (`[r0+4]` → 2 byte).

### 2.2 Chưa tìm ra bảng framing bars
R5 dùng bảng rodata `70 × 12 word` tại `0xE20CFC64` và hook
`0xE07C3DAA..0xE07C42DE` với tham số `display` (`1` = LCD, `0x10` = EVF).
**Chưa** tìm được bảng/hook tương đương trong R8.

### 2.3 Chưa tìm ra bảng kích thước ảnh (JPEG/CR3)
R5 dùng `8192×3024` (JPEG) và `8192×5464` (RAW, crop `(0,1220,8192,3024)`).
**Chưa** tìm được bảng `6000×4000 / 6000×3368 / 5328×4000 / 4000×4000` trong R8.

---

## 3. Rào cản kỹ thuật đã gặp khi hook `0xE066CB6C`

Entry `0xE066CB6C` bắt đầu bằng **`stmdb sp!,{r0-r3,r4-r9,sl,fp,ip,lr}`** (4 byte).
Muốn hook bằng `bl stub` (4 byte) thì:
* `bl` **ghi đè `lr`** ⇒ mất địa chỉ trả về của caller, mà chính `stmdb` lại là lệnh
  push `lr` ⇒ epilogue sẽ pop sai.
* Nếu dùng `b` (không đè `lr`) thì stub không biết quay lại đâu sau khi log.

**Hướng đúng:** hook một **caller** đã biết aspect, hoặc hook sau lệnh `stmdb`
(tức `0xE066CB70`, nơi `lr` đã được cất an toàn) — chỗ đó còn trống cho 1 `bl`.
Việc này **chưa làm**.

---

## 4. Đề xuất bước kế tiếp (theo thứ tự rủi ro tăng dần)

1. **Hook `0xE066CB70`** (sau `stmdb`, an toàn về `lr`) để log `r0..r3` + stack args +
   giá trị trả về. Đây là cách **trực tiếp nhất** để biết aspect index nào → kích thước nào.
2. Từ log đó, xác định **giá trị aspect của 3:2 và 16:9 trên R8** (R5: `7` = 16:9).
3. Patch bảng geometry để đổi 16:9 thành XPan `512:189`; kiểm chứng bằng ảnh
   framing bars trên LiveView (`R8_SENSOR=1` để thấy thanh che rõ hơn).
4. Sau khi framing đúng, mới làm nhãn `"XPan"` (thay chuỗi `16:9` tại `0xE0620A90`)
   và bảng kích thước file.

---

## 5. Công cụ probe đã thêm vào `r8.c` (env-gated, tắt mặc định)

| Cờ | Tác dụng |
|---|---|
| `R8_ASPECT=1` | dump struct `0x8F20` (24 word) + các con trỏ con |
| `R8_ASPECT_VAL=<n>` | ép `[0x8F24] = n` mỗi 100 ms (**đã chứng minh không tác dụng**) |
| `R8_IVRAM=1` | dump bảng `ImageVramRAW[4]` @`0x11AF60` và `ImageVram[4]` @`0x11AF80` |
| `R8_NO_SHAPE=1` | bỏ qua `cmd2 DrawShape` (dùng để cô lập nguồn vẽ) |

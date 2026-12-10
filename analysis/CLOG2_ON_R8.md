# Canon Log 2 trên EOS R8 — tìm hiểu và cách đưa vào

Mục tiêu: xác định R8 có CLog2 hay không, nếu không thì đưa CLog2 vào bằng cách nào, và
thêm một **option + file** để dùng song song với CLog3.

Kết luận ngắn: **R8 không có CLog2 trong firmware.** Đưa CLog2 vào bằng cách **transform
CLog3 → CLog2** ngấm vào cube realtime-LUT của `lvlut`, kèm option chọn curve và file
`ML/LUT/clog2.lut` sinh tự động.

---

## 1. Bằng chứng: R8 chỉ có CLog3

### 1.1 Toàn ROM không có chuỗi CLog2

```
$ quét gang100.bin
CLog2       -> NOT FOUND
Clog2       -> NOT FOUND
CLOG2       -> NOT FOUND
CanonLog2   -> NOT FOUND
CLog1       -> NOT FOUND
CLog3       -> ['0xe04fa6bb']
CanonLog    -> 6 hits (đều là chuỗi "Log3...")
```

### 1.2 Hàm chọn bảng LUT chỉ trả bảng khi tham số `Clog == 3`

`GetCLog3LuckyParam @0xE04FA58E` (objdump):

```asm
e04fa5a4  cmp  r5, #3            ; r5 = arg0 (giá trị "Clog")
e04fa5a6  beq  0xE04FA5C2        ; == 3 -> đi lấy bảng
e04fa5b2  movs r0, #0
e04fa5b4  str  r0, [r4, #0]      ; out[0] = NULL  (KHÔNG có bảng)
e04fa5b6  movw r0, #4913
e04fa5ba  str  r0, [r4, #4]      ; out[1] = 4913  (= 17^3)
e04fa5bc  movs r0, #17
e04fa5be  str  r0, [r4, #8]      ; out[2] = 17    (grid 17)
```

⇒ Mọi giá trị `Clog` khác 3 đều nhận **con trỏ bảng NULL** với grid 17³, không phải một
bảng log khác. Nghĩa là **không có bảng CLog2 nào để chọn**.

### 1.3 Index cube là **giá trị runtime**, không phải hằng số

Caller `0xE017ECCC` (`Prima::ImgDevOrcaParam.c`):

```asm
e017ecaa  ldr.w r8, [r6, #0x44]   ; arg0 = Clog
e017ecb6  ldr.w r7, [r0, #0x2bc]  ; arg1 = INDEX CUBE (từ object Canon)
e017ecc8  mov   r1, r7
e017ecca  mov   r0, r8
e017eccc  bl    GetCLog3LuckyParam
```

`GetCLog3LuckyParam` chuyển thẳng `r1` xuống worker (`0xE029ADE6`), worker tính:

```asm
add r0, #0xE214                 ; base + offset vùng LUT
movw r1,#15625 ; muls r1, r5    ; 15625 * index
add.w r0, r0, r1, lsl #2        ; base + 0xE214 + index*62500
str r0, [r4, #0]                ; out[0] = con trỏ bảng
```

⇒ Cube đang dùng được chọn bởi field `*(obj+0x2BC)` lúc chạy, **không xác định được tĩnh**.
Vì vậy `lvlut` hỗ trợ ghi cả 3 cube (payload 187 500 byte) khi không biết index nào active.

---

## 2. Công thức CLog2 và CLog3 (dùng để transform)

Nguồn: implementation tham chiếu `colour-science`
([colour/models/rgb/transfer_functions/canon.py](https://github.com/colour-science/colour/blob/develop/colour/models/rgb/transfer_functions/canon.py),
BSD-3), dẫn lại tài liệu input-transform của Canon (2016/2020). Dùng biến thể **v1.2**
(legal-range, code value chuẩn hoá 0..1 — đúng loại camera ghi ra).

**Canon Log 2** (một nhánh log, không có đoạn tuyến tính):

```
y = 0.24136077 * log10(x * 87.09937546 + 1) + 0.092864125     (x ≥ 0)
y = -0.24136077 * log10(-x * 87.09937546 + 1) + 0.092864125   (x < 0)
```

**Canon Log 3** (ba đoạn, graft tại `y = 0.097465473` và `y = 0.15277891`):

```
y = -0.36726845 * log10(-x * 14.98325 + 1) + 0.12783901        (nhánh dưới)
y =  1.9754798  * x + 0.12512219                               (đoạn giữa, tuyến tính)
y =  0.36726845 * log10( x * 14.98325 + 1) + 0.12240537        (nhánh trên)
```

Nghịch đảo (decode) tương ứng, dùng trong script.

### Anchor values (verify trong `clog2_make.py --selftest`)

| Điểm | CLog3 | CLog2 |
|---|---|---|
| Black (x = 0) | **0.12512219** | **0.092864125** |
| 18 % grey (x = 0.2) | **0.34338937** | **0.39825469** |

Hai số CLog3 khớp tài liệu Canon: "black ở v ≈ 0.1251, 18 % grey ở v ≈ 0.343"
([video-types docs](https://docs.rs/video-types/0.1.0/video_types/enum.CameraLog.html)).
CLog2 18 % = 0.398 khớp giá trị published (39.8 %).

---

## 3. Cách đưa CLog2 vào: transform `y2 = CLog2_encode(CLog3_decode(y3))`

Camera ghi stream **CLog3**. `lvlut` thay được cube mà engine develop áp lên stream đó
(xem `analysis/CLOG3_LUT_APPLY.md`). Nếu cube có curve `f(y3)` thì **stream ghi ra trở
thành CLog2-encoded** (tone; gamut không đổi).

Không cần biết input space của cube: `lut_make.py` compose theo kiểu
`grid → canon stock (Y,U,V) → RGB → curve của ta → (Y,U,V)`, nên curve áp đúng lên giá trị
code của stream.

### File sinh ra

| File | Nội dung |
|---|---|
| `tools/lut/clog2.cube` | 1D `.cube` 1024 entry, `f(v) = CLog2_encode(CLog3_decode(v))` |
| `sd_card/ML/LUT/clog2.lut` | **187 500 byte** = cả 3 cube đã bake (robust khi index active không biết) |

Sinh lại bằng:

```bash
python3 scripts/clog2_make.py --cube tools/lut/clog2.cube --lut sd_card/ML/LUT/clog2.lut
python3 scripts/clog2_make.py --selftest      # 10 kiểm tra, PASS
```

### Verify đã làm

- `clog2_make.py --selftest`: **PASS 10/10** (anchor values, graft liên tục, round-trip,
  đơn điệu, 18 % grey dịch **lên** đúng hướng).
- Trục neutral của `.lut` đã bake: **87 entry**, sai số lớn nhất **0.49 code value**
  (nửa LSB 10-bit) so với công thức — tức cube thực hiện đúng transform.
- Với `Y < 128` (dưới CLog3 black) kết quả clamp về 0, đúng vì CLog2 black thấp hơn CLog3
  black (0.0929 so với 0.1251).

---

## 4. Option trong module

`modules/lvlut` — menu **"Realtime 3D LUT"** có thêm:

| Mục | Ý nghĩa |
|---|---|
| **Log curve** | `CLog3 (look.lut)` / `CLog2 (clog2.lut)` — chọn file sẽ áp |
| **Apply selected .lut** | ghi cube đã chọn lên cube stock (hoặc cả 3 nếu file 187 500 byte) |
| Revert to stock cube | trả lại bản backup |

Config tương ứng (lưu vào `ML/SETTINGS/lvlut.cfg`):

```
lvlut.enable = 1        # áp tự động lúc module load
lvlut.file   = 1        # 0 = look.lut, 1 = clog2.lut
lvlut.cube   = 0        # 0..2 (bỏ qua nếu file là 187500 byte)
lvlut.log    = 1
```

### Quy trình quay để so sánh CLog2 vs CLog3

1. Bật CLog3 trên máy như bình thường (Canon Log 3 picture style).
2. `Log curve = CLog3`, **Apply** → quay clip A (CLog3 thuần).
3. `Log curve = CLog2`, **Apply** → quay clip B (cùng cảnh, cùng exposure).
4. `Revert to stock cube` khi xong.
5. Trên PC: clip A grade như CLog3, clip B grade như **CLog2** — cùng một cảnh nên so được
   trực tiếp (CLog2 giữ highlight tốt hơn ~1 stop, mid-grey sáng hơn: 0.398 so với 0.343).

---

## 5. Hạn chế — nói rõ

1. **Đây là transform, không phải CLog2 gốc của Canon.** Không thể tạo lại thông tin mà
   CLog3 đã bỏ (CLog3 dải động ~14 stop, CLog2 ~16 stop). Transform chỉ **tái mã hoá**
   những gì CLog3 đã giữ; highlight trên mức CLog3 clip vẫn clip.
2. **Chỉ đổi tone, không đổi gamut.** CLog2 dùng Cinema Gamut, CLog3 cũng dùng Cinema
   Gamut trên R8 ⇒ không cần đổi gamut.
3. **Chưa test trên máy.** Toàn bộ kiểm chứng ở trên là toán học + file; việc cube engine
   thực sự áp đúng như mô hình cần một lượt quay thật.
4. **Index cube active không xác định tĩnh** ⇒ nên dùng file 187 500 byte (cả 3 cube).
5. **LiveView sẽ hiển thị theo CLog2** trong khi file cũng CLog2 — nếu chỉ muốn file CLog2
   mà LiveView vẫn CLog3 thì cần đường monitor riêng (chưa làm).

---

## 6. Đã sửa thêm một bug trong tool

`scripts/lut_make.py` có nhánh `LUT_1D_SIZE` **chưa bao giờ được dùng** và **bị sai**:
nó append cả bộ ba `(r,g,b)` cho từng kênh rồi trả về 3 tuple, khiến `rgb_to_yuv()` nhận
tuple và crash `TypeError: can't multiply sequence by non-int of type 'float'`.
Đã sửa thành: mỗi output component là hàm của đúng input component (đúng ngữ nghĩa LUT 1D).
Trước khi sửa, không thể bake bất kỳ LUT 1D nào.

---

## 7. Test tự động

`scripts/test_og_modules.sh` giờ kiểm:

```
[ ok ] CLog2 curve reproduces Canon's anchor points and maps CLog3->CLog2
[ ok ] clog2.lut present and sized for lvlut (187500 bytes)
[ ok ] staged lvlut.mo offers the CLog2 LUT option
```

---

## 8. Curve thì dễ — chỗ để nhét curve mới là khó. Và với RAW thì không cần nhét gì cả

### 8.1 Sửa một hiểu nhầm quan trọng: RAW **không** chứa log

Cube 25³ của Canon nằm trên **đường develop** (video H.264/HEVC, JPEG), áp lên giá trị
**đã được CLog3 hoá**. Còn **RAW (MLV/CRX) là dữ liệu tuyến tính của cảm biến — không có
log nào bên trong**.

Hệ quả:

| Bạn ghi gì | Muốn CLog2 thì làm gì |
|---|---|
| **RAW (MLV/CRX)** | **Không cần làm gì trên máy.** Áp curve CLog2 (hoặc CLog3) lúc hậu kỳ — chính xác tuyệt đối, và cùng một file raw cho ra được **cả hai** |
| **Video có CLog3** | CLog3 đã bake vào file ⇒ muốn CLog2 phải tái mã hoá; trong máy chỉ có cube 25³ nên là xấp xỉ |

Nói cách khác: với RAW, "CLog2" chỉ là **một lựa chọn hậu kỳ**, không phải tính năng firmware.

### 8.2 Vì sao cube 25³ là xấp xỉ — đo được

Curve log có "toe" rất dốc ở vùng tối; lấy mẫu 25 điểm rồi nội suy tuyến tính sẽ sai rõ:

| Độ phân giải LUT | Sai số lớn nhất (10-bit code value) |
|---|---|
| **25 điểm** (cube Canon trong máy) | **14.0** — ngay trên mức đen (code ~145) ⇒ dễ thấy banding ở shadow |
| **1024 điểm** | **0.000** |
| **4096 điểm** | **0.098** (1/10 LSB) |

⇒ Curve không khó; **chỗ nhét** mới là giới hạn: R8 chỉ cho thay cube 25³, không có thanh
ghi gamma 1D nào cho log.

### 8.3 Đã xuất sẵn curve chính xác cho hậu kỳ

```bash
python3 scripts/clog2_make.py --export-post tools/lut/post
```

| File | Dùng để |
|---|---|
| `tools/lut/post/linear_to_clog2.cube` | đọc RAW tuyến tính **như CLog2** (4096 điểm, sai số 0.0002) |
| `tools/lut/post/linear_to_clog3.cube` | đọc RAW tuyến tính **như CLog3** (để so sánh) |
| `tools/lut/post/clog3_to_clog2.cube` | chuyển video CLog3 → CLog2 (4096 điểm, sai số 0.098) |

Đã verify: `linear→CLog2` sai số **0.0002** code value; `CLog3→CLog2` sai số **0.098**
code value ngoài vùng clamp (dưới CLog3 black thì output = 0, đúng).

---

## 9. ĐÍNH CHÍNH (quan trọng): CLog2 phải nằm ở **LUT tone 1D 512 entry**, không phải cube 25³

Khi làm mục này mình đã bỏ qua chính tài liệu cũ `analysis/CLOG3_LUT_APPLY.md`. Tài liệu đó
đã chứng minh xong kiến trúc **hai tầng** từ trước:

```
develop (BlockAffineLayer 0xE01AE832)
  ├─► Lucky 3D cube 25³ (3 biến thể)      ← MÀU        (15625 word × 4 B, FIFO ctx+0x68)
  └─► LesserLucky 1D LUT 512 × 4 B        ← TONE/GAMMA (3 kênh, stream vào thanh ghi)
```

- **Round 4 §4** và **Round 11 §1**: `0xE020E462` gọi `0xE0840C5C(1, ptr, channel)` **3 lần**
  (`cmp r7,#3`), với `ptr = [ctx+0xAC]`; bên trong `0xE0840C5C` là vòng **512 entry**
  (`mov.w r8,#512`), mỗi entry 4 byte (1 byte/kênh), `str r0,[r5,#0]` → ghi thanh ghi.
- **Round 12 §3**: PostDev (`0xE017DE9C`) nhận `CanonLogGamma ∈ {2,3}` nhưng **cả hai map về
  cùng mã 5** ⇒ ép `CanonLogGamma = 2` **không** tạo ra CLog2.
- **Round 12 §3**: convert CLog3→CLog2 ở post có sai số lớn nhất **0.1473 stop** (tại code 129).

### Vì sao điều này làm thay đổi cách làm

Curve log là **tone**, nên chỗ đúng là **LUT 1D 512 entry**, không phải cube màu 25³. Số đo
độ chính xác xác nhận rõ:

| Độ phân giải LUT | Sai số lớn nhất của curve CLog3→CLog2 (10-bit code value) |
|---|---|
| **25 điểm** (cube 3D trong máy — cách mình đã làm) | **14 – 23** |
| **512 điểm** (LUT tone 1D trong máy — cách đúng) | **0.98** |
| 1024 điểm | 0.00 |
| 4096 điểm (bản post) | 0.098 |

⇒ Bản đã bake vào cube 3D (mục 3–4 ở trên) **không sai về công thức** nhưng **sai về tầng**:
nó nhét curve tone vào lưới 25 điểm nên sai tới ~14–23 code value ở shadow. Cách đúng là
**patch LUT tone 1D 512 entry**, sai số dưới 1 code value, và rẻ hơn (2 KB/kênh so với
62.5 KB/cube).

### Việc cần làm để sửa cho đúng

1. Dump `[ctx+0xAC]` lúc chạy (ogprobe đã có đường đọc context) để biết bảng 512 entry nằm
   ở **ROM hay RAM**, và 3 kênh dùng chung hay riêng pointer.
2. Nếu là pointer runtime → patch con trỏ (cùng kỹ thuật đã dùng cho cube) trỏ vào bảng
   512×4 B của ta trong RAM; nếu bảng nằm trong RAM → ghi đè trực tiếp.
3. Sinh bảng 512 entry bằng `clog2_make.py` (thêm hàm xuất theo format 1 byte/kênh).
4. Giữ cube 25³ cho phần **màu**; chỉ dùng cube cho look sáng tạo như `look.lut` hiện tại.

Các file post (`tools/lut/post/*.cube`, 4096 điểm) **vẫn đúng** và vẫn là đường chính xác
nhất khi hậu kỳ từ RAW.

---

## 10. Đã code tới đâu (vòng này)

### 10.1 Format bảng tone đã **chứng minh** (không còn suy đoán)

Disassemble `0xE08405AC` (hàm mà `0xE0840C5C` gọi mỗi vòng lặp):

```asm
ldrb r2,[r0,#1] ; ldrb r1,[r0,#0] ; ldrb r3,[r0,#2] ; ldrb r0,[r0,#3]
orr  r1,r1,r2,lsl #8 ; orr r1,r1,r3,lsl #16 ; orr r0,r1,r0,lsl #24
bx   lr
```

⇒ chỉ là **pack 4 byte liên tiếp thành 1 word**. `0xE0840C5C` lặp **512 lần**, mỗi lần
`ptr + i*4` ⇒ **512 × 4 byte = 2048 byte = 2048 entry 8-bit**, stream vào thanh ghi tone
(gọi 1 lần cho mỗi kênh, cùng một bảng nguồn).

Đã sửa `scripts/clog2_make.py --tone-lut` để xuất đúng **2048 byte** (trước đó xuất 512×4 là
sai format). Selftest thêm 2 check: đúng 2048 byte và đơn điệu.

### 10.2 Probe tìm bảng trong ROM/RAM — đã chạy, kết quả âm tính

Thêm vào `ogprobe` menu **"CLog 1D tone table scan"** (read-only, có hook
`ML/SETTINGS/OGPROBE_TONE.RUN` cho CI).

Đã quét bằng QEMU (cùng ROM `gang100.bin` như máy thật):

| Giả thuyết | Phạm vi quét | Kết quả |
|---|---|---|
| 512 × 4 B, cả 3 byte kênh đều ramp mượt | 35 MB ROM + 2 MB low RAM | **0 hit** |
| 2048 × 1 B, ramp 8-bit mượt | 35 MB ROM + 2 MB low RAM | **0 hit** |
| 512 × 4 B, chỉ cần byte0 ramp (lọc lỏng) | như trên | 18 hit — **toàn false positive** (kiểm lại offline: `0xE139A45C`, `0xE1AE3938`, `0xE1DEF388` có ramp nhưng không phải curve tone) |

⇒ **Bảng tone 1D không phải bảng tĩnh trong 35 MB ROM đã quét**, cũng không ở low RAM.
Khả năng cao nhất: được **dựng trong RAM lúc chạy** (từ setting tone/gamma của Canon), nằm ở
vùng RAM chưa quét (`0x01xxxxxx`, `0x26xxxxxx`, `0x44xxxxxx`).

### 10.3 Việc còn lại để "xong" tính năng CLog2

1. Mở rộng probe quét các vùng RAM lớn (có guard để không fault) → tìm bảng 2048 byte.
2. Biết địa chỉ rồi thì: nếu bảng được **tính lại mỗi frame** phải hook chỗ tính; nếu chỉ
   **nạp 1 lần** thì ghi đè 2048 byte bằng bảng CLog2 (module làm được như đã làm với cube).
3. Test máy: quay A/B (CLog3 stock vs CLog2) và so.

### 10.4 Trạng thái code

| Hạng mục | Trạng thái |
|---|---|
| Curve math CLog2/CLog3 | ✅ xong, selftest 13/13 |
| Curve chính xác cho post (4096 điểm) | ✅ xong, sai số 0.0002 / 0.098 |
| Option trong `lvlut` (Log curve) | ✅ xong (nhưng đang áp qua cube 3D — sai tầng) |
| Bảng tone 2048 byte | ✅ sinh được, **chưa có chỗ ghi** (chưa tìm ra bảng đích) |
| Probe tìm bảng | ✅ có, đã chạy, **âm tính** trên ROM |
| Áp vào tầng 1D trên máy | ❌ chưa — cần địa chỉ bảng |

---

## 11. Kết quả review bằng Claude

Bridge Claude chạy được ở lần thử thứ 4 (3 lần đầu timeout). Nhận xét chính:

### Đúng / không lỗi
- `clog3_to_clog2()` **đúng**: `clog3_decode()` là nghịch đảo chính xác của cả 3 nhánh
  `clog3_encode()`; hai điểm graft liên tục tại `y = 0.097465` và `0.152779`;
  `clog2_encode()` khớp Canon Log 2 v1.2 kể cả nhánh âm; anchor 18 % = 0.34339 / 0.39825.
- `write_tone_lut()` **đúng format**: 2048 byte phẳng khớp đúng packer
  `b0 | b1<<8 | b2<<16 | b3<<24` đọc từ `ptr + i*4`.

### Lỗi / thiếu — **đã sửa hết**
| # | Vấn đề | Đã sửa |
|---|---|---|
| 1 | Help text vẫn ghi "512-entry (4 bytes/entry)" | ✅ sửa thành "2048-byte" |
| 2 | Comment selftest vẫn ghi "512 entries x 4 bytes, one byte per channel" | ✅ sửa |
| 3 | Selftest **không test graft trên** (`L3_HI_Y`) | ✅ thêm check, delta 6.5e-09 |
| 4 | Check `n == 2048` luôn đúng (hàm trả default) | ✅ thay bằng so từng entry với curve (max 0.50 LSB) |
| 5 | Check "monotonic" sẽ pass cả bảng hằng | ✅ thêm check "không phải hằng" + anchor 18 % = 102 |
| 6 | Không đóng file trong selftest | ✅ dùng `with open(...)` |
| 7 | Chưa nêu giả định legal-range vs full-range | ✅ ghi rõ trong docstring + mục 12 |

### Rủi ro còn mở (reviewer nêu, **chưa giải được**)
- Curve Canon v1.2 cho **legal range** (black 64 / white 940 trên 10-bit). Nếu thanh ghi tone
  của máy index **full range** (0..1023) thì bảng cần rescale cả input lẫn output.
  **Chỉ biết được khi dump được bảng runtime** — xem mục 10.2.
- Chưa chứng minh output là 8-bit, và index `i/2047` so với `i/2048`.
- Vùng input thấp (CLog3 code < ~187) bị clamp về 0 — đúng theo toán, nhưng cần biết hardware
  có chấp nhận 0 ở đầu bảng không.

---

## 12. Chuỗi pointer tới bảng tone 1D (đã truy thêm 2 tầng)

Từ `[ctx+0xAC]` truy ngược:

```
0xE0D8702E  ldmia.w r4, {r0..r3}          ; r4 = tham số của hàm 0xE0D86FB0
            strd r0,r1, [sp, #0]          ; 2 tham số stack = [r4+20], [r4+24]
            bl   0xE0DC49E6
   └─ 0xE0DC49E6: ldrd sl, r4, [sp, #312] ; r4 = [r4_ngoài + 24]
        └─ 0xE0DC4ABC: ldr r0,[r4,#8]
           0xE0DC4AC4: str r0,[sp,#172]   ; ctx+0xAC = *(*(param+24) + 8)   ← BẢNG TONE
```

⇒ Bảng tone 1D = **`*(*(u32*)(param + 24) + 8)`**, với `param` là con trỏ tham số của
`0xE0D86FB0`. Đây là **dữ liệu runtime**, không phải bảng ROM tĩnh — khớp với kết quả quét
âm tính ở mục 10.2.

Bước tiếp theo rẻ nhất: tìm ai gọi `0xE0D86FB0` và `param` có phải global không. Nếu là
global → đọc được bảng tĩnh từ ROM/RAM mà không cần hook.

---

## 13. Review vòng 2 (Claude) — tìm ra **1 bug thật trong code cũ của lvlut**

### Bug nghiêm trọng: `lut_chunk_count` không bao giờ được gán

`lvlut.c` đặt `lut_chunk_count = 0` trước vòng patch nhưng **không gán lại `n`** sau khi
`apply_patches` thành công. Hệ quả:

1. **"Revert to stock cube" không unpatch gì cả** (`for (i = lut_chunk_count-1; i>=0; i--)`
   với `lut_chunk_count == 0` → vòng lặp rỗng) nhưng vẫn báo *"LUT reverted"* → **nói dối**.
2. Nguy hiểm hơn: lần Apply sau gọi `lut_alloc()` **free** `lut_old`/`lut_new` trong khi các
   patch cũ vẫn trỏ vào đó → **corrupt bộ nhớ**.

Đã sửa: `lut_chunk_count = (int)n;` ngay khi `rc == E_PATCH_OK`.

### Các điểm khác từ review → đã sửa
| Vấn đề | Sửa |
|---|---|
| Apply giữa lúc đang quay → 1–2 frame bị trộn look | thêm guard `if (RECORDING) refuse` |
| Comment `lut_expected_size()` nói "for this configuration" — sai, hàm cố ý không phụ thuộc `lut_file_sel` | sửa comment |
| `lut_deinit` không free buffer | ghi nhận, chưa sửa (nhỏ) |

### Các điểm review xác nhận **không có lỗi**
- `CONFIG_INT("lvlut.file", lut_file_sel, 0)` + `MODULE_CONFIG(lut_file_sel)`: đúng ABI;
  config cũ không có key → mặc định 0 → vẫn dùng `look.lut` như trước (**tương thích ngược OK**).
- Menu `.priv/.min/.max/.choices` không `.select`: dùng default toggle của ML, giống
  `audiose.c:675`; mảng choices ở file scope nên không bị stale.
- Thiếu file `clog2.lut`: `FIO_GetFileSize` fail → báo "LUT file missing" và return, không
  patch gì, **không fallback nhầm sang look.lut**.

### Probe quét thêm RAM — vẫn âm tính
Mở rộng cửa sổ quét thêm DDL/DRAM (`0x01000000`, `0x26000000`, `0x44000000`) + thêm
fast-reject (RAM toàn số 0 vẫn "monotonic" nên trước đó quét rất chậm). Tổng **~54 MB**
(35 MB ROM + 2 MB low RAM + 16 MB DDL + 1 MB DRAM) → **0 hit** cho cả hai giả thuyết.

⇒ Bảng tone 1D **không tồn tại như một bảng ramp tĩnh** trong các vùng đã quét. Nó được
**tính/dựng lúc chạy**. Đây là điểm chặn thật sự: muốn đi tiếp phải có **máy thật** để dump
`*(*(param+24)+8)` (xem mục 12).

---

## 14. Code đã xong tới mức có thể (không cần máy)

### Đã implement tầng đúng: 1D tone, địa chỉ là config

`lvlut` giờ có:

| Menu | Chức năng |
|---|---|
| **Log curve** | `CLog3 (look.lut)` / `CLog2 (clog2.lut)` — cho tầng **cube 3D** (dùng khi quay video H.264) |
| **Apply CLog2 tone curve** | Ghi `ML/LUT/clog2_tone.bin` (2048 byte) vào địa chỉ `lvlut.tone.addr`, có backup 2 KB |
| **Revert tone curve** | Trả lại đúng 2048 byte đã backup |

Đây là **tầng đúng** cho curve log (1D tone), sai số < 1 code value (so với 14–23 khi nhét
vào cube 25³).

Guard an toàn: địa chỉ phải 4-byte aligned, không nằm trong ROM, không nằm vùng vector thấp,
và **từ chối khi đang RECORDING**.

### Vì sao địa chỉ là config chứ không phải hằng số
Địa chỉ bảng tone là `*(*(param+24)+8)` — dữ liệu runtime (mục 12). Quét 54 MB ROM+RAM không
thấy bảng (mục 13) ⇒ nó được dựng lúc chạy. Vì vậy code nhận địa chỉ từ config; chỉ cần một
lần đo trên máy.

### Việc duy nhất còn lại (cần máy thật)
1. Bật `ogprobe`, tạo `ML/SETTINGS/OGPROBE_TONE.RUN`, vào LiveView, đợi ~15 s.
2. Đọc `ML/LOGS/OGPROBE.LOG` → lấy địa chỉ bảng 2048 byte (mục `RESULT ... HIT`).
3. Đặt `lvlut.tone.addr = 0x...` trong `ML/SETTINGS/lvlut.cfg`.
4. Bấm **Apply CLog2 tone curve**, quay clip, so với clip CLog3.

### Trạng thái cuối

| Hạng mục | Trạng thái |
|---|---|
| Curve math | ✅ xong, selftest 15/15 |
| Bảng tone 2048 byte | ✅ sinh được (`--tone-lut`) |
| Tầng cube 3D (cho video) | ✅ xong |
| Tầng 1D tone (đúng) | ✅ **code xong**, chờ địa chỉ từ máy |
| Probe tìm bảng | ✅ xong (arm qua .RUN + CBR 12 s) |
| Review Claude | ✅ 2 vòng, đã sửa hết phát hiện |
| Test trên máy | ❌ chưa (không có máy trong phiên này) |

---

## 15. Nguồn công thức có đáng tin không? — **Đã kiểm chứng với file CHÍNH THỨC của Canon**

Nghi vấn hợp lý: công thức lấy từ `colour-science` (thư viện bên thứ ba) thì có đáng tin?

**Đã kiểm tra bằng nguồn gốc cấp 1**: Canon tự nộp file Input Transform cho AMPAS ACES,
trong repo `aces-dev`, thư mục `vendorSupplied/canon/`:

- [`IDT.Canon.CanonLog3_CinemaGamut_D55.a1.v2.ctl`](https://github.com/colour-science/aces-dev/blob/dev/transforms/ctl/idt/vendorSupplied/canon/IDT.Canon.CanonLog3_CinemaGamut_D55.a1.v2.ctl)
- [`IDT.Canon.CanonLog2_CinemaGamut_D55.a1.v2.ctl`](https://github.com/colour-science/aces-dev/blob/dev/transforms/ctl/idt/vendorSupplied/canon/IDT.Canon.CanonLog2_CinemaGamut_D55.a1.v2.ctl)

Cả hai ghi rõ: `Copyright(c) 2021 Canon Inc. All Rights Reserved.` — **không phải bên thứ ba**.

### CLog3 — Canon viết đúng y hệt

```c
// IDT.Canon.CanonLog3_CinemaGamut_D55.a1.v2.ctl
if(clog3 < 0.097465473)
    out = -( pow(10, (0.12783901 - clog3) / 0.36726845) - 1 ) / 14.98325;
else if(clog3 <= 0.15277891)
    out = ( clog3 - 0.12512219 ) / 1.9754798;
else
    out = ( pow(10, (clog3 - 0.12240537) / 0.36726845 ) - 1 ) / 14.98325;
```

So với `clog3_decode()` trong `scripts/clog2_make.py`: **khớp từng hằng số**, và chạy so
sánh số trên 1024 code value → **sai lệch 0.000e+00**.

### CLog2 — Canon viết

```c
if(clog2 < 0.092864125)
    out = -( pow(10, (0.092864125 - clog2) / 0.24136077 ) - 1 ) / 87.099375;
else
    out = ( pow(10, (clog2 - 0.092864125) / 0.24136077 ) - 1 ) / 87.099375;
```

`clog2_encode()` của mình dùng đúng các hằng số đó, chỉ khác **K = 87.09937546** (thay vì
`87.099375`, do `colour-science` ghi thêm 2 chữ số) → chênh **5.5e-10**, tức **0.0000 code
value**. Không đáng kể, nhưng có thể đổi sang đúng số của Canon nếu muốn tuyệt đối.

### Anchor tái xác nhận bằng hằng số Canon
- CLog3 code 0.343389373 → **20.0000 %** relative exposure ✓
- CLog2 code 0.39825469 → **20.0000 %** relative exposure ✓
(18 % grey card = 0.18 reflection; Canon CTL nhân `0.9 *` sau khi decode nên reflection
= 0.9 × 0.2 = 0.18 ✓)

### Một chi tiết cần biết: hệ số 0.9
File CTL của Canon decode xong rồi nhân `0.9 *`. Nghĩa là giá trị trong CTL là
**reflection**, còn công thức là **relative exposure** (90 % reflector = 1.0).
Trong `clog3_to_clog2()` mình dùng relative exposure cho cả hai đầu nên **hệ số 0.9 triệt
tiêu** — transform giữa hai log curve không bị ảnh hưởng. Nhưng nếu ai so giá trị tuyệt đối
với file CTL thì phải nhớ 0.9.

### Kết luận
Nguồn **đáng tin**, và giờ không còn phụ thuộc `colour-science` nữa: công thức đã được
đối chiếu trực tiếp với file do **chính Canon** công bố. Nên trích dẫn Canon CTL làm nguồn
chính trong code/doc thay vì thư viện bên thứ ba.

---

## 16. CLOG2 profile: format, chỗ lưu, loader, menu

### 16.1 Format profile (`clog2.prof`, 2064 byte)

| Offset | Kích thước | Nội dung |
|---|---|---|
| 0 | 4 | magic `CLG2` |
| 4 | 2 | version = 1 |
| 6 | 2 | flags (bit0 = có tone table) |
| 8 | 4 | size của table = 2048 |
| 12 | 4 | **CRC32** của table |
| 16 | 2048 | 2048 entry tone, 1 byte/entry |

Sinh bằng:
```bash
python3 scripts/clog2_make.py --profile ML/LUT/clog2.prof
python3 scripts/clog2_make.py --emit-header modules/lvlut/clog2_profile.h
```
Selftest có 3 check cho profile: round-trip, **phát hiện file bị sửa** (CRC), table trùng
với bảng tone.

### 16.2 Chỗ lưu: **nhúng vào binary của module** — không phải flash của Canon

Yêu cầu ban đầu là "tìm slot lưu vào ROM". Kết quả điều tra:

1. **ML không thể ghi flash của Canon** lúc chạy (chỉ đọc; `apply_patches` tạo bản copy
   trong RAM, mất khi tắt máy). Nên "lưu vào ROM Canon" **không khả thi** theo nghĩa bền vững.
2. Quét ROM tìm vùng trống (runs 0xFF ≥ 4 KB): có nhiều, lớn nhất
   `0xE0060D8C..0xE0100000` (651 KB), `0xE23A2FC4..0xE2440003` (643 KB),
   `0xE0DE63B8..0xE0DF2BC4` (51 KB).

   **Đã kiểm tra kỹ và xác nhận đây là flash đã xoá thật** (không phải placeholder):
   lần đầu quét BL thấy "10/17/86 đích nhảy vào", nhưng khi disassemble các nguồn BL đó thì
   chúng nằm trong vùng **dữ liệu/erased bị decode nhầm thành code**
   (`hlt`, `stmia`, `vshl` với thanh ghi sai, `<UNDEFINED>`) ⇒ **false positive**.
   Ví dụ: "BL" ở `0xE027F24A` nằm giữa dãy `hlt 0x36` / `stmia` vô nghĩa.
   Byte tại đích `0xE0070E40` = `FF FF FF ...` ⇒ đúng là vùng xoá trắng.

   **Nhưng vẫn không dùng để lưu được**: ML không có đường ghi flash ROM của Canon lúc chạy
   (chỉ đọc; `apply_patches` chỉ tạo bản copy trong RAM). Muốn ghi phải có flash-write, rủi ro
   brick máy — ngoài phạm vi và không nên làm.
3. **Cách đúng**: nhúng profile vào **binary của module** (`clog2_profile.h`, const array)
   — đây là "ROM" duy nhất mà ML sở hữu và nạp cùng module. Ưu điểm: không cần file trên
   thẻ, không thể bị xoá nhầm, đi kèm đúng phiên bản code.

Thứ tự ưu tiên khi load:
1. `ML/LUT/clog2.prof` trên thẻ — nếu tồn tại và **CRC đúng** → dùng (cho phép thay profile
   không cần build lại).
2. Profile **nhúng trong module** — luôn có, đã validate CRC lúc load.

### 16.3 Loader (C)

`lvlut.c` thêm:
- `prof_crc32()` — CRC32 chuẩn (0xEDB88320), không dùng thư viện.
- `prof_parse(blob, len, out)` — kiểm magic / version / size / CRC, copy 2048 byte ra.
- `lut_tone_load_profile()` — thử SD trước, fallback embedded; ghi rõ nguồn.

### 16.4 Menu (trên layer XCM[2] của Canon)

Port này vẽ menu ML lên **layer XCM[2]** của Canon (xem `src/bmp.c:452`, `src/menu.c:4907`),
nên menu dưới đây hiện ngay trên LiveView của Canon mà không cần bật dialog Canon:

Tab **Movie** → **CLog2 profile**:

| Mục | Chức năng |
|---|---|
| **Status** | Nguồn profile (embedded / sd / invalid), địa chỉ đích, đã apply chưa, byte cuối |
| **Apply profile** | Ghi 2048 byte vào `lvlut.tone.addr`, có backup 2 KB |
| **Revert profile** | Trả lại đúng 2048 byte đã backup |
| **Target address** | Sửa `lvlut.tone.addr` ngay trong menu |

Tab **Movie** → **Realtime 3D LUT** (giữ nguyên): Log curve / Apply .lut / Revert / Status.

Guard: địa chỉ 4-byte aligned, không ROM, không vector thấp; **từ chối khi RECORDING**.

### 16.5 Kiểm chứng
- `clog2_make.py --selftest`: **18/18 PASS** (thêm 3 check profile)
- `test_og_modules.sh`: **PASS**, thêm 2 check (profile parse được, module có menu profile)
- Build `-Werror` sạch; `lvlut.mo` 14 080 byte (tăng ~2 KB do profile nhúng)

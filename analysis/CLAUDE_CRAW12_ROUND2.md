# C-RAW 12-bit — vòng 2 (chỉ kết luận từ ROM)

Phạm vi: RE tĩnh trên `qemu_model/flash/gang100.bin` (base `0xE0000000`, Thumb-2), disasm bằng capstone 5.0.7.
Script nằm ngoài repo (`/tmp/craw12r2/`). **Không sửa file nguồn nào.**
Quy ước: **[ROM]** = có địa chỉ và disasm làm bằng chứng. **[SUY LUẬN]** = suy ra, ROM không trực tiếp
chứng minh. **KHÔNG CHỨNG MINH ĐƯỢC** = đã tìm nhưng không thấy.

---

## 0. Tóm tắt

1. **Q2 (quan trọng nhất):** đã tìm ra nguồn của `obj+0xE8` (bpp) trên đường quay phim của người dùng. Đó là
   byte `MVR_ctx+0x37E`, và nó **chỉ** được khởi tạo bằng hằng `0xE` (=14) ở `0xE07B96DC..DE`. Không có lệnh
   nào trên đường người dùng ghi giá trị 12. Hai chỗ duy nhất ghi bpp=12 đều nằm trong **test harness**
   (`0xE05CF61E` "CRM Instance Create", `0xE07C1EA2`). **[ROM]**
2. **Q2 (phụ):** đường người dùng `EncDrvWrapperRaw` **có** dùng các type C-RAW 0x0D/0x0E/0x0F. Với
   CodecType 0xA/0xB, `mvrRecStart` tạo EDW kind 2. Kind 2 dựng 2 descriptor: stream 1 có type
   **0xD hoặc 0xF**, stream 2 có type **0xE**. Cả hai luôn chạy ở bpp **14**. **[ROM]**
3. **Q3:** profile 5 (type 0xD..0xF) **không có rate control**. Bảng bitrate `0xE0881D5E` chỉ được gọi từ
   init thứ hai (type ≥0x10). Lượng tử hoá của profile 5 do **2 field descriptor** điều khiển:
   - `desc+0x40` → QP = `clamp((v>>8)*4/3 − 24, 18, 127)`.
   - `desc+0x3C` → offset cộng vào 3 ngưỡng 352/1152/2252 (định nghĩa ở miền 14-bit). Khi bpp=12 được mở
     rộng lên 14 thì offset này bị dịch `<<2`.

   Báo cáo vòng 1 ghi "qstep <<= 2" là **sai**. Giá trị bị dịch là `desc+0x3C`, không phải qstep. **[ROM]**
4. **Q1:** ROM **không** có code phần mềm nào unpack 12-bit packed. Encoder CRX đọc nguồn bằng phần cứng.
   Thanh ghi `0xD2721040` có field `bpp−8` và field mở rộng bit. Bảng căn lề theo bpp chứng minh nguồn
   phải là **bitstream dày đặc** (12-bit ⇒ 32 px = 48 byte, không có padding). **Thứ tự bit (LSB/MSB-first)
   thì KHÔNG CHỨNG MINH ĐƯỢC.**
5. **Khuyến nghị:** giữ **lossless 12-bit (type 0)** làm đường chính. Chỉ mở "C-RAW 12-bit lossy (exp)"
   (type 0x0E) sau khi qua 2 cổng thực nghiệm ở §5. Lý do: Canon chưa bao giờ chạy tổ hợp
   profile 5 + bpp 12 trên đường người dùng (xem mục 1), nên nhánh mở rộng 12→14 chưa được chạy thực tế.

---

## 1. Câu hỏi 1 — Bố cục bit của 12-bit packed

### 1.1 Không có hàm phần mềm nào unpack 12-bit [ROM, phạm vi quét có giới hạn]
- Đã quét `0xE0000000..0xE2400000` tìm mọi lệnh `UBFX/SBFX` có width 12 (cách viết unpack điển hình). Tìm được
  863 lệnh. Các cụm có nhiều giá trị lsb chỉ thuộc hai loại:
  - `{0,16}`: tách hai toạ độ 12-bit nằm trong một word 32-bit, không phải pixel.
  - `{0,12}`: chỉ có 2 chỗ, `0xE010B558` và `0xE055EFBE`. Cả hai là giải mã field của thanh ghi, không
    có vòng lặp pixel:
    ```
    E055EFAE  ldr   r0, [r0, r3]
    E055EFBE  ubfx  r5, r0, #0xc, #0xc
    E055EFC2  ubfx  r3, r0, #0, #0xc
    E055EFC6  str.w r5, [r8]          ; lưu field, không lặp
    ```
- Chưa quét các biến thể dùng `lsr/and #0xfff` hoặc NEON. Vì vậy câu "không có unpacker" chỉ đúng trong
  phạm vi trên.

### 1.2 Phần cứng CRX đọc nguồn là bitstream dày đặc, tham số hoá bằng bpp [ROM]
Thanh ghi định dạng đầu vào `0xD2721040` (`0xD2721010+0x30`) do `0xE08D6540` ghi:
```
E08D6552  ldrb  r1, [r0, #0x12]      ; = struct+0x2A = bpp (xem dưới)
E08D6558  subs  r1, #8
E08D655A  and   r1, r1, #0xf
E08D655E  orr.w r1, r2, r1, lsl #4   ; bits[7:4] = bpp-8
E08D6576  orr   r1, r1, #0x2d0000
E08D6584  adds  r3, #0x30            ; -> 0xD2721040
E08D6586  str   r1, [r3]
```
`struct+0x2A` chính là bpp. Bằng chứng là frame-encode `0xE088F77E: ldrb r0,[r5,#0x10]` (cfg+0x10 = bpp) →
`strb [sp,#0x42]`, và struct này bắt đầu ở `sp+0x18`. Hàm `0xE089BBF8` (gọi từ `0xE088F8CC`) tính mask
căn lề cho toạ độ x theo đúng bpp đó:
```
E089BC30  ldrb.w r0, [r4, #0x2a]     ; bpp
E089BC34  cmp  r0, #0x10 → mask 7    (E089BC6E)
E089BC38  cmp  r0, #0xa  → mask 0x3f (E089BC72)
E089BC3C  cmp  r0, #0xe  → mask 0x3f
E089BC40  cmp  r0, #0xc  → mask 0x1f (E089BC76)
E089BC44  movs r0, #0xf              ; còn lại (8-bit)
E089BC46  ldrh r1, [r4, #0x24]       ; x offset (desc+0x0C qua EncSet)
E089BC4E  and.w r3, r1, r0 ; bics r1, r0   ; x &= ~mask, phần dư -> +0x43
```
Với mỗi bpp, số pixel căn lề là **số nhỏ nhất** sao cho `n·bpp` chia hết cho 128 bit (16 byte):

| bpp | căn lề (px) | n·bpp/8 (byte) |
|---|---|---|
| 8 | 16 | 16 |
| 10 | 64 | 80 |
| 12 | 32 | 48 |
| 14 | 64 | 112 |
| 16 | 8 | 16 |

⇒ Bộ đọc nguồn của CRX coi dữ liệu là **luồng pixel bpp-bit liên tục, không padding**, đọc theo word
16 byte. Với 12-bit, mật độ là 2 px / 3 byte. **[ROM]**

### 1.3 Thứ tự bit: KHÔNG CHỨNG MINH ĐƯỢC
- Phần mềm không động tới nội dung pixel. Thứ tự bit là thuộc tính của phần cứng (bộ đọc CRX và pack unit
  `0xD24315F4`), không có trong ROM.
- **[SUY LUẬN]** Cùng bộ đọc này đã nhận đúng dữ liệu 14-bit từ pack unit LV (mode `0x21`, LSB-first, xem
  `consts.h:180`). Clip format 6/7 decode sạch chứng tỏ điều đó. Bộ đọc nhận bpp làm tham số (§1.2), nên
  nhiều khả năng nó dùng cùng quy ước LSB-first cho 12-bit. Tuy vậy, việc pack `0x11` có đúng là LSB-first
  hay không (`raw.c:2782`) **vẫn chưa được kiểm trên máy** (`CLAUDE_REVIEW_12BIT.md` mục 4).
- Cách kiểm bằng thực nghiệm: xem §5, cổng A.

---

## 2. Câu hỏi 2 — Canon có gửi bpp=12 trên đường người dùng không?

### 2.1 Chuỗi dữ liệu hoàn chỉnh từ hằng số tới `desc+0x14` [ROM]

| Bước | Địa chỉ | Disasm |
|---|---|---|
| ① Khởi tạo mặc định ctx MovieRecorder (`[0x82E4]+0x18`) | `0xE07B9688..E07B96E8` | `ldr r0,=0x82E4 ; ldr r0,[r0,#0x18] … movs r1,#0xe ; strb.w r1,[r0,#0x37e]` |
| ② MovRecRBStmCtrl chép sang rec param | `0xE052A256..5A` (hàm `0xE052A198`, gọi từ `0xE07B6142` với `r1=[0x82E4]+0x18`, `0xE07B60A4..A6`) | `ldrb.w r0,[r4,#0x37e] ; str.w r0,[r5,#0x2ac]` |
| ③ `mvrRecStart` dựng tham số EDW (`sp+0x250`, 0x120 byte) | kind 3: `0xE053B7F6..FA`; kind 2: `0xE053B846..4A` (+0xE8), `0xE053B874..78` (+0x104) | `ldr.w r0,[r5,#0x2ac] ; str r0,[sp,#0x338]` (=param+0xE8) |
| ④ `EDW Create` chép tham số vào obj | `0xE05CF174..7C` | `mov.w r2,#0x120 ; mov r1,r4 ; mov r0,r5 ; blx memcpy` |
| ⑤ EncDrvWrapperRaw dựng descriptor | `0xE05AF82C..30` (stream 1), `0xE05AF8A8..AC` (stream 2) | `ldr.w r0,[r5,#0xe8] ; str r0,[sp,#0x14]` = desc+0x14 |
| ⑥ CRX đọc bpp | `0xE0882864` | `ldrb r0,[r0,r1]` (desc+0x14) |

Nơi gọi `0xE053BBAE` là `mvrRecStart` (chuỗi `mvrRecStart CodecType %d` @`0xE053BD8C`). Nó dùng
`add r0, sp, #0x250 ; bl 0xE05CF0FE` (`0xE053BBAC..AE`).

### 2.2 Không có nơi nào khác ghi `+0x37E` hoặc ghi bpp=12 [ROM, phạm vi quét có giới hạn]
- Đã quét toàn bộ `0xE0000000..0xE2400000` tìm `strb.w/strh.w/str.w [Rn,#0x37E]`. Có 5 kết quả:
  - `0xE07B96DE`: hằng 14, chính là bước ①.
  - `0xE0932EF8`: thuộc `Fcreate/FcsSpecConv.c`, đóng gói u16 thành byte. Đây là struct khác.
  - `0xE059093E`, `0xE07CB4D4`, `0xE17087C4`: đều là `strh`, nằm trong module khác.

  Phép quét này **không** bắt được các lần ghi qua base lệch (`[rX+0x300]+0x7E`) hay memcpy cả struct.
- Các hằng bpp=12 thật sự có trong ROM:
  - `0xE05CF61E..20` (`movs r2,#0xc ; str r2,[sp,#0xe8]`). Đây là khối "CRM Instance Create" (`0xE05CF958`)
    của `encdrwrapTestEncode` (`0xE05CF924`), test harness, kind 3.
  - `0xE07C1EA2` (caller 2 trong vòng 1, cũng là test).
- ⇒ **Trên đường người dùng, Canon gửi bpp=14 cho cả kind 2 (type 0xD/0xF + 0xE) và kind 3 (type 0x10/0x12).
  Không có đường nào chọn 12.** Kết luận này chỉ đúng trong phạm vi quét nói trên.

### 2.3 Đính chính vòng 1
- `str [r4,#0xe8]` ở `0xE05AC2D4/0xE05AC2E8` (giá trị 1/2, các hằng `r8=1, r6=2` @`0xE05AC262..6E`) thuộc
  struct tham số **H26X** (`EncDrvWrapperH26X.c` @`0xE05AC3A4`). Đó không phải obj Raw.
- Bảng dispatch kind trong `EDW Create` (`tbb` @`0xE05CF1BA`, bảng `03 03 19 2d 4a`):
  - kind 0/1 → H26X (`0xE05ADEDA`)
  - **kind 2 → `0xE05B05C2`**: `P+0xC=0xE` (`0xE05B05D2..D8`), `P+0x1C = obj+0x118 ? 0xF : 0xD`
    (`0xE05B05EE..FE`), `P+0x20=0`.
  - **kind 3 → `0xE05B050C`**: `P+0x1C = obj+0x20 ? 0x12 : 0x10` (`0xE05B051C..26`, `0xE05B0582`),
    `P+0x20` = bitrate 2600/1800/2000/900/1600/720 tuỳ frame rate (`0xE05B0552..C0`).
  - kind 4 → không làm gì.
- Ánh xạ CodecType sang kind (`0xE053B780..9E`): 0xD/0xF → kind 3; 0xA/0xB → kind 2 (`movs fp,#2`
  @`0xE053B762`, `str.w fp,[sp,#0x254]` @`0xE053B81E`).
- **KHÔNG CHỨNG MINH ĐƯỢC:**
  - CodecType 0xA/0xB/0xD/0xF có tới được trên R8 hay không (R8 không quảng cáo RAW movie).
  - Đường ảnh tĩnh CR3/C-RAW: không đi qua EDW, và vòng này chưa lần theo nó. `FA_SetCRawBitNum`
    (`0xE013D61C` → `[0x18694]`) vẫn không có ai đọc (kết quả vòng 1).

---

## 3. Câu hỏi 3 — Descriptor cho C-RAW lossy 12-bit (type 0x0D/0x0E/0x0F)

### 3.1 type 0xE → id/Dwt/profile/CtMode [ROM]
```
E0882670  cmp r1,#0xe ; beq E0882704
E0882704  movs r0,#0x17 ; b E08826F8
E08826F8  str r0,[r2]            ; id = 0x17
E0882728  str r6,[r5] ; str r6,[r4]   ; Dwt = 3, profile = 3
E08826CC  ldr r0,[r4] ; cmp r0,#3 ; movs r0,#5 ; str r0,[r4]   ; profile 3 -> 5
E08828D6  cmp r0,#0xf ; bhi ASSERT ; movs r0,#3 ; str r0,[sp,#0x44]  ; CtMode = 3
```
Profile 5 chính là profile mà nhánh `0xE089BF8C..90` (`cmp #3 / cmp #5`) chấp nhận. Đã kiểm lại.

### 3.2 Điều kiện để mở rộng 12→14 [ROM]
```
E089BF80  ldrb r0,[r4,#9]   ; CtMode
E089BF82  cmp r0,#3 ; bne no_ext
E089BF90  cmp r0,#5 (profile) → E089BFA6: ldrb r0,[r4,#8] ; cmp r0,#0xc ; bne no_ext
E089BFAC  ldrb r0,[r5,#0x1d] ; cmp r0,#2 ; beq E089C096   ; P+0x1D = slot+0x1BF = cfg+0x11 (E088F192..94)
E089C096  hw+0x20 = 1 ; hw+0x21 = bpp+2
```
`cfg+0x11` bằng 2 khi Dwt≠0 (`0xE088286A..6E`). type 0xE có Dwt=3 nên điều kiện được thoả.

Phần cứng: `0xE089BCB2..F4` ghi `0xD2721040[14:12] = 4 | ((hw21 − bpp) >> 1) = 5`. Nếu hiệu số lẻ hoặc >6
thì ghi 0:
```
E089BCB8  ldrb.w r2,[r4,#0x79]  ; bpp
E089BCBC  ldrb.w r0,[r4,#0x7b]  ; depth nội bộ
E089BCD4  subs r0,r0,r2 ; … cmp r0,#6 ; bls → E089BCE4: orr.w r0, #4, r0 lsr #1
E089BCF0  bfi r2, r0, #0xc, #3  ; -> [0xD2721040]
```

### 3.3 ASSERT áp dụng cho CtMode 3 / profile 5 [ROM]
Danh sách giống bảng §3 của vòng 1. Có 3 điểm khác:
- `0xE088F11C..2A`: CtMode ∈ {0,3}. Giá trị 3 qua.
- `0xE088F596..B2` (cần bpp==14) **chỉ** chạy khi profile==0x13 (`cmp r0,#0x13 ; bne skip`). Profile 5 bỏ
  qua kiểm tra này.
- `0xE088F3D0..E2`: `cfg+0x38 ∈ {0x10,0x20}`. Giá trị được gán cứng 0x10 ở `0xE08828C4..C6`, nên luôn qua.

Các field của request mà `algsmgrEncInit` (`0xE088280C..944`) **đọc**: `+0x08` (mảng desc), `+0x14` (index),
`+0x1C` (id = 0x17), `+0x20/+0x24` (chỉ số tile / số tile), `+0x2C` (profile). Hàm này **không** đọc
`request+0x38` hay `request+0x50`.

Lưu ý: `cfg+0x3C..+0x50` (`sp+0x54..0x68`) **không được khởi tạo** trên đường này. Điều đó vô hại với profile
5 vì `0xE088F42C..4A` chỉ đọc chúng khi profile ∈ {0x11,0x13}. Các profile khác bị ép
`rc = 0xFFFFFFFF ×3, 0xFF, 0`:
```
E088F42C  ldrb.w r0,[sp,#0xc]  ; profile
E088F430  cmp r0,#0x11 ; beq rc_path
E088F434  cmp r0,#0x13 ; beq rc_path
E088F438  subs r0,r6,#1 ; str r0,[sp,#0x10] ; str r0,[sp,#0x14] ; str r0,[sp,#0x18]
E088F440  movs r0,#0xff ; strb.w r0,[sp,#0x1c]
```

### 3.4 Rate control [ROM]
- Bảng `0xE0881D5E` chỉ có **một** caller là `0xE0882A06`, nằm trong init thứ hai `0xE0882946`
  (type ≥0x10). Vậy type 0xD..0xF **không** dùng bảng này.
- Nhánh dựng tham số phần cứng cho profile ≠0x11/0x13 (`0xE089BFE8..C010`) cũng xoá struct rc:
  `hw+0x10=0xA, hw+0x14=1, rc{…}=0, hw+0xE8=0`.
- Đính chính vòng 1: `desc+0x28` là **khoá bitrate** (`0xE0881D68: rc+0 = desc+0x28·100`, so với
  2600/2000/1800/1600/…). `desc+0x2C` là **frame rate ×100** (`0xE0881D6C..72` → `0xE08814A8`).
  Bằng chứng: `0xE05B0552..A6` dùng `P+0x24` ∈ {2398, 2400, 2500, 2997, 5000, 5994} để chọn bitrate.
  Ví dụ `0x176A` = 59.94p.

### 3.5 Lượng tử hoá của profile 5 (thay cho rate control) [ROM]
Mỗi frame, EncSet (`0xE088223E`) chép giá trị theo chuỗi `fp` → slot (`0xE088F8FC..0E`) → `0xE089D2F4`:

| desc | fp | slot | hw | Dùng ở đâu |
|---|---|---|---|---|
| +0x3C (u16) | +0x0E (`0xE08822B8..C2`) | +6 | **+0xE2 = v << (hw21−bpp)** (`0xE089D31E..32`) | `0xE089C2C0`: `out[i] = (T14[i] >> (14−depth) hoặc << …) + hw+0xE2`, với T14 = {352, 1152, 2252} (`0xE2269A44+0xC8`). Chỉ chạy khi cờ profile 5 (bit4 của `hw+0xF0`, đặt ở `0xE089C44A..6A`) |
| +0x40 (s16, <0 ⇒ 0) | +0x10 (`0xE08822C4..F0`) | +8 | +0xC2 | `0xE089C3C4`: profile 1 → QP=4 cố định. Profile 3/5 → `0xE089C392(v, 0, min, off)` với CtMode≠0: min=0x12, off=0x18 |
| (0) | +0x12 | +0xA | +0xC4 | cộng vào QP (luôn 0) |
| +0x34 / +0x36 | +0x14 / +0x16 | +0xC / +0xE | +0xE4 / +0xE6 | Chưa rõ ý nghĩa |

```
E089C394  asrs r0,r0,#8          ; v>>8
E089C3A0  lsls r0,r0,#2 ; movs r1,#3 ; blx div   ; *4/3
E089C3A8  subs r0,r0,r4 ; adds r4,r0,r6          ; −0x18 + 0
E089C3B0  cmp r4,#0x7f ; … cmp r4,r5 (0x12)      ; clamp [18,127]
```
⇒ `desc+0x40 < 0x2000` cho QP=18, mức nhỏ nhất (chất lượng cao nhất). QP lớn hơn nghĩa là lượng tử hoá thô
hơn **[SUY LUẬN]**. `0xE0772630` là veneer nhảy tới RAM `0x88098`. Việc nó là phép chia là **[SUY LUẬN]**:
ngữ cảnh `*4/3` khớp, nhưng ROM không chứa thân hàm.

**[SUY LUẬN]** `desc+0x3C` gần như chắc chắn là **black level tính theo miền bit của nguồn**:
- Nó được dịch theo đúng số bit mở rộng.
- Nó được cộng vào các ngưỡng độ sáng định nghĩa ở miền 14-bit.

Nếu để 0 thì ngưỡng 352/1152/2252 sẽ nằm dưới black (~2048 ở 14-bit). Khi đó toàn ảnh bị coi là "sáng" và
vùng tối bị lượng tử hoá thô hơn ý định. Canon truyền giá trị theo từng frame: `r4+0x74/+0x78` →
desc+0x3C/+0x40 (`0xE05AF868..70`), lấy từ request (`0xE05B0A2A..32`). Giá trị cụ thể là bao nhiêu thì
**KHÔNG CHỨNG MINH ĐƯỢC** (chưa lần tới nơi tạo request).

### 3.6 Header: nBits ghi ra bao nhiêu? [ROM + SUY LUẬN]
- Decoder trong máy (`0xE089B652`) đọc header CRX như sau. Marker `0xFF00/0xFF10` (big-endian) nằm ở +0.
  Các field: `+8` W, `+0xC` H, `+0x10/+0x14` tile, **`+0x18` nBits → slot+0x10**, `+0x19>>4` plane,
  `+0x19&0xF` → slot+0x30 (CFA), **`+0x1A>>4` → slot+0x2C (encType = CtMode)**, `+0x1A&0xF` → slot+0x18
  (số mức DWT), `+0x1B` cờ tile.
- Phần header mở rộng (`0xE089B896..B8`) có hai thông tin:
  - `bit6` của byte cờ → **slot+0x1C8**
  - một byte → **slot+0x1C9**
- Encoder ghi **cùng** hai slot field đó từ phần cứng (`0xE088FA50..5C`):
  ```
  E088FA50  ldrb.w r1,[r8,#0x7a] ; strb.w r1,[r4,#0x1c8]   ; = hw+0x20 (cờ mở rộng = 1)
  E088FA58  ldrb.w r1,[r8,#0x7b] ; strb.w r1,[r4,#0x1c9]   ; = hw+0x21 (= 14)
  ```
- ⇒ Với type 0xE + bpp 12: **nBits = 12, cờ mở rộng = 1, depth nội bộ = 14**. Phần decoder và slot field là
  [ROM]. Việc header thật sự ghi đúng 3 giá trị này là **[SUY LUẬN]** mạnh: chưa định vị được hàm serialize
  header phía encoder, mà chỉ thấy `0xE088DE8A` (CRawDec.c) đọc `+0x1C8/+0x1C9`.
- Phát hiện phụ: layout của `cfg` trong encoder **trùng** với layout slot mà decoder điền từ header. Vì vậy
  **`desc+0x24` → cfg+0x30 là nibble CFA layout** trong header (vòng 1 ghi "không bị kiểm"). Giữ giá trị 0
  như Canon.
- Ngoài ROM (thông tin công khai, không phải bằng chứng ROM): LibRaw `crxParseImageHeader` có
  `useMedianBits/medianBits`, khớp với cặp cờ/byte này. Decoder ngoài máy cần hỗ trợ field đó.

### 3.7 Bảng descriptor đề xuất: **type 0x0E + bpp 12** (stride 0x58)

| Offset | Giá trị | Bằng chứng / ghi chú |
|---|---|---|
| +0x00 | **0x0E** | → id 0x17, Dwt 3, profile 5, CtMode 3 (§3.1). Init flag là `mgr+0x1A8+4·0x17` (`0xE0882820..28`, `0xE0882938..3E`) |
| +0x04 | W (tap_w) | W/0x2110+1 ∈{1,2} (`0xE05E2630..52`); tileW ≥ 44 (`0xE088F56A..6E`) |
| +0x08 | H | tileH ≥ 44 (`0xE088F580..84`) |
| +0x0C | 0 | x offset. Với 12-bit, phần cứng căn xuống bội của 32 px (§1.2), nên để 0 |
| +0x10 | 0 | y offset |
| +0x14 | **12** | ≥8 (`0xE088F554..58`); kích hoạt mở rộng →14 (§3.2) |
| +0x18/+0x1C | địa chỉ IBus nguồn | `0xE088229E..A2` |
| +0x20 | **stride tính bằng px** | line = stride·12/8 → u16 (`0xE08828A4..B6`). Line bytes phải < 65536. Nên chọn sao cho line là bội của 16 byte **[SUY LUẬN từ §1.2]** |
| +0x24 | 0 | nibble CFA trong header (§3.6) |
| +0x28 | 0 | Bỏ qua với type ≤0xF (chỉ `0xE08829FC..2A06` đọc) |
| +0x2C | 0 | Như trên (frame rate ×100) |
| +0x30 | 0 | Chỉ dùng với type ≥0x10 |
| +0x34/+0x36 | 0 | → hw+0xE4/+0xE6, chưa rõ ý nghĩa; Canon truyền theo frame |
| +0x3C | **black level ở miền 12-bit** (vd ~512) | ROM dịch `<<2` (§3.5). Giá trị cụ thể là [SUY LUẬN]; phải đo black thật của clip |
| +0x40 | **0** (QP=18, nhẹ nhất) | Tăng lên ≥0x2000 để nén mạnh hơn (§3.5) |
| +0x44 | 0 | Chỉ dùng để log |
| +0x48..0x54 | 0 | Do manager quản lý |

**Field bắt buộc với profile 5 mà profile 1 không cần:**
- `+0x3C`: profile 1 bỏ qua (`0xE089C2CC → 0xE089C388` memset).
- `+0x40`: profile 1 dùng QP=4 cố định.

Không có field rate control nào bắt buộc.

---

## 4. Danh sách KHÔNG CHỨNG MINH ĐƯỢC từ ROM và cách kiểm

| # | Câu hỏi | Lý do | Cách kiểm |
|---|---|---|---|
| U1 | Thứ tự bit của 12-bit packed (pack `0x11` và bộ đọc CRX) | Nằm trong phần cứng, không có code phần mềm | Cổng A (§5) |
| U2 | Header encoder có ghi đúng nBits=12 / ext=1 / 14 không | Chưa tìm thấy hàm serialize | Parse header CMP1 của clip type 0xE: đọc byte +0x18 và byte cờ mở rộng |
| U3 | Giá trị desc+0x3C/+0x40 mà Canon thật sự dùng | Đến từ request theo frame | Log `desc+0x3C/+0x40` khi Canon tự quay RAW (nếu R8 có đường đó), hoặc đọc dump RAM khi `0xE088223E` chạy |
| U4 | CodecType 0xA/0xB (kind 2) có tới được trên R8 không | Phụ thuộc menu/property | Log `[r4+0x3CC]` ở `0xE053B780` trên máy |
| U5 | Ảnh tĩnh C-RAW có đường 12-bit không | Chưa lần theo đường CR3 | Chụp burst điện tử, đọc nBits trong CR3 (exiftool/LibRaw) |
| U6 | Ý nghĩa của desc+0x34/+0x36 → hw+0xE4/+0xE6 | Chưa lần theo nơi tiêu thụ | Để 0 |
| U7 | Không có ghi `+0x37E` gián tiếp nào (qua base lệch/memcpy) | Scan chỉ bắt lệnh có imm offset | Watchpoint trong QEMU tại `[0x82E4]+0x18+0x37E` |

---

## 5. Kết luận và lộ trình

**Giữ lossless 12-bit (format 8, type 0) làm đường chính.** ROM không chặn đường này, và nó không phụ
thuộc black level hay QP.

**"C-RAW 12-bit lossy (exp)" chỉ nên mở sau khi qua cả hai cổng:**

- **Cổng A (bit order, U1):** quay 1 frame 12-bit **không nén** (format 1) khi đậy nắp ống kính. Black ≈ 512
  (0x200). Thống kê byte theo vị trí `i mod 3`:
  - LSB-first: `[~0x00±nhiễu, 0x02, 0x20]`
  - MSB-first: `[0x20, 0x02, ~nhiễu]`

  Sau đó decode cả hai cách và so độ mượt giữa hai pixel cùng màu kề nhau. Cách sai sẽ cho nhiễu chu kỳ 2 px.
- **Cổng B:** clip type 0 + bpp 12 (lossless) phải decode sạch, đồng thời header ghi nBits=12.

Khi mở type 0x0E:
- Cần nới guard `mlv_lite.c:4253` cho riêng type 0xD..0xF.
- `crx_type_to_id` phải trả id 0x17.
- Đặt `desc+0x3C` = black level 12-bit thực đo, `desc+0x40` = 0.
- Kiểm U2 ngay trên clip đầu tiên.

Rủi ro chính: Canon chỉ chạy profile 5 ở bpp 14 (§2). Nhánh mở rộng 12→14 có trong ROM nhưng chưa từng được
Canon chạy trên đường người dùng.

---

## 6. Đã quét / disasm những gì
- Disasm theo dải: `0xE0880000..0xE08A8000` (thư viện CRX), `0xE08D6000..0xE08D7000` (thanh ghi CRX),
  `0xE05AC000..0xE05B1280` (EDW H26X + Raw), `0xE05CF0FE..0xE05CF6A0` (EDW Create/test),
  `0xE053B600..0xE053BC40` (`mvrRecStart`), `0xE052A198..` (RBStmCtrl), `0xE07B9688..` (MVR init).
- Quét mẫu byte trên `0xE0000000..0xE2400000`:
  - UBFX/SBFX width 12
  - `str.w [Rn,#0xE8]` gần `#0xD0/#0xE0`
  - `str.w [Rn,#0x2AC]`
  - `str/strb/strh [Rn,#0x37E]`
  - BL tới `E0881D5E`, `E089D2F4`, `E089068A`, `E088F66C`, `E089BBF8`, `E08D6540`, `E05CF0FE`, `E05B050C`,
    `E05B05C2`, `E052A198`, `E07B9688`

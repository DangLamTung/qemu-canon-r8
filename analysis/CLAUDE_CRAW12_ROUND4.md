# C-RAW 12-bit, vòng 4 (Claude): kiểm chứng `CRAW12_REMAINING_RE.md` + đào nốt

Ngày 2026-12-16. RE tĩnh trên `qemu_model/flash/gang100.bin` (base `0xE0000000`): CPU bằng capstone 5.0.7, Sitter (Xtensa) bằng
`xtensa-esp32-elf-objdump`. Với Sitter, mỗi đoạn trích đều được disasm lại **từ đúng địa chỉ đích nhánh** (`.incbin "sitter.bin", off, len`),
nên không bị lệch byte. Script và dump nằm ở `/tmp/r4/` (`d.py`, `d2.py`, `blscan.py`, `sitter.s`, `crxlib.s`, `crxhdr.s`).
**Không sửa source, không đổi git, không đụng thẻ.**

Quy ước: **[ROM]** = có địa chỉ và disasm. **[SUY LUẬN]** = suy ra, ROM không chứng minh trực tiếp. **[NGOÀI ROM]** = kiến thức công khai
hoặc mã LibRaw. **KCMĐ** = KHÔNG CHỨNG MINH ĐƯỢC.

---

## 0. Tóm tắt (trả lời 8 câu)

| # | Kết luận | Tin cậy |
|---|---|---|
| 1 Cổng A | **Mới [ROM]:** đã tìm ra nơi Canon ghi thanh ghi pack `+0x34`. Đó là `Edmac.c` `0xE0848504` (`str.w r8,[r2,#0x34]` @`0xE084865E`), với `val = P4<<20 \| PC<<16 \| P0<<8 \| code<<4 \| 1`, `code = {P8: 3/7→0, 4/8→1, 5/9→2}`. Chính Mem1WritePath của Canon (`0xE0366D36`) chọn `P8` theo bpp: **12→4 (=0x11)**, 14→5 (=0x21), 16→bỏ qua pack. ⇒ Mã `0x11` là mã 12-bit **của Canon**, và nó chỉ khác 14-bit ở trường độ rộng. Thanh ghi định dạng nguồn CRX `0xD2721040` cũng chỉ đổi trường `bpp−8`. Phần hằng `0x2D0000` giữ nguyên giữa 12 và 14 bit. Thứ tự bit nằm trong phần cứng nên vẫn **KCMĐ**. Nghiêng mạnh về **LSB-first**. Quan trọng hơn: pack unit và bộ đọc CRX là cặp IP của Canon, cùng hỗ trợ 12-bit, nên chúng **tự khớp với nhau** bất kể thứ tự bit. Gate A chỉ còn cần cho việc decode MLV 12-bit **không nén** (format 1) | Thứ tự bit: ~90% [SUY LUẬN]. Cặp pack↔CRX khớp nhau: cao |
| 2 Cổng B | **Đã giải U2 [ROM]:** header CMP1 được dựng bởi `CreateMainH`: CRX1 `0xE08D1B9E` (ver 0x100, marker FF00) khi `slot+0x1BF=1` (Dwt=0), CRX2 `0xE08D2788` (ver 0x200, marker FF10) khi `=2` (Dwt≠0). Trong cả hai, **byte 24 = `cfg+0x10` = desc+0x14 = bpp ⇒ nBits = 12**. CRX2 ghi thêm **byte 56 bit6 = `hw+0x20`** (cờ ext) và **byte medianBits = `hw+0x21` = 14**. Byte medianBits nằm ở **offset 84** khi id ≥ 0x1B (có khối rate 0x18 byte), nhưng ở **offset 60** khi id < 0x1B, tức profile 5 (type 0xD..0xF). ⇒ **LibRaw 0.22.1 và `crxdec` sẽ decode sai thang** clip 12-bit profile 5 (§2.3). Type 0 + bpp 12 thì decode được (nBits=12, không ext) | Cao |
| 3 Sitter 12→14 | **Đúng, và khớp 1-1 với CPU.** Đoạn `0x6001b724` disasm sạch khi bắt đầu từ đúng địa chỉ: `0x6001b723` chỉ là byte đệm, không phải vùng TIE. Báo cáo cũ **bỏ sót** nhánh `profile==0x11` ở `0x6001b724`. Đã đọc nhánh profile 3 (`0x6001b880`) và LB_MODE (`0x60017ec9..f1d`) | Cao [ROM] |
| 4 CRM | **CRM = container Canon RAW Movie**. Bằng chứng: `Container [%d:MOV %d:MP4 %d:CRM]`, `mvrRecStart CRM`, `CanonCRM0001/2`. Đây là **đường người dùng có thật** trong firmware dùng chung: CodecType 0xD/0xF → kind 3 → type 0x10/0x12, bpp lấy từ `+0x37E` = **14**. `0xE05CF556` là **`encdrwrapTestEncode`** (test), được gọi bằng **BL trực tiếp** từ `0xE05CF6FA`. `0xE05CF96C` **không phải** bảng ops mà là pool chứa callback `testEDWCRMmvr*`. Có **hai** harness 12-bit khác nhau, báo cáo cũ đã gộp làm một (§4). 5472×2886 59.94p 12-bit trùng chế độ 5.5K RAW của 1D X Mark III [NGOÀI ROM] | Cao / [SUY LUẬN] cho 1DX3 |
| 5 Ảnh tĩnh | Vẫn **KCMĐ**. `[0x18694]+0` (FA_SetCRawBitNum) không có lệnh đọc nào trong module FA, và là pool duy nhất chứa literal đó. Trên CPU chỉ có một đường CR3 là kind 2 `mvrRecStart CR3` (CodecType 0xA/0xB, type 0xD/0xF + 0xE), với bpp 14 | Cao (trong phạm vi quét) |
| 6 desc+0x34/36 | Không có lệnh `ldrh/ldr/ldrd` nào đọc `hw+0xE4/+0xE6` theo imm-offset trong lib CPU. Phía Sitter, `0x6001b8ec` chỉ ghi. **Sửa báo cáo cũ:** "Canon để 0" chỉ đúng với harness test. Trên đường người dùng, EDW truyền giá trị theo frame từ request của MovieRecorder (`req+0x60`→desc+0x34, `low16(req+0x5C)`→+0x36, `0xE05B0A1E..26`, `0xE05AF854..64`). Giá trị Canon dùng: KCMĐ. Với profile 5: **giữ 0** | Trung bình |
| 7 Đề xuất | `desc_type=0x0D` (stream 1 chính của Canon); `desc+0x3C=512`; `desc+0x40=0` (QP=18, mức nhỏ nhất cho phép). **Trước khi chạy 12-bit, chạy type 0x0D + bpp 14** (tổ hợp Canon đã chạy, `desc+0x3C=2048`) để có mốc. **Bắt buộc vá `crxdec`** trước khi đánh giá ảnh (§2.3) | Cao (ROM) / trung bình (chất lượng) |
| 8 bpp | KCMĐ từ ROM. **[SUY LUẬN]** Ở profile 5, 12-bit được nâng ×4 lên miền 14-bit rồi mới lượng tử hoá, nên khi QP ≥ 18 thì bitrate 12-bit lossy có thể **gần bằng** 14-bit lossy. Lợi ích chính của 12-bit là băng thông nguồn, không phải kích thước bitstream. Phải đo | Thấp |

---

## 1. Cổng A: EDMAC pack và bộ đọc CRX [ROM]

### 1.1 Canon ghi thanh ghi pack ở đâu
Bảng pack unit `0xE1C04184` có dạng `{reg base, connect reg}` × N. Kênh 8 dùng các unit `[94,10,23,94]` (bảng `0xE1C02D58`+16·8;
94 nghĩa là không có). Unit 10 = `0xD24315C0`, nên thanh ghi điều khiển là `0xD24315F4`, đúng như `consts.h:190`.

Hàm `0xE0848504` (Edmac.c, chuỗi lỗi `0xE0846BA8`):
```
E084850A  ldr r0,[r1,#4]   ; P+4 ∈{0,1}            -> [sp]  -> bit20
E0848524  ldr r0,[r8,#0xc] ; P+C ∈{0,1,2→3}        -> sl    -> bit16..
E0848542  ldr r0,[r8]      ; P+0 ∈{0,1}            -> fp    -> bit8
E084855C  ldr r0,[r8,#8] ; subs #3 ; tbb           ; P+8: 3/7→0, 4/8→1, 5/9→2, 6→ASSERT 0xebe
E08485CA  lsls r1,r0,#0x14 ; orr sl<<16 ; orr fp<<8 ; orr sb<<4 ; orr #1  -> r8
E084865E  str.w r8,[r2,#0x34]          ; r2 = pack unit base (ldr.w r2,[r1,r4,lsl #3], r1=0xE1C04184)
```
Có hai wrapper: ghi `0xE084866E` (kênh ghi, chép 5 word) và đọc `0xE08486B6` (ép `P+4=0`). Có khoảng 170 caller trên toàn ROM, nhưng
**không caller nào nằm trong lib CRX** `0xE0880000..0xE08A8000`. ⇒ CRX đọc nguồn bằng DMA riêng (thanh ghi `0xD272xxxx`), không dùng
unpack của EDMAC.

### 1.2 Mem1WritePath chọn mã theo bpp
```
E0366D3A  ldr r1,=0xE138E518 ; memcpy(sp+0x3C, ., 0x14)   ; P = {0,0,5,0,2}
E0366D70  ldr r0,[r4,#0x54]          ; r4 = 0x16078 (RAW_LV_IMGC_STATE), +0x54 = bpp
E0366D72  cmp #0xc -> E0366DCE: P8=4 ; cmp #0xe -> P8=5 ; cmp #0x10 -> P8=6 -> bỏ qua pack
E0366D96  movs r0,#8 ; add r1,sp,#0x3c ; bl 0xE084866E   ; kênh 8
```
⇒ 12-bit → `0x11`, 14-bit → `0x21`. Khớp với `raw.c:2787..2788`.

Lệnh duy nhất ghi `state+0x54` là `0xE0366DFC`, với hằng 14. Tức là Canon có viết sẵn nhánh 12 nhưng R8 không bật nó.

**Sửa `consts.h:184`:** dòng "written once per stream start by 0xe0846810" là sai. `0xE0846810` nằm trong một handler ngắt, ghi
`chan+0x30` của kênh. Nơi ghi thanh ghi pack là `0xE0848504`, gọi từ `0xE0366D9A`.

### 1.3 Bộ đọc nguồn CRX (`0xE08D6540` → `0xD2721040`)
`[2:0]=cfg+0x14 (Co)`, `[3]=cfg+0x60`, `[7:4]=bpp−8`, `[9:8]=CFA (cfg+0x30)`, `[10]=s+0x14`, `|0x2D0000`. Bits `[14:12]` là
trường ext (`0xE089BCF0`). Ngoài `bpp` và ext, không trường nào đổi theo độ sâu bit. Phần hằng `0x2D0000` giống hệt giữa 12 và 14.

### 1.4 Kết luận Cổng A
- ROM **không** chứa thứ tự bit (KCMĐ).
- **[SUY LUẬN mạnh]** Ở cả pack unit lẫn bộ đọc CRX, chỉ có trường độ rộng phụ thuộc bpp. 14-bit đã được chứng minh là LSB-first
  (clip format 6/7 decode sạch), nên 12-bit gần như chắc cũng LSB-first.
- Với **encoder**, câu hỏi thứ tự bit thực ra không quyết định. Pack 0x11 và bộ đọc CRX 12-bit là cặp IP Canon thiết kế để chạy cùng
  nhau (Mem1WritePath có nhánh 12, lib CRX có nhánh 12), nên chúng khớp nhau dù quy ước là gì.
- Gate A (format 1, đậy nắp) vẫn nên quay, vì nó rẻ và vì writer MLV 12-bit **không nén** cùng decoder ngoài máy cần đúng thứ tự
  bit. Nó **không còn là điều kiện chặn** Cổng B. Nếu clip CRX 12-bit decode sạch thì chuỗi pack→CRX đã đúng.

---

## 2. Cổng B: header CMP1 [ROM]

### 2.1 Chọn phiên bản header
`0xE088D6D4` đọc `slot+0x1BF`. Giá trị 1 → `bl 0xE08D1B9E` (CRX1), giá trị 2 → `bl 0xE08D2788` (CRX2, `"CreateMainH"`).
`slot+0x1BF` chính là `cfg+0x11` (2 nếu Dwt≠0). Lý do: `0xE088F10C` gọi `memcpy(slot+0x130, cfg, 0x68)`, nên `slot+0x130+0x8F`
rơi vào vùng slot riêng, còn `cfg+0x11` lại được vòng 2 nối tới `P+0x1D`/`slot+0x1BF`.

### 2.2 Các byte được ghi (`r4` = cmp1TagData, `r5` = slot+0x130 = bản sao cfg)
```
CRX2 E08D27C0  strb 0xFF,[r4] ; 0x10,[r4,#1] ; 2,[r4,#4]    ; marker FF10, version 0x0200
     E08D27D2..2828                                       ; +8 W, +0xC H, +0x10 tileW, +0x14 tileH (BE)
     E08D282A  ldrb r0,[r5,#0x10] ; strb r0,[r4,#0x18]     ; byte 24 = nBits = cfg+0x10 = bpp
     E08D2846  [r4+0x19] = 0x40 | cfg+0x30                  ; 4 plane, CFA
     E08D285C  [r4+0x1A] = cfg+0x2C<<4 | cfg+0x18           ; encType = CtMode, levels = Dwt
     E08D29A0  bl 0xE08D2608(id, r4+0x24+4·nPlanes = r4+0x34, r4, …, blk)
  0xE08D2608:  r4 = cmp1+0x34
     E08D26B8/26C2  [cmp1+0x38] bit7 = (blk != 0)
     E08D26CE  ldrb r3,[slot,#0x1c8] ; bfi r0,r3,#6,#1 ; strb [cmp1+0x38]   ; byte 56 bit6 = hw+0x20 (ext)
     E08D26D8  if slot+0x1c8==1: strb slot+0x1c9 -> [cmp1+0x3C + (blk?0x18:0)]  ; medianBits = hw+0x21
     E08D2738  if có dữ liệu ext: [cmp1+0x20] |= 0x80                          ; byte 32 bit7 = extHeader
CRX1 E08D1BD4  marker FF00, version 0x0100 ; E08D1C40 ldrb [r5,#0x10] -> strb [r4,#0x18]   ; nBits = bpp
```
`slot+0x1C8/0x1C9` được encoder ghi từ `hw+0x7A/0x7B` (= `hw+0x20/0x21`, `0xE088FA50..5C`).

Biến `blk` do `0xE0881598` truyền vào. Nó khác 0 **chỉ khi** `0xE0881508(id)` trả 1, tức `id ≥ 0x1B` (rate control):
```
E0881508  cmp r0,#0x1b ; blo -> return 0 ; return 1
E0881588  bl 0xE088D794 (bitrate·100, fps)  -> blk = sp+4    ; ngược lại blk = 0
```
Decoder trong máy đọc đúng theo quy tắc này. Tại `0xE089B8A6..B8`: nếu bit7 của byte cờ bật thì offset là 0x18, ngược lại là 0
(`ldrb [ext+8+off]` → `slot+0x1C9`).

| Trường hợp | ver | byte 24 | byte 26>>4 | byte 32 b7 | byte 56 b6 | medianBits |
|---|---|---|---|---|---|---|
| type 0, bpp 12 (Gate B) | 0x100 | **12** | 0 | 0 | — | — |
| type 0xD..0xF, bpp 14 | 0x200 | 14 | 3 | 0 | 0 | — |
| type 0xD..0xF, bpp **12** | 0x200 | **12** | 3 | **1** | **1** | **14 @ byte 60** |
| type 0x10 (CRM), bpp 12 | 0x200 | 12 | 3 | 1 | 1 | 14 @ byte 84 |

### 2.3 Hệ quả cho LibRaw và `crxdec` [NGOÀI ROM, mã nguồn]
- `crx.cpp:2741-2744` đọc `useMedianBits` ở byte 56 bit6 và `medianBits` **cố định ở byte 84**, nhưng chỉ khi `size ≥ 84`. Nó
  không dịch offset theo bit7 như Canon làm. Khi decode encType 3, các hằng `median` và `maxVal` dùng **medianBits** (`:1704-1705`).
  `nBits` chỉ dùng để validate (≤14) và tính `maximum`.
- `crxdec.cpp:14` gọi `crxParseImageHeader(c, 0, 0x34)`. Với size 0x34 thì byte 56 không bao giờ được đọc, nên `medianBits = nBits = 12`.
- ⇒ Với clip **profile 5 + bpp 12**, `crxdec` sẽ dựng lại ảnh với median 2048·1024 và clip ở 4095, trong khi dữ liệu nằm ở miền 14-bit.
  Kết quả là **ảnh sai thang/clip**. Đây là lỗi của decoder, không phải của encoder. Clip type 0 + bpp 12 thì **không bị ảnh hưởng**.
- **Cần vá `crxdec` trước khi đánh giá clip lossy 12-bit:**
  1. Truyền size thật của CMP1 (`(cmp1[2]<<8|cmp1[3]) + 4`).
  2. Nếu `cmp1[32]&0x80 && cmp1[56]&0x40` thì đặt `medianBits = cmp1[(cmp1[56]&0x80) ? 84 : 60]`.
  3. Đặt tên file và scale theo `medianBits`.

---

## 3. Sitter 12→14: đối chiếu 1-1 với CPU [ROM]

Disasm lại từ `0x6001b724` (`0x6001b721 retw.n`, `0x6001b723` là byte 00 đệm):
```
6001b64d  beqz a8(CtMode-3), 6001b724              | E089BF80 ldrb [r4,#9]; cmp #3; bne no_ext
6001b724  addi a15,a5,-17 ; beqz -> 6001b86d       | E089BF88 cmp #0x11 -> E089BF96
6001b86d  beqi a6,10 -> 6001b8c0 (j 6001b73c)      | E089BF98 cmp bpp,#0xa
6001b870  addi a14,a6,-12 ; bnez -> 6001b72a       | E089BF9C cmp #0xc ; bne no_ext
6001b876  l8ui a15,[a3,15] ; bnez -> 6001b72a      | E089BFA0 ldrb [r4,#0xf] ; cbz -> E089BFAC
6001b72a  addi a8,a5,-3 ; beqz -> 6001b880         | E089BF8C cmp #3
6001b880  addi a8,a6,-12 ; bnez -> 6001b730 ; j 6001b73c   | E089BFA6 cmp bpp,#0xc
6001b730  addi a10,a5,-5 ; bnez -> 6001b650 (no-ext)| E089BF90 cmp #5
6001b736  addi a11,a6,-12 ; bnez -> no-ext         | E089BFA8
6001b73c  addi a14,a13,-2 ; bnez -> no-ext         | E089BFAC ldrb [r5,#0x1d]; cmp #2
6001b742  s8i a9(=1),[a3,32] ; a15=a6+2 ; s8i [a3,33]  | E089C096 hw+0x20=1 ; hw+0x21=bpp+2
6001b650  s8i 0,[a3,32] ; s8i a6,[a3,33]           | E089BFB2 hw+0x20=0 ; hw+0x21=bpp
```
Lưu ý cho nhánh `0x6001b86d`: ở bản CPU, profile 0x11 không thoả `bpp∈{10,12}`/`hw+0x0F==0` thì đi thẳng tới no-ext. Bản Sitter
quay lại kiểm profile 3/5 (`0x6001b72a`). Với profile 0x11 thì các phép kiểm đó đều sai, nên kết quả tương đương.

**`SetParam` Sitter `0x6001b8ec`** (entry; báo cáo cũ ghi `0x6001b8ea` là lệch 2 byte):
- `+0x79/7A/7B` = bpp/ext/depth.
- `+0xC2`=a6, `+0xC4`=a7, `+0xE4`=[a1+32], `+0xE6`=[a1+36].
- `+0xE2 = a5 << (depth−bpp)` (`0x6001b911..929`, hoặc `>>` nếu bpp>depth).
- Sau đó: profile 0x11/0x13 → `call8 0x6001b954` (nhánh rc); ngược lại, nếu `a4==0` → `call8 0x6001c874`.

Caller duy nhất: `0x60018499`. LB_MODE `0x60017ec9..0x60017f1d`: `CtMode==3 && bpp==14 && cfg+0x38==16 && cfg+0x50==1`, sai thì
log + assert (dòng 0x276). **Khớp CPU `0xE0890400..1C`.**

---

## 4. CRM và hai harness 12-bit [ROM]

- **CRM là container RAW movie.** Bằng chứng: `0xE07BA210 "arg6 Container [%d:MOV %d:MP4 %d:CRM]"`, `0xE07BB210 "StartEncCRM"`,
  `0xE07BB720 "MVR_GetInputBufferCRM Bayer %d"`, `0xE0787D90 "CanonCRM0001"`, `0xE08D848C "CreateCRXHeader CRM …"`.
- Đường người dùng (`mvrRecStart` `0xE053B780..0xE053B812`):
  - CodecType 0xD/0xF → `"mvrRecStart CRM"`, kind 3 (`str r0=3,[sp,#0x254]`). Param: `+0xD0/+0xE0=[r4+0x650]`,
    `+0xD4/+0xE4=[r4+0x654]`, `+0xE8=[r5+0x2AC]` (=14).
  - CodecType 0xA/0xB → `"mvrRecStart CR3"`, kind 2.
- **Harness 1: `encdrwrapTestEncode` `0xE05CF556`** (log `"encdrwrapTestEncode L:%d"`).
  - Được gọi bằng **`bl 0xE05CF556` @`0xE05CF6FA`** (event 1 của task test `0xE05CF6C4`; con trỏ task @`0xE05CF9C8`).
  - Tạo H264 nếu `[[0x15D24]+0xC]` bit0, CRM nếu bit1, loại thứ ba nếu bit2.
  - Nhánh CRM (`0xE05CF5D4..0xE05CF656`), struct EDW 0x120 B:
    - `+4=3` (kind 3), `+0x10=3`, `+0x14=0x176A` (59.94p), **`+0x20=0` ⇒ type 0x10** (`0xE05B051C`: `obj+0x20 ? 0x12 : 0x10`).
    - `+0xE0=5648`, `+0xE4=2016`, `+0xE8=12`.
    - **`+0xD0/+0xD4` (W/H) không được gán** (memset 0).
    - Callback `+0x28..+0x3C`, `+0x10C` = `testEDWCRMmvr*CBR` (`0xE05CF491..0xE05CF513`). Đây **chính là** "bảng" `0xE05CF96C`.
- **Harness 2: `testAlgsUnitRecord` `0xE07C1E5E`** (khác harness 1), gọi thẳng ALGSMGR:
  - Desc tại `r4+0x10`: type 0x10, W 5472, H 2886, bpp 12, stride 5648, `+0x28=0`, `+0x2C=0x176A` (`0xE07C1E9C..C2`).
- **[NGOÀI ROM / SUY LUẬN]** 5472×2886, 59.94p, 12-bit trùng chế độ RAW 5.5K của EOS-1D X Mark III (cảm biến 5472 px ngang).
  Đây là vector test dùng chung của nền tảng, không phải chế độ của R8.
- Không còn chỗ nào khác ghi bpp=12. Lý do:
  - `+0x37E` chỉ được ghi hằng 14 (vòng 2).
  - `state+0x54` của Mem1WritePath chỉ được ghi hằng 14 (`0xE0366DFC`), dù mã có nhánh 12.
  - `[0x18694]` không có ai đọc.

---

## 5. Ảnh tĩnh: KCMĐ
- `FA_SetCRawBitNum` `0xE013D61C` ghi `[0x18694]+0`. Trong `0xE013C000..0xE013E000` có 14 lần nạp `0x18694`, nhưng không lần nào
  đọc `+0`; chúng chỉ dùng `+4/8/0xC/0x10/0x14..0x2C`. Literal này chỉ có một pool (`0xE013D9B8`).
- Đường CR3 duy nhất trên CPU đi qua kind 2 (`mvrRecStart CR3`, bpp 14). Không thêm được gì so với vòng 3. Chỉ có chụp thật (R1/R3
  của vòng 3) mới trả lời được.

---

## 6. `desc+0x34/+0x36`
- Chuỗi truyền: desc → fp+0x14/16 → slot+0xC/E → `hw+0xE4/E6`. CPU ghi ở `0xE089D33E/42`, Sitter ghi ở `0x6001b932/0e`.
- Quét `ldr*/ldrd` theo imm `#0xe4/#0xe6` trong `crxlib.s` (`0xE0880000..0xE08A8000`): **0 lần đọc** (hit duy nhất `0xE0880994
  ldrd [r4,#0xe0]` thuộc struct callback khác).
- Phía Sitter có 10 lệnh `l32i …,228`, nhưng các base đều là struct khác (decoder/IPC). Chưa loại trừ được việc chép khối `hw`
  sang thanh ghi bằng memcpy.
- **Đường Canon thật** (`0xE05AF854..64` + `0xE05B0A1A..32`):
  - `desc+0x30=req+0x68`, `desc+0x38=req+0x6C`, `desc+0x36=low16(req+0x6C)`, `desc+0x34=req+0x70`
  - `desc+0x3C=req+0x74`, `desc+0x40=req+0x78`

  Các field này được MovieRecorder ghi theo frame, giá trị KCMĐ. Chỉ hai harness test để chúng bằng 0.
- Khuyến nghị: **0** cho profile 5. Lý do: không thấy consumer nào, và `0xE089C4BC..EC` (profile 5) chỉ dùng `+0xC2/+0xC4/+0xE2`.

---

## 7. Đính chính `CRAW12_REMAINING_RE.md` và đề xuất test

### 7.1 Các chỗ sai hoặc thiếu
| Báo cáo cũ | Đúng |
|---|---|
| `0xE05CF556` = "CRM Instance Create", gọi qua bảng ops `0xE05CF96C`, không có BL | Là `encdrwrapTestEncode`, có **BL `0xE05CF6FA`**. `0xE05CF96C` là pool callback. "CRM Instance Create" chỉ là log trong nhánh bit1 |
| CRM "trùng" harness MovieRecorder W=5472/H=2886 | Là **hai** harness khác nhau. CRM-EDW có `+0xE4=2016` và không gán W/H. 5472×2886 thuộc `testAlgsUnitRecord` |
| CRM là "test/không phải đường user" | CRM là container RAW movie của **đường user** (kind 3). Chỉ cấu hình bpp=12 là test |
| Sitter desync ~1 byte `0x6001b723..74f` | Không desync. `0x6001b723` là byte đệm. Thiếu nhánh `profile==0x11` @`0x6001b724` |
| `SetParam` Sitter `0x6001b8ea` | Entry là `0x6001b8ec` |
| Header CPU "chưa lần ra" | `CreateMainH` CRX1 `0xE08D1B9E` / CRX2 `0xE08D2788` + ext `0xE08D2608` (§2) |
| profile 5 ext: "nBits=12 + cờ ext ở byte 56/84" | Đúng nBits=12 và byte 56 b6. Nhưng **medianBits ở byte 60**, không phải 84 (id<0x1B) |
| `crxdec` "sẽ thấy 12b" là đủ | Với lossy 12-bit, `crxdec` **decode sai thang** (size 0x34, byte 84). Phải vá |
| "`0xD24315F4` không có literal ⇒ không quyết định được" | Đã tìm ra writer `0xE0848504` qua bảng `0xE1C04184`. Canon tự map 12→0x11 (§1). `consts.h` ghi sai địa chỉ writer |
| "Canon caller 2 để 0 ⇒ giữ 0" (desc+0x34/36) | Đúng với test. Đường user truyền giá trị theo frame, chưa biết là gì |
| Ước lượng "~3.7 bpp" cho lossy 12-bit | Đó là ước lượng cho **lossless** cắt 2 LSB. Với lossy profile 5, 12→14 ×4 nên mức tiết kiệm có thể ≈0 (§8) |

### 7.2 Đề xuất chính xác cho C-RAW lossy 12-bit (sau Gate B)
| Field | Giá trị | Lý do |
|---|---|---|
| `desc+0x00` | **0x0D** | → id 0x16, Dwt 3, profile 5, CtMode 3. Đây là type stream 1 Canon dùng khi `obj+0x118=0` (`0xE05B05EE..FE`). 0x0E (stream 2) và 0x0F cùng tham số, chỉ khác id/slot. Một descriptor thì chọn 0x0D |
| `desc+0x14` | 12 | Kích hoạt 12→14 (CPU `0xE089BFA6`, Sitter `0x6001b736`) |
| `desc+0x20` | tap_w | line = ·12/8 |
| `desc+0x3C` | **512** (= black 12-bit = 2048>>2) | `0xE089C2C0`: `thr[i] = (T[i] >> (14−depth)) + hw+0xE2`, với T = {352,1152,2252} (cả hai bộ CtMode tại `0xE2269B0C` đều như nhau); `hw+0xE2 = v << (depth−bpp) = v·4`. ⇒ ngưỡng = 2048 + {352,1152,2252}, giống hệt 14-bit với `desc+0x3C=2048`. Black 14-bit đo được là 2048–2050 |
| `desc+0x40` | **0** | `0xE089C392`: `v>>8 ≤ 0` → QP = min = 0x12 = 18. QP nhỏ nhất được phép với CtMode≠0 (profile 1 cố định QP 4). QP thấp hơn nghĩa là mịn hơn: [SUY LUẬN]. `v < 0x2100` đều cho 18 |
| `desc+0x34/36/30/28/2C/44` | 0 | §6 |

**Thứ tự đề xuất:**
1. Gate A (không chặn).
2. Gate B: type 0, bpp 12. Kỳ vọng header ver 0x100, nBits 12.
3. **type 0x0D, bpp 14, `+0x3C=2048`, `+0x40=0`.** Đây là tổ hợp Canon đã chạy (kind 2), nên làm mốc bpp/chất lượng mà không cần nguồn 12-bit.
4. type 0x0D, bpp 12, `+0x3C=512`, decode bằng `crxdec` đã vá (§2.3).

**Kiểm trên clip đầu:**
- `cmp1[0..1]=FF10`, `[4]=02`, `[24]=0x0C`, `[26]>>4=3`, `[32]&0x80`, `[56]&0x40`, `[56]&0x80==0`, `[60]=0x0E`.
- Log `mgr+0x114` (cờ ép Dwt).

---

## 8. bpp của profile 5 QP=18: KCMĐ
- ROM không cho ánh xạ QP → bước lượng tử. Các bảng `0xE2269B18` (`0,4,4,7,…,0,5,6,7,127…`) và `0xE22694D8` (`60,100,35,60`)
  chưa giải nghĩa được.
- **[SUY LUẬN]** Ở nhánh ext, nguồn 12-bit được nhân 4 (hai LSB = 0) trước khi biến đổi wavelet và lượng tử hoá ở miền 14-bit.
  Nếu bước QP 18 ≥ 4 DN (14-bit) thì nhiễu ở hai LSB đã bị lượng tử hoá bỏ đi ngay cả ở 14-bit. Khi đó bitrate 12-bit lossy
  ≈ 14-bit lossy, trong khoảng vài bpp, và 12-bit chỉ giảm băng thông nguồn (EDMAC/RAM).
- Phải đo: bước 3 và bước 4 ở §7.2, cùng cảnh, so với mốc lossless 14-bit 6.85 bpp. Nếu bước 4 không nhỏ hơn rõ rệt so với bước 3
  thì nên dùng **lossy 14-bit (type 0x0D)**: rủi ro thấp hơn, không cần Gate A.

---

## 9. Việc phải làm trên máy / PC
1. **PC (trước mọi thứ):** vá `crxdec` (§2.3), rồi decode lại một clip 14-bit cũ để chắc không đổi gì.
2. Gate A: format 1, đậy nắp, ~2 s. Thống kê byte `i mod 3`.
3. Gate B: format 8, type 0. Kỳ vọng header ver 0x100, `nBits=12`, ảnh sạch.
4. type 0x0D + bpp 14 (mốc lossy Canon): đo bytes/frame.
5. type 0x0D + bpp 12 + `+0x3C=512`: kiểm header (§7.2), so bpp với bước 4.
6. (Tuỳ) Watch `req+0x5C/0x60/0x74/0x78` nếu có cách cho Canon tự chạy kind 2/3 trong QEMU, để biết giá trị thật của
   `desc+0x34/36/3C/40`.
7. Sửa comment `consts.h:184` (writer pack là `0xE0848504` ← `0xE0366D9A`, không phải `0xe0846810`). Việc này để chủ repo làm.

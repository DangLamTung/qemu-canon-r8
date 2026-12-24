# C-RAW 12-bit — đào nốt các điểm "còn thiếu / chưa biết" (vòng 4, ROM + trạng thái)

> **ĐÃ ĐƯỢC CLAUDE KIỂM CHỨNG & ĐÍNH CHÍNH (xem `analysis/CLAUDE_CRAW12_ROUND4.md`, 2026-12-16):**
> báo cáo này có một số chỗ sai/thiếu — đáng kể nhất: (1) `0xE05CF556` là `encdrwrapTestEncode`
> (test harness, có BL `0xE05CF6FA`), không phải "CRM Instance Create" gọi qua bảng ops; CRM là
> container RAW movie của đường user (kind 3, bpp 14), 5472×2886 là harness `testAlgsUnitRecord`
> `0xE07C1E5E` (vector test 1DX3 5.5K); (2) header CMP1 đã giải xong (U2): nBits=byte 24=bpp=12,
> ext=byte 56 bit6, medianBits **byte 60** với id<0x1B (profile 5) chứ không phải 84 → **phải vá
> `crxdec`** trước khi đánh giá clip lossy 12-bit; (3) Sitter không bị desync — `0x6001b723` chỉ là
> byte đệm, entry SetParam là `0x6001b8ec`, và có nhánh profile 0x11 ở `0x6001b724`; (4) đã tìm ra
> writer thanh ghi pack (`Edmac.c 0xE0848504`; Mem1WritePath `0xE0366D36` map bpp 12→0x11/14→0x21);
> (5) `desc+0x34/+0x36` đường user có truyền giá trị (chưa biết) — harness để 0; (6) lossy 12-bit
> (profile 5, ×4 lên miền 14-bit) có thể **không giảm bpp** so với lossy 14-bit → cần đo bước 3 vs 4.
> Đề xuất mới: `desc_type=0x0D`, `desc+0x3C=512`, `desc+0x40=0`; chạy mốc type 0x0D+bpp14 trước.

Ngày 2026-12-16. Phạm vi: RE tĩnh trên `qemu_model/flash/gang100.bin` (base `0xE0000000`) với capstone
5.0.7 + `arm-none-eabi-objdump`; Sitter (Xtensa) tách blob `0xE1D11ECC` (0x5A5F8 B, load 0x60000000) và
disasm bằng `xtensa-esp32-elf-objdump` (objcopy/`.incbin` → ELF vì toolchain platformio không nhận `-b binary`).
Thẻ: đã cài lại **bản ML cũ `820bc9e`** (code = `feat/6k-experiment` hiện tại, autoexec build `d637c6eb`,
21 module, bật `audiose fsgui ogate ogprobe xpan_mmu yuvhook`, không `.RUN`).

## 0. TL;DR

| Điểm chưa biết | Kết quả lần này |
|---|---|
| **Nhánh 12→14 phía Sitter (Xtensa)** | ✅ **CÓ nhánh tương đương CPU**: `0x6001b724..0x6001b74f` — CtMode==3 + profile∈{3,5} + **bpp==12** + Dwt≠0 → `ext=1`, `depth=bpp+2`. Cùng điều kiện CPU `0xE089BF80..0xE089C0A2`. LB_MODE profile 0x13 vẫn bắt bpp==14 (`0x60017ecf..0x60017f1d`). Có caveat desync objdump ~1 byte ở vùng 0x6001b723..0x6001b74f. |
| **Canon dùng type nào cho C-RAW 12-bit** | ✅ Tìm được **setup 12-bit duy nhất của Canon**: CRM "CRM Instance Create" `0xE05CF556` (gọi qua bảng ops `0xE05CF96C`): **type 0x10, id 0x1B, profile 0x11, CtMode 3, bpp=12, stride 5648, 59.94p** (`0xE05CF5F0..0xE05CF620`), trùng MovieRecorder test harness `0xE07C1E8C..0xE07C1EC2` (W=5472, H=2886, bpp=12, stride=5648, +0x2C=0x176A). Đây là **đường movie/CRM + rate control (init thứ hai → Sitter queue)**, không phải profile 5, không phải ảnh tĩnh; **không dùng được qua `algsmgrEncInit`/`craw_crx` hiện tại** (type >0xF → worker `0xE05E2A70` → `0xE0882946`/`QueEncIni`). Ảnh tĩnh C-RAW 12-bit: vẫn **không** có bằng chứng trong CPU code. |
| **`desc+0x34/+0x36`** | Truy hết chuỗi: `desc+0x34/+0x36` → `fp+0x14/+0x16` → `slot+0xC/+0xE` → **`hw+0xE4/+0xE6`** (2×u16). **Không có consumer phần mềm** nào trong CRX lib CPU (`0xE0880000..0xE08A8000`) lẫn Sitter (đã grep toàn bộ disasm); chỉ nằm trong block tham số phần cứng. Canon caller 2 để 0 ⇒ **giữ 0**. Các field lân cận mới là thứ dùng thật: `desc+0x3C`→`hw+0xE2` (dịch ngưỡng lượng tử, `0xE089C2C0`), `desc+0x40`→`hw+0xC2` (QP, `0xE089C3FE`/`0xE089C2C0`), hằng 0→`hw+0xC4`. |
| **Cổng A (bit order 12-bit packed)** | ROM **không quyết định được** (không có code pack/unpack nguồn; encoder đọc nguồn bằng phần cứng; `0xD24315F4` PACK_CTRL không có literal trong CPU lib). Bằng chứng nghiêng **LSB-first**: EDMAC pack `0x11` = 12-bit LSB-first/giữ bit cao (cùng quy ước 14-bit `0x21`; `raw.c` + `R8_150_NEXT_PLAN.md`), CRX đọc cùng surface Canon LV (`RAW_LV_IMGC_STATE+0x88`), CRM 12-bit cũng lấy nguồn EDMAC. **Vẫn phải quay clip Gate A** (format 1, đậy nắp). |
| **Cổng B (decode 12-bit + nBits=12)** | LibRaw **0.22.1 `src/decoders/crx.cpp` hỗ trợ nBits=12**: validate `nBits<=14`, `nBits!=8` cho 4 plane; `hdr->nBits = cmp1TagData[24]`; decode dùng `nBits`/`medianBits`; `samplePrecision = nBits + IncrBitTable[..] + 1`. `crxdec.cpp` in `bits=h.nBits` → sẽ thấy `12b`. Với type 0 bpp=12 (không ext): kỳ vọng CMP1 nBits=12. Với profile 5 bpp=12 (ext): kỳ vọng nBits=12 + cờ extension trong CMP1 mở rộng (byte 56 bit6 `useMedianBits` / byte 84 `medianBits`) — **U2 phải kiểm trên clip đầu tiên**. |

## 1. Sitter: nhánh 12→14 (chi tiết)

Hàm build `hw` params phía Sitter: `0x6001b5a8..0x6001b721` (tương đương CPU `0xE089BEF8`), gọi từ CRaw
`SetParam`-equivalent. Các điểm chính:

```
0x6001b5f0  l8ui a6, [a2, 8]     ; bpp
0x6001b5ed  l8ui a5, [a2, 12]    ; profile
0x6001b5de  l8ui a8, [a2, 9]     ; CtMode
0x6001b637  l8ui a13,[a2, 29]    ; cfg+0x1D = Dwt≠0 ? 2 : ...
0x6001b608  s8i  a9, [a3, 34]    ; hw+0x22 = cfg+0x1E (như CPU)
0x6001b63a..0x6001b648              ; hw+0xF0 = a13 & 1 (cờ profile-5, như CPU 0xE089BF72/7C)
0x6001b64d  beqz a8(CtMode-3), 0x6001b724
0x6001b650  s8i a4(=0), [a3,32]  ; ext=0
0x6001b653  s8i a6(bpp), [a3,33] ; depth=bpp
...
0x6001b72a  addi a8, a5, -3      ; profile==3 ?
0x6001b72d  beqz -> 0x6001b880   ; (nhánh profile 3; objdump desync, chưa đọc trọn)
0x6001b730  addi a10, a5, -5     ; profile==5 ?
0x6001b733  bnez -> no-ext
0x6001b736  addi a11, a6, -12    ; bpp==12 ?
0x6001b739  bnez -> no-ext
0x6001b73c  addi a14, a13, -2    ; Dwt≠0 (cfg+0x1D==2) ?
0x6001b73f  bnez -> no-ext
0x6001b742  s8i a9(=1), [a3,32]  ; ext=1
0x6001b745  addi.n a15, a6, 2    ; depth=bpp+2
0x6001b74c  s8i a15, [a3,33]
```

⇒ **Sitter chấp nhận đúng tổ hợp của CPU**: `CtMode==3 (type 0xD..0xF) + profile 5 + bpp=12 + Dwt=3`
→ mở rộng 12→14 nội bộ. Ngoài ra Sitter cũng có:
- profile 0x11/0x13 → nhánh rate-control (`0x6001b67a: addi a9,a5,-17; beqz → 0x6001b752`; `-19`),
- LB_MODE profile 0x13 bắt `bpp==14`, `cfg+0x38==16`, `cfg+0x50==1` (`0x60017ecf..0x60017f1d`, giống CPU
  `0xE0890400..1C`),
- `SetParam`-equivalent `0x6001b8ea..0x6001b951`: ghi `hw+0x79..0x7B`, `+0xC2/+0xC4`, `+0xE2`, `+0xE4/+0xE6`
  (từ stack args) **đúng như CPU `0xE089D2F4`** — nên Sitter cũng không đọc `+0xE4/+0xE6` bằng phần mềm.
- Lưu ý: `xtensa-esp32-elf-objdump` mất đồng bộ ~1 byte tại 0x6001b723..0x6001b74f (vùng TIE/padding);
  các toán tử nhận dạng ở trên khớp từng byte với CPU; nếu cần tuyệt đối thì kiểm lại byte-level.

## 2. Canon 12-bit C-RAW: setup duy nhất tìm thấy (CRM)

- Hàm `0xE05CF556` ("CRM Instance Create", log `0xE05CF958`) được gọi qua bảng con trỏ `0xE05CF96C`
  (ptr `0xE05CF513`), không có caller BL trực tiếp trong 0xE0500000..0xE0900000.
- Trong nhánh tạo instance 12-bit (`0xE05CF5F0..0xE05CF620`):
  ```
  0xE05CF5F0  movw r0, #0x176a (5994 = 59.94 fps) -> sp+0x14
  0xE05CF612  movw r2, #0x1610 (5648)             -> sp+0xE0 (stride)
  0xE05CF618  mov  r2, #0x7e0  (2016)             -> sp+0xE4
  0xE05CF61E  movs r2, #12                        -> sp+0xE8 (bpp)
  ```
  cùng các field `...` trong struct instance (type 0x10 = 16; nhánh `[r0,#12]` flags).
- Đối chiếu caller 2 (MovieDS::MovieRecorder test harness) `0xE07C1E8C..0xE07C1EC2`:
  ```
  0xE07C1E9C  movs r0, #16  -> [r4,#16]   ; type = 0x10
  0xE07C1EA2  movs r0, #12  -> [r4,#36]   ; bpp = 12
  0xE07C1EAE  movw r0, #2886 -> [r4,#24]  ; H = 2886
  0xE07C1EB4  mov  r0, #5472 -> [r4,#20]  ; W = 5472
  0xE07C1EBA  movw r0, #5648 -> [r4,#48]  ; stride = 5648 px
  0xE07C1EA6  movw r0, #5994 -> [r4,#60]  ; +0x2C = 0x176A (59.94p)
  ```
- Diễn giải: type 0x10 → id 0x1B, Dwt=3, **profile 0x11** (CtMode 3), có **rate control** (bảng bitrate
  `0xE0881D5E`), đi worker thứ hai `0xE05E2A70 → 0xE0882946 / QueEncIni 0xE08903C4` (Sitter queue), không
  qua `algsmgrEncInit 0xE088280C`. W/H 5472×2886, 59.94p, 12-bit: đây là instance C-RAW movie kiểu
  CRM/test (không phải ảnh tĩnh; R8 không có menu C-RAW movie).
- ⇒ Có 2 đường cho 12-bit C-RAW:
  1. **Canon's canonical**: type 0x10 + profile 0x11 + rate control (phức tạp: cần đẩy request qua
     QueEncIni/Sitter, chưa hiểu đủ tham số rate) — không khả thi ngắn hạn.
  2. **Profile 5 + bpp 12** (type 0x0D/0x0E/0x0F, không rate control, QP tay qua `desc+0x40`,
     offset `desc+0x3C`): đã xác nhận nhánh phần cứng ở **cả CPU và Sitter**; khả thi qua
     `algsmgrEncInit` hiện tại; **chưa từng được Canon chạy** ⇒ rủi ro chưa biết nhưng có kiểm soát.
- Ảnh tĩnh C-RAW 12-bit: vẫn chưa tìm thấy đường tĩnh nào trong CPU code; khả năng là Sitter queue hoặc
  module khác chưa quét. Không chặn kế hoạch test.

## 3. Cổng A — vì sao ROM không trả lời được, và cần đo gì

- Đã grep toàn bộ CRX lib CPU (`0xE0880000..0xE08A8000`) + Sitter (`0x60000000..0x6005A5F8`) cho mọi
  chỗ đọc/ghi offset 228/230 (`0xE4/0xE6`), các lệnh `ubfx/bfx` 12-bit quanh nguồn, và hằng `0xD24315F4`
  (`RAW_LV_PACK_CTRL`): **không có code phần mềm pack/unpack 12-bit nguồn**. Encoder đọc nguồn sang
  `0xD2721040[14:12] = 4|((depth−bpp)>>1)` (12→14 ⇒ 5) & `hw+0x20/0x21` (ext/depth); phần đọc bit là phần cứng.
- Quy ước pack của EDMAC (ML R8 port đã dựng theo đó): `0x21` = 14-bit LSB-first (4 px/7 B); `0x11` =
  **12-bit LSB-first, giữ bit cao** (2 px/3 B: `b0=p0&0xFF; b1=(p0>>8)|((p1&0xF)<<4); b2=p1>>4`);
  `0x01` = 10-bit LSB-first (4 px/5 B). CRX đọc chính surface `RAW_LV_IMGC_STATE+0x88` mà EDMAC pack ghi.
  ⇒ Khả năng cao cùng LSB-first.
- **Gate A (phải quay trên máy, bản ML cũ trên thẻ làm được)**:
  `Data format` = **12-bit** (format 1, uncompressed, EDMAC pack 0x11), 1920×1080 16:9, đậy nắp ống kính,
  quay ~2 s (nên đặt RAW 12-bit, `raw.video.enabled`), rồi đọc MLV: byte tại `i mod 3` của vùng ảnh:
  - LSB-first: `[~0x00±nhiễu, 0x02, 0x20]` (black ≈ 512 = 0x200)
  - MSB-first: `[0x20, 0x02, ~nhiễu]`

  Nếu ra LSB-first ⇒ dùng được cho encoder (cùng phần cứng pack/unpack) ⇒ Gate A pass.

## 4. Cổng B — decode 12-bit & header

- `crxdec.cpp` (LibRaw 0.22.1 internal) đã build lại được hôm nay (`/tmp/crxdec`, từ `/tmp/libraw`).
  LibRaw crx.cpp không hardcode 14: `hdr->nBits = cmp1TagData[24]`; `imgdata.color.maximum=(1<<nBits)-1`;
  decode dùng `nBits`/`medianBits`; validation: `nBits<=14`, `nBits!=8` khi 4 plane ⇒ **nBits=12 hợp lệ**.
- CMP1 header: `nBits` ở byte 24 (14-bit: `0e`; kỳ vọng 12-bit: `0c`); `nPlanes`; nếu có extension header
  (size ≥ 56/84): `byte 56 bit6` = `useMedianBits`, `byte 84` = `medianBits`. Với **type 0 + bpp=12**
  (không ext): kỳ vọng nBits=12, không ext flag. Với **profile 5 + bpp=12** (ext): cần xem header ghi
  nBits=12 hay 14 + cờ ext (U2).
- Header creation CPU nằm quanh `0xE0895C00..0xE08961A0` (dựng CMP1/tag data, `0xE0895D42`), nhưng chưa
  lần ra chính xác chỗ set byte 24/56 từ `hw+0x21`/ext; không chặn: decode clip thật sẽ trả lời.
- Gate B: quay `Data format = CRX 12-bit (exp)` (format 8) hiện có; cần:
  - build lại từ branch khác (không đụng baseline `feat/6k-experiment`),
  - giữ `desc_type=0`, `desc_word8=0`, `craw.enc_bpp=14` (vô hại), guard hiện có kiểm `hw_pack==0x11` + `xb==tap_w*12/8`,
  - nếu clip bị refuse (`sensor tap not 12-bit`) → hardware/EDMAC không nhận 12-bit ở mode đó; nếu quay được → decode 285/285
    bằng `crxdec` (mong `bits=12`) + kiểm ảnh.

## 5. Code cần sửa để test C-RAW lossy 12-bit (profile 5) — chưa làm

1. Nới guard `OUTPUT_12BIT_CRX_EXP` trong `mlv_lite.c` (hiện refuse `desc_type != 0`): cho phép
   `desc_type` ∈ {0x0D, 0x0E, 0x0F} khi format 8; `crx_type_to_id` đã map 0x0D→0x16, 0x0E→0x17, 0x0F→0x18.
2. Thêm 2 knob (chưa có): `craw.desc_word15` = `desc+0x3C` (đặt = **black level 12-bit**, ~512 khi tap bị cắt
   2 LSB; ROUND2 §3.5), `craw.desc_word16` = `desc+0x40` (đặt **0** → QP=18, chất lượng cao nhất).
   Hiện `craw_crx_encode()` memset desc → `desc[15]=desc[16]=0` (offset 0, QP 18).
3. `craw.desc_word8` phải = 0 (để `desc[8]=line*8/12=tap_w`), `desc_word4=0`, `desc_word9=0`.
4. Bỏ/disable `craw.gain12` (ngõ cụt R8: `SHAD_GAIN_REGISTER` không tồn tại với DIGIC X, `raw_lv_vsync`
   không được compile).
5. In thêm vào `CRAW_TEST.LOG`: `desc[15]/desc[16]`, `mgr+0x114 & 2` (Dwt force — DEEP §5.4), và decode
   `nBits`/ext flag trên PC.

Thứ tự test: **Gate A** (bản ML cũ trên thẻ, format 1) → **Gate B** (format 8, type 0) → **C-RAW lossy 12-bit**
(type 0x0E, profile 5) → nếu ổn: đo bytes/frame & bpp thật (kỳ vọng ~3.7 bpp nếu QP 18 ~ tương đương 12-bit
lossless; profile 5 lossy QP=18 có thể còn nhỏ hơn) → đánh giá lại tốc độ writer/thẻ.

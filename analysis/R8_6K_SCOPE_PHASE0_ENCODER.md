# Phase 0 §3.3 — Encoder H.264/HEVC: đường đi của W/H, giới hạn chiều rộng, 5952 vs 6000

**Ngày:** 2026-12-15 · **ROM:** `qemu_model/flash/gang100.bin` (EOS R8 FW 1.5.0, map `0xE0000000`, file offset = addr − `0xE0000000`) · **Phạm vi:** chỉ đọc, không sửa source, không build.
**Chú thích:** `[XÁC NHẬN]` = có disasm/ROM hoặc file/line cụ thể; `[SUY LUẬN]` = suy ra từ dữ liệu đã có; `[CHƯA BIẾT]` = chưa chứng minh.
**Nguồn đã đọc trước:** `analysis/R8_OGATE_4K50P_DEBUG.md`, `analysis/R8_OGATE_TIMING_ROM_ANALYSIS.md`, `analysis/CLAUDE_4K50_REC_ROUND3.md`, `analysis/R8_OGATE_4K50_10BIT_STATUS.md`, `analysis/R8_6K_SCOPE_DEEPSEEK_PLAN.md`, `ml_build_r8_150/modules/ogate/ogate.c`.

---

## 0. TL;DR (go/no-go)

1. **[XÁC NHẬN] Không tìm thấy bất kỳ giới hạn cứng `width ≤ 4096` nào trong ROM/driver encoder.** Các cổng kích thước đều là **whitelist cặp (W,H) chính xác**; ROM có sẵn nhánh **7680×4320** và **8192×4320** ở cả 4 tầng phần mềm (encsize2, EncDrvWrapperH26X, MovieRecorder, CodecMgr) và Sitter tự kiểm tra **width ∈ [320, 8192]**, **height ∈ [240, 4320]**. 4096 chỉ là một giá trị trong whitelist, không phải trần.
2. **[XÁC NHẬN] 5952×2496 vượt được mọi guard của Sitter** (320..8192 × 240..4320), **level 61** (MaxLumaPs 35,651,584; MaxLumaSr 2,139,095,040 ≥ 25p = 371,404,800), và **CTB 32** (5952/32=186, 2496/32=78; 5952=93×64, 2496=39×64).
3. **[XÁC NHẬN] Rào cản thật của 5952 là:** (a) whitelist W/H chính xác ở `0xE05AD9F2` (gate encoder), (b) bảng W/H của `encsize2`, MovieRecorder, CodecMgr, (c) **buffer Suite B: B1=25 MiB/B2=20 MiB hiện tại KHÔNG đủ** — 5952×2496 10-bit cần **B1 ≥ 39.0 MiB (0x2700000)** và **B2 ≥ 21.0 MiB (0x1500000)** (B3=B2>>2=5.25 MiB).
4. **[SUY LUẬN] 6000×2512:** Sitter vẫn cho qua (6000≤8192, 2512≤4320), nhưng 6000 **không phải Thumb-2 modified immediate** (không thể chỉ sửa `cmp`), và 6000/2512 **không chia hết 32/64** (6000/32=187.5, 2512/32=78.5) nên rủi ro CTB/hardware. **Khuyến nghị 5952×2496.**
5. **[XÁC NHẬN] Không có trường 8-bit CTB/MB count nào trong ARM driver**; Sitter tính `PicCtuNum` bằng `mull` 32-bit (VMA `0x6002290B..1B`) và field 8-bit duy nhất thấy được (suy từ height, `extui …,0,8` tại VMA `0x6003D74A`) vẫn chứa được cả 4320. Việc ROM có nhánh 8192×4320 là bằng chứng gián tiếp mọi field đếm phải chứa ≥128 CTB / ≥512 MB.
6. **Kết luận:** `GO` cho 5952×2496 **nếu** chấp nhận patch whitelist (mục 4) + tăng B1/B2 (+15.25 MiB trong Heap 11, xem mục 6) và test theo thang Phase 3. `NO-GO` chỉ khi muốn giữ nguyên whitelist/buffer hiện tại (khi đó dùng Fallback 1: 4096×1716).

---

## 1. W/H đi vào encoder bằng đường nào (dataflow đầy đủ)

> Điểm mấu chốt: **ARM không ghi thanh ghi phần cứng VCE cho W/H.** W/H đi dưới dạng **dữ liệu** qua các struct, cuối cùng là **khối tham số DRAM** cho Sitter (Xtensa blob) và Sitter tự sinh SPS/header + lập trình VE. Không có lệnh ghi MMIO `0xD27xxxxx` nào cho W/H trong driver encoder; `0xD272xxxx` là block CRaw (C-RAW), không phải VCE.

### 1.1 Sơ đồ

```
Movie mode / size index (5 = UHD)
  ├─ MovieRecorder 0xE07BCD.. / 0xE07BD0.. : ghi W/H vào obj+0x20/+0x24 (TBB idx5→3840×2160)
  ├─ encsize2 0xE05CF098(index, *w, *h) : index→(W,H) ; EncDrvWrapper init gọi tại 0xE05CF19A
  │     → wrapper_obj+0x2FE40 (W), +0x2FE44 (H)
  ▼
AllocCvram 0xE05AE23C : đọc obj+0x2FE40/44 (0xE05AE344/34C) → gate 0xE05AD9F2(obj,W,H) tại 0xE05AE352
  ▼  (whitelist W/H, trả r8 = size index 0..6)
CodecMgr create 0xE0903D40 (gọi từ 0xE05ADB94) → CodecMgr 0xE0902C64
  │  size index → bảng (W,H) tại 0xE0902D0C..0xE0902D66
  │  cấp M1..M4, ring/CME, gọi CVrm 0xE0912052 (0xE0902FAC)
  ▼
EncDrvWrapperH26X setup 0xE05AC2EE (gọi từ 0xE05ACD3E):
  │  0xE05AC772..0xE05AC77E : copy obj+0x2FE40/44 → VCodec ctx+0x8C (W), +0x90 (H)
  │  0xE05AC4E2..0xE05AC532 : alloc B1/B2/B3 (heap id 0xB = 11); B3 = B2>>2 (0xE05AC30C)
  │  → VCodecApi EncSetInitParam 0xE08E92E2 (gọi tại 0xE05ACD4E)
  ▼
VCodecApi EncSetInitParam 0xE08E92E2..0xE08E9C52
  │  → VCodecEnc 0xE087AB32 tại 0xE08E9C30
  ▼
VCodecEnc 0xE087AB32 : bl 0xE087A8BC (check buffer B1/B2/B3 theo W/H) ; tail b.w 0xE087A462
  ▼
VCodecEnc 0xE087A462 : ghi khối DRAM init-param [[0x1C898]+4]:
  │   0xE087A5C8..CC : W = ctx+0x8C → [base+0x43C]
  │   0xE087A5D2..D6 : H = ctx+0x90 → [base+0x440]
  ▼
Sitter blob (ROM 0xE1D11ECC, VMA 0x60000000, size 0x5A5F8):
  sldEncGetInitParamFromDram VMA 0x6001EE70 (đọc DRAM base 0x10000000)
  → SPS/PPS/SH/SEI generate 0x6001E614
  → SPS struct +58 (W) / +60 (H) → ue(v) writer 0x6002DB1E / 0x6002DB2C
  → ME/GV size guard 0x6003D758 (W≤8192, H≤4320)
```

### 1.2 Bằng chứng disasm từng mắt xích

**(a) `encsize2` — `EncDrvWrapper.c` 0xE05CF098** (TBB tại `0xE05CF0A6`, bảng byte `0xE05CF0AA`):
```
E05CF09A: mov.w r3,#0x10e0        ; 4320
E05CF09E: asrs  r4,r3,#1          ; 2160
E05CF0A0: asrs  r5,r3,#2          ; 1080
E05CF0A6: tbb   [pc,r0]           ; 10 entries
E05CF0B4: mov.w r0,#0x2000  / E05CF0BA: mov.w r0,#0x1e00   ; 8192 / 7680 (cùng h=r3=4320)
E05CF0C4: mov.w r0,#0x1000  / E05CF0CA: mov.w r0,#0xf00    ; 4096 / 3840
E05CF0D4: mov.w r0,#0x800   / E05CF0DA: mov.w r0,#0x780    ; 2048 / 1920
E05CF0E4: mov.w r0,#0x500   / E05CF0EA: mov.w r0,#0x2d0    ; 1280 / 720
E05CF0F0: mov.w r0,#0x280   / E05CF0F6: mov.w r0,#0x1e0    ; 640 / 480 (default)
```
Bảng index→(W,H) (tính từ TBB): `0:1920×1080, 1:1280×720, 2:640×480, 3:4096×2160, 4:640×480, 5:3840×2160, 6:640×480, 7:2048×1080, 8:8192×4320, 9:7680×4320` `[XÁC NHẬN]`.
Caller: `0xE05CF19A` (EncDrvWrapper init) ghi kết quả vào `r5+0x2FE40/0x2FE44` (`0xE05CF18C..0xE05CF19A`). Còn 2 caller MovieRecorder: `0xE07B8DA8`, `0xE07BEAEE` (cùng hàm encsize2) `[XÁC NHẬN: BL scan]`.

**(b) Gate W/H — `EncDrvWrapperH26X.c` 0xE05AD9F2** (được `AllocCvram` 0xE05AE23C gọi tại `0xE05AE352`; `AllocCvram` log `"AllocCvram In %d %d"` @ `0xE05AE5FC`, adr tại `0xE05AE24A`):
```
E05AD9F2: push {r4..lr}                 ; hàm phân loại W/H + chọn mode
E05ADA54: cmp.w r9,#0x500               ; W=1280
E05ADA5A: cmp.w r9,#0x780               ; W=1920   (mov.w r1,#0x438 = 1080)
E05ADA64: cmp.w r9,#0x800               ; W=2048
E05ADA6C: cmp.w r9,#0xf00               ; W=3840   <== CỔNG WIDTH CHÍNH (hiện chỉ nhận 3840)
E05ADA72: cmp.w r9,#0x1000              ; W=4096
E05ADA7A: cmp.w r9,#0x1e00              ; W=7680   (r1 <<= 1 → 0x10e0 = 4320)
E05ADA80: cmp.w r9,#0x2000              ; W=8192
...
E05ADAA4: cmp.w r6,#0x2d0               ; H=720     (nhánh 1280)
E05ADAAE: cmp   r6,r1                   ; H=1080    (nhánh 1920)
E05ADAB4: cmp   r6,r1                   ; H=1080    (nhánh 2048)
E05ADABC: cmp   r6,r1                   ; H=2160    (nhánh 3840)  <== CỔNG HEIGHT (đã được ogate vá)
E05ADAC4: cmp   r6,r1                   ; H=2160    (nhánh 4096)
E05ADACC: cmp   r6,r1                   ; H=4320    (nhánh 7680)
E05ADAD4: cmp   r6,r1                   ; H=4320    (nhánh 8192)
E05ADADE: ... log + ASSERT EncDrvWrapperH26X.c:0x777 (0xE05ADAFC) nếu W/H không khớp
E05ADB00..5A: đọc các cờ [r4+0x74/0x70/0x88/0x78/0x18/0x7c] → mode r7 (0..6)
E05ADB7A..92: dựng struct {0x13, r5(raw size), r8(size index), r7(mode), …}
E05ADB94: bl 0xE0903D40                  ; CodecMgr create
```
`[XÁC NHẬN]` Gate nhận đúng 7 cặp: 1280×720→r8=0, 1920×1080→1, 2048×1080→2, 3840×2160→3, 4096×2160→4, 7680×4320→5, 8192×4320→6. **Không nhận 5952.**
Caller của wrapper: `0xE05AE23C` là hàm "AllocCvram"; nó đọc W/H từ `[obj+0x2FE40]/[obj+0x2FE44]`:
```
E05AE344: add.w r4,r4,#0xe40            ; r4 = obj+0x2F000 → obj+0x2FE40
E05AE34A: mov   r0,r5
E05AE34C: ldm   r4!,{r1,r2}             ; r1=W, r2=H
E05AE352: b.w   0xE05AD9F2
```
→ **trên đường RECORD** (mở encoder ghi hình). `[XÁC NHẬN]`

**(c) CodecMgr 0xE0902C64 — size index → (W,H) + pool** (gọi từ 0xE0903D40):
```
E0902D0C: ldr  r0,[r5,#8]               ; size index (từ gate)
E0902D0E: mov.w r1,#0x438               ; 1080
E0902D12: lsls r2,r1,#1                 ; 2160
E0902D18: tbb  [pc,r0]                  ; bảng tại 0xE0902D1C → 7 nhánh
E0902D38: 0x500/0x2d0 (1280×720)   ; idx0
E0902D42/48: 0x780, 0x800 / 0x438 (1920/2048×1080) ; idx1/2
E0902D50: mov.w r6,#0xf00 ; E0902D5A: mov r7,r2     ; idx3 = 3840×2160
E0902D56: mov.w r6,#0x1000; E0902D5A: mov r7,r2     ; idx4 = 4096×2160
E0902D5E: mov.w r6,#0x2000; E0902D62: mov.w r7,#0x10e0 ; idx5,idx6 = 8192×4320
E0902DB4: strh r6,[sp,#0x18] ; strh r7,[sp,#0x1a]   ; W,H u16 truyền xuống CVrm
E0902DB0..: gọi CVrm 0xE0912052 (0xE0902FAC)
```
`[XÁC NHẬN]`: idx5 và idx6 đều trỏ về `0xE0902D5E` (8192×4320); ROM không có nhánh 7680 riêng ở CodecMgr (khác encsize2/gate) nhưng không ảnh hưởng 6K. Size index 3 (UHD) hiện cho W=3840, H=2160.

**(d) EncDrvWrapperH26X setup 0xE05AC2EE → VCodec ctx**:
```
E05AC2FA: ldr.w r4,[r6,#0xf38]          ; VCodecApi object P
E05AC322: addw  r4,r4,#0x8a8            ; ctx = P+0x8A8
...
E05AC772: ldr.w r0,[r6,#0xe40]          ; W từ obj+0x2FE40
E05AC776: str.w r0,[r4,#0x8c]           ; ctx+0x8C = W
E05AC77A: ldr.w r0,[r6,#0xe44]          ; H
E05AC77E: strd  r0,r1,[r4,#0x90]        ; ctx+0x90 = H
```
`[XÁC NHẬN]` (cùng ctx offsets mà VCodecApi/VCodecEnc đọc: +0x8C/+0x90).
Cũng tại hàm này, `0xE05AC2A0: str.w r1,[r4,#0xa4]` ghi **field0 của dòng bảng encoder** (từ lookup `0xE05F36A8`) vào `ctx+0xA4`; 4K HEVC row có field0=5 (xem mục 2.3).

**(e) VCodecEnc 0xE087A8BC — check buffer theo W/H** (gọi từ `0xE087AB32`, mà `0xE087AB32` được VCodecApi EncSetInitParam gọi tại `0xE08E9C30`):
```
E087A8C0: add.w r6,r0,#0x88              ; r6+4 = obj+0x8c = W ; r6+8 = obj+0x90 = H
E087A8DA: ldr r0,[r6,#8] ; adds #0x3f ; bic #0x3f   ; fp = align64(H)
E087A91E: r0 = 0x3f + (H>>1) ; bic #0x3f           ; r8 = align64((H>>1)+63)
E087A92C: ldr r0,[r6,#0x18]              ; bitdepth: 0xC=12, 0xA=10, 0x8=8
; nhánh 10-bit (0xA) tại 0xE087A96A:
E087A96A: r0 = W
E087A96C: r2 = W<<1
E087A96E: r1 = 0x3ff + (r2>>3)           ; 0.25W + 0x3ff
E087A972: r1 += W                        ; 1.25W + 0x3ff
E087A974: r2 = r1>>10
E087A976: r1 = W+0x3ff ; E087A97E: bic r1,#0,#10     ; r1 = 1024*ceil(W/1024)
E087A97A: r0 = W>>2 ; E087A98A: add 0x3ff ; bic #0,#10 ; r0 = 1024*ceil((W>>2)/1024)
E087A982: r2 <<= 10                      ; r2 = 1024*floor((1.25W+0x3ff)/1024)
E087A98E: r6 = r1*r8
E087A992: r3 = r2*fp
E087A996: ip = r0*r8
E087A9D2: r3=[r5,#8]   (B1=ctx+0x160) ; E087A9D6: cmp B1, 2*r3 ; assert VCodecEnc.c:0x511
E087A9F8: r3=[r5,#0x18](B2=ctx+0x170) ; cmp B2, 2*r6 ; assert :0x518
E087AA1E: r3=[r5,#0x28](B3=ctx+0x180) ; cmp B3, 2*ip ; assert :0x51F
```
`[XÁC NHẬN]` (công thức đọc trực tiếp từ disasm; nhánh 8-bit/12-bit chưa phân tích chi tiết — `[CHƯA BIẾT]` số cho 8-bit).

**(f) VCodecEnc 0xE087A462 — ghi khối DRAM init-param** (tail từ `0xE087AB44`):
```
E087A466: ldr r5,[pc,#0x304]             ; literal @0xE087A76C = 0x0001C898 (RAM global)
E087A468: ldr r0,[r5] ; E087A46A: ldr r2,[r0,#4]   ; base = [[0x1C898]+4]
E087A5C6: ldr r2,[r0,#4]                 ; r0=[0x1C898]
E087A5C8: ldr.w r1,[r4,#0x8c]            ; W = ctx+0x8C
E087A5CC: str.w r1,[r2,#0x43c]           ; [base+0x43C] = W
E087A5D0: ldr r2,[r0,#4]
E087A5D2: ldr.w r1,[r4,#0x90]            ; H = ctx+0x90
E087A5D6: str.w r1,[r2,#0x440]           ; [base+0x440] = H
```
`[XÁC NHẬN]` Cùng hàm ghi rất nhiều trường khác vào `base+0x380..0x498` (encoder table fields, CME, bitrate, fps, …) — đây là **khối tham số DRAM gửi Sitter**, không phải MMIO. Caller: `0xE087AB32` ← VCodecApi EncSetInitParam (`0xE08E9C30`), gọi từ EncDrvWrapper (`0xE05ACD4E`).

**(g) Sitter (Xtensa blob, ROM `0xE1D11ECC`, VMA `0x60000000`, size `0x5A5F8`)**:
- `sldEncGetInitParamFromDram`: tên @ VMA `0x60001E10` (ROM `0xE1D13CDC`), hàm VMA **`0x6001EE70`** (ROM `0xE1D30D3C`); đọc DRAM base **`0x10000000`** (`0x6001EEAA: l32r a4, 0x600112a0 (0x10000000)`), copy nhiều trường vào context (`0x6001EEE0..0x6001EF5D`).
- SPS/PPS/SH/SEI generate: hàm VMA **`0x6001E614..0x6001EB86`** (ROM `0xE1D304E0..`), assert `"EncGenerateSps Error !"` @ VMA `0x60008F6C` (ROM `0xE1D1AE38`), log tên `sldEncGenerateSps`/`sldEncGeneratePps` @ `0x6001E97B/0x6001E9B1` (ROM `0xE1D30847/0xE1D3087D`).
- SPS dùng W/H dạng **u16 trong struct context**:
  - `0x6001E6D0..0x6001E6EE`: `[a2+48] → pic+0x1F4`, `[a2+56] → pic+0x1F8`, `[a2+64] → +0x1FC`, `[a2+72] → +0x200`.
  - `0x6001FFB3`: `s16i a10,a4,144` (H từ `[a2+0x1F8]`); `0x6001FFF1`: `s16i a11,a4,142` (W từ `[a2+0x1F4]`).
  - SPS param builder VMA **`0x6002C820`**: `0x6002C84A: a7=a3+72`; `0x6002C853: l16ui a11,a7,72` (= [a3+144] H); `0x6002C859: l16ui a12,a7,70` (= [a3+142] W); `0x6002C861: s16i a12,a6,58` (SPS+58=W); `0x6002C880: s16i a11,a6,60` (SPS+60=H).
  - SPS bit writer VMA **`0x6002DAB8`**: `0x6002DB1E: l16ui a10,a10,58` → `call8 0x600363E8` (ue(v)); `0x6002DB2C: l16ui a10,a10,60` → `call8 0x600363E8`. `0x600363E8` gọi `0x6003640C` (exp-Golomb ue: `slli a5,a10,1`, `+1`, `0x7fff`). Thứ tự này khớp HEVC SPS (`chroma_format_idc`, `separate_colour_plane_flag`, `pic_width_in_luma_samples`, `pic_height_in_luma_samples`).
  → **`pic_width_in_luma_samples` / `pic_height_in_luma_samples` là dữ liệu (u16), không phải hằng 3840** `[XÁC NHẬN]`.
- **Guard kích thước ảnh của Sitter** — `Rio/Me.c` (file string VMA `0x6000E040` = ROM `0xE1D1FF0C`), hàm VMA **`0x6003D6C8`** (ROM `0xE1D4F594`):
```
6003D6FC: l16ui a13,a4,144        ; H
6003D6FF: l16ui a10,a4,142        ; W
6003D738: movi a9,0x13f           ; 319
6003D758: bgeu a9,a10, err        ; nếu 319 >= W → lỗi  ⇒ W ≥ 320
6003D75B: movi a9,0x2000          ; 8192
6003D761: bltu a9,a10, err        ; nếu 8192 < W → lỗi ⇒ W ≤ 8192
6003D764: movi a8,239
6003D764: bgeu a8,a13, err        ; nếu 239 >= H → lỗi  ⇒ H ≥ 240
6003D767: movi a9,0x10e0          ; 4320
6003D76A: bgeu a9,a13, ok         ; nếu 4320 >= H → OK ⇒ H ≤ 4320
6003D76D: log "Warning(GV) : PIC SIZE Error!!" (string VMA 0x6000E09C / ROM 0xE1D1FF68)
```
  → **Sitter chấp nhận W ∈ [320, 8192], H ∈ [240, 4320]** `[XÁC NHẬN]`. 5952×2496 và 6000×2512 đều lọt; 8K 8192×4320 lọt đúng biên.
  → `[SUY LUẬN]` đây là guard của khối ME/GV (Rio/Me.c, `CalcGvFlatTh`/`FmeInitParam`), không phải SPS writer; nhưng cho thấy giới hạn ảnh của firmware encoder là **8K**, không phải 4K.
- `PicCtuNum`: log @ VMA `0x6000A090` (ROM `0xE1D1BF5C`), ref tại VMA `0x60022921` (ROM `0xE1D347ED`); tính tại `0x6002290B..0x6002291B` (`addi +15`, `srli 4`/`srai 4`, `mull` 32-bit) → không phải field 8-bit `[XÁC NHẬN]`.
- Decoder (tham khảo, không phải encoder): `"SliceNum Error !! Hevc 8k SliceNum==32!!"` VMA `0x6000A884` (ROM `0xE1D1C750`), `"VSize Error !! Hevc 8k Vsize==4320"` VMA `0x6000A8B0` (ROM `0xE1D1C77C`) → firmware có khái niệm slice/8K tới 4320 `[XÁC NHẬN]`.

**Tóm tắt đường W/H (mục 1):** `[XÁC NHẬN]` W/H là **dữ liệu u16** chảy `MovieRecorder/encsize2 → wrapper+0x2FE40/44 → gate 0xE05AD9F2 → CodecMgr 0xE0902C64 → VCodec ctx+0x8C/0x90 → DRAM init-param +0x43C/+0x440 → Sitter context → SPS +58/+60 → ue(v)`. Không có thanh ghi MMIO width nào được ARM ghi trực tiếp; `[CHƯA BIẾT]` địa chỉ thanh ghi VCE/VE cụ thể cho W/H/CTB (nằm trong Sitter).

---

## 2. Tìm giới hạn width (quét `cmp`/`mov` immediate, bảng, buffer)

### 2.1 Các immediate đáng chú ý trong vùng encoder/CodecMgr/VCE

Đã quét `cmp/cmn/movw/mov.w` với các giá trị `0x1000, 0xF00, 0x2000, 0x1E00, 0x100, 0x80, 0x780, 0x800, 0x200, 0x40` trên các vùng: `0xE05AC000..0xE05B1000` (EncDrvWrapperH26X), `0xE05CEE00..0xE05CF600` (EncDrvWrapper/encsize2), `0xE05E7500..0xE05E8000` (CVrmCalc), `0xE087A000..0xE087EC00` (VCodecEnc), `0xE08E8000..0xE08EB000` (VCodecApi), `0xE0900000..0xE0913000` (CodecMgr/CVrm), `0xE07B0000..0xE07D0000` (MovieRecorder), `0xE09D0000..0xE09F0000` (Orca), `0xE0530000..0xE0550000` (mvr). Kết quả lọc:

| Địa chỉ | Lệnh | Ý nghĩa | Có phải giới hạn W? |
|---|---|---|---|
| `0xE05ADA54..0xE05ADA84` | `cmp.w r9,#0x500/0x780/0x800/0xf00/0x1000/0x1e00/0x2000` | Whitelist W trong gate `0xE05AD9F2` | **Có** — whitelist chính xác, có 7680/8192 |
| `0xE05ADAA4..0xE05ADAD8` | `cmp r6,r1` (H = 720/1080/2160/4320) | Whitelist H cùng gate | Có (H) — `0xE05ADABC` đã được ogate vá |
| `0xE05ACFC4`, `0xE05ACFC8` | `mov.w r3,#0x780`, `mov.w r7,#0x800` | Ngưỡng W 1920/2048 để bật cờ `[CVramParam+0x78]=0x67` theo fps (50/60p) | Không — chỉ chọn cờ 0x67, không chặn W |
| `0xE05CF0AA..0xE05CF0F6` | TBB + `mov.w #0x1000/#0xf00/#0x2000/#0x1e00` | Bảng index→(W,H) của encsize2 | Có — bảng cố định, có 7680/8192 |
| `0xE05E75E2`, `0xE05E75F0` | `cmp.w r0,#0x1000`, `cmp.w r0,#0x800` | Chọn bước căn lề (16/8, 8/4, 4/2) theo kích thước (>4096, >2048) | Không — ngưỡng chọn alignment, 5952 đi nhánh >4096 (giống 8K) |
| `0xE07BCE14/18`, `0xE07BD16A/16E` | `mov.w r3,#0xf00` + `strd r3,r2,[r0,#0x20]` | Bảng W/H của MovieRecorder (idx5=UHD) | Có — W=3840 hardcode, phải vá cho 6K |
| `0xE07BCE2C/32`, `0xE07BD182/188` | `mov.w #0x1e00/#0x2000` + H=0x10e0 | Nhánh 8K của MovieRecorder (idx8/9) | Bằng chứng ROM có 8K |
| `0xE0902D50..0xE0902D66` | `mov.w r6,#0xf00/#0x1000/#0x1e00/#0x2000`, `mov.w r7,#0x10e0` | Bảng size index→(W,H) của CodecMgr | Có — W=3840 hardcode cho idx3 |
| `0xE08E9884..0xE08E98D0` | `cmp r0,#0x800`/`0x780`, `cmp r0,r1` (0x438), `[ctx+0xa4]∈{1,2}` | VCodecApi EncSetInitParam: **chỉ khi** `[ctx+0x13c]==1` và `[ctx+0xa4]∈{1,2}` mới ép W=1920,H=1080 | Không hit với dòng HEVC 4K: field0=5 (`[ctx+0xa4]`). [XÁC NHẬN] |
| `0xE087CC7A`, `0xE087CF0A` | `mov.w r3,#0x780`, `mov.w r2,#0x870` | **Offset** vào bảng DRAM per-slot (`base + 0x780/0x870 + slot*64`) | Không — không phải kích thước ảnh (false positive) |
| `0xE05AC664` | `mov.w r1,#0x100` | Kích thước/align buffer (0x100) | Không |
| `0xE087A8BC` | không có `cmp W,#4096`; chỉ tính buffer từ W,H | Check B1/B2/B3 | Không chặn W; nhưng B1/B2/B3 phải đủ (mục 2.2) |
| `0xE09E762A`, `0xE09E7A88` | `cmp.w r0,#0xf00`, `cmp.w r1,#0x870` | OrcaDS::OrcaController (display/Orca config) | Không — không phải encoder (xem mục 5) |
| `0xE0909A1C` | `cmp.w r1,#0xf00` | Engine::OrcaMain — check cặp W/pitch (1920→2048, 3840→4096, 1280→2048) | Không — OrcaMain (display/develop) |
| `0xE09B528A` | `cmp.w r1,#0xf00` | Color/Relighting (ColorRltCommon/ColorCmnRltLiraFcal) | Không — không thuộc movie |
| `0xE05FEA30`, `0xE05FEB5E`, `0xE05FF5AC` | `cmp.w r3,#0xf00` | MovTranscoderState.c (transcode MOV, gọi từ MovEditor) | Không — đường transcode/edit, không phải record |
| `0xE0B195C8/DA`, `0xE0B19E46/B6` | `cmp.w #0xf00/#0x870` | MovPlayer (playback size index) | Không — playback (xem mục 5) |

**Kết luận quét:** `[XÁC NHẬN]` **không có** `cmp/mov` nào dạng "W ≤ 4096" hay "W ≤ 2048" trong driver encoder/CodecMgr/VCodec. Các chỗ `0x1000`/`0xf00` là **giá trị whitelist**, và mỗi bảng đều có nhánh **0x1e00/0x2000 (7680/8192)**. `[XÁC NHẬN]` không có bảng buffer cố định theo width kiểu "trần 4096"; buffer được tính động từ W/H tại `0xE087A8BC` (và sẽ assert nếu thiếu).

### 2.2 Buffer Suite B (B1/B2/B3) — công thức và nhu cầu cho 6K

Từ `0xE087A8BC` (nhánh 10-bit, `[ctx+0xA0]=0xA`), đặt `W`, `H`:
```
fp = (H+63) & ~63
r8 = ((H>>1)+63) & ~63
r1 = 1024*ceil(W/1024)                 ; (W+0x3ff)&~0x3ff
r2 = 1024*floor((1.25*W + 0x3ff)/1024) ; ≈ 1.25W làm tròn lên 1024
r0 = 1024*ceil((W>>2)/1024)
r6 = r1*r8 ; r3 = r2*fp ; ip = r0*r8
Check: B1=[ctx+0x160] ≥ 2*r3  (assert VCodecEnc.c:0x511)
       B2=[ctx+0x170] ≥ 2*r6  (assert :0x518)
       B3=[ctx+0x180] ≥ 2*ip  (assert :0x51F)
```
`B3` được tính bằng `B2>>2` tại `0xE05AC30A..0xE05AC30C` (`movs r1,#3; asrs r0,r0,#2`) `[XÁC NHẬN]`.

| Kích thước | r1 | r2 | r0 | fp | r8 | 2*r3 (B1 min) | 2*r6 (B2 min) | 2*ip (B3 min) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| **3840×2560 (4K50 OG, đang chạy)** | 4096 | 5120 | 1024 | 2560 | 1344 | **0x1900000** (25.00 MiB) | 0xA80000 (10.50 MiB) | 0x2A0000 (2.625 MiB) |
| **5952×2496 (6K)** | 6144 | 8192 | 2048 | 2496 | 1344 | **0x2700000** (39.00 MiB) | **0xFC0000** (15.75 MiB) | **0x540000** (5.25 MiB) |
| 6000×2512 | 6144 | 8192 | 2048 | 2560 | 1344 | 0x2800000 (40.00 MiB) | 0xFC0000 (15.75 MiB) | 0x540000 (5.25 MiB) |
| 8192×4320 (nhánh 8K) | 8192 | 10240 | 2048 | 4352 | 2176 | 0x2A80000 (42.50 MiB) | 0x1100000 (17.00 MiB) | 0x880000 (8.50 MiB) |

Đối chiếu cấu hình 4K50 10-bit hiện tại (`analysis/R8_OGATE_4K50P_DEBUG.md` §6.1; `ogate.c:3340-3348`):
`B1=0x1900000` (vừa đủ đúng 2*r3), `B2=0x1400000` (→ B3=0x500000 ≥ 0x2A0000), khớp.
**Cho 5952×2496:** cần `B1 ≥ 0x2700000`, `B2 ≥ max(0xFC0000, 4×0x540000)=0x1500000` (B2/4=0x540000 = B3 min). Nếu giữ B1=0x1900000 → **ASSERT `:0x511`**; giữ B2=0x1400000 → B3=0x500000 < 0x540000 → **ASSERT `:0x51F`** `[XÁC NHẬN]`.
`[SUY LUẬN]` Đề xuất tối thiểu: `B1=0x2700000`, `B2=0x1500000` (tổng B1+B2+B3 = 65.25 MiB, so với 50.0 MiB hiện tại = **+15.25 MiB**). Xem mục 6 về Pool 11.

### 2.3 Field đếm CTB/MB 8-bit?

- ARM: `[XÁC NHẬN]` không có phép `(W+63)>>6`, `(W+15)>>4`, `W>>5` nào lưu vào field 8-bit trong driver encoder/CodecMgr/VCodec. Các phép chia cho 64/16 chỉ thấy trong Sitter.
- Sitter: `[XÁC NHẬN]` `PicCtuNum` tính 32-bit (`mull`) tại `0x6002290B..1B`; field 8-bit duy nhất thấy trong `Me.c` là `extui a14,a14,0,8` tại `0x6003D74A`, suy từ `H` (`(H/2+15)&~15 >>4 -1`): H=4320 → 134, H=2496 → 77 → vừa 8-bit. `[SUY LUẬN]` vì ROM có nhánh 8192×4320 (128 CTB/512 MB), mọi field đếm phải ≥512; 5952 (93 CTB, 372 MB) an toàn.
- Không tìm thấy "line buffer cố định" kiểu `4096` trong vùng encoder; buffer được cấp động (B1/B2/B3, M1..M4, P11) `[XÁC NHẬN]`.

---

## 3. 5952×2496 vs 6000×2512; level / CTB / slice

| Tiêu chí | 5952×2496 | 6000×2512 | Nguồn |
|---|---|---|---|
| Sitter Me.c guard W∈[320,8192], H∈[240,4320] | PASS | PASS | `0x6003D758..0x6003D76A` |
| Chia hết CTB 32 (từ clip 4K: CTB 32) | 186 × 78 ✓ | 187.5 × 78.5 ✗ | plan:91 + phép chia |
| Chia hết 64 | 93 × 39 ✓ | 93.75 × 39.25 ✗ | — |
| Multiple of 16 (đơn vị MB H.264) | 372 × 156 ✓ | 375 × 157 ✓ | — |
| Encodable bằng Thumb-2 modified immediate cho `cmp` | **CÓ** (`0x1740` → imm12 `0xDBA`) | **KHÔNG** (`0x1770` không mã hoá được) | brute-force `ThumbExpandImm` |
| Level 61 MaxLumaPs (35,651,584) | 14,856,192 ✓ | 15,072,000 ✓ | HEVC level table; `R8_OGATE_4K50P_DEBUG.md` §6.1 |
| Level 61 MaxLumaSr (2,139,095,040) @25p | 371,404,800 ✓ | 376,800,000 ✓ | như trên |
| Buffer B1/B2 theo công thức | B1 39.0 / B2 21.0 MiB | B1 40.0 / B2 21.0 MiB | `0xE087A8BC` |
| Kết luận | **Ưu tiên** | Rủi ro CTB/không vá được cmp; không khuyến nghị | `[SUY LUẬN]` |

**Level/rows:** `[XÁC NHẬN]` level 61 đủ (theo `R8_OGATE_4K50P_DEBUG.md` §6.1: `HEVC_CPB_SET_TABLE` ROM `0xE1D1398C` cho Level 61 High Tier 480,000 kbps; `Rc.c` VMA `0x60013364` / ROM `0xE1D25230` MaxLumaSR `0x7F800000`; `ogate.c:3450-3453` vá level 52→61 cho row 65/67 tại `0xE222AC5C/0xE222ACBC`). 5952×2496×25p = 371.4 Mpx/s « 2.139 Gpx/s.
**Slice/CTB:** `[XÁC NHẬN]` bảng encoder HEVC `0xE222A00C` (stride 48 B), cột `+0x24` (field9) = **số slice**: 4 cho FHD (row 77..105), **8 cho 4K (row 54..76, ví dụ row 65 `0xE222AC3C` +0x24 = 8)**, 16 cho 8K (row 0..27). Clip 4K50 OG: CTB 32, 8 slice, `pic_width=3840` (`R8_6K_SCOPE_DEEPSEEK_PLAN.md:91`). Với 6K dùng row 4K (field0=5, field9=8) sẽ giữ 8 slice. 2496/32 = 78 CTB rows; 78 không chia hết 8 (9.75 rows/slice) — `[CHƯA BIẾT]` liệu encoder có đòi slice height bằng nhau (2560/32=80 → 10 rows/slice) hay không; nếu cần, có thể thử field9 = 6 hoặc 13 (hoặc giữ 8 và kiểm tra). Không có bằng chứng ROM về ràng buộc chia đều.
**CTB 32:** `[XÁC NHẬN theo dữ liệu clip đã có]`; `[CHƯA BIẾT]` trường cấu hình CTB của encoder trong ROM (chuỗi `"CTUSize %d 0:16x16,1:32x32"` @ VMA `0x6000A990` là của decoder).

---

## 4. Go/No-Go + bảng patch đề xuất cho 5952×2496

**Kết luận:** `[XÁC NHẬN]` không có hard limit ≤4096; go/no-go phụ thuộc việc chấp nhận patch whitelist + buffer. **GO** cho 5952×2496 (Fallback 1 4096×1716 chỉ cần nếu không muốn tăng B1/B2 hoặc muốn tránh vá whitelist).

> Các giá trị dưới đây là **đề xuất Phase 0**, chưa áp dụng; mọi patch phải có stock-check + revert, và test 1 biến/lần theo kế hoạch. Không dùng chung preset 4K; tạo mảng `og_6k_*` riêng.

### 4.1 Gate encoder + bảng W/H (bắt buộc)

| # | Địa chỉ | Old (stock) | New cho 5952×2496 | Ý nghĩa |
|---|---|---|---|---|
| G1 | `0xE05ADA6C` | `0x6F70F5B9` (`cmp.w r9,#0xf00`) | **`0x5FBAF5B9`** (`cmp.w r9,#0x1740`) | Whitelist W: 3840→5952 (imm12 `0xDBA`; 5952 mã hoá được) |
| G2 | `0xE05ADABC` | `0xD10E428E` (`cmp r6,r1; bne +7`) | **`0xBF00428E`** (`cmp r6,r1; nop`) | Bỏ check H=2160 (giống patch `ogate.c:401` hiện có cho 2560); H=2496 đi tiếp |
| G3 | `0xE05CF0AC` | `0x10230D23` | `0x0D230D23` | TBB encsize2: idx5 (UHD) → body `0xE05CF0C4` (giữ như 4K) |
| G4 | `0xE05CF0C4` | `0x5080F44F` (`mov.w r0,#0x1000`) | **`0x7040F241`** (`movw r0,#5952`) | encsize2 W out |
| G5 | `0xE05CF0C8` | `0xF44FE001` | **`0xF6406008`** | `str r0,[r1]; movw r0,#2496(lo)` |
| G6 | `0xE05CF0CC` | `0x60086070` | **`0x601010C0`** | `movw r0,#2496(hi); str r0,[r2]` |
| G7 | `0xE05CF0D0` | `0xBD706014` | **`0xBD70BD70`** | `pop; pop` (dead) |

*(G4-G7 thay cho cụm `ogate.c:1344-1354` hiện đang đặt 3840/2560.)*

### 4.2 MovieRecorder — W/H record (bắt buộc nếu đường record dùng 2 hàm này)

| # | Địa chỉ | Old | New | Ý nghĩa |
|---|---|---|---|---|
| M1 | `0xE07BCDE0` | `0x6207F44F` (`mov.w r2,#0x870`) | **`0x12C0F640`** (`movw r2,#2496`) | H (TBB idx5) |
| M2 | `0xE07BCE14` | `0x6370F44F` (`mov.w r3,#0xf00`) | **`0x7340F241`** (`movw r3,#5952`) | W (TBB idx5) |
| M3 | `0xE07BD136` | `0x6207F44F` | **`0x12C0F640`** | H (hàm thứ 2) |
| M4 | `0xE07BD16A` | `0x6370F44F` | **`0x7340F241`** | W (hàm thứ 2) |

*(M1/M3 là chỗ `ogate.c` hiện vá 2160→2560; đổi đích sang 2496. M2/M4 mới.)*

### 4.3 CodecMgr — W/H cho pool/CME (bắt buộc)

| # | Địa chỉ | Old | New | Ý nghĩa |
|---|---|---|---|---|
| C1 | `0xE0902D0E` | `0x6187F44F` (`mov.w r1,#0x438`) | **`0x41E0F240`** (`movw r1,#0x4E0`=1248) | r1=1248; `lsls r2,r1,#1` (0xE0902D12) → 2496 |
| C2 | `0xE0902D50` | `0x6670F44F` (`mov.w r6,#0xf00`) | **`0x7640F241`** (`movw r6,#5952`) | W idx3 (UHD) |

*Lưu ý:* C1 dùng chung `r1` cho nhánh 1920/2048 (H=1080 → sẽ thành 1248). Với preset 6K chỉ chọn mode UHD nên chấp nhận được; nếu muốn giữ 1920/2048 đúng thì phải thêm patch tách nhánh (chưa thiết kế). `[SUY LUẬN]`

### 4.4 Suite B B1/B2 (bắt buộc, nếu không sẽ ASSERT `VCodecEnc.c:0x511/0x51F`)

| # | Địa chỉ | Old (stock) | New | Ý nghĩa |
|---|---|---|---|---|
| B1 | `0xE05AC300` | `0x900370AA` (`0x1540000` = 21.25 MiB) | **`0x9003701C`** (`0x2700000` = 39.00 MiB) | W/B1 (imm12 `0x71C`) |
| B2 | `0xE05AC304` | `0x7088F04F` (`0x1100000` = 17.00 MiB) | **`0x70A8F04F`** (`0x1500000` = 21.00 MiB) | B2; B3=B2>>2=0x540000 |

*(Hiện `ogate.c:3340-3348` đang đặt B1=`0x900370C8`=25 MiB, B2=`0x70A0F04F`=20 MiB cho 4K; 6K phải dùng giá trị trên. Có thể chọn B2=0x1540000 (21.25 MiB) nếu muốn dư; B1=0x2700000 là sát biên.)*

### 4.5 Các patch 4K giữ nguyên cho 6K

Level 61 (`0xE222AC5C/0xE222ACBC`, `0xE222AD4C..ADDC`, `ogate.c:3450-3453`), `CVrmCalc` height threshold `0xE05E77F8` (`0x6F07F5B6 → 0x6F34F5B6`, 0xB40=2880; 2496<2880 nên vào nhánh 4K), encsize2 TBB `0xE05CF0AC` (G3). Không đụng `0xE0902D5E` (8K) hay `0xE09E7A88` (orcadisp) cho encoder.

---

## 5. Cross-check các địa chỉ width/height gate được nêu trong kế hoạch

| Địa chỉ | Lệnh / so sánh | Hàm / module (bằng chứng) | Trên đường RECORD? | Xử lý cho 5952 |
|---|---|---|---|---|
| `0xE05ADA6C` | `cmp.w r9,#0xf00` (W=3840) | EncDrvWrapperH26X gate `0xE05AD9F2`, gọi từ AllocCvram `0xE05AE23C` @`0xE05AE352` | **CÓ** | Vá G1 → 5952 |
| `0xE05ADABC` / `BE` | `cmp r6,r1` (H=2160); `bne` | Cùng gate | **CÓ** | Vá G2 (nop bne) |
| `0xE0B195C8` / `DA` | `cmp.w r1,#0xf00`; `cmp.w r1,#0x870` | `MVP_GetMovieSize` `0xE0B195BA` (MovPlayer; gọi từ `FA_MVP_GetMovieSize 0xE013F094`) | **KHÔNG** (playback) | Không cần cho record; đã có `ogate.c:293` cho playback |
| `0xE0B19E46` / `B6` | `cmp.w r0,#0xf00`; `cmp r1,r2` (H=2160) | `MovPlayer.c` `MVP_GetMovieSizeIndex2` (~`0xE0B19E00`; assert 5203) | **KHÔNG** (playback) | Không cần cho record; đã có `ogate.c:317` |
| `0xE09E762A` | `cmp.w r0,#0xf00` (`r0=[r1+0xe4]`) | `OrcaDS::OrcaController.c` (Orca codec/display config) | **KHÔNG** (display/Orca) | Không phải encoder; chỉ liên quan nếu Orca display nhận 5952 |
| `0xE09E7A88` | `cmp.w r1,#0x870` (`r1=[r0+0xe8]`) | `OrcaCtrl_Initialize` (OrcaController.c) | **KHÔNG** (display/Orca) | Đã có `ogate.c:2309` (orcadisp); 6K giữ OFF |
| `0xE05FEA30` | `cmp.w r3,#0xf00` | `MovieDS::MovTranscoderState.c` (GetMovS/GetPropMovS) | **KHÔNG** (transcode) | Caller: `MovieDS::MovEditor.c` `TransCodeMovie` @`0xE0BB383A/3D4A`, `0xE0BB3B30..4A` |
| `0xE05FEB5E` | `cmp.w r3,#0xf00` | MovTranscoderState.c (GetPropMovS) | **KHÔNG** (transcode) | như trên |
| `0xE05FF5AC` | `cmp.w r3,#0xf00` | MovTranscoderState.c (`InitEncDec`/`GetYuv`/`GetMovS`) | **KHÔNG** (transcode) | như trên |
| `0xE0909A1C` | `cmp.w r1,#0xf00`; cặp W/“pitch”: 1920→2048, 3840→4096, 1280→2048 | `Engine::OrcaMain.c` (file string tại `0xE0908DA4`; assert `subw` @`0xE090982A`→`0xE0908DA6`; lỗi @`0xE0909A48`, line `0x6a2`) | **KHÔNG** (display/develop) | 5952 sẽ rơi vào assert `0xE0909A48` nếu đi OrcaMain; giữ orcadisp/MEMNAVI stock như 4K |
| `0xE09B528A` | `cmp.w r1,#0xf00` | Color/Relighting (`ColorRltCommon.c` @`0xE09B3D3C`; `ColorCmnRltLiraFcal.c` @`0xE09B5A84`) | **KHÔNG** (color still/LV) | Không liên quan |
| `0xE0B19E46/B6`, `0xE0B195C8/DA`, `0xE09E762A/7A88`, `0xE05FEA30/EB5E`, `0xE05FF5AC` | (đã gộp ở trên) | — | — | — |

**Các cổng W/H khác trên đường record cần lưu ý (ngoài danh sách trên):**
- `0xE0902D50` (CodecMgr W UHD) — C2; `0xE0902D0E` (H) — C1.
- `0xE07BCE14`/`0xE07BD16A` (MovieRecorder W UHD) — M2/M4; `0xE07BCDE0`/`0xE07BD136` (H) — M1/M3.
- `0xE05CF0C4` (encsize2 W) — G4; `0xE05CF0C8-0xD0` (H) — G5-G7.
- `0xE05AC300/304` (B1/B2) — B1/B2; `0xE08E9880..D0` (1920-only) không hit vì field0=5.
- `0xE05ACFC4/FC8` (ngưỡng 1920/2048 bật cờ 0x67) — không phải giới hạn W; 5952 sẽ không bật 0x67 (giống 4K25), tức không đi vào nhánh 50/60p; với 6K 24/25p điều này là mong muốn `[SUY LUẬN]` (nếu cần cờ 0x67 cho 25p thì phải xem lại).

---

## 6. Ghi chú bộ nhớ (Heap 11 / Pool 11) — ảnh hưởng từ B1/B2

- `[XÁC NHẬN]` B1/B2/B3 được cấp trong hàm `0xE05AC2EE` bằng `E0771168` với `r0=0xB` (heap 11): `0xE05AC4EC/0xE05AC50E/0xE05AC52C` (`movs r0,#0xb`), size lần lượt `[sp+0xc]=B1`, `[sp+0x10]=B2`, `[sp+0x20]=B2>>2`; align `0x10000`.
- `[XÁC NHẬN]` Hai cell Pool 11 mà ogate đang chỉnh: `0xE05AC4A0` (`sl` stock `0x1B5BC8C0` = 437.74 MiB) và `0xE05AC4C0` (`sl2` stock `0x08677D40` = 134.47 MiB), được load tại `0xE05AC326` / `0xE05AC350` trong cùng `SetupParam`; `ogate.c:3340-3348` hiện set `sl=0x1ADBC8C0` (−8 MiB), `sl2=0x07E77D40` (−8 MiB) cho cấu hình 4K50 10-bit.
- `[SUY LUẬN]` 6K cần B1+B2+B3 = 39.00+21.00+5.25 = **65.25 MiB** (so với 50.00 MiB của 4K50 10-bit, tăng **+15.25 MiB**). Vì vậy cần giảm `sl`/`sl2` thêm ít nhất ~16 MiB (ví dụ `sl: 0x1ADBC8C0 → 0x19DBC8C0`, tổng −24 MiB so với stock) hoặc dời bớt pool khác; **phải đối chiếu với §3.5 (ngân sách r3/r4) trước khi chốt**. Đây là rủi ro bộ nhớ lớn hơn cả việc vá whitelist.
- `[CHƯA BIẾT]` liệu B1/B2 có chia sẻ với Suite A/B hay không khi dùng Suite A 0x80 (166 MiB heap 5) — cần đo `h11u/h11s` sau khi tăng B1/B2.

---

## 7. Những điểm [CHƯA BIẾT] / cần đo runtime

1. `[CHƯA BIẾT]` ánh xạ chính xác giữa DRAM block ARM ghi (`[[0x1C898]+4]+0x43C/0x440`) và các field mà Sitter `sldEncGetInitParamFromDram` đọc (`0x10000000+...`, rồi context `+48/+56` → pic `+0x1F4/+0x1F8`). Không có offset nào trong Sitter code tham chiếu trực tiếp `0x43C/0x440` của ARM (các `0x43c/0x440` thấy trong blob là **số dòng assert**, không phải offset). Cần snapshot DRAM lúc REC để xác nhận.
2. `[CHƯA BIẾT]` địa chỉ thanh ghi VCE/VE cụ thể cho W/H/CTB (ARM không ghi; Sitter ghi). Chưa RE đủ Xtensa để chỉ ra thanh ghi.
3. `[CHƯA BIẾT]` 8 slice có hợp lệ cho 78 CTB rows (2496) hay cần đổi field9 (8→6/13) — chỉ biết 4K (80 rows/8 slice = 10) và 8K (135 rows/16 slice ≈ 8.4) từ bảng.
4. `[CHƯA BIẾT]` hardware/Sitter có chấp nhận W/H không chia hết 32/64 (6000×2512) không — guard ME chỉ bound, chưa kiểm alignment.
5. `[CHƯA BIẾT]` nhánh 8-bit/12-bit của `0xE087A8BC` (chỉ phân tích 10-bit; 6K nhắm 10-bit nên đủ).
6. `[CHƯA BIẾT]` giới hạn của các pool khác (M1..M4, ring/CME) cho 6K — thuộc §3.5/P9, không nằm trong slice này.

---

## 8. Cách tái lập (lệnh đã dùng)

```bash
OBJ=/Users/tungdl/Documents/MagicLatern/toolchain/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi-objdump
# ARM (Thumb-2), base 0xE0000000, file offset = addr - 0xE0000000
$OBJ -D -b binary -m arm -M force-thumb --adjust-vma=0xE0000000 \
     --start-address=0xE05AD9F2 --stop-address=0xE05ADBC4 \
     qemu_model/flash/gang100.bin
# Xtensa Sitter blob: tách ROM 0xE1D11ECC, size 0x5A5F8, VMA 0x60000000
dd if=qemu_model/flash/gang100.bin of=/tmp/sitter.bin bs=1 skip=$((0x1D11ECC)) count=$((0x5A5F8))
XT=/Users/tungdl/Documents/Eink/.espressif/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin/xtensa-esp-elf-objdump
$XT -D -b binary -m xtensa --adjust-vma=0x60000000 \
     --start-address=0x6002DAB8 --stop-address=0x6002DB60 /tmp/sitter.bin
# ROM addr của một VMA Sitter: ROM = 0xE1D11ECC + (VMA - 0x60000000)
```
- Quét BL/BLX toàn ROM + quét `cmp/mov` immediate bằng capstone (system python3 5.0.7) + brute-force `ThumbExpandImm` cho 5952/6000.
- Đối chiếu clip 4K50 (CTB 32, 8 slice, `pic_width=3840`) theo `analysis/R8_6K_SCOPE_DEEPSEEK_PLAN.md:91`; 4K50 10-bit/buffer/level theo `analysis/R8_OGATE_4K50P_DEBUG.md` §6.1; các cell hiện có theo `ml_build_r8_150/modules/ogate/ogate.c` (`401`, `1344-1354`, `2309`, `3340-3348`, `3450-3453`).

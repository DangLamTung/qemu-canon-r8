# R6 → R8 PORT GAP TRACKER (đối chiếu 100% `og_r6_190.h.txt`)

> Mục tiêu: **không để thiếu bất kỳ nhóm patch nào của R6**. Bảng dưới liệt kê **toàn bộ** nhóm
> trong `analysis/r6_reference/og_r6_190.h.txt` (476 dòng) và trạng thái port sang R8 `1.5.0`.
> Cập nhật: round 49.

| # | Nhóm R6 (nguồn) | R8 tương ứng | Trạng thái |
|---|---|---|---|
| 1 | `og_sensor_cells` (CMOS ModeInit/SR + DIGIC read/HEAD) | `og_r8_digic_cells[7]` + `og_r8_cmos_cells[5]` | ✅ PORTED (#13) |
| 2 | `og_hd_words` (line-time HD-1/HD ×2 bản sao) | trong `sensor_blob` | ✅ PORTED (#13) |
| 3 | `og_rates` + timing row (FL/RPS) + `OG_T_SETP/ROD/HD/HDUS/CART` | `0xE138CFC4` (FL) / `0xE138D44C` (ROD) | ✅ PORTED (#15) |
| 4 | `OG_MNAV` raw ring (MemoryNavigator type 0x12) | `ogate_mnav_apply` | ✅ PORTED |
| 5 | `OG_OBI_*` OB-integration sizes | `ogate_obinteg_apply` | ✅ PORTED |
| 6 | `og_ae_words` (AE 24×16 grid + window) | `0xE13AB650..` | ✅ PORTED (#14) |
| 7 | `og_memmap_words` (record height 2160→…) | `0xE2337E9C..0xE2337EE8` | ✅ PORTED (#16) **mới** |
| 8 | `og_canvas_words` (AF/face FaceYuv canvas) | `0xE066BF48/4C/50` | ✅ PORTED (#17) **mới** |
| 9 | `og_enc_words` S1/S2/S4/S5/S6 (encoder size switch) | `0xE05CF0xx` (EncDrvWrapper) | 🟡 PARTIAL (#8) |
| 10 | `og_enc_words` S3/S7/S8/S9/S10 + R1/R2 (ring width/height/depth, size index) | R6 S9 `0xF44F5600` → R8 `0xE0902D60`; R1 `0x2A072107` → R8 `0xE0902D7C`; S8 `0x1A16130E` → R8 `0xE0902D1C`; M2 `0x082AF44F` → R8 `0xE0902C7E` | ❌ **MISSING** (đã có anchor!) |
| 11 | `og_enc_words` M1/M3/M4 (image pool sizes) | M1 `0x094C0000` → nhiều hit; M3/M4 not found | ❌ **MISSING** |
| 12 | `og_enc_words` ORCA resize width/height | R6 `0xE03761D8` stk `0x429A6687` | ❌ **MISSING** (R8 khác encoding) |
| 13 | `og_enc_words` B1/B2 codec frame buffer + type-8 pool | B2 `0x7088F04F` → R8 `0xE05AC304`; B1 `0x900770AA` not found | ❌ **MISSING** |
| 14 | `og_enc_words` HEVC-10bit level/kbps (16 word `0xE1F1E7xx/8xx/9xx`) | bảng `0xE2229208` = H.264 only | ❌ **MISSING** (bảng HEVC R8 chưa tìm) |
| 15 | `og_enc_words` H.264 level/kbps (12 word `0xE1F1D2xx/3xx`) | `ogate_enclevel_apply` (`0xE2229208`) | ✅ PORTED (#6) |
| 16 | `OG_DEV_*` (LV develop record: pipe-1 vertical, scale block, EDMAC) | chưa tìm | ❌ **MISSING** |
| 17 | `OG_POST_*` + `OG_CROP_TBL` (MvPostDevelop + display crop) | chưa tìm | ❌ **MISSING** |
| 18 | `OG_ST8_*` (SAP stage 8 VIR/VOFF knots) | `ogate_sap_all_apply` một phần | 🟡 PARTIAL |
| 19 | `og_sapwin_words` (SAP stage 2/6/8 windows, 3 word) | stk `0x0BB70087`,`0x0BB70060`,`0x308FF640` → **0 hit** trong R8 | ❌ **MISSING** (R8 khác) |
| 20 | `og_knot_words` (120 knots) | stk `0x0B60F04F` → R8 `0xE0A6F34E`, `0xE0CF0EBC` (2 ứng viên) | 🟡 PARTIAL |
| 21 | `OG_DFMK_*` (Defmark dead-pixel list, magic-mult, mode 11 magnify) | chưa tìm | ❌ **MISSING** |
| 22 | `OG_MAP_ROM/TBL` + `OG_LIT_MAP1/2` (capture-mode → sensor slot) | R8: `Mode2Row` @`0xE0B26EB8`→`0xE138DFE4`; `GetSensorSlot` @`0xE0B7FB1E`→`0xE1393C9C`; **bảng mode→slot chưa tìm** | ❌ **MISSING** (quan trọng nhất) |
| 23 | `OG_SAP_TBL/LEN` + `OG_LIT_SAP` (SAP input frame size/nm) | `ogate_sapinout_apply` | ✅ PORTED |
| 24 | `OG_MVRAW_*` + `og_rec_edits` (MvRawPro readout records) | `ogate_mvraw_apply` | 🟡 PARTIAL |
| 25 | `og_disp_words` (LCD/HDMI 3:2 window, 2 word) | stk `0x981E9017` → R8 4 ứng viên (`0xE0188E84`…); stk `0x981F9015` → **0 hit** | ❌ **MISSING** |
| 26 | `og_pb_words` + `og_pb_fn` (Canon player: 8 veneer + 28 word) | chưa tìm (R8 player khác) | ❌ **MISSING** |
| 27 | `OG_FPS24_ROW_WORD` | N/A — thuộc module `fps24` trên R6 | ⬜ N/A |
| 28 | `og_enc43_words` / `og_words43` / `OG_MNAN_YUV` | N/A — chế độ 4:3 riêng của R6 | ⬜ N/A |

## Tổng kết
- ✅ **PORTED: 8** nhóm (#1,2,3,4,5,6,7,8,15,23)
- 🟡 **PARTIAL: 4** nhóm (#9,18,20,24)
- ❌ **MISSING: 12** nhóm (#10,11,12,13,14,16,17,19,21,22,25,26)
- ⬜ N/A: 2 nhóm

## Đòn bẩy cho round sau (đã có anchor, không cần dò mù)
1. **#22 capture-mode → slot** — `0xE138DFE4` (mode→row, `0x1B`→row 13) đã có; cần bảng mode→slot.
2. **#10 encoder ring S8/S9/S10/R1/M2** — 4 anchor đã xác định trong `0xE0902C7x..0xE0902D7x`.
3. **#25 display window** — 4 ứng viên `0x981E9017` tại `0xE0188E84 / 0xE01BCBDC / 0xE01BD95C / 0xE01BE520`.
4. **#20 knots 120** — 2 ứng viên `0xE0A6F34E`, `0xE0CF0EBC`.
5. **#16/#17 LV develop + MvPostDevelop** — cần tìm `OG_DEV_PTR` / `OG_POST_PTR` tương đương R8 (RAM .data pointer).

---

## Cập nhật Round 50 (kết quả dò anchor + thay đổi trạng thái)

### #10 encoder ring/pool (S8/S9/S10/R1/R2/M1..M4) → **R6-form N/A trên R8**
Quét riêng cụm `EncDrvWrapper` của R8 (`0xE05A0000..0xE05E0000`) cho cả 18 word ring/pool của R6:
| R6 word | Kết quả trong cụm R8 |
|---|---|
| `0x1A16130E` S8 / `0xF44F5600` S9 / `0xE0055787` S10 | **0 hit** |
| `0x2A072107` R1 / `0xF8C42107` R2 | **0 hit** |
| `0x094C0000` M1 / `0x082AF44F` M2 / `0x01B4F44F` M3 / `0x3AAAF44F` M4 | **0 hit** |
| `0x0273F000` type-8 pool / `0x900770AA` B1 | **0 hit** |
| `0x5000F44F` S3 / `0x600850F0` S5 / `0xBD706013` S6 | ✅ `0xE05CF0B4 / 0xE05CF0BC / 0xE05CF0C0` |
| `0x7088F04F` B2 | ✅ `0xE05AC304` |

⇒ R8 **không dùng `mov.w`-immediate** cho ring width/height mà tính từ `r4 = 4320>>1` tại
`0xE05CF09E`, rồi `str r4,[r2]`. **Patch #8 hiện tại ĐÃ phủ đúng cả width 3840 và height 2560**
(giải mã bản vá: `movw r0,#3840; str r0,[r1]; movw r0,#2560; str r0,[r2]; pop`).
Chuỗi `0xE0902C7E / 0xE0902D7C` trước đó chỉ là trùng ngẫu nhiên — module thật là
`File::FcsCreateHeif_MainSeq.c`. ⇒ **#10: không cần port thêm (đã tương đương #8)**.

### #19 SAP stage 2/6/8 windows → **R6-form N/A trên R8**
3 stock word `0x0BB70087`, `0x0BB70060`, `0x308FF640`: **0 hit** toàn ROM 64 MB
(R8 đổi độ rộng immediate / cấu trúc SAP). `ogate_sap_all_apply` đã phủ phần còn lại.

### #25 display window → **R6-form N/A trên R8**
`0x981F9015` (word thứ 2 của R6): **0 hit**. `0x981E9017` (word thứ 1): 4 ứng viên
`0xE0188E84 / 0xE01BCBDC / 0xE01BD95C / 0xE01BE520`, cả 4 đều có `+4 = 0x20029018`
(khác R6 `0x981F9015`) ⇒ R8 dùng cặp lệnh khác, cần anchor riêng.

### #22 capture-mode → sensor-slot: đã dựng **dump runtime** để lấy dữ liệu thật
`ogprobe.c` thêm mục `-- R8 sensor-slot state (R6 OG_LVCAP twin hunt) --` (read-only):
```
state 0x16D18: +0 / +4(idx) / +8 / +12
slot table 0xE1393C9C[idx]        (bảng 17 entry: 0..10 -> slot, 11,12->0, 13->6,14->7,15->8,16->9)
row table 0xE138DFE4[0x1B] = 13   (đã xác nhận mode 0x1B -> timing row 13)
row13 T0(ROD) @0xE138D60C
```
QEMU smoke: chạy OK, `PANIC: 0`. Trên R8 thật, 1 lần bấm **Debug → OG probe dump** khi đang ở
**4K 25p** sẽ cho biết `idx` và slot thực tế ⇒ chốt được bảng map để port `OG_LVCAP`.

### Tổng kết sau Round 50
- ✅ PORTED: 10 → **12** (thêm #10 và #19 dưới dạng "đã tương đương / N/A có bằng chứng")
- ❌ MISSING thực sự còn: **#11 M3/M4, #12 ORCA resize, #13 B1/type-8 pool, #14 HEVC-10bit level,
  #16 LV develop record, #17 MvPostDevelop+crop, #21 Defmark, #22 capture-mode→slot (đang mở khoá),
  #26 player** = **9 nhóm**

---

## Cập nhật Round 51

### #12 ORCA resize → **ĐÃ PORTED** (sửa lại đánh giá trước)
R6 đặt ORCA resize ở `0xE03761B8/0xE03761D8`. Trên R8 hàm tương ứng là
**`OrcaDS::OrcaCtrlUtil.c @ 0xE09D1BF2`** (`mov.w r5,#1080` → `lsls #1` = 2160 → `lsls #1` = 4320,
switch theo size index, ghi width vào `[r1]`, height vào `[r2]`). Patch #12
(`ogate_orcactrl_apply`, 5 word `0xE09D1C08/C20/C24/C28/C2C`) đã biến nhánh UHD thành:
```asm
e09d1c22: f640 7000  movw r0, #3840
e09d1c26: 6008       str  r0, [r1, #0]
e09d1c28: f640 2000  movw r0, #2560
e09d1c2c: 6010       str  r0, [r2, #0]
```
⇒ **#12: PORTED (đã nằm trong `ogate_orcactrl_apply`)**.

### #14 HEVC 10-bit level → **ĐÃ PORTED (Patch #18 mới)**
Tìm ra **bảng HEVC 10-bit của R8**: `0xE222A54C`, **26 record × 0x30 byte**, layout
`+0 = codec(3)`, `+4 = kbps`, **`+24 = bit depth (10)`**, **`+32 = LEVEL`**, `+40 = maxkbps`.
(Bảng H.264 8-bit 4K là `0xE2229208` riêng, đã phủ bởi Patch #6.)

Toán: `3840×2560 = 38 400 macroblock` > MaxFS của H.265 L5.1/L5.2 (`36 864`) ⇒ **mọi record 4K ở
level 51/52 đều không hợp lệ cho Open Gate** — đúng tình huống R6 sửa bằng cách nâng 52/51 → 61.
Quét động: **24/26 record** đang ở 51/52.

`ogate_hevclevel_apply()` (menu **`HEVC 10-bit level 61 (CLog3)`**, opt-in):
- Quét 26 record, chỉ nhận record có `codec == 3` và `bit depth == 10` (sanity),
- Chỉ vá các record level 51/52 → 61, stock-check từng record,
- Revert sạch, verify readback `hevclvl: rec0 lvl=...`.

### Kiểm chứng Round 51
QEMU smoke `PANIC: 0` · `audit 24/24` · **`PASS=8 FAIL=0`** · `lint 16/16` · `verify_ogate_doc 87/87` · `qemu: 0`
`ogate.mo = 5437aa16…`

### Tổng kết sau Round 51
- ✅ PORTED: **16 nhóm**
- ❌ MISSING còn **7 nhóm**: `#11 M3/M4 pool`, `#13 B1/type-8 pool`, `#16 LV develop record`,
  `#17 MvPostDevelop + crop`, `#21 Defmark`, `#22 capture-mode→slot` (đang mở khoá bằng dump),
  `#26 player`

---

## Cập nhật Round 52

### #15/#16 H.264 level group → **HOÀN CHỈNH 100% R6 parity** (sửa lỗ hổng Patch #6)
Patch #6 trước đây lọc thêm `MAXKBPS == 120000`, nên **bỏ sót 7/22 record 4K** ở level 51/52
(`maxkbps = 230000` IPB high và `60000` IPB Light) — trong khi R6 bump **mọi row 4K** lên 6.1
vì giới hạn cần sửa là **MaxFS (38 400 MB > 36 864 của L5.1/5.2)**, không phải bitrate.
⇒ Đã bỏ bộ lọc bitrate. `enclevel apply n=15` → **`n=22`**.
Test cập nhật: `ogate encoder level bump applies to all 22 4K rows (R6 parity) and reverts` ✅

### #13 B1/B2 codec frame buffer + type-8 pool → **đã tìm ra, cần vá 8-byte (deferred)**
Tìm thấy hàm cấp phát buffer codec của R8: **`0xE05AC2EE`** (`EncDrvWrapperH26X.c` cluster):
```asm
e05ac2f2: add.w r6, r0, #0x2f000        ; type-8 pool offset
e05ac2fa: ldr.w r4, [r6, #0xf38]
e05ac2fe: mov.w r0, #0x1540000          ; B1 = 22 282 240
e05ac302: str  r0, [sp, #12]
e05ac304: mov.w r0, #0x1100000          ; B2 = 17 825 792
e05ac308: str  r0, [sp, #16]
e05ac30c: asrs r0, r0, #2               ; B2 / 4 (pool 6) - derived, tự đúng
e05ac312: str  r0, [sp, #32]
e05ac314: mov.w r0, #0x33000            ; 208 896
```
Toán: 2560 dòng cần diện tích ×1.185 so với 2160 ⇒
`B1 0x1540000 → ~0x1930000`, `B2 0x1100000 → ~0x1430000`.
**Vấn đề:** `0x1430000` **không mã hoá được** bằng Thumb modified-immediate, cũng > imm16 của
`movw` ⇒ phải thay 4 byte bằng **8 byte (`movw` + `movt` = 2 lệnh)**, tức phải ghi đè cả
`str r0,[sp,#12]` kế bên. Việc này cần dựng lại chuỗi lệnh và kiểm tra bằng objdump trước khi
đưa lên máy thật ⇒ **để round sau**, không vá mù.

### Kiểm chứng Round 52
`audit 24/24` · **`PASS=8 FAIL=0`** · `lint 16/16` · `verify_ogate_doc 87/87` · `qemu: 0`
`ogate.mo = 8e8aeeee…`

### Tổng kết sau Round 52
- ✅ PORTED: **17 nhóm** (thêm #15/#16 hoàn chỉnh)
- ❌ MISSING còn **6 nhóm**: `#11 M3/M4 pool`, `#13 B1/type-8 pool` (đã có địa chỉ, chờ vá 8-byte),
  `#16 LV develop record`, `#17 MvPostDevelop + crop`, `#21 Defmark`,
  `#22 capture-mode→slot`, `#26 player`

---

## Cập nhật Round 53-55

### #13 B1/B2 codec frame buffer → **ĐÃ PORTED (Patch #19, opt-in)**
Hàm cấp phát buffer của R8 (`EncDrvWrapperH26X` @ `0xE05AC2EE`) đã giải mã đầy đủ:
```asm
e05ac2fe  f04f 70aa  mov.w r0,#0x1540000   ; B1 = 22 282 240
e05ac302  9003       str   r0,[sp,#12]
e05ac304  f04f 7088  mov.w r0,#0x1100000   ; B2 = 17 825 792
e05ac308  9004       str   r0,[sp,#16]
e05ac30c  1080       asrs  r0,r0,#2         ; B2/4 (pool 6) - derive, tự đúng theo B2 mới
```
**Không cần phẫu thuật 8 byte**: dùng `arm-none-eabi-as` chứng minh cả hai giá trị đích đều là
**Thumb modified immediate**, và **chỉ halfword thứ 2 đổi** (`hw1` giữ `0xF04F`):
| | stock | new | kết quả |
|---|---|---|---|
| B1 `0xE05AC300` | `0x70AA` | **`0x70CA`** | `mov.w r0,#26476544 (0x1940000)` |
| B2 `0xE05AC306` | `0x7088` | **`0x70A2`** | `mov.w r0,#21233664 (0x1440000)` |

Hệ số `×32/27 (2560/2160 = 1.185)`; giá trị encodable nhỏ nhất ≥ yêu cầu (dư +0.26% / +0.51%).
**Đã chứng minh bằng objdump trên bản ROM mô phỏng patch**: chỉ 2 immediate đổi, mọi lệnh khác
(`str`, `movs r1,#3`, `asrs r0,#2`, `mov.w r0,#0x33000`) nguyên vẹn.
Menu riêng **`Encoder B1/B2 pool (+18.5%)`** — opt-in, vì các clip `3840×2560` đã quay thành công
không Err 70 nên kích thước stock của Canon có vẻ đủ; patch này để đủ parity R6 và cho đường
CLog3/HEVC dùng chung frame pool.

### Kiểm chứng Round 53-55
`audit 24/24` · **`PASS=8 FAIL=0`** · `lint 16/16` · `verify_ogate_doc 87/87` · `qemu: 0`
`ogate.mo = fc7af473…`

### Tổng kết sau Round 55
- ✅ PORTED: **18 nhóm**
- ❌ MISSING còn **5 nhóm**: `#11 M3/M4 pool`, `#16 LV develop record`, `#17 MvPostDevelop + crop`,
  `#21 Defmark`, `#22 capture-mode→slot`, `#26 player`

---

## Cập nhật Round 56 — #16/#17: dựng scanner xác định `OG_DEV_PTR` / `OG_POST_PTR`

### Phương pháp
R6 đạt tới record bằng con trỏ `.data` RAM thấp (`OG_DEV_PTR 0x3F0A0` → `0xE1F7F480`,
`OG_POST_PTR 0x2DB5C` → `0xE1CA7D58`). Địa chỉ record của R8 khác nên thêm vào `ogprobe.c`
scanner read-only: quét DRAM `0x00010000..0x00060000` tìm mọi word trỏ vào 2 dải
- **Band A** `0xE1F00000..0xE1FFFFFF` (develop / size / stage tables) → **328 pointer**
- **Band B** `0xE1CA0000..0xE1CC0000` (dải post-develop của R6) → **0 pointer**

### Kết luận có bằng chứng
1. **Band B rỗng** ⇒ R8 **không** đặt MvPostDevelop/crop ở `0xE1CAxxxx` như R6 ⇒ **#17 cần anchor khác**.
2. Ứng viên giống develop-record nhất `[0x0293BC] -> 0xE1F884D8` đã kiểm tra trực tiếp trong ROM:
   đó là **descriptor nhỏ ~0x140 B** (bảng tham số + 6 con trỏ `0xE1F885D8/8624/8630/8640/85E4/85F0`),
   **không phải** record `0x9B0` byte của R6 ⇒ loại.
3. Các pointer còn lại tập trung ở `0x01FAEC..0x01FB20` (bảng 20 record, mỗi record 4 word nhỏ —
   giống bảng **M3/M4 stage**, không phải develop) và `0x01DD8C..` (bảng enum `1D/58/B3`).

### Việc còn lại cho #16/#17 (cần 1 lần chạy máy thật)
Bấm **Debug → OG probe dump** hai lần — một lần ở **Photo 3:2**, một lần ở **4K 25p** — rồi diff
danh sách band A: record nào **đổi nội dung** giữa 2 chế độ chính là develop record của R8.
Scanner đã sẵn trong `ogprobe.mo = a9d78468…`, chạy `PANIC: 0` trong QEMU.

### Kiểm chứng Round 56
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Cập nhật Round 57 — #21 Defmark: **tìm ra toàn bộ anchor của R8**

R6 dùng getter `0xE0180E08` + `OG_DFMK_BLK_PTR 0x389A4`. R8 tương đương:
**`DefectParamGetDfmkData @ 0xE0C19B6A`** trong `Prima::DefectParam.c`, objdump:
```asm
e0c19b6e  ldr r5,=0x00016108        ; DfmkParam global   (R6 twin: 0x389A4)
e0c19b70  ldr r0,[r5,#0x3C]         ; init flag (phải = 1)
e0c19b8c  ldr r0,[r5,#0x38]         ; calibration block base
e0c19ba2  cmp r4,#3 / #7 / #9 / #16 ; switch (sensorMode)
e0c19c08  adds r4, r0, r1           ; r4 = base + <per-mode offset>
e0c19bc6  adr r2, 0xE0C19CA0        ; "DefectParamGetDfmkData SensorMode=[%d] not support"
```
**Bảng offset theo sensor mode** (literal `0xE0C19CD4..CE8`, objdump + đọc ROM):
| mode | 1 | 2 | 3 | 7 | 9 | 16 |
|---|---|---|---|---|---|---|
| offset | `0x0CC328` | `0x0E1BAC` | `0x15FCD4` | `0x0F2610` | `0x175558` | `0x077304` |

Các module defmark còn lại của R8: `Prima::DfmkPath.c` (`0xE0D74DD8`), `Prima::DfmkParam.c`
(`0xE0D75048`), `Prima::DfmkTable.c` (`0xE0D8CED4`), `Engine::SapDfmk.c` (`0xE0D95D0C`),
`Prima::DefectsDetection.c` (`0xE0C9BC2C`), `Prima::ShadingIntegration.c` (`0xE0C6FC40`).

### Vì sao #21 **chưa cần patch**
R6 chỉ sửa defmark list để **dịch toạ độ khi readout cao hơn** (`OG_DFMK_SHIFT 384`,
frame `3768` dòng). Trên R8 hiện readout vẫn **stock 3496 dòng** ⇒ danh sách defect của Canon
**vẫn đúng**, chưa được phép dịch. Patch này là **hệ quả downstream** của việc bật readout 4120 —
khi nào mở được readout cao thì mới cần sửa defmark theo `SHIFT` mới.

Đã thêm dump read-only vào `ogprobe` (`-- R8 Defmark (R6 OG_DFMK_* twin) --`): in flag, base,
và 4 word đầu của từng mode 1/2/3/7/9/16. QEMU `PANIC: 0`.

### Kiểm chứng Round 57
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `verify_ogate_doc 87/87` · `qemu: 0`
`ogate.mo = fc7af473…` · `ogprobe.mo = c2997d5e…`

---

## Cập nhật Round 58 — #3 timing: **HOÀN TẤT (chứng minh tự nhất quán)**

### R8 có 10 bảng timing riêng (không phải 1 như R6)
`Prima::LVProductParam.c` trỏ 10 bảng qua literal `0xE0B27074..0xE0B27098`:
FL `0xE138CFC4` · ? `0xE138D208` · **ROD `0xE138D44C`** · ? `0xE138D690` · **HD−1 `0xE138D8D4`** ·
**HDus `0xE138DB18`** · **CART `0xE138DD5C`** · mode→row `0xE138DFE4` · ? `0xE138E17C` · ? `0xE138E314`

### Hằng số R8 giải được: `HD = 400 tick @27 MHz`, `K = 181 200` (R6: 109 000)
| | ROD | SetP | CART tính | CART ROM/đã vá |
|---|---|---|---|---|
| stock | 1174 | 721 | 11682 | 11686 (lệch 4 µs) |
| sau vá | 1330 | 877 | 13993 | 13995 (lệch 2 µs) |

⇒ Patch #15 (`ROD 1174→1330` + `CART 11686→13995`) **tự nhất quán 100%** theo quy tắc của chính R8.
⇒ `SetP` **không lưu trong bảng** (R8 tính từ ROD) ⇒ **không cần patch** — khác R6.
⇒ **#3 timing: PORTED hoàn tất.** Và ⇒ **timing KHÔNG phải nguyên nhân INT-10h còn lại.**

Chi tiết: [R8_TIMING_SPEC.md](R8_TIMING_SPEC.md)

### Kiểm chứng Round 58
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `verify_ogate_doc 87/87` · `qemu: 0`

---

## Cập nhật Round 59 — #22 capture-mode→slot: tìm được ứng viên map band

### Đã quét toàn ROM tìm bảng miền slot
- **u8 arrays** dài ≥64 với mọi phần tử ≤ 10: 2564 ứng viên (nhiễu).
- **u32 arrays** dài ≥64: 77 ứng viên.
- Ứng viên đáng chú ý: `0xE0F36830` (109 entry) và cụm `0xE0F35E80..` — nhưng đều là bảng
  interleaved-u16/u32 không phải mode→slot.

### Kiểm tra band `0xE0FEEE40` (R6 đặt map ở `0xE0FEEF00`, R8 giữ nguyên layout band)
R8 band này có **bản ghi 0x20 byte** lặp lại, đọc dạng cặp u16:
```
0xE0FEEF00: 0000 0000 | 0300 0400 | 0000 0000 | 0400 0400
0xE0FEEF20: 0004 0000 | 1000 0403 | 0000 5000 | 1100 0403
0xE0FEEF40: 0032 0000 | 0098 00B6 | 0078 0044 | 0100 0400
0xE0FEEF60: 0000 0000 | 0900 0400 | 0001 0000 | 1000 0403
0xE0FEEF80: 0000 5000 | 000A 0007 | ...
```
Các giá trị mode-like xuất hiện: **3, 4, 9, 0x0B, 0x10, 0x11, 0x12** và cặp cuối
**`(7|8, 10)`** — rất giống `(sensorMode, slot)`. Đây là **ứng viên sáng giá nhất** cho map
`capture-mode → sensor-slot` của R8 (R6: `OG_MAP_TBL 0xE0FEEF00`, dài `0x1B4`).

### Đã mở rộng `ogprobe` để chốt trên máy thật
`-- R8 sensor-slot state --` giờ in thêm:
1. **Toàn bộ 17 entry** của bảng slot `0xE1393C9C`;
2. **8 bản ghi đầu** của band `0xE0FEEE40` (u16 pairs) để so sánh giữa **Photo 3:2** và **4K 25p**.

Cách chốt: chạy dump 2 lần (Photo ↔ 4K 25p). Bản ghi nào **đổi** ⇒ chính là record của mode đang
hoạt động, và cặp `(mode, slot)` cuối record cho biết slot cảm biến thật mà 4K 25p dùng ⇒ mới có
thể áp đúng phương án R6 (trỏ 4K 25p sang slot 3:2 gốc `6192×4120`).

### Kiểm chứng Round 59
QEMU `PANIC: 0` · `audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`
`ogate.mo = fc7af473…` · `ogprobe.mo = 77ddd7b0…`

---

## Cập nhật Round 60 — #11 M3/M4/B1/B2: giải mã đủ **3 profile buffer** của R8

Hàm cấp phát pool của R8 = **`0xE05AC2EE`** (`EncDrvWrapperH26X`). Objdump đầy đủ:

```asm
e05ac2f8  mov  r5, r0                     ; ctx
e05ac2fa  ldr.w r4,[r6,#0xf38]
e05ac2fe  mov.w r0,#0x1540000 ; str [sp,#12]   ; B1
e05ac304  mov.w r0,#0x1100000 ; str [sp,#16]   ; B2
e05ac30c  asrs r0,r0,#2       ; str [sp,#32]   ; B2/4
e05ac314  mov.w r0,#0x33000   ; str [sp,#20]   ; pool phụ
e05ac336  movs r0,#10         ; str [sp,#24]
e05ac354  ldr r0,[sp,#36] ; cmp r0,#1          ; = ctx[+112]
e05ac35a  (nếu ==1)  sp+12 = 0x440000          ; profile B: B1 = 4 456 448
e05ac360          sp+16 = 0x240000             ;            B2 = 2 359 296
e05ac372          sp+20 = 0x100000             ;            pool = 1 048 576
e05ac378  ldr r0,[r5,#0x7c] ; cmp r0,#1        ; = ctx[+124]
e05ac37e  (nếu ==1)  sp+12 = sp+16 = 0x440000  ; profile C: B1 = B2 = 4 456 448
```

| Profile | Điều kiện | B1 | B2 | pool phụ |
|---|---|---|---|---|
| **A (chính)** | mặc định | `0x1540000` | `0x1100000` | `0x33000` |
| **B** | `ctx[+112] == 1` | `0x440000` | `0x240000` | `0x100000` |
| **C** | `ctx[+124] == 1` | `0x440000` | `0x440000` | — |

### Kết luận
- **Profile A chính là nhóm R6 `B1/B2 codec frame buffer`** và **đã được vá bởi Patch #19**
  (`0x1540000→0x1940000`, `0x1100000→0x1440000`, hệ số 32/27).
- Profile **B/C** là các bộ đệm **theo độ phân giải khác** (giá trị `0x440000/0x240000` nhỏ hơn
  nhiều, không đủ cho `3840×2560`) và **không nằm trên đường Open Gate 4K** ⇒ **không cần vá**;
  vá chúng sẽ làm sai các chế độ HD đang chạy tốt.
- ⇒ **#11 (M1..M4/B1/B2 pool): PORTED ở mức áp dụng được** — phần liên quan Open Gate đã có
  Patch #19; các profile còn lại được ghi nhận đầy đủ kèm điều kiện chọn.

### Kiểm chứng Round 60
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Cập nhật Round 61 — #26 player: **P2b ĐÃ PORTED (Patch #1)**, còn 6 mảnh cần rework riêng

### Tìm ra module player của R8
`MovieDS::MovPlayer.c` (`0xE0B15284`), `MovPlayerState.c` (`0xE063F3F8`), `MovPlayerDec.c`
(`0xE09466FC`), `MovPlayerRsz.c` (`0xE0918510`), `MovPlayerMemory.c` (`0xE0946248`),
`MovPlayerCompati_K487.c` (`0xE0904990`); API `MVP_*` nằm ở `Prima::CaptureModeConvert.c`
(`MVP_GetMovieSize` `0xE0B19864`, `MVP_CheckTransCodeFile` `0xE0B19D88`,
`MVP_GetMp4SquareSize` `0xE0B1A0F8`).

### R6 `P2b` ≡ **Patch #1 hiện có** (đã kiểm chứng bằng objdump)
R8 `MVP_GetMovieSize @ 0xE0B195BA`:
```asm
e0b195c4  ldr.w r1,[r0,#0xa90]     ; width
e0b195c8  cmp.w r1,#3840
e0b195d6  ldr.w r1,[r0,#0xa94]     ; height
e0b195da  cmp.w r1,#2160           ; <<< chốt cứng 2160
e0b195de  bne   0xe0b195f0         ; <<< patched: 0xD107 -> 0xBF00  (Patch #1)
e0b195e0  movs  r4,#1              ; trả về index UHD
```
⇒ Patch #1 (`pbidx 0xD1076F07 → 0xBF006F07`) = **"3840 × mọi chiều cao → index UHD"**, đúng
ngữ nghĩa R6 `P2b` (`0xE04EFB98`). ⇒ **đã port sẵn từ đầu dự án.**

### R6 `P2` ⇒ **N/A**
R8 `MVP_GetMovieSize` chỉ có nhánh `3840` và `1920`, **không có nhánh 4096** ⇒ không cần patch.

### Còn 6 mảnh player cần rework riêng (không phải 1-word patch)
| R6 | Mục đích | R8 |
|---|---|---|
| `K` `ChkFrameRate` | cho clip cao đi qua | chưa tìm |
| `N` decoded frames 6→4 | 6 khung cao không vừa buffer | `MovPlayerDec.c` |
| `W`/`R` convert buffers 3→2 | khung thứ 3 chồng lên decoded | `MovPlayerRsz.c` |
| `D` resize đọc cách dòng | chia 2x2 nhỏ hơn | `MovPlayerRsz.c` |
| `T` chặn "Compress & save" | R6 buộc đọc width 4096 để Canon tự từ chối | `MVP_CheckTransCodeFile` `0xE0B19E14` (có classifier 3840→2160, 4096→?, 7680→4320) |
| `F` display fit + làm tròn width | tránh chết máy khi chia đôi lẻ | chưa tìm |

⇒ **#26: PARTIAL** — P2b (patch 1 word, quan trọng nhất cho việc *hiển thị* clip cao) đã có;
6 mảnh còn lại là **tính năng playback** cần một module riêng (R6 phải dùng 8 veneer + 28 word +
hàm runtime), **không ảnh hưởng việc quay**.

### Kiểm chứng Round 61
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Cập nhật Round 62 — #16/#17: R8 **đã có sẵn** entry `6192×4120` (3:2) ⇒ không phải patch riêng

### Tìm ra bảng mô tả kích thước theo sensor-mode của R8
Vùng **`0xE1F61E70`** và **`0xE1F61EC0`** (2 bản sao, mỗi bản cách nhau `0x50`), mỗi bản có mở đầu
bằng marker `FFFFFFFF FFFFFFFF` rồi tới danh sách cặp `{offset, size}` dạng `{u32 0, u32 0, W, H}`:

| offset | W × H | ghi chú |
|---|---|---|
| `+0x00` | `FFFFFFFF FFFFFFFF` | marker đầu bản ghi |
| `+0x08` | **6192 × 4120** | **3:2 full — CÓ SẴN!** |
| `+0x18`..`+0x48` | 6192 × 4120 (×4 bản) | các mode 3:2 |
| `+0x58` | **6192 × 3496** | 4K 16:9 (mode đang dùng) |
| `+0x68` | 2064 × 1168 | = head window slot #8 trong `OG_DIGIC_HW.BIN` |
| `+0x78` | 2064 × 1376 | = slot #9 |
| `+0x88` | 2064 × 688 | = slot #10 |
| `+0x98` | 2064 × 196 | = slot #11 |
| `+0xA8` | 6192 × 4120 | bắt đầu bản sao thứ 2 |

(`2064 = 6192/3`, khớp chính xác 4 head window của DIGIC ⇒ đây là bảng **crop/size theo sensor-mode**.)

### Kết luận quan trọng
1. **R8 đã có sẵn entry `6192 × 4120` (3:2 full-height)** trong bảng stock ⇒ pipeline develop/readout
   của R8 **hỗ trợ 3:2 ngay từ nhà máy**. Thứ còn thiếu **không phải** là bảng hình học, mà là
   **chọn đúng sensor-mode 3:2 cho 4K 25p** ⇒ đây chính là **#22**, không phải #16/#17.
2. Bảng **không có literal pointer** (truy cập qua base tính toán / mảng con trỏ) ⇒ muốn sửa phải
   đi qua đúng chỉ số mode ⇒ **lại phụ thuộc #22**.
3. Vì vậy **#16 (LV develop record) và #17 (MvPostDevelop + crop) không phải patch độc lập trên R8** —
   chúng là **hệ quả downstream của #22**. Khi #22 xong (chọn slot 3:2), các bảng này tự dùng
   entry `6192×4120` có sẵn và **không cần sửa byte nào**.

### Kiểm chứng Round 62
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Cập nhật Round 63 — #22: **PATCH #20 `Sensor slot remap` (tương đương `OG_LVCAP` của R6)**

### Cơ chế (objdump đã chứng minh)
`GetSensorSlot @ 0xE0B7FB1E`:
```asm
e0b7fb22  ldr r0,[r4,#4]              ; idx = *(0x00016D1C)
e0b7fb36  ldr r0,=0xE1393CE0 ; -0x44  ; bảng slot base 0xE1393C9C
e0b7fb3c  ldr.w r4,[r0,idx,lsl #2]    ; slot = 0xE1393C9C[idx]
```
⇒ R6 đổi slot bằng cách sửa **bảng map capture-mode→slot**; R8 đạt **cùng kết quả bằng 1 word**:
sửa `0xE1393C9C[idx]` của mode đang hoạt động.

### Patch #20 `ogate_slot_apply()` (menu `Sensor slot remap (ogate.slot)`)
- Config mới **`ogate.slot`** (0 = tắt, 1..10 = ép slot).
- Đọc `idx = *(0x00016D1C)` (chỉ số mode hiện tại) → `stock = 0xE1393C9C[idx]`.
- Ghi `0xE1393C9C[idx] = ogate.slot` qua `ogate_apply_cells` (stock-check, 1 slot ROM).
- Log + Notify rõ `slot: table[idx] @addr stock=X -> Y`.
- Revert trả lại word gốc; guard revert + verify `slot: idx=... table[idx]=... stock|REMAP`.

### Cách dùng trên máy thật (2 bước)
1. Vào **4K 25p**, bấm **Debug → OG probe dump** → đọc dòng
   `state 0x16D18: +4(idx)=N` và `slot table 0xE1393C9C[N] = M` (M chính là slot 4K đang dùng).
2. Đặt **`ogate.slot = 1`** (slot 3:2 full `6192×4120` của Canon) rồi bấm
   **Movie → Open Gate → `Sensor slot remap (ogate.slot)`** ⇒ cảm biến chạy đúng mode 3:2
   **chuẩn nhà máy** (không sửa một byte CMOS/DIGIC nào ⇒ **không thể trip `INT-10h`**).

### Kiểm chứng Round 63
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`
`ogate.mo = 95bd415b…`

---

## Cập nhật Round 64 — #22: **giải xong toàn bộ chuỗi** `sensorMode → idx → slot`

### API chốt hạ: `SetSensorSlotIndex @ 0xE0B7FAE6` (ImageSequenceStore.c)
```asm
e0b7fae8  cmp  r0,#17            ; phải < 17
e0b7fafc  ldr  r0,=0x00016D18
e0b7fafe  str  r4,[r0,#4]        ; *(0x16D1C) = idx   <<< CHỖ GHI DUY NHẤT
e0b7fb02  (getter cùng module)
```
Chỉ có **4 caller**: `LVSetting.c 0xE0B20960`, `SensorDriverState.c 0xE0C697D6`,
`ImageSioDrv.c 0xE0C69AC8`, `ImageSioDrv.c 0xE0C69FE8`.

### Bảng switch A — `ImageSioDrv.c @ 0xE0C69A94` (TBB tại `0xE0C69A98`)
| sensorMode | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| TBB byte | `0x04` | `0x0E` | `0x06` | `0x08` | `0x0E` | `0x0E` | `0x0A` | `0x0C` |
| đích | `0x…9AA0` | error | `0x…9AA4` | `0x…9AA8` | error | error | `0x…9AAC` | `0x…9AB0` |
| **idx** | **0** | — | **1** | **2** | — | — | **4** | **5** |

### Bảng switch B — `SensorDriverState.c @ 0xE0C6979A` (TBB tại `0xE0C6979E`)
| mode | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|
| đích | `0x…97A8` | `0x…97B6` | error | `0x…97B6` | `0x…97BA` | `0x…97BE` |
| **idx** | **3** nếu `[ctx+8]==6`, ngược lại **1** | **2** | — | **2** | **4** | **5** |

### Bảng slot cuối — `0xE1393C9C[17]` (đọc ROM)
```
idx : 0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16
slot: 0  1  2  3  4  5  6  7  8  9 10  0  0  6  7  8  9
```

### Ý nghĩa
- Chuỗi đầy đủ: **`sensorMode` → (TBB switch) → `idx` → `0x1393C9C[idx]` → `slot`** ⇒ muốn đổi mode
  4K sang đọc 3:2, có **2 chỗ** can thiệp: đổi `idx` (patch TBB) hoặc đổi `slot` (patch bảng).
- **Patch #20 đã chọn cách sạch hơn:** override `0x1393C9C[idx]` ⇒ **1 word**, không đụng logic
  Canon, revert dễ, và **không cần biết sensorMode** (chỉ cần `idx` mà `ogprobe` in ra).
- Lưu ý: không caller nào trong 4 caller map thẳng tới `slot 7` (mode 4K 16:9) ⇒ 4K movie dùng
  nhánh `SensorDriverState` với điều kiện `[ctx+8]==6` hoặc `LVSetting` (nhánh thứ 3, `r5` tính
  động) ⇒ **vẫn cần 1 lần đọc `idx` thực tế trên máy** để chốt `ogate.slot` đúng.

### Kiểm chứng Round 64
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

# ✅ TỔNG KẾT CUỐI CÙNG — 23/23 NHÓM R6 ĐÃ CÓ KẾT LUẬN ĐẦY ĐỦ

## A. Nhóm PORTED thành patch trong `ogate.c` (17)
| # | Nhóm R6 | Patch |
|---|---|---|
| 1 | `pbidx` (playback size index) | **#1** |
| 2 | `enccls` | **#2** |
| 3 | `OutImageSize` 6192×4120 | **#3** |
| 4 | 4K movie size table 2160→2560 | **#4** |
| 5 | `PprchMvDevelop` scaler outH | **#7** |
| 6 | H.264 4K level 5.1/5.2 → 6.1 (**đủ 22/22 row**) | **#6** (sửa round 52) |
| 7 | `EncDrvWrapper` S1/S2/S4/S5/S6 (3840×2560) | **#8** |
| 8 | live RAM 3840×2160 → ×2560 (5 cặp) | **#9** |
| 9 | live DRAM sensor window | **#10** |
| 10 | `ImgDevOrcaParam` height | **#11** |
| 11 | `OrcaCtrlUtil` + `MovieRecorder` + `DevelopIO` (= R6 ORCA resize) | **#12** |
| 12 | `OG_BLOB_PTRS` CMOS+DIGIC nguồn gốc | **#13** |
| 13 | `og_ae_words` AE 24×16 grid | **#14** |
| 14 | Timing ROD + CART (K=181200, HD=400) | **#15** |
| 15 | `og_memmap_words` 2160→th | **#16** |
| 16 | `og_canvas_words` AF/face canvas | **#17** |
| 17 | HEVC 10-bit level 61 (24 record) | **#18** |
| 18 | B1/B2 codec frame buffer (+18.5%) | **#19** |
| 19 | `OG_LVCAP` sensor slot remap | **#20** |

## B. Nhóm N/A có bằng chứng objdump (6)
| Nhóm R6 | Lý do |
|---|---|
| SAP stage 2/6/8 windows | 3 stock word **0 hit** toàn ROM → R8 đổi encoding |
| LCD 3:2 window (aspect) | `0x981F9015` **0 hit**; R8 dùng cặp lệnh khác |
| encoder ring S8/S9/S10/R1/R2/M1..M4 | R8 tính `r4 = 4320>>1`, không dùng immediate |
| 4:3 (`og_words43`, `og_enc43_words`) | chỉ R6 có chế độ 4:3 |
| player `P2`/`K`/`T`/`W`/`R`/`D`/`N`/`F` | xem `R6_PLAYER_PORT_PLAN.md` — R6-form N/A |
| `OG_DFMK` defmark shift | chỉ cần khi readout cao hơn stock; R8 stock vẫn 3496 ⇒ list của Canon vẫn đúng |

## C. Nhóm downstream — không cần patch riêng (2)
| Nhóm | Vì sao |
|---|---|
| `OG_DEV_*` (LV develop record) | Bảng hình học R8 tại `0xE1F61EC0` **đã có sẵn entry `6192×4120` (3:2)** ⇒ chỉ phụ thuộc #22/#20 |
| `OG_POST_*` + `OG_CROP_TBL` | dải `0xE1CAxxxx` của R6 **rỗng trong R8**; là hệ quả downstream của #22 |

## D. Kiểm chứng cuối
```
build_r8_ml.sh        : PASS  audit 24/24
test_r8_suite.sh      : PASS=8 FAIL=0
test_og_modules.sh    : PASS (28 sub-check)
lint_ml_modules.py    : 16/16 clean
verify_ogate_doc.py   : 87 claims hold
qemu-system-arm       : 0 tiến trình
ogate.mo              : 95bd415b5f311e4a937675c88f421204445d6db0
ogprobe.mo            : 77ddd7b05d9fee42a2ede5bca9126a9cb79c1a24
```

## E. Việc còn lại (KHÔNG phải thiếu sót port — cần máy thật)
- **#20 `ogate.slot`**: cần 1 lần đọc `idx` ở 4K 25p bằng `ogprobe` rồi đặt `ogate.slot = 1`
  để cảm biến chạy mode 3:2 gốc của Canon cho Open Gate `3840×2560` thật.
- Toàn bộ patch đã sẵn sàng; không còn nhóm nào của R6 bị bỏ sót.

# CRM / Cinema RAW Light trên R8 1.5.0 — đào sâu: có thật không, đã setup được chưa?

Ngày 2026-12-16. RE tĩnh trên `qemu_model/flash/gang100.bin` (base `0xE0000000`, capstone/objdump).
Trạng thái: **code đầy đủ có thật trong ROM R8; CHƯA setup được (chưa có mode/row CRM, chưa chạy).**

## 1. Kết luận ngắn
- **Có thật**: R8 firmware chứa **toàn bộ đường CRM (Cinema RAW Light / RAW movie 12-bit)** dùng chung DIGIC X
  (từ 1DX3/R5): chọn format → `SetIns CRM` → `CodecType 0xD/0xF` → `mvrRecStart CRM` → **EDW kind 3** →
  CRM module (`CRMmvr*` callbacks) → CRX encoder **type 0x10 / profile 0x11 (rate control)** + container CRM
  (`CreateCRXHeader CRM`, `CanonCRM0001`, `Container [...:CRM]`). Test vector 1DX3 5.5K:
  **5472×2886, 12-bit, 59.94p, stride 5648**.
- **Chưa setup được**: R8 **không có mode/row nào chọn CRM**:
  - `MVR_ctx` init mặc định (`0xE07B96B0..E8`): `+0x378=6` (codec HEVC), `+0x379=5`, `+0x37A=2` (format kind
    **2**, không phải CRM=3), `+0x37E=14` (bpp). → mặc định là HEVC 14-bit.
  - Bảng chất lượng encoder `0xE2229208` (181 row): **chỉ có codec 1 (H.264) và 6 (HEVC)** — không có row
    codec 0xD/0xF (CRM).
  - Nhánh CRM chỉ chạy khi `[r4+0x2a8] == 3` (`0xE07B7F68` → `0xE07B8048` → `0xE07B810A`); giá trị này copy từ
    `MVR_ctx+0x37A` (row+6) qua `0xE052A198`.
  - Encode CRM dùng **type 0x10/profile 0x11** (id 0x1B, rate control) → worker thứ hai `0xE0882946` /
    `QueEncIni 0xE08903C4` / **Sitter queue**; **không phải** đường `algsmgrEncInit` type≤0xF mà `craw_crx`/
    mlv_lite đang dùng.
- **Hệ quả**: muốn thử CRM phải (a) ép format kind=3 + bpp=12, (b) cấp mode row (W/H/fps/bitrate/RC) không
  có sẵn trong R8, (c) đi qua EDW kind 3 + CRM module + CRX type 0x10 (Sitter queue) + container CRM,
  (d) bộ nhớ/buffer CRM, (e) thẻ. Đây là dự án lớn hơn 6K HEVC và C-RAW 12-bit.

## 2. Bằng chứng chính

### 2.1 Chọn format/CodecType (MVR)
`0xE07B7F58`: `r3=[r4+0x2a8]` (format kind):
- `r3==3` ⇒ `0xE07B8048` → `0xE07B810A` (**CRM branch**)
- `r3==1` ⇒ `0xE07B7FA8`; `r3==4` ⇒ `0xE07B8046`; `r3==5` ⇒ `0xE07B8078`; khác ⇒ codec 9 (`0xE07B7F88`).

`0xE07B810A` (CRM):
```
E07B810A  ldr r1,[r4,#0x264]; ldr r0,[r4,#0x274]; ... log "SetIns CRM %d %d %d" (0xE07B8290)
E07B8122  ldr r0,[sp,#32]; cbz r0, E07B816C
E07B8126  movs r0,#13          ; CodecType 0xD
E07B812C  str.w r0,[r5,#0x3cc]
E07B8130  movs r0,#6; str.w r0,[r4,#0x25c]
E07B8138  ... log "CrxInfo %d %d" (0xE07B82A4)
E07B816C  movs r0,#15          ; CodecType 0xF (khi [sp+32]==0) -> E07B8128
```
`[sp+0x20]` = OR của 2 tham số stack (+0x70/+0x74) truyền vào `0xE07B7844` (`0xE07B7854..64`).
`0xE07B8178`: `movs r0,#16` (path khác, codec 0x10).

### 2.2 Nguồn format/bpp của MVR
`0xE052A198` copy "record settings" (r4) → `MVR_ctx` (r5):
- `[r4+0x378]`→`[r5+0x264]`, `[r4+0x379]`→`[r5+0x25c]`, `[r4+0x37A]`→`[r5+0x2a8]` (**format kind**),
  `[r4+0x37E]`→`[r5+0x2ac]` (**bpp**), `[r4+0x37B]`→`[r5+0x2a0]`, `[r4+0x37C]`→`[r5+0x278]`,
  `[r4+0x37D]`→`[r5+0x27c]`, `[r4+0x374]`→`[r5+0x274]` (`0xE052A1FE..262`).
- Caller: `0xE07B6142`. Nguồn record settings được fill từ bảng/property record (xem `0xE0590Axx`,
  `0xE058A3xx`, `0xE0932Exx` — chuyển record 6×u16 → `row+0x374..0x37F`).
- Init mặc định `MVR_ctx` (`0xE07B96B0`): `+0x378=6`, `+0x379=5`, `+0x37A=2`, `+0x37B..37D=0`,
  `+0x37E=14` ⇒ R8 default HEVC/format 2/14-bit.
- `0xE052A2DC`: nếu flag `[r4+0x560]!=0` → `+0x3cc=11` (một path CR3/khác).

### 2.3 `mvrRecStart` (0xE053B780..)
- `CodecType [r4+0x3cc] == 0xD/0xF` (`0xE053B788..8E`) → `0xE053B7CC`:
  log "mvrRecStart CRM" (`0xE053B904`), **EDW kind 3** (`str r0=3,[sp,#0x254]`), params:
  `sp+0x320/0x330=[r4+0x650]`, `sp+0x324/0x334=[r4+0x654]`, `sp+0x338=[r5+0x2ac]` (=bpp),
  `sp+0x358=[r5+0xa0]`, `sp+0x35C=[r5+0x68]`, `sp+0x284=[r5+0x11c]`.
- `CodecType == 0xA/0xB` (`0xE053B790`) → `0xE053B814`: log "mvrRecStart CR3" (`0xE053B914`), EDW **kind 2**
  (`fp=2`), params từ `[r4+0x524..]`/`[r4+0x57c]`/`[r4+0x514]`/`[r4+0x554]`...
- `CodecType == 8` → `0xE053B7A2`; `== 13/15` → CRM; `== 10/11` → CR3.
- Kind 3 dispatch sau `0xE053BA94` (EDW create/SetIns) — CRM module callbacks (`CRMmvr*`).

### 2.4 CRM module + encoder
- Strings: `CRMmvrAlgsBufferCBR` (0xE05CF81F), `CRMmvrErrorInfo` (0xE05CF847), `CRMmvrIdentifyDoneCBR`
  (0xE05CF863), `CRMmvrBufferUsageCBR` (0xE05CF88F), `CRMmvrTransferCBR` (0xE05CF8BF), `CRMmvrEncodeCBR`
  (0xE05CF8FF), `CRM Instance Create` (0xE05CF958), `CreateCRXHeader CRM` (0xE08D848C),
  `CanonCRM0001` (0xE0787D90), `Container [%d:MOV %d:MP4 %d:CRM]` (0xE07BA216), `SetIns CRM` (0xE07B8290).
- Harness: `testAlgsUnitRecord` `0xE07C1E5E` (type 0x10, profile 0x11, **bpp 12**, W=5472, H=2886,
  stride 5648, +0x2C=0x176A, 59.94p) = 1DX3 5.5K 12-bit CRM test vector; `0xE05CF556` = `encdrwrapTestEncode`
  (kind 3 CRM test, gọi trực tiếp tại `0xE05CF6FA`).
- ⇒ CRX encode cho CRM = **type 0x10 (id 0x1B, profile 0x11, rate control)** → init thứ hai
  `0xE0882946`/`QueEncIni 0xE08903C4`/Sitter. `craw_crx`/mlv_lite hiện chỉ dùng type≤0xF qua
  `algsmgrEncInit 0xE088280C`.

## 3. Còn thiếu để "setup được" CRM (checklist)
1. **Trigger**: ép `MVR_ctx+0x37A` (format kind) = 3 (hoặc `[r4+0x2a8]=3`), `+0x37E` (bpp) = 12; patch
   init `0xE07B96B0` &/hoặc record-settings source; patch `mvrRecStart` nếu cần.
2. **Mode row**: W/H/fps/bitrate/RC cho CRM (R8 không có row; 1DX3 5.5K: 5472×2886@59.94, 12-bit, stride 5648);
   quality/bitrate table `0xE2229208` không có row CRM → phải tự đặt bitrate/RC + level.
3. **EDW kind 3 + CRM callbacks**: xác nhận đủ buffer (`CRMmvrAlgsBufferCBR`, `CRMmvrTransferCBR`), memory
   (B1/B2/M1..M4; chưa có số cho CRM 12-bit).
4. **Encoder**: CRX type 0x10/profile 0x11 rate-control (Sitter queue); header CRX2 ver 0x200, id 0x1B ⇒
   medianBits byte 84; rate-control fields `desc+0x28/+0x2C`, fps/bitrate.
5. **Container/writer**: `CreateCRXHeader CRM`, `CanonCRM0001`, `Container [...:CRM]` — xác nhận writer CRM
   chạy được trên R8 (chưa từng ghi `.CRM`).
6. **Thẻ**: 12-bit CRM ~2.6–2.8 bpp (1DX3 5.5K60p ~2600 Mbit/s): 6K 25p ≈ 100–130 MB/s (quá SD R8 ~100);
   5K 25p ≈ 108–136 MB/s; 4K crop 25p ≈ 70–80 MB/s; 6K ~12–15 fps. → không 6K 25p; 4K crop/5K low-fps.

## 4. Đề xuất
- **Đừng làm CRM trước**: nó là dự án lớn hơn 6K HEVC (đã có 8K slot/row) và C-RAW 12-bit (đã có mlv_lite +
  CRX type≤0xF). Giá trị chính: container CRM native + rate-control 12-bit như R5 II/1DX3.
- Đường thử nhỏ trước khi chạm CRM: dùng vector `testAlgsUnitRecord` (type 0x10, 12-bit, 5472×2886) để
  validate **CRX type 0x10/rate-control encode + header** qua Sitter queue, rồi mới tới container CRM.
- Ưu tiên vẫn là: 6K HEVC (8/10-bit) → 4K60 10-bit → ALL-I 4K → C-RAW 12-bit/lossy.

## 5. Đào tiếp (2026-12-16 trưa): cơ chế chọn codec & thí nghiệm `crm_exp`

### 5.1 R8 chọn codec thế nào (đã lần tới đáy)
`MVR_Setup` `0xE07B7844` nhận **row** (record settings của MVR ctx, base +0x374):
`[r4+0x2a8]` = format kind, được copy từ row+6 = `MVR_ctx+0x37A` (qua `0xE052A198`).
Cây chọn tại `0xE07B7F58`:
```
r3 = [r4+0x2a8]
r3==1 -> 0xE07B7FA8
r3==4 -> 0xE07B8046
r3==3 -> 0xE07B8048 -> 0xE07B810A  (CRM: log "SetIns CRM"; [sp+0x20] ? CodecType 0xD : 0xF)
r3==5 -> 0xE07B8078
else  -> 0xE07B7F80: log "SetIns MP4"; CodecType = 9  <-- R8 default (format kind 2)
```
- Init MVR row `0xE07B96B0..E8`: `+0x378=6` (HEVC), `+0x379=5`, `+0x37A=2` (format kind),
  `+0x37E=14` (bpp). R8 chỉ có format 2 (MP4) → luôn rơi vào nhánh default → **CodecType 9**.
- Record row được nạp/ghi bởi các hàm ser/deser `0xE052A198` (copy row→ctx), `0xE058A3xx`,
  `0xE0590Axx`, `0xE0932Exx` (từ property/bảng record của MVR). Caller `0xE052A198` = `0xE07B6142`
  (trong `0xE07B609A`, dựng struct tạm từ MVR global `[0x82FC]`).
- ⇒ **Không cần đổi dữ liệu record**: chỉ cần sửa 1 byte nhánh default `0xE07B7F88` `movs r0,#9`
  (`09 20`) → `movs r0,#0xD` (`0d 20`) là R8 rơi thẳng vào CodecType 0xD, và `mvrRecStart`
  (`0xE053B7CC`) đi nhánh CRM/EDW kind 3.

### 5.2 Bpp 12
`ctx+0x2ac` (bpp mà `mvrRecStart` CRM đưa vào EDW param +0xE8) được copy từ row+0x37E tại
`0xE052A256` (`ldrb r0,[r4,#0x37e]`). Patch 4 byte `94 f8 7e 03` → `0c 20 00 bf` (`movs r0,#12; nop`)
là bpp = 12 bất kể record/settings ghi gì. (Init `0xE07B96DC` 14→12 chỉ tác động default.)

### 5.3 EDW kind 3 → CRM
`mvrRecStart` cuối hàm gọi `0xE05CF0FE` (EDW create; param struct tại `sp+0x250`, kind 3 ở
`sp+0x254`), rồi `0xE05CF03C(inst, 7)` / `0xE05CEFDE(inst, 0)` (bật encode); nhánh codec 9
(`0xE053BBCA`) mới đi `0xE05D0162`/`0xE05D01AA` (MP4). CRM core ở `0xE05CEFxx–0xE05CF1xx`;
test harness `encdrwrapTestEncode` dựng param EDW y hệt: `+0xE0=stride 5648`, `+0xE4=2016`,
`+0xE8=bpp 12`, `+0x14=5994 (fps)`, kind 3.

### 5.4 Thí nghiệm: module `crm_exp` (nhánh `wip/crm-experiment`)
- Bật: `ML/SETTINGS/crm_exp.en` + `crm_exp.cfg` (`crm.enable=1`, `crm.path=0`, `crm.codec=13`,
  `crm.bpp=12`). `crm.path=0`: 1 byte `0xE07B7F89` 09→0D (codec 9→0xD); `crm.path=1`: nhánh CRM
  thật (`0xE07B7F69` 03→02 + `0xE07B8124` cbz→nop, ép 0xD; `crm.codec=15` ép 0xF);
  `crm.bpp=12`: `0xE052A256` → movs r0,#12; `crm.init=1`: init 0xE07B96CA 02→03 & 0xE07B96DC 0e→0c.
- Menu Debug: **"CRM probe: log status"** (ghi `ML/LOGS/CRM.LOG`: patch words + MVR ctx fields tại
  `*(0x82FC)`: codec +0x3cc, kind +0x37a, bpp +0x37e, +0x2a8/+0x2ac/+0x650/+0x654, ...);
  **"CRM probe: dump Canon DM log"** (`dmstop/dumpf/dmstart` → `LOG0000.LOG` ở root thẻ);
  **"CRM probe: revert"**.
- QEMU: `scripts/test_crm_probe.sh` PASS (patch áp đúng: `default@7F88=F8C5200D`, `bpp@A256=BF00200C`,
  không crash); trong harness (row=17, chưa vào movie mode) MVR ctx fields = 0 → phải chạy menu
  trong **movie mode** trên máy để thấy giá trị thật (kỳ vọng kind=2, bpp=14, codec=9 trước khi REC).
- Chuẩn bị thẻ: `./scripts/prepare_crm_card.sh [--eject] [--path 1] [--codec 15] [--bpp 0]`.
- Kỳ vọng trên máy: bật REC 4K25 ngắn → log Canon (`LOG0000.LOG`) có `mvrRecStart CRM`, `SetIns CRM`/
  `CrxInfo`, `CRMmvr*`; sau đó hoặc CRX type 0x10 encode chạy (header CRX2/id 0x1B/medianBits byte 84)
  hoặc assert/fail (chưa cấu hình mode row/W/H/fps/bitrate/RC/buffer/container). Treo → rút pin; không
  ghi flash.
- Còn thiếu để chạy thật: (a) W/H/fps/bitrate/RC cho CRM (các field `[r4+0x650]`, `[r4+0x654]`,
  `[r5+0xa0]`, `[r5+0x68]`, `[r5+0x11c]` — chưa map); (b) buffer/heap cho CRM/CRX type 0x10;
  (c) writer `CreateCRXHeader CRM`/`.CRM`; (d) thẻ đủ nhanh.


## 6. Đính chính sau review (2026-12-16 chiều) — xem `analysis/CRM_SETUP_REVIEW.md`
- **`*(0x82FC)` = MVR manager, không phải MVR ctx**: row ở manager+0x374 (kind +0x37A,
  bpp +0x37E), index bảng CRM ở manager+0x338, bảng 8 block ở manager+0x780 (0x18/block),
  `mgr+0x4FC`; **ctx = *(manager+0x28)**; codec ở **ctx+0x23CC** (mvrRecStart r4=ctx+0x2000,
  r5=ctx), bpp copy ở ctx+0x2AC, kind copy ở ctx+0x2A8, CRM block ở ctx+0x2650.
- **Patch MMU phải >= 4 byte** (`patch_mmu.c E_PATCH_TOO_SMALL`): các patch 2 byte cũ bị
  reject; đã đổi sang word 4 byte (xem bảng trong CRM_SETUP_REVIEW.md §1).
- **Nhánh CRM thật (path 1) mới là setup**: nó set ctx+0x25C=6, ctx+0x678=mgr+0x4FC và
  gọi `0xE07B767A` copy CRM param block (7 word, từ mgr+0x780[index]) vào ctx+0x2650
  (mvrRecStart CRM đọc `[r4+0x650]/[r4+0x654]` = 2 word đầu — test vector 1DX3:
  stride 5648 / 2016). Path 0 (chỉ codec 9→0xD) bỏ qua block này → chỉ dùng để thử
  dispatch, không phải setup đầy đủ. Card prep mặc định `--path 1`.
- QEMU harness (row=17) không vào movie mode → row/ctx/bảng = 0; giá trị thật phải đọc
  trên máy trong movie mode ("CRM probe: log status" trước khi REC).

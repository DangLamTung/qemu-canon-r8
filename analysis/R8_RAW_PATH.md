# R8 1.5.0 — ĐƯỜNG ĐI CỦA DỮ LIỆU RAW (decode từ firmware)

> Mục tiêu: biết **RAW sinh ra ở đâu, chạy qua đâu, bị Canon xử lý gì, rồi thành file bằng gì**.
> Mọi địa chỉ dưới đây đọc trực tiếp từ `qemu_model/flash/gang100.bin` (R8 1.5.0, 64 MB).

---

## 1. Sơ đồ tổng quát

```
 ┌─────────────┐
 │  CMOS sensor│  (24.2 MP, 6000×4000; readout theo "row/slot/pch")
 └──────┬──────┘
        │  IMAGER_ModeChangeTo<Stl|Mov>...   ← chọn chế độ đọc cảm biến
        │  IMAGER_SetCmosSkipPoint (0xE02FC5DC) — bỏ dòng/cột
        ▼
 ┌──────────────────────────────┐
 │  MEM1  (raw Bayer buffer)    │  địa chỉ 64-bit do phần mềm đặt:
 │  14 bpp (LV) / raw still     │  IMAGER_SaveRawWithMem1Addr() → ctx+0x30
 └──────┬───────────────────────┘
        │  DMA "Mem1WritePath"  → xong thì gọi
        │  imagerMem1PathWrDmacCompleteCBR  @0xE034DF8E
        ▼
 ┌─────────────────────────────────────────────────────────┐
 │  ISP (image signal processor)                            │
 │   Isp StartPath MEM1=…     @0xE0BF8F24                   │
 │   Isp RawProCBR  MEM1=…    @0xE0BF8064   (raw process)   │
 │   Isp DprawACBR  MEM1=…    @0xE0BF81A0   (Dual-Pixel A)  │
 │   Isp OhyearCBR            @0xE0BF8044   (demosaic …)    │
 │   YuvConv start/end        @0xE07BD050   (RAW → YUV)     │
 └──────┬───────────────────────────────────┬───────────────┘
        │ YUV 422 8/10-bit                  │ still: RAW vào "develop"
        ▼                                    ▼
 ┌──────────────────────┐        ┌─────────────────────────────┐
 │ OrcaDS (encoder ctrl)│        │ dev_mem1develop @0xE0131884  │
 │  Init: InputMode     │        │   → CRX codec (CR3 writer)  │
 │   InputBitDepth(8/10)│        │   → cRAW nếu chọn CRAW      │
 │   InputColorFormat   │        │  → SSS/SDS → FIO → thẻ SD   │
 │   DmacPort, VdKickSel│        └─────────────────────────────┘
 │  → H.264 / H.265     │
 └──────────┬───────────┘
            ▼  SSS/SDS state machine → FIO → thẻ SD
```

---

## 2. Các GLOBAL quan trọng (đã xác minh)

| Địa chỉ | Nội dung | Bằng chứng |
|---|---|---|
| `0x00008818` | **IMAGER context** (base) | literal `@0xE035E988` được `IMAGER_SaveRawWithMem1Addr` nạp |
| `0x00008818 + 0x30` | **địa chỉ 64-bit của MEM1** (2 word) — nơi RAW sẽ được DMA tới | `strd r4,r5,[r2,#48]` @`0xE035E72C` |
| `0x00008818 + 0x38` | địa chỉ 64-bit thứ 2 (MultipleSaveRaw) | `strd r4,r5,[r2,#56]` @`0xE035E7B0` |
| `0x00008818 + 0x08` | cờ "SaveRaw đang bật" | `str r0,[r1,#8]` @`0xE035E740` |
| `0x000088BC` | con trỏ `Prima::MemoryNavigator` | dump phần cứng 2026-12-09 |
| `0x00107550` | IMAGER object (mode-equipped) — `+0x2C` = ISO code | `IMAGER_SetIsoValue` @`0xE02FC234` |
| `0x00117C00` | **LVAE** (LiveView AE control) | 3 hàm `lvae_set*` nạp cùng literal |
| `0x000239F8` | **OrcaDS context** (encoder) | literal `@0xE018206C` |

---

## 3. API đường RAW (địa chỉ gọi được từ ML)

| Hàm | Địa chỉ | Việc |
|---|---|---|
| `IMAGER_Initialize` | `0xE02F8DE4`* | khởi tạo IMAGER |
| `IMAGER_Activate` | `0xE02F8E08`* | bật |
| `IMAGER_Open` | `0xE02F8E18`* | mở |
| **`IMAGER_SaveRaw`** | wrapper `0xE02F8CF6` → log tại `0xE02F8D12` | bật lưu RAW vào MEM1 mặc định |
| **`IMAGER_SaveRawWithMem1Addr(addr64, arg1)`** | **wrapper `0xE02F8D3E`** → core **`0xE035E710`** | **đặt địa chỉ MEM1 = buffer của ML** ← đây là móc chính cho MLV |
| `(tắt SaveRaw)` | `0xE035E732` | xoá `ctx+0x30 = 0,0` |
| **`imagerMem1PathWrDmacCompleteCBR`** | **`0xE034DF8E`** | callback khi DMA ghi xong MEM1 → state machine 6 bước (`tbb` @`0xE034DFBA`) |
| `IMAGER_MultipleSaveRaw` | `0xE035E790` | biến thể 2 buffer (`ctx+0x38`) |
| `IMAGER_SetCmosSkipPoint` | `0xE02FC5DC` | bỏ dòng/cột (dùng cho crop/OG) |
| `IMAGER_GetCmosGainAddr` | `0xE02FC700` | bảng gain CMOS (Dual ISO) |
| `IMAGER_SetIsoValue` | `0xE02FC234` | ghi ISO vào IMAGER object |
| `IMAGER_ModeChangeToMov*` / `Stl*` | 41 hàm, tên tại `0xE02F98D4…0xE02FA920` | chọn mode đọc cảm biến (MovFULL_BASE_FPS, MovEFS_REC_STANDBY, MovHQ_4KFIT_BASE_FPS, …) |

\* Các `0xE02F8xxx` là vị trí **log tên hàm** (mỗi API Canon tự log tên mình); hàm thật nằm ngay trước chuỗi log của nó.

---

## 4. Canon xử lý RAW như thế nào (3 đường khác nhau)

### 4.1 Đường **ảnh tĩnh** (RAW → CR3, có cRAW)
```
MEM1 (raw Bayer) → dev_mem1develop @0xE0131884
                 → "develop" (demosaic + JPEG/HEIF/CR3)
                 → CRX codec (crxWrite*, crxRead*; ~131 hàm tên tại 0xE0596xxx…0xE05E5xxx)
                 → CR3 (TIFF/ISO-BMFF: BoxTop, THMBox, TimedMeta)
                 → FIO → thẻ
```
- `dev_mem1develop` là **hàm develop chính của MEM1**; có `dev_yuvdevelop` (`0xE013193C`) cho đường YUV.
- **cRAW** là một `PictType` của CRX (`[MEM1DEV] PictType (%#016llx)`, `UnitDevPictType`) — tức Canon nén ngay trong bộ develop, **không phải bước riêng**.
- Hệ quả: muốn "thêm cRAW cho video" thì phải gọi được **CRX encoder theo từng frame** — CRX là codec container ảnh tĩnh, không có API video.

### 4.2 Đường **movie** (RAW → YUV → H.264/265)
```
MEM1 → ISP: RawProCBR / DprawACBR / OhyearCBR → YuvConv (0xE07BD050)
     → YUV422 8-bit hoặc 10-bit ("SrcFormat: YUV422 10Bit Pack/Unpack 2S/OB")
     → OrcaDS init: InputMode, InputBitDepth(8/10), InputColorFormat, DmacPort, VdKickSel
     → H.264 (8-bit) / H.265 HEVC (10-bit: C-Log3 hoặc HDR PQ)
```
- **Movie không bao giờ ghi RAW ra file** — RAW chỉ tồn tại trong MEM1 rồi bị ISP chuyển thành YUV.
- `InputBitDepth` chính là công tắc 8 ↔ 10-bit của encoder; `SrcBitDepth`/`MovieElementMain.BitDepth` là bản sao trong struct mô tả.

### 4.3 Đường **LiveView / MLV** (đường ML đang dùng)
```
CMOS → MEM1 (14 bpp) → ISP → YUV → VRAM/XCM (preview)
                    ↘ (ML đọc trực tiếp MEM1 / LV raw buffer)
```
- ML hiện tại (`CONFIG_RAW_LIVEVIEW`) đọc **buffer RAW của LV** (`raw_info.buffer`), không đặt MEM1 addr.
- Vì vậy MLV hiện chỉ quay được độ phân giải/khung mà LV đang dùng (FHD readout / 4K / Standby Low-res).

---

## 5. Ý nghĩa cho từng việc đang port

| Việc | Cần chạm vào đâu | Ghi chú |
|---|---|---|
| **MLV RAW** (chất lượng/độ phân giải đầy đủ) | `IMAGER_SaveRawWithMem1Addr` (`0xE02F8D3E`) + `ctx+0x30` | đặt MEM1 = buffer ML ⇒ nhận đúng RAW sensor, không phụ thuộc buffer LV |
| **Open Gate (3:2 / full width)** | `IMAGER_ModeChangeToMov*` + `IMAGER_SetCmosSkipPoint` + kích thước MEM1 | hiện ML làm bằng MMU remap; đường "chuẩn" là chọn mode đọc + skip point |
| **10-bit (HDR PQ / C-Log3)** | `OrcaDS InputBitDepth` = 10 + `SrcBitDepth` | pipeline 10-bit **đã có** (YuvConv 10-bit); chỉ encoder cần bật |
| **Dual ISO** | `IMAGER_GetCmosGainAddr` (`0xE02FC700`) + ISP `DprawACBR` (Dual-Pixel RAW A) | gain theo ISO; DprawA là nơi 2 gain gặp nhau |
| **cRAW cho video** | CRX (`dev_mem1develop` + `crxWrite*`) | chỉ dùng được cho still; video cần tự nén trong ML |
| **Giới hạn thẻ** | đường file: `SSS/SDS → FIO → SdSD*` | không liên quan pipeline RAW |

---

## 6. Cách kiểm chứng từng mắt (chưa làm / đã làm)

| Mắt | Cách kiểm | Trạng thái |
|---|---|---|
| `ctx+0x30` = MEM1 addr | gọi `IMAGER_SaveRawWithMem1Addr(test_addr)` rồi đọc lại `0x8818+0x30`, khôi phục | ⏳ thêm vào ogprobe |
| ISP có chạy `RawProCBR` | đọc/ hook địa chỉ `0xE0BF8064` | ⏳ |
| `InputBitDepth` thật khi bật HDR PQ | dump `OrcaDS ctx 0x239F8` (đã thêm vào `OG 10-bit RAM probe`) | ⏳ chờ log |
| 8 vs 10-bit khác nhau ở đâu | so 3 lần: 8-bit / HDR PQ / C-Log3 | ⏳ chờ log |
| MEM1 thật nằm ở đâu khi record | hook `0xE034DF8E` hoặc dump `ctx+0x30` lúc đang record | ⏳ |

---

## 7. Tóm tắt 1 câu
**RAW chỉ sống trong MEM1.** Canon đặt địa chỉ MEM1 bằng `IMAGER_SaveRawWithMem1Addr` (ghi `0x8818+0x30`), DMA ghi RAW vào đó rồi gọi `imagerMem1PathWrDmacCompleteCBR`; sau đó **ảnh tĩnh** đi qua `dev_mem1develop` + CRX (CR3/cRAW), còn **movie** đi qua ISP `RawProCBR/YuvConv` để thành **YUV 8/10-bit** rồi vào OrcaDS (H.264/H.265). ML hiện đọc buffer LV nên chỉ thấy RAW ở mức preview — muốn RAW "thật" thì phải đặt MEM1 address.

---

## 8. Vòng 19 — decode sâu thêm: MEM1 đi vào ISP thế nào, cấu hình encoder gồm gì

### 8.1 MEM1 được ISP đọc từ đâu (đã decode)
`Isp StartPath MEM1=%llx` — log tại `0xE0BF8C32`, ngay trước đó:
```asm
e0bf8c30: ldr  r0, [r4, #0]        ; r4 = ISP ctx → r0 = *ISP_obj
e0bf8c32: adr  r2, "Isp StartPath MEM1=%llx"
e0bf8c34: ldrd r1, r0, [r0, #8]    ; ★ MEM1 addr (64-bit) nằm tại *(ISP_obj + 0x08)
e0bf8c38: strd r1, r0, [sp]
```
⇒ **Chuỗi hoàn chỉnh**: `IMAGER_SaveRawWithMem1Addr` ghi `0x8818+0x30` → Canon copy sang
`*(ISP_obj + 0x08)` → ISP dùng địa chỉ đó để đọc RAW và chạy RawPro/Ohyear/YuvConv.

Thêm một API lấy MEM1: `0xE08488AC(1)` được `Isp RawProCBR` (`0xE0BF7CA2`) gọi để lấy giá trị
`MEM1=%08x` — tức **có hàm getter**, ML có thể gọi để biết MEM1 hiện tại.

### 8.2 Cấu trúc cấu hình OrcaDS (encoder) — đã xác định offset
Hàm dump `------OrcaDSInit-----` @`0xE017DB1C` đọc lần lượt:
| Offset | Field | Format string |
|---|---|---|
| `+0x00` | **InputMode** | `InputMode[%d]` @`0xE017DF04` |
| `+0x04` | **InputBitDepth** | `InputBitDepth[%d]` @`0xE017DF14` |
| `+0x08` | **InputColorFormat** | `InputColorFormat[%d]` @`0xE017DF28` |
| `+0x0C` | **DmacPort** | `DmacPort[%d]` @`0xE017DF40` |
| `+0x1C` | ResizeMode | `ResizeMode[%d]` @`0xE017DF50` |
| `+0x34` | ZoomType | `ZoomType[%lx]` @`0xE017DEF4` |
| `+0x38` | PprchMode | `PprchMode[%d]` @`0xE017DEE4` |

### 8.3 Nơi Canon dựng cấu hình encoder (vùng cần đọc khi muốn bật 10-bit)
Vùng `0xE014AF60 … 0xE014D7A0` là hàm setup movie; các điểm đáng chú ý:
```asm
e014afee: str  r0, [r4, #40]        ; cfg+0x28
e014aff2: str  r0, [r4, #0]         ; cfg+0x00 InputMode
e014aff8: str  r0, [r4, #4]         ; cfg+0x04 (bit depth - giá trị 0 ở nhánh này)
e014affc: movs r0, #140 ; str r0,[r4,#8]   ; cfg+0x08 InputColorFormat = 0x8C
e014affe: movs r0, #8   ; str r0,[r4,#12]  ; cfg+0x0C DmacPort = 8
...
e014d77c: movs r0, #10              ; ★ tham số 10
e014d77e: str  r6, [r4, #0]         ; cfg+0x00 InputMode
e014d780: bl   0xE074DE46           ; hàm tra tham số
e014d784: str  r0, [r4, #4]         ; ★ cfg+0x04 (InputBitDepth)
e014d786: bl   0xE0172D86
e014d78a: str  r0, [r4, #8]         ; cfg+0x08 InputColorFormat
```
⇒ **`InputBitDepth` không phải hằng số** mà là kết quả của `0xE074DE46(...)`; nhánh 8-bit và 10-bit
khác nhau ở **tham số truyền vào** và ở **giá trị InputColorFormat**. Đây chính là chỗ cần chốt.

### 8.4 Đường ảnh tĩnh là **command-driven**
`dev_mem1develop`, `dev_yuvdevelop`, `dev_picttype`, `dev_aspecttype`… **không phải hàm** mà là
**tên lệnh** đăng ký vào bảng lệnh của dev (`0xE083C9B2` @`0xE01316C0…`; xem `dev_cmd_operation
cmd1(%d) cmd2(%d) cnt(%d)` @`0xE0130C48`). Nghĩa là Canon điều khiển develop bằng **chuỗi lệnh**,
và CRX (CR3/cRAW) là một bước trong đó — nên không có "API video cRAW".

### 8.5 Việc còn phải chốt (cần 1 trong 2)
| Vấn đề | Cách chốt |
|---|---|
| `InputBitDepth` thực tế = 8 hay 10 khi bật HDR PQ / C-Log3 | **Đọc `OrcaDS ctx 0x239F8`** lúc chạy (probe `OG 10-bit RAM probe` đã dump) — so 3 trạng thái 8-bit / HDR PQ / C-Log3 |
| Bảng tham số của `0xE074DE46` (id → giá trị) | RE thêm: tìm bảng switch trong hàm đó |
| MEM1 thật khi đang record | probe `RAW path probe` (dump `0x8818+0x30`) |

---

## 9. Vòng 20–21 — decode phần **Canon xử lý RAW**: bảng descriptor Mem1 (bpp / W / H / X / Y)

### 9.1 Bảng descriptor — nơi Canon giữ hình học RAW
```asm
; getter 0xE0BB1756(ctx):
e0bb1756: cbz  r0, use0            ; ctx == 0           -> index = 0
e0bb1758: lsls r1, r0, #31         ; ctx lẻ (bit0=1)    -> index = 0
e0bb175c: ldr  r0, [r0, #0x844]    ; *(ctx+0x844)
e0bb1760: cmp  r0, #13             ; == 13              -> index = 1
e0bb1766: ldr  r1, [pc]  @0xE0BB1908 = 0x00007488
e0bb1768: ldr  r1, [r1, #4]        ; ★ table = *( *(0x7488) + 4 )
e0bb176a: add  r0, r1, r0, lsl #5  ; ★ record = table + index*32   (stride 32 byte)
e0bb176e: adds r0, #8              ; ★ descriptor = record + 8
```
⇒ **Có 2 record 32 byte**: `index 0` (buffer chính) và `index 1` (buffer phụ, khi `*(ctx+0x844)==13`).

### 9.2 Canon tính kích thước frame RAW như thế nào (đã decode chính xác)
```asm
; trong 0xE015FDD2, ngay trước khi log "Mem1Addr(0x%llx) BW/W(%d/%d) H(%d)"
e015fdf2: mov  r8, r0 ; mov r7, r1     ; r8:r7 = địa chỉ 64-bit (từ 0xE0C14378)
e015fe08: bl   0xE0BB1756              ; r4 = descriptor (record+8)
e015fe0e: ldr  r0, [r4, #8]            ; ★ trường bit-width (BW)
e015fe12: ldrd r2, r1, [r4, #20]       ; ★ +0x14 = W , +0x18 = H
e015fe1e: adr  r0, "Mem1Addr(0x%llx) BW/W(%d/%d) H(%d)"
e015fe30: bl   0xE0BB11CE              ; ★ trả về W (pitch/width)
e015fe36: ldr  r0, [r4, #8]            ; BW
e015fe38: muls r1, r0                  ; W * BW
e015fe3c: lsrs r1, r1, #3              ; / 8      → byte/row
e015fe3a: ldr  r0, [r4, #24]           ; ★ +0x18 = H
e015fe3e: mul.w sl, r1, r0             ; ★ size = (W*BW/8) * H
```
**Công thức chuẩn của Canon:**
```
frame_bytes = (width × bits_per_pixel / 8) × height
```
- `BW` = **bits per pixel** (14 cho RAW LV, có thể 12/10 cho đường khác)
- với 2064×688 @14bpp: `2064×14/8 × 688` = **2,483,712 byte** ≈ 2.49 MB — khớp con số mình tính cho MLV.
- Ngoài ra log `Mem1 BaseW:%d W:%d H:%d X:%d Y:%d` @`0xE015BBBA` cho thấy descriptor còn có
  **BaseW** (width của cảm biến) + **X/Y offset** → đây chính là chỗ mô tả crop/Open Gate.

### 9.3 Ý nghĩa cho MLV
| Trước đây (ML) | Bây giờ (đã decode) |
|---|---|
| đoán `frame_size`, `pitch`, `width/height` từ LV | đọc **descriptor** `*(*(0x7488)+4) + idx*32 + 8`: có BW, W, H, X, Y, BaseW |
| đọc buffer LV | có thể đặt **MEM1 = buffer ML** qua `IMAGER_SaveRawWithMem1Addr` |
| không biết Canon crop thế nào | `X/Y/BaseW` trong descriptor chính là mô tả crop (dùng cho Open Gate) |

### 9.4 Probe đã cập nhật
`Debug → RAW path probe` giờ in thêm:
```
Mem1 desc global 0x00007488 -> 0x........
  descriptor table = *(global+4) = 0x........
  rec[0] @0x........: +0x00 … (32 byte)
  rec[1] @0x........: +0x00 … (32 byte)
MEM1 via 0xE08488AC(1) = 0x........
enc cfg: InputMode=.. InputBitDepth=.. InputColorFormat=.. DmacPort=..
```
⇒ Một lần chạy trên máy sẽ cho biết **BW/W/H/X/Y thật** Canon đang dùng ở photo / movie / Standby Low-res,
và `InputBitDepth` thật khi bật 8-bit vs 10-bit.

---

## 10. Vòng 22 — gọi đúng TÊN từng mắt (Canon module names, decode từ chuỗi tự-log)

### 10.1 Chuỗi xử lý sau RAW, theo đúng tên module của Canon
| Bước | Module Canon | Bằng chứng (chuỗi trong ROM) |
|---|---|---|
| khởi tạo đường movie | `InitializeMvPath SetGear:%d %d %d` | `0xE0C1B0E2` |
| develop ảnh (RAW→ảnh) | **`Prima::ImgDevelop.c`** / `ImgDevelopStage.c` / `hpGPrima::ImgDevelopState.c` | `0xE010CC10`, `0xE0127BFC`, `0xE0147BE5` |
| hậu develop | **`Prima::PostDevelopStage.c`** (`POSTDEV`, `POSTDEV_EIS`) | `0xE01281F8`, `0xE0128220` |
| sub post-dev | **`Prima::SubPostDevStage.c`** (`SUBPOSTDEV`) | `0xE0128650` |
| đường YUV ra | `[POSTDEV] CumuloInYuvAddr / CumuloOutYuvAddr / PclvYuvAddr / MoviePhotoOutAddr` | `0xE0149F28…0xE014A39C` |
| **encoder / ORCADS** | **`ORCADS`** (`0xE014A3F4`), `------OrcaDSInit-----`, `Prima::ImgDevOrcaParam.c`, `Prima::StlOrcaMain.c` (`StlOrca`, “>>Lock Orca”) | `0xE014A3F4`, `0xE017DECC`, `0xE017DFD8`, `0xE0C75240` |
| callback RAW | `DAFRawComp`, `RawProCBR`, `KizuWriteCBR`, `SapReadCBR` | `0xE0C73CEE…0xE0C73D48` |
| đường ảnh tĩnh | `dev_mem1develop` (lệnh), CRX lib | `0xE0131884`, `0xE0596xxx` |

### 10.2 Thứ tự các block trong `Isp StartPath` (decode từ 0xE0BF8BE6…0xE0BF8C30)
Hàm StartPath kiểm tra từng cờ trong `ISP_obj` rồi gọi block tương ứng **theo thứ tự**:
```asm
cmp [obj+0x18C],#1 ; bl 0xE0C74C4E   → Prima::ObIntegPath.c      ("Stl ObInt")
cmp [obj+0x190],#1 ; bl 0xE0C748D4   → (block không tự log tên)
cmp [obj+0x1E8]    ; bl 0xE0C23240   → Prima::LtkidsParam.c      (LtKids)
cmp [obj+0x194],#1 ; bl 0xE0C7519E   → Prima::StlOrcaMain.c      ("StlOrca")
cmp [obj+0x198],#1 ; bl 0xE0C73CB6   → DAFRawComp / RawProCBR / KizuWriteCBR / SapReadCBR
ldrd r1,r0,[obj+8]                   → ★ MEM1 addr (64-bit) đưa vào log "Isp StartPath MEM1=%llx"
```
⇒ **RAW được xử lý bởi nhóm `RawProCBR`/`DAFRawComp`**, sau đó mới tới `StlOrca` (ảnh tĩnh) hoặc
`OrcaDS` (movie/encoder). Đây là "cách xử lý của Canon" ở mức block.

### 10.3 Cái tên "Orca" nghĩa là gì trong firmware R8
- **`ORCADS`** = Orca **D**ata **S**tream (bộ điều khiển encoder) — `OrcaDS_Init/OrcaDS_Set` với
  `InputBitDepth`, `InputColorFormat`, `DmacPort`, `ResizeInputWidth/Height`, `Tft/Evf_Output*`.
- **`StlOrca`** = Orca cho **ảnh tĩnh**, **`OrcaCtrlAbort`**, **`OrcaCtrl_CumuloVramAddr`** = cổng Orca vào VRAM.
- **Cumulo** = block trung gian YUV (`CumuloInYuvAddr`/`CumuloOutYuvAddr`) trước encoder.
⇒ Toàn bộ "Canon xử lý ảnh" trên R8 = **ImgDevelop → PostDev → SubPostDev → (Cumulo YUV) → OrcaDS → codec**.

### 10.4 Bảng cấu hình OrcaDS đầy đủ (đủ field đã decode)
| Offset | Field | Ghi chú |
|---|---|---|
| `+0x00` | InputMode | nguồn vào (RAW-proc / YUV) |
| `+0x04` | **InputBitDepth** | 8 hoặc 10 |
| `+0x08` | InputColorFormat | vd `0x8C`=140 trong nhánh movie 8-bit |
| `+0x0C` | DmacPort | cổng DMA kéo dữ liệu vào encoder |
| `+0x1C` | ResizeMode | |
| `+0x34` | ZoomType | độ zoom số |
| `+0x38` | PprchMode | "Pprch" = pre-punch (chuẩn bị khung) |
| `OrcaDS_Set` | OrcaInputWidth/Height, ResizeInputWidth/Height, Tft_/Evf_ Output* | kích thước input & output |

### 10.5 Còn thiếu (đã có probe trả lời trên máy)
`InputBitDepth` **= 8 hay 10** phụ thuộc nhánh setup; đã xác định nhánh nằm trong
`0xE014AF60…0xE014D7A0` và trường được ghi tại `cfg+0x04`. Đọc lúc chạy bằng `RAW path probe` ở 3
trạng thái (photo / movie 8-bit / movie HDR PQ 10-bit) là chốt được.

---

## 11. Vòng 23 — tìm ra **công tắc 8-bit ↔ 10-bit** (và cách đọc nó lúc chạy)

### 11.1 Chuỗi code quyết định
```asm
; accessors trên encoder ctx = *(0xE074D6D4) = 0x0000AC44
0xE074D326:  return *(ctx+0x44) || *(ctx+0x48)     ; nhóm flag A
0xE074D4B4:  return *(ctx+0x74)                     ; flag B
0xE074D4BA:  return *(ctx+0x78)                     ; flag C

; consumer: OrcaDS setup @0xE0181D96..0xE0181DB0
bl 0xE074D326 ; cbnz → value = 18 (0x12)
bl 0xE074D4B4 ; cbnz → value = 18 (0x12)
bl 0xE074D4BA ; cbz  → value = 13 (0x0D)   ; còn lại cũng 18
str  r0, [cfg+0x18]        ; ★ YUV colour-format selector
str  r0, [*(0xE018206C)+0xC]
```
**⇒ `13` = nhánh 8-bit, `18` = nhánh 10-bit** (YUV 4:2:2). Ba flag `ctx+0x44/+0x48/+0x74`
cộng thêm `+0x78` là các bit "chất lượng cao" mà menu Canon bật (HDR PQ / C-Log3 / rec-quality 10-bit).

### 11.2 Ý nghĩa
- Đây là **chỗ duy nhất** cần tác động nếu muốn ép 10-bit: `ctx+0x44/0x48/0x74/0x78` (RAM, không phải code),
  hoặc sửa `cfg+0x18` sau khi setup.
- Không cần đụng `MovieElementMain.BitDepth`/`SrcBitDepth` (chỉ là bản sao mô tả).
- `ctx = 0x0000AC44` là **encoder/movie context** — cùng họ với `0x000239F8` (OrcaDS ctx) và
  `0x00016E18` (movie ctx khác).

### 11.3 Probe đã thêm
`Debug → RAW path probe` in:
```
enc ctx 0x0000AC44: +44=.. +48=.. +74=.. +78=.. +7C=..
  resolved YUV format = 13|18  (13=8-bit, 18=10-bit path)
```
⇒ Chạy 3 lần (8-bit / HDR PQ / C-Log3) là biết **flag nào bật** ⇒ biết chính xác cần set bit gì để
có 10-bit, và có thể kiểm chứng bằng cách ghi thử flag (sau này).

---

## 12. Vòng 24 — tên thật của toàn bộ "đường phát triển ảnh": **DevPath**

Canon gọi pipeline xử lý ảnh (từ RAW tới ảnh/video) là **DevPath** ("development path"), gồm nhiều stage nối nhau:

| Thành phần | Module | Bằng chứng |
|---|---|---|
| điều phối | **`Prima::DevPathExec.c`** — `ShootDevelopPath EventDispatch Current=%d,EventID=%d,Param=%#x` | `0xE0144294`, `0xE0127708` |
| tham số | **`Prima::DevPathParam.c`** (`ApiRead/ApiWrite` dispatcher, ctx `0x0000AC44`) — `Unsupported AspectRatio(%d)`, `Unsupported ShootingMode:%x` | `0xE074DAE0` |
| tham số theo model | **`Prima::DevPathProductParam.c`** | `0xE0173134` |
| **cấp phát RAM** | **`Prima::DevPathMemory.c`** — `DEVPATHMEM_AllocatePermanentUncachedMemory(%d)(%x)`, `DEVPATHMEM_AllocatePermanentMemory(%d)(%x)`, `DEVPATH_MEMSET_ENABLE/DISABLE` | `0xE017F880…0xE017F904` |
| nhánh **LV + Movie** | **`Prima::LvDevMvSubDevPath.c`**, **`LvDevMvPostDevPath.c`**, **`LvDevMvLpPostDevPath.c`**, **`LvDevMvSubPostDevPath.c`** | `0xE017FAA0`, `0xE0180780`, `0xE0180AB0`, `0xE018232C` |
| hoàn tất stage | `subPostDevPathCompleteCBR`, `SubPostDevPath CompCBR`, `SubPostDevPath_Initialize` | `0xE014E460`, `0xE0182310`, `0xE018238C` |
| kiểm tra nhánh | `DEVPATHPARAM_IsUsedMvSubPostDevPath(%d)` | `0xE014E138` |
| chế độ test | `devpath_setthrough`, `devpath_setColorApithrough`, `devpath_setunittestmode` | `0xE0172CE8…0xE0172D20` |

### 12.1 Kiến trúc hoàn chỉnh (đúng như Canon đặt tên)
```
DevPathParam (0xAC44)  ── cấu hình: aspect, shooting mode, cờ chất lượng
        │                 ApiWrite/ApiRead theo id
        ▼
DevPathExec  ──► SubDevPath ──► PostDevPath ──► SubPostDevPath
   (LV+Movie: LvDevMv*)                 │
        │                               ▼
        │                       Cumulo YUV (In/Out YuvAddr)
        ▼                               │
  ImgDevelop (RAW→ảnh)                  ▼
        │                        OrcaDS (ORCADS)  ── InputBitDepth / InputColorFormat
        │                               │            13 = 8-bit, 18 = 10-bit
        └──── (ảnh tĩnh) ──► MEM1DEV/CMD_DEV → CRX → CR3/cRAW
                                        ▼
                                 codec H.264/H.265 → FIO → thẻ SD
```
### 12.2 Điểm mấu chốt cho công việc port
| Câu hỏi | Trả lời đã decode |
|---|---|
| RAW nằm ở đâu? | **MEM1**, địa chỉ 64-bit tại `IMAGER ctx 0x8818 + 0x30`, đặt bằng `IMAGER_SaveRawWithMem1Addr` (`0xE02F8D3E`), ISP đọc qua `*(ISP_obj+0x08)` |
| RAW được xử lý gì? | `RawProCBR`/`DAFRawComp` → `ImgDevelop` → `PostDev` (EIS) → `SubPostDev` → `Cumulo` YUV |
| 8-bit hay 10-bit do đâu? | `DevPathParam` 4 cờ `ctx 0xAC44+0x44/0x48/0x74/0x78` → `13`/`18` ghi vào `cfg+0x18` |
| Crop/Open Gate do đâu? | descriptor Mem1 32 byte có `BaseW/W/H/X/Y`; cộng `IMAGER_SetCmosSkipPoint` |
| RAM cho pipeline do đâu? | **`DevPathMemory`** (`DEVPATHMEM_AllocatePermanent*`) — đây là allocator đúng để xem khi cần thêm RAM cho 10-bit/Open Gate |
| cRAW? | chỉ trong đường ảnh tĩnh: `MEM1DEV`/`CMD_DEV` → CRX; không có API video |

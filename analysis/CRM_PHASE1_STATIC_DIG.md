# CRM (Cinema RAW Light) — Phase 1 đào ROM tĩnh: 4 mắt xích

Ngày 2026-12-16 chiều. Phạm vi: chỉ đọc `qemu_model/flash/gang100.bin` (base `0xE0000000`)
bằng objdump/capstone; không sửa code, không đụng thẻ. Kế hoạch gốc: 4 mắt xích
(Bayer→CRM, writer `.CRM`, mode/trigger, encoder). **Kết luận: cả 4 mắt xích đều CÓ code
thật trong ROM R8** — CRM không bị Canon cắt code, mà bị tắt ở tầng chọn mode.

## 0. TL;DR — Go/No-Go từng mắt xích

| Mắt xích | Kết quả | Bằng chứng chính |
|---|---|---|
| 1. Bayer RAW → CRM | **GO (code production đầy đủ)** | `LiveViewComp::LvEncodeController.c` (0xE0A9D4xx–0xE0A9F0xx) có raw-movie encode loop: `RawEncode`, `StartRawEncode`, `GetRawMovieBuffer`, `MVR_GetInputBufferCRM` (0xE0A9E922), `StartEncCRM` (0xE0A9E766), `MVR_StartExposure` (0xE0A9ED24); controller được tạo bởi `LiveView::Gmt.c` (`GMT_Initialize` 0xE0513456 → `ComLvEncodeController` 0xE051359C → 0xE0A9D55E) ⇒ đường production, không phải test |
| 2. Writer `.CRM` | **GO** | `MovieDS::MovCrxWriter.c` (string 0xE06902F8, 0xE06944F4): `CRXW_Create/Delete`, `CreateMovieFileStart/PreStart/Complete`, `Start/EndWriteStreamData`, `AppendVes/Aes/TimeCode/MainJpeg/TimedMeta/Thumbnail`, `SetRecInfo/SetCameraInfo/SetVideoInfo/SetAudioInfo/SetupMovieInfo`, `GetFrameCount`, `SetWriteAlign`, `StopStreamWrite`; `CanonCRM0002` (0xE069665C); `CreateCRXHeader CRM` (0xE08D848C, caller 0xE08D813E); playback reader `MovieDS::MovCrmReader.c` (0xE0933DFD) |
| 3. Mode / trigger | **GO một nửa — đã thấy cổng, chưa đóng được** | **Mop** (movie operation state machine, 0xE0453xxx–0xE0454Cxx) đăng ký CRX buffer callback lúc init (`MVR_RegisterCRXBufferCallback` 0xE07B996E gọi từ 0xE04543A6) và có nhánh CRX riêng: `MVR_StartRecordCRX` (0xE07B9788) gọi tại 0xE04544B2, `MVR_StartPreRecordCRX` (0xE07B9906) tại 0xE045452E — cạnh nhánh thường `MVR_StartPreRecord` (0xE07B998A) tại 0xE0454294. Cổng là các helper/`0xE083862E(id)` (property get) + `0xE07B4176` (MVR param +4). Chưa map ID/property nào bật nhánh CRX |
| 4. Encoder CRX type 0x10 / RC | **GO một nửa** | Nhánh CRM `0xE07B810A` → `mvrRecStart` 0xE053B7CC (EDW kind 3) → EDW create 0xE05CF0FE → CRM module → CRX type 0x10/profile 0x11/RC/Sitter queue (đã biết). Thêm: `OrcaDS::OrcaCtrlCodecMgr.c` (`CODECMGR_GetVram`/`MovieParamErr`/`MovieRawSize`/`Unknown PropBitDepth`): chấp nhận **bit depth 8/10/12** (0xE09E9E0C), tạo CodecMgr type **19** (0xE09E9E5C→0xE0903D40), `MAIN/1st/2nd MVR_StartEncode` (0xE09E9F92) + bản `MAIN MVR_StartEncode NR`; `OrcaCtrl_Initialize` cũng gọi 0xE09E9E5C (0xE09E7A64) |

⇒ Giả thuyết "R8 có CRM nhưng bị tắt ở tầng mode, không phải bị cắt code" được củng cố mạnh.
Việc còn lại của Phase 1 là **tìm đúng cổng chọn raw/CRM** (property/MVR param) — xem §5.

## 1. Mắt xích 1 — LvEncodeController (production) có raw-movie/CRM

- File: `LiveViewComp::LvEncodeController.c` (string 0xE0A9D95C); tạo bởi
  `0xE0A9D55E` (alloc 0x70 B, đặt tên `lv_rawmovie`/`LvEncodeCon`, log "Fail To Create
  Controller"), được gọi từ `GMT_Initialize` (0xE0513456, `LiveView::Gmt.c`) → con
  `ComLvEncodeController` (0xE051359C). ⇒ **production**.
- Raw-movie state (string trong module):
  `lv_rawmovie` (0xE0A9D8A4), `RawEncode Waiting For ExposureFrame[%d:%lld]`,
  `send StartRawEncode`, `error/cannot StartRawEncode`, `CancelRawEncode`,
  `GetRawMovieBuffer(%d:%d)[%lld](%d)`, `UpdateRawMovieBuffer`, `GetRawMovieMainAddr`,
  `MVR_GetInputBufferCR3`, `MVR_StartEncodeCR3`.
- Raw encode loop: caller của `MVR_GetInputBufferCRM` (0xE07BB412) tại **0xE0A9E922**;
  caller của `StartEncCRM` (0xE07BAF68) tại **0xE0A9E766**; `MVR_StartExposure`
  (0xE07BB1A6) tại 0xE0A9ED24; `MVR_StartEncode` (0xE07BB066) tại 0xE0A9D9D8.
- Cờ raw: `[ctrl+0x6C]` bit0 — handler 0xE0A9D549 (đăng ký tên **"lv_rawmovie"** tại
  0xE0A9D5C4) bật/tắt; `[ctrl+0x6C]` bit1/bit2 dùng ở 0xE0A9D416/0xE0A9D4B0.
  ⇒ raw-movie bật bằng **event "lv_rawmovie"** — cần tìm ai phát event này.
- Có cả nhánh **CR3** (C-RAW stills: `MVR_GetInputBufferCR3`/`MVR_StartEncodeCR3`) ⇒
  hạ tầng raw LV/EDMAC + MVR → EDW đã hoạt động trên R8 (C-RAW stills có sẵn).

## 2. Mắt xích 2 — Writer `.CRM` đầy đủ

`MovieDS::MovCrxWriter.c` (0xE06902F8): toàn bộ API ghi `.CRM` (xem bảng trên). Thêm:
- `xrccrxwCreateCrxHeader` (0xE0696BF8), `CreateCRXHeader CRM` (0xE08D848C; lỗi
  `Illegal MovieKind CRM` 0xE08D85C0), `CanonCRM0002` (0xE069665C), `crxwInitializeCrxLibParam`,
  `RawWidth[%d] RawHeight[%d] dwCrxLibFrameRate[%d]` (0xE0695748) — writer có tham số
  raw W/H/fps của riêng nó.
- `MovCrxReader.c` (0xE0933DFD) = playback `.CRM` (có sẵn).
- MVR có `MVR_StartRecordCRX` (0xE07B9788), `MVR_StartPreRecordCRX` (0xE07B9906),
  `MVR_RegisterCRXBufferCallback` (0xE07B996E), `MVR_StopRecordCRX`, `MVR_StopPreRecordCRX`.
- Mop gọi `MVR_RegisterCRXBufferCallback` ngay lúc init (0xE04543A6) — tức R8 **có**
  đăng ký callback CRX buffer dù không có mode CRM.

## 3. Mắt xích 3 — Cổng chọn CRX/CRM trong Mop & LvEncodeController

- **Mop** (string `MopStdIF_*`, `MopMechalessSeq*`; 0xE0453xxx–0xE0454Cxx):
  - `MVR_StartPreRecord` (normal) gọi tại **0xE0454294** (cb `Mop PreRecStartCallback`).
  - `MVR_StartRecordCRX` gọi tại **0xE04544B2** (trong `Mop mechalessStartPostRec()`),
    `MVR_StartPreRecordCRX` tại **0xE045452E** (`Mop mechalessStartPreRec()`).
  - Các nhánh CRX được bảo vệ bởi `0xE0454BC6`/`0xE0454C1C`/`0xE0454BA8`/`0xE0454BAE`:
    gọi `0xE083862E(0xDB)` / `0xE083862E(0xDC)` / `0xE083862E(0x220)` (hàm lấy
    **property/param theo ID**, qua con trỏ tại 0xE08388E4) và đọc MVR param
    `0xE07B4176` (get `[0xE07B43A8]+4`), `0xE07B413C` (`+0`), `0xE07B41A0` (`+8`),
    `0xE07B41BE` (`+0xc`), `0xE07B41DC` (`+0x10`) — cả bộ getter/setter ở
    0xE07B413C–0xE07B4200, block param tại **0xE07B43A8**.
  - `0xE0454BC6` yêu cầu: `get(0xDB) != 0` và `MVR param[+4] ∈ {0,1,4}` mới đi tiếp; nếu
    không → log & return 0 (không vào CRX). Đây là **cổng chính** cần giải mã.
- **Orca** (`OrcaDS::OrcaController.c`/`OrcaCtrlCodecMgr.c`):
  - `OrcaCtrlCodecMgr` có `MovieRawSize`/`Unknown PropBitDepth` — bit depth 8/10/12
    (0xE09E9E0C), size-class theo W>6000 → 2/3/0 (0xE09E9E98..B2), tạo CodecMgr type 19.
  - `OrcaCtrl` (0xE09E9F16 `RecorderOn`) bật encoder theo cờ `[r4+0x100]` (MAIN),
    `[r4+0x104]` (1st), `[r4+0x108]` (2nd) — mỗi encoder có con trỏ `[r4+0xe4/0xe8/0xec]`;
    `0xE09E9F92` gọi `MVR_StartEncode` (0xE07BB066) cho MAIN/1st/2nd; "2nd" có biến thể
    `MVS_StartEncode` khi `[r4+0x3d3]==1`. (Có cả `MAIN MVR_StartEncode NR`.)
- **LVCom** có field **`LvComRawMovieMode` = LVCom+0x24** (`LvComRawBurstStatus` +0x28,
  `LvCapMode` +0x2c, `IsHdmiRawMode` +0x30...); dump tại 0xE0989DA0, gọi từ 0xE0969E28
  (LV state object +0x44) — chưa tìm ra nơi ghi field này.
- **MVR test interface** (debug/test, không phải menu): `arg4 Gop Struct`, `arg5 Container
  [0:MOV 1:MP4 2:CRM]`, `arg7 Gamma [H.264/CLOG/PQ]`, `arg10 Yuv or Bayer DataFile`;
  `RAW Movie Size` list (8192x4320, 7680x4320, 4096x2160, 3840x2160, 1920x1080, 1280x720,
  640x480, 4320x2880(APS-H), MECHALESS, 2048x1080(2K)); `MVR_Test`... Chứng tỏ test
  harness Canon có thể start CRM/RAW movie với Bayer file — có thể dùng làm probe.

## 4. Mắt xích 4 — Encoder & cấu hình

- Đã biết từ trước: nhánh CRM `0xE07B810A` (`SetIns CRM`/`CrxInfo`, CodecType 0xD/0xF),
  `mvrRecStart` 0xE053B7CC (EDW kind 3, param +0xD0/0xE0 = stride/width...), EDW create
  0xE05CF0FE, CRM module 0xE05CEFxx–0xE05CF1xx, CRX type 0x10/profile 0x11/rate-control
  qua Sitter queue (`QueEncIni` 0xE08903C4), header CRX2/id 0x1B/medianBits byte 84.
- Thêm: `OrcaCtrlCodecMgr` tạo CodecMgr type 19 cho raw movie (bit depth, size class,
  raw type); `LvEncodeController` nhận Bayers frames từ MVR_GetInputBufferCRM và phát
  StartEncCRM; MVR param block tại 0xE07B43A8.
- Cần kiểm: dòng tiền buffer (Bayer) đi từ EDMAC/raw LV qua đâu tới LvEncodeController
  (`GetRawMovieBuffer`/`MVR_GetInputBufferCRM`); `RawWidth/RawHeight/dwCrxLibFrameRate`
  của MovCrxWriter lấy từ đâu; bitrate/RC cho CRM và bảng bitrate.

## 5. Việc tiếp theo (Phase 1.5) — đóng cổng mode
1. Giải mã **`0xE083862E(id)`**: hàm gì (property getter?); tìm ý nghĩa các ID
   `0xDB` (219), `0xDC` (220), `0x220` (544), `0x117` (279) và bảng property.
2. Giải mã **MVR param block 0xE07B43A8**: field +0/+4/+8/+0xc/+0x10 là gì (getter/setter
   0xE07B413C–0xE07B4200); `[+4]` (được 0xE0454BC6 kiểm ∈{0,1,4}) là gì.
3. Tìm ai set **`LvComRawMovieMode`** (LVCom+0x24) / phát event **"lv_rawmovie"** —
   có thể từ MovieRecorder/MVR khi format kind == 3, hoặc từ property "raw movie mode".
4. Từ đó chọn đường setup:
   - Nếu cổng là property/ID đơn giản (như `get(0xDB)`/`get(0x220)`): set property (hoặc
     patch getter) + patch MVR/Orca/format → có thể chạy production CRM.
   - Nếu cổng nằm sâu trong mode table (MovieRecorder/ImgSche): patch MVR_Setup + Mop +
     Orca + LvEncodeController + cấp param (raw W/H, bit depth 12, container CRM, fps,
     bitrate) — nhiều điểm hơn nhưng đường đi đã rõ.

## 6. Đính chính so với các báo cáo trước
- **Format kind MP4 = 1**, không phải 2 (2 = STREAMING): `0xE07B7F60 cmp r3,#1 → 0xE07B7FA8
  "SetIns MP4"`; nhánh default 0xE07B7F80 là `SetIns STREAMING` (UVC), CodecType 9.
  ⇒ các patch của `crm_exp` (path 0/1) đang **trỏ sai nhánh** — phải vá 0xE07B7F60 (hoặc
  bỏ qua MVR_Setup mà set thẳng CodecType + gọi đúng đường), hoặc dùng cổng Mop/raw movie.
- Bảng `manager+0x780` trên QEMU gần như trống (chỉ block0) — không phải nguồn mode CRM.
- LvComRawMovieMode là **field +0x24 của LVCom** (không phải property `PROP_*` tìm thấy).

## 7. Kết luận tạm
- R8 **có đầy đủ code production** cho CRM: LvEncodeController raw encode → MVR CRX →
  EDW kind 3 → CRX type 0x10/RC → MovCrxWriter `.CRM`; Mop đã đăng ký CRX callback; Orca
  hỗ trợ bit depth 12. **Không phải thiếu code, mà thiếu đường bật mode** (raw-movie gate).
- Bước quyết định tiếp theo: giải cổng `0xE0454BC6`/`get(0xDB)`/`MVR param[+4]`/`LvComRawMovieMode`
  → biết cần patch gì để Mop/LvEncodeController chọn nhánh CRM. Nếu cổng là property đơn
  giản → khả năng "setup được CRM" rất sáng.

## 8. Phase 1.5 (tiếp) — giải cổng mode: kết quả bước đầu

### 8.1 `0xE083862E` = `GuiParam_GetCurrentData(ParamID)` (GUI::GuiParameterWrapper.c)
- Thunk 0xE083862E: `ldr r1,[0xE08388E4]; ldr r1,[r1]; bx r1` → gọi con trỏ
  (đặt lúc init) tới getter. Getter thật: **0xE0838634** (log
  `"GuiParam_GetCurrentData ParamID(%d)"`, 0xE08388E8); setter: **0xE0838462**
  (`"GuiParam_SetCurrentData ParamID(%d)"`, 0xE0838820); thêm
  `GuiParam_SetCurrentArray` (0xE08384BC), `GuiParam_GetDefaultData` (0xE0838708),
  `GuiParam_SetCurrentData`... Module `GUI::GuiParameterWrapper.c` (0xE0838844).
- Các cổng Mop gọi getter với ID:
  - `get(0xDB)` tại 0xE0454BCC, 0xE0454C22, 0xE0454CFE (trong các hàm gate CRX).
  - `get(0xDC)` tại 0xE0454BAA.
  - `get(0x220)` tại **0xE0454484** — nhánh `MopMechalessSeqStartPreRec`/post-rec:
    `get(0x220)` trả 1 → `r4=1`; trả 2 → `r4=2`; rồi gọi
    `MVR_StartRecordCRX(r1=0xE0454834, r0=0xE0454838, r2=[r5], r3=r4)` tại
    0xE04544B2. ⇒ **GuiParam 0x220 = 2 giá trị (1/2) chọn loại bản ghi CRX**.
  - `get(0x117)` (0xE0454294 nhánh thường), `get(0x130/0x84/0x5/0xC5/0x82/...*)` ở
    các chỗ khác của Mop.
- ⇒ Muốn biết "cổng CRM" cần **bảng định nghĩa GuiParam** (ID → tên/ý nghĩa), đặc
  biệt 0xDB, 0xDC, 0x220; và ai set các param này (`GuiParam_SetCurrentData`).

### 8.2 `lv_rawmovie` là tên đăng ký qua `System::NameSvc.c`
- `0xE0858824`/`0xE085886E` (wrapper) đăng ký tên + handler vào **System::NameSvc**
  (string 0xE045E568; dùng 0xE045E47A/0xE045E360). LvEncodeController gọi
  `register("lv_rawmovie", handler 0xE0A9D549)` tại 0xE0A9D5C4; handler bật/tắt
  bit0 của `[ctrl+0x6C]`.
- Chuỗi `"lv_rawmovie"` chỉ xuất hiện 1 lần trong ROM (chỗ đăng ký) ⇒ phía phát
  event gọi qua NameSvc (không phải chuỗi literal). Cần tìm API notify của
  NameSvc & ai gọi nó với entry này (hoặc xem NameSvc có broadcast đích danh).

### 8.3 MVR param block `0xE07B43A8`
- Getter/setter: `+0` 0xE07B413C/0xE07B4142; `+4` 0xE07B4176/0xE07B417C;
  `+8` 0xE07B41A0/0xE07B41A6; `+0xC` 0xE07B41BE/0xE07B41C4; `+0x10` 0xE07B41DC.
- Được Mop dùng khắp nơi; giá trị `+4` set: 0 (0xE0451A84), 5 (0xE045338C), 1/4...
  Cổng 0xE0454BC6 chỉ kiểm `get_mvr4 ∈ {0,1,4}` (lỏng) ⇒ `+4` nhiều khả năng là
  **MVR record/state mode**, chưa phải cổng raw.

### 8.4 Bước tiếp (Phase 1.6)
1. Tìm **bảng GuiParam**: ID → tên/type; map 0xDB/0xDC/0x220 (và 0x117). Có thể
   dùng cách gọi `GuiParam_GetCurrentData` trong Mop + ngữ cảnh để đoán, hoặc tìm
   bảng khởi tạo param (tên chuỗi / enum).
2. Tìm ai **set** GuiParam 0x220 / 0xDB / 0xDC (`GuiParam_SetCurrentData`) — có
   thể từ MovieRecorder mode hoặc menu; nếu set được bằng property → bật CRM.
3. Tìm writer của `LvComRawMovieMode` (LVCom+0x24) / sender của NameSvc
   `lv_rawmovie`; nếu có thể patch/set → LvEncodeController bật raw encode.
4. Sau khi xác định cổng → thiết kế setup thật: (a) set param/property đơn giản
   nếu có; (b) nếu không, patch điểm đọc cổng + cung cấp raw size/bit depth 12/
   container CRM/bitrate; rồi mới sửa `crm_exp` (đang trỏ sai nhánh MP4) để test.

### 8.5 [Bổ sung] Nhãn các cổng Mop (từ log strings)
- `0xE0454BC6` = **`Mop isPreRecStartEnable()`**: `get(0xDB)` phải != 0 (nếu 0 → log
  "Mop isPreRecStartEnable() - disable status[%d]", return 0); `get_mvr4` phải ∈
  {0,1,4} (nếu không → "Mop isPreRecStartEnable() - not mechaless mode"); sau đó
  kiểm thêm qua `0xE052D80E` (pre-recording mode) → "non pre recording mode".
  ⇒ **0xDB = "disable status"** (cờ cấm ghi), không phải cổng CRM.
- `0xE0454C1C` = **`isPostRecStartEnable()`** (cũng `get(0xDB)` + "not mechaless mode").
- `0xE0454BAA` `get(0xDC)` nằm ngay trong nhánh `isPostRecStartEnable`/`isPreRecStartEnable`
  (cùng nhóm cờ trạng thái).
- `0xE0454BA8` = `0xE083862E(0xDC)`; `0xE0454BAE` = setter trạng thái `lastestRecordingType`.
- ⇒ **CRX/CRM nằm trong chuỗi "Mechaless" (electronic-shutter) của Mop**:
  `MopMechalessSeq*` → `isPreRecStartEnable`/`isPostRecStartEnable` → nếu
  `GuiParam 0x220` trả 1/2 → `r4=1/2` → `MVR_StartRecordCRX` (0xE04544B2) hoặc
  `MVR_StartPreRecordCRX` (0xE045452E). **GuiParam 0x220 = record type cho CRX**.
- Hệ quả: "cổng mode" gồm: (a) cờ **mechaless/electronic-shutter** của Mop; (b)
  **GuiParam 0x220** (record type 1/2); (c) ở tầng thấp hơn: MVR format kind (CRM=3)
  + LvEncodeController raw flag `[ctrl+0x6C]` bit0 (event NameSvc `lv_rawmovie`) +
  LvComRawMovieMode (+0x24). Cần map tiếp 0x220 & nguồn bật mechaless/raw mode.
- Bước sau (Phase 1.6): tìm ai `GuiParam_SetCurrentData(0x220)`; tìm định nghĩa
  "mechaless mode" (cờ nào, menu/property nào); tìm writer `LvComRawMovieMode`;
  tìm NameSvc notify `lv_rawmovie`.

## 9. Phase 1.6 — tìm ra bảng rawmovie & cơ chế nạp từ property

### 9.1 `mvrChangeAckCBR` (0xE07BD2A8) — callback đổi property của MVR
- Caller: 0xE07BE67A (trong MVR), gọi `mvrChangeAckCBR(id, 0, &data)`; `id` lấy từ bảng
  entry 12 B `[r9 + idx*12 + 4]` (MVR property table).
- Dispatch theo `id` (r0→r6):
  - **`id == 23`** (`0xE07BD3C8: cmp r6,#23; beq 0xE07BD4C8`) → `0xE07BD808`:
    `memcpy(*(0x82FC)+0x780, data, 0xD0)` rồi log **`"mvrChangeAckCBR : Rawmovie"`**
    (0xE07BDB94). ⇒ **bảng rawmovie 0xD0 byte nằm ở `mgr+0x780`, được nạp bởi
    property/change id 23 ("Rawmovie")**.
  - `PROP_MECHALESS_DEFINE` (log 0xE07BDB78) → `0xE07BD7F8`:
    `memcpy(*(0x82FC)+0x65C, data, 0xD0)` ⇒ block mechaless-define 0xD0 byte ở
    `mgr+0x65C`.
  - `PROP_MECHALESS` (log 0xE07BDCC8), `RAW Burst Crop` (0xE07BDCDC), ... các prop khác.
- Nhắc lại: `0xE07B767A` copy 7 word từ `mgr+0x780 + block*0x18` (+ field phụ
  0xC0/0xC4 hoặc 0xC8/0xCC) → `ctx+0x2650`. QEMU harness thấy `mgr+0x780` block0 =
  `{8224, 4336, 16, 8, 8207, 4327}` (giống tham số 8K: stride 8224, H 4336, crop
  8207/4327), block 1..7 = 0.
  ⇒ **`mgr+0x780` = bảng RAW Movie Size (8 entry × 0x18 + 0x10 = 0xD0)**;
  **`mgr+0x338` = index chọn entry** (0..7; >=8 → ASSERT tại 0xE07B7788).

### 9.2 Các mảnh khác đã thấy
- `PROP_MECHALESS` (prop, log 0xE071DD38 "%d->%d"), `PROP_MECHALESS_DEFINE`, và
  `GUICMD_MECHALESS_START_PREREC` / `_STOP_PREREC` / `_START` (0xE0603010..) — chuỗi
  lệnh GUI bật mechaless recording; `Mop setMechaLessDisablePlayButton()`
  (0xE052973F), `MechaLessKeep` (0xE073A9FC, 0xE041BA70).
- `LvComRawMovieMode` (LVCom+0x24), `LvComRawBurstStatus` (+0x28) là field trạng thái
  LV (dump 0xE0989DA0) — chưa thấy writer.
- MVR test interface: `arg5 Container [0:MOV 1:MP4 2:CRM]`, `arg10 Yuv or Bayer DataFile`,
  `RAW Movie Size` list; `MopMechalessSeq*` gọi `MVR_StartRecordCRX`/`StartPreRecordCRX`.

### 9.3 Ý nghĩa cho "cách setup"
Đường rawmovie/CRM dùng **2 block 0xD0 byte trong MVR manager**:
`mgr+0x780` (rawmovie size table, từ change id 23 "Rawmovie") và `mgr+0x65C`
(mechaless define, từ PROP_MECHALESS_DEFINE), + `mgr+0x338` index, + cờ
`PROP_MECHALESS`/mechaless của Mop, + `[ctrl+0x6C]` bit0 của LvEncodeController
(event `lv_rawmovie`).
⇒ Có 2 hướng setup:
1. **Property/API**: nếu ghi được prop 23 (0xD0 B rawmovie table), `PROP_MECHALESS_DEFINE`,
   `PROP_MECHALESS` và bật mechaless → production CRM tự chạy (chưa rõ R8 menu/property
   API có cho ghi không; cần map prop ID/enum & property_write).
2. **Patch**: gán thẳng `mgr+0x780` (bảng ta tự dựng cho mode R8, ví dụ 6000×3374 hoặc
   3840×2160) + `mgr+0x338` + patch các cổng Mop/LvEncodeController/MVR format
   (MP4 kind=1→CRM) — nhiều điểm nhưng chủ động, không phụ thuộc menu Canon.
- Bước tiếp (Phase 1.7): giải format entry 0xD0 của `mgr+0x780` (word nào = W/H/stride/
crop/bitdepth/...), xem `mgr+0x338` giá trị thật trong movie mode (probe), map prop 23
& PROP_MECHALESS/PROP_MECHALESS_DEFINE ID (nếu có bảng prop), rồi thiết kế setup thí
nghiệm (bảng rawmovie + patch cổng).

## 10. Phase 1.7 — giải format bảng rawmovie & consumer (mvrRecStart → CRM param)

### 10.1 Format entry 0xD0 tại `mgr+0x780` (8 entry × 0x18 + 2 cặp tail 0x10)
`0xE07B767A(index=[mgr+0x338], base=mgr+0x780, dst=ctx+0x2650)` copy **8 word**
(6 word chính của entry + 2 word tail) theo mapping index→block:
`idx0→block3(+0x48)`, `idx1→block4(+0x60)`, `idx2→block5(+0x78)`,
`idx3→block6(+0x90)`, `idx4→block7(+0xA8)`, `idx5→block0(+0x00)`,
`idx6→block1(+0x18)`, `idx7→block2(+0x30)`.
Tail: idx0–2 lấy `+0xC8/+0xCC`; idx3–7 lấy `+0xC0/+0xC4`.
(QEMU harness: block0 = `{8224, 4336, 16, 8, 8207, 4327}`, block1..7 = 0; tail chưa đọc.)

### 10.2 Nghĩa các word (từ consumer `0xE0537840`, gọi bởi `mvrRecStart` 0xE053BEA2)
`0xE0537840(r0=ctx, r1=out)` = **CRM param builder** (out 0xFC byte, `sp+8` trong
mvrRecStart). Builder dùng `r5 = ctx+0x2000` nên block đọc tại **`ctx+0x2650..0x266C`**
(đã copy từ `mgr+0x780[index]`); codec `[ctx+0x3CC]` quyết định layout (xem 10.4):
| block | giá trị entry0 (8K) | dùng trong builder | ý nghĩa |
|---|---|---|---|
| w0 (+0x650) | 8224 | `r4+0x44` (stride?), `r4+0x90=0, r4+0x94=w0-1` | **total width** (có margin): 8192+32 |
| w1 (+0x654) | 4336 | `r4+0x4C`, `r4+0x98=w1-1` | **total height**: 4320+16 |
| w2 (+0x658) | 16 | `r4+0xAC`; W_out=w4−w2+1 | **crop left** (16) |
| w3 (+0x65C) | 8 | `r4+0xB0`; H_out=w5−w3+1 | **crop top** (8) |
| w4 (+0x660) | 8207 | `r4+0xB4`; `r4+0x34 = w4−w2+1` | **crop right** → **outW = 8192** |
| w5 (+0x664) | 4327 | `r4+0xB8`; `r4+0x3C = w5−w3+1` | **crop bottom** → **outH = 4320** |
| w6 (+0x668) | ? | `r4+0x58` | chưa rõ (QEMU 0) |
| w7 (+0x66C) | ? | `r4+0x5C` | chưa rõ (QEMU 0) |
- Builder còn: `r4+0xD0` = codec type map (1/2/3/4), `r4+0xD4` = (format kind==1 ?
  1 : 0), `r4+0xC8` = (ctx+0x678 ? 0 : 1), `r4+0xBC/+0xC0/+0x74` = ctx+0x374/378/37C,
  `r4+0xE0` = ctx+0x270, `r4+0xDC` = ctx+0x274, `r4+0xD8` = ctx+0x690.
- Nhánh theo codec: `ctx+0x3CC ∈ {0xD,0xF}` (CRM) → layout tại 0xE05379D4 (dùng block);
  `{0xA,0xB}` (CR3) → layout tại 0xE0537A9C (không dùng block). Khớp: CRM dùng
  rawmovie block, CR3 (C-RAW stills) không.
- Builder gọi các EDW getter: `0xE05D012C/0xE05D00B6/0xE05D0334/0xE05D0364/0xE05D0394/
  0xE05D03C4` với `[ctx+0x67C]` (EDW instance). Sau builder: `0xE0537CF8(ctx,sp+0x104)`.
- ⇒ **Hình dung setup**: tạo entry rawmovie cho mode R8, ví dụ:
  - **3840×2160**: w0=3872, w1=2176, w2=16, w3=8, w4=3855, w5=2167
  - **5952×2496**: w0=5984, w1=2512, w2=16, w3=8, w4=5967, w5=2503
  - **5472×2886**: w0=5504, w1=2902, w2=16, w3=8, w4=5487, w5=2893
  (giả định margin +32/+16 & crop 16/8 như 8K; w6/w7 chưa rõ — thử 0)
  rồi nạp `mgr+0x780` (qua prop 23 hoặc patch) + đặt `mgr+0x338` = index tương ứng
  (block0 → idx5), + bật các cổng (mechaless, LvEncodeController raw flag, MVR
  format/codec, Mop CRX start).

### 10.3 Việc còn lại (Phase 1.8)
1. Xác nhận w0..w5 (đoán margin +32/+16 & crop 16/8) — kiểm bằng cách giải `0xE0537CF8`
   & EDW `0xE05D0xxx` xem W/H/stride thực dùng; hoặc thử trên máy.
2. Xác nhận w6/w7 & `+0xC0/+0xC8` tails; `mgr+0x338` thật trên máy (probe).
3. Tìm cách ghi `mgr+0x780`/`mgr+0x338`: property 23 ("Rawmovie") + PROP_MECHALESS_DEFINE
   (ID?) + `PROP_MECHALESS`; hoặc patch trực tiếp.
4. Xác định cổng mechaless & rawmovie của Mop/LvEncodeController; thử dựng setup thí nghiệm
   (có thể: patch MVR_Setup MP4→CRM + patch mgr+0x780/0x338 + patch Mop/LvEncode gates).

## 11. Phase 1.8 — row unpack, kind dispatch (MP4/CRM/…), writer dispatch (CRXW) & CRXW_SetupMovieInfo

### 11.1 `0xE07B7844(ctx, ?, row=mgr+0x374, …)` = MVR record-setup + kind dispatch
- `memset(ctx, 0, 0x2838)`; unpack **row** (mgr+0x374..0x37F):
  | row byte | mgr offset | → ctx field | ghi chú |
  |---|---|---|---|
  | +0 (u32) | +0x374 | ctx+0x274 (và ctx+0x29C qua 0xE07B6904) | |
  | +4 | +0x378 | ctx+0x264 | |
  | +5 | +0x379 | ctx+0x25C | |
  | +6 | +0x37A | **ctx+0x2A8 = kind** | 1=MP4,3=CRM,4=MXF,5=WAVE,default=STREAMING |
  | +7 | +0x37B | ctx+0x2A0 | |
  | +8 | +0x37C | ctx+0x278 | |
  | +9 | +0x37D | ctx+0x2B0 | |
  | +10 | +0x37E | **ctx+0x2AC = bpp** | 14 mặc định; 12 khi sửa row |
- Manager fields → ctx: `mgr+0x330→ctx+0x270` (fps), `+0x334→ctx+0x260`, `+0x340→ctx+0x26C`,
  `+0x368→ctx+0x268`, `+0x360→ctx+0x2418`…; fps/timescale: `ctx+0x290=1000`,
  `ctx+0x28C = ctx+0x270 * 10`, `ctx+0x288`, `ctx+0x284=1000`; `ctx+0x2688` = mode
  (0/2/3/6), `ctx+0x6D0` = sub-mode; `[ctx+0x7C8]`/`[ctx+0x2704]` cờ phụ.
- **Kind dispatch tại 0xE07B7F58** (`ctx+0x2A8`):
  - **kind 1 (MP4)** → 0xE07B7FA8: log (0xE07B8260), rồi chọn **codec `ctx+0x3CC`** theo cờ
    manager: `mgr+0x5D4→8`, `mgr+0x530→3`, `mgr+0x4E4→2`, `mgr+0x538==1→5`, else
    `[sp+32]!=0→0` / `7`; sau đó common path (0xE07B7FF4..).
    ⇒ **MP4 kind=1 KHÔNG phải codec 9**; codec 9 chỉ ở nhánh default/STREAMING
    (0xE07B7F80→0xE07B7F88 `movs r0,#9`).
  - **kind 3 (CRM)** → 0xE07B8048 → **0xE07B810A**: `ctx+0x25C=6`, codec 0xD/0xF,
    copy rawmovie block (đã biết).
  - kind 4 (MXF) → 0xE07B8046→0xE07B80B0; kind 5 (WAVE) → 0xE07B8078→0xE07B8170;
    default → 0xE07B7F80 "SetIns STREAMING" → codec 9.
  - `[sp+88]` (arg) được kiểm ở 0xE07B7FF4: 0/2/4/6/8 → gán `ctx+0x2FC`.

### 11.2 Writer chọn trong `mvrRecStart`: `ctx+0x2680` = writer object
- `mvrRecStart` gọi `0xE053AFDC(ctx)` tạo writer object → `ctx+0x2680`
  (0xE053BC1E..0xE053BC22); `[ctx+0x2680 + 0]` = **writer kind**. Tại 0xE053BC38 gọi
  `0xE0564EFE(writer, [lit], ctx, r3=2)` (khởi tạo writer kind 2 = CRXW).
- `0xE05652D8(writerObj, param)` (MovWriter) dispatch theo `[writerObj+0]`:
  **1→0xE06CAE12 (MOV), 2→0xE06999BE = CRXW_SetupMovieInfo (CRM), 3→0xE05D2C66,
  4→0xE05D4942 (MSTW streaming), 5/6→0xE06B49BA, 7→0xE05D3EE0 (WAVW), 8→0xE0667110**.
  ⇒ **CRM = writer kind 2 → CRXW**; khớp `MovieDS::MovCrxWriter.c` (0xE06902F8).
- Trong `mvrRecStart`: builder `0xE0537840(ctx, sp+8)` → `0xE05652D8(ctx+0x2680, sp+8)`
  → `CRXW_SetupMovieInfo` → `0xE069972A`:
  - `memcpy(CRXWwork+0x4818, param, 0xFC)` (lưu bản copy);
  - đọc `param+8/+0xC/+0x1C` → CRXWwork +0xB28/+0xB2C/+0xB30/+0xB34 (fps/rate qua
    `0xE0772638`); `param+0xC4` kiểm !=0 → assert; `param+0xC8→+0xB68`, `param+0xCC→+0xB64`;
    `+0xBDC=60`, `+0xBE0=70`, `+0xBE4=0x300000`;
  - đọc vùng `param+0x00..0x24` (copy tại +0x4820) để set unit/align (`[CRXW+0x5898]`
    = 24/12/15/…/bitrate-ish); log "CRXW_SetupMovieInfo".
  - ⇒ W/H/stride/crop của CRM nằm trong 0xFC param (các field r4+0x34/0x3C/0x44/0x4C/
    0x58/0x5C/0xAC..0xB8 builder ghi) — CRXW đọc tiếp trong `0xE069972A`/sau đó.

### 11.3 Ý nghĩa cho setup (cập nhật)
- Để vào CRM thật (không patch sâu): cần `mgr+0x37A` (row+6) = **3** (kind CRM),
  `mgr+0x37E` (row+10) = **12** (bpp), `mgr+0x780` = rawmovie table (8 entry),
  `mgr+0x338` = index, + mechaless/LvEncodeController raw flag (event `lv_rawmovie`).
  `mvrRecStart` sẽ tự: kind dispatch → 0xE07B810A (codec 0xD/0xF, copy rawmovie →
  ctx+0x2650) → 0xE0537840 build CRM param → 0xE053AFDC tạo writer CRXW (kind 2) →
  `CRXW_SetupMovieInfo` → EDW kind 3 → CRX type 0x10/RC → `.CRM` writer.
- Cần xác nhận thêm: ai set row (`mgr+0x37A/0x37E`) khi record (MovieRecorder/SetIns);
  cách ép Mop gọi `MVR_StartRecordCRX/StartPreRecordCRX` (mechaless); ai phát
  `lv_rawmovie`; w6/w7 & margins +32/+16 (đối chiếu CRXW/EDW); buffer/RAM & bitrate.

## 12. Phase 1.9 — TÌM RA NGUỒN ROW: `PROP_MOVIE_CONTROL_PARAM` (0x800000CC, 52 byte)

### 12.1 ML đã có sẵn định nghĩa property này
`ml_build_r8_150/src/property.h`:
- **`PROP_MOVIE_CONTROL_PARAM` = 0x800000CC, 52 byte**.
- `PROP_MOVIE_MODE_DX` = 0x800000C7 = **16 byte đầu** của nó (dwFrameRate + dwFileFrameRate +
  MovieElementMain), "sent along with it"; field names từ debug output Canon:
  - buf[0] dwFrameRate (fps×100), buf[1] dwFileFrameRate (fps×100 ghi file),
  - buf[2]: bytes **MovieSize, GopStructure, Container, Quality**,
  - buf[3]: bytes **FrameField, ChromaSample, BitDepth**.

### 12.2 Handler `mvrChangeAckCBR` (0xE07BDDFE..0xE07BDE6C) = nhận PROP_MOVIE_CONTROL_PARAM
Khi property đổi (data r5 = 52 byte), MVR copy vào manager:
- `memcpy(mgr+0x39C, r5, 0x34)` (52 B).
- `mgr+0x330 ← r5+0x00` (dwFrameRate) [→ ctx+0x270 fps, ctx+0x28C=×10…]
- **Row tại `mgr+0x374..0x37F ← r5+4..+15`**:
  | mgr row | prop offset | field |
  |---|---|---|
  | +0x374 (u32) | +0x04 | dwFileFrameRate |
  | +0x378 | +0x08 | MovieSize |
  | +0x379 | +0x09 | GopStructure |
  | **+0x37A** | **+0x0A** | **Container → kind** (1=MP4, 3=CRM…) |
  | +0x37B | +0x0B | Quality |
  | +0x37C | +0x0C | FrameField |
  | +0x37D | +0x0D | ChromaSample |
  | **+0x37E** | **+0x0E** | **BitDepth → bpp** (12/14) |
  | +0x37F | +0x0F | (pad) |
- `mgr+0x380..0x38B ← r5+0x10..+0x1B`; `mgr+0x38C..0x397 ← r5+0x1C..+0x27`
  (hai block "MovCtl1/2"; log MovCtl4..7 đọc 0x385..0x38A / 0x391..0x396).
- `mgr+0x334 ← r5+0x28` (u32); **`mgr+0x338 ← r5+0x2C` (rawmovie index!)**;
  `mgr+0x33C ← r5+0x2D`; `mgr+0x340 ← r5+0x2E`; `mgr+0x344 ← r5+0x30`;
  `mgr+0x364 ← r5+0x31`; `mgr+0x368 ← r5+0x32`; `mgr+0x36C ← r5+0x33`.
- Log: `"mvrChangeAckCBR : MovCtl Valid [%d %d %d]"`, `"MovCtl1 %d %d %d %d %d"` …
  `"MovCtl7 %d %d %d"` đọc lại đúng các field trên.
- Sau đó (nhánh khác 0xE07B8E3E..): khi cờ `mgr+0x334 bit20` bật, chương trình copy
  `mgr+0x380..0x388 → mgr+0x374..0x37C` (row từ block MovCtl1) rồi mới gọi SetIns
  (0xE07B7844) → dùng row.

### 12.3 Ý nghĩa — ĐÂY LÀ LEVER SETUP CHÍNH
- **ML đã có `PROP_MOVIE_CONTROL_PARAM = 0x800000CC`**; chỉ cần **property_write** giá
  trị 52 byte với:
  - `+0x0A = Container = 3` (CRM) — *(cần xác nhận enum: MP4=1; test CLI ghi
    "0:MOV 1:MP4 2:CRM"; nếu prop dùng enum khác thì chỉnh 2/3 — kiểm bằng thực nghiệm)*
  - `+0x0E = BitDepth = 12`
  - `+0x2C = rawmovie index` (block tương ứng; 5 → block0)
  - `+0x00/+0x04` fps (vd 2400/2397 cho 24p, 2997 cho 29.97…); `+0x08 MovieSize`
    (0=FHD, 5=4K UHD…); `+0x09 GopStructure`; `+0x0B Quality`; `+0x0C FrameField`;
    `+0x0D ChromaSample`; `+0x28..+0x33` MovCtl fields.
- Khi property này đổi, **MVR tự set manager row + rawmovie index** → `0xE07B7844`
  (SetIns) dispatch kind 3 (CRM) → `0xE07B810A` (codec 0xD/0xF, copy rawmovie block
  `mgr+0x780[idx]` → ctx+0x2650) → `mvrRecStart` → CRM param builder →
  writer CRXW (kind 2) → `CRXW_SetupMovieInfo` → EDW kind 3 → CRX type 0x10/RC → `.CRM`.
- Còn thiếu 2 mảnh:
  1. **`mgr+0x780` rawmovie table** nạp bởi change id 23 "Rawmovie" (0xD0 byte) —
     chưa rõ property/API nào; có thể patch RAM trực tiếp là xong.
  2. Bật **mechaless / Mop CRX start** + **LvEncodeController raw flag** (`lv_rawmovie`)
     + bảo đảm `lv_rawmovie` event & Mop `MVR_StartRecordCRX/StartPreRecordCRX`.
- Nếu property_write 0x800000CC hoạt động từ ML → có thể **bật CRM mà không cần patch
  code** phần MVR; chỉ còn patch/populate `mgr+0x780` + mechaless/raw flag.

### 12.4 Việc tiếp (Phase 1.10)
1. Xác nhận giá trị **Container=CRM** (đọc lại `mgr+0x37A` sau khi ghi prop; hoặc so với
   MP4 đang ghi: row kind lúc MP4 = ?).
2. Tìm nguồn `mgr+0x780` (change id 23 "Rawmovie"): property/API nào, hay chỉ là nội bộ
   MVR (test interface `arg10 Yuv or Bayer DataFile`? `MVR_RegisterCRXBufferCallback`?).
3. Thử setup thật: ghi `0x800000CC` (Container CRM, BitDepth 12, rawmovie idx) + patch
   `mgr+0x780` (bảng R8) + bật Mop mechaless/`lv_rawmovie` → xem có vào CRM path không
   (probe row/codec/ctx+0x3CC/ctx+0x2650 + log `SetIns CRM`).

## 13. Phase 1.10 — MVR tự đọc/ghi `PROP_MOVIE_CONTROL_PARAM`; Container=3 ⇒ BitDepth=12

### 13.1 `0xE07BA52E` (gọi từ 0xE07BC134) — MVR đọc/ghi 52-byte MovieControlParam
- Đọc `PROP_MOVIE_CONTROL_PARAM` (0x800000CC, 52 byte) qua callback `[r8+0x50]`
  (`[r8+0x54]` = ctx) vào buffer stack **sp+0x54..0x87**.
- **`Container = [sp+0x5E]` = prop+0x0A**; `cmp r0,#3` →
  - **Container == 3 → ghi `[sp+0x62] = 12`** (prop+0x0E = **BitDepth = 12**) ⇒
    **Container=3 = CRM ⇒ BitDepth 12** (khớp: kind CRM = 3, BitDepth 12).
  - Nếu không: `[r4+0x1C] ∈ {1,2}` → BitDepth=10; else 8.
- Build thêm các field vào 52B:
  - `[sp+0x64]`(=+0x10)=[r4+0x10]; `+0x14=3`, `+0x15=3`, `+0x1A=8`; `+0x32=[r5]`;
    `+0x68..+0x6E` (MovCtl1 block) từ r4/r5/r6; `[r4+0x40]==1` → set block.
  - Container==3 → set `r4+0x238` = {0x37000000, 3}; Container==1 → set
    r4+0x218..0x230 = {0x37000000, 3} (hoặc 0x3A400000 khi `[r4+0x40]==1`).
- Ghi lại property: **0x800000CC** (52B), **0x8004004D** (4B), **0x80020078** (4B)
  qua `0xE085AFDE` (prop write helper).
- ⇒ **Container=3 (CRM) là giá trị Canon dùng**; MVR tự suy BitDepth 12 & ghi ngược
  property; `mvrChangeAckCBR` (MovCtl handler) nhận 52B → set row kind=3, bpp=12.

### 13.2 Công cụ ML đã có để thử
- `prop_request_change(property, addr, len)` trong `property.c` — **ghi buffer dài
  tuỳ ý** (đã kiểm length qua prop_len_of/0xE085B5FA); cần thêm 0x800000CC vào
  `prop_write_allow[]`/`prop_write_allow_extra[]` (`prop.mode=2`).
- `PROP_HANDLER(PROP_MOVIE_MODE_DX)` đã có trong `propvalues.c` (R8): buf[0]=dwFrameRate,
  buf[2]&0xFF=MovieSize; có thể đọc **Container=(buf[2]>>16)&0xFF**,
  **BitDepth=(buf[3]>>16)&0xFF** để xác nhận giá trị thật lúc chạy.
- Đọc property trực tiếp: `0xE085B5FA` prop_get_value (đã dùng trong `prop_read_int`).

### 13.3 Còn lại & kế hoạch thí nghiệm
- `mgr+0x780` rawmovie table vẫn chỉ thấy nạp qua change id 23 "Rawmovie" (0xD0 B);
  chưa tìm ra property/API nguồn (có thể chính MovieRecorder gửi khi Container=3, hoặc
  nằm trong dữ liệu prop không có trong ML list). Có thể **patch RAM trực tiếp** hoặc
  quan sát `mgr+0x780` sau khi set Container=3.
- Thí nghiệm Phase 2 (an toàn, read-only trước):
  1. Module log `PROP_MOVIE_MODE_DX` (Container/BitDepth) & đọc 52B `0x800000CC` khi ở
     movie mode (MP4/FHD/4K) → xác nhận enum & giá trị hiện tại (0x800000CC cần đăng ký
     handler hoặc đọc bằng 0xE085B5FA).
  2. Thêm 0x800000CC vào allowlist; ghi 52B với Container=3, BitDepth=12, rawmovie
     index, fps/MovieSize → xem log MVR (`mvrChangeAckCBR : MovCtl...`, `SetIns CRM`)
     & probe `mgr+0x37A/0x37E/0x338`, `mgr+0x780`.
  3. Nếu MVR vào CRM mà thiếu mechaless/LvEncode raw flag → patch/tác động tiếp
     (`lv_rawmovie`, Mop CRX, `mgr+0x780`).

## 14. Phase 2 — sửa module thí nghiệm + đính chính mapping rawmovie block & tail

### 14.1 Đính chính index→block của `0xE07B767A` (giải lại tbb tại 0xE07B7684)
TBB base = 0xE07B7684; entries `10 04 32 22 56 44 6f 62` → target = base + 2*entry:
| idx | target | block |
|---|---|---|
| 0 | 0xE07B76A4 | +0x60 |
| 1 | 0xE07B768C | +0x48 |
| 2 | 0xE07B76E8 | +0x90 |
| 3 | 0xE07B76C8 | +0x78 |
| 4 | 0xE07B7730 | +0x00 |
| 5 | 0xE07B770C | +0xA8 |
| 6 | 0xE07B7762 | +0x30 |
| 7 | 0xE07B7748 | +0x18 |
(§10/§11 ghi mapping cũ 0→3,1→4… là SAI, sửa ở đây.)

Tail: idx0,1,3 (block +0x60/+0x48/+0x78) → lấy tail `+0xC8/+0xCC`;
idx2,4,5,6,7 (block +0x90/+0x00/+0xA8/+0x30/+0x18) → lấy `+0xC0/+0xC4`.

### 14.2 QEMU probe đọc được tail: mặc định `+C0/+C4 = 2048/1080`
- QEMU (chưa vào movie mode): block0 (+0x00) = `{8224, 4336, 16, 8, 8207, 4327}`;
  block1..7 = 0; **`+C0=2048, +C4=1080, +C8=0, +CC=0`**.
- ⇒ entry được điền sẵn duy nhất = **idx4**:
  `{8224, 4336, 16, 8, 8207, 4327, 2048, 1080}` = total 8K crop (out 8192×4320)
  + w6/w7 = **2048×1080 (2K)**.
- Chưa rõ w6/w7: có thể là **movie output 2K** (hoặc cờ khác). Builder ghi w6→param+0x58,
  w7→param+0x5C (xem §10.2). "RAW Movie Size" list cũng có `2048x1080(2K)`.
  Cần đối chiếu CRXW/EDW hoặc thực nghiệm để xác nhận.
- Hệ quả: nếu không muốn dùng entry 8K có sẵn, có thể **ghi đè block0 + tail** trong
  `mgr+0x780` (RAM) bằng entry cho mode R8 (vd out 3840×2160) và đặt `mgr+0x338=4`
  (vì idx4→block0). (Có thể thêm vào module sau khi test property.)

### 14.3 Module `crm_exp` v2 (Phase 2) — đã build + QEMU PASS
- `ml_build_r8_150/modules/crm_exp/crm_exp.c` viết lại:
  - **Read-only probe** ("CRM: log state"): đọc `PROP_MOVIE_MODE_DX (0x800000C7, 16B)`
    & `PROP_MOVIE_CONTROL_PARAM (0x800000CC, 52B)` bằng `0xE085B5FA`, in Container/
    BitDepth/MovieSize/Gop/Quality/fps/rawidx; dump MVR row, ctx[0]/ctx[1], rawmovie
    table (8 block + tails), `idx`; log `ML/LOGS/CRM.LOG` (auto khi có `CRM.RUN`).
  - **Write** ("CRM: write MOVIE_CONTROL_PARAM=CRM"): cần `crm.enable=1`,
    `prop.extra=1`, Movie mode, không RECORDING; đọc 52B hiện tại → sửa
    `Container (+0x0A)=crm.container` (3), `BitDepth (+0x0E)=crm.bpp` (12),
    `rawidx (+0x2C)=crm.rawidx`, (tuỳ chọn moviesize/gop/quality/field/chroma/fps/
    filefps) → `prop_request_change(0x800000CC, buf, 52)` → msleep → đọc lại + log.
  - Không còn ROM patch nào (bỏ các patch sai cũ).
- Core sửa nhỏ (để ghi property dài):
  - `property.h`: thêm `#define PROP_MOVIE_CONTROL_PARAM 0x800000CC` (CONFIG_R8).
  - `property_whitelist.h`: thêm `PROP_MOVIE_CONTROL_PARAM` vào `prop_write_allow_extra[]`
    (opt-in `prop.extra=1`/`prop.mode=2`).
  - `property.c` `prop_len_of()`: fallback `0xE085B5FA` nhận mọi length ≤256 (trước
    chỉ ≤4) → `prop_request_change` nhận đúng len=52 cho property này.
- `scripts/test_crm_probe.sh`: QEMU read-only probe: PASS (`CRM probe v2`, đọc unreadable
  trong QEMU vì harness không có PropMgr movie — chấp nhận; MVR table đọc đúng
  block0 + tail 2048/1080; không crash/assert; không có "== write").
- `scripts/prepare_crm_card.sh`: cập nhật cho Phase 2 (--enable/--container/--bpp/
  --rawidx/--moviesize; MAGIC.CFG `prop.extra=1`; backup OLD_BUILD không ghi đè).

### 14.4 Bước tiếp (camera)
- Card hiện **không cắm** (`/Volumes` chỉ có Macintosh HD) → chưa test máy được.
- Khi cắm thẻ: `./scripts/prepare_crm_card.sh` (mặc định enable=0: chỉ read-only);
  chạy flow: movie mode → log state → (enable=1) write → log state (xem readback:
  Container=3? BitDepth=12? row kind=3/bpp=12? `SetIns CRM` trong DM log) → record ngắn.
- Nếu MVR nhận: kiểm `mgr+0x338`/rawmovie table; nếu thiếu → thêm bước ghi bảng
  `mgr+0x780` (entry R8) + `mgr+0x338=4` (idx4→block0) và/hoặc bật mechaless/raw flag.

## 15. Phase 2.1 — giải ID property của MVR & xác nhận prop 0x17/0x12; module v3

### 15.1 Giải các ID trong `mvrChangeAckCBR` (0xE07BD2A8)
Dispatch dùng id = property ID; các nhánh nhỏ (r6) và nhánh 0x8000xxxx:
| ID | nhánh/handler | ý nghĩa |
|---|---|---|
| **0x800000CC** | 0xE07BD3E8 → 0xE07BDDFE | **PROP_MOVIE_CONTROL_PARAM** → row (kind/Container, BitDepth, idx+0x2C) |
| **0x800000C7** | (cùng nhóm) | PROP_MOVIE_MODE_DX (16B đầu) |
| **0x17 (23)** | `cmp r6,#23` → 0xE07BD808 | **"Rawmovie"**: memcpy 0xD0=208 B → **mgr+0x780** (rawmovie table) |
| **0x12 (18)** | `cmp r6,#18` → 0xE07BD7F2 | **"PROP_MECHALESS_DEFINE"**: memcpy 208 B → **mgr+0x65C** |
| **0x80020061** | 0xE07BD412 → 0xE07BD914 | **PROP_MECHALESS**: ghi **mgr+0x658**, log "PROP_MECHALESS:%ld" |
| 0x80000082 | 0xE07BD4A4 | (prop khác) |
- Các ID nhỏ 0x12/0x17 là **property thật trong PropMgr** (xem 15.2), không phải
  enum nội bộ.

### 15.2 QEMU probe mở rộng (module v3) xác nhận
- **`prop 0x17` đọc được, len=208**: `blk0 = {8224,4336,16,8,8207,4327}`,
  `tail C0=2048, C4=1080, C8=0, CC=0` **khớp hệt mgr+0x780** ⇒ **prop 0x17 chính là
  nguồn rawmovie table**; ghi prop 0x17 sẽ khiến MVR ack `memcpy → mgr+0x780`.
- **`prop 0x12` đọc được, len=288**: first words `{6192, 4120, 6192, 4120}`
  (≈ R8 sensor 6000×4000 + margin) = mechaless define mặc định đã có sẵn.
- `PROP_MECHALESS (0x80020061)` không đọc được qua prop_get_value trong QEMU
  (len=0) → có thể là ack-only/nội bộ; module có fallback ghi thẳng `mgr+0x658`.
- `LvEncodeController *(0x8E60)=0x014B3138` hợp lệ; rawflag `[+0x6C] = 0x00`.
  (Địa chỉ 0x8E60 lấy từ literal 0xE0A9D780: `str ctrl,[0x8E60]` lúc tạo controller.)

### 15.3 `crm_exp` v3 (đã build + QEMU PASS)
- Config mới: `crm.outw=3840`, `crm.outh=2160`, `crm.tableidx=4`, `crm.mechaless=-1`;
  `crm.rawidx` mặc định **4** (idx4 → block0).
- Probe thêm: prop 0x17 (rawmovie define 208B), prop 0x12 (mechaless define 288B),
  PROP_MECHALESS, LvEncode rawflag.
- Menu mới:
  - **"CRM: install rawmovie table"**: dựng block0 = `{W+32,H+16,16,8,W+15,H+7}`,
    tail C0/C4 = `{W/4,H/4}` (8K default → 2048×1080 = out/4; giả thuyết w6/w7 =
    1/4 out); ghi **prop 0x17** (nếu đọc được len=208) → fallback ghi thẳng RAM
    `mgr+0x780`; đặt `mgr+0x338=crm.tableidx`; log/verify.
  - **"CRM: write PROP_MECHALESS"**: ghi 0x80020061 (nếu đọc được) + fallback
    `mgr+0x658`.
  - **"CRM: set LvEncode raw flag"**: `[*(0x8E60)+0x6C] |= 1` (bit0 `lv_rawmovie`).
- `prepare_crm_card.sh`: thêm `--outw/--outh/--mechaless`; cfg mới; MAGIC.CFG
  `prop.extra=1`.
- Build: PASS (lint 259 macros, audit 24/24). QEMU read-only: PASS; log có đủ
  prop 0x17/0x12, LvEncode ctrl, table + tail.

### 15.4 Thứ tự thí nghiệm trên máy (khi cắm thẻ)
1. `./scripts/prepare_crm_card.sh` (enable=0): Movie mode → "log state" → xem
   **prop 0x17 thật của R8** (bảng rawmovie mặc định: có entry R8 nào sẵn không?)
   & prop 0x12 & row.
2. enable=1: "install rawmovie table" (3840×2160) → "log state" (kiểm prop 0x17 /
   mgr+0x780 / idx=4).
3. "write MOVIE_CONTROL_PARAM=CRM" (Container=3, BitDepth=12, rawidx=4) → "log state":
   kiểm readback Container=3/BitDepth=12; row kind=3/bpp=12; `ctx+0x2A8=3`,
   `+0x2AC=12`, `codec(+0x23CC)=0xD/0xF` (sau SetIns), `ctx+0x2650` = block0;
   `idx(+0x338)=4`.
4. Nếu cần: "write PROP_MECHALESS" (thử 0 / 1) & "set LvEncode raw flag"; record 2-3 s;
   "log state"/DM log.

## 16. Phase 2.2 — QEMU autotest: ghi prop 0x17 (rawmovie table) CHẠY THẬT

### 16.1 Kết quả QEMU (crm.enable=1, crm.autotest=7, prop.extra=1, outw=3840, outh=2160)
`scripts/test_crm_probe.sh` (2 case, read-only + auto) đều PASS:
- **Ghi prop 0x17 (208 B) bằng `prop_request_change` chạy được**: readback prop 0x17
  = `blk0=3872 2176 16 8 3855 2167 tailC0=960 540` và **`mgr+0x780` được cập nhật
  tương ứng** (`blk0: 3872 2176 16 8 3855 2167`, `tails: +C0=960 +C4=540`) ⇒ chuỗi
  PropMgr → MVR ack (`memcpy mgr+0x780`) → manager hoạt động; cơ chế
  `prop_len_of` (≤256), whitelist `prop_write_allow_extra`, `prop_request_change`
  208B đã được kiểm chứng.
- `mgr+0x338` (idx) = 4; `mgr+0x658` (mechaless) = 1; `LvEncodeController rawflag
  (+6C) = 0x01`; không crash/assert.
- Read-only case: không có ghi nào; log đầy đủ prop 0x17/0x12/LvEncode/table.

### 16.2 Ghi chú kỹ thuật
- **MODULE_INIT không ghi được nhiều lần ra thẻ**: lần `crm_log_line` đầu tạo file
  thành công, các lần sau `FIO_OpenFile` fail liên tục (retry 1 s vẫn fail;
  CreateFile cũng fail vì file đã tồn tại) ⇒ autotest gom mọi thay đổi state rồi
  **ghi 1 lần** `crm_dump_status()`; `crm_log_line()` có retry 20×50ms.
  (Menu action chạy ở context bình thường nên vẫn ghi được; nếu muốn chắc, gom 1
  lần như autotest.)
- `crm_build_rawmovie`: block0 = `{W+32,H+16,16,8,W+15,H+7}`, tail C0/C4 =
  `{W/4,H/4}` (khớp 8K default → 2048×1080); `idx4 → block0`.
- QEMU xác nhận `prop 0x17` là kênh chuẩn để đặt rawmovie table; không cần patch
  RAM (fallback RAM vẫn giữ trong `crm_do_write_table`/autotest).

### 16.3 Trạng thái & bước tiếp
- Tất cả mảnh phía MVR đã có kênh setup không cần patch ROM:
  (1) rawmovie table → **prop 0x17** (đã test QEMU, ghi được);
  (2) row kind/BitDepth/rawidx → **prop 0x800000CC** (Container=3, BitDepth=12,
      rawidx=4; đọc 52B cần Movie mode — chờ máy);
  (3) mechaless → `PROP_MECHALESS` hoặc `mgr+0x658`; LvEncode raw flag
      `[*(0x8E60)+0x6C] |= 1`.
- **Chưa test được trên máy**: thẻ SD không cắm (`/Volumes` chỉ có Macintosh HD).
  Khi cắm: `./scripts/prepare_crm_card.sh` → Movie mode → "CRM: log state" (xem
  prop 0x17 thật + prop 0x12 + row) → enable=1 → install rawmovie table → write
  MOVIE_CONTROL_PARAM=CRM → log state → kiểm `row kind=3/bpp=12`, `ctx+0x2A8=3`,
  `+0x2AC=12`, `idx=4`, `ctx+0x2650`, `SetIns CRM` trong DM log → record ngắn.
- Nếu prop 0x800000CC bị MovieRecorder ghi đè hoặc không nhận: fallback patch
  RAM row (`mgr+0x37A=3, +0x37E=12`)/patch MVR; nếu encode thiếu raw buffers →
  xem `LvEncodeController`/`Mop` CRX start.

## 17. Phase 2.3 — đường REC thường cũng đi qua SetIns (CRM branch); thêm fallback force-row

### 17.1 `Mop BeginMovieRecSequence` → MVR start chung 0xE07B8F98 → SetIns
- Caller `0xE0453622` nằm trong **`Mop BeginMovieRecSequence`** (string 0xE0453880); gọi
  **0xE07B8F98** — hàm "MVR start record" chung (prologue 0xE07B8F98; bên trong gọi
  SetIns 0xE07B7844 tại 0xE07B94D6 / 0xE07B956A / 0xE07B959A và 0xE07B8E3E tại
  0xE07B95C2).
- **`MVR_StartRecordCRX` (0xE07B9788)** chỉ là wrapper: log "MVR_StartRecordCRX";
  nếu `mgr+0x560==0` → gọi `0xE07B9688` (init defaults row kind=2/bpp=14);
  rồi gọi **0xE07B8F98** (r2=0, r3=0, stack args khác) — cùng đích với đường thường.
- ⇒ **Nút REC bình thường (Mop BeginMovieRecSequence) cũng đi qua SetIns**; nếu row
  kind=3 (Container=CRM) & bpp=12 thì **MVR sẽ vào nhánh CRM (0xE07B810A) mà không
  cần mechaless/Mop CRX**. Khác biệt duy nhất: bộ callback Mop truyền vào 0xE07B8F98.
- Phần còn lại cần cho record thật: **LvEncodeController raw mode** (Bayer feed:
  raw loop gọi `MVR_GetInputBufferCRM` 0xE07BB412 & `StartEncCRM` 0xE07BAF68 &
  `MVR_StartExposure` 0xE07BB1A6; bật bằng `[ctrl+0x6C] bit0` = event "lv_rawmovie").

### 17.2 Module v4: fallback force-row + autotest
- Thêm `crm.force_row` (default **1**): sau khi ghi MOVIE_CONTROL_PARAM, ghi thẳng RAM
  `mgr+0x37A=crm.container`, `mgr+0x37E=crm.bpp`, `mgr+0x338=crm.rawidx` (phòng
  MovieRecorder ghi đè property / prop không ack).
- Menu mới **"CRM: force row kind=3/bpp=12 (RAM)"** (không cần property write).
- `crm.autotest` thêm bit 8 = force row; QEMU auto case dùng `crm.autotest=15`:
  **PASS** — log: `prop 0x17 ... blk0=3872 2176 16 8 3855 2167 tailC0=960 540`;
  `row ... kind(+37A)=03(CRM) bpp(+37E)=0C`; `idx(+338)=0x4`; `m658(+658)=1`;
  `rawflag(+6C)=0x01`; không crash/assert.
- Build PASS (audit 24/24). Chưa test máy (thẻ không cắm).

### 17.3 Thứ tự test trên máy (rút gọn)
1. `prepare_crm_card.sh` (enable=0) → Movie mode → "log state" (prop 0x17 thật, prop
   0x12, row) → lưu CRM.LOG.
2. enable=1: "install rawmovie table" → "write MOVIE_CONTROL_PARAM=CRM" (tự force row)
   → "set LvEncode raw flag" → "log state": cần thấy row kind=3/bpp=12, idx=4,
   ctx+0x2A8=3, +0x2AC=12, rawflag=1.
3. REC 2-3 s → "log state": cần `SetIns CRM`, `ctx+0x3CC=0xD/0xF`, codec 0xD/0xF,
   CRM block +0x2650 = entry 3840; DM log `MvrRecStart CRM`/`StartEncCRM`/`CRXW_*`.
4. Nếu MVR vào CRM nhưng LvEncode không chạy raw loop → plan B: bật mechaless/Mop
   `MVR_StartRecordCRX` (mechaless define prop 0x12 + PROP_MECHALESS) hoặc patch
   LvEncodeController/`lv_rawmovie`.

## 18. Phase 2.4 — EventProc "lv_rawmovie" & LvEncode raw worker; FULL SETUP

### 18.1 "lv_rawmovie" là event của `System::EvntProc.c` (không phải NameSvc)
- `0xE0858824` = đăng ký event procedure `(name, handler)` (LvEncodeController gọi qua
  wrapper `0xE085886E` với name "lv_rawmovie" + handler 0xE0A9D549);
  `0xE0858A12/48/7C/B0/...` = các wrapper `exec` → dispatch chung `0xE085896C`;
  string "EventProcSrvc"/"System::EvntProc.c" tại 0xE0858B84..0xE0858BB0.
- **Không tìm thấy caller trực tiếp** nào tới các wrapper exec (0xE0858A12..) trong ROM
  ⇒ phía phát "lv_rawmovie" gọi qua API xuất (con trỏ/bảng) chứ không phải literal
  string. Vì vậy patch trực tiếp rawflag `[*(0x8E60)+0x6C] |= 1` là cách bypass chắc
  hơn.

### 18.2 LvEncodeController raw worker (0xE0A9E706)
- Gate: `[ctrl+0x6C] bit0` phải =1 (rawflag); sau đó kiểm `[ctrl+0x8]` & `[ctrl+0x18]`
  (state của controller — `[ctrl+8]` = 1 lúc tạo; `[ctrl+0x18]` = 0 lúc tạo, được set
  khi controller "start" bởi luồng LvEncode/MVR). Nếu thiếu → log
  "cannot StartRawEncode Count:%d Frame:%lld".
- Khi đủ điều kiện: chờ exposure frame ("RawEncode Waiting For ExposureFrame[%d:%lld]"),
  gọi `StartEncCRM` (0xE07BAF68), log "send StartRawEncode Count:%d(%lld)[%llx]";
  có "error/cannot/CancelRawEncode"; bảng trạng thái tại 0xE0A9EA28, index
  `[0x8E60+0x1C]`.
- ⇒ Trên máy cần kiểm: sau khi bật rawflag + row CRM + REC, `[ctrl+8]`/`[ctrl+0x18]`
  có được set không (nếu không → raw worker không chạy → plan B: mechaless/Mop CRX
  hoặc gọi start controller). Probe hiện in: `rawflag(+6C)`, `st(+8)`, `st(+18)`,
  `st(+1C)`, `glob8E7C` (index bảng trạng thái raw worker; đọc từ global 0x8E7C, không
  phải ctrl+0x1C). QEMU hiện tại: rawflag 0→1, st(+8)=1, st(+18)=0, glob8E7C=1.

### 18.3 Module v5: "CRM: FULL SETUP" (1 tap)
- Menu đầu tiên: **"CRM: FULL SETUP (table+movctl+row+mechaless+lvraw)"** = làm lần
  lượt: install rawmovie table → write MOVIE_CONTROL_PARAM (nếu Movie mode) →
  force row RAM → mechaless (nếu crm.mechaless >=0) → LvEncode rawflag → dump status.
  Cần `crm.enable=1`, Movie mode, không RECORDING.
- Build PASS (audit 24/24); QEMU test (ro + autotest=15) vẫn PASS.

### 18.4 Bước test máy (rút gọn còn 2 bước)
1. `prepare_crm_card.sh` (enable=0): Movie mode → "CRM: log state (read-only)" → lưu
   CRM.LOG (prop 0x17 thật của R8, prop 0x12, row, rawflag + ctrl state).
2. `prepare_crm_card.sh --enable 1 --mechaless 0` (hoặc 1): Movie mode → **"CRM: FULL
   SETUP"** → "CRM: log state" → REC 2-3 s → "CRM: log state" → DM log (sau khi rời
   movie LV hoặc reboot rồi dump).

## 19. Phase 2.5 — raw worker được gọi từ luồng readout của ImgSche (không phải MVR)

### 19.1 Chuỗi gọi
- `0xE0A9E706` (LvEncodeController raw worker) **chỉ có 1 caller: 0xE0CA4254** trong
  `ImgSche::LvCompIF.c` (string 0xE0CA41E0; vùng 0xE0CA3xxx–0xE0CA4xxx, cạnh
  `ComMetaController` 0xE0CA41A0, `ischeEvfReadoutStart`, `ischeBaseFrameRate`).
- `0xE0CA4254` nằm trong function `0xE0CA4120` (LvCompIF): gọi `0xE0AEA330` (meta /
  ComMetaController) rồi **`0xE0A9E706(r0,r1)`** (raw worker với rec/frame), rồi
  `0xE0A9E6DE` (lấy rec count) & `0xE0A9EBA8` (raw end).
- Function `0xE0CA4120` được gọi từ `0xE0C9F1F6` — vùng **ImgSche readout/EVF state
  machine** (`ischeEvfReadoutStart`, `ischeEvfReadoutDone`, `ischeEvfParamUpdate`,
  `RecStartReq`, `RecStopComp`, `ischeEvfComplete`…). Các function LvCompIF khác:
  `0xE0CA3F82` (gọi từ 0xE0C9DF7E, 0xE0D62ACA), `0xE0CA4044` (0xE0C9E4C6),
  `0xE0CA4262` (0xE0C9EC5E/ECBC, 0xE0D60E9E), `0xE0CA3DC2` (ComMetaController log).
- ⇒ **Raw encode loop chạy theo từng readout/frame của ImgSche** (khi đang record/LV
  readout), không cần Mop gọi riêng; worker tự gate bằng:
  `rawflag[ctrl+0x6C] bit0` + state `[ctrl+8]`, `[ctrl+0x18]`; đủ thì chờ
  exposure frame & gọi `StartEncCRM`/`MVR_GetInputBufferCRM`.
- Hệ quả cho test máy: sau FULL SETUP + REC, nếu `st(+18)` được set (bởi luồng
  start/readout) thì worker sẽ chạy; nếu `st(+18)=0` → cần tìm/ép start controller
  (có thể là lệnh/ComActLv từ MovieRecorder hoặc MVR callback lúc record start).

### 19.2 Ghi chú
- Các string `RecStartReq: UniUni=%d` / `RecStopComp: UniUni=%d` (0xE0C9E584/59C)
  trong ImgSche — có thể là "uniform" mode (mechaless/raw?) — chưa đào tiếp.
- Probe hiện in `rawflag`, `st(+8)`, `st(+18)`, `st(+1C)`, `glob8E7C` → đủ để xác nhận
  trên máy sau REC.

## 20. Phase 2.6 — ai set `[ctrl+0x18]` (raw arm): `0xE0A9E032`, gọi từ ImgSche silent path

### 20.1 `0xE0A9E032` = "arm raw encode" (đặt `[ctrl+0x18]=1`)
- `r0:r1` = timestamp hi/lo; `r2 = *[0xE0A9E394]` = ctrl.
- Nếu `[ctrl+8] != 0` → return `[ctrl+0x18]` (không đổi).
- Nếu `[ctrl+0x18] != 0` → log (đã arm); nếu `[ctrl+0xc] != 0` và `r0:r1 >= [ctrl+0x10..0x17]`
  → **`[ctrl+0x18]=1`**, lưu timestamp `[ctrl+0x48]`, log; ngược lại log "chưa tới".
- ⇒ Trước khi raw worker 0xE0A9E706 chạy, cần **arm**: `[ctrl+0x18]=1` (qua 0xE0A9E032)
  và `[ctrl+8]==0` (worker kiểm `[ctrl+8]`? worker: rawflag→`[ctrl+8]`... xem §18.2;
  arm chỉ chạy khi `[ctrl+8]==0`).
- Caller duy nhất: **0xE0CA13F2**, trong dispatcher ImgSche `0xE0CA1262` (vùng
  ImgSche/ImgDevelop; cạnh `ExecutePermitSeamlessSilentStart is called`,
  `ExecuteSeamlessSilentEnd is called`, `ExecuteServoReset`, `ExecutePowerSave`,
  `ExecuteCapModeChange`, `ExecuteStop`… tại 0xE0CA0Bxx–0xE0CA0Fxx).
- Tại 0xE0CA13E8: gọi `0xE0773E04(1)` → `0xE073103E` (predicate `==1`) rồi mới gọi
  arm `0xE0A9E032([r4+0x18], [r4+0x1C])`; tức arm chỉ khi một điều kiện trạng thái
  (liên quan silent / seamless silent / record) đúng.

### 20.2 Hệ quả
- Raw encode không chỉ cần `rawflag`; còn cần **arm** (`[ctrl+0x18]=1`) từ nhánh
  ImgSche "seamless silent" (liên quan **mechaless/silent** recording) — khớp với
  việc Mop gọi `MVR_StartRecordCRX/StartPreRecordCRX` trong chuỗi mechaless.
- Trên máy: sau FULL SETUP + REC thường, nếu `st(+18)=0` → cần bật **mechaless/silent
  mode** (PROP_MECHALESS 0x80020061 = 1 / `mgr+0x658`; mechaless define prop 0x12;
  Mop mechaless sequence) để ImgSche chạy silent start → arm raw → worker chạy.
- Có thể kiểm tra nhanh bằng probe: `st(+18)` trước/sau REC; nếu vẫn 0 thì chuyển
  sang bật mechaless (đã có sẵn action "CRM: write PROP_MECHALESS" + crm.mechaless=1
  trong FULL SETUP).

## 21. Phase 2.7 — lớp MovieControl (GUI/debug) & trigger mechaless của Mop

### 21.1 Module MovieControl (0xE071Bxxx–0xE0724xxx)
- Logs: `PROP_MOVIE_CTRL_PARAM LV:%d %d %d %d`, `PROP_MOVIE_CTRL_PARAM %d`,
  `PROP_MOVIE_CTRL_PARAM Asp:%d Fra:%d`, `MOV_CTRL_PRM 0x%X (%d->%d)(...)`,
  `PROP_MOVIE_CTRL_PARAM DZ(Rcv:%d)...HDR(%d->%d)`, `IsMovieUnKnwonLvModeForPropMovieCtrlParamMC:%d`,
  `ImageAspectRatio:(%d)`, `IssueSave`, `IssueMc`, `DarkFr`, `AnyMovStart`,
  `SetFixedMovie(%d)`, `PropMovieCtrlParam is not supported`, `fHD120RecDebug(%d)`,
  `ContShotStart:%d`, `ContShotStop:%d:%d`, `ContShotGetRes:%d`, `ContShotCondStart:%d`,
  `ContPermitMainProc:%d` (0xE071B810..0xE07243FC).
- Bảng property trong vùng này có **0x80020061 (PROP_MECHALESS)** (0xE0724368) cạnh
  `SetFixedMovie`, `fHD120RecDebug`, `PropMovieCtrlParam` → lớp **GUI/debug MovieControl**
  điều khiển MovieControlParam & mechaless; các tên `fHD120RecDebug`, `ContShotStart`,
  `SetFixedMovie` là **debug command** của Canon cho record (HFR 120p/continuous shot).
- ⇒ gợi ý: **mechaless gắn với HFR 1080p120 / fixed-movie / debug-cont-shot**; R8 có
  HFR (string "HFR" 45 chỗ; "High Frame" trong UI data) → có thể dùng **HFR FHD120**
  làm đường kích hoạt mechaless → silent start → arm raw (§20).

### 21.2 Mop IDLEHandler chọn mechaless/normal theo MVR param+0
- Vùng `0xE043Fxxx` = IDLEHandler (`IDLEHandler START_SHOOT_MOVIE`, `START_SHOOT_LV`,
  `START_SHOOT_NORMAL`... 0xE043FA54..).
- `0xE043FB8A` / `0xE043FBBA`: `bl 0xE07B413C` = **get MVR param+0** (block 0xE07B43A8,
  getter 0xE07B413C / setter 0xE07B4142) → `tbb` chọn nhánh:
  - nhánh thường: 0xE04539AE / 0xE04542A8 / 0xE0470ADE / 0xE0455194 ...
  - **nhánh mechaless**: `0xE04544EE` (MopMechalessSeqStartPreRec) tại 0xE043FBE2,
    `0xE0454406` tại 0xE043FC08.
- Setters MVR param+0: 0xE0452712 (gán 3), 0xE0453910 (gán 0), 0xE0453492 (gán 0),
  0xE040B1A8 (AEWB?) — kèm kiểm `0xE0827750` (trả 2) & các cờ khác.
- ⇒ Đường vào mechaless của Mop nằm ở state `MVR param+0` (không phải property trực
  tiếp); muốn ép có thể patch `MVR param+0`/nhánh IDLEHandler nếu cần.

### 21.3 Kế hoạch test máy cập nhật (thêm biến thể HFR)
1. Baseline: Movie mode 4K/FHD thường → "log state".
2. `--enable 1`: FULL SETUP (outw/outh 3840×2160, idx4) → log state → REC 2–3 s →
   log state; kiểm `SetIns CRM`, `ctx+0x3CC`, `ctx+0x2650`, `StartEncCRM`, `st(+18)`.
3. Nếu `st(+18)=0` (không arm) / không StartEncCRM: thử **HFR FHD 120p**:
   đặt `outw=1920 outh=1080` (FULL SETUP dựng entry 1920×1080: 1952,1096,16,8,1935,1087,
   tail 480,270), rồi chọn **Full HD 119.88p HFR** trong menu Canon → FULL SETUP →
   REC → log state (Cần `crm.mechaless` thử 0 rồi 1).
4. Nếu vẫn không: ép `MVR param+0`/nhánh IDLEHandler mechaless (patch RAM một word)
   hoặc gọi trực tiếp `MVR_StartRecordCRX`/`MVR_StartPreRecordCRX` (Mop) — bước sau.

## 22. Phase 2.8 — MVR param block ở RAM 0x15ACC; Mop IDLEHandler: param+0==6 → mechaless

### 22.1 Địa chỉ block
- Literal tại ROM `0xE07B43A8` = **0x15ACC** ⇒ MVR param block nằm ở **RAM 0x15ACC**;
  getter/setter 0xE07B413C–0xE07B4200 đọc/ghi `*(0x15ACC+off)`.
  - `get_mvr0` = `*(0x15ACC)`; `get_mvr4` = `*(0x15AD0)`; `+8`=0x15AD4; `+C`=0x15AD8;
    `+10`=0x15ADC.
- Setters của +0: 0xE0452712 → **3**; 0xE0453910 → **0**; 0xE0453492 → **0**;
  0xE040B1A8 (sau `0xE040B22C`) → giá trị do hàm đó tính (chưa giải).

### 22.2 IDLEHandler (Mop) switch theo param+0
- 0xE043FB8A: `get_mvr0`; `tbb` (base 0xE043FB96): 0..5 → 0xE04539AE; **6 → 0xE0454542**;
  7 → end; 8 → 0xE0455194.
- 0xE043FBBA: `get_mvr0`; `tbb` (base 0xE043FBC6):
  **6 → 0xE04544EE = `MopMechalessSeqStartPreRec`** (string 0xE04548A4);
  7 → 0xE0470ADE; còn lại → end.
- 0xE043FBF2: tbb (base 0xE043FBF6): 0..3 → 0xE0453C74; 4 → 0xE043FC06; …
  ⇒ **Đặt `*(0x15ACC)=6` trước khi REC sẽ khiến IDLEHandler đi nhánh
  `MopMechalessSeqStartPreRec`** → chuỗi mechaless → `MVR_StartRecordCRX` /
  `MVR_StartPreRecordCRX` → silent/arm raw (§20).

### 22.3 Module v6 / script
- Probe dump thêm `mvrparam@15ACC: +0..+10` (QEMU hiện 0).
- Menu mới **"CRM: set MVR param+0 = 6 (mechaless)"** (crm.mvrparam0, mặc định 6);
  FULL SETUP áp dụng nếu `crm.force_mvrparam=1`.
- `prepare_crm_card.sh`: thêm `--mvrparam0`, `--force-mvrparam`.
- Build PASS (audit 24/24); QEMU ro + autotest=15 PASS.

### 22.4 Lưu ý timing
- Mop có thể ghi đè param+0 trong lúc chuyển state (setter 3/0 ở 0xE0452712/3910/3492).
  Vì vậy: đặt param+0=6 **ngay trước khi bấm REC** (dùng menu action), rồi "log state"
  sau REC để xem `mvrparam +0` còn 6 không & có `MopMechalessSeq*`/`SetIns CRM` không.
  Nếu bị ghi đè → plan C: patch nhánh tbb/IDLEHandler hoặc patch setter.

## 23. Phase 2.9 — GuiParam 0x13F = công tắc mechaless; patch 1 word 0xE07CFC0C

### 23.1 Chuỗi quyết định `MVR param+0` trong `0xE040B22C`
- `0xE07CFC0C()` = `GuiParam(0x13F) != 0`; `0xE07CFC1E()` = `GuiParam(0) == 61 (0x3D)`;
  `0xE07CFC32()` = OR của hai hàm trên.
- `0xE040B22C` (gọi từ `0xE040B18C` → `set_mvr0` 0xE07B4142) trả về:
  | điều kiện | param+0 |
  |---|---|
  | mvr4 ∉ {0,1} | giữ nguyên |
  | GuiParam 0x12F != 0 | **2** |
  | GuiParam 0x116 == 1 && 0xE0827750 != 3 | **8** |
  | 0xE07B4386 == 1 ‖ 0xE07D0088 != 0 | **3** |
  | r5 == 51 && 0xE09444DE != 0 | **4** |
  | GuiParam 0xDB == 1 && 0xE09444DE == 0 | **5** |
  | 0xE07CFC1E != 0 | **7** |
  | **0xE07CFC0C != 0** | **6 = MECHALESS** |
  | còn lại: 0xE08251FC==1 ‖ 0xE09444DE==1 | 1, else 0 |
- ⇒ **`GuiParam(0x13F) != 0` ⇒ 0xE07CFC0C=1 ⇒ param+0=6 ⇒ Mop IDLEHandler →
  `MopMechalessSeqStartPreRec` (0xE04544EE) → `MVR_StartRecordCRX/StartPreRecordCRX`
  → ImgSche silent/seamless start → arm raw 0xE0A9E032 → `[ctrl+0x18]=1` → raw worker
  0xE0A9E706 → `StartEncCRM`.**
- QEMU: `GuiParam 13F=0 0=0 12F=0 116=0 DB=0` ⇒ param+0=0 (không mechaless).

### 23.2 Plan C: patch 1 word `0xE07CFC0C`
- Stock word tại 0xE07CFC0C = **`0xF240B510`** (bytes `10 b5 40 f2` = push {r4,lr};
  movw r0,#0x13f).
- Patch = **`0x47702001`** (`01 20 70 47` = movs r0,#1; bx lr) ⇒ hàm luôn trả 1.
- Module v7:
  - config `crm.mech_patch` (FULL SETUP áp dụng patch nếu =1);
  - menu **"CRM: apply mechaless patch (0xE07CFC0C -> 1)"** / **"revert"**;
  - `crm.autotest` bit 16 = apply → verify → revert;
  - probe in thêm `GuiParam: 13F/0/12F/116/DB`, `word@E07CFC0C`, ghi chú patch.
  - `prepare_crm_card.sh --mech-patch 1`.
- **QEMU autotest=31 PASS**: `GuiParam: 13F(mechaless)=0 ... word@E07CFC0C=0xF240B510`;
  `applied: 0xF240B510 -> 0x47702001 (readback 0x47702001); reverted: word=0xF240B510
  (stock OK)`; các assert cũ (table/idx/m658/rawflag/row) PASS; không crash; ro PASS.
  (Lần đầu dùng word sai thứ tự byte 0x40F210B5 → stock-check báo mismatch, xác nhận
  stock-check hoạt động.)
- Lưu ý: 0xE07CFC0C là **công tắc mechaless Canon** (GuiParam 0x13F do MPU/GUI set);
  patch này thay thế việc đoán/ép `param+0=6` thủ công, nhưng vẫn cần 0xE040B18C được
  gọi (lúc chuyển chế độ/record) — nếu param+0 không thành 6 thì ép trực tiếp
  `*(0x15ACC)=6` như §22.

### 23.3 Thứ tự test máy (chốt)
1. `--enable 0`: Movie mode → "log state": xem `GuiParam 13F`, prop 0x17 thật, row.
2. `--enable 1`: FULL SETUP → log state → REC 2–3 s → log state; kiểm `SetIns CRM`,
   `ctx+0x3CC`, `ctx+0x2650`, `StartEncCRM`, `st(+18)`, `mvrparam +0`.
3. Nếu `st(+18)=0`/không mechaless: `--mech-patch 1` → FULL SETUP (patch on) → REC →
   log state; kỳ vọng `mvrparam +0=6`, Mop mechaless, `st(+18)=1`, `StartEncCRM`.
   Sau test: "revert mechaless patch" (hoặc reboot).
4. Nếu vẫn không: kết hợp `--force-mvrparam 1` (ép trực tiếp 0x15ACC=6), thử HFR FHD120
   (`--outw 1920 --outh 1080`), rồi mới patch sâu hơn (Mop/ImgSche).

## 24. Phase 2.10 — ai gọi `0xE040B18C` (tính MVR param+0): callback đăng ký lúc init

- `0xE040B18C` **không có caller BL/B.W nào** (quét raw Thumb BL toàn ROM) và không
  có literal trỏ trực tiếp; nhưng tìm thấy **pointer `0xE040B18D` (có thumb bit) tại
  ROM `0xE040B370`**.
- `0xE040B200` (được gọi lúc **init** từ `0xE0407DC2`, chuỗi init 0xE0407Dxx):
  - log + `ldr r0,[0xE040B370]` (=0xE040B18D) → `bl 0xE0AEA906` → `bl 0xE0AEA864`;
  - `0xE0AEA864` = **đăng ký callback vào danh sách chung**: cấp node 32 B (0xE082A128),
    `node[0]=callback`, `node[4]=arg`, `node[24]=r2`, `node[28]=...`, chèn vào list
    tại `*(0xE0AEAB54)+8` (có semaphore 0xE083EC78/0xE083ED62). `0xE0AEA906` = wrapper
    register(callback, arg=0, r2=0, r3=0).
  - `0xE040B188` (pointer tại 0xE07BBEEA) = stub phụ; `0xE0AEA8F0` gọi 0xE0AEA75C /
    0xE0AEAF78 (notify/dispatch gần đó).
- Các caller khác của 0xE0AEA906: 0xE0409FB0, 0xE064B7CA, 0xE0887D68, 0xE0A24FFC,
  0xE0A9A2A6, 0xE0AEDBC6, 0xE0B1A432 → dịch vụ callback/listener dùng chung.
- ⇒ **0xE040B18C là callback được đăng ký lúc init** để tính lại MVR param+0 (theo
  GuiParam 0x13F/0/sensor...); nó chạy khi list callback đó được notify. Với patch
  `0xE07CFC0C -> 1`, mỗi lần callback chạy sẽ cho param+0=6 (mechaless).
  Nếu callback không chạy trước REC → param+0 vẫn 0 → dùng action ép
  `*(0x15ACC)=6` (§22) làm dự phòng.
- QEMU: `mvrparam +0=0` (callback chưa set hoặc GuiParam 0x13F=0); probe đã in
  `GuiParam 13F/0/12F/116/DB`, `word@E07CFC0C`, `mvrparam +0..+10`.
- Build + QEMU tests (ro; autotest=31 gồm patch apply/revert) PASS. Chưa test máy
  (thẻ SD chưa cắm).

## 25. Phase 2.11 — callback `0xE040B18C` thuộc broker `WindowSystem::CtrlMan.c`

- Vùng 0xE0AEAxxx = `WindowSystem::CtrlMan.c` (string 0xE0AEAB58; "Already/Not create
  TopController/BottomController"; cạnh MovieLog/LV Log 0xE0AEA1xx–0xE0AEA6xx).
- Broker:
  - `0xE0AEA864` = **register**: cấp node 32 B (0xE082A128), `node[0]=cb`, `node[4]=arg`,
    `node[24]=r2`, chèn vào list tại `*(0xE0AEAB54)+8` (sem 0xE083EC78/ED62);
    `0xE0AEA906` = wrapper register(cb, 0, 0, 0).
  - `0xE0AEAF78` = **invoke 1 node**: `ldrd r4,r0,[node]; blx r4` (gọi cb với arg),
    có bảng nesting [0xE0AEAB70] + depth [0xE0AEAB54+0x34].
  - `0xE0AEA7FC` = **flush**: duyệt list, invoke từng node (0xE0AEAF78), giải phóng
    (0xE082A1D0) & cập nhật list; không có BL caller (gọi qua pointer/task).
  - `0xE0AEAC9A` = remove/invoke (gọi từ 0xE082BFCE, 0xE082C00C, 0xE0A44C58).
- ⇒ `0xE040B18C` là **controller callback** đăng ký qua broker này (đăng ký lúc init
  bởi 0xE040B200); nó được gọi khi CtrlMan flush (GUI/task). Với patch 0xE07CFC0C,
  mỗi lần flush → `MVR param+0=6`. Trên máy: probe in `mvrparam +0`; nếu patch on mà
  +0 vẫn 0 → ép `*(0x15ACC)=6` (§22) hoặc patch trực tiếp `0xE040B1A4` (xem dưới).
- **Patch dự phòng (chưa đưa vào module)**: tại `0xE040B1A4` (`bl 0xE040B22C`), thay
  word bằng `movs r0,#6; nop` (0xBF002006) để `bl 0xE07B4142` (0xE040B1A8) luôn nhận
  r0=6 → set_mvr0(6) khi callback chạy, bất kể GuiParam. (Cần verify word stock tại
  0xE040B1A4 trước khi dùng.)
- Build + QEMU tests PASS; thẻ SD vẫn chưa cắm.

## 26. Phase 2.12 — patch dự phòng trực tiếp `set_mvr0(6)` tại 0xE040B1A4

- Tại `0xE040B18C`: `bl 0xE040B22C` (0xE040B1A4) tính giá trị → `bl 0xE07B4142`
  (0xE040B1A8) = `set_mvr0(r0)`.
- Stock words (kiểm bằng hexdump ROM):
  - 0xE040B1A4 = **0xF842F000** (bytes `00 f0 42 f8` = bl 0xE040B22C)
  - 0xE040B1A8 = 0xFFCBF3A8 (bl 0xE07B4142 — không đổi)
- Patch: 0xE040B1A4 → **0xBF002006** (bytes `06 20 00 bf` = `movs r0,#6; nop`)
  ⇒ `bl set_mvr0` luôn nhận r0=6 ⇒ **param+0=6 bất kể GuiParam 0x13F / 0xE07CFC0C**;
  chỉ cần callback `0xE040B18C` chạy (CtrlMan flush §25).
- Module v8:
  - config `crm.mvr0_patch` (FULL SETUP áp dụng nếu =1);
  - menu **"CRM: apply mvr0=6 patch (0xE040B1A4)"** / **"revert mvr0=6 patch"**;
  - `crm.autotest` bit 32; probe in `word@E040B1A4` + note patch;
  - `prepare_crm_card.sh --mvr0-patch 1`.
- **QEMU autotest=63 PASS**: `mvr0 patch: applied: 0xF842F000 -> 0xBF002006 (readback
  0xBF002006); reverted: word=0xF842F000 (stock OK)`; mech patch vẫn OK; các assert cũ
  PASS; ro PASS; build PASS (audit 24/24).
- Thứ tự dùng trên máy: (1) không patch (property/force row + rawflag) → (2)
  `crm.mech_patch=1` (GuiParam 13F) → (3) `crm.mvr0_patch=1` (mạnh hơn, trực tiếp) →
  (4) ép `*(0x15ACC)=6` ngay trước REC. Luôn kiểm `mvrparam +0` trong log sau REC.

## 27. Phase 2.14 — layout CRM param builder `0xE0537840` (nhánh CRM 0xE05379D4); w6/w7

- `r5 = ctx+0x2000` ⇒ rawmovie block `ctx+0x2650` = r5+0x650:
  `+0x650 totalW, +0x654 totalH, +0x658 cropL, +0x65C cropT, +0x660 cropR,
  +0x664 cropB, +0x668 w6, +0x66C w7`.
- Nhánh CRM (r4 = param 0xFC):
  - `r4+0x34 = cropR-cropL+1` (outW), `r4+0x3C = cropB-cropT+1` (outH);
  - `r4+0x44 = totalW`, `r4+0x4C = totalH`;
  - `r4+0xAC = cropL`, `+0xB0 = cropT`, `+0xB4 = cropR`, `+0xB8 = cropB`;
  - **`r4+0x58 = w6`, `r4+0x5C = w7`**;
  - `r4+0x50 = 160`, `r4+0x54 = 120` (hằng số, có thể thumbnail);
  - `r4+0xD4 = 3`; `r4+0xC8 = (ctx+0x2678 != 0) ? 0 : 1`; `+0x28..+0x48` = 0;
  - `+0xBC..` lấy từ bản copy row tại `ctx+0x2374..`.
- `CRXW_SetupMovieInfo` (0xE069972A): copy 0xFC param → `CRXWwork+0x4818`
  (0xE086C580), log `Video Info %d %d %d %d %d %d %d %d %d` (0xE0699AF4).
- `w6/w7`: mặc định 8K → 2048×1080 = outW/4, outH/4 (khớp giả thuyết /4); consumer
  của param+0x58/+0x5C chưa lần ra trong CRXW (có thể EDW/size allocation).
- Thêm config **`crm.tail6` / `crm.tail7`** (-1 = out/4; >=0 ghi đè) +
  `prepare_crm_card.sh --tail6/--tail7` để thử w6/w7 trên máy nếu gặp lỗi
  buffer/EDW/CRX. QEMU ro + autotest=63 vẫn PASS; build PASS (audit 24/24).

## 28. Camera test #1 (2026-12-16 20:30) — vào được CRM thật, nghẽn ở cấp phát Bayer/IBusMem; sửa lớn: MopMechaless = RAW Burst stills

### 28.1 Kết quả test máy #1 (card log `CRM.LOG`, `CRDM93.LOG`, `CRASH93.LOG`)
Baseline (Movie 4K 25p, MP4):
- `PROP_MOVIE_CONTROL_PARAM`: fps/filefps=2500, MovieSize=5, Gop=3, Container=1 (MP4),
  Quality=0, FrameField=0, Chroma=1, BitDepth=8, rawidx=5. `prop 0x17` (208B) chỉ có 1
  entry 8K `8224 4336 16 8 8207 4327`, tail 2048/1080 → R8 **không có sẵn entry CRM**.
  `prop 0x12` = 6192 4120…; `PROP_MECHALESS` đọc được len=4 value=0; GuiParam 13F=0,
  GuiParam 0=3; 2 patch word stock (`0xF240B510`, `0xF842F000`).
- LvEncode: `ctrl=0x014FABA4`, rawflag(+6C)=**0x02** (bit1, không phải 0x00 như QEMU),
  st(+8)=1, **st(+18)=0**, st(+1C)=1; mvrparam+0=0, m560=0, m658=0.

Các action đã chạy:
- **prop 0x17 ghi OK** (`ack=1`): mgr+0x780 = 3872 2176 16 8 3855 2167, tail 960/540, idx=4.
- **prop 0x800000CC ghi bị MovieRecorder revert ngay**: readback vẫn Container=1/BitDepth=8/
  rawidx=5; `movctl copy mgr+39C` vẫn cũ. ⇒ prop này vô dụng; **force_row RAM là lever
  hiệu quả**: row `kind=03(CRM) bpp=0C`, idx=4. rawflag 0x02→0x03.
- **REC (4K 25p)** → `CRDM93.LOG`:
  `Mop BeginMovieRecSequence` → `MVR_StartRecord(Main,Proxy)` → **`SetIns CRM %d %d %d`**
  → `CrxInfo %d %d` → `mvrRecStart(1)` → `AllocStream/Writer/Streaming/CVrm/Rec…`
  → **`mvrRecStart CRM`** → **`EDW Create`** → `CreateBinarySemaphore` → `AllocCvram In`
  → `Bayer:Num=6 Size=0x16D4DE0` → **`Not Assignd Memory(%d,%d)` ×6** +
  `IBusMem %d(%d,%d)Current/MovieDriverWrapper/Prima/EncDrv` ×6 →
  `ENCDRWRAP_StartupEncoder` → **CRASH** `ASSERT: nullptr at Prima::SensorDriverState.c:2858,
  INT-10h e0c68973` (cùng assert với CRASH90–92 cũ; `mv=1 fps=25` lần này).
- Không có `CRXW`/`CanonCRM`, **không có file `.CRM`**, không có `MopMechaless*`
  (mvrparam+0=0), st(+18)=0.

### 28.2 SỬA LỚN — `MopMechaless` là **RAW Burst Mode (ảnh tĩnh, pre-shoot SW1/SW2)**, KHÔNG phải CRM movie
- Strings quanh `0xE04547D0..0xE0454A00`: `Mop Mechaless Begin() - PreRec mode ON`,
  `Mop mechalessBeforePostRec()`, `Mop mechalessStartPostRec()`,
  `Mop mechaLessPreRecStartCallback()`, `MopMechalessSeqStartPreRec`,
  `MOP Retry - SW1[%d]SW2[%d]`, `MopMechalessSeqRetry`,
  `Mop mechalessStopPreRec()`, `Mop _action_E2_S1(sw2) - Postrec stop comp`.
- `prop 0x12 mechaless define = 6192×4120` = cảm biến **ảnh tĩnh 3:2 24MP**, không phải movie.
- ⇒ Chuỗi `MVR param+0=6 → MopMechalessSeqStartPreRec → MVR_StartRecordCRX` là đường
  **RAW Burst stills** (bấm nửa cò SW1 pre-buffer, SW2 ghi burst). **Không dùng cho CRM.**
  - 2 patch `0xE07CFC0C`/`0xE040B1A4` và config `crm.mvrparam0/force_mvrparam/mech_patch/
    mvr0_patch` + `crm.mechaless` chỉ có nghĩa cho đường stills; đã bỏ khỏi FULL SETUP,
    đổi tên menu thành `RAW Burst: ...` (vẫn giữ action riêng để thí nghiệm burst).
  - Card đã chuẩn bị ở lượt trước với `--mech-patch 1 --mvr0-patch 1` là **SAI** —
    không dùng; khi cắm lại thẻ phải bỏ 2 patch đó.
- Hệ quả cho CRM: đường đúng là **REC thường** (không mechaless): `Mop BeginMovieRecSequence`
  → `MVR_StartRecord` → `SetIns CRM` (đã chứng minh chạy thật). Phần "arm/raw"
  (`0xE0A9E032` từ ImgSche `0xE0CA1262`) cần xem lại xem có thuộc silent/seamless
  (burst) hay cũng dùng cho CRM movie (`lv_rawmovie`/`StartEncCRM`).

### 28.3 Nghẽn thật: EDW xin 6 buffer Bayer qua IBusMem nhưng không được cấp
- EDW `AllocCvram` (`0xE05AED38`, nhánh CRM tại `0xE05AEEAE`): gọi
  `IBusMem_Alloc(id=12, size=0x16D4DE0, align=0x100, owner="Current/MovieDriverWrapper/
  Prima/EncDrv")` 6 lần (`Num=[edwstate+0x2c]=6`, `Size=[edwstate+0x30]=0x16D4DE0`).
  - Nhánh non-CRM dùng id **10**, size **0x2A937E0** (44,644,320) / **0x2F3D60** (3,095,904).
  - Nhánh CRM dùng id **12**, size **0x16D4DE0 = 23,940,576 B** (~22.8 MB/buffer) cho cả
    +0x30/+0x34 ⇒ 6 buffer = **143,643,456 B (~137 MB)**.
- `IBusMem_Alloc` (`0xE0771168` → `0xE076EB66`): lấy object theo id (`0xE076EA64`, bảng
  object tại manager+0x138+), kiểm tra `base = [obj+0x10]`; **base == 0 → in
  `Not Assignd Memory(%d,%d)` + `IBusMem %d(%d,%d)%s`**. ⇒ object id 12 **chưa được assign
  base** (không phải tràn tạm thời).
- Bảng kích thước pool (`0xE076F720`, `MovieDS::MovRecResource.c`): id→size:
  0=4.01MB (0x402980), 3=106.58MB, 4=482.38MB, 5=155.17MB, 10=26MB (0x1A00000),
  11=0, **12=30.15MB (0x1E25832)**, 16=1MB (0x100000), 17=0, 24=0; id khác → 0.
  `0xE0770120` (PCrwAlloc Writer) dùng `table(12)` để cấp "Writer" từ region `[mgr+0x44]`.
  ⇒ R8 chỉ dành **30.15MB** cho id 12, trong khi CRM cần 6×22.8MB=137MB; hơn nữa base
  object 12 = 0 lúc EDW xin ⇒ IBusMem path cho CRM chưa được khởi tạo/assign trong mode
  MP4 thường.
- Tài nguyên `MovieDS::MovRecResource.c`: CVrmWork, RecWork, StreamBuffer, WriterWork,
  **RawEncBuffer**, StreamingWork, JpegBuffer; `MRRSC_Initialize` (`0xE076F32C`, manager
  0x1A0 B, sem "MRRSCSync"), `AllocCVrmCBR` (0xE076F68C), `AllocWriterCBR`, `AllocRecCBR`,
  `AllocStreamCBR`, `AllocStreamingCBR`, `MRRSC_Startup` (`0xE0770B2E`) — được mvrRecStart
  gọi tại `0xE053B73E` với **r5=0**; r5=1/3/4 đi nhánh khác (burst/khác).
- Crash `Prima::SensorDriverState.c:2858` (`0xE0C6896E`, assert `[state+8]==0`, INT-10h)
  xảy ra sau `ENCDRWRAP_StartupEncoder` — nghi do encoder/sensor start thất bại sau khi
  6 buffer Bayer = NULL.

### 28.4 Việc cần đào tiếp (trước khi test máy lần 2)
1. **Ai assign base cho IBusMem object 12 (và bằng size nào)**: tìm nơi ghi `[obj+0x10]`
   (có thể trong MRRSC init/`AllocCvram` setup/`IBusMem_Assign` hay `ExtractWorkIbusAddr`),
   xem vì sao base=0 trong mode thường; có gate nào phụ thuộc MovieSize/Container/quality
   (RAW movie memory plan) bị bỏ qua không.
2. **Kích thước**: nếu assign được pool 12 với 30.15MB thì cũng không đủ 6×22.8MB —
   kiểm tra xem `table(12)=0x1E25832` có phải literal cần patch (tăng lên ≥137MB) và
   vùng nhớ lấy từ đâu (`[mgr+0x44]`, tổng pool) có đủ không; hoặc có pool/nhánh khác
   cho CRM movie (RawEncBuffer?) không.
3. **Bayer/arm**: xác nhận lại đường feed Bayer cho CRM movie: `LvEncodeController`
   raw worker (`0xE0A9E706`) + `MVR_GetInputBufferCRM`/`StartEncCRM` có phải của CRM movie
   hay của RAW Burst; `0xE0A9E032` (arm) chỉ gọi từ ImgSche `0xE0CA1262` (nhánh nào).
4. Chỉ sau khi có cách cấp/assign Bayer memory mới test lại máy (bản thẻ **không** dùng
   mech/mvr0 patch); nếu không, mọi lần REC sẽ lặp lại `Not Assignd Memory` + crash.

### 28.5 Bài học từ camera #1
- Prop-based là đủ để mở SetIns CRM/mvrRecStart CRM/EDW Create (không cần patch ROM cho
  MVR), nhưng **memory plan/IBusMem là gate riêng** của mode raw — chưa từng được cấp
  trong mode MP4 thường (giống nhận định "nhiều lớp" khi so với lumix-s9-mod).
- Test lần 2 phải kèm đọc `CRDMxx.LOG` (DM log tự ghi khi crash ở root thẻ) — có đủ chuỗi
  tiến trình để chẩn đoán.

## 29. Phase 2.15 — truy tiếp memory: IBusMem id 12 = CVrm pool (slot +0x158); CodecMgr Bayer path; MRRSC r5 modes

### 29.1 IBusMem object ↔ slot mapping (`*(0xE076EE60)` = MRRSC manager)
`0xE076EA64(id)` (TBB) → trả object pointer trong bảng `mgr+0x138..0x18c`:
| id | slot | id | slot | id | slot |
|---|---|---|---|---|---|
| 1,2 | +0x138 | 3,4 | +0x144 | 5 | +0x13c |
| 6 | +0x140 | 8 | +0x148 | 9 | +0x14c |
| **10** | **+0x150** | **11** | **+0x154** | **12** | **+0x158** |
| 16 | +0x168 | 17 | +0x16c | 18 | +0x170 |
| 19 | +0x174 | 20 | +0x178 | 21 | +0x17c |
| 22,23 | +0x180 | 26 | +0x188 | 27 | +0x18c |
| 0,7,13–15,24,25 | invalid (log + return 0) | | | | |

- Object = **CPool** tạo bởi `0xE076EB1C` (log `CPool : CA(0x%08x) IA(0x%llx) Size(%d) ...`);
  `IBusMem_Alloc` (0xE076EB66) đọc `[obj+0x10]` (= IA/base); =0 → `Not Assignd Memory`.
- Slot +0x150/+0x154/+0x158 (id 10/11/12) được giải phóng trong `0xE07715B6` (cùng các
  function free CVrm: `0xE0771028` "CVrmCpuMem %d %d (%x)", `0xE077106C` "CVrmStrmCpuMem",
  `0xE0771382`/`0xE0771550`). ⇒ **id 10/11/12 = nhóm pool CVrm (Cvram)**; **id 12 = pool
  CVrm mà EDW dùng cho Bayer** (6 × 0x16D4DE0).
- **Không tìm thấy store nào set `[mgr+0x158]` trong vùng MRRSC** (0xE076E000–0xE0772000)
  — object id 12 được tạo/assign ở nơi khác (chưa lần ra; nhiều khả năng từ phía
  MVR/EDW/CodecMgr ở mode raw).

### 29.2 MRRSC_Startup (0xE0770B2E) theo r5 — không có nhánh nào tạo CVrm id 12
- r5=0 (đường mvrRecStart gọi tại 0xE053B73E): `0xE076FF58` + `0xE0770120`
  (PCrwAlloc Writer; size table id 12 = 30.15MB, id 10 = 26MB, id 11 = 0) + `0xE07704A0`.
- r5=1: `0xE0770268` = Writer RB (size cố định 0x480000/0xA00000…);
  r5=3: `0xE0770854`+`0xE07708E8` = CVrmWork RB / RecWork RB / Stream RB;
  r5=4: nhánh khác. Không nhánh nào cấp 6×22.8MB Bayer.
- ⇒ Pool id 12 (Writer? hay CVrm?) còn mơ hồ giữa 2 cách đánh số: `0xE076F720(12)` (bảng
  size) vs `IBusMem id 12` (slot +0x158). Cần đối chiếu thêm; nhiều khả năng CPool id 12
  cho CVrm không được tạo trong đường MP4 thường.

### 29.3 Có 2 đường cấp Bayer
1. **EDW** (`0xE05B0806`): log `AllocCvram In %d %d` + `Bayer:Num=%d Size=%#x`
   (Num=6, Size=0x16D4DE0) → `0xE05AED38` → `IBusMem_Alloc(id=12)` ×6 → **đây là đường
   đã chạy trong test #1 và fail**.
2. **CodecMgr/Orca** (`0xE0903824`, `MovieDS::CodecMgr.c` 0xE0904170): log
   `Bayer:Num=%d` (Num=6), cấp 6 descriptor 48B (`0x30`) tại `[obj+0xbe0]`, gọi
   `CODECMGR_AllocBayer %d` (0xE0904644) / `CODECMGR_AllocBayer Cannot Allocated`
   (0xE090465C) → `Bayer %llx %llx [%d]`. **Chưa chạy** trong test #1 (không có log
   `CODECMGR_AllocBayer`/`Bayer:Num` không-Size).
- MVR có "Cvram manager" trong vùng 0xE053Exxx: strings `Cvram (Addr = %#x) (fn = %d /
  lvfn = %lld)`, `Cvram:TC[...]`, `Cvram In/Out` (0xE0540185/0xE05412CC), `CvramImg`,
  `CvramParam`; EDW có `Cvram In %d %d` / `CvramImg %d %d` / `CvramParam %d %d` /
  `Cvram Out` (0xE05AE601..). Các string này nằm trong vùng data/format, không tìm thấy
  ADR/literal ref trực tiếp (có thể bảng format gián tiếp) — cần đào tiếp.

### 29.4 Hướng đào tiếp (ưu tiên)
1. **Ai tạo/assign slot +0x158 (CVrm id 12)**: tìm store vào `mgr+0x158` toàn ROM
   (không chỉ MRRSC); tìm hàm tạo CPool với tên CVrm/Cvram (có thể trong 0xE090xxxx
   CodecMgr hoặc 0xE05Axxxx EDW) → xem gate nào (raw mode plan / Cvram) bị thiếu.
2. **Cvram manager của MVR (0xE053Exxx)**: xem MVR có cấp Cvram (Addr/fn/lvfn) cho EDW
   khi row kind=CRM không, và vì sao không được cấp trong REC test #1 (có thể vì MVR
   quyết định "raw movie" dựa trên biến khác ngoài row kind, hoặc cần `MVR_GetInputBufferCRM`
   từ LvEncode/raw loop trước).
3. **LvEncode raw loop (`0xE0A9E706`)**: xác nhận nó có phải đường feed Bayer cho CRM
   movie (lv_rawmovie/StartEncCRM) & arm `0xE0A9E032` (ImgSche `0xE0CA1262`) có thuộc
   silent/seamless (burst) hay movie raw.
4. Nếu xác định được CPool/assign cho id 12: thử patch **bảng size** (`0xE076FB18` =
   `0x1E25832` 30.15MB → ≥ 0x9000000 ~144MB) hoặc gọi hàm tạo CPool trước REC; sau đó
   test máy lần 2 (bản thẻ **không** mech/mvr0 patch).

## 30. Phase 2.16 — CPool creation & id 10/11/12 (tiếp §29)

- **Tất cả 37 call site của CPool ctor `0xE076EB1C` đều nằm trong MRRSC**
  (0xE076F800–0xE0770B16); không module nào khác tạo CPool.
- Các CPool được tạo trong REC test #1 (theo `CRDM93.LOG`): Stream, Writer, Writer
  Store, Streaming, CVrmWork (×(2 CPool)), RecWork (×3) — **không có CPool nào cho
  Bayer/CVrm-Cpu**; cũng không có `Bayer`/`CODECMGR_AllocBayer` từ CodecMgr.
- `0xE076EA64(id)` (get CPool) được gọi ở 18 chỗ: 13 chỗ trong các hàm "show/free
  memory" (0xE076EDBA..0xE076F2AC), 4 chỗ trong wrapper/free (0xE0771030/1074/10C0/
  1176/11FA). Trong show-memory (0xE076F040..0xE076F2C0) có các nhãn:
  CVrmWork, CPU Cache Ch1/Ch2, IBus Ch3, IBus Ch4, IBus Ch5, RecWork, StreamBuffer,
  WriterWork, RawEncBuffer, StreamingWork, JpegBuffer; các id 10/11/12 (slot
  +0x150/+0x154/+0x158) nằm trong cụm RecWork/Stream/IBus Ch4/Ch5 — **đang đối chiếu
  chính xác id→nhãn** (một số store dùng base đã dịch `subs r4,#0x38` nên quét offset
  tuyệt đối bị sót).
- **Không tìm thấy store trực tiếp nào vào `[mgr+0x158]`** trong vùng MRRSC ⇒ object
  id 12 được gán qua đường khác (base dịch / module khác / copy). Đây vẫn là mắt xích
  cần tìm.
- Hướng tiếp: (a) map 37 CPool ctor site → slot bằng cách đọc `ldr r0,[rX,#slot]` ngay
  trước `bl 0xE076EB1C`; (b) tìm "Cvram manager" của MVR (0xE053Exxx: strings
  `Cvram (Addr=...)`, `Cvram:TC`, `Cvram In/Out` — không có ADR/literal ref trực tiếp,
  có thể đi qua bảng format/debug; trace hàm gọi các log đó); (c) xác nhận nhãn id 12
  trong show-memory (RawEncBuffer? IBus Ch5?) để biết đúng loại buffer EDW cần.

## 31. Phase 2.17 — CPool ctor sites không map vào slot +0x150/+0x154/+0x158

- Đã đọc slot-object của 37 CPool ctor site (`ldr r0,[r4,#slot]` ngay trước `bl 0xE076EB1C`):
  các slot dùng: +0x138, +0x13c, +0x108, +0x114, +0x118, +0x11c, +0x120, +0x12c, +0x104,
  +0xfc, +0xf0, +0xe4, +0xd8, +0xdc, +0xf4, +0x90, +0xa4 … **không có +0x150/+0x154/
  +0x158**. Nhiều ctor site dùng base là **record-context** (không phải MRRSC manager
  `*(0x15d64)`), ví dụ 0xE076FBE6.. (offset +0x114/+0x118/+0x11c là của struct khác).
- Quét toàn vùng MRRSC (0xE076E000–0xE0772000) không thấy `str/strd/stm` nào ghi
  mgr+0x150/+0x154/+0x158 (kể cả sau khi trừ base `subs r4,#0x38` → 0x188/0x18c/0x190
  cũng không có). Chỉ có `str +0x194` (0xE0770B72) & `+0x198` (0xE0771240).
- Nhưng ở REC test #1, `get_pool(12)` phải trả non-NULL (nếu NULL, `IBusMem_Alloc` sẽ
  fault ở `ldrd r0,r1,[r4,#16]`; thực tế nó chạy tới `ldrd` và fail vì base=0, log
  `IBusMem 12(...)`). ⇒ object id 12 được set bởi **code ngoài vùng MRRSC** nhận manager
  pointer gián tiếp (qua tham số / helper), hoặc qua hàm API của MRRSC gọi từ MVR/EDW.
- Hướng tiếp: (a) tìm caller của các hàm MRRSC "alloc CVrm/Cvram" (API mà MVR/EDW gọi);
  (b) trace EDW `AllocCvram In %d %d` (0xE05B0806) & `Cvram In/Img/Param/Out`
  (0xE05AE601..): các string này không có ADR/literal ref → nhiều khả năng là **bảng
  format debug** (id→string), cần trace hàm log bằng id; (c) xem `Cvram manager` phía
  MVR (strings 0xE053E4xx) — có thể MVR truyền Cvram (Addr/fn/lvfn) cho EDW qua tham số
  `AllocCvram In`; nếu plan Cvram chưa được MVR tạo do không phải raw mode → cần tìm
  gate tạo plan đó (khả năng cao ở MovieRecorder/Mop "Prepare" hoặc property
  "RAW Movie Size").

## 32. Phase 2.18 — tìm ra "Cvram routing" phía MVR: 0xE053DE9C (multi-plane CRM) & bảng dispatch 0xE1383880

- Range-ADR scan (quét target trong khoảng string) tìm được code tham chiếu các string
  Cvram:
  - **EDW** `Cvram In/Img/Param/Out` (0xE05AE5EC..6B8) ← code 0xE05AE222..0xE05AE424
    (hàm EDW quanh 0xE05AE1xx–0xE05AE4xx).
  - **MVR** `Cvram (Addr=%#x)(fn=%d/lvfn=%lld)`, `Cvram:TC[...]` (0xE053E424..4B8)
    ← code 0xE053E08E..0xE053E25E trong hàm **`0xE053DE9C`**.
  - **CodecMgr** `CODECMGR_AllocBayer/...` (0xE0904630..46A0) ← code 0xE090424C..0xE09045B0.
  - MRRSC `Alloc CVrmWork RB`... ← 0xE0770C0A..0E86.
- **Hàm `0xE053DE9C` (MVR "Cvram routing", multi-plane)**:
  - args: r0 = ctx (r5), r1 = r6 = struct Cvram descriptors (64-bit addr tại [r6+0],
    [r6+8], [r6+16], [r6+24]), r2 = callback.
  - đọc **`[ctx+0x2A8]` kind**: nếu ∈ {2,3} → dùng `[r6+0]`, else `[r6+8]`; so với
    `[ctx+0x2704]/[ctx+0x2708]`; đọc **`[ctx+0x3CC]` codec**:
    - **0xD / 0xF (CRM)** → nhánh 0xE053E052: lấy `[r6+8]` (và `[r6+16]/[r6+24]`) →
      `strd` vào stack, gọi **`0xE05CFD18`** (qua `[ctx+0x267C]`) = "SetCvram" cho
      EDW, rồi `0xE05416F4`...
    - 0xA/0xB (CR3) → nhánh 0xE053E05C; 0x5 (WAVE) → 0xE053E252; default → [r6+0].
  - log "Cvram (Addr=%#x)(fn=%d/lvfn=%lld)" (0xE053E440), "Cvram:TC..." (0xE053E4A5),
    "Cvram:TC[..] 0x.. 0x.. 0x.." (0xE053E4C1).
  - Sibling **`0xE053DE16`** = routing đơn giản (1 plane), cũng gọi 0xE05CFD18.
- **Dispatch**: bảng tại ROM `0xE1383880` gồm cặp {key, handler}:
  `1→0xE053DE17, 3→0xE053DE17, 4→0xE053DE9D, 5→0xE053DE17, 6→0xE053DE17,
  7→0xE053DE17, 8→0xE053DE9D, 9→0xE053DE17, 10→0xE0541549`; bảng kế 0xE13838D8
  {1..10 → 0xE053E83F/0xE053E843/0}. Bảng này không có ADR/literal ref trực tiếp; gần
  đó có các pointer literal: 0xE0537B84→0xE138370C, 0xE0537BA4→0xE1384530,
  0xE05CEA14→0xE13836D8, 0xE05CF984→0xE13836D0, 0xE0901AEC→0xE1383598... (có thể là
  base+offset tới bảng).
- **Trong REC test #1 không có log "Cvram (Addr=...)"** ⇒ nhiều khả năng **Cvram
  routing 0xE053DE9C chưa được gọi** trong đường REC thường (dù row kind=3/SetIns CRM/
  mvrRecStart CRM đã chạy) ⇒ EDW `AllocCvram In` không có plan Cvram → thử cấp Bayer
  qua IBusMem id 12 (chưa assign) → `Not Assignd Memory`.
- Việc tiếp: (1) tìm **dispatcher gọi bảng 0xE1383880** (key 4/8 = multi-plane CRM) —
  trace từ pointer literal 0xE0537B84/0xE05CF984...; (2) xem vì sao đường REC thường
  không gọi Cvram routing (có thể chỉ gọi trong `MVR_StartRecordCRX`/pre-record hoặc
  khi cờ raw-mode được set lúc mode setup); (3) kiểm tra caller của 0xE05CFD18
  (0xE0540FD8, 0xE0539592, 0xE053DE68, test loop 0xE07C...) để lộ trình tự đúng.

## 33. Phase 2.19 — bảng dispatch 0xE13836D0.. (record ops / Cvram routing); ai gọi key 4/8?

- Vùng `0xE13836D0..0xE1383A00` là **một cụm bảng {key u32, handler u32}** (8 byte/entry),
  không phải code; base `0xE13836D0` được load tại `0xE05CF6AA` (literal 0xE05CF984) trong
  hàm vùng 0xE05CF6xx (EDW/MovieDriverWrapper) rồi truyền cùng `event id 0x411a`,
  `handler 0xE05CEEA7` vào `0xE0A29AC8` (dispatcher/op runner chung).
  Các base/subtable khác: 0xE138370C & 0xE1384530 (MVR 0xE05377xx), 0xE13836D8 &
  0xE13836D0 (EDW 0xE05CE730/0xE05CF6AA), 0xE1383598 (CodecMgr 0xE09017B0).
- Các bảng con đã đọc:
  - `0xE1383718`: **{1 → mvrRecStart 0xE053B4D5}** (record op chính) — các entry khác
    0xE1383720..0xE1383768 {1..10, 0}.
  - `0xE1383770`: {0→0xE053C197, 6→0xE053C2CD, 6→0xE053C57D, 3→0xE05414DD,
    5→0xE053C687, 5→0xE05414DD, 6→0xE05414DD, 7→0, 5→0xE053C811, 9→0xE05414DD,
    10→0}.
  - `0xE1383828`: {2→0xE053D595, 2→0xE053DCF1, 3→0xE05414FD, 4→0xE053DCF1,
    5→0xE0541191, 6→0xE0541191, 7→0xE0541191, 8→0, 9→0xE0541191, 10→0xE0541547}.
  - **`0xE1383880`**: {1→0xE053DE17, **4→0xE053DE9D**, 3→0xE053DE17, 5→0xE053DE17,
    6→0xE053DE17, 7→0xE053DE17, **8→0xE053DE9D**, 9→0xE053DE17, 10→0xE0541549}
    → **key 4 & 8 = Cvram routing multi-plane (0xE053DE9C)**.
  - `0xE13838D8`: {4,5,8 → 0xE053E83F}; `0xE1383930`: {4,5,8 → 0xE053E843};
    `0xE1383988`: {4,5,8 → 0xE053E847} (nhóm khởi động/dừng Cvram/RB?).
- Key 1..10 ở đây là **op/record-type/event ID** (không phải codec); cần tìm nơi phát
  op key 4/8 (Cvram routing) — nhiều khả năng nằm trong đường **CRX/pre-record** hoặc
  "raw mode plan" của MVR, không phải `MVR_StartRecord` thường (test #1 không có log
  `Cvram (Addr=...)` ⇒ op này chưa được phát).
- Hướng tiếp: (1) trace `0xE0A29AC8` + event 0x411a / handler 0xE05CEEA7; (2) tìm chỗ
  phát op key 4/8 (bảng 0xE1383880) & điều kiện (có thể là MVR param / ctx flag được
  set lúc prepare raw hoặc trong `MVR_StartRecordCRX`); (3) nếu xác định op: có thể gọi
  trực tiếp Cvram routing `0xE053DE9C(ctx, cvram_struct, cb)` từ module như thí nghiệm
  (cần Cvram buffer/struct phù hợp — xem `Cvram In/Out` EDW 0xE05AE2xx).

## 34. Phase 2.20 — chuỗi "CRM Instance Create" (EDW) → event 0x411A → Cvram routing (MVR) → SetCvram

### 34.1 EDW "CRM Instance Create" & message loop
- Hàm **`0xE05CF556`** (EDW): log **"CRM Instance Create"** (0xE05CF958; cùng vùng với
  "H264 Instance Create" 0xE05CF940), dựng message với các callback `testEDWCRMmvr*`
  (`testEDWCRMmvrAlgsBufferCBR/ErrorInfo/IdentifyDoneCBR/BufferUsageCBR/TransferCBR/
  EncodeCBR` 0xE05CF818..0E05CF8F8), rồi gửi **event/message `0x411A`** qua
  **`0xE0A29AC8`** kèm handler **`0xE05CEEA7`** và table **`0xE13836D0`**
  (`0xE05CF6A8..0xE05CF6C0`).
- **`0xE05CF6C4`** = vòng nhận message của EDW (`[obj+8]` mailbox: `0xE086BB28/BDB4/BDEE`):
  đọc message type `r3=[sp]`; nếu `<9` tbb: **type 0 → `0xE05CF556` (CRM Instance
  Create)**; type 1 → loop; type 3 → `0xE05D04F2`; type 5 → `0xE05CEC4C`; còn lại →
  default/suspicious. (Message type 0 = CRM instance create.)
- Literal pool 0xE05CF96C..80 = các callback `0xE05CF513/4E1/4C5/4B1/491` (EDW callback
  nhỏ) dùng trong message.

### 34.2 SetCvram & EncDrvWrapperRaw
- `0xE053DE9C` (Cvram routing) gọi **`0xE05CFD18(edw, cvram_params)`**:
  - nếu `[edw+4]` ∈ {0,1} → **`0xE05AE4DC`** (EncDrvWrapperRaw: nhóm log `Cvram In %d %d`
    / `CvramImg` / `CvramParam` / `Cvram Out` tại 0xE05AE5EC..6B8);
  - nếu `[edw+4]` ∈ {2,3} → **`0xE05B08FE`** (nhóm `AllocCvram In %d %d` /
    `Bayer:Num=%d Size=%#x` / `TwainBayer` / `FreeCvramImg` 0xE05B0BE8..0C3C).
  - EDW Create của CRM có `[edw+4]=3` (xem §28.3 nhánh CRM `cmp r0,#3` tại 0xE05B0870;
    nhánh non-CRM dùng 0xE05B0828) ⇒ **CRM đi 0xE05B08FE** — đây chính là nơi log
    `AllocCvram In`/`Bayer:Num`/`Not Assignd Memory` trong test #1.
- ⇒ Trình tự đúng dự kiến: EDW nhận message type 0 (**CRM Instance Create 0xE05CF556**)
  → gửi event 0x411A + table 0xE13836D0 → MVR dispatch key **4/8** → **0xE053DE9C
  (Cvram routing)** → `0xE05CFD18` → `0xE05B08FE` (CRM Cvram In) → EncDrvWrapperRaw cấp
  6 Bayer buffer theo Cvram plan đã assign.
- Test #1: EncDrvWrapperRaw **đã** chạy `AllocCvram In/Bayer:Num` nhưng **không có**
  `Cvram (Addr=...)` / `CRM Instance Create` (trong phần log đã đọc) ⇒ chuỗi message
  type 0 → 0x411A → Cvram routing chưa xảy ra (hoặc chưa kịp), nên Cvram base = 0 →
  `Not Assignd Memory`. **Cần đọc lại toàn bộ CRDM93.LOG** (grep "CRM Instance Create",
  "Cvram (", "suspicious event", "H264 Instance") để xác nhận — lần trước grep bị cắt.

### 34.3 Việc tiếp
1. Khi thẻ cắm lại: trích đầy đủ `CRDM93.LOG` (grep các chuỗi trên + thứ tự thời gian)
   để biết message type 0 có được post/gọi không, và Cvram routing có chạy không.
2. Tìm **ai post message type 0 vào EDW mailbox** (sender của 0xE05CF6C4 / nơi ghi
   `[edw+8]` / gọi 0xE086B... send) và **ai phát event 0x411A** (0xE0A29AC8) — xem gate
   nào (raw mode plan / EDW type / thời điểm) bị thiếu trong đường REC thường.
3. Nếu chuỗi này bị bỏ qua vì thứ tự (EncDrv alloc trước khi message loop chạy) → xem
   có thể chờ/đẩy message trước khi REC, hoặc gọi trực tiếp Cvram routing.

## 35. Phase 2.21 — EDW Create (0xE05CF0FE), đường mvrRecStart CRM, và chuỗi message type 0

- **`0xE05CF0FE` = "EDW Create"** (log "EDW Create [%d,..]" tại 0xE05CF35C, dựng semaphore,
  trả edw object). Caller: **mvrRecStart CRM tại 0xE053BBAE** (khi `ctx+0x6d0 == 0`);
  cũng được gọi bởi `0xE05CF556` (CRM Instance Create) và `0xE05CF62E/0xE05CF67A`.
- **Trình tự mvrRecStart CRM (codec 0xD/0xF)**, từ 0xE053BBAC:
  `0xE05CF0FE` (EDW Create) → `0xE05CF03C(edw,7,10)` → `0xE05CEFDE(edw,0)` → (codec ≠ 9)
  → `0xE085B438([r5+24], &val, 4, 0)` → `0xE053AFDC` (tạo writer → ctx+0x680) →
  `0xE0564EFE(writer,...)`/`0xE05652D8` (writer dispatch) …; codec==9 đi nhánh
  0xE053BBCA (`0xE05D0162`/`0xE05D01AA` + callback ctx+0x484).
  - Trong nhánh CRM **không có call trực tiếp tới SetCvram 0xE05CFD18** (caller của nó:
    0xE0539592, 0x053DE68, **0x053E03E (Cvram routing 0xE053DE9C)**, 0x0540FD8, test loop
    0xE07C…, 0x097BF6A/CCF8). ⇒ SetCvram (và Cvram routing) chỉ đến từ đường op/message.
- **EDW message loop 0xE05CF6C4** (mailbox `[edw+8]` qua KerFlag/KerMisc 0xE086BB28/
  BDB4/BDEE): message type (`[sp]`) tbb: **0 → `0xE05CF556` (CRM Instance Create)**;
  1 → loop; 3 → 0xE05D04F2; 5 → 0xE05CEC4C; còn lại → default/"suspicious event".
- **CRM Instance Create 0xE05CF556**: log "CRM Instance Create"; gọi lại `0xE05CF0FE`
  (EDW Create) + `0xE05CF03C`/`0xE05CEFDE`; dựng callbacks `testEDWCRMmvr*`; cuối hàm
  gửi **event 0x411A** qua `0xE0A29AC8` với handler `0xE05CEEA7` & table `0xE13836D0`
  (bảng con 0xE1383880 key 4/8 → Cvram routing `0xE053DE9C`).
- **Chuỗi đầy đủ dự kiến**:
  EDW message type 0 → CRM Instance Create (`0xE05CF556`) → event 0x411A → MVR op key 4/8
  → Cvram routing (`0xE053DE9C`, log "Cvram (Addr=...)") → `0xE05CFD18` SetCvram
  (edw[+4]=3 → `0xE05B08FE`) → EncDrvWrapperRaw nhận Cvram plan → cấp 6 Bayer buffer
  (IBusMem id 12) → `ENCDRWRAP_StartupEncoder`.
- **Test #1**: EncDrvWrapperRaw đã chạy (`AllocCvram In`/`Bayer:Num`/`Not Assignd
  Memory`), nhưng không thấy "CRM Instance Create" & "Cvram (Addr=..." trong phần log
  đã đọc ⇒ **message type 0 chưa được post/xử lý trước khi EncDrv alloc** (hoặc chưa
  kịp). Cần: (a) đọc lại toàn bộ CRDM93 (grep các chuỗi trên, không cắt); (b) tìm nơi
  **post message type 0 vào EDW mailbox [edw+8]** (sender phía MVR/EDW — nhớ rằng nhiều
  hàm EncDrv gọi qua con trỏ/vtable nên BL-scan không thấy); (c) nếu cần, từ module
  **gọi trực tiếp `0xE05CF556`** (CRM Instance Create) hoặc post message type 0 trước khi
  REC để chuỗi 0x411A → Cvram routing chạy.

## 36. Phase 2.22 — EDW Create dispatch theo loại instance; loại 3 = CRM → 0xE05B050C (EncDrvWrapperRaw)

- `0xE05CF0FE` (EDW Create): copy struct caller (0x120 B) vào instance mới; `[inst+4]` =
  **instance type 0..4** (tbb tại 0xE05CF1BA): type 0/1 → 0xE05CF1C4; type 2 →
  0xE05CF1F0; **type 3 → 0xE05CF218**; type 4 → 0xE05CF252.
- **Type 3 (CRM)** tại 0xE05CF218: cấp 0x1CC B → gọi **`0xE05B050C(inst)`** — đây là
  **EncDrvWrapperRaw create/startup cho CRM** (cùng module với `ENCDRWRAP_StartupEncoder`
  0xE05B069E, `AllocCvram` 0xE05B0806, `Bayer:Num` 0xE05B08FE...). ⇒ Giải thích vì sao
  ngay sau "EDW Create" trong test #1 là chuỗi `CreateBinarySemaphore → AllocCvram In →
  Bayer:Num → Not Assignd Memory → ENCDRWRAP_StartupEncoder → crash`: **toàn bộ nằm
  trong EDW Create type 3**.
- Hệ quả: **Cvram plan phải có trước khi EDW Create type 3 chạy** (hoặc EncDrvWrapperRaw
  phải được SetCvram cập nhật trước khi cấp Bayer). Đường SetCvram duy nhất là
  `0xE05CFD18` ← Cvram routing `0xE053DE9C` ← op key 4/8 ← event **0x411A** ← **CRM
  Instance Create 0xE05CF556** (được gọi từ EDW message loop khi nhận message type 0).
  Trong test #1: mvrRecStart CRM thấy `ctx+0x6d0==0` → tự gọi EDW Create (`0xE053BBAE`)
  ⇒ chuỗi message type 0/CRM Instance Create **chưa chạy** ⇒ Cvram base=0 ⇒ fail.
- **Giả thuyết đúng**: trước khi REC, MVR/EDW phải chạy **CRM Instance Create** (message
  type 0 → 0xE05CF556) để tạo EDW instance & gửi 0x411A → Cvram routing → SetCvram;
  khi đó `ctx+0x6d0 != 0` và mvrRecStart CRM sẽ dùng lại instance đã có Cvram plan.
  (hoặc `0xE085B438([ctx+24], &val, 4, 0)` tại 0xE053BC12 — cần xem có phải là post flag/
  message cho EDW không.)
- Việc tiếp: (1) xem `0xE05B050C` để biết nó có gọi Cvram In/Bayer ngay hay đợi lệnh sau;
  (2) tìm sender của EDW message type 0 (hoặc xác nhận `0xE085B438` = gửi message/flag);
  (3) nếu xác định được thứ tự: từ module **gọi CRM Instance Create / post message type 0
  trước khi bấm REC** (thí nghiệm mới) — hoặc gọi Cvram routing trước EDW Create.

## 37. Phase 2.23 — EncDrvWrapperRaw setup & EDW "message" thực chất là KerFlag

- **`0xE05B050C`** (EDW Create type 3 gọi): EncDrvWrapperRaw **setup/mode** — ghi state
  `edw+0x2f000+0xf3c` (`+24=0`, `+28=0x12` hoặc `0x10` nếu `[edw+32]==0`, `+36=[edw+20]`),
  tạo semaphore (`0xE086B848` với tên `"Bayer"` 0xE05B0740) lưu `state+0xe70`, log, rồi
  dispatch theo `state+36` (0xBB5/0x99E/…). **Không phải nơi cấp Bayer**.
- **`0xE05B05C2`**: setup biến thể 2 (fields +8=0,+12=14,+16=0,+20=[edw+20],+24=0,
  +28=13/15,+32=0,+36=[edw+20]); **`0xE05B0638`**: teardown (xóa semaphore 0xE086C384,
  0xE0A2D730).
- **`0xE05B0806` (AllocCvram/Bayer) không có BL caller** → gọi qua con trỏ/vtable;
  tương tự `ENCDRWRAP_StartupEncoder` (0xE05B069E) cũng không có BL caller. Không thể
  truy bằng BL-scan; phải đọc vtable/edw task.
- **`0xE085B438`** = API **gửi message chung**: alloc buffer `r2+16` (0xE08699D4), copy
  payload `r1`, header `{r7=r0 (target/route), r9=r3, r6=r2 (len)}`, gửi qua
  0xE085AD7C tới service. mvrRecStart CRM gọi tại **0xE053BC12** với
  `r0=[ctx+24]`, payload 4B `r7`, r2=4, r3=0 → gửi 1 thông báo 4 byte (chưa rõ đích;
  nhiều khả năng notify Mop/MovieRecorder/EDW).
- **"Message type 0" của EDW loop thực chất là KerFlag** (`SystemIF::KerFlag.c`):
  - 0xE086BB28 = **wait flag** (`r0=flag id, r1=mask=15, r2=0`);
  - 0xE086BDB4 = **clear/mask flag** (gọi 0xE086A30E với `id>>1, ~mask, 4`);
  - 0xE086BDEE = **đọc payload** (0xE0201BA8(id, sp) → lấy word tại `[sp]`);
  - EDW loop 0xE05CF6C4: `r0=[edw+8]` = flag id; wait mask 0xF → clear → read payload
    (`r3=[sp]`) → tbb: 0 = CRM Instance Create, 3 = 0xE05D04F2, 5 = 0xE05CEC4C.
  ⇒ **Sender phải set flag id `[edw+8]` + payload (type 0)**; cần tìm chỗ set flag này
  (có thể là 0xE086A30E-API hoặc wrapper "set flag" — quét callers với flag id lấy từ
  edw/ctx; cũng có thể là 0xE085B438? Không: 0xE085B438 là msg-service khác).
- Việc tiếp: (1) tìm nơi **set KerFlag cho EDW** với payload type 0 (hoặc hàm
  "post/dequeue" của EDW); (2) xem EDW task được tạo ở đâu (task create trong EDW Create
  0xE05CF0FE / 0xE05CF098) để biết ai có handle `[edw+8]`; (3) nếu xác định: thí nghiệm
  từ module set flag/payload type 0 (hoặc gọi trực tiếp CRM Instance Create) trước REC.

## 38. Phase 2.24 — "CRM Instance Create" là TEST HARNESS (MDW_TEST); đường SetCvram production = 0xE07BB066 (từ MVR/LvEncode)

- Vùng 0xE05CF4xx–0xE05CF9xx (EDW) là **test harness**: tên `"MDW_TEST"` (0xE05CF9BC),
  `"menstart"`/`"menstop"`, `"testStartMultiEnc Start"`, callbacks `testEDWCRMmvr*`,
  `"CRM Instance Create"`/`"H264 Instance Create"`. Task create dùng 0xE086BF26; flag
  wait/set của loop là KerFlag. ⇒ Không phải flow production; "message type 0" chỉ
  dùng cho test. (Các §34–§37 về chuỗi message type 0 vẫn đúng về mặt code nhưng là
  test-path, không phải đường production.)
- **Đường production cấp Cvram**: hàm **`0xE07BB066`** (MVR region), caller:
  0xE05315EA, 0xE05FFE62, 0xE07BC050, 0xE07BC5CC, 0xE07BC634, 0xE09E9FF4/0A04A/0A0CE/
  0A264 (Orca/CodecMgr?), **0xE0A9D9D8 (LvEncodeController)**, ...
  - Trong 0xE07BB066: nếu `[ctx+0x267C]` (EDW object) != 0 **và** `0xE07BAEA8(1)!=0`
    → dựng params (0xE05CFCCE) rồi gọi **`0xE05CFD18(edw, params)` = SetCvram**
    (0xE07BB0DE) → EDW `[edw+4]=3` → `0xE05B08FE` (CRM Cvram In) → EncDrvWrapperRaw
    nhận plan.
  - `0xE07BAEA8` = hàm điều kiện trạng thái phức tạp: xét `[mgr+0x10]`/`[+0x138]`/
    `[+0x8e8]`, **ctx kind `[ctx+0x2a8]` so với r0**, `[ctx+0x2458]`... (chưa giải
    hết; là gate "lúc này có cần SetCvram không").
- **Liên hệ test #1**: log không có `Cvram (Addr=...)` ⇒ `0xE07BB066` hoặc không được
  gọi, hoặc gate `0xE07BAEA8(1)`=0, hoặc lúc gọi `[ctx+0x267C]==0` (EDW chưa tạo).
  Đặc biệt: **LvEncodeController (`0xE0A9D9D8` gọi 0xE07BB066)** là nơi cấp Cvram cho
  raw stream — mà test #1 **raw loop chưa chạy** (`st+18=0`, chưa arm; `rawflag` chỉ
  mới set 0x02→0x03). Có thể vì vậy Cvram không được cấp trước khi EDW Create cần.
- **Thí nghiệm tiếp (module)**: thêm action **arm LvEncode raw** (`[ctrl+0x18]=1` hoặc
  gọi `0xE0A9E032`) + set rawflag **trước** khi bấm REC (hoặc trước FULL SETUP), để
  LvEncode raw loop chạy → 0xE0A9D9D8 → 0xE07BB066 → SetCvram → Cvram plan có trước/
  trong khi EDW Create; đồng thời đọc log tìm `Cvram (Addr=`. Nếu SetCvram xảy ra sau
  EDW Create thì cần kiểm tra thứ tự/gọi chủ động.

## 39. Phase 2.25 — thêm action `crm.arm` (LvEncode raw arm st(+18)=1) vào module; build + QEMU PASS

- Theo §38: LvEncodeController (`0xE0A9D9D8`) là nơi gọi `0xE07BB066` → SetCvram
  cho raw stream; test #1 raw loop chưa chạy vì `st(+18)=0` (chưa arm; raw worker gate
  = rawflag bit0 && st(+8) && st(+0x18)).
- Module mới (`crm_exp.c`):
  - `crm.arm` (default **1**): FULL SETUP sau `crm_do_lvraw()` gọi `crm_do_arm()` →
    ghi RAM `[*(0x8E60)+0x18] = 1` (cùng hiệu ứng arm fn `0xE0A9E032`), log
    `arm LvEncodeController raw (st+18=1) ctrl=... st(+18) old -> 1 st(+8)=.. rawflag=..`.
  - Menu mới: **"CRM: arm LvEncode raw (st+18=1)"** (action riêng, tách khỏi FULL SETUP).
  - FULL SETUP đổi tên: `CRM: FULL SETUP (table+movctl+row+lvraw+arm)`; help cập nhật.
  - Autotest bit **64** = set st(+18)=1 (QEMU autotest dùng 127).
  - `prepare_crm_card.sh`: thêm `--arm` (default 1) → `crm.arm` trong cfg.
  - `test_crm_probe.sh`: autotest=127; kiểm tra thêm `st(+18)=1`.
- Build: **PASS** (audit 24/24). QEMU: **PASS** (ro + autotest=127; log:
  `rawflag(+6C)=0x01 st(+8)=1 st(+18)=1`).
- **Thí nghiệm máy lần 2** (khi cắm thẻ, bản sạch bỏ 2 patch RAW Burst):
  1. `./scripts/prepare_crm_card.sh --enable 1 --eject` (mặc định arm=1, không mech patch)
  2. Movie mode 4K 25p MP4 → menu **CRM: FULL SETUP** (log trong CRM.LOG: arm+rawflag+row)
  3. REC → đọc `CRM.LOG`, `CRDM94.LOG`, `CRASH*`:
     - tìm `Cvram (Addr=...)`, `Cvram:TC`, `Cvram In`/`AllocCvram In`, `Bayer:Num`,
       `StartEncCRM`/`RawEncode`, `CRXW`/`CanonCRM`, `ENCDRWRAP_StartupEncoder`;
     - nếu hết `Not Assignd Memory` và có `Bayer` plan → xem có tiến tới `StartEncCRM`,
       writer, `CRXW`/`.CRM` không.
  4. Nếu vẫn `Not Assignd Memory` & vẫn không có `Cvram (Addr=...)`: cần kiểm tra thứ tự
     (SetCvram phải xảy ra trước EDW Create) → phương án: gọi/chờ arm trước (vd. vào
     Movie LV một lúc để raw loop chạy) hoặc từ module gọi trực tiếp `0xE07BB066`
     (cần dựng struct Cvram phù hợp) / `0xE053DE9C`.

## 40. Phase 2.26 — 2 raw worker của LvEncode theo st(+8); thêm `crm.lv_stop` (st+8=0) cho thí nghiệm B

- **Raw worker `0xE0A9E706`** (gate): rawflag bit0 (`[ctrl+0x6C]&1`) phải bật; **`[ctrl+8]==0`**;
  **`[ctrl+24]!=0`**; `[global+0x1c]!=2`; log nhóm `RawEncode ...` (0xE0A9EAxx..), gọi
  0xE07C0968... — đây là worker của trạng thái **st(+8)==0**.
- **Raw worker `0xE0A9E7B4`**: gate rawflag bit0, **`[ctrl+8]!=0`**, `[ctrl+24]!=0`,
  `[global+0x1c]!=2`; log `RawEncode Count...`; gọi `0xE07C0968`... — worker của trạng thái
  **st(+8)!=0** (trạng thái test #1: st(+8)=1).
- **Cvram path `0xE0A9D9D8 → 0xE07BB066`** nằm trong nhánh **`[ctrl+8]==0`** và
  `[ctrl+24]!=0` (0xE0A9D9BC: `ldr r1,[ctrl+8]; cbnz → nhánh "waiting"`; nếu 0 thì build
  params qua 0xE0A9F15E rồi gọi 0xE07BB066). ⇒ Với st(+8)=1 (test #1) đường này không
  chạy; muốn nó chạy phải **st(+8)=0**.
- **`0xE0A9E032`** (arm fn) không chỉ set [ctrl+0x18]: nó là hàm event/timing (push
  {r0..r6,lr}; đọc `[ctrl+0x8]`, `[ctrl+0x18]`, `[ctrl+0x10]` 64-bit, so timestamp;
  bật `[ctrl+0x18]=1` khi đủ điều kiện; log "wait exposure frame"-kiểu). Ta set trực tiếp
  [ctrl+0x18]=1 là xấp xỉ hợp lý.
- **Module mới**: `crm.lv_stop` (default **0**): nếu 1, `crm_do_arm()` (trong FULL SETUP)
  ghi thêm `[ctrl+8]=0` → chọn worker `0xE0A9E706` + đường Cvram routing (thí nghiệm B).
  `prepare_crm_card.sh` thêm `--lv-stop` (default 0).
- Build PASS (audit 24/24); QEMU ro + autotest=127 PASS.
- **Ma trận thí nghiệm máy lần 2** (bản thẻ sạch, không mech patch):
  - **A** (mặc định): `--enable 1` (`crm.arm=1`, `crm.lv_stop=0`): st(+8)=1, st(+18)=1,
    rawflag bit0=1 → worker `0xE0A9E7B4` (nếu rawflag còn sống tới lúc REC) + kiểm tra
    log `RawEncode`, `Cvram`, `Not Assignd`.
  - **B**: `--enable 1 --lv-stop 1`: st(+8)=0, st(+18)=1, rawflag=1 → worker `0xE0A9E706`
    → `0xE0A9D9D8 → 0xE07BB066 → SetCvram` → EDW Cvram plan; log kỳ vọng có
    `Cvram (Addr=...)` / `Cvram:TC` trước khi EDW Create cấp Bayer.
  - (Nếu A/B đều không ra `Cvram (Addr=...)`: cần xem lại thời điểm SetCvram vs EDW Create
    và gate `0xE07BAEA8(1)`/`[ctx+0x267C]`; hướng kế: gọi chủ động `0xE07BB066` từ module.)

## 41. Phase 2.27 — điều kiện gate 0xE07BAEA8 & 0xE07BB066 dùng ctx kind=1; mở rộng probe Cvram/EDW

- **`0xE07BB066(r4)`** (Cvram update, r4 = struct Cvram):
  1. `r6 = 0xE07BAF18(1)` = **tìm ctx có kind==1** (vòng 2 ctx: `[ctx+0x2A8]==1`).
  2. log (r4+8 qword / r4+0) rồi `if (0xE07BAEA8(1))`:
     - nếu `[r4]==0` → bỏ qua; `r6+0x2000`; nếu `[ctx+0x267C]==0` (EDW chưa có) → bỏ qua;
     - dựng 32B params (`0xE05CFCCE(edw, [r4])`), `[sp]=[r4]` → **`0xE05CFD18(edw, sp)` = SetCvram**.
     - ngược lại (`gate=0`): nhánh 0xE07BB0E6 xét codec `[ctx+0x3CC]` (5=WAVE…) → xử lý khác.
- **`0xE07BAEA8(r0)`** (gate): r1 = `[[0xE07BB20C]+0x18]`; r3=[r1+0x10]; r2=[r1+0x138]:
  - nếu r3<=1 → trả 1 khi r2!=0, trả 0 khi r2==0;
  - r2==0 → **trả 1**; r3<=r2 → **trả 1**;
  - r2=[r1+0x8e8]!=0: ctx=[r1+0x30], kind=[ctx+0x2a8]; kind==r0 → 1; (r0==1 && kind==4) → 1;
  - r3=[[r1+0x28]+0x2000+0x458]; ==r0 → 1; r2=[[r1+0x2c]+0x2000+0x458]; ==r0 → 1;
  - (r0==1 && (r3==4 || r2==4)) → 1; còn lại 0.
  ⇒ gate mở khi: count r3<=r2 (hoặc r2==0), hoặc ctx kind==1/4, hoặc sub-state +0x458 ==1/4.
- Lưu ý: `0xE07BB066` lấy **ctx kind=1** (không phải kind=3 CRM); nếu chỉ force row kind=3
  thì cần xem ctx[?]+0x2a8 thực tế là gì — probe đã in kind cho cả 2 ctx.
- **Probe mở rộng** (CRM.LOG): thêm dòng `cvram/edw: edw(+267C)=... +2704=... +2708=...
  +2458=... +2450/2454/244C=...` cho mỗi ctx → lần test tới biết ngay EDW đã tạo chưa
  (`+267C`), state count +0x458, +2704/2708.
- Build PASS 24/24; QEMU ro + autotest=127 PASS.

## 42. Phase 2.28 — Runbook v2 (A/B matrix) + rủi ro arm bị reset khi REC

- Đã viết lại `analysis/CRM_CAMERA_RUNBOOK.md` (v2): hiểu đúng (mechaless=RAW Burst,
  force_row, Cvram/SetCvram, raw workers), 2 thí nghiệm A/B, bảng log cần tìm, cây quyết
  định, failure-mode.
- Rủi ro cần lưu ý: `rawflag`/`st(+18)`/`st(+8)`/row có thể bị **reset khi REC bắt đầu**
  (MVR/ImgSche/LvEncode init lại); nếu sau REC log không có `RawEncode`/`Cvram (Addr=...)`
  dù FULL SETUP log đã đúng → cần arm lại **trong/sau khi REC bắt đầu** (menu/action
  riêng hoặc hook) chứ không chỉ trước REC. Vì vậy runbook ghi rõ: so sánh probe trước
  và sau REC (có `st(+18)`, `rawflag`, `edw(+267C)`).
- Probe CRM.LOG đã thêm dòng `cvram/edw: edw(+267C)/+2704/+2708/+2458/+2450/+2454/+244C`
  cho từng ctx để đọc trạng thái EDW & sub-state.

## 43. Phase 2.29 — thêm watcher task `crm_arm`: tự ghi lại row/rawflag/arm trong lúc REC

- Động cơ: rủi ro state (`row`, `rawflag`, `st(+18)`, `st(+8)`) bị reset khi REC bắt
  đầu → giá trị FULL SETUP đặt trước REC có thể mất. Thêm **watcher task**:
  - menu **"CRM: start REC auto-arm watcher (task)"** → `task_create("crm_arm", 0x1e,
    0x1000, crm_watch_task, 0)` (tạo từ menu action, **không** từ MODULE_INIT —
    tránh race `Prima::SensorDriverState INT-10h` như audiose.c ghi chú).
  - task poll 50 ms; khi `RECORDING`: ghi MVR row kind=`crm.container`, bpp=`crm.bpp`,
    idx=`crm.rawidx`; `rawflag |= 1`; `st(+18)=1`; nếu `crm.lv_stop` → `st(+8)=0`.
    Log `== auto-arm (REC) n=%d ==` kèm `row kind/bpp/idx`, `rawflag`, `st(+8)`,
    `st(+18)` ở lần đầu & mỗi ~1 s (n%20); log `REC ended` khi dừng REC.
  - menu **"CRM: stop REC auto-arm watcher"**; deinit cũng set `crm_watch_run=0`.
  - autotest bit **256** gọi `crm_watch_write()` (QEMU dùng autotest=383).
- Build PASS 24/24; QEMU ro + autotest=383 PASS.
- Runbook v2 đã thêm bước 4b (bật watcher trước REC) + dòng cây quyết định cho
  `auto-arm (REC)`.

## 44. Phase 2.30 — arm tự nhiên trong ImgSche bị chặn bởi state getter 0xE0773E04(1); thêm probe state

- Trong ImgSche job `0xE0CA1262`, đoạn 0xE0CA13E2..0xE0CA13FA:
  ```
  r0 = 0xE0773E04(1)
  if (0xE073103E(r0)) {            // 0xE073103E(x) = (x == 1) ? 1 : 0
      r0:r1 = [r4+0x18] (qword)    // timestamp / exposure-frame
      r0 = 0xE0A9E032(r0, r1)      // <-- arm fn: sets LvEncode ctrl+0x18=1
      [r4+0x40] = r0
  } else {
      [r4+0x40] = 0
  }
  ```
- ⇒ **Arm tự nhiên không phụ thuộc row kind**; nó phụ thuộc giá trị state
  `0xE0773E04(1)` (phải == 1). `0xE0773E04(id)` là getter qua state/table
  (`0xE0773866` → `0xE0845BA2` → `0xE08519EE(10, …)` → `[[...]]`), nhiều khả năng là
  state "raw movie / CRM" của MVR/ImgSche; `0xE073103E` chỉ là so sánh ==1.
- Vì vậy cách brute-force (RAM `st(+18)=1`) là workaround hợp lý; còn "đúng bài" là tìm
  state mà `0xE0773E04(1)` đọc và set nó = 1 (chưa biết state id/key).
- **Probe mới** (trong `crm_dump_status`, chỉ khi `is_movie_mode()` — QEMU LV không gọi):
  ```
  state: 0xE0773E04(0)=0x.. (1)=0x..  armgate 0xE073103E(1)=0/1
  ```
  → lần test máy tới sẽ biết ngay trong Movie mode 4K MP4 thường giá trị `(1)` là gì
  (kỳ vọng 0 → giải thích vì sao không arm), và sau khi force row/CRM nó có đổi không.
- Build PASS 24/24; QEMU ro + autotest=383 PASS (state probe bỏ qua vì QEMU không ở Movie
  mode).

## 45. Phase 2.31 — giải state getter 0xE0773E04(id) & mở rộng probe state-object

- `0xE0773866(id)` (id 0/1): trả **2 con trỏ state** tại `[base+0x60]` (id0) / `[base+0x64]`
  (id1), với `base = *(0xE0773C34) - 0x84` (id khác → assert).
- `0xE0773E04(id)`:
  ```
  if ([*(0xE077408C)+0x14] != 0) return 0;
  p = 0xE0773866(id);                    // state struct ptr
  k = 0xE0845BA2(p, 10);                 // lookup item 10 (kiểu state-object) -> key
  obj = 0xE08519EE(10, k);               // state object (10, key)
  return [obj];                          // word đầu của state object
  ```
  (`0xE0845BA2`/`0xE08519EE`/`0xE08518AE` = hạ tầng StateObject; `0xE0845BA2` tra bảng
  entry theo index 10 rồi trả key; `0xE08519EE(10,key)` trả pointer tới state object →
  đọc word 0.)
- ⇒ Arm tự nhiên trong ImgSche (0xE0CA13E2) chỉ bật khi **state-object (10, key) word0 == 1**
  — đây là "raw movie state" (không phải row kind). Cần tìm ai ghi state object này = 1
  (setter của state (10,key)) để vào raw mode "đúng bài".
- **Probe mở rộng** (chỉ Movie mode): in thêm `stateobj p0=... p1=...` (2 con trỏ state)
  và 8 word đầu `p0[0..7]`, `p1[0..7]` → lần test tới thấy ngay state struct có field raw
  flag/transition không, và so sánh trước/sau force row/CRM.
- Build PASS 24/24; QEMU ro + autotest=383 PASS (state probe chỉ chạy trong Movie mode).

## 46. Phase 2.32 — patch arm-gate 0xE0CA13E8 (bl 0xE073103E → movs r0,#1; nop); thí nghiệm C

- Vì arm tự nhiên bị gate bởi `0xE073103E(0xE0773E04(1))` (chỉ =1 khi state raw),
  thêm patch RAM/MMU (stock-checked):
  - addr **0xE0CA13E8**: `bl 0xE073103E` (word `0xF629F68F`) → `movs r0,#1; nop`
    (word `0xBF002001`) ⇒ ImgSche luôn vào nhánh `0xE0A9E032([r4+0x18])` (arm fn)
    mỗi frame, không phụ thuộc state.
  - Config `crm.arm_gate_patch` (default 0); FULL SETUP áp dụng nếu =1; menu
    "CRM: apply/revert arm-gate patch"; probe in `arm-gate word@E0CA13E8=...` + note;
    autotest bit 512; `prepare_crm_card.sh --arm-gate-patch`; QEMU dùng autotest=895.
  - QEMU xác nhận stock word `0xF629F68F`, apply → `0xBF002001`, revert → stock OK.
- **Sửa thêm**: menu entry "CRM: arm LvEncode raw (st+18=1)" (bị sót từ round 35 do
  anchor sai; `crm_menu_arm` đã tồn tại nhưng chưa có entry — giờ đã thêm).
- Runbook thêm **thí nghiệm C** (`--arm-gate-patch 1`), có thể kết hợp `--lv-stop 1`.
- Build PASS 24/24; QEMU ro + autotest=895 PASS.

## 47. Phase 2.33 — script thu thập log `collect_crm_logs.sh`; StateObject (id=10) chỉ là bảng state chung

- Thêm `scripts/collect_crm_logs.sh [run-name] [volume]`: copy từ thẻ về
  `analysis/runs/<run-name>/`: `ML/LOGS/*.LOG`, `CRDM*.LOG`, `CRASH*.LOG`, `LOG*.LOG`,
  `CRXW*`, `*.CRM/*.CRX` (find maxdepth 3), `crm_exp.cfg`, `MAGIC.CFG`, `R8_150.sym`,
  `run-info.txt` (date/git/card root); in summary: grep các chuỗi khoá trong CRM.LOG &
  CRDM/CRASH/LOG (`Cvram`, `RawEncode`, `StartEncCRM`, `CRXW`, `CanonCRM`, `Not Assignd`,
  `auto-arm`, `state:`, `cvram/edw`, `ASSERT`...), tail CRM.LOG, list `.CRM`, config.
  (Test: `bash -n` OK; chạy khi không có thẻ → báo "card not mounted".)
- StateObject thêm chi tiết: `0xE08518AE(id, key)` tra bảng 16B/entry tại
  `[*(0xE0851A10)+4]` (id = index; entry: {ptr@0, u16@10/12/14, u8@8...});
  `0xE08519EE(id, key)` = wrapper trả pointer/word đầu. `0xE0773E04(id)` dùng
  `0xE08519EE(10, 0xE0845BA2(stateptr,10))` → state (id 10). Việc tìm setter của
  state (10, key) chưa xong (bảng state chung của Canon, không riêng MVR).
- Runbook thêm mục 5b (thu thập log tự động).

## 48. Code review (2026-12-16) — module `crm_exp` + scripts: findings & fixes

Phạm vi: `ml_build_r8_150/modules/crm_exp/crm_exp.c` (thay đổi từ `be5cb4b7`),
`README.rst`, `scripts/prepare_crm_card.sh`, `scripts/test_crm_probe.sh`,
`scripts/collect_crm_logs.sh`.

### Đã sửa (fixed)
1. **Watcher stop race / không stop được** (cũ: `crm_watch_task` tự set
   `crm_watch_run = 1` khi vào task; nếu user bấm stop trước khi task chạy thì task
   reset lại 1 → chạy mãi; `task_create` fail cũng kẹt "already running"):
   - bỏ `run=1` trong task; menu start kiểm `run||alive`, kiểm return của
     `task_create`, set `alive=1` ngay khi start (covers window trước khi task chạy);
   - task tự set `run=0`/`alive=0` khi thoát.
2. **Watcher không tự thoát** (cũ: chạy mãi sau REC → nếu unload module khi task còn
   chạy sẽ nhảy vào code đã unload):
   - tự thoát sau khi REC kết thúc (log `REC ended, watcher exits`), hoặc ~120 s
     không có REC; `crm_mod_deinit` chờ tối đa ~500 ms (`crm_watch_alive`) trước khi
     trả về.
3. **Race `crm_buf`** giữa watcher task và menu/probe (cùng build chuỗi log):
   - task dùng buffer riêng `crm_watch_buf[768]`; không đụng `crm_buf`.
4. **Nguy cơ assert trong probe state** (cũ: gọi `0xE0773866/0xE0773E04` trong Movie
   mode; `0xE08518AE` assert nếu entry StateObject id chưa init):
   - thêm `crm_state10_ready()` kiểm tra entry 10 (`tbl=[rd32(0xE0851A10)+4]`,
     `entry=tbl+160`, `rd32(entry)!=0 && byte[entry+8]!=0`); nếu chưa ready → log
     `state: StateObject table entry 10 not ready (skipped)` và không gọi getter.
5. **Comment sai/nhập nhằng**:
   - `crm_do_arm` cũ ghi gate "rawflag bit0 && st(+8) && st(+0x18)" → sửa đúng:
     workers cần `rawflag bit0 && [ctrl+24]!=0`; `0xE0A9E7B4` khi `st(+8)!=0`,
     `0xE0A9E706` khi `st(+8)==0`; arm `st(+18)=1`.
   - comment `crm.lv_stop` ("...no: clears st(+8)=0") → viết lại rõ; ghi chú
     `crm.lv_stop` chỉ có tác dụng khi `crm.arm=1` hoặc watcher (vì nằm trong
     `crm_do_arm`); thêm note vào help FULL SETUP + README.
6. Help của watcher: nêu rõ tự thoát; README thêm mục Notes.

### Đã kiểm tra, không đổi (verified OK)
- `prepare_crm_card.sh`: printf 19 specifier ↔ 19 arg khớp (thêm arm, lv_stop,
  arm_gate_patch); `--arm/--lv-stop/--arm-gate-patch` parse đúng; cfg names khớp
  `CONFIG_INT` (`crm.arm`, `crm.lv_stop`, `crm.arm_gate_patch`).
- `arm-gate` patch: addr `0xE0CA13E8`, stock `0xF629F68F` (QEMU readback xác nhận),
  new `0xBF002001`; apply/revert + stock check đúng; `is_instruction=1`,
  `keep_rom_memtype=1`, `mmu_reserve_pages_for_patches`.
- `autotest=895`: bit 1,2,4,8,16,32,64,256,512; QEMU PASS; log có `st(+18)=1`,
  `rawflag=0x01`, patches apply/revert.
- `collect_crm_logs.sh`: `find -maxdepth` chạy được trên macOS này (đã test);
  `cp`/grep/wc an toàn khi thiếu file (glob + `[ -f ]` + `2>/dev/null`).
- `test_crm_probe.sh`: 2 case PASS; grep mới khớp chuỗi log thực tế.

### Còn lại / rủi ro chưa xử lý được bằng static (ghi nhận)
- Probe state vẫn có thể assert nếu entry 10 "ready" nhưng key `0xE0845BA2` trả
  không hợp lệ — guard chỉ kiểm tra phần init; nếu camera crash ở probe → bỏ dòng
  state trong probe (hoặc set `crm.state_probe=0` sau này).
- Watcher vẫn ghi log trong lúc REC (file I/O trên thẻ) — có thể ảnh hưởng nhẹ
  recording; nếu nghi ngờ, tăng chu kỳ log hoặc tắt log.
- `crm.arm_gate_patch` patch ROM function `0xE0CA13E8` — cần xác nhận trên máy
  (stock word QEMU khớp; camera ROM cùng firmware 1.5.0).
- Watcher sau REC không khôi phục trạng thái (`st(+8)`, `st(+18)`, rawflag) —
  RAM-only, reboot để sạch; nếu cần, thêm action "restore".

## 49. REVIEW LỚN (2026-12-16) — sửa chẩn đoán: Pool 12 hardcode size 0; fix = remap get_pool(12) → Pool 10

### 49.1 Vì sao các §29–§47 sai
- §29–§31 tìm store vào `[mgr+0x158]` không thấy ⇒ kết luận "MRRSC không tạo Pool 12".
  **Sót** vì `AllocRecWork` dùng writeback `0xE076FAB2: ldr.w r0,[r4,#60]!`
  (`r4 = mgr+0x3C`) nên `str.w r0,[r4,#0x11C]` chính là **`mgr+0x158`**.
- Kiểm ROM 3 bản `AllocRecWork` (`0xE076FA78`, `0xE076FCCC`, `0xE076FE12`):
  - sub-pool 0 → `mgr+0x150` (Pool 10), size `[0xE076FB10]` = **155.17 MiB**;
  - sub-pool 1 → `mgr+0x154` (Pool 11), size `[0xE076FFF0]` = `0x1E2608A0` = **482.38 MiB**;
  - sub-pool 2 → `mgr+0x158` (Pool 12): **`movs r2,#0` — size 0** tại 0xE076FC4E,
    0xE076FD8A, 0xE076FED0 (cả 3 bản) ⇒ base=0 ⇒ `IBusMem_Alloc(12)` fail.
- `0xE05CFD18` → `0xE05B08FE` = đẩy/trả **frame** Cvram lúc encode (`0xE05AEEFA`),
  không phải "cấp memory plan"; `0xE07BB066` tìm ctx kind=1 (MP4) qua `0xE07BAF18(1)`,
  không liên quan CRM kind=3; `0xE05CF556`/message type 0 = MDW_TEST.
- ⇒ `crm.arm` / `crm.lv_stop` / `crm.arm_gate_patch` / watcher không giải quyết
  `Not Assignd Memory`.

### 49.2 Fix: remap IBusMem id 12 → Pool 10
- `get_pool(id)` = TBB tại `0xE076EA72`, bảng byte tại `0xE076EA76` (id → slot):
  id 10=0x29→+0x150, id 11=0x2c→+0x154, id 12=0x2f→+0x158, id 13=0x4e (invalid).
- Patch 4B tại **`0xE076EA80`** (bytes cho id 10..13): `29 2c 2f 4e` → `29 2c 29 4e`
  (word `0x4E2F2C29` → `0x4E292C29`) ⇒ `get_pool(12)` trả CPool của Pool 10.
- Cả **alloc** (`0xE0771168`, gọi get_pool tại 0xE0771176) và **free**
  (`0xE07711F6`, gọi get_pool tại 0xE07711FA) đều dùng get_pool ⇒ remap áp dụng cho
  cả cấp & trả. (Free-slot trực tiếp `0xE07715B6` vẫn free 3 CPool object +0x150/154/158
  riêng biệt — không double free.)
- Dung lượng: CRM cần `6 × 0x16D4DE0 = 143,643,456 B` (137.0 MiB) ≤ Pool 10 155.17 MiB;
  Pool 10 chỉ dùng bởi EDW non-CRM (2 caller `0xE05AEE14`/`0xE05AEE38`, nhánh khác
  `cmp [edw+4],#3`) và `CodecMgr`... trong CRM mode nhánh non-CRM không chạy.
- Dự phòng: Pool 11 (482.38 MiB) nếu Pool 10 không đủ / bị dùng.
- (Không patch `0xE05AEED0` `movs r0,#12` vì lệnh 2B, patch system chỉ nhận ≥4B.)

### 49.3 Thay đổi code (commit round 44)
- Module: thêm `crm.pool_patch` (default 1): FULL SETUP áp patch `0xE076EA80`; menu
  "CRM: apply/revert pool-remap patch"; probe `pool-remap word@E076EA80=...`;
  autotest bit 1024 (QEMU autotest=1919); `crm.arm` default 1→0; watcher sửa bug
  ghi `uint32_t` vào byte +0x37A/+0x37E → `uint8_t`, thêm null-check `m`/`ctrl`.
- Prep: `--pool-patch` default **1**; `--arm` default 0. Test: autotest=1919; assert
  stock word `0x4E2F2C29` + apply/revert. Build PASS 24/24; QEMU PASS.
- Runbook v3: thí nghiệm chính Test #2 = pool remap; A/B/C thành phụ (off).
- **Test #2 (khi cắm thẻ)**: `prepare --enable 1` → FULL SETUP → REC 2–3 s → dump DM
  log → `collect_crm_logs.sh run2`. Kỳ vọng: `Not Assignd Memory` biến mất.

## 50. Verify fix Pool 10 (round 45): allocator semantics, alignment, fallback Pool 11

- `IBusMem_Alloc` core `0xE076EB66(pool, size=r5, align=r6, …)`:
  - base 64-bit tại `[pool+0x10]`; nếu `base == 0` → log **`Not Assignd Memory(%d,%d)`**
    (0xE076EF38) → trả 0:0 (đúng log test #1).
  - **align**: `__aeabi_uldivmod(base+offset, align)` (0xE085A488 = ARM-mode libgcc
    division); nếu `(base+offset)%align != 0` → log `create align ! %d` (0xE076EEE0)
    rồi cộng padding `align - rem` vào `[pool+4]` → offset luôn align.
  - capacity: `remaining = [pool+8] - [pool+4]`; nếu `remaining < size` → log
    `...noughMemory!! Remain(%d) Cannot(%d)` (0xE076EF0C) → trả 0 (fail).
  - EDW CRM gọi: `0xE05AEEd0`: `r0=12`, `r1=[state+0x30]=0x16D4DE0`, **`r2=0x100`
    (align 256)**, `r3="Current/MovieDriverWrapper/Prima/EncDrv"`; base region
    aligned → 6 alloc × (0x16D4DE0 + padding <0x100) ≈ 137 MiB.
- `AllocRecWork` (0xE076FA78/0xE076FCCC/0xE076FE12):
  - `0xE084C7D4(regionmgr, idx, size)` (`0xE01226D2`) = **trả base 64-bit của region
    idx** (nếu `[entry+0x18] >= size`); `0xE084C7E0(regionmgr, idx)` (`0xE0122706`) =
    trả **size region idx** (`[entry+0x18]`) → đúng là `[pool+8]` (capacity).
  - regionmgr = `*(mgr+0x3c)`; region 0 = 155.17 MiB (Pool 10), region 1 = 482.38 MiB
    (Pool 11), region 2 = 0 (Pool 12).
- ⇒ Với Pool 10: `[pool+8]=155.17 MiB`, base align ≥0x100, cần ~137.0 MiB → đủ (còn
  ~18 MiB); nếu thiếu sẽ thấy **`Not Enough Memory`** (khác `Not Assignd Memory`) →
  chuyển fallback **Pool 11** (`crm.pool_sel=11`, patch word `0x4E2C2C29`).
- `0xE07711F6` = **ClearMem** (reset `[pool+4]=0`, log "ClearMem : ..."): caller
  MVR 0xE053D318 (ids 13/14/15), 0xE06C9C36 (24/25), CodecMgr 0xE0903EE2 (5) —
  không có id 12 ⇒ không có free-reset nào lệch sau remap; Pool 10/11/12 freed cùng
  RecWork lúc stop (0xE07715B6).
- **Module mới**: `crm.pool_sel` (10 default | 11 fallback); patch word khi sel=11:
  `0x4E2C2C29`; `prepare_crm_card.sh --pool-target 10|11`; QEMU autotest 1919 vẫn PASS
  (default sel=10).

## 51. Chuẩn bị cho nhánh 2A (`SensorDriverState:2858`): state ở RAM 0x16030, probe mới

- `0xE0C68AA8` (literal) = **0x16030** (RAM) = địa chỉ **struct Prima::SensorDriverState**
  (không phải con trỏ tới struct). QEMU (LV): `[0x16030..0x1604C]` =
  `01956A88 00000000 00000001 00000001 00000000 0011C8F0 0011C878 0011C968`.
- Assert `0xE0C68966` (Prima::SensorDriverState.c:2858, INT-10h `e0c68973`): đọc
  `[0x16038]` (state+8) — nếu 0 → assert; rồi `[0x1603C]` (state+12) — nếu 0 → assert
  (line 2860).
- **Init** `0xE0C6899C` (ptr trong bảng tại `0xE1389E24` = {key 3, 0xE0C6899D}):
  ghi `[0x16038]=1` tại `0xE0C689D8`, rồi gọi getter `0xE0C68966`; có gọi
  `0xE0CAB79A`/`0xE0C9B334`/`0xE0C9B1DC`/`0xE0CABA7E`/`0xE0C9B244`/`0xE0B26EB8`/…;
  các hàm getter khác cũng gọi `0xE0C68966` (refs 0xE0C68B00, 0xE0C69760, 0xE0C69BF8,
  0xE0C6A074, 0xE0C6A594 → callers 0xE0C6948E, 0xE0C69850, 0xE0C69CBA, 0xE0C6A282).
- Có các hàm khác đọc/ghi state tại 0xE0C686AC..0xE0C68A98 (trong đó 0xE0C68A98 đọc
  `[0x16038]`, `[0x1603C]`, `[0x16034]` — giống teardown/getter).
- **Test #1 crash** ⇒ lúc assert ít nhất `[0x16038]==0` (hoặc `[0x1603C]==0`), trong khi
  QEMU LV bình thường `[8]=1,[C]=1` ⇒ state bị **clear/reset** (bởi stop/teardown hoặc
  error path của ENCDRWRAP/alloc fail) trước khi getter được gọi, hoặc init chưa chạy
  xong. Cần log test #2 để biết pre-REC state.
- **Probe mới** (CRM.LOG): `sensorstate@16030: w0 w1 w2 w3 w4 w5 w6 w7` — w2 = [0x16038],
  w3 = [0x1603C]. So sánh trước REC (kỳ vọng 1,1) với lúc crash.
- Ghi chú: `patch.h` nhắc "SensorDriverState matrix 0xE137D1D0" (cùng section với
  aspect tables 0xE13AB680) — không liên quan các patch của ta (0xE076EA80, 0xE0CA13E8,
  0xE07CFC0C, 0xE040B1A4) về mặt địa chỉ.
- Việc tiếp nhánh 2A (khi có log): tìm ai clear `[0x16038]` (các fn 0xE0C686AC..0xE0C68A98)
  và ai gọi init `0xE0C6899C` (bảng 0xE1389E24, key=3) — nhiều khả năng do failure path
  của `ENCDRWRAP_StartupEncoder` (sau khi Bayer alloc fail) gọi stop/sensor teardown.

## 52. Test #2 trên máy (2026-12-16 ~21:25) — FULL SETUP + pool-remap OK; REC crash không để lại CRASH/CRDM; nghi rawflag làm reset sensor state

- Card log `CRM.LOG` (analysis/runs/test2-setup/CRM.LOG, 271 dòng):
  - `pool-remap patch: applied: 0x4E2F2C29 -> 0x4E292C29 (readback 0x4E292C29)`;
    probe `pool-remap word@E076EA80=0x4E292C29 [patch on]`.
  - FULL SETUP: rawmovie table write ack=1 (blk0 3872 2176 16 8 3855 2167, tails
    960/540, idx=4); prop 0x800000CC readback vẫn Container=1 (bị revert như cũ);
    force_row OK (`kind(+37A)=03(CRM) bpp(+37E)=0C`); `rawflag 0x02 -> 0x03`.
  - `state: 0xE0773E04(0)=0x0 (1)=0x0 armgate=0` (đúng dự đoán — gate arm đóng).
  - `sensorstate@16030`: lúc đầu `w2([0x16038])=1, w3=1`; **ngay sau khi set rawflag
    (rawflag 0x03): w2=0** (w3=1); các probe sau đó w2=1 lại ⇒ field này **toggle**;
    w2 chính là điều kiện assert `SensorDriverState:2858` (`[0x16038]==0`).
  - `ctx[0/1]` vẫn toàn 0 khi chưa REC (`kind(+2A8)=0`, `edw(+267C)=0`, …) — bình thường
    trước REC; probe chỉ chạy trước REC (tất cả `rec=0`).
- **Sau khi bấm REC: máy crash nhưng thẻ KHÔNG có log mới**: root không có CRASH94/
  CRDM94 (mới nhất vẫn CRASH93/CRDM93 20:30), không `.CRM`, `R8DIAG.LOG` chỉ [BOOT]/[LATE]
  (không dòng record), `CRM.LOG` không có probe `rec=1`. ⇒ crash lần này không kịp ghi
  CRASH/CRDM (hoặc treo cứng) — khác test #1 (có CRASH93/CRDM93).
- **Giả thuyết chính**: `rawflag bit0` (lv_rawmovie) set → sensor driver state bị
  reset (`[0x16038]` 1→0) → khi `ENCDRWRAP_StartupEncoder` gọi getter `0xE0C68966`
  (assert `[0x16038]!=0` & `[0x1603C]!=0`) → crash `SensorDriverState:2858`. Test #1
  cũng set rawflag nên cũng dính (sau khi hết Not Assignd Memory).
- **Thay đổi cho test kế**: thêm `crm.lvraw` (default **0**): FULL SETUP **không set
  rawflag** nữa (giữ 0x02); `prepare_crm_card.sh --rawflag 0|1` (default 0). Giữ
  pool-remap (12→10). Build PASS 24/24; QEMU ro + autotest=1919 PASS; đã cài lên thẻ
  (`crm.enable=1, crm.pool_patch=1, crm.pool_sel=10, crm.lvraw=0, arm/lv_stop/armgate=0`).
- Test kế (nếu REC vẫn crash): so sánh — nếu lần này không crash/khác đi → xác nhận
  rawflag là thủ phạm; nếu vẫn crash không log → nghi pool remap (Pool 10) gây hỏng
  bộ nhớ (thử `pool_patch=0` để so sánh, hoặc `--pool-target 11`).

## 53. Test #3 trên máy (lvraw=0 + pool-remap): crash đổi sang `SensorDriverState.c:2841, ImgSche:e0c686d3`

- Log mới: `analysis/runs/run2/`: `CRASH94.LOG`, `CRDM94.LOG` (27 KB, chỉ chứa menu/CtrlSrv
  ~13k–16k giây — không có cửa sổ REC), `CRM.LOG` (186 dòng).
- `CRM.LOG` (run2): pool-remap applied `0x4E292C29`; FULL SETUP **không** set rawflag
  (`rawflag=0x02` giữ nguyên; `sensorstate@16030 w2=1, w3=1` suốt); row `kind=03/bpp=0C`,
  table 3872×2176, idx=4; `state 0xE0773E04(1)=0`.
- `CRASH94.LOG`:
  ```
  ASSERT: nullptr
  at Prima::SensorDriverState.c:2841, ImgSche:e0c686d3
  lv:1 mode:3
  isp: comp=1 wait=56 miss=56 corr=0 vd=1 sd=1 dp=0
  job: pprch=-1 mode=-1 err=0
  r8rp: rp=0/7 r1=0/2 rs=0/8 ol=0/3 en=1/1 c5=0
  r8diag: row=13 slot=6 mv=1 res=0 fps=25 crop=0 pch=1/96   (trước đây pch=0/96)
  ```
- Giải mã crash: hàm `0xE0C686A0(a0,a1,a2)` = **chuyển SensorDriverState**:
  ```
  r4 = 0x16030 (con trỏ state object hiện tại)
  r0 = 0xE0845254([0x16030], a0, a1, a2)   // matrix lookup/chuyển state
       -> [matrix]=magic; [matrix+0xC](a0,a1,a2,...)   // vtable callback
  nếu r0 != 0: [0x16030] = r0 (state mới), return
  nếu r0 == 0: log + ASSERT nullptr (SensorDriverState.c:2841)  ← crash
  ```
  ⇒ ImgSche yêu cầu đổi sensor sang một **tổ hợp state (a0,a1,a2) không có trong bảng
  SensorDriverState của R8** → nullptr. (Khác test #2: rawflag=1 → crash 2858
  `[0x16038]==0`; tắt rawflag → đi xa hơn, pch 0→1, rồi chết ở bước chuyển state 2841.)
- ⇒ Hướng đào: xem **bảng/matrix SensorDriverState** (patch.h nhắc matrix 0xE137D1D0 —
  cùng 1MB section với aspect tables 0xE13AB680); tìm tổ hợp key (a0,a1,a2) ImgSche
  truyền & xem R8 có entry "raw/CRM movie" không (R8 chỉ có RAW Burst stills — có thể
  có entry raw cho burst; nếu vậy phải map yêu cầu CRM movie sang entry đó, hoặc patch
  matrix thêm entry).

## 54. Đọc SensorDriverState matrix (crash 2841): bảng chuyển state 28×54 tại 0xE1389900

- State object: `[0x16030]` = con trỏ object (camera: 0x01976774; QEMU: 0x01956A88).
  Layout (từ dump QEMU `stateobj@01956A88`):
  `+0 magic=0xE22EB35C; +4; +8 fallback(0); +0xC = 0xE084526F (transition fn);
   +0x10 = 0xE1389900 (table base); +0x14 = 0x1C (28 rows); +0x18 = 0x36 (54 cells/row,
   row stride 432B); +0x1C = 1 (current state key); +0x20/+0x24 ptrs; +0x28=0x18; +0x2C`.
- `0xE084526E(obj, a0=r1, a1=r2, a2=r3, a3=stack)` = **transition**:
  - row = a1 (r2), phải < 28; cell = base + row*54*8 + [obj+0x1C]*8 = {u32 next_key, u32 fn}.
  - `fn==0` → return 0. Ngược lại: `[obj+0x1C] = next_key`; gọi `fn(a0, a2, a3)`;
    nếu fn trả 0 → thử fallback `[obj+8]` (ở đây =0) → return 0.
- `0xE0C686A0(a0,a1,a2,a3)` = wrapper "SensorDriverState::Change": gọi transition trên
  `[0x16030]`; nếu trả 0 → **ASSERT nullptr (SensorDriverState.c:2841)** ← crash Test #3.
  ⇒ ImgSche yêu cầu chuyển tới **(row=a1, current state)**, nhưng ô tương ứng trong bảng
  R8 **không có handler** (hoặc handler trả 0).
- **Bảng 0xE1389900** (28 rows × 54 cols, 203 ô khác 0) — tóm tắt các hàng:
  - row0: col0→key1; row1: col1→key2; row2: col2→key1; row3: col2→3, col14/29→3;
    row4: col2/20→21, col33→21; row5: col2→34; row6: col2→40;
  - row7: col3→3, 21→21, 34→34, 40→40, 46→46; row8–11,13,14: nhiều cột 3..20 (photo/LV/movie);
  - row12: col36→37, 42→43, 48→49; row15: col3→3, 5/6/7→5/6/7, 21→21;
  - row16/17/20: col5..7, 22; row18: col13/18/27/31; row19: col5..7→15; row21: col10/25;
  - row22: col35..43 (nhiều, key=col+1); row23: col5..7→12; row24: col5..7→9;
    row25: col5..7→5/6/7; **row26: col2→46, col47..53→47..53**; **row27: col46→46**.
  - Các nhóm bắt đầu ở state cao (12: 36+, 22: 35+, 26: 46, 27: 46) giống chuỗi
    "chế độ đặc biệt/pre-shoot/raw"; nhóm 3–7 & 8–11/13/14 giống init/photo/movie.
- **Chưa chốt**: `a1` (row) mà ImgSche truyền khi crash. `0xE0C686A0` không có ref
  BL/literal/movw nào (gọi qua con trỏ/state object khác); ImgSche gọi `0xE0845254`
  (transition chung) tại 3 chỗ: 0xE0C94A06, 0xE0C95E2A, 0xE0C989A4 — cần soi tiếp để
  lấy object & (a0,a1,a2). (Probe `stateobj@...` đã thêm vào module, build sẵn.)
- Hướng tiếp: (1) trace 3 call site ImgSche (object nào, a1=?) → xác định row bị thiếu
  → đối chiếu bảng; (2) nếu row tương ứng raw/CRM mà bảng trống → thử map sang row
  "raw burst" có sẵn hoặc patch thêm cell (fn trỏ tới handler chuẩn); (3) nếu bảng R8
  không có bất kỳ state raw nào cho movie → tường firmware/sensor.

## 55. Xác nhận R8 có raw không: EvDispatch/SensorDriverState; patch bắt `EvDispatch State=%d Event=%d`

- Giải mã thêm `0xE0C686A0` (crash 2841): sau khi transition (`0xE0845254`) trả 0, nhánh
  lỗi gọi `0xE084535E([0x16030])` = **State hiện tại** rồi log
  **`EvDispatch State=%d Event=%d`** (fmt 0xE0C68AAC) với **Event = a0 (r5)** — ở mức
  `r1=6` (c=140, l=6). Nhưng ring c=140 chỉ ghi l≤3 (VD `VDInterrupt l=3` có trong CRDM94,
  còn EvDispatch l=6 không có) ⇒ log bị lọc, không thấy State/Event trong CRDM94.
- **Patch mới** `0xE0C686C0`: `mov r3,r0 ; movs r1,#6` (0x21064603) → `movs r1,#3`
  (0x21034603) ⇒ lần crash tới `EvDispatch State=%d Event=%d` sẽ vào CRDM*.LOG.
  Config `crm.evlog` (default **1**), FULL SETUP áp dụng; menu apply/revert; probe
  `evlog word@E0C686C0=...`; autotest bit 2048 (QEMU autotest=3967). Build PASS 24/24;
  QEMU PASS (stock word 0x21064603 xác nhận). Đã cài lên thẻ (`--enable 1`: pool_patch=1,
  pool_sel=10, lvraw=0, evlog=1) + eject.
- **Trả lời "R8 có cái raw này không"** (dựa trên bằng chứng tới giờ):
  - **Phần mềm CRM movie: CÓ trong firmware R8** — test #1 chứng minh `SetIns CRM` →
    `mvrRecStart CRM` → `EDW Create` → `AllocCvram/Bayer:Num=6 Size=0x16D4DE0` →
    `ENCDRWRAP_StartupEncoder` chạy thật; ROM có đủ `MVR_GetInputBufferCRM`
    (0xE07BB720), `StartEncCRM` (0xE07BB210), `CrxWriteCBR`, `CrxSize`, `CanonCRM0002`,
    CRXW/CRX reader; rawmovie table prop 0x17.
  - **Sensor raw readout: CÓ cho RAW Burst stills** (R8 hỗ trợ RAW Burst CRX) — bảng
    EvDispatch (28 row × 54 state) có các nhóm bắt đầu ở state cao (row12: 36→37,
    42→43, 48→49; row22: 35..43; row26: 2→46, 47..53; row27: 46) — nghi chuỗi raw.
  - **Chưa xác nhận được raw-movie sensor state**: crash 2841 = ImgSche gọi
    SensorDriverState transition tới (Event=a0, State=r3) không có handler trong bảng
    R8. Cần State/Event để tra ô cụ thể: nếu ô (event,state) trống & các state raw chỉ
    có cho burst → R8 không có sensor raw-movie; nếu có handler thì lỗi do state machine
    chưa được advance (do force row/thiếu bước chuyển mode trước REC).
  - Vì vậy: **firmware có raw software + raw-burst sensor path; khả năng raw movie phụ
    thuộc bảng EvDispatch/SensorDriverState mà patch evlog sẽ trả lời ở lần crash tới.**

## 56. Review Test #2/#3 + sửa FULL SETUP (round 47): nguyên nhân crash 2841 không phải "R8 thiếu raw state" mà do patch ROM trong LV

- **Sai lầm bị bỏ qua ở Test #3 (`CRASH94`, `CRDM94`)**:
  - `CRDM94.LOG` **không có** dòng nào `MVR_StartRecord`/`SetIns CRM`/`mvrRecStart CRM`/
    `EDW Create`/`AllocCvram` → **chưa hề chạy tới `AllocCvram`**, nên KHÔNG thể kết luận
    gì về pool-remap hay sensor raw-movie từ Test #3.
  - Timeline `CRDM94`: `15719 ms` đóng ML menu (`@menu_task Close(crm_exp.cfg)`) →
    `15861 ms` `VDInterrupt` → `15885 ms` (`166 ms` sau khi đóng menu) crash `ImgSche`
    tại `SensorDriverState.c:2841` với `pch=1/96`, `isp: wait=56 miss=56`.
  - `CRASH93` (test #1): `2858, INT-10h:e0c68973`, `sd=0`; `CRASH94`: `2841,
    ImgSche:e0c686d3`, `sd=1`. Cả 2 là **SensorDriverState** (giống `CRASH90–92`
    `2858 INT-10h` từng gặp khi LV chạy).
- **`evlog` patch (0xE0C686C0) sai & nguy hiểm**:
  - `CRDM*.LOG` in **nguyên chuỗi format** (không format `%d`) → `EvDispatch State=%d
    Event=%d` không cho số; `l=6` cũng **không bị lọc** (CRDM93 có `c=33 l=6`).
  - Patch khiến `apply_patches` **remap thêm trang ROM 64KB `0xE0C60000`** (chứa
    SensorDriverState) với `cli()` tắt ngắt **trong khi LV đang chạy** → tăng nguy cơ
    chính loại crash `SensorDriverState`. ⇒ default `crm.evlog = 0`.
- **`FULL SETUP` cũ quá nặng trong LV**: ghi `CRM.LOG` 5 lần (mỗi helper tự dump),
  ghi `0x800000CC` (luôn bị revert), + patch ROM trong LV.
- **Sửa (round 47, commit kế tiếp)**:
  - `FULL SETUP` = **pool-remap (no-op nếu đã áp ở Playback) + table + force_row (+
    mechaless/lvraw/arm/armgate chỉ khi cfg bật)**; **1 lần ghi `CRM.LOG`** (buffer
    `crm_accum[8192]`, `crm_suppress_dump` chặn dump của helper); **không** ghi
    `0x800000CC`; guard `is_movie_mode()`.
  - **pool-remap nên bấm ở Playback (LV tắt)** — menu ghi rõ `[do in Playback]`/help;
    `apply_patches` remap 64KB ROM `0xE0760000` với `cli()`; nếu patch đã áp ở Playback
    thì FULL SETUP trong LV không remap/cli nữa (`crm_apply_pool_patch` no-op).
  - `crm.evlog` default **0**; `prepare_crm_card.sh --evlog` default 0.
  - autotest bit 4096: chạy FULL SETUP end-to-end trong QEMU (photo mode, không guard
    movie) → QEMU autotest=8063 PASS; kiểm `FULL SETUP` có `write rawmovie table`,
    `kind(+37A)=03`, **không** có `== write MOVIE_CONTROL_PARAM`, 1 block log.
  - Build PASS 24/24; QEMU ro + auto PASS. **Chưa cài thẻ** (thẻ chưa cắm lúc build).
- **Test #4** (xem runbook v4): Playback → apply pool-remap → Movie 4K25p (LV bình
  thường?) → FULL SETUP → đợi 2 s → REC 2–3 s → dump DM. Nếu vẫn crash `2841` trước
  `SetIns CRM` dù patch ở Playback → tắt pool-remap để cô lập.

## 57. Round 48 — FULL SETUP KHÔNG bao giờ patch ROM trong LV (chỉ cảnh báo)

- Rủi ro còn lại của round 47: nếu user quên apply pool-remap ở Playback mà bấm FULL SETUP
  trong Movie mode, `crm_do_pool_patch()` sẽ `apply_patches()` (remap 64KB ROM
  `0xE0760000` + `cli()`) **giữa LV** → đúng loại crash `SensorDriverState:2841/2858` (sec. 56).
- Sửa: `crm_do_full_setup_impl()` **không gọi** `crm_do_pool_patch()` / `crm_do_evlog_patch()`
  nữa:
  - `crm_pool_cfg=1` + đã áp (Playback): log `== pool-remap: already applied (Playback) ==`.
  - chưa áp: log `== pool-remap: NOT applied - apply it in Playback BEFORE Movie mode; NOT
    applying inside LV ==` và tiếp tục (table + row); REC sẽ lại `Not Assignd Memory` (vô hại)
    chứ không crash sensor.
  - Pool-remap/evlog chỉ áp qua menu item riêng (Playback) / autotest bit 1024/2048.
- Test QEMU (`autotest=8063`, auto cfg dùng default `crm.pool_patch=1`):
  - assert FULL SETUP log có `pool-remap: NOT applied - apply it in Playback`,
  - **không** có `== pool-remap patch` (chứng minh không patch ROM trong LV),
  - không có `== write MOVIE_CONTROL_PARAM`, có `write rawmovie table` + `kind=03`.
  - Build PASS 24/24; QEMU ro + auto PASS.
- Thẻ chưa cắm → chưa ghi lên thẻ (cần `./scripts/prepare_crm_card.sh --enable 1 --eject`
  khi có thẻ; mặc định pool_patch=1, pool_sel=10, lvraw=0, evlog=0).
- Runbook v4: bước 1 (Playback apply pool-remap) là bắt buộc; FULL SETUP chỉ cảnh báo nếu thiếu.

## 58. Round 49 — sửa QEMU FIO stub để append hoạt động; verify FULL SETUP 1-write + multi-append

- **Phát hiện lỗi QEMU (không phải lỗi module)**: QEMU `r8_sd_exec` case 0 `_FIO_OpenFile`
  luôn `open(hpath, O_RDONLY)` bỏ qua `mode`. `FIO_CreateFileOrAppend()` của ML
  (fio-ml.c:682) mở file đã tồn tại bằng `FIO_OpenFile(name, O_RDWR|O_SYNC)` rồi seek
  cuối → trong QEMU fd là read-only ⇒ mọi lần **append sau lần tạo file đầu tiên bị mất**
  (write fail âm thầm). Đó là lý do các log QEMU trước chỉ có 1 write (và "marker"/dump
  sau FULL SETUP biến mất) — **trên máy thật append vẫn chạy** (log camera 18 KB nhiều
  write là bằng chứng).
- **Sửa** `qemu-eos-master/hw/arm/r8.c` case 0: đọc `r8_sd_args[1]` (mode), map
  O_RDWR(2)→`O_RDWR`, O_WRONLY(1)→`O_WRONLY`, còn lại `O_RDONLY`. `chmod +x
  scripts/git-submodule.sh` (make reconfigure cần) rồi `make -j4 qemu-system-arm` →
  rebuild OK (`build/qemu-system-arm`, 21:56).
- **Verify lại `scripts/test_crm_probe.sh`** (auto, autotest=8063): log giờ có
  - block FULL SETUP: `== pool-remap: NOT applied - apply it in Playback BEFORE Movie
    mode; NOT applying inside LV ==` + `== write rawmovie table ...` + `== write
    PROP_MECHALESS ...` + **1 dump** (lines 1–49) — **không** có `== pool-remap patch`
    (chứng minh FULL SETUP không patch ROM trong LV);
  - `== autotest marker: after FULL SETUP ==` (line 50) + dump cuối (lines 51–91).
  → xác nhận append hoạt động + FULL SETUP chỉ 1 write + có marker sau FULL SETUP.
- Test script thêm assert: marker tồn tại, ≥2 block `CRM probe v2`, có dòng cảnh báo,
  không có `== pool-remap patch`. QEMU ro + auto PASS (exit 0). Build ML PASS 24/24.
- **Thẻ vẫn chưa cắm** → chưa ghi build round 48/49 lên thẻ; khi cắm:
  `./scripts/prepare_crm_card.sh --enable 1 --eject` rồi Test #4 (runbook v4).

## 59. Test #4 (22:07, run4) — REC vào sâu tới EDW; chết vì pool-remap CHƯA áp (Playback không có ML); fix: áp pool-remap lúc BOOT (MODULE_INIT)

- Card artifacts: `analysis/runs/run4/` (`CRDM95.LOG` 98.9 KB — có đầy đủ cửa sổ REC,
  `CRASH95.LOG`, `CRM.LOG` 90 dòng). Build trên thẻ: `a4852945` (FULL SETUP không patch
  ROM trong LV, cảnh báo pool-remap).
- `CRM.LOG`: `== pool-remap: NOT applied - apply it in Playback ...` (đúng: R8 **không
  có ML menu ở Playback** → không thể áp patch theo cách cũ); FULL SETUP vẫn ghi table
  (`prop 0x17 ack=1`), row `kind=03/bpp=0C`, `sensorstate w2=1 w3=1`; **LV không crash
  2841** ⇒ chứng minh việc bỏ patch ROM trong LV (round 47/48) là đúng.
- `CRDM95.LOG` — REC lần này vào rất sâu:
  `Mop BeginMovieRecSequence` → `MVR_StartRecord` → `SetIns CRM` → `CrxInfo` →
  `mvrRecStart` → `AllocStreamCBR/AllocWriterCBR/AllocStreamingCBR/AllocCVrmCBR/AllocRecCBR`
  → `Alloc RecWork1/2` → `mvrRecStart CRM` → `EDW Create` → `AllocCvram In` →
  `Bayer:Num=%d Size=%#x` → **6× `Not Assignd Memory` + `IBusMem 12(...)`** →
  `ENCDRWRAP_StartupEncoder` → crash.
- `CRASH95`: `ASSERT: nullptr at MovieDS::MovRecResource.c:3342, MovieRecorder:e0771199`,
  `isp comp=20000001`, `pch=0/96`, `sd=1`. `0xE0771199` nằm trong wrapper
  `IBusMem_Alloc` (0xE0771168): sau `get_pool(id)` (0xE076EA64) → `cbnz r4` → nếu
  **get_pool trả NULL** → ASSERT line 3342. (TBB get_pool: id 13/14/15 = 0x4e → NULL;
  id 12 = slot +0x158, id 10 = +0x150). 6 lần gọi id 12 có pool non-NULL (size 0 →
  "Not Assignd"); lần fail 3342 là một alloc khác (id khác, hoặc sau free) — không in
  trong log. Dù sao nó xảy ra ngay sau khi 6 Bayer alloc thất bại → fix pool-remap là
  điều kiện tiên quyết; nếu 3342 vẫn còn khi đã remap thì phải truy id từ caller.
- **Fix (round 50, commit kế tiếp)**: áp pool-remap **tự động lúc BOOT trong
  `MODULE_INIT`** khi `crm.enable=1 && crm.pool_patch=1`: ML module load trước khi
  Canon LV / SensorDriverState chạy (r8diag `[BOOT] mv=0 fps=0`), nên `apply_patches()`
  (cli + remap 64KB ROM 0xE0760000) an toàn — không cần Playback, không đụng LV.
  - FULL SETUP chỉ log trạng thái: `== pool-remap: already applied (boot/MODULE_INIT) ==`
    hoặc `== pool-remap: NOT applied (crm.pool_patch=0 or boot apply failed); NOT
    applying inside LV ==` (không bao giờ patch ROM trong LV).
  - QEMU: thêm case **init** (`crm.pool_patch=1`, autotest=0): log có
    `pool-remap word@E076EA80=0x4E292C29 [patch on]` + `applied: 0x4E2F2C29 ->
    0x4E292C29`; auto case (`pool_patch=0`) vẫn test apply/revert bit1024 + cảnh báo +
    không patch trong LV. 3 case PASS; build PASS 24/24.
  - Đã cài lên thẻ (`--enable 1`: pool_patch=1, pool_sel=10, lvraw=0, evlog=0) + eject.
- **Test #5**: chỉ cần bật máy → Movie 4K25p → FULL SETUP (log `already applied (boot/
  MODULE_INIT)` + `[patch on]`) → REC 2–3 s → dump DM. Kỳ vọng `CRDM96`: 6×Bayer alloc
  OK, hết `Not Assignd Memory`; nếu vẫn `MovieDS::MovRecResource.c:3342` thì log cho
  biết để truy id alloc; nếu `Not Enough Memory` → `--pool-target 11`.

## 60. Fix #2 cho `CRASH95` (MovieDS::MovRecResource.c:3342): Pool 20 cũng NULL → remap id 20 → Pool 11 (0xE076EA88)

- `CRASH95` (`MovieRecorder:e0771199`, file `MovieDS::MovRecResource.c:3342`) = wrapper
  `IBusMem_Alloc` (`0xE0771168`) assert khi `get_pool(id)` trả NULL (`0xE0771192: cbnz r4`).
- Caller thật: **`ENCDRWRAP_StartupEncoder` → `0xE05AF472`** gọi `IBusMem_Alloc` với
  **id 20**: `0xE05AF49C` (`r1=0x285780` = 2.52 MiB) và `0xE05AF4CC` (`r1=0x7080`,
  align 0x10) — trong khi `AllocRecWork` chỉ tạo Pool 10/11/12; **slot `mgr+0x178`
  (id 20) = NULL**.
- TBB `get_pool` (`0xE076EA76`, 28 entry) — kiểm đủ 28 id:
  - id 0,13,14,15,24,25: byte `0x4e` → NULL (id >=28 cũng NULL: `bcs` → 0).
  - id 20: byte `0x3e` → `mgr+0x178` (NULL). id 12: `0x2f` → `mgr+0x158` (size 0).
  - id 10: `0x29` → `mgr+0x150` (155.17 MiB); id 11: `0x2c` → `mgr+0x154` (482.38 MiB).
- **Patch thứ 2** tại `0xE076EA88` (ids 18..21 = `38 3b 3e 41`, word `0x413E3B38`) →
  byte id20 `0x3e`→`0x2c` (slot +0x154 = **Pool 11**): word `0x412C3B38`.
  - Cùng trang ROM 64KB `0xE0760000` với `0xE076EA80` → 1 lần remap cho cả 2 word.
  - `crm_apply_pool_patch`: `struct patch ps[2]`, `apply_patches(ps, 2)`;
    `crm_revert_pool_patch`: unpatch cả 2, verify cả 2 (`words=.../... (stock OK)`);
    `crm_pool_note` tăng 96→192 (note cũ bị cắt).
  - Probe: `pool-remap word@E076EA80=0x... , word@E076EA88=0x...` (cả 2 `[patch on]`).
- QEMU PASS (3 case): `ro` (stock `0x4E2F2C29`, `0x413E3B38`), `auto` (apply/revert 2 word;
  FULL SETUP cảnh báo + không patch trong LV), `init` (boot apply: `word@E076EA80=0x4E292C29
  [patch on], word@E076EA88=0x412C3B38 [patch on]` + `applied: 0x4E2F2C29 -> 0x4E292C29
  (readback 0x4E292C29), 0x413E3B38 -> 0x412C3B38 (readback 0x412C3B38)`). Build PASS 24/24.
- Chưa cài thẻ (thẻ chưa cắm lúc build). Test #5 kỳ vọng `CRDM96`: 6×Bayer alloc OK (Pool 10)
  + Pool 20 alloc OK (Pool 11) → `ENCDRWRAP_StartupEncoder` qua → `StartEncCRM`/
  `MVR_GetInputBufferCRM`/`CrxWriteCBR`/`.CRM` hoặc crash mới ở tầng sensor/encoder.

## 61. Test #5: REC bị TREO (đứng hình), không có CRASH/CRDM; thêm hang-watchdog + DM auto-dump + control pool20

- Card sau Test #5 (`analysis/runs/run5/`): `CRM.LOG` 22:45 xác nhận **boot-apply chạy
  đúng trên máy**:
  - `== pool-remap: already applied (boot/MODULE_INIT) ==`,
  - `word@E076EA80=0x4E292C29 [patch on], word@E076EA88=0x412C3B38 [patch on]`,
  - FULL SETUP OK (table ack=1, row kind=03/bpp=0C, idx=4, `sensorstate w2=1 w3=1`,
    `mode movie=1 lv=1`), **không crash SensorDriverState** (MODULE_INIT patch khi LV
    đã chạy vẫn OK — chứng minh thực nghiệm).
  - Nhưng **bấm REC → máy đứng hình (treo), không ghi CRASH/CRDM/LOG0000/.CRM**;
    `R8DIAG` chỉ `[BOOT]/[LATE]` (`pch` 0→2). Không có log nào sau thời điểm đó.
- ⇒ Bằng chứng gián tiếp: pool-remap 20→11 đã đưa REC qua khỏi `MovRecResource:3342`
  (nếu chưa remap sẽ assert 3342 như CRASH95); giờ nó **treo** ở tầng sau (chờ
  semaphore/VD/encoder?) — cần log để biết chính xác.
- **Round 52 — công cụ lấy log khi treo**:
  - `crm.hangwatch` (default 1): FULL SETUP (menu) tạo task `crm_hang` (priority 0x1e,
    4KB; task_create từ menu, không phải MODULE_INIT):
    - ghi `== hang-watch start t=<sec> mvr=.. row=../../idx=.. ctx=../.. edw=../.. ==`
      ngay khi start;
    - khi `RECORDING`: mỗi ~1 s ghi `== hang-watch REC t=.. n=.. row=../.. rawflag=..
      st18=.. ctx=../.. edw=../.. ==` (nhỏ, ~130B) → treo vẫn thấy tim đập tới đâu;
    - nếu REC liên tục ≥6 s (~120 vòng 50ms): gọi `dmstop/dumpf/dmstart` **tự động**
      (không cần menu) → DM ring ghi ra thẻ, rồi log `DM dump call returned` & thoát;
    - REC kết thúc → log `REC ended after n=..`; không REC trong 30 s → log `no REC
      within 30s, exit`.
  - `crm.pool20` (default 1): đặt 0 = **control** — không remap Pool 20→11 →
    `ENCDRWRAP_StartupEncoder` lại `get_pool(20)==NULL` → `MovRecResource:3342`
    (CRASH96) thay vì treo → chứng minh 20→11 là thay đổi đưa REC qua 3342.
  - `prepare_crm_card.sh`: thêm `--pool20`, `--hangwatch` (default 1); cfg có
    `crm.pool20`, `crm.hangwatch`.
  - QEMU PASS (autotest=8063): log FULL SETUP có `== hang-watch: task started ==` +
    `== hang-watch start ... row=03/0C/idx=4 ==`; build PASS 24/24. Đã cài thẻ + eject.
- **Test #6** (runbook v6):
  1. Baseline: bật máy → Movie 4K25p → **REC thường (MP4, KHÔNG FULL SETUP)** 2–3 s →
     kiểm tra MP4 ghi bình thường, không treo (xác nhận boot remaps không phá MP4).
  2. FULL SETUP (task crm_hang tự chạy) → REC 2–3 s → nếu đứng hình: **đợi ≥10–12 s**
     (heartbeat + auto DM dump ở 6 s) → tắt nguồn/rút pin → rút thẻ.
  3. Đọc: `CRM.LOG` (heartbeats: row/rawflag/ctx/edw; DM dump call), `LOG0000.LOG`/
     `CRDM96`/`LOG*.LOG`, `DCIM` (MP4 baseline).

## 62. Review code hang-watch (round 52) — sửa 5 lỗi; giới hạn khi treo cứng

Review `crm_hang_task` & cách start (commit `1cbba114`), các lỗi thật:

1. **Race `crm_accum`**: task được `task_create` **trong lúc `crm_accum_on=1`**; dòng log đầu
   của task (`crm_log_line`) chạy đồng thời với FULL SETUP đang ghi `crm_accum` → có thể
   chèn/đè buffer. Fix: task chỉ được start **sau** khi `crm_accum_on=0` & đã ghi accum
   (biến `hang_start`); task ghi "start" riêng.
2. **Đọc bộ nhớ không guard**: `*(uint8_t*)(m+0x37a)`, `rd32(m+0x338)`,
   `rd32(rd32(0x8E60)+0x6c)` đọc thẳng không kiểm tra `m`/`ctrl`. Fix: `m_ok`/`ctrl_ok`
   guard cho mọi lần đọc; giá trị xấu → -1/0.
3. **Heartbeat chỉ khi `RECORDING`**: nếu treo xảy ra trước khi `__recording` bật (đúng
   lúc bấm REC) → task không ghi gì (chỉ "no REC within 30s") → vô dụng. Fix: heartbeat
   **mỗi ~1 s suốt cửa sổ 30 s bất kể rec=0/1**, thêm dòng ngay khi REC bật (`REC start
   t=.. row=../.. rawflag=..`) & khi tắt (`REC ended t=..`); cửa sổ 30 s kể từ FULL SETUP.
4. **`dmstop/dumpf/dmstart` trong lúc REC/movie LV**: mâu thuẫn chính guard của
   `crm_menu_dm_dump` (`if (RECORDING || (is_movie_mode() && lv)) return`). Gọi đúng vào
   trạng thái bị cấm → có thể fail/treo thêm. Fix: **bỏ** auto DM dump khỏi task; DM dump
   vẫn chỉ qua menu khi ngoài REC/LV.
5. **Giới hạn thật (cậu nói đúng)**: nếu máy treo cứng (scheduler/IRQ chết) thì task
   không chạy → không thể ghi log từ task. Khi đó:
   - heartbeat dừng đúng lúc nào → biết mốc treo so với REC (nếu còn vài dòng sau REC);
   - nếu không có dòng nào sau REC → treo cứng tức thì → phải dùng cách khác: control test
     (`--pool20 0` → CRASH96 3342), baseline MP4, hoặc hook trace ghi vào RAM/DBG.
   - Rủi ro phụ: ghi thẻ 1 lần/s khi REC (chỉ là build chẩn đoán; tắt bằng `--hangwatch 0`).
- QEMU PASS (8063): log có `== hang-watch: task will be started after log write ==` (trong
  block FULL SETUP), marker, rồi `== hang-watch start ... ==` và heartbeat
  `== hang-watch t=.. rec=0 rec_n=0 row=03/0C/idx=4 rawflag=.. st18=.. ctx=.. edw=.. ==`.
  Build PASS 24/24. Chưa cài thẻ (thẻ chưa cắm lúc build).

## 63. Review #2 hang-watch (round 54): 6 lỗi thật + 1 lỗi biên dịch; sửa hết

1. **`RECORDING` sai với CRM raw (lỗi thiết kế nặng)**: trên R8, ML chỉ set `__recording`
   từ `PROP_SHOOTING_TYPE` (`shooting_type == 4 ? 2 : 0`; `PROP_MVR_REC_START` bị deny
   trong `property_whitelist.h` — xem `ml_build_r8_150/src/propvalues.c:339-346`).
   Nếu Canon không set shooting_type=4 khi REC CRM → `RECORDING` luôn 0 → watchdog cũ
   **không bao giờ log "REC start"**; heartbeats toàn `rec=0` (dễ hiểu sai).
   Fix: thêm **activity** suy từ MVR ctx/EDW (`ck0=ctx0.kind(+2A8)`, `ck1`, `edw0/edw1`
   `+267C`): `act = rec || ck*>0 || edw*!=0`; log cả `rec` (ML) & `act`; dòng
   `ACTIVITY start/ended`; heartbeat có `ck~/edw~`.
2. **Cửa sổ 30 s cắt ngang REC muộn**: loop cũ `n<=600`; nếu REC bấm gần cuối cửa sổ rồi
   treo → task thoát ở 30 s (vài giây sau REC) → tưởng scheduler chết. Fix: kéo dài
   trong khi còn activity (tối đa 90 s, `n<=1800`); chỉ thoát khi `ACTIVITY ended` hoặc
   30 s không có activity.
3. **`crm_mod_deinit` chờ < worst-case `crm_log_line`**: retry tối đa 20×50 ms = 1 s;
   deinit cũ chờ 20×25 = 500 ms → có thể unload module khi task còn trong `crm_log_line`
   (nhảy vào code đã unload). Fix: chờ 60×25 ms = 1.5 s cho cả `crm_watch` & `crm_hang`.
4. **Race autotest**: bit 4096 start task trong khi autotest còn `crm_dump_status()` →
   2 task ghi CRM.LOG đồng thời. Fix: không start watchdog khi `crm_autotest != 0`
   (QEMU chỉ test phần log/không patch; task start đã verify ở round 52-53).
5. **`crm_apply_pool_patch` ghi đè note "already patched"**: gọi lại (menu re-apply sau
   boot-apply) làm mất chuỗi `applied: ...` trong probe. Fix: giữ note cũ nếu đã có.
6. **Lỗi biên dịch (comment)**: `(ck*/edw* != 0)` đóng comment `*/` giữa dòng → build
   fail; sửa thành `(ck0/ck1/edw0/edw1 != 0)`.
7. **Giới hạn còn lại (không phải bug sửa được bằng task)**:
   - task priority 0x1e (thấp); nếu treo do IRQ tắt/busy-spin ưu tiên cao → task không
     chạy → heartbeat dừng (đó là tín hiệu "treo cứng", không phải log).
   - ghi CRM.LOG 1 lần/s khi REC (FIO) — build chẩn đoán; tắt bằng `--hangwatch 0`.
   - `get_seconds_clock()` trả 0 trong QEMU; trên máy là giây uptime.
   - watchdog chỉ start từ FULL SETUP (REC trong ~30 s sau); task không tự chạy nếu
     không bấm FULL SETUP.
- Build PASS 24/24; QEMU ro + auto + init PASS. Chưa cài thẻ (thẻ chưa cắm lúc build).

## 64. Round 55 — review #3: thêm Pool 10/11 usage vào heartbeat, sửa `%u`, test QEMU hang case

- **ROM (giải thích Test #5 treo thay vì crash)**: `0xE05AF472` (gọi từ
  `ENCDRWRAP_StartupEncoder` tại `0xE05B07AA`) lặp **150 lần** (`cmp r4,#150`), mỗi vòng
  xin id 20: `0x285780` (2.52 MiB) + `0x7080` (28.8 KB) → **~382.3 MiB tổng**, vừa
  Pool 11 (482.38 MiB, dư ~100 MiB). Sau đó `ENCDRWRAP_StartupEncoder` gọi
  `0xE05B0B60` → `0xE0A2D02E` (assert dòng 277) + `0xE0A2D946` (assert dòng 282).
  Test #5 không có CRASH96 ⇒ nhiều khả năng Pool 12 (137 MiB) + Pool 20 (382 MiB) đã cấp
  **thành công** & `ENCDRWRAP_StartupEncoder` đã qua → treo vì MVR/encoder chờ frame
  Bayer đầu tiên / semaphore (chưa có bằng chứng log trực tiếp — cần heartbeat).
- Sửa review #3 (`crm_exp.c`):
  1. `ctrl_ok` thêm `(ctrl & 3u) == 0` (tránh `rd32` unaligned).
  2. Heartbeat thêm **Pool 10/11 used/capacity**: `im = *(0x15D64)`; `Pool10 = *(im+0x150)`,
     `Pool11 = *(im+0x154)`; CPool `+4` = used bytes, `+8` = capacity; in
     `p10=<used>K/<cap>K p11=<used>K/<cap>K` → không cần CRDM vẫn thấy alloc thành công
     hay chưa.
  3. Giảm tần suất heartbeat 1 s → **2 s** (`n % 40`), cửa sổ 30 s → kéo dài tới 90 s nếu
     còn activity (`n<=1800`), `ACTIVITY start/ended`, `ML RECORDING=1`; comment cũ
     (auto DM dump) đã dọn.
  4. QEMU test: cho phép start watchdog khi `crm_autotest == 4096` (chỉ bit đó, không
     race) → thêm case **hang** (`crm.autotest=4096`, pool_patch=0/pool20=0): log có
     `hang-watch: task will be started after log write`, `== hang-watch start (heartbeat
     ~2s...`, `hang-watch t=0 n=40 ... row=03/0C/idx=4 ... p10=0K/0K p11=0K/0K`; no crash.
  5. **Bug do QEMU bắt được**: dòng heartbeat in `p10=uK/uK` — ML `vsnprintf` **không hỗ
     trợ `%u`** (in literal `u`); đổi sang `%d` + `(int)(u10>>10)` → `p10=0K/0K` đúng.
- Build PASS 24/24; QEMU 4 case PASS (ro, auto, init, hang). Chưa cài thẻ (thẻ chưa cắm).
- **Test #6** (khi cắm thẻ): baseline MP4 (REC 2–3 s không FULL SETUP) → FULL SETUP + REC
  2–3 s → nếu treo đợi ~10–12 s → tắt nguồn/rút pin → rút thẻ; đọc CRM.LOG:
  `ACTIVITY start`/`ML RECORDING=1`/heartbeat (`row/rawflag/ctx/ck/edw/p10/p11`).

## 65. Round 56 — auto DM dump khi treo (activity ≥8 s) + 4 word EDW trong heartbeat

- Trả lời câu "có chắc biết sensor gửi data không": **không** nếu chỉ dựa vào
  `p10/p11/edw/ck` (chỉ chứng minh alloc + `ENCDRWRAP_StartupEncoder` đã qua).
  Muốn chắc cần bằng chứng đường dữ liệu: `MVR_GetInputBufferCRM` (0xE07BB720),
  `StartEncCRM` (0xE07BB210), `CrxWriteCBR`/CRXW, hoặc counter tăng theo frame.
- Thêm vào `crm_hang_task`:
  - `act_n`: số vòng 50 ms liên tiếp có activity; khi `act_n >= 160` (~8 s; REC test
    bình thường 2–3 s nên ≥8 s = treo) → gọi `dmstop/dumpf/dmstart` **một lần**
    (`== hang-watch: activity >=8s -> dmstop/dumpf/dmstart ==` rồi
    `== hang-watch: DM dump call returned ==`). Lúc đó máy đã treo nên guard của menu
    (REC/movie LV) không còn ý nghĩa; nếu `dmstop` bị kẹt lock → log dừng ngay sau dòng
    `activity >=8s ->` (không có `returned`) → biết kẹt ở Canon lock.
  - Heartbeat thêm `e=<edw+0..+0xC>` (4 word đầu của EDW object) → nếu là counter tăng
    theo frame thì thấy frame chảy.
  - Lưu ý: REC bình thường >8 s phải dùng `crm.hangwatch=0` (nếu không sẽ bị dump DM
    giữa lúc record).
- Build PASS 24/24 (QEMU test bị user ngắt giữa chừng; chỉ build-verified). **Chưa cài
  thẻ** (thẻ chưa cắm lúc kiểm tra).

## 66. Test #6 (run6): baseline MP4 OK với boot-remaps; CRM treo cứng <2 s sau EDW Create; siết chẩn đoán (round 57)

- Card run6 (`analysis/runs/run6/`): `CRM.LOG` 7800 B (2 lần FULL SETUP), không
  CRASH96/CRDM96/LOG0000/.CRM; **`MVI_7735.MP4` 24.3 MB mới** (23:53:10).
- **Baseline MP4 được xác nhận**: log có `ACTIVITY start t=16 ck=1/0` (ctx kind=1 =
  MP4) → heartbeat `t=18 ... ck=1/0 edw=0/0 e=0... p10=0K/0K p11=26430K/2K` →
  `ML RECORDING=1 t=19`; file MP4 ghi bình thường ⇒ **2 boot-remap (12→10, 20→11)
  không phá MP4**. (Ghi chú: trong MP4, Pool 11 được dùng ~25.8 MB bởi EDW id-11; Pool 10
  = 0; `cap=2K` đọc sai — field capacity của CPool cần xem lại; `RECORDING` bật trễ so
  với activity.)
- **CRM REC treo rất sớm**: dòng cuối trước khi im lặng:
  `== hang-watch: ACTIVITY start t=12 rec=0 row=03/0C/idx=4 rawflag=02 st18=0
  ctx=013FBEC0/013FE708 ck=3/0 edw=0CAFA000/00000000 ==`
  ⇒ ctx kind=3 (CRM) & **EDW object đã tạo (0x0CAFA000)**; sau đó **không còn dòng nào**
  (không heartbeat t=14, không `ACTIVITY ended`, không `activity>=8s -> dmstop`) ⇒ treo
  cứng trong <2 s sau EDW Create; watchdog không kịp/không thể ghi (task/FIO hoặc
  scheduler chết). ⇒ auto DM dump (8 s) chưa kịp chạy; **chưa có bằng chứng sensor gửi
  frame** — nhiều khả năng treo trong alloc (Bayer ×6 / Pool20 ×150) hoặc
  `ENCDRWRAP_StartupEncoder` (0xE05B0B60 → 0xE0A2D02E / 0xE0A2D946 chờ semaphore/tài
  nguyên) chứ chưa tới lúc sensor đẩy frame.
- **Round 57** (build PASS 24/24; đã cài thẻ + eject):
  1. Heartbeat dày **~400 ms trong 3 s đầu của activity** (`act_n<=60 ? 8 : 40`), sau đó
     ~2 s → nếu treo <2 s vẫn thấy các dòng cuối trước khi im.
  2. `ACTIVITY start` in thêm `e=edw+0..+0xC`, `p10/p11`; nới range con trỏ EDW
     (<0x40000000; `edw=0x0CAFA000` trước bị guard 32 MB lọc → ew=0).
  3. DM dump sớm: khi `ck0/ck1 == 3` (CRM) & activity ≥ **1.5 s** → dmstop/dumpf/dmstart
     (thay 8 s); MP4 (ck=1) không dump.
- **Test #7**: FULL SETUP → REC 2–3 s; nếu đứng hình đợi ~5–6 s → tắt nguồn/rút thẻ; đọc
  `CRM.LOG`: dòng cuối heartbeat (cách ACTIVITY start bao lâu), `p10/p11` ở ACTIVITY
  start (≈137M/≈382M ⇒ alloc xong ⇒ treo trong StartupEncoder; 0/0 ⇒ treo sớm trong
  EDW Create/alloc), và `activity >=1.5s -> dmstop` nếu task còn sống.

## 67. Soi tĩnh 3 điểm sau `ENCDRWRAP_StartupEncoder` (không cần máy): writer CR3W, AlgsMgr Regist/StartEncode, pStartCBR

### 67.1 `0xE053AFDC` = writer selector trong `mvrRecStart` (gọi tại 0xE053BC1E → `ctx+0x680`; NULL ⇒ assert dòng 1896)
- Switch `ctx+0x2a8` (kind): **kind=3 (CRM) → writer class 8** → `0xE0565500(8,0,0)`.
- `0xE0565DF6` ("MOVW_Initialize"): quét **150 slot task** (cùng số 150 với 150 buffer Pool 20); trả slot trống hoặc NULL.
- class 8 → **`0xE06660B6` = `CR3W_Create`** (writer `.CRM`/CRX: `CR3W_CreateMovieFileStart/PreStart/Complete`,
  `CR3W_StartWriteStreamData`, `CR3W_AppendVes/MainJpeg/Thumbnail/TimedMeta`...). Nó gọi:
  - `0xE07710B2(id=21, size=0xF90, align=8, "CR3POOL", 0x1254)`; tiếp `0xE07710B2(id=21, 0xC220,
    ...)`; `0xE083F340("CR3POOL", 700)`; `0xE08452D6("MovwRec", 17...)`; `0xE0845330`...
  - `0xE07710B2` cũng gọi `get_pool(id)` (0xE076EA64) & **DebugAssert MovRecResource.c:3320 nếu slot NULL**.
  - Pool id 21 → TBB slot `mgr+0x17c`; id 22 → `+0x180`; `AllocRecWork` 3-pool (0xE076FA78) chỉ tạo
    10/11/12 (`+0x150/154/158`). **Không thấy chỗ nào khác ghi slot +0x17c/+0x180** trong vùng
    MVR/MRRSC → nếu CR3W_Create chạy tới `0xE07710B2(21)` mà slot NULL ⇒ phải ra `CRASH` (assert 3320);
    ta **không thấy CRASH** → hoặc pool 21/22 có (tạo ở init khác), hoặc freeze xảy ra **trước**
    `0xE07710B2(21)` (trong ENCDRWRAP / 0xE05AF472 / 0xE05B0B60 / `mvrRecStart`).
### 67.2 AlgsMgr: Regist (msg #12) vs StartEncode (msg #11)
- `0xE05B0B60` (gọi cuối `ENCDRWRAP_StartupEncoder`):
  - `0xE05B0B8A: 0xE0A2D02E(cb=0xE05AF5F7, edw)` = **Regist** (msg id 12 tới queue `[*(0x12938)+4]`):
    đăng ký callback `0xE05AF5F6` (ghi `[edw+0x2f000+0xe68]`, gọi 0xE05AF5A4); lỗi ⇒ assert dòng 277.
  - `0xE05B0BB0: 0xE0A2D946([edw+0x2f000+0xf3c]+0x1c)` = **StartEncode** (msg id 11); lỗi ⇒ assert dòng 282.
- Test #9–#11 chỉ skip **StartEncode** (0xE05B0BB0) vẫn treo ⇒ **StartEncode không phải chỗ treo**;
  Regist vẫn chạy (chỉ đăng ký cb, chưa start) ⇒ khó là chỗ treo.
- `0xE07C1EE0` (MVR) cũng gọi `0xE0A2D02E` (Regist) lúc MVR init; `0xE0A2D0F2..0xE0A2D1xx` là phần
  dispatch/log "StartEncode[%d]" của AlgsMgr.
### 67.3 pStartCBR / pRecCBR / pStopCBR / pErrorCBR / pRtpCBR
- Log `|-pStartCBR %#08x`... tại 0xE07B8Bxx là **AFormatParam (audio)** trong `mvrSetInstanceInfo`:
  giá trị lấy từ `[r5+0x2d8/0x2dc/0x2e0/0x2d8]` → `[inst+0x458..0x474]` = callback **audio CBR**;
  **không phải video/CRX** ⇒ không phải chỗ NULL gây treo.
- `mvrRecStart` có gọi callback `[r5+0x10c]` (`ldr r3,[r5,#0x10c]; cbz r3; ... blx r3`) — có guard NULL.
### 67.4 Kết luận tĩnh
- 3 điểm user nêu đã soi: `0xE053AFDC` → CR3W (writer .CRM, pool id 21/22) — **có nghi vấn pool id 21/22
  chưa chắc tồn tại**; msg #12 = Regist (cb 0xE05AF5F6) — không phải chỗ treo (StartEncode đã skip mà
  vẫn treo); pStartCBR = audio callback — loại.
- Chỗ NULL/hardware-clock còn lại: (a) `0xE07710B2(21/22)` trong CR3W_Create (nếu slot NULL → đáng lẽ
  assert 3320, không thấy ⇒ nhiều khả năng freeze trước đó), (b) `0xE05AF472`/`0xE05B0B60`/`0xE086C6C0`
  mutex, (c) task AlgsMgr khi nhận Regist, (d) `0xE085B438` + `mvrRecStart ED` trước writer.
- Muốn chốt: DM ring lúc treo (bản đọc RAM `bae71212`), hoặc patch fail-fast `0xE07710B2`/CR3W để biến
  NULL thành assert có log.

## 68. Soi tĩnh tiếp (round 3): AlgsMgr init/tasks, MMIO check, candidate cơ chế treo

- **AlgsMgr init** `0xE0A2CE94` ("ALGSMGR_Initialize %d,%d,%d,%d"): tạo 2 task qua `0xE0845602`:
  - `"AlgsMgr"` (name 0xE22F9D3C) — entry `0xE0A2CE58`, prio 50 (0x32);
  - `"AlgsMgrDec"` (name 0xE22F9D30) — entry `0xE0A2CDE0`, prio 5.
  - `0xE0A2D02E` (Regist, msg id 12) & `0xE0A2D946` (StartEncode, msg id 11) chỉ là post event vào
    queue `[*(0x12938)+4]`; handler thực nằm ở 2 task trên.
- **MMIO scan**: trong toàn bộ vùng code `mvrRecStart/writer-select (0xE053A000-C000)`,
  `EDW/EncDrvWRAP (0xE05AF000-0xE05B1000)`, `CR3W writer (0xE0666000-7000)`,
  `AlgsMgr (0xE0A2C000-F000)` **không có literal MMIO** (0xBF000000-0xDFFFFFFF) → các vùng này
  không trực tiếp chạm thanh ghi; truy cập HW (nếu có) nằm ở module khác (CRX/Orca driver)
  hoặc qua con trỏ.
- **Raw worker** `0xE0A9E706` khi `[ctrl+0x1c]==2` → log `RawEncode Waiting For ExposureFrame[%d:%lld]`
  (0xE0A9EA2C) rồi return (không loop); `0xE0A9EC0C` kiểm rawflag bit0 + `[ctrl+0x1c]!=2` → log.
  ⇒ "chờ exposure frame" là trạng thái trả về, không phải vòng lặp tại đây.
- **Cơ chế treo khả dĩ nhất (khớp mọi log: không CRASH, crm_hang_task prio 0x1e chết hẳn)**:
  một task Canon **ưu tiên cao hơn 0x1e** rơi vào busy-wait/loop chờ điều kiện không bao giờ tới
  (HW ready / exposure frame / buffer) → **starvation** task thấp (kể cả crm_hang) + LV/UI đứng;
  không assert nên không CRASH. Ứng viên: (a) nhánh per-frame trong LvEncodeController/ImgSche
  (raw worker `0xE0A9E706`/`MVR_GetInputBufferCRM` hoặc MP4 `0xE07BB066`) khi state CRM chưa đủ
  (`st18`/`[ctrl+0x1c]`); (b) task AlgsMgr/CRX chờ HW encoder.
- Bước tĩnh tiếp: soi 2 task `AlgsMgr`(0xE0A2CE58)/`AlgsMgrDec`(0xE0A2CDE0) & handler msg 11/12;
  soi vùng driver CRX/Orca (tìm MMIO) xem có wait loop; soi `0xE085B438` + `mvrRecStart ED`.

## 69. Soi tĩnh tiếp (round 4): AlgsMgr task/event & Regist storage; xác nhận không có NULL/MMIO trực tiếp ở 3 điểm

- `ALGSMGR_Initialize` (`0xE0A2CE94`) gọi `0xE0845602` (task/event create, signature kiểu
  `(name, arg, stack, prio, entry)` — đối chiếu caller khác: r2=0x1400 stack, r3=200 prio):
  - `"AlgsMgr"` (tên `0xE22F9D3C`) — entry `0xE0A2CE58`, prio 50 (0x32).
  - `"AlgsMgrDec"` (tên `0xE22F9D30`) — entry `0xE0A2CDE0`, prio 5.
  - Hai hàm entry này thực chất là helper **post message** (dùng `0xE0845254`/`0xE0845720`
    vào queue `[algs+0xc]`/`[algs+0x10]`), không thấy vòng lặp chờ trong chúng.
- `0xE0A2D02E` (Regist, msg id 12, được gọi từ EDW `0xE05B0B8A` & MVR `0xE07C1EE0`):
  - lưu cb vào `[algs+0xe0]`, arg vào `[algs+0xe4]` **nếu `[algs+0xe0]==0`**;
  - post payload 8 byte {cb, arg} với msg id 12 vào queue `[algs+4]`; lỗi → assert 277.
- `0xE0A2D946` (StartEncode, msg id 11): post msg id 11 vào queue `[algs+4]` (payload lấy
  từ `[edw+0x2f000+0xf3c]+0x1c`); lỗi → assert 282.
- TBB tại `0xE0A2D38C` chỉ là helper format/print (bảng byte 0x0c/0x34) — không phải
  dispatch message.
- **Không tìm thấy chỗ NULL deref hay truy cập MMIO trực tiếp trong 3 điểm user nêu**:
  - pStartCBR/pRecCBR/... = callback audio AFormatParam (chỉ lưu `[inst+0x458..0x474]`).
  - `0xE053AFDC` → CR3W writer: mọi cấp phát qua `0xE07710B2` (có guard DebugAssert 3320
    nếu pool NULL → sẽ sinh CRASH; ta không thấy CRASH).
  - Regist/StartEncode: chỉ post queue; StartEncode đã skip ở Test #9–#11 mà vẫn treo.
- ⇒ Xác nhận lại: **không phải lỗi NULL-con-trỏ/assert** ở các điểm này; khớp với giả
  thuyết **starvation do task Canon ưu tiên cao busy-wait chờ HW/state** (không assert,
  không CRASH, `crm_hang_task` prio 0x1e chết hẳn). Muốn chốt chính xác cần dynamic
  (DM ring lúc treo hoặc hook đếm) vì static đã hết dữ kiện.

## 70. ĐÍNH CHÍNH §67 + soi tĩnh tiếp (round 5): writer thật của CRM = CRXW_Create (class 2), Pool 22; callback MovieDS; MMIO 0xD24B6xxx

### 70.1 Đính chính §67.1 (đọc ngược byte TBB `0xE053B02A`)
TBB `0xE053B02A` giải đúng little-endian:
| kind | đích | writer class | hàm create |
|---|---|---|---|
| 0 | 0xE053B0B2 | — | DebugAssert 6736 (kind invalid) |
| 1 | 0xE053B044 | class 1 | **MP4W_Create** (0xE06C9C7A) |
| 2 | 0xE053B0AA | class 8 | **CR3W_Create** (0xE06660B6) — `.CR3` |
| **3 (CRM)** | **0xE053B092** | **class 2** | **`CRXW_Create` (0xE06984FC)** — `.CRM` |
| 4 | 0xE053B06A | class 1 | MP4W (variant) |
| 5 | 0xE053B0A2 | class 7 | WAVW_Create |
- Class 3 (`0xE056557E`) bị Canon stub (`movs r0,#0; nop`) — không phải CRM.
- ⇒ **§67.1 (kind=3→CR3W/Pool 21) SAI**; CRM đi **`CRXW_Create`**, dùng **Pool 22** (cùng pool MP4W đang chạy được).
- `CRXW_*` còn đủ trong ROM: Create/Delete, CreateMovieFileStart (0xE069877A), PreStart (0xE069880E),
  Complete (0xE069885A), Start/EndWriteStreamData, AppendVes/Aes/TimeCode/MainJpeg/TimedMeta/Thumbnail,
  SetRecInfo/SetCameraInfo/SetVideoInfo/SetAudioInfo/SetupMovieInfo.

### 70.2 CRXW_Create (0xE06984FC) & nguồn callback
- `0xE053AFDC` (kind=3) → `0xE053B092` → `0xE0565500(type=2,0,0)` → class 2 → `CRXW_Create`.
- `CRXW_Create`:
  - tạo queue "MovwRec" (`0xE08452D6`) & **alloc Pool 22** (`0xE07710B2(id=22, 0x5F50, 8, …)`).
  - copy **16 word** từ param block (RAM global `*(0x82D4)`, 60 B, tạo bởi `0xE0565B74` = alloc 60 B + memcpy 60 B
    từ nguồn; gọi duy nhất từ `0xE05B78AE`, và `0xE05B78AE` chỉ được gọi từ **MovieDS** `0xE0500F50`).
  - lưu các callback tại `ctx+0xa3c..0xa74`. Vòng **240 slot** (`cmp r5,#240`): gọi cb `[param+0x14]`
    = **`0xE050081C`** (MovieDS) → `0xE08E12C4` + `0xE08D72C0` (CRaw/CRX header code, chữ ký `CRaw/AHD/CRawCRX*.c`)
    → cấp buffer `0xE07710B2(id=22, size, 8, …)` cho từng slot.
  - 15-16 callback trong block được MovieDS dựng tại `0xE0500EF8..0xE0500F50` (các function ptr
    0xE05009AA/0962/0910/08A6/085A/081C/055E/051E/04C8/046C/0264 + 0xE04FFCB2/FC6E/FBAE/FB44/FB10).
    → **không phải NULL**, không thấy nhánh `blx r0/r1` với địa chỉ rác.
- **Mọi nhánh lỗi cấp phát đều DebugAssert (⇒ sẽ có CRASH)**: `get_pool(id)==NULL` → assert 3320
  (0xE07710B2); alloc fail → assert 3326 (0xE0771154); CPool "NotEnoughMemory" → assert 1406 (0xE076ED4A.
  Không thấy CRASH ⇒ không rơi vào các nhánh này (hoặc chưa tới).
- `CRXW_CreateMovieFileStart` (0xE069877A) → `0xE0695222`; `Complete` (0xE069885A) → `0xE0AAD72E` /
  0xE0AB240E. Không có literal MMIO trong vùng CRXW (0xE0698000..0xE069A000) hay MovieDS/MovieCommon
  (0xE0500000..0xE0502000; 1 hit 0xD0692E00 là string misparse).
- `CRXW_SetupMovieInfo` = 0xE0699BA0; các `CRXW_Set*Info` 0xE0699668..0xE0699B3C (đủ).

### 70.3 EDW buffer acquire `0xE05AFC56` — bounded, không phải vòng chờ
- Quét descriptor ring (`[[edw+0x2f000+0xf3c]+0x48]`, count `+0x2c`): state==1 → dùng slot & đánh dấu state=2;
  không có slot free → gọi callback `[edw+0x10c]` + **`0xE05AF5F6`** (cb đã đăng ký qua AlgsMgr msg 12) với
  (edw, 100, 0), set outputs=0, return fail. **Không có loop vô hạn** ở đây.

### 70.4 Khối MMIO 0xD24B6xxx / "Engine" (CRaw/AHD)
- Các hàm trong 0xE08D4E24..0xE08D5F38 chạm thanh ghi **0xD24B6010/6040/6064/6070/617C/6224/6250/628C/6404/6490**
  + 0xD2722010; gọi từ 0xE01917FC/19CA/1ACC/1CB8/1DBC (vùng **Engine::Compass3to1 / DemelAsf / EncResizeFigo**
  = pipeline xử lý ảnh) và 0xE0DCFxxx. Không có `bl` trực tiếp từ vùng CRXW → cần kiểm tra reachability
  từ đường CRM (MVR/Algs) mới biết có bị gọi khi REC không.

### 70.5 Kết luận tạm
- Đã đính chính: CRM writer = **CRXW** (không phải CR3W), Pool 22; callback & param hợp lệ;
  mọi lỗi cấp phát đều assert ⇒ không thấy CRASH ⇒ treo không phải do NULL/alloc trong writer.
- Ứng viên HW còn lại: khối 0xD24B6xxx (Engine/CRaw) hoặc driver CRX qua AlgsMgr; cần trace reachability
  (hoặc CRMDM.LOG từ bản `bae71212`).

## 71. ROM audit vòng 2 (round 87, 2026-12-17) — codec CRaw/AHD, RawMovie buffer API, chuỗi sensor→raw worker, trạng thái gate từ run36

Mục tiêu: liệt kê những gì ROM R8 1.5.0 còn *chứng minh được* về khả năng CRM, ngoài các điểm đã soi
(§18–§41, §67–§70). Tất cả kết luận dưới đây từ `qemu_model/flash/gang100.bin` (`/tmp/craw12dig/full.dis`).

### 71.1 Codec / CRX: R8 ROM KHÔNG thiếu code CRaw/AHD, CRXLib, CRXW
- **File nguồn (assert strings) có mặt**: `CRaw/AHD/CRaw.c` (0xE088D6A0), `CRawCRX.c` (0xE088D818),
  `CRawDec.c` (0xE088DC50), `CRawEnc.c` (0xE088F508, 0xE08907F8), `CRawResource.c` (0xE08909F4),
  `CRawInternal.c` (0xE089B7E0), `CRawCRX1.c` (0xE08D1F60/25EC), `CRawCRX2.c` (0xE08D2A18/32E4);
  đường dẫn gốc: `/local_home/git_work/vcodec/stride/Current/ICU/Src/GKDriver/Prima/Codec/CRaw/AHD/`
  (0xE1D18EA4 `CRawEnc.c`, 0xE1D19778 `CRawInternal.c`, 0xE1D19C74 `CRawSS.c` …).
- **Hàm encoder**:
  - `0xE088F100` (CRawEnc entry/wrap; callers 0xE088F5F6, 0xE0890456 trong func 0xE088F4BC/0xE08903C4
    ← 0xE0882934/0xE0882A90): gọi `0xE0817EDE`, `0xE0890628`, `0xE089BEF8`…
  - `0xE089062A` (CRawEnc core): gọi **`0xE05E1334`/`0xE05E13D6`** (Craw/crxShare/crxRXlase),
    **`0xE089B4AE` / `0xE089B3D0` / `0xE089B4B0` / `0xE089B5D2` / `0xE089BBF8` / `0xE089D2F4`**
    (CRawInternal/CRawResource — tầng điều khiển HW), `0xE083EC2E`, `0xE0890720/077E/08E0`…
- **Thanh ghi HW CRaw/AHD có trong code ROM** (literal MMIO, quét 0xE0660000..0xE08E0000):
  - **0xD2720000, 0xD2720008, 0xD272000C, 0xD2721008, 0xD2721010, 0xD2721064, 0xD2722000,
    0xD2722010, 0xD272201C** — dùng bởi 0xE089Bxxx/0xE089Dxxx (CRawInternal/CRawResource), 0xE08D6C64
    (`Al::MemifConfig.c` — Memif), 0xE08D5E5C…;
  - **0xD2710000** (0xE088D3F4) ; **0xD24B6xxx** (Engine: 0xE08D4E24..0xE08D5F38, 16 reg —
    xem §70.4) ; **0xD24C1xxx/0xD24CCxxx/0xD24F7xxx** (0xE08CD73E) ; **0xD24E3004** (0xE083EFE2..)
    và các block Engine khác (0xE083Fxxx–0xE0845xxx).
  - ⇒ R8 ROM chứa **đủ driver HW + codec CRaw/AHD + CRX container (CRXLib/CRXW)**. Không có bằng chứng
    ROM "thiếu CRM"; nếu R8 bị khoá ở HW thì là fuse/clock/strap ngoài ROM.
- CRXLib: chủ yếu Parse/GetFileInfo/Edit/Compose (0xE08B34xx, 0xE0895EAC, 0xE08C15E0, 0xE09510C0,
  0xE0951C1C) — dùng cho reader/editor; encoder CRM đi CRaw/AHD (`CRawEnc.c`).

### 71.2 RawMovie buffer API (LvCom, 0xE0A9E8AA..0xE0A9EC0C) — đây là nơi giữ 6 buffer Bayer
- Globals: ctrl ptr = `*(0x8E60)`; frame-slot ping-pong tại **0x8E78** (hiện tại) & **0x8E7C** (trước);
  bảng 2 slot tại **0x108C78**, mỗi slot 40 B: `{u64 count, u64 main_addr, u32?, ...}`.
- `0xE0A9E8AA` **GetRawMovieBuffer(r0,r1,r2)**: cần rawflag bit0; chọn slot 0/1; gọi
  **`0xE07BB412`** (MVR: `0xE07BAF18(3)`+`0xE07BAEA8(3)`, req 72 B → `0xE05CEBCE`, trả 24 B
  addr/size) → ghi slot `{count, addr, size…}`, `[ctrl+0x58]=r5:r6`; log `GetRawMovieBuffer` /
  `[NotRec]GetRawMovieBuffer(%d:%d)[%lld](%d)[%llx]`.
- `0xE0A9EC0C` **GetRawMovieMainAddr**: trả `u64` từ `slot+8`; log `GetRawMovieMainAddr`.
- `0xE0A9EBA8` **UpdateRawMovieBuffer**: tăng `count`, ghi `[ctrl+0x58]`; log `UpdateRawMovieBuffer`.
- `0xE0A9E6DE/E6E6/E6F8/E700`: helpers đọc/tăng/ghi `*(0x8E60+0x40)` (u64 frame counter) & `*(0x8E60+0xc)`.
- ⇒ 6 CPool Bayer (Pool 10, base 0x1393EC00..1AB67200, stride 0x16D4E00) **chính là** các buffer
  được `GetRawMovieBuffer` cấp qua EDW/MVR (state slot 1→2; run33 thấy B0 state=2 sau log
  `[NotRec]GetRawMovieBuffer` 11945.529).

### 71.3 Chuỗi sensor/exposure → raw worker (ai gọi gì, khi nào)
- **ImgSche ShootNormal 0xE0C9E348** (gọi từ 0xE0C9E4C6 vùng ImgSche; trạng thái readout/exposure):
  dựng struct 152 B (0xE0773DB0/ED8/EC/… sensor+EVF params) → **`0xE0CA4044(r4, sp+0x98)`**.
  - `0xE0CA4044` (LvEncode raw buffer worker, caller duy nhất 0xE0C9E4C6): `GetRawMovieBuffer` (khi
    `[ctrl+0x6C]&1`) → nếu rawflag: `GetRawMovieMainAddr` → **`strd r0,r1,[r4]` (0xE0CA40C4) trả 64-bit
    main addr về struct của ImgSche** → ImgSche dùng addr này cho sensor/ISP (0xE0C9E4CA..E0C9E52A).
  - ⇒ *Địa chỉ buffer* đã được đưa ngược về ImgSche theo từng frame; phần còn thiếu là raw encode
    worker phải chạy để sensor/ISP thực sự ghi.
- **ImgSche LvCompIF `0xE0CA4120`** (gọi từ 0xE0C9F1F6): per-frame dispatcher:
  - `bl 0xE0A9D620(r0,r1,r2)` (predicate) → nếu bit0=1 ⇒ **`0xE0A9E7B4`** (RawEncode worker;
    cần `[ctrl+8]!=0`, `[ctrl+24]!=0`);
    nếu bit0=0 ⇒ block `0xE0CA4248`: `0xE0AEA330` (ComMeta) → **`0xE0A9E706`** (StartRawEncode worker;
    gate `rawflag bit0`, **`[ctrl+8]==0`**, **`[ctrl+0x18]!=0`**) → `UpdateRawMovieBuffer` (0xE0A9EBA8).
  - `0xE0A9D620`: nếu `[ctrl+8]!=0` → trả 1; nếu `[ctrl+0xc]==0` → set `[ctrl+0xc]=1`, `[ctrl+0x10/14]=time`
    (rồi trả 0); các nhánh khác gọi `0xE07BB1A6` + `[ctrl+0x60]`, trả 0/1.
  - Khi `0xE0A9E706` đủ gate: log `RawEncode Waiting For ExposureFrame…`, gọi `0xE07B..`/`0xE07BB1A6`-vùng
    `send StartRawEncode Count…`, có `error/cannot/CancelRawEncode`; `StartEncCRM` = **0xE07BB066**
    (callers: 0xE05315EA, 0xE05FFE62, 0xE07BC050/5CC/634, 0xE09E9FF4/A04A/A0CE/A264, **0xE0A9D9D8**
    = nhánh LvEncode StartMovie; bên trong gọi `0xE0845720` ×3 = gửi message AlgsMgr, `0xE05CFCCE/D18`
    = Cvram/EDW, `0xE056568C`, 0xE05CFC..).
- **Từ run36** (R8 thật, chưa bật arm): heartbeat `CRM.LOG` cho thấy trạng thái ctrl đổi:
  - `ACTIVITY start t=10`: `rawflag=03 st8=1 st18=0 s60=0`;
  - `t=13 n=120 rec=1`: `rawflag=03 st8=0 st18=1 s60=1`.
  ⇒ Trong lúc REC, tự nhiên `[ctrl+8]` 1→0, `[ctrl+0x18]` 0→1, `[ctrl+0x60]` 0→1 (arm đã xảy ra,
  có thể qua ImgSche 0xE0CA13F2/0xE0A9E032 lúc exposure). Nhưng log `cannot StartRawEncode` ở
  11982.769 (First StartExposure) lại *trước* khi st18 kịp =1 ⇒ frame đầu fail, các frame sau mới đủ
  điều kiện — mà camera đã dừng ở `RawWidth` (11989.97) trước frame kế tiếp.
  ⇒ **Test với `crm.arm=1` (đặt trước REC) là đúng hướng**: st18=1 ngay từ đầu ⇒ `0xE0A9E706` pass
  gate ở frame đầu ⇒ `send StartRawEncode` ⇒ RawEncode chạy ⇒ Bayer mới có dữ liệu (probe `c=u=0xFF`
  hiện tại chỉ là *chưa nạp*).

### 71.4 Các điểm ROM còn kiểm tra được (chưa làm — cho round sau)
1. Ai set `[ctrl+0x18]=1` tự nhiên (0xE0A9E032 caller ImgSche 0xE0CA13F2, gate 0xE0773E04(1)/0xE073103E
   — arm-gate 0xE0CA13E8) & ai clear `[ctrl+8]` (tìm writer trong ImgSche/ImgDevelop 0xE0C9..0xE0CA..,
   LvEncode 0xE0A9D3xx..0xE0A9D9xx); xác nhận thứ tự st8/st18 khi REC.
2. Nghĩa `[ctrl+0xc]`, `[ctrl+0x60]`, `0xE07BB1A6` (MVR) & predicate 0xE0A9D620 (trả 0/1) — quyết định
   worker nào chạy; nếu cần có thể ép predicate này.
3. `0xE07BB066` (StartEncCRM) → 3× `0xE0845720` (AlgsMgr message): xác định msg id & đích (AlgsMgr
   task/CRaw driver); sau đó CRawEnc (0xE089062A) → CRawInternal (0xE089Bxxx) → MMIO 0xD272xxxx.
   Kiểm tra xem R8 có bật clock/reset cho block 0xD272xxxx ở đâu (MemifConfig 0xE08D6C64,
   `0xD24E3004`, `0xD24B6xxx`).
4. **Điểm dừng sau `RawWidth`**: trong `0xE0663AF0` (RawWidth func) cuối hàm gọi callback
   `[ctx+0x37F0]=[r6+0x37F0]` (`blx r5` @0xE0663E2C) & `[ctx+0x37EC]`; cần tìm nơi set 2 callback này
   (có thể `crxwInitializeCrxLibParam`/`crxw` init) → xem có phải `0xE05003FE` (MovieDS, gọi
   `0xE08D809C` CreateCRXHeader CRM) hay không; nếu đúng → `CreateCRXHeader CRM` × `dwCmt1Size/
   dwCmt3Size` (string 0xE08D848C/84C0) là bước kế & có thể là nguồn treo/NotEnough mới.
5. Model/capability gates: `Illegal MovieKind CRM(%#x)` (0xE08D85C0), `%d:CRM %d:RAW]` (0xE07BA1F8),
   `arg6 Container [%d:MOV %d:MP4 %d:CRM]` (0xE07BA210/650), `Proxy is CRM only` (0xE07BD08C),
   `CRM Not Found`/`Not CRM GetPathErr` (0xE056A160/A72C) — kiểm tra xem có bảng model nào chặn không;
   hiện `SetIns CRM`/`mvrRecStart CRM` đã chạy nên gate chính đã qua.
6. `CRXPOOL` (0xE05412E4) trong module MVR (cạnh `mvrRecRestart`, `MVR_RQ_RECSTART`);
   `FA_GetCrawBuf`/`FA_GetIBUSCrawBuf`/`FA_GetDPRIBUSCrawBuf` (0xE0300244..): đường buffer CRAW của
   frontend/ISP (có thể là đường sensor ghi CRAW thật, khác 6 CPool Bayer?) — cần soi liệu sensor ghi
   vào 6 buffer Bayer (Pool 10) hay qua FA path.

### 71.5 Đính chính điểm dừng sau `RawWidth` (CRXW ≠ CR3W) + chuỗi gọi kế tiếp
- `RawWidth[%d] RawHeight[%d] dwCrxLibFrameRate[%d]` có **2 bản**: 0xE0663F13 (CR3W, trong func
  `0xE0663AF0` = `cr3wInitializeCrxLibParam`-nhánh) và **0xE0695748** (CRXW). Xref của 0xE0695748 là
  **0xE06955FA trong hàm `0xE06953D2` = `crxwInitializeCrxLibParam`** → log `RawWidth` của run36
  (11989.970) đến từ **đường CRXW** (`0xE06953D2`), không phải `0xE0663AF0` (CR3W).
  (Sửa lại ghi chú ở §71.4 mục 4: `0xE0663AF0` chỉ là bản CR3W tương ứng, không chạy trong run36.)
- `0xE06953D2` sau log RawWidth (0xE0695606): dựng tiếp các block 472 B (opcode 0x20000000, 0xE0695744,
  helper `0xE069A208`), các nhánh theo `[ctx+0x4b58]/[+0x4b5c]/[+0x4b68]/[+0x4b7c]`… rồi return.
- Caller trực tiếp của `0xE06953D2` trong flow: **`0xE06958E4`** (func chứa FBMargin call 0xE0695974 ->
  `0xE06953D2` tại 0xE069598E); caller của 0xE06958E4 = **0xE0697360**.
- Sau khi `0xE06953D2` return, `0xE06958E4` gọi tiếp (chưa tới → nghi là chỗ treo):
  `0xE0699F48` (gọi `0xE05B7F8E`, ghi `[ctx+0x1b0]/[+0x1b4]`), `0xE0699EF8` (→ `0xE085A476`),
  `0xE0690462` (gọi `0xE0930EF8` = lookup object theo tên; nếu NULL log 0xE0690818 & trả 25; nếu có →
  `0xE0699EF8`), `0xE08528D8` (error/log helper: `0xE0851DC4` line 0x33e/0x341), `0xE0565AD8`
  (callback writer — cũng được CR3W/MP4W gọi: 0xE0663FB4/0xE06651B6/0xE06C7794/0xE0697304).
  ⇒ Bước kế cần soi: `0xE0697360` (ai gọi, có phải `0xE0695222`/CRXW_CreateMovieFileStart không),
  `0xE0930EF8`, `0xE0565AD8`, `0xE085A476`, `0xE05B7F8E` — xem có block chờ HW/queue/CRX lib hay không.

### 71.6 Ai ghi `[ctrl+0x18]`/`[ctrl+8]` (kiểm từ ROM)
- `[ctrl+0x18]=1`: **chỉ** arm fn `0xE0A9E032` (`str r6,[r2,#24]` @0xE0A9E05E, r2=ctrl) — caller duy nhất
  `0xE0CA13F2` (ImgSche dispatcher 0xE0CA1262), gate `0xE0773E04(1)`/`0xE073103E`.
- `[ctrl+0x18]=0` + `[ctrl+0x60]=0`: các nhánh **stop/cleanup**: 0xE0A9D48C-, 0xE0A9D528-, 0xE0A9DA5C-,
  0xE0A9DAFE-, 0xE0A9E89A- (đều `ldr r0,[arg]; str 0,[r0,#0x60]; str 0,[r0,#0x18]`), thêm 0xE0A9DF64-66.
  (0xE0A9D772 `str r0,[r1,#8]` với r1=0x8E60 viết **global 0x8E68**, không phải ctrl+8; các `str ...,#8`
  khác trong vùng 0xE0A9Dxxx/0xE0A9Exxx đều vào "instance/arg struct" có word0=ctrl, không phải ctrl.)
- `[ctrl+8]`: **không tìm thấy writer trực tiếp** trong vùng LvEncode 0xE0A9D000..0xE0A9F400 (mọi ứng viên
  đều là arg-struct/global khác). Có thể: (a) ctrl object được tạo lại (con trỏ 0x8E60 đổi) trong lúc
  REC → `st8` đọc ra object mới; hoặc (b) writer nằm ở module khác (ImgSche/MVR) qua con trỏ truyền tay.
  → Cần xác nhận trên máy: log `ctrl` ptr cùng `st8/st18` ở từng heartbeat (hiện chỉ log st8/st18; bổ sung
  ctrl ptr) để biết st8 1→0 là do đổi object hay do ghi field. (run36: `ctx=013FBEC0/013FE708` không đổi;
  cần thêm `ctrl=*(0x8E60)`.)

### 71.7 (round 2) Bảng handler CRXW, phân loại chuỗi sau RawWidth, FA_* không thuộc đường movie, UI "RAW movie"
- **Bảng dispatch CRXW** tại `0xE1386FA0..`: entry 12 B `{flag, handler, default 0xE0697189}`, gồm
  `0xE0697E49, 0xE0697F19, 0xE0697FE5, 0xE06982A3, 0xE069731F, 0xE06976CD, 0xE0697811, 0xE0697911, 0xE069847F`.
  `0xE069731F` = **func `0xE069731E`** (handler) → gọi `0xE06958E4` tại 0xE0697360 = flow FBMargin/RawWidth.
  ⇒ Điểm vào flow CRXW start-file là **message handler 0xE069731E** qua bảng 0xE1386FA0.
- **Phân loại các call sau RawWidth** (trong 0xE06958E4):
  - `0xE0699F48`: đọc `0xE05B7F8E` (helper chung của các writer: CR3W/CRXW/MP4W) → ghi `[ctx+0x1b0/1b4]`.
  - `0xE0699EF8` → tail `0xE085A476` (func 0xE085A3C0, util/queue; calls 0xE084C7xx/E05BAD7E…).
  - `0xE0690462`: `0xE0930EF8` (func 0xE0930EDC — lookup/manager, 38 calls) → nếu NULL log 0xE0690818
    & trả 25; nếu có → `0xE0699EF8`. (log FM_CreateMovieFileStart nằm trong vùng này.)
  - `0xE08528D8`: **error/log helper** (0xE0851DC4 line 0x33e/0x341; kiểm ký tự 'A'..'D' trong string)
    — không phải chỗ treo.
  - `0xE0565AD8`: callback/writer chung (CR3W 0xE0663FB4/51B6, CRXW 0xE06959CE/7304, MP4W
    0xE06C7794/893A) — 80 call; nghi là "writer notify/complete" → có thể chờ/queue.
- `[ctrl+0x58]` (raw main addr): chỉ được ghi/đọc trong RawMovie API & RawEncode worker
  (0xE0A9E956 GetRawMovieBuffer, 0xE0A9EBE2 UpdateRawMovieBuffer; đọc+log 0xE0A9E7DC/838/856) — **không**
  phải đường đưa addr cho sensor; addr cho sensor đi qua ImgSche (`0xE0CA4044` trả `strd` về struct
  caller, mục 71.3).
- **FA_GetCrawBuf / FA_GetIBUSCrawBuf / FA_GetDPRIBUSCrawBuf / ...WithDataCopy** (0xE02FFEF6, 0xE02FFF0C,
  0xE02FFF44, 0xE030003E, 0xE03003BA; strings "yCommonWork", "CapSiz", "FA_RequestIntegResult",
  "StartPeakHoldPath_CallBack") = đường **Develop/FA (stills)** — chỉ `FA_GetIBUSCrawBuf` có caller
  0xE03012BA; **không** liên quan raw movie / 6 CPool Bayer → loại khỏi đường CRM.
- **UI string** "Currently, only RAW movie" (0xE363A773, bản địa hoá nhiều thứ tiếng; lân cận là các câu
  "chỉ quay phim MP4…") ⇒ camera UI có khái niệm "RAW movie" trong chuỗi thông báo chung (không đủ kết
  luận; có thể là thông báo giới hạn của RAW burst/HDMI RAW).
- Chưa thấy string "raw movie" nào trong vùng SensorDriverState/ImgSche (0xE0C9..0xE0CB) ⇒ sensor không
  có nhánh riêng cho raw movie; raw frame đi qua đường Cvram/EDW + RawMovie API.

### 71.8 Việc còn lại cho các round sau
1. Đọc `0xE069731E` (handler) & `0xE06958E4` (đầu hàm) xem có gọi HW/queue trước FBMargin; kiểm
   `0xE0565AD8` (callback chung, 80 call) — xem có chờ event/semaphore → nghi điểm treo sau RawWidth.
2. Xác nhận `[ctrl+8]` writer: bổ sung log `ctrl=*(0x8E60)` trong heartbeat crm_exp (build tới), so với
   st8/st18 để biết st8 1→0 là đổi object hay ghi field.
3. Predicate `0xE0A9D620` + `[ctrl+0xc]`/`[ctrl+0x60]`/`0xE07BB1A6`: xác định khi nào trả 1 (chọn worker
   0xE0A9E7B4) vs 0 (chọn 0xE0A9E706); so với diễn biến run36/run37.
4. StartEncCRM 0xE07BB066 → 3× `0xE0845720` (AlgsMgr message) → `0xE05CFCCE/D18` (EDW/Cvram):
   xác định msg id & nơi nhận; kiểm block 0xD272xxxx/0xD24B6xxx có setup clock/reset khi nào.

## 72. ROM audit vòng 3 (round 89, 2026-12-17) — SITTER codec firmware + CRaw encode command set có trong ROM R8; log Sitter (B:/Log.bin)

### 72.1 SITTER/CRaw firmware & command set (bằng chứng ROM)
- Vùng **0xE1D18000..0xE1D23000** (không nằm trong full.dis chính 0xE0000000..0xE0E00000 nhưng có trong
  gang100.bin) chứa **firmware/tables của codec "SITTER"** + CRaw/AHD:
  - `SITTER : SitterMainTask Start`, `SYSRAM TOP`, `Sequencer Work TOP`, `CRaw Work TOP 0x%08x`,
    `SitterMainInitialize`, `SitterInitDma()`, `IRQBLK_TSDMA`, `IRQBLK_MCPU`,
    `CreateTask(SitterMainTask)`, `SitterTimerTask`, `BootCmp`, `SITTER_EVENT_SWIM_INIT/TERMINATE`,
    `SITTER_EVENT_ALGS_ABORT_ENC/DEC`, `SITTER ALGS : ChangeMode to S`, `Intr to A9` (0xE1D18438..).
  - **Command CRaw encode**: `CRAW_CREATE_MAIN_HEADER`, `CRAW_CREATE_SUB_HEADER`, `CRAW_ENC_SET_PARAM`,
    `CRAW_ENC_START`, `CRAW_ENC_TILE_PROC`, `CRAW_ENC_SET_RING`, `CRAW_ENC_IRQ_POST`,
    `CRAW_ENC_IRQ_POST_SET_RESULT`, `CRAW_ENC_IRQ_POST_USER_CB`, `CRAW_ENC_INTR`,
    `CRAW_ALGS_ENC_STA`, `CRAW_ALGS_RC_RUN`, `CRAW_ALGS_RC_INIT`, `CRAW_ALGS_ENC_GET`, … (0xE1D19400..).
  - `CRawDirectEncInit CtMode ERR`, `TileHNum/TileVNum Max Over`, `EncIni:Id%dF%d/%dT%d/%d`,
    `Sta AlgsEncSetStatic/Dynamic`, `Sta AlgsEncStart`, `AlgsEncStart=`, `EncRes Irq0x%08x`,
    `IRQ_REG_ALGS_S2M_ENC_VBUF_CMP` (0xE1D18E60..0xE1D194A0) = encode set-param/start/IRQ flow.
  - `Create CRaw ExeTask %d`, `CRawSSTaskTopExeEnc/ResultEnc/ExeDec/ResultDec/Misc` (0xE1D19C24, strings
    trong 0xE1D1xxxx) — task top của CRaw subsystem.
  - Resource: `HERMES_SITTER` (0xE1E367A4), `MEMBER_SITTER_DRAM_IF/WORK/PROGRAM`, `USER_SITTER_ROM`
    (0xE22EC8DC..).
- **Phía host (main ARM)**: `SitterInit` 0xE07B53E4 (caller 0xE07B5134 ← 0xE07BC172, 0xE07C1ECC);
  `SitterKick/SitterKick.c` 0xE0536D10 (callers 0xE0536DDC/ED2/EF8); `Sitter is not booted` 0xE05F41C4
  (caller **0xE05ACD22 & 0xE05AE022** = nhánh EDW/Cvram setup): đọc `[SitterMgr+0x74]` so với hằng;
  nếu lệch → log `Sitter is not booted` (0xE0817EDE) rồi tạo eventflag/... (0xE05F41EC..).
- **Luồng encode kỳ vọng** (từ ROM): ImgSche/raw worker `0xE0A9E706` → `send StartRawEncode` (MVR) →
  `StartEncCRM 0xE07BB066` → `0xE0845720` ×3 (AlgsMgr messages) + `0xE05CFCCE/D18` (EDW/Cvram) →
  AlgsMgrExec (`Algs::AlgsMgrExec.c` 0xE08804A0/0xE0880A84) → `CRawEnc` (0xE088F100/0xE089062A) →
  `CRawInternal/CRawResource` (0xE089Bxxx/0xE089Dxxx) → **MMIO 0xD272xxxx / 0xD2710000** →
  Sitter task (`CRawSSTaskTopExeEnc`, `CRAW_ENC_SET_PARAM/START`) → IRQ về A9.
- **run36 CRMDM2 KHÔNG có dòng Sitter/Algs/CRaw nào** (grep = 0) ⇒ trong lần fail đó chưa hề chạm
  tới Sitter/CRaw encode (khớp với `cannot StartRawEncode` → RawEncode chưa start).

### 72.2 Log Sitter/Canon debug (`B:/Log.bin`)
- MovieDS::MovieCommon.c (0xE05B74xx..0xE05B79xx) có **log facility riêng**: file `B:/Log.bin`
  (0xE05B78F8), đăng ký category `sitterlog` (0xE05B790C) & `aidcheck` (0xE05B791C) qua 0xE085886E;
  mở file khi `[global 0xE05B78F4 + 0x38]` (64-bit) != 0 (0xE05B7504..0xE05B7530), dùng buffer
  16 MiB; ghi log qua 0xE0536E28.
- ⇒ Nếu bật được facility này (tìm flag/property set `[0xE05B78F4+0x38]`), **Sitter/CRaw logs** sẽ là
  nguồn dữ liệu quý (encode set-param/start/IRQ, lỗi CRaw). Đã thêm `Log.bin` vào
  `collect_crm_logs.sh` (copy card root `Log.bin` + grep Sitter/CRaw/Algs/CRAW_ENC).
- Fixme/next: tìm ai set flag bật Log.bin; nếu đơn giản (1 word RAM/1 patch) → bật trong build tới.

### 72.3 Hệ quả cho câu hỏi "R8 có làm CRM được không"
- ROM R8 **có đủ**: codec CRaw/AHD encode+decode, **firmware SITTER + command set CRAW_ENC_***,
  driver MMIO 0xD272xxxx/0xD2710000/Memif/Engine, CRX container lib, CRXW writer, Cvram/EDW/RawMovie,
  AlgsMgr, SitterKick/SitterInit. → Không có bằng chứng ROM R8 bị cắt CRM ở tầng firmware/codec.
- Cái còn thiếu chỉ là **gate phần mềm** (rawflag/arm/RawEncode start — đang thử `crm.arm=1`) và
  khả năng **sensor/ISP xuất RAW movie** + **HW block 0xD272xxxx có được clock/bật trên R8** hay không
  (fuse/strap ngoài ROM). Nếu RawEncode start được mà Bayer vẫn 0xFF/thấy lỗi Sitter → đó là câu trả lời
  HW; nếu Bayer có dữ liệu → CRM chạy.

### 72.4 Chi tiết log facility `B:/Log.bin` (để bật thử ở round sau)
- Struct điều khiển tại **RAM 0x4F20** (pool word 0xE05B78F4 = 0x4F20).
- Cờ bật (64-bit) tại **0x4F58/0x4F5C** (`[0x4F20+0x38]`): 0xE05B7504-7530 mở `B:/Log.bin` khi !=0
  (buffer 16 MiB). `0xE05B76BC/D6C2` ghi 0 vào 2 word này (đường **clear**); chưa tìm thấy đường set
  trong module MovieCommon — có thể do lệnh debug/property ngoài (PC/service hoặc module khác
  dùng literal 0x4F20 tại pool 0xE02B1D9C / 0xE1E38534). Nếu tìm được setter → patch 1 word để bật
  log Sitter/CRaw (category `sitterlog`/`aidcheck`).
- Log categories đăng ký qua 0xE085886E; ghi log qua 0xE0536E28.

## 73. ROM audit vòng 4 (round 90, 2026-12-17) — Algs/SitterInit chain, log0NN.log của Canon Algs, đối chiếu tài liệu cũ

### 73.1 Lưu ý: đã có tài liệu CRAW12/Sitter rất sâu từ trước (đừng làm lại)
- `analysis/R8_CRAW_RE_MAP.md` (1225 dòng): CRaw driver RE map (CRawEncInit/Set/ResourceInit, power/clock
  regs, IRQ, CRX header layouts, C-RAW 12-bit...), **Sitter (Xtensa) blob đã tách: `0xE1D11ECC`, load
  `0x60000000`, size `0x5A5F8`**, đã disasm bằng xtensa-esp32-elf-objdump (`CRAW12_REMAINING_RE.md`).
- `analysis/R8_CRM_RAW_MOVIE_RE.md` (170 dòng): kết luận CRM có thật trong ROM; R8 thiếu mode/row CRM;
  CRM dùng **type 0x10 / profile 0x11 (rate control)** → worker thứ hai `0xE0882946`/`QueEncIni 0xE08903C4`/
  Sitter queue; test vector `testAlgsUnitRecord 0xE07C1E5E` (5472×2886, bpp 12, stride 5648, 59.94p).
- `analysis/CRAW12_REMAINING_RE.md`: chi tiết Sitter 12→14, CMP1 nBits=12, desc fields...
⇒ §72 (Sitter firmware/commands) khớp tài liệu cũ; các round sau nên đọc các doc này trước khi soi mới.

### 73.2 Chuỗi AlgsMgr → Sitter (mới, phục vụ run tới)
- `0xE07B5134`: log **"SitterInit"** (class 33/Algs, lvl 3 — via 0xE086A8D8), dựng req 48 B
  {0x100000,2,0x200000,...,0x6000000} rồi gọi **`0xE0536E72`** (SitterKick/request) →
  "SitterInit" là **DM log** sẽ xuất hiện khi đường Algs/Sitter khởi tạo.
- Vùng Algs (0xE07B52D0..): strings **`Algs StartEncRequest FrameNo:%d`** (0xE07B5370),
  **`Algs StartEncRequest MainAddr:0x%08x%08x`** (0xE07B5390), `Encode(RAW)` (0xE07B5364),
  `Algs SpaceNotify(LL:%d LS:%d)` (0xE07B53C4), `I2iDmacInitializeSelectUnit` (0xE07B53F0),
  `PlgI2iDmacInit` (0xE07B540D), `testAlgsEncCompleteCBR Call...`, `AlgsFrameInfo Error`
  → đây là các log Anh sẽ thấy khi RawEncode/StartEncCRM chạy (kèm `MainAddr` = địa chỉ raw movie buffer).
- `0xE07B5134` (SitterInit req) có callers `0xE07BC172` (func 0xE07BC0A2, AlgsMgr) và
  `0xE07C1ECC` (func 0xE07C1E5E = `testAlgsUnitRecord`/"AlgsUnitRecord Start", caller 0xE07BC2A2).
- `Sitter is not booted` check `0xE05F41C4` được gọi từ **VCERequ / ENCDRWRAP_GetInputBuffer**:
  func `0xE05ACCAA` (strings `VCERequ:Frame %lld Last %d,%d`) & func `0xE05ADFAA`
  (`FreeCvramParam In %d %d`, `P_GetInputBuffer`, `ENCDRWRAP_GetInputBuffer NULL %d`) — tức EDW/Cvram
  lấy input buffer có kiểm Sitter booted. run36 không có log này (không rơi nhánh).
- **Canon Algs ghi log file `log0NN.log`**: strings `%02d.LOG` (0xE07B52D0) & `FIO_CreateFile(%s)`
  (0xE07B52DC) trong vùng Algs → file `log0NN.log` ở card root chính là log của Algs (Sitter/CRaw).
  Card trước đây có `log021..log026.log` (log026 26 B, 09:25) nhưng `collect_crm_logs.sh` chỉ copy
  `LOG*.LOG` nên **không lưu** vào `analysis/runs/`. Đã sửa script: copy thêm `log*.log`, in kích thước +
  strings (xem sau mỗi test).
  ⇒ **Round sau**: sau khi chạy Test #37/38, kiểm `log0NN.log` mới (nếu có) — có thể thấy Algs/Sitter logs
  (kể cả lỗi CRaw) mà DM không có.

### 73.3 Việc ROM còn có thể kiểm (rút gọn)
1. `log0NN.log` format & khi nào tạo (FIO_CreateFile trong Algs; có thể bật/tắt bởi debug flag nào?).
2. AlgsMgr message IDs: `0xE0845720` (gọi 3× trong StartEncCRM 0xE07BB066) → handler trong AlgsMgr
   (`Algs::AlgsMgrExec.c` 0xE08804A0/0xE0880A84) → `0xE0882946`/`0xE08903C4`/`0xE07B5134`.
3. Sitter boot state `[SitterMgr+0x74]`: ai set (boot flow / SitterInit) & R8 có boot Sitter khi vào Movie LV?
4. `0xE05F41C4` check: SitterMgr ptr & expected value — nếu không booted thì log; kiểm R8 hiện trạng.
5. Post-RawWidth blocker: `0xE0565AD8` (callback chung) / `0xE0690462`→`0xE0930EF8` / `0xE085A476`.

## 74. ROM audit vòng 5 (round 91, 2026-12-17) — 2 khối HW codec: Sitter top 0xD2710xxx (version 0x107F0249) & CRaw core 0xD2721xxx; CRaw job submit

### 74.1 Sitter/Codec HW init (`0xE05F41C4`, gọi từ VCERequ/ENCDRWRAP input-buffer)
- Đọc MMIO: `0xD2710000` (pool word 0xE05F43B4), offset `+0x74` → **version/ID reg `0xD2710074`**;
  so với hằng **`0x107F0249`** (0xE05F43B8). Nếu lệch → log **"Sitter is not booted"** (0xE0817EDE) +
  `0xE075689C(0xE05F43C0..., 0x270)` rồi vẫn tiếp tục init.
- Init: tạo event/flag (0xE086B848 với tên "SitterMainEvent"…) → lưu `[0x3D6F4+0x14]`; rồi ghi
  **`0xD2711000`** (control block):
  - `+0x00 |= 0x80003000`; `+0x04 &= ~0x3000`; `+0x08 &= ~0x3000`; `+0x14 |= 0x80003000`;
    `+0x30 = 0x3000`  (0xE05F4226..0xE05F424C).
  - (`[0xE05F4444]=0xD2711000`, `[0xE05F4448]=0x80003000`.)
- Callers: func `0xE05ACCAA` (`VCERequ:Frame %lld Last %d,%d`) & func `0xE05ADFAA`
  (`FreeCvramParam In %d %d`, `P_GetInputBuffer`, `ENCDRWRAP_GetInputBuffer NULL %d`).
  ⇒ Sitter HW bring-up nằm trong **EDW/Cvram input-buffer** (VCERequ / ENCDRWRAP). Nếu HW version lệch,
  log "Sitter is not booted" sẽ xuất hiện (qua 0xE0817EDE — cần xác định kênh log của hàm này).

### 74.2 CRaw job submit (`CRaw.c` func `0xE088D3E2`)
- `r1=[0x2BEC4]` (AlgsEnc table ptr); `ldrh r1,[r1,#8]`; nếu bit18 (`lsls #18`) bật:
  - `bl 0xE044F528`; `r4,r5` → **`[0xD2710040]=r4`, `[0xD2710044]=r5`** (64-bit job/buffer addr);
  - `dsb sy`; `[0xC1100730]=0` (pool 0xE088D680); `r0=0x08000000`; `bl 0xE05E1334` (func 0xE05E1286,
    vùng 0xE05E1xxx = CrxShare/CRaw); rồi `0xE08908E0(32)`.
- Callers: 0xE088D474, 0xE088D5D4, 0xE088D65E (trong `0xE088Dxxx` = CRaw.c).
- ⇒ **2 khối HW tách biệt**:
  - **0xD2710xxx** = codec/Sitter top (version 0xD2710074=0x107F0249; control 0xD2711000; job addr 0xD2710040/44; 0xD2710008 clock gate).
  - **0xD2721xxx** = CRaw encoder core (power 0xD2721000, clock gate 0xD2720008, status 0xD2721008/0xD272101c,
    IRQ/err — theo `R8_CRAW_RE_MAP.md` §9–11; các hàm 0xE089BE84..0xE089BF00, 0xE08D6C28/30/38).
- Liên hệ đường CRM: AlgsMgr (`SitterInit` 0xE07B5134 → `0xE0536E72`) + `StartEncCRM` → `AlgsMgrExec`
  → `CRawEnc` → `CRawInternal/Resource` → 0xD2721xxx (CRaw core) & 0xD2710xxx (Sitter job/version).
  Nếu Sitter/CRaw HW bị fuse trên R8 → sẽ lộ ở version reg 0xD2710074 (log "Sitter is not booted")
  hoặc CRaw clock/power poll (`0xD2721008` bit5) timeout; nếu HW có → encode chạy.

### 74.3 Việc kiểm tiếp
1. Kênh log của `0xE0817EDE` (Sitter/CRaw log) & `0xE0817C54` — có phải `sitterlog`/B:/Log.bin?
2. Ai gọi `0xE05F41C4` (VCERequ/ENCDRWRAP) trong flow run36 — lúc nào (EDW kind 3 input buffer);
   nếu Sitter chưa init lúc đó → log "Sitter is not booted" (không thấy trong DM → qua kênh khác?).
3. CRaw core clock/power (0xD2721xxx) hiện trạng trên R8: có thể thêm probe đọc 0xD2710074 / 0xD2721000
   từ module ML (MMIO read) để **xác nhận HW có thật trên R8** mà không cần chạy encode! (đề xuất build tới)

### 74.4 Đã thêm probe MMIO vào module (round 91, build chưa cài)
- `crm_probe_mmio()` trong `crm_exp.c`: đọc **0xD2710000/0074/1000/1004/1008/1014/1030** (Sitter/codec top)
  + **0xD2720000/0008/1000/1008/100C/101C/1064** (CRaw core) → ghi `CRM.LOG` dòng `MMIO SIT[...] CRAW[...]`
  tại ACTIVITY+30ms và mỗi 80 heartbeat. Mục đích: **xác nhận HW codec có thật trên R8** (Sitter version
  0xD2710074 == 0x107F0249?) mà không cần chạy encode; đồng thời thấy trạng thái clock/power CRaw.
- Build PASS 24/24, md5 mo `e0d99e91ce3ef84e16c925d384795a83` (chưa cài; thẻ vẫn bản `d0400ade` + arm=1).

## 75. ROM audit vòng 6 (round 92, 2026-12-17) — đường raw main addr vào ImgSche/sensor-mode combo; RAWBURSTSTANDBY & bảng "ILLEGAL COMBINATION"

### 75.1 Raw main addr → struct readout ImgSche → `0xE0CA315A`
- Trong `0xE0C9E348` (ImgSche ShootNormal): sau `0xE0CA4044` (0xE0C9E4C6), addr 64-bit được đọc lại
  `ldrd r0,r1,[sp,#152]` (0xE0C9E5E2) và ghi vào **struct readout tại `[sp+0x50]` (offset +0x40** so với
  struct base `sp+0x10`) — cùng các field khác (0xE0C9E5C0..0xE0C9E5F6: `0xE0731454`, [sp+0x88..0x90],
  [r4+4], `0xE0CA42B8` → [sp+0x40], [r4+8], [sp+0x98/0xA0/0xA8]).
- Toàn bộ struct đưa vào **`0xE0CA315A(r0=sp+0x10)`** (0xE0C9E5FC) — cũng được gọi từ 0xE0C9F054.
- `0xE0CA315A` gọi:
  - **`0xE07308C0`** (strings "GetMvPprchMode ILLEGAL LvCapMode:%d AspectRatio:%d", "ILLEGAL LvCapMode:%d Cfil:%d",
    "prchMode ILLEGAL LvCapMode..."), **`0xE0730C5E`/`0xE073105A`/`0xE07310B2`**, **`0xE073159A`**
    (strings "GetMvDafCaptureModeForRawBurstStandby…", "ILLEGAL COMBINATION RAWBURSTSTANDBY LvCapMode:%d DafMode:%d",
    "WAIT AspectRatio:%d RecFrameRate:%d"), **`0xE0C14310`**, `0xE0773xxx` (state getters), `0xE08414B8..`
  - Vùng `0xE07318xx..0xE0731A38` chứa các **validator combo mode**: "ILLEGAL COMBINATION FACTORY/LvCapMode:%d
    DafMode:%d", "ILLEGAL COMBINATION RAWBURSTSTANDBY…", "ILLEGAL COMBINATION WAIT AspectRatio:%d RecFrameRate:%d".
  - ⇒ Raw main addr được nhúng vào struct cấu hình readout của ImgSche, rồi đi qua tầng **chọn combo
    LvCapMode/DafMode/AspectRatio/RecFrameRate** (có cả nhánh **RAWBURSTSTANDBY** — R8 có RAW Burst ảnh tĩnh,
    dùng readout raw) trước khi tới sensor/ISP.
- run36 DM **không có** dòng "ILLEGAL COMBINATION"/"ILLEGAL LvCapMode"/"Unsupported LvCapMode" ⇒ combo mode
  đã qua (không bị chặn ở tầng mode-combo); ngoài ra `0xE0C22908 "Unsupported LvCapMode[%d]"`,
  `0xE0C66FB0 "CapModeChange NextLvCapMode[%d]"` (ImgSche) cũng không xuất hiện.
- **Hệ quả**: để sensor thực sự ghi vào buffer Bayer, cần (a) RawEncode worker chạy (arm — đang thử),
  (b) struct readout có main addr (đã có) & combo mode hợp lệ (đã qua), (c) sensor/ISP ở mode xuất raw
  (RAWBURST/raw-movie). Nếu RawEncode start mà Bayer vẫn 0xFF → soi tiếp nhánh "RAWBURSTSTANDBY"/raw
  readout trong 0xE073xxxx & xem có cần bật cờ mode nào không.

### 75.2 Việc còn lại cho round sau
1. Trong `0xE0CA315A` / các callee 0xE073xxxx: tìm nơi đọc field struct+0x40 (main addr) & truyền vào
   sensor/DMA (có thể qua `E0C14310` hoặc wrapper 0xE077..); xác nhận sensor raw-output enable.
2. Nhánh "RAWBURSTSTANDBY" (`0xE0731940..0xE0731A38`) & combo table tương ứng: RAW Burst ảnh tĩnh có
   dùng cùng readout raw? Nếu có, có thể tận dụng cơ chế đó cho CRM (hoặc xác nhận R8 hỗ trợ raw readout).
3. `0xE0817EDE` (kênh log "Sitter is not booted"/CRaw/Algs) — xác định có ghi DM/B:/Log.bin không.
4. AlgsMgr message ids (`0xE0845720` ×3 trong StartEncCRM) → handler → `0xE0882946`/`0xE08903C4`/`0xE07B5134`.

## 76. ROM audit vòng 7 (round 93, 2026-12-17) — kênh log của Sitter/CRaw/Algs (không phải DM); AlgsMgr msg 4/1; dispatch readout 0xE0CA315A

### 76.1 `0xE0817EDE` = logger riêng (không vào DryosDebugMsg/DM ring)
- Prologue: `push {r0..r3}`; `r9=r0` (mã/ký tự, vd 0x52='R', 0x56='V', 0x82, 0xCB), `r5=r1` (**descriptor/context**),
  format qua `0xE095BF92` (vsnprintf-like, `[sp+0x68]` = 5th arg), rồi vòng `0xE0817F12` gọi **`0xE0817CD8`**
  cho từng phần; `0xE0817CD8`/`0xE0817C54` kiểm magic `[desc+0]/[desc+4]` (0xE081805C/0xE0818060),
  `[desc+0x16]==1`, mode `[desc+0x18]` (1/2), ghi vào **buffer vòng** `desc+32` (wrap ngược về `desc+32`
  khi đầy; `[desc+0x1c]` = offset ghi) ⇒ **ring-buffer logger** chứ không phải DryosDebugMsg.
- ⇒ Các log gọi qua 0xE0817EDE (CRaw/Algs/Sitter: `CRaw/AHD/CRawEnc.c`, `SITTER : ...`, `Sitter is not booted`,
  `Algs StartEncRequest`…) **không nằm trong DM ring** → CRMDM2 không có dòng Sitter/Algs/CRaw nào (khớp
  run36 grep = 0!). Muốn đọc: cần lấy ring-buffer của logger (descriptor lấy từ global, vd `[0x2BEC4+4]`…) —
  có thể dump từ ML nếu xác định descriptor/rd; hoặc dùng `B:/Log.bin` (MovieCommon logger khác).
- Vùng `0xE1D1xxxx` (Sitter fw) có `Dry[Sitter]>` (0xE1D22D8C) — đường log phía Sitter.

### 76.2 AlgsMgr message (0xE0845720) — StartEncCRM gửi gì
- `0xE0845720(handle, a1, a2, a3, [sp+0x20]=a4)`: kiểm `[handle]` == magic (0xE0845840); alloc node 16 B
  (`0xE01FE40C`); `[node+0]=a1`, `[+4]=a2`, `[+8]=a3`, `[+12]=a4`; post vào queue `[handle+0x10]` qua
  **`0xE083F5AE`**; trả 0/7/1 (lỗi log 0xE0845888). (Đây là IPC/msg chung, nhiều caller 0xE010xxxx..)
- **StartEncCRM 0xE07BB066** gửi:
  1. `a1=r6`, **`a2=4`**, `a3=r8` (bản copy 24 B của struct `r4`), `a4=24` → **msg id 4, payload 24 B**
     (kèm `bl 0xE056568C` = writer callback setter; `[r5+0x680]`).
  2. `a1=r6`, **`a2=1`**, `a3=[r5+0x450]` (`[r5+0x450]` = MVR+0x450), `a4=0` → **msg id 1**.
  3. `a1=r6`, **`a2=1`**, `a3=[r5+0x6e4]`, `a4=0` → **msg id 1** (nếu `[r5+0x6e4]!=0`).
- ⇒ Cần giải msg id **4** (24B payload: giống struct `r4` = {.., r4+0/8/16...}) & **1** (con trỏ buffer) trong
  AlgsMgr task (`Algs::AlgsMgrExec.c` 0xE08804A0/0xE0880A84 / `AlgsMgrNotify` 0xE0A2D29C) để biết chúng
  kích hoạt SitterInit/StartEncRequest hay chỉ thông báo.

### 76.3 Dispatcher `0xE0CA315A` (nhận struct readout của ImgSche)
- Log `0xCB` (203) rồi rẽ theo **`[param+4]`**: `==2` → `0xE0CA2F12` (+ `0xE0CA1822`);
  `==0` → `0xE0774CC6`? nếu ≠0 → `0xE0CA25AA`, nếu =0 → `0xE0CA2256`; khác → `0xE0CA1E3A` +
  `0xE0CA1822`; cuối cùng `[param+0]` → `0xE07745FC(param+0+0x324)` & `0xE0C98B6E(param+0)`.
  (field +0x40 = raw main addr chưa thấy đọc trực tiếp trong 0xE0CA315A → nằm trong callee 0xE0CA1E3A/2256/
  25AA/2F12; cần soi tiếp nếu cần.)

## 77. ROM audit vòng 8 (round 94, 2026-12-17) — descriptor ring-buffer logger (magic 0x44476B46/0x4C6F6731) & probe Algs ctx

### 77.1 Logger ring-buffer `0xE0817CD8`/`0xE0817C54`
- Descriptor bắt đầu bằng **magic 2 word: `0x44476B46` + `0x4C6F6731`** (0xE081805C/0xE0818060; ASCII "FkGD"/"1goL").
  `0xE0817C54(r0=desc, r1=?, r2=mode, r3=?)`: kiểm magic, `[desc+8]==desc` (self), `[desc+0xc]`, `[desc+0x16]==1`,
  `[desc+0x18]==r2`, `[desc+0x1a]==r3`; nếu chưa có → set `{magic1,magic2}`, `[+0xc]=r1-32`, `[+0x16]=1`,
  `[+0x18]=r2`, `[+0x1a]=r3`, `[+0x1c]=0`, `[+0x1e]=?`, rồi `0xE08693C8(desc, 32)` (init buffer).
- `0xE0817CD8(r0=char, r1=desc, r2=dest)`: kiểm magic; `buf=desc+32`; `end=buf+[desc+0xc]`;
  `wp=buf+[desc+0x1c]`; ghi char/format (mode `[desc+0x18]` 1: decimal? 2: hex bytes; vsnprintf 0xE095BF92
  đã format chuỗi) và **wrap về buf** khi tới end; cập nhật `[desc+0x1c]`; `[desc+0x1a]` là count/mode?
  → đây là **ring-buffer log thật** cho Algs/CRaw/Sitter (`0xE0817EDE` = print wrapper).
- `0xE088D418` (CRaw init): `ctx0=0xE04EC4E0(0)`, `ctx1=0xE04EC516(0)`, `r4=0x2BEC4`;
  `[r4+4]=[0x2BEC8]=0xE04EC4E0(0)`; gọi `0xE0817C54(r0=[0x2BEC8], r1=ctx1, r2=1, r3=0xE219F3E4)` → đăng ký logger
  vào context tại `[0x2BEC8]`; sau đó log qua `0xE0817EDE(0x52,'R'=r0, r1=[0x2BEC8], ...)`.
  ⇒ **Logger context/ring nằm quanh `[0x2BEC8]`** (AlgsEnc context) — có thể đọc từ ML!

### 77.2 Đã thêm probe `crm_probe_algs()` (build round 94)
- Đọc `0x2BEC4` (AlgsEnc table), `0x2BEC8` (Algs ctx/logger), `0x46E4` (resource table base) + dump 8 word
  đầu của `[0x2BEC4]` & 14 word đầu của `[0x2BEC8]` → `CRM.LOG` dòng `ALGS g2BEC4=.. g2BEC8=.. g46E4=.. |T:.. |C:..`
  tại ACTIVITY+30ms. Từ đó xác định vị trí ring (buf=desc+32, size=[+0xc], ofs=[+0x1c]) → build sau sẽ dump
  **text log Sitter/CRaw/Algs** (thứ DM không có).
- Build PASS 24/24, md5 mo `99bf8242aff0025060421a5f4e8988b1` (chưa cài; thẻ vẫn `d0400ade`+arm=1).

## 78. ROM audit vòng 9 (round 95, 2026-12-17) — thư viện IPC/msg chung; các vùng ROM phụ (Sitter fw, bảng resource Algs/Sitter)

### 78.1 0xE0845720 là thư viện IPC chung, không phải AlgsMgr riêng
- Kiểm `[handle]` == `*(0xE0F3A834)`; pool 0xE0845840 → 0xE0F3A834 → word 0xE22EB368 = con trỏ tới
  chuỗi **"TaskClass"** → object handle có word0 = type-name ptr ("TaskClass").
- Node 16 B `{a1,a2,a3,a4}` cấp qua `0xE01FE40C`; post vào queue `[handle+0x10]` bằng `0xE083F5AE`;
  vùng 0xE083F2xx–0xE083F5EC là **queue/message lib chung** (nhiều caller 0xE010xxxx, 0xE011xxxx, 0xE02Axxxx).
- `StartEncCRM 0xE07BB066`: handle = `[r7+24]->[r0+4]`; gửi **msg 4** (24 B payload = copy struct `r4`) &
  **msg 1** ×2 (arg = `[r5+0x450]`, `[r5+0x6e4]`). Handler id 4/1 nằm trong consumer của queue đó (chưa
  định vị được — cần trace caller `0xE083F4C6`/`0xE083F51C`/0xE083F5EC theo handle; có thể là AlgsMgr task).

### 78.2 Các vùng ROM phụ (ngoài full.dis 0xE0000000..0xE0E00000)
- `0xE1D11ECC..+0x5A5F8` = **Sitter (Xtensa) fw blob** (theo CRAW12 docs); `0xE1D10000+` còn strings SITTER/CRaw.
- `0xE1E2xxxx`: LvCom/settings strings (vd `--LvComRawMovieMode` 0xE1E2D2F4, `MEMBER_SITTER_*`?).
- **0xE22E0000–0xE2400000: bảng type-name/resource-name (~8.000 strings)**: class/task names (`TaskClass`,
  `Container`, `AlgsMgrState`, `AlgsMgrDecState`), `[ALGS]`, và **resource bộ nhớ cho Algs/Sitter**:
  `USER_ALGS_CH1_A..E`, `USER_ALGS_CH3_A..E`, `USER_ALGS_CH1/3_*_EX`, `USER_SITTER_ROM`,
  `MEMBER_SITTER_DRAM_IF`, `MEMBER_SITTER_WORK`, `MEMBER_SITTER_PROGRAM`, `HERMES_SITTER` (0xE1E367A4/0xE230FE34).
  Ngoài ra `FA_GetCrawBuf`/`FA_SetCRawBitNum` chỉ là tên hàm trong bảng.
  ⇒ R8 ROM có **định nghĩa resource bộ nhớ cho Algs/Sitter** (thêm bằng chứng HW/firmware codec có mặt).
  Không có class name "CRM"/"CRX" trong bảng (chỉ `fmReadPTPCRMFromFile` — đọc CRM qua PTP).

### 78.3 Ghi chú cho các round sau
- Có thể dump toàn bộ bảng tên 0xE22E0000+ (đã có strings) để kiểm thành phần nào R8 đăng ký (vd tìm
  "Sitter", "CRaw", "H264/HEVC", "RAW"). Chưa thấy tên nào liên quan "CRAW mode" / sensor mode.
- Handler msg 4/1 của StartEncCRM; consumer queue "TaskClass" (0xE083F4C6/0xE083F51C/0xE083F5EC).
- Logger ring (mục 77) — probe `crm_probe_algs` sẽ cho vị trí ring; sau đó dump text Sitter/CRaw/Algs.

## 79. ROM audit vòng 10 (round 96, 2026-12-17) — logic set rawflag (`0xE0A9D6E2`): combo nào cho bit0 (CRM) vs bit1 (MP4)

### 79.1 Hàm set rawflag `0xE0A9D6E2(r0 = trỏ struct tham số P)`
- `r1 = [ctrl=*(0x8E60)]`; đọc các byte của P:
  - `P+0x31`, `P+0x32`, `P+0x33` = 3 cờ "mode" (0/1);
  - `P+0x08`, `P+0x14`, `P+0x20` = 3 mã tương ứng (so với **10**);
  - `P+0x28` (u16) — bit11 (test `lsls #20`, bit31) = cờ "buộc non-raw".
- Logic:
  - Đặt **bit1** (rawflag |= 2) nếu: (0x31==1 && 8!=10) **hoặc** (0x32==1 && 0x14!=10) **hoặc** (0x33==1 && 0x20!=10)
    → nhánh 0xE0A9D712 (`orr #2`; **đây là chỗ patch `0xE0A9D714` của module: #2 → #1**).
  - Đặt **bit0** (rawflag |= 1) nếu: (0x31==1 && 8==10) **hoặc** (0x32==1 && 0x14==10) → nhánh 0xE0A9D736
    (`orr #1`); sau đó nếu `P+0x28` bit11=1 → **xoá bit0, đặt bit1** (0xE0A9D744-4C) → ưu tiên non-raw.
  - (Cả 3 cờ =0 → không đặt bit nào; nhánh bit0 chỉ khi 0x31/0x32 với mã 10.)
- ⇒ **rawflag bit0 (CRM/raw) của Canon được quyết định bởi combo trong struct P** (r4+0xA48 của object movie):
  phải có `P+0x31==1 && P+0x08==10` (hoặc 0x32/0x14). Giá trị **10** là mã "raw movie"; nếu R8 record settings
  không bao giờ đặt mã 10 ⇒ Canon luôn đặt bit1 → patch #1 của ta là cách ép; nếu tìm ra field nguồn
  (writer của P+8/+0x14/+0x20 & P+0x31..33) thì **có thể set đúng dữ liệu để Canon tự bật bit0** (sạch hơn patch).
- Callers của 0xE0A9D6E2:
  - `0xE0720D80` (func `0xE0720D12`): `r0 = r4 + 0xA48` (r4 = object movie/rec; trước đó: `[r4+0x94]==129`,
    `0xE079EDD4()!=8`, clear bit6 `[r4+0x88]`, clear bit2 `[r4+0x1a0]`, `0xE0516E80(r4)`,
    `0xE0845384([r4+8], 11)`, rồi `0xE0A9DB14([r4+0x28])`).
  - `0xE0721CFE` & `0xE0721D9A` (func `0xE0721A08`).

### 79.2 Việc ROM còn kiểm được (round sau)
1. Ai ghi `P+0x08/+0x14/+0x20` (mã 10) & `P+0x31/+0x32/+0x33` (cờ) trong struct tại `obj+0xA48` — nếu map được
   tới record-settings/property thì có thể set **raw movie data** đúng cách (không cần patch rawflag),
   hoặc xác nhận R8 firmware không có nguồn mã 10.
2. `P+0x28` bit11 — nguồn set (cờ chặn raw).
3. Logger ring (probe `crm_probe_algs` trong build `119426b4`/`99bf8242`) → dump text Sitter/CRaw/Algs.

## 80. ROM audit vòng 11 (round 97, 2026-12-17) — rawflag được MovieControl (MC) recompute từ "MovieParam"

- Vùng `0xE071F000..0xE0728000` = **MovieControl (MC)** state machine: strings `McSave[MOVREC/Starting/MovieParam/
  PreShot/RawBurst/PoModeChangeWait/DispType/...]`, `CheckRecReady`, `CheckRecStop`, `ModeChange`,
  `SaveRecReady`, `RecStop`, `McCompOK`, `Count`… (+ `McSave[DispType]`, `PermitLvStart`…).
- Caller của rawflag-setter `0xE0A9D6E2` (mục 79) đều nằm trong **MC**:
  - `0xE0720D80` — func `0xE0720D12` (MC event/callback, không có caller trực tiếp → gọi qua bảng event;
    context: `[r4+0x94]==129`, `0xE079EDD4()!=8`, clear bit `[r4+0x88]`, clear `[r4+0x1a0]` bit2,
    `0xE0516E80(r4)`, `0xE0845384([r4+8], 11)`, `0xE0A9DB14([r4+0x28])`) → gọi setter với **`r0 = r4+0xA48`**.
  - `0xE0721CFE` & `0xE0721D9A` — func `0xE0721A08` (caller `0xE0724134`) → gọi setter với `r0 = r6`.
- ⇒ **rawflag (CRM/MP4) được MC tính lại từ "MovieParam"** (struct P = `r4+0xA48`/`r6`) tại các event
  RecReady/ModeChange/CheckRecReady (và có thể cả lúc chuyển mode). Các field P+0x31..33 / P+8 / P+0x14 /
  P+0x20 / P+0x28 bit11 chính là dữ liệu MovieParam của MC.
- Hệ quả:
  - Patch `0xE0A9D714` (#2→#1) tác động đúng tại chỗ MC set rawflag (khi mode/rec event chạy) — khớp
    quan sát rawflag 0x02 lúc status → 0x03 lúc REC (bit0 được set thêm).
  - Muốn **tự nhiên** (không patch) thì phải đưa code 10 vào đúng field MovieParam (P+8/+0x14/+0x20) — cần map
    field đó về record-settings/property (MC "MovieParam" chính là nguồn). `McSave[MovieParam]` log có thể
    in giá trị — hữu ích nếu bật.
- Vùng MC còn chứa `McSave[RawBurst]`, `McSave[PreShot]` → MC cũng quản RAW Burst (đường raw ảnh tĩnh) —
  có thể tham chiếu cách MC xử lý raw readout.

### 80.1 Việc còn kiểm được
1. Map field MovieParam (P+8/0x14/0x20/0x31..33/0x28) ↔ record settings/property; xem R8 có nguồn code 10
   không (nếu có → set property đúng để Canon tự bật rawflag bit0).
2. MC event nào gọi 0xE0720D12/0xE0721A08 (event table / callers 0xE0724134): xác nhận thời điểm rawflag
   được set (trước REC? lúc RecReady?) — trùng với st18/st8.
3. Dump ring logger (probe `crm_probe_algs`) & `log0NN.log`/B:/Log.bin khi có test mới.

## 81. ROM audit vòng 12 (round 98, 2026-12-17) — "MovieParam" (52 B) của MC được copy từ MVR; nguồn combo rawflag

- MC lưu MovieParam (struct P, 52 B = 0x34) tại `mc_obj+0xA48`; các chỗ **copy 52 B** vào đó:
  - `0xE0725B82` & `0xE0725C4E`: `r1 = 0xE0537470() + 0x1CC` → `memcpy(mc+0xA48, r1, 0x34)`
    (sau đó `0xE05374BA()`; `0xE071F0C4` cũng `r1 = 0xE0537470()+0x1CC`).
  - `0xE071DB26`: nguồn `[r5+4]` → copy 52 B vào `mc+0xA48` rồi gọi `0xE071B2A0(mc, P)`.
- **`0xE0537470`** = lấy MVR instance/ctx: `base=[0xE0537588]`; `idx=[[base]+0x74]+0xF0`;
  nếu idx==-1 → assert (line 154, 0xE05375B8); gọi `0xE0537390(idx)`; trả `[[base]+4*idx]+4`.
  ⇒ nguồn MovieParam = **MVR record-param block tại `MVR_instance+4+0x1CC` (≈ ctx+0x1D0)**.
- ⇒ Chuỗi dữ liệu: **record settings (row/property) → MVR param block (+0x1CC/+0x1D0) → memcpy → MC
  MovieParam (mc+0xA48) → rawflag setter 0xE0A9D6E2** → bit0/bit1 (mục 79) → LvEncode ctrl+0x6C.
  Muốn Canon **tự** bật rawflag bit0 (không patch 0xE0A9D714): phải đặt đúng dữ liệu trong MVR param block
  (nguồn từ record settings row/property) sao cho `P+0x31==1 && P+0x08==10` (hoặc P+0x32/P+0x14).
- Việc tiếp: map `MVR param +0x1D0` (52 B) ↔ record settings row (0xE052A198 copy row+0x374..0x37F vào
  ctx+0x264..0x2AC) / property; tìm field tương ứng P+8/+0x14/+0x20 & cờ P+0x31..33; xem R8 có nguồn
  giá trị 10 không (nếu có → set property đúng thay vì patch rawflag).

## 82. ROM audit vòng 13 (round 99, 2026-12-17) — call NGAY SAU `RawWidth` = `GetStorageReserveSpace` (chờ event flag) + nghi FS contention

### 82.1 Call sau RawWidth trong 0xE06958E4
- 0xE06958E4: `FBMargin` (0xE0695974) → `0xE0694CA0` (0xE0695986) → `0xE06953D2` (0xE069598C,
  log `crxwInitializeCrxLibParam`/`RawWidth`) → **`0xE0699F48`** (0xE069599C) → `0xE0699EF8`
  (0xE06959A8) → `0xE0690462` (0xE06959B2) → `0xE08528D8` (0xE06959B8) → `0xE0565AD8` (0xE06959CE).
- **`0xE0699F48` → `0xE05B7F8E` = `GetStorageReserveSpace`** (thấy string `GetStorageReserveSpace` 0xE05B80C4):
  - tạo event flag tên `"GETCELENDER"` (0xE05B80B4) bằng `0xE086B848`;
  - gọi **`0xE089FE42(r0=256, r1=0, r2=0, r3=callback 0xE05B7F79, stack={&local, flag})`** = gửi request
    (GIPO/GERO event-router) tới service; callback 0xE05B7F78 (copy 40B & free).
  - `0xE086C40C` (check), `0xE086C384` (**wait event flag — blocking!**), rồi `0xE0A1E358(&local+4)` và
    ghi kết quả `[r6]=...`.
  - ⇒ **ngay sau RawWidth, MovieRecorder chờ `GetStorageReserveSpace` trả lời**. Nếu service không đáp →
    treo đúng tại đây (khớp run36: DM dừng ngay sau RawWidth, không CRASH/assert).
- Service phía sau: vùng **`0xE0AB3Cxx` = FileManager (FM)** (`FM_GetDispClipName`, `%s(0x%x, 0x%x)`),
  các string lỗi: `GetStorageReserveSpace`, `%s CurMedia:%d Illegal`, `(CurMedia:%d) Card Error`,
  `Illegal Param`, `Not Supported`, `Not Card Attach`, `FIO_GetDriveName`, `FIO_GetCardInfo`.

### 82.2 Bằng chứng FS chậm/nghẽn đúng lúc đó (run36, DM sub0)
- `@crm_hang` FIO của module:
  - `11971.482 Remove(CRMDM2)` → `11976.491 Create(CRMDM2)` (**5,0 s**) → `11983.558 Close` (**12,1 s** tổng)
  - `11984.643 Open(CRM.LOG)` → `11988.518 Close` (**3,9 s** cho 1 dòng log!)
- Canon trong cùng lúc: `11975.473 MainEventHandler PROP_ACCESS_REMAIN`, `11977.363 @CtrlSrv ExFAT_WoL(B)`,
  `11983.185 srmAllocateMovieStoreageResource`, `11983.299 CRXW_CreateMovieFileStart`, `11989.356
  FM_CreateMovieFileStart`, `11989.6 FIO_GetCardInfo`, `11989.94 FCS_GetXmpDataSize/GetCMTHeaderSize`,
  `11989.970 RawWidth`.
- ⇒ FS/ExFAT **rất chậm hoặc bị chiếm** trong 11971–11989; `GetStorageReserveSpace` (cần FIO/FS) có thể
  chờ lâu/không xong → treo tại event wait; **không loại trừ nguyên nhân do chính module ghi FIO
  (CRMDM2 17 KB + CRM.LOG) tranh chấp FS** trong đúng cửa sổ này.

### 82.3 Thí nghiệm quyết định: `crm.quiet`
- Thêm config **`crm.quiet`** (build round 99, md5 mo `6009c05be049d794dae664fa0f56bf81`):
  nếu 1, `crm_hang_task` **không ghi FIO nào** trong ACTIVITY/heartbeat (bỏ hết `crm_log_line` +
  `crm_dump_dm_ram`; probe RAM/MMIO vẫn chạy nhưng không ghi log).
- `prepare_crm_card.sh` thêm `--quiet 1`; đồng thời xoá `CRMDM2.LOG` cũ khi prep (trước đây không xoá).
- Cách chạy Test #38: `--quiet 1 --arm 1` (giữ nguyên patches). Kết quả:
  - **Có `.CRM` / qua RawWidth** ⇒ thủ phạm là **FIO logging của module tranh chấp FS** (không phải Canon).
  - **Vẫn dừng sau RawWidth** ⇒ lỗi Canon/FS (GetStorageReserveSpace/FM/ExFAT) — cần soi FM service
    0xE0AB3xxx / logs ring FM / thử thẻ khác / giảm tốc.

## 83. Run37 (arm=1, build d0400ade) — kết quả & sửa lỗi trigger/dump (round 100, 2026-12-17)

### 83.1 Dữ liệu run37 (analysis/runs/run37)
- Card: module md5 `06e599c8` = `d0400ade`; autoexec cũ (commit trên CRASH = e8f23c83).
- `CRM.LOG` (60 dòng):
  - `small-p20 patch: applied: ... p22sz=0A000000` (Pool22 160 MiB OK);
  - **`arm LvEncodeController raw (st+18=1): ctrl=0x014FABA4 st(+18) 0 -> 1 st(+8)=1 rawflag=0x02`**;
  - status: `LvEncodeController *(0x8E60)=0x014FABA4 ... st(+18)=1`;
  - **`ML RECORDING=1 t=10 row=03/0C/idx=4 rawflag=02 st8=1 st18=1 s60=0`** → đây là **trigger GIẢ**:
    code cũ coi `rs18==1` là REC, mà arm=1 làm `ctrl+0x18=1` ngay từ FULL SETUP → dump sớm & `dump_done=1`;
  - `ACTIVITY start t=11 ... rawflag=03 st8=1 st18=1 s60=0 ck=3/0 edw=0CAFA000` → **st8 vẫn =1**;
  - sau đó **không còn gì** (không BAYER/MMIO/heartbeat) — task kẹt FIO / camera đứng.
- `CRMDM2.LOG` = snapshot sớm (~11118, trước chuỗi Canon): sub1 entry cuối `10852 mvrChangeAckCBR : Rawmovie`;
  sub0 có `@GuiMainTask ... CRM.LOG` (FULL SETUP FIO mất ~15 s: 11100→11115) & `@crm_hang Open/Close` 11115.36→11118.17 (2,8 s).
- `DCIM`: **không có `.CRM`** (MVI mới nhất vẫn MVI_7736 01:42). `CRASH99`/`CRDM99`/root `CRDM` **là cũ**:
  root CRDM khớp run35 (`FBMargin 10415.256`, `CpuMem ... MovCrxWriter.c`; run35 FAILVALS rem=11947K can=32768K);
  CRASH99 commit e8f23c83. ⇒ Không có crash mới ở run37; run37 **không kết luận được** về `cannot StartRawEncode`.
- **ROM gate nói rõ**: `0xE0A9E706` cần `rawflag bit0=1` ✓, **`ctrl+8==0`**, `ctrl+0x18!=0`. Run37: arm=1 → `ctrl+0x18=1` ✓
  nhưng **`ctrl+8` vẫn =1** (arm không ghi +8) ⇒ phải thêm **`crm.lv_stop=1`** (FULL SETUP ghi `ctrl+8=0`) — chưa từng thử
  tổ hợp `arm=1 + lv_stop=1` trên máy.

### 83.2 Sửa code (round 100)
1. **Trigger REC thật**: đổi `if ((rec || rs18 == 1) && !rec_seen)` → `if (rec && !rec_seen)` (không coi arm là REC).
   ACTIVITY branch vẫn tự dump/probe → không bị `dump_done` chặn oan.
2. **`crm.quiet=2`** (thí nghiệm FS contention): không ghi FIO nào trong ACTIVITY/heartbeat; **chỉ 1 lần dump
   CRMDM2 sau `ACTIVITY + 4000 ms`** (lúc Canon đã chạy xong/đứng) → tránh tranh chấp FS nhưng vẫn bắt được
   toàn bộ chain + FAILVALS + bảng pool.
   (`crm.quiet=1`: không FIO gì cả; `=0`: như cũ.)
3. Build PASS 24/24, md5 mo `3ded3c8569d9c5aaf2f34eb9c8028d5b`.
- Lệnh cài cho Test #38:
  `--enable 1 --pool-target 10 --pool20 1 --small-p20 1 --rawpath 1 --skip-algs 0 --crash-rec 1 --arm 1 --lv-stop 1 --quiet 2`
  Kỳ vọng: (a) `st8=0`, `st18=1`, rawflag=03 → nếu gate pass: log `send StartRawEncode`/`SitterInit`/`Algs StartEncRequest`
  (hoặc lỗi cụ thể); (b) CRMDM2 tại +4 s cho biết chain/FAILVALS/pool; (c) có `.CRM` hay không.

## 84. Review trước Test #38 (round 101, 2026-12-17) — sửa quiet=2 & rủi ro

- Phát hiện & sửa:
  1. Dump quiet=2 ở ACTIVITY+4 s **quá sớm** (chuỗi Canon từ ACTIVITY/SetIns → RawWidth ~70 s: run36
     11919.4→11989.97; run22/27 ~60 s từ mvrRecStart → FirstExposure). → poll Pool22 used mỗi 50 ms; trigger
     khi `used ≥ 45 MiB` (chunks 32 MiB của CRXW sau FBMargin; run36 18924K→129841K) + `msleep(400)` rồi dump
     1 lần; cửa sổ **120 s** (từng để 60 s → hụt).
  2. Thêm `crm_state_snap[8]` + dòng `STATE ctrl/st8/st18/s60/rawflag/edw/ck/p22` vào header CRMDM2.
  3. Probe MMIO/ALGS/Bayer chỉ chạy khi `quiet=0` (quiet=2 chỉ dump RAM; tránh đọc MMIO Sitter/CRaw lúc chưa init).
  4. Build: md5 `ce62994618c70dab867938666e720f61` (commit `ce629946`), PASS 24/24.
- Rủi ro: `lv_stop=1` có thể bị ghi đè/khác nhánh; autoexec thẻ cũ (`1f5aedb6…`) vs `sd_card` (`41fd70be…`) —
  sau khi cài kiểm md5; `rec` có thể không bao giờ =1 cho movie (đã bỏ trigger giả `rs18==1`).
- Cây quyết định nếu vẫn `cannot StartRawEncode`: `st8=1` ⇒ lv_stop bị ghi đè (thử `arm_gate_patch`/tìm writer
  ctrl+8); `st8=0,st18=0` ⇒ arm bị clear; rawflag mất bit0 ⇒ MC/MovieParam. Nếu có `.CRM` ⇒ qua gate & sensor
  ghi → kiểm Bayer probe ở lần sau (quiet=0).

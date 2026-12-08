# Canon EOS R8 (1.5.0) — RF lens: từ lúc gắn lens đến lúc AF chạy (end-to-end)

> **Mục tiêu:** mô tả *toàn bộ chuỗi* từ khi lắp lens RF vào mount → cấp nguồn → bắt tay → đọc danh tính lens → dữ liệu DAF → state machine AF → lệnh drive motor (EMD) → báo hoàn tất, **kèm địa chỉ/chuỗi bằng chứng trong ROM `gang100.bin`** và **lớp ML mà ta điều khiển được**.
>
> **Nguồn:** `qemu_model/flash/gang100.bin` (R8 `1.5.0`, base `0xE0000000`), `sd_card/ML/MODULES/R8_150.sym`, source ML trong `ml_build_r8_150/`.
> **Mức tin cậy:** mọi địa chỉ trong tài liệu này đều **đã quét trực tiếp từ ROM** (chuỗi `.c` / log format / literal). Trừ khi ghi rõ *"suy luận"*, đó **chưa phải** entry-point của hàm — mà là **vùng code chứa hàm đó** (vì Canon để `__FILE__` + format string trong rodata cạnh code).

---

## 0. Sơ đồ tổng thể

```
┌──────────────────────────── NGƯỜI DÙNG / APP ────────────────────────────┐
│  Half-press (SW1)   ·   Touch AF   ·   Servo AF   ·   ML lens_focus()    │
└───────────────────────────────────┬──────────────────────────────────────┘
                                    │ property 0x80050013 / 0x80050014
┌───────────────────────────────────▼──────────────────────────────────────┐
│  TẦNG APP/AF  (DIGIC X, CPU0/CPU1)                                       │
│  LvCtrl::AfStart → Tvaf::DAFController → Tvaf::DAFDriveAndSampling       │
│  → Tvaf::DAFGenericFocusDrive → Tvaf::LensCommInterface (speed EF/RF)    │
└───────────────────────────────────┬──────────────────────────────────────┘
                                    │ Lens command (EF/RF opcode)
┌───────────────────────────────────▼──────────────────────────────────────┐
│  TẦNG LENS-CPU  (DIGIC side)                                             │
│  Lens::LensDeliver.c · Lens::LensCPUCom.c · Lens::EFComBuff.c            │
│  task: LensDeliverTask / LensCPUComTask / EFComBufCyclic                 │
│  telemetry: L_ID EF/RF · L_DRVCNT · L_ADP[1/2] · emd_state · min/max spd │
└───────────────────────────────────┬──────────────────────────────────────┘
                                    │ MIF / FSCU / UART  (bus tới lens)
┌───────────────────────────────────▼──────────────────────────────────────┐
│  TẦNG RELAX / MECHA firmware  (ảnh Camif, 0xE3E6xxxx)                    │
│  EFLensLib.c:  Handshake · MoveEMD(0x13H/0x31H/0x3A19H) · StopEMD        │
│  [RF-POW] · RF:emdDrvTime · EMD STILL MOVING · D1P aperture              │
└───────────────────────────────────┬──────────────────────────────────────┘
                                    │
                              ┌─────▼─────┐
                              │  RF LENS  │  motor EMD + DAF sensor + EEPROM
                              └───────────┘
```

---

## 1. Stage 1 — Gắn lens: nhận mount, cấp nguồn, reset

| Việc xảy ra | Bằng chứng trong ROM 1.5.0 |
|---|---|
| Nhận biết **adapter / extender** đã gắn | `adpMounted_SimpleConvertOpt:0x%x` @`0xE02AC0FC`, `extenderMountInfo: 0x%x` @`0xE02ABFB4` |
| Đọc **version adapter** (2 khe) | `L_ADP[1]: id:0x%08x, VER:%d.%d.%d` / `L_ADP[2]: ...` @`0xE02B0B08` / `0xE02B0B2C` |
| **Cấp nguồn lens** (Vdd2) theo bậc | `MIFOFF!! Pass Vdd2 Init RequestToMPU!!` @`0xE02B7738`<br>`MIFOFF!! Pass Vdd2 Reset RequestToMPU!!` @`0xE02B7764`<br>`MIFOFF!! Pass Vdd2Full RequestToMPU!! Vdd2State = %d` @`0xE02B77C8`<br>API: `FA_ResetLensVdd2` @`0xE22EDADC` |
| Có **CBR khi lens mở** (gắn xong) | `LensOpenCBR is NULL!!` @`0xE029D3A4` |
| Xác định **mount size** (FF vs APS-C crop) | `MountSize_FULL` @`0xE0295C2C`, `MountSize_APSC` @`0xE0295C3C`<br>→ quyết định crop mode, liên quan `FA_SetLensCancelAutoCropMode` @`0xE22EE058` |
| Thông báo **lens thay đổi** / reset | `LensDeliverLib_NotifyLensChange %d` @`0xE02B6BA4`<br>`not Regist LensAttachStateCBR` @`0xE02B6BC8`<br>`LensChangeCBR NULL SelfRequestLensReset` @`0xE02B6BE8`<br>`LensDeliverLib_NotifyLensResetComp` @`0xE02B6C10` |

**Ý nghĩa thực dụng:** sau khi gắn lens, camera *không* tin ngay — nó chạy chuỗi **Vdd2 → MIF on → handshake → reset comp → notify change**. Nếu lens/adapter không qua được handshake, mọi bước AF sau đều bị chặn (xem §8 "AfStart NG No Lens").

---

## 2. Stage 2 — Bắt tay & cấu hình bus lens

Ba lớp bus xuất hiện trong firmware (tên đúng như Canon đặt):

- **MIF** (lens serial bus): `CheckLensMIF MIFON clk:%d miso:%d mif:%d` @`0xE3E67394`
- **FSCU**: `[FSCU]EFLensLib_Handshake ERR:0x%x` @`0xE3E66A24`
- **UART**: `[UART]EFLensLib_Handshake ERR:0x%x` @`0xE3E66A00`

Cấu hình giao thức / chế độ (factory API, DIGIC side):

| API | Địa chỉ tên | Ý nghĩa |
|---|---|---|
| `FA_SetLensCommMode` | `0xE22EE044` | chọn chế độ comm (giá trị truyền vào) |
| `FA_SetLensCommProtcol` | `0xE22EE63C` | chọn **giao thức** lens (EF vs RF / đời lens) |
| `FA_SetLensCyclicCommMode` | `0xE22EE028` | comm **cyclic** (lấy dữ liệu liên tục mỗi frame) |
| `FA_SendLensCommand` | `0xE22EDE28` | gửi lệnh thô xuống lens |
| `FA_SetLensEmdMode` | `0xE22EDE50` | chọn **mode EMD** (kiểu điều khiển motor) |

Log lỗi tương ứng (rất hữu ích khi debug trên máy thật):
`SendLensCommand Error : %ld` @`0xE028B7E8` · `FA_SetLensCommProtcol ErrorCode : %ld` @`0xE028BD04` · `FA_SetLensCommProtcol Unmacth Error : %ld, %ld` @`0xE028BD2C` · `FA_SetLensCommMode %ld` @`0xE028BD60`

Task/service phía DIGIC: `LensDeliverTask` @`0xE02AF950` · `LensCPUComTask` @`0xE02AFC7C` · `EFComBufCyclic` @`0xE02B0D2C` · `EFComBufUser` @`0xE02B0D18`

> **Điểm quan trọng:** `FA_SetLensCommProtcol` tồn tại nghĩa là Canon *phân biệt EF và RF ở tầng giao thức*, không chỉ ở tốc độ drive (§6) — và xem §7 cho đường ghi firmware.

---

## 3. Stage 3 — Danh tính lens & dữ liệu hiệu chuẩn

| Việc | Bằng chứng |
|---|---|
| **Lens ID** cả 2 hệ | `L_ID: EF:0x%04x, RF:0x%04x` @`0xE02B09B8` ← in ra **cả hai** ID cùng lúc |
| **Drive count** (số lần motor đã chạy) | `L_DRVCNT[id]: 0x%02x` @`0xE02B0A20` |
| Đọc **info block** của lens | `FA_GetLensInfoData %ld` @`0xE028BCA4` / API `0xE22EDDA0` |
| Đọc ID adapter | `FA_GetLensAdpID %ld` @`0xE028BCD4` / API `0xE22EDB10` |
| Đọc/ghi **EEPROM lens** | `FA_ReadLensEEPROM` @`0xE22EDB88` · `FA_WriteLensEEPROM` @`0xE22EDB9C` · log `FA_WriteLensEEPROM : 0x%lx, %ld, 0x%lx, %ld` @`0xE028BC58` |
| Checksum dữ liệu unsharp-mask của lens | `FA_GetLensUnsharpMaskCommCheckSum` @`0xE22EE6F4` |
| **Mã lỗi lens** gửi về | `LensProp_SendErrorCode %d` @`0xE02B0998` |

**Kết luận tầng này:** ta **đọc được** lens ID (RF/EF), ID + version adapter, drive count, error code — tất cả đều là dữ liệu Canon tự log. Đây là cách an toàn nhất để "chạm" tầng RF từ ML (xem §9, §10).

---

## 4. Stage 4 — Lens cung cấp dữ liệu cho AF (DAF)

- **Defocus từ lens** (lens báo lệch nét): `LensBurst_GetDafDifBp SKIP` @`0xE3E67934` → tầng DAF đọc `DafDifBp` (defocus "Bp" = base-point) mỗi burst.
- **Đo thời gian drive RF**: **`RF:emdDrvTime[%d]: %d[us]`** @`0xE3E67AFC` — Canon log **thời gian motor RF chạy theo µs** (rất giá trị để biết lens nhanh/chậm).
- **Trạng thái motor**: `js:%d emd_state:%d(%d)` @`0xE02AF2CC` (`js` = job state, `emd_state` = trạng thái EMD).
- **Giới hạn tốc độ theo hệ lens**:
  `EF MinSpd:%d->%d MaxSpd:%d->%d` @`0xE02AF16C`
  **`RF MinSpd:%d->%d MaxSpd:%d->%d`** @`0xE02AF18C`
  `SpeedLimit (EF)H:%d L:%d (RF)H:%d L:%d` @`0xE05FC40C` (trong `Tvaf::LensCommInterface.c`)
- **Face/DAF tracking phụ trợ**: `Fmid::FmidTrackingCommon.c` @`0xE23822E4`, `facetrkSelectMainTargetSw1Servo` @`0xE0F46FB4`

---

## 5. Stage 5 — State machine AF (từ SW1 / touch đến lệnh drive)

Các mảnh ghép (theo đúng thứ tự Canon):

| Bước | Thành phần | Bằng chứng |
|---|---|---|
| 0 | SW1 (half-press) / touch / AF-ON | `IdleHandler PRESS_SW1_BUTTON` @`0xE043C0F0` · `GUI_SetInterruptSW1StartIdle` @`0xE0828318` · `AF_TOUCH_SW1_POINT` @`0xE065FDEC` |
| 1 | **LvCtrl::AfStart** (có delay/reserve) | `LvCtrl:AfStart:Delay,Mode:%d` @`0xE0382F28` · `LvCtrl:AfStart:Wait(0x%x),Mode:%d` @`0xE0383A20` · `LvCtrl:AfStart:Reserve,Mode:%d` @`0xE0383EDC` · `PO_COM_LV_AF_START : %d %d %d` @`0xE0383A44` |
| 2 | **DAFCS** (DAF control state) | `DAFCS_StartSw1Af(%d)` @`0xE05A7774` · `StartAF invalid param:%d` @`0xE05A778C` · `DAFCS_StopSw1Af(%d)` @`0xE05A77C0` · `DAFCS_SuspendSw1Af` @`0xE05A7BE0` · `DAFCS:Sw1AfStopCompleteCbr` @`0xE05A76AC` |
| 3 | **TvafStartAF** | `TvafStartAF %d %d` @`0xE09BA2AC` |
| 4 | **DAF drive + sampling** | `Tvaf::DAFDriveAndSampling.c` @`0xE09C1C68` · `Tvaf::DAFGenericFocusDrive.c` @`0xE093DCC0` |
| 5 | **Evaluation** (one-shot / servo / movie) | `Tvaf::DAFEvaluationOneshotAF.c` @`0xE093E78C` · `...ServoAF.c` @`0xE090FC40` · `...MovieAF.c` @`0xE05E0130` |
| 6 | Gửi lệnh xuống lens | `Tvaf::LensCommInterface.c` @`0xE05FA3BC` → `Lens::LensDeliver.c` @`0xE02AF75C` |
| 7 | **Kết quả AF** | `AFFrame SW1(%d)Result(%d)` @`0xE065E714` · `AfSw1Sequence After Result: %d %d` @`0xE051A96C` · property `PROP_LV_AF_RESULT` `0x80050029` |

**Nhánh song song cho video:** `GMT_CONTINUOUSAF_SW1MovieServoStart/Stop` @`0xE0505F00`/`0xE0505F40`, `wkMainChangeSw1MovieServoState AFCT:%d` @`0xE0787338` → Movie Servo AF dùng cùng bộ `Tvaf` nhưng khác evaluation (`DAFEvaluationMovieAF`).

---

## 6. Stage 6 — Lệnh motor (tầng thấp nhất quan sát được): **EMD**

Trong ảnh firmware **Relax/Mecha** (`0xE3E6xxxx`), thư viện **`EFLensLib.c`** (`.../Src/Camif/...`, strings @`0xE3E66988`–`0xE3E67AFC`):

| Lệnh / hàm | Chuỗi bằng chứng | Ghi chú |
|---|---|---|
| **MoveEMD `0x13H`** | `MoveEMD@13H EmdDt:0x%x` @`0xE3E66AF8` | lệnh move cơ bản (kèm `EmdDt` = data) |
| **MoveEMD `0x31H`** | `MoveEMD@31H EmdDt:0x%x(0x%x)` @`0xE3E66B78` | move + tham số phụ |
| **MoveEMD `0x3A19H`** | `MoveEMD@3A19H Av:0x%x,Avef:0x%x,Spd:0x%x` @`0xE3E671C8` | move **kèm khẩu độ (Av) + tốc độ (Spd)** |
| Stop | `EFLensLib_StopEMD` @`0xE3E66BA8` · `Lib_StopFocus TimeOut` @`0xE3E66C88` | dừng motor |
| Chậm | `MoveEMDSlow STILL MOVING!!` @`0xE3E66B5C` | cảnh báo motor chưa dừng |
| Trạng thái | `EMD STILL MOVING!! %d` @`0xE3E67A04` · `EMD OPEN SKIP:0x%x 0x%x 0x%x 0x%x` @`0xE3E674E0` · `emd open check OK %d` / `retry %d` @`0xE3E66B2C`/`0xE3E66B44` | |
| Nguồn RF | **`[RF-POW]tvaf req:0x%x to hard:0x%x`** @`0xE3E66FD8` | Tvaf "yêu cầu" → ép xuống phần cứng (đây là cầu nối Tvaf ↔ RF drive) |
| Thời gian | `RF:emdDrvTime[%d]: %d[us]` @`0xE3E67AFC` | đo µs |
| Khẩu độ | `EFLensLibD1P_SLMode` @`0xE3E66CD8` · `EFLensLibD1P_FullClose(+EndWait)` @`0xE3E670D4`/`0xE3E670EC` | D1P = diaphragm |
| Focus hold / AF đang giữ | `DriveFocusWithSuccess Af_lens_hold.ERROR:0x%x` @`0xE3E66C20`/`0xE3E66C50` | |
| PF/FP/CZ halt | `EFLensLib_NotifyPfFpCzToHalt PF:%d, FP:%d, ADJ:%d` @`0xE3E66BEC` | PF/FP = focus position, ADJ = adjust |
| MF ring | `SendFocusRingSetting 0x%x` @`0xE3E67180` | cấu hình vòng MF (khớp menu "RF lens MF focus ring sensitivity" @`0xE35AC447`) |
| Lifecycle theo Vd | `EFLensCtrl_LvOpenProcess` @`0xE3E676C4` · `LvCloseProcess` @`0xE3E676E0` · `VdProcess RecoveryNG/OK` @`0xE3E676FC`/`0xE3E67724` | lens được mở/đóng theo frame Vd |
| Setup | `LensSetupComp %x` @`0xE3E673C0` · `CloseProcess LensTerminate` @`0xE3E67684` · `LensTask` @`0xE3E66714` | |

**Đây chính là "tầng điều khiển RF"**: `EFLensLib` nằm *dưới* DIGIC, chạy trong bộ điều khiển mecha/Relax. Muốn nói chuyện trực tiếp phải gửi qua `FA_SendLensCommand`/`FA_SetLensEmdMode` hoặc bơm lệnh MIF/FSCU.

---

## 7. Stage 7 — Đường ghi firmware xuống lens (tầng sâu nhất mà DIGIC gọi)

Canon cho phép cập nhật firmware **cho lens RF/EF ngay từ thân máy** (menu → firmware). Đây là đường ghi dữ liệu *vào* lens, tức chạm tới mức thấp hơn cả lệnh EMD:

| Thành phần | Địa chỉ | Vai trò |
|---|---|---|
| `Main::LensFirmup.c` | `0xE0BF0DA8` | module quản lý cập nhật firmware lens |
| `IsValidLensFirmware` | `0xE0BF0C50` | kiểm tra file: `Short Size %s`, `Can Not Open %s`, `Invalid FirmwareKind %d`, `Invalid Format %s` |
| Loại firmware | `LENS FirmFile` @`0xE0BF0CE8` · `PZA FirmFile` @`0xE0BF0D14` · `EXTENDER FirmFile` @`0xE0BF0D24` | lens / PZA (adapter?) / extender |
| `GetNumOfLensFirmware` | `0xE0BF0DE0` | đếm firmware khả dụng |
| `UpdateLensFirmware` | `0xE0BF12BC` | **thực hiện ghi** |
| `LensFirmupTask` | `0xE0BF1218` | task nền |
| `LensFirmupReadyAck %d 0x%X 0x%X 0x%X %d` | `0xE0BF12D0` | bắt tay sẵn sàng với lens |
| Log kết quả | `Lens Firmup ERR!! %s` @`0xE0BF1200` · `Lens Firmup Complete !! %s` @`0xE0BF1254` | |

**Driver bus mức thấp:** `InterCom::Siodriver.c` @`0xE023BD40` — SIO (serial I/O) driver, cùng họ với MIF/FSCU ở §2.

> **Cảnh báo:** ghi firmware sai vào lens có thể **làm chết lens** (không có đường rollback từ thân máy). Không thử trên lens thật.

---


## 8. Vì sao AF **không chạy** — bảng "AfStart NG" (rất hữu ích khi debug)

Canon log lý do từ chối AF ngay tại `0xE0519xxx`:

| Chuỗi | Địa chỉ | Nghĩa thực dụng |
|---|---|---|
| `AfStart NG No Lens` | `0xE0519AF8` | chưa handshake xong / lens không nhận |
| `AfStart NG still MF State` | `0xE0519ADC` | lens/camera đang ở **MF** → không AF |
| `AfStart NG CfIl` | `0xE0519A7C` | đang ở chế độ cấm AF (Cinema/filter?) |
| `AfStart NG AeStandby` | `0xE0519A64` | AE đang standby |
| `AfStart NG PrepareMC` | `0xE0519B0C` | mecha chưa sẵn sàng |
| `AfStart NG Mag Metering` / `NeedResetMagnify` | `0xE0519AA8` / `0xE0519A8C` | đang zoom magnify |
| `AfStart NG Before PmaStop` | `0xE0519AC0` | |
| `AfStart NG Cond/Permit/State/ContState/UnExecMc` | `0xE05199DC`…`0xE0519A48` | mã điều kiện nội bộ |
| `LvCtrl:AfStop:NotStarted` / `:Reserved` / `:Delay` | `0xE0383A64` / `0xE0383A94` / `0xE0384AA0` | AF bị huỷ vì chưa start / đang reserve / delay |

**Checklist khi "bấm nửa cò mà không AF":** lens đã handshake chưa (`No Lens`) → có đang MF không (`still MF State`) → có magnify/zoom không → mecha/AE có standby không.

---

## 9. Lớp Magic Lantern (cái ta điều khiển được ngay)

Trong `ml_build_r8_150/src/lens.c` + `property.h`:

| Mục | Giá trị |
|---|---|
| Property ra lệnh focus | **`PROP_LV_LENS_DRIVE_REMOTE = 0x80050013`**, 4 byte, `stepsize ∈ [-3, 3]`, âm mã hoá `0x8000 - stepsize` |
| Property báo xong | **`PROP_LV_FOCUS_DONE = 0x80050002`** → handler `lens.c:717`, cờ `lv_focus_done` |
| Property kết quả AF | **`PROP_LV_AF_RESULT = 0x80050029`** (0 = OK, 1 = fail) |
| AF frame | **`PROP_LV_AFFRAME = 0x80050007`** (15 literal trong ROM) |
| Hàm | `lens_focus(num_steps, stepsize, wait, extra_delay)` `lens.c:815` · `lens_focus_start` · `rack_focus_start_now` · `is_focus_stack_enabled` · `lens_setup_af` `0x001a6285` · `assign_af_button_to_halfshutter` `0x001a61f5` · `handle_af_patterns` `0x001b1a7f` |
| Giới hạn an toàn | Không gửi > **3 lệnh** trước khi có `PROP_LV_FOCUS_DONE` (Canon treo nếu nhồi 5 lệnh) |

**Phát hiện thêm (suy luận từ disassembly, cần verify trên máy):** trong code `Tvaf` tại `0xE06EA66E`–`0xE06EA6C0`, Canon tự build một lời gọi property với giá trị literal `0x80050013` rồi **`+1` → `0x80050014`**, lưu vào `[r4+0xD5C]`, rồi gọi `0xE085AFDE` (giống `prop_request_change`) với payload 8 byte. Nghĩa là **đường nội bộ của Canon dùng `0x80050014`**, khác `0x80050013` mà ML dùng — đáng thử nếu muốn đi sâu hơn.

---

## 10. "Cửa sau" tầng factory: họ API `FA_*` cho lens/AF

Bảng tên API nằm liền mạch trong rodata `0xE22EDADC`–`0xE22EE960` (đây là **danh mục chức năng** Canon mở cho factory service):

**Nguồn lens:** `FA_ResetLensVdd2` · `FA_SetLensCommMode` · `FA_SetLensCommProtcol` · `FA_SetLensCyclicCommMode` · `FA_SetLensEmdMode` · `FA_SendLensCommand` · `FA_GetLensInfoData` · `FA_GetLensAdpID` · `FA_ReadLensEEPROM` · `FA_WriteLensEEPROM` · `FA_GetLensUnsharpMaskCommCheckSum` · `FA_SetLensCancelAutoCropMode` · `FA_SetFactoryLens`

**AF/DAF:** `FA_SetIBPAFSampleMode` · `FA_SetIBPDriveMode` · `FA_SetIBPCameraAFSetting` · `FA_SetIBPCameraPreAFSetting` · `FA_SetIBPCameraAFFrameSetting` · `FA_SetIBPCameraAFImpossibleDriveSetting` · `FA_SetIBPCameraAFTrackingSetting` · `FA_SetIBPCameraAFManualElecFocusSetting` · `FA_SetIBPCameraAFDefaultMenu` · `FA_SetIBPAFWinPos` · `FA_SetIBPAFWinIndex` · `FA_ExecuteOverWriteDefectForLDAFFull` · `FA_RegisterFactoryDAFImageAddr(Neo)` · `FA_ClearFactoryDAFImageAddr`

**Motor lens trực tiếp:** **`MoveFocusDistance`** @`0xE22EDE3C` · **`MoveLensToTerminatePoint`** @`0xE22EE874` · **`MoveLensToFirstPoint`** @`0xE22EE890` · `IsEVFDrive` · `StartEVFDrive` · `IsDUIDFixFlag` · `SetDUIDFixFlag`

> ⚠️ Ba hàm `Move*` là **lệnh chạy motor trực tiếp** — hấp dẫn nhưng rủi ro cao (sai tham số → kẹt motor / lỗi lens). Không nên gọi trên lens thật khi chưa hiểu tham số.

---

## 11. Tóm tắt: biết gì / chưa biết

### ✅ Đã xác minh (từ ROM 1.5.0)
- Toàn bộ **chuỗi trạng thái** attach → power → handshake → ID → DAF → AF → EMD, kèm **chuỗi log và địa chỉ vùng code**.
- **3 tầng bus** tới lens: MIF / FSCU / UART.
- **3 mã lệnh motor** quan sát được: `0x13H`, `0x31H`, `0x3A19H`.
- Phân biệt **EF vs RF** ở cả giao thức (`FA_SetLensCommProtcol`) và tốc độ drive (`RF MinSpd/MaxSpd`, `SpeedLimit (EF/RF)`).
- **Danh mục API factory** cho lens/AF (`FA_*`), gồm cả `MoveFocusDistance`.
- Lớp ML: property `0x80050013` / `0x80050002` / `0x80050029` / `0x80050007` + `lens_focus()` đang chạy được trên R8.

### ❓ Chưa có (cần RE thêm hoặc đo trên máy)
- **Entry-point chính xác** của từng hàm (hiện chỉ có vùng code + tên). Muốn gọi trực tiếp phải disassemble sâu hoặc dò `call` site.
- **Bảng tham số** của `MoveEMD 0x13H/0x31H/0x3A19H` (ý nghĩa từng byte `EmdDt`).
- Định dạng **DAF data** lens gửi lên (`DafDifBp`) và đơn vị của nó.
- Property **0x80050014** (nghi là đường nội bộ) chưa test.

---

## 12. Cách quan sát/đo trên máy thật (an toàn, chỉ đọc)

1. **Log handshake & ID:** mở `ogprobe`, dump các property lens (`PROP_LENS 0x80030010/0x80030011`, `PROP_LENS_NAME 0x80030021`, `PROP_LENS_STATIC_DATA 0x8003009a`, `PROP_LENS_DYNAMIC_DATA 0x80020037`) + ghi lại khi gắn/tháo lens → thấy chuỗi attach.
2. **Xác nhận đường AF của Canon:** half-press, đọc `PROP_LV_AF_RESULT` / `PROP_LV_AFFRAME` theo thời gian → biết AF chạy ở mode nào.
3. **Đo tốc độ lens:** chạy `lens_focus(1, ±1..±3, wait=1)` 10 lần, đo thời gian mỗi bước; so lens RF vs EF qua adapter → kiểm chứng `RF MinSpd/MaxSpd` ảnh hưởng thực tế.
4. **Thử `0x80050014`:** gửi cùng payload như `0x80050013`, so kết quả (chỉ khi đã có log an toàn; lens ở MF, không quay).

---

## 13. Việc nên làm tiếp

- [ ] **Verify `0x80050014`** bằng ogprobe (chỉ log, không drive) — rẻ, an toàn, xác nhận "đường nội bộ".
- [ ] **Disassemble `Tvaf::DAFController` (`0xE05A66BC`)** để lấy entry-point `DAFCS_StartSw1Af` → có thể kích AF bằng code thay vì nửa cò.
- [ ] **Dump bảng `FA_*` dispatcher**: tìm bảng (id → func) trong `.data` (quanh `0xE22EDxxx`) để lấy địa chỉ thật của `FA_GetLensInfoData` / `MoveFocusDistance`.
- [ ] Đo `RF:emdDrvTime` trên lens RF thật (nếu bật được log Camif) → so với lens EF qua adapter.

---

*Tài liệu này bổ sung cho: [R8_STAR_AUTOFOCUS_PLAN.md](R8_STAR_AUTOFOCUS_PLAN.md) (dùng lớp ML), [R8_MODULE_MAP.md](R8_MODULE_MAP.md) (bản đồ module ROM), [R8_TIMING_SPEC.md](R8_TIMING_SPEC.md).*

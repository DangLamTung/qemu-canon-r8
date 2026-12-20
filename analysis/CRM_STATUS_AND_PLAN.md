# CRM (Cinema RAW Light) trên Canon EOS R8 1.5.0 — Trạng thái, nguyên nhân, kế hoạch

_Cập nhật: 2026-12-20 (§17 Test #60 — phát hiện đột phá `Engine::PprchMvRawPro` + `Engine::RawPro 0x181550` + `Gmt row[2]+0x6C`; triển khai `crm.rawpro_unlock=1` kèm guard `0xE0C09094`, sync RAM boot, 15 mode; lint PASS, audit 24/24, QEMU **5/5**; **chưa chép thẻ**)._
Tài liệu liên quan: `CRM_PHASE1_STATIC_DIG.md` (§1–§83), `CRM_ROM_AUDIT_SUMMARY.md`
(tổng hợp ROM), `R8_CRAW_RE_MAP.md`, `CRAW12_REMAINING_RE.md`, `R8_CRM_RAW_MOVIE_RE.md`.

---

## 0. TL;DR

- **Đã đi được**: điều khiển R8 vào đường CRM; `run52`/`run53` **4K 25p: 0 CRASH, 0 ASSERT**, tạo
  `MVI_7746/7747.DAT` (0 B), mở đủ 4 cổng (`st8=0 st18=1 s60=1 rf=03`), cấp đủ **6 buffer Bayer
  Pool 10**, chạy tới `t=350 ms` rồi dừng êm **`bayer full` → `LOCAL_MOVIE_RECORD_BUFFERFULL`**.
- **Chưa được**: chưa có file `.CRM` hoàn chỉnh; chưa biết buffer Pool 10 có **Bayer thật** hay
  toàn `0xFF`; chưa biết `StartRawEncode` đã gọi `StartEncCRM`/`AlgsMgr` chưa; Sitter/CRaw HW chưa
  được đọc trong report.
- **Test #55 (kế tiếp)**: `crm.lcd_show_final_report` đã bỏ vòng quét nặng (run54 treo), chỉ vẽ
  **1 lần Zero-FIO** tại `P135 + 800 ms` rồi thoát; in `SIT/CRaw`, `BY/B0..B2`, `DM counts`, `C:`,
  `T1/T0/I` trong **21 dòng** (C 7, T1 2, T0 2, I 2).
- **Step 0 (2026-12-19)**: default `crm.p0a_mask=6` (tắt J314+C9); `prepare_crm_card.sh` default 6;
  thêm static trace `0xE0731028` = `*ptr==1`, 23 callers; `0xE0CA1F2E` ghi
  `[job+0x1C4]=isRawMovie`; `StartEncCRM` callers; **HUD thêm `ec/bw/cr3/af`**
  (AlgsEncCompCBR / BufferWriteCompleteCBR / MVR_GetInputBufferCR3 / Algs FreeEncBuff); build
  `crm_exp.mo` **`5d9784961fcce92a95c6dc3333466f62`**.
- **2 câu hỏi còn lại**: (A) Back-end: `StartRawEncode`/`AlgsMgr`/Sitter có chạy & trả buffer?
  (B) Front-end: Bayer DMA vào Pool 10 có thật? → Test #55 + cây quyết định §8.

---

## 1. Cấu hình quay CRM hiện tại

| Mục | Giá trị |
|---|---|
| Chế độ máy | Movie **4K 25.00P** |
| Rawmovie table | block0 = `3872 2176 16 8 3855 2167`, tails `960/540`, idx=4 (ghi qua prop `0x17`, ack=1) |
| Row | `kind(+37A)=03 (CRM)`, `bpp(+37E)=0C (12-bit)` (ghi RAM khi FULL SETUP) |
| Prop | `PROP_MOVIE_CONTROL_PARAM` copy (Container=1/MP4 gốc, rawidx=5), `PROP_MECHALESS=0`, `PROP_MOVIE_MODE_DX` gốc |
| Menu | ML → Debug → **`CRM: FULL SETUP (table+row, 1 log)`** → đóng menu → REC 2–3 s |
| Config Test #55 | `enable=1, pool_target=10, pool20=1, small_p20=1, rawpath=1, skip_algs=0, crash_rec=1, arm=0, lv_stop=0, quiet=2, p0a_mask=6` |
| **Build đã cài (Test #55, Step 0)** | `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; `autoexec.bin` md5 **`5bccc65d76a3897cea205b2d578dd4aa`** (build commit `592b33be`, khác run52 `dfda...`; `R8_150.sym` vẫn `8d0091b59a208b330e9ce10f04cd244a`) |

Lệnh cài cho Test #55 (Step 0):
```bash
./scripts/prepare_crm_card.sh --enable 1 --pool-target 10 --pool20 1 --small-p20 1 \
  --rawpath 1 --skip-algs 0 --crash-rec 1 --quiet 2 --p0a-mask 6
```
Các bước: cắm thẻ → bật máy → Movie 4K 25p → ML Debug → FULL SETUP → **đóng menu ML bằng nút Thùng rác/Trash** → thấy `CRM[WAIT]` → bấm REC → khi thấy `CRMDM2.LOG: ...B` trên màn hình thì tháo pin & cắm thẻ `check`.

---

## 2. Các ROM patch đang dùng (runtime, revertible)

| Địa chỉ | Thay đổi | Mục đích |
|---|---|---|
| `0xE076EA80` byte 0x82 | `0x2F→0x29` | Pool 12 (Bayer) → Pool 10 (165 MiB) |
| `0xE076EA88` byte 0x8A | `0x3E→0x2C` | Pool 20 → Pool 11 (482 MiB) |
| `0xE05AF500` | `cmp r4,#150 → #4` | giới hạn vòng cấp buffer Pool 20 (150→4) |
| `0xE0A9D714` | `orr #2 → #1` | rawflag bit0 (CRM) thay vì bit1 (MP4) |
| `0xE0A9D9B8` | (skip) | chặn nhánh MP4-start, đi nhánh CRM (`StartEncCRM 0xE07BB066`) |
| `0xE0CA4078`, `0xE0CA4084` | nop `cbz` | mở gate sensor DMA Bayer (`GetRawMovieBuffer`) |
| `0xE069533C` | `movs r0,#22 → #21` | buffer 13 KB CRXW → Pool 21 (bỏ bóp `0xE0694F60`/`0xE0695434` từ Test #40 để tránh tràn `CRXLibCompose.c:74`) |
| `0xE06986A8` | `0x47902002 → 0x47902003` | `movs r0,#2 → #3` gọi `FCS_CreateFileParamInstance` trong `CRXW_Create` (`File::FcsCraw.c:219`) |
| `0xE0692A0C` | `0x20024401 → 0x20034401` | `movs r0,#2 → #3` gọi `FCS_CreateFileParamInstance` nhánh split/next file |
| `0xE0694F74` | `0xF0DC2016 → 0xF0DC2015` | chuyển `16 MiB` buffer CRXW1 (`CpuMem`) từ Pool 22 → Pool 21 (stock `26 MiB`) |
| `0xE06953AC` | `0xF8CD2016 → 0xF8CD2015` | chuyển `2×3 MiB` `UuidUdtaMeta` (`CpuMem`) từ Pool 22 → Pool 21 (Pool 21 tổng `~22.0/26.0 MiB`) |
| `0xE06959C8`, `0xE0697300` | `cbz r0 → b` (`0xE0020084`, `0x4640E002`) | bypass `SuspendFlush(1)` (`0xE0565AD8`) trên trang `0xE0690000` để ExFAT flush `CRMDM2`/`CRASH`/`CRDM` ra thẻ |
| `0xE0F3EC28` | `0x01E26000 → 0x0A000000` | Pool 22 "Alloc Writer" 30.15 → **160 MiB** |
| `0xE076EC2C..0xE076EC3B` | hook | lưu Remain/Cannot/pool ptr khi CPool-create fail (site-1) |
| `0xE076ED36..0xE076ED45` | hook | lưu Remain/Cannot/pool ptr khi CPool-alloc fail (site-2) |

Debug/menu: `crm.quiet=2` = **Pure Zero-FIO Live LCD HUD** — ngay khi đóng menu ML, vẽ `CRM[WAIT]` mỗi **50 ms** (≤ **60 s**);
ngay khi bấm REC/có activity/assert (`act || dm_en == 0 || amsg[0]`), chuyển sang refresh **100 Hz** (mỗi **10 ms**, ≤ **10 s**,
**0 lệnh FIO trong lúc REC**), hiển thị `Pool 22/21/10`, `FAILVALS`, `ASSERT`, 7 dòng cuối `TASK sub1` (`T1:`), 4 dòng cuối
`TASK sub0` (`T0:`) và 3 dòng cuối `ISR sub0` (`I:`). Chỉ ghi `CRMDM2.LOG` khi `dm_en == 0` / `amsg` hoặc REC dừng sạch
(`END`). Probe MMIO/ALGS/Bayer chỉ chạy khi `quiet=0`.

---

## 3. Chuỗi CRM đã chạy được (bằng chứng DM, run36, đơn vị ms)

```
11919.446  SetIns CRM -> 11926.934 mvrRecStart CRM -> EDW Create -> Bayer:Num=6 Size=0x16d4de0 (Pool 10 140 MiB)
-> 11927.393 ENCDRWRAP_StartupEncoder -> 11928.702 CRXW_Create -> 11930.293 LVENCODE_CTRL_PreStartMovie
-> 11946.760 LVENCODE_CTRL_StartMovie (tự ghi ctrl+8=0) -> 11981.445 First StartExposure ON (ctrl+0x60=1)
-> 11982.769 cannot StartRawEncode (ctrl+0x18=0 ở frame 0) -> 11983.299 CRXW_CreateMovieFileStart
-> 11986.852 Encode Start (0xE0A9E032, tự ghi ctrl+0x18=1) -> 11989.541 start -> B:/DCIM/100CANON/MVI_7737.CRM
-> 11989.763 FBMargin -> 11989.890 crxwInitializeCrxLibParam -> 11989.970 RawWidth
-> [DebugAssert -> en=0]
```
- run36: **qua `NotEnoughMemory`** (`FAILVALS=0`, Pool22 `129841K/163840K`), nhưng nổ `DebugAssert` (`en=0`)
  ngay sau `RawWidth` (`70.6 ms` sau `SetIns CRM`).
- 6 buffer Bayer: base `0x1393EC00, 0x15013A00, 0x166E8800, 0x17DBD600, 0x19492400, 0x1AB67200`
  (stride `0x16D4E00`), nội dung đo được toàn `0xFF` (cả cached & uncached).

---

## 4. ROM audit mới nhất (vòng soi sau round 101)

- **Chuỗi LvEncodeController hoàn chỉnh:**
  - `0xE0A9DB64` (`LVENCODE_CTRL_StartMovie`): tự set **`ctrl+8 = 0`** (`0xE0A9DBA6`).
  - `0xE0A9D5FE` (`First StartExposure ON`): chỉ được gọi từ `0xE0CA3FE2` sau gate `0xE073103E` (đã mở sẵn
    khi REC, bằng chứng là `run36` in ra dòng này), set `ctrl+0x60 = 1`.
  - `0xE0A9E032` (`Encode Start`): được gọi từ `0xE0CA13F2` sau gate `0xE073103E`, tự set **`ctrl+0x18 = 1`**
    (`0xE0A9E05E`). Từ frame tiếp theo, `0xE0A9E706` (`StartRawEncode`) mới đủ `rawflag bit0=1, ctrl+8=0,
    ctrl+0x18=1` để gọi `StartEncCRM` (`0xE07BAF68` / `0xE07BB066`).
- **Đường đi sau `RawWidth` trong `crxwInitializeCrxLibParam` (`0xE06953D2`):**
  - Ngay sau `RawWidth` (`0xE0695606`), hàm còn thêm các track `0x10000005`, `0x40000009`, `0x8000000A`, rồi
    cấp `243K` (`0xE06957AA`, `0x3CF00`) + `1024K` (`0xE06957C4`) + `0.2K` (`0xE06957E2`) từ Pool 22 — khớp
    chính xác mức `129,841K` trong `run36/CRMDM2.LOG`.
  - Gọi **`0xE08C1560` / `0xE08C1732` (`Container::CRXLibCompose.c`)**: chứa nhiều `DebugAssert` kiểm tra
    track count (`<= 0xC`), bit `0x20000000` / alignment / tham số CRXLib (`0xE08C1592/5A4/5BA/5D4/63E/656/66E`,
    `0xE08C176A/782/79A`, `0xE08C205E/0C2/0E4/104/140`), rồi `0xE0897C44` / `0xE08984BE`.
  - Sau khi `0xE06953D2` trả về `0xE06972AE`, chạy tiếp `0xE0699F48` → `0xE05B7F8E` (**RTC `GETCELENDER` +
    `0x7C25B080` epoch 1904→1970**, không phải `GetStorageReserveSpace`), `0xE0699EF8`, `0xE0690462`,
    `0xE08528D8` (`CreateSC`), `0xE0565AD8`.
- **Đường đi Sensor/ISP Bayer DMA & gate còn ẩn trong ROM (`0xE0731028`):**
  - `ImgSche 0xE0C9E4C6` → `GetRawMovieBuffer` (`0xE0CA4044`, log `l=1` nên DM level 3 ẩn) → `0xE0A9E8AA` →
    `MVR_GetInputBufferCRM` (`0xE07BB412`) → `[sp+0x98]` → `param+0x40` → `0xE0CA19AE` → **`[job + 0x168]`**
    (kiểm tra tại `0xE08E96B8`, ghi vào phần cứng tại `0xE08E9A40`).
  - **Gate chưa vá có thể chặn DMA Bayer nếu qua được assert:** `0xE0CA1F2E` gọi `0xE0731028` (`isRawMovieMode`,
    trả về `0` ở 4K 25p thường) và ghi kết quả vào **`[job + 0x1C4]`** (đọc tại `0xE08E9730`, `0xE08E9778`,
    `0xE08E9BD0`, `0xE08E9C0E`). Ngoài ra `0xE0731028` còn được gọi tại `0xE0CA18EC`, `0xE0CA3FAC`,
    `0xE0CA4074`, `0xE0CA4136` (tổng 23 caller trong ROM). Nếu sau khi hết assert mà Bayer vẫn `0xFF`, đây là
    điểm cần soi/vá kế tiếp.
- **Logger**: log Sitter/CRaw/Algs vào ring-buffer `0xE0817EDE`/`0xE0817CD8` (magic `0x44476B46`+`0x4C6F6731`),
  không vào DM; MovieCommon có `B:/Log.bin`.

---

## 5. Lịch sử nguyên nhân/lỗi & cách sửa

| Lần | Triệu chứng | Nguyên nhân (đã chứng minh) | Sửa |
|---|---|---|---|
| run4–13 | treo sớm | chưa rõ; dần loại trừ | nhiều patch |
| run18–22 | treo/như run21 | OSD `bmp_printf` gây treo sớm; `NotEnoughMemory` Pool22 | bỏ OSD |
| run23–27 | `NotEnoughMemory!!` sau FBMargin | CRXW xin buffer ghi từ Pool22 (30.15 MiB, còn 11.65 MiB) | thu 2 buf 16→4 MiB; 13KB→Pool21 |
| run34–35 | `CpuMem` fail / Err70 | FAILVALS: `rem=28331K/11947K can=32768K pool=22` — xin 32 MiB/chunk | nới Pool22 30.15→46.15→62.15→**160 MiB** |
| run36 | qua RAM, dừng ngay sau RawWidth (`en=0`) | **`DebugAssert`** (`*(dm_obj+12)=0`) ngay sau `RawWidth` / `Encode Start` (có thể ở `CRXLibCompose.c`); không ghi `CRASH` vì `CRASH00..99` đầy | in `get_assert_msg()` vào `CRMDM2.LOG`; dọn `CRASH00..99` khi prep |
| run37 | arm=1; chưa REC đã dump sớm | code cũ coi `rs18==1` là REC → trigger giả, dump sớm ở `t=10`; `quiet=2` round 101 sau đó đặt timeout `120 s` do nhầm đơn vị `ms`/`s` | bỏ trigger giả; sửa `quiet=2` thành **5 s** + thoát ngay khi `dm_en == 0`; bỏ `arm`/`lv_stop` |
| run38 | đứng hình LiveView phải tháo pin; không có `CRMDM2`/`CRASH00` | poll `50 ms` + `msleep(50)` chậm hơn cửa sổ `<50 ms` trước khi `old_assert_handler` khoá FIO/CPU | hạ poll xuống **5 ms** (0 sleep thừa) + thêm **Zero-FIO LCD HUD** (`crm_lcd_dump_diag`) trước khi ghi thẻ (Test #39) |
| run39 | `CRMDM2.LOG` ghi sạch; **`Container::CRXLibCompose.c:74` (`MovWriter_1:e08c11e5`)**, `STATE st8=0 st18=1 s60=1 rawflag=03` | `0xE08C11C0` tràn buffer `[r5+0x1A28]` do patch bóp `0xE0694F60`/`0xE0695434` (`16 → 4 MiB`); cả 4 gate `LvEncodeController` đã tự mở | gỡ 2 patch bóp `16 → 4 MiB` (trả stock `16 MiB` vì Pool 22 đã `160 MiB`); nâng cửa sổ chờ sau `P22>=45MiB` lên `2000 ms` (Test #40) |
| run40 | `CRXLibCompose.c:74` hết 100% (`p22=154424K`, `FAILVALS=0`); dừng ở **`File::FcsCraw.c:219` (`MovWriter_1:e08d7311`)** `Illegal MovieKind (%#x)` | `MovCrxWriter.c` hardcode `movs r0,#2` (MP4) khi gọi `FCS_CreateFileParamInstance` tại `0xE06986A8`/`0xE0692A0E` thay vì `#3` (CRM); `Kind=3` làm 240× timed-meta phình `+19.5 MiB` (`27.6 MiB`) | vá `0xE06986A8`/`0xE0692A0C` (`Kind=2→3`) + `0xE06986F0` (240× timed-meta Pool 22→Pool 11) (Test #41) |
| run41 | `FCS_CreateFileParamInstance` (`Kind=3`) qua sạch; dừng ở **`MovRecResource.c:3326` (`MovieRecorder:e0771151`)** `Not Assignd Memory` (`CpuMem`) | Pool 11 là **IBus-only**, không gắn địa chỉ CPU cho `CpuMem` (`0xE07710B2`) | trả timed-meta về Pool 22 (`0xE06986F0` stock `0x16`), chuyển `16 MiB` (`0xE0694F74`) + `2×3 MiB` (`0xE06953AC`) `CpuMem` sang Pool 21 stock `26 MiB` (Test #42) |
| run42 | Boot 2: tạo được `MVI_7737.DAT` (0 B), hiện chấm đỏ REC rồi đứng < 2 s (không nổ `DebugAssert`) | Treo trước mốc chờ `2000 ms` nên chưa kịp dump `CRMDM2`/LCD HUD (nghi ở Frame 1 `StartRawEncode` / `StartEncCRM` / `AlgsMgr` hoặc ISP) | dump sớm `CRMDM2.LOG` sau `Pool22>=135 MiB` + 30 ms + live Zero-FIO LCD HUD kèm `ISR sub0` & `Pool 21` (Test #43) |
| run43 | Tạo tiếp `MVI_7738.DAT` (0 B), không `DebugAssert` (`CRASH*.LOG` không đổi); **không hiện LCD HUD** & không có `CRMDM2.LOG` | Sleep 30 ms (`wk`) sau `Pool22>=135 MiB` vẫn dài hơn thời điểm treo cứng sau `CreateSC`, cộng thêm gọi `FIO_CreateFile` đụng `0xE0565AD8` (`SuspendFlush(1)`) | Đổi `quiet=2` sang **Pure Zero-FIO Live LCD HUD**: hiện `CRM[WAIT]` ngay khi đóng menu, **100 Hz (0 FIO)** lúc REC, hiện cả `T1:`/`T0:`/`I:`, chỉ FIO khi assert/END (Test #44) |
| run44 | Tạo sạch `MVI_7739.DAT` (0 B), không `DebugAssert`; LCD HUD chụp được vẫn dừng ở `CRM[WAIT] 22229.832` (`PrepMovieRec:OK`) | `redraw_task` (prio `0x1e`) bị đói CPU suốt ~100 ms từ lúc REC tới khi treo nên chưa kịp gọi `XimrExe()`; lề `x=8` hơi cắt 3 chữ đầu | Gọi thẳng `refresh_yuv_from_rgb()` ở prio `0x0a` trong pha REC (5 ms sau `P22>=45 MiB`) + dịch lề `x=28`, rộng `74` ký tự (Test #45) |
| run45 | Tạo sạch `MVI_7740.DAT` (0 B); HUD chạy tới `CRM[P135] t=110ms` (`CreateSC` + `CMTA` + viền đỏ `●REC`), dưới hiện `CRMDM2.LOG WRITTEN` nhưng thẻ không có `CRMDM2.LOG` và vùng assert vẫn ghi `(none)` | Ngay sau `t=110 ms` (trong lúc `refresh_yuv_from_rgb()`), Canon nổ **1 `DebugAssert` thật** kích hoạt nhánh `CRMDM2.LOG WRITTEN`, nhưng nhánh này chưa vẽ lại `assert_msg` trước khi thoát và không kiểm tra `FIO_CreateFile` (`SuspendFlush(1)`) | Vẽ lại `CRM[AMSG]` màu đỏ (5 dòng) ngay tức thì + sau `30 ms`, kiểm tra return `crm_dump_dm_ram` in rõ `%dB` / `FIO_FAIL` (Test #46) |
| run46 | Tạo sạch `MVI_7741.DAT` (0 B); ảnh LCD HUD bắt trọn **`CRM[AMSG] t=210ms`**: **`Prima::SensorDriverState.c:2858 **INT-10h**:e0c68973`** (`isp: comp=24000001 wait=56 miss=56`), báo `CRMDM2.LOG: 20252B` nhưng thẻ không có file | Khung Frame 1 làm ISP miss `0x56` (`MainRaw` + `VectDetY_0/1` + `EvaRaw`), dẫn tới `SensorDriverState.c:2858`; `SuspendFlush(1)` giữ ExFAT cache trong RAM nên `20252B` mất khi tháo pin | Bypass cả 2 site `SuspendFlush(1)` (`0xE06959C8`/`0xE0697300`) + nâng `ISR` dump 40→80 dòng (Test #47) để flush `CRMDM2.LOG` & `CRASH`/`CRDM` thật xuống thẻ |
| run47 | Tạo sạch `MVI_7742.DAT` (0 B), đủ 17 patch (`sf1`/`sf2` on); vẫn không flush `CRMDM2.LOG`/`CRASH03` xuống thẻ | `CreateSC` giữ handle ExFAT streaming mở nên mọi `FIO` mới không flush khi tháo pin; rà soát ROM cho thấy mở lẻ `0xE0773E10`/`0xE07DA284`/`0xE0A1347C` vẫn bỏ sót 8 caller `PROP 0x0A` khác (`0xE01536E0` `Prima:EncodeMovie`, `0xE0BFC90A`/`0xE0BFCE0C` `Prima/SensorDriver`…) | Bỏ 2 patch `SuspendFlush` thừa + dọn trùng `crm_dump_dm_ram()`, thay 3 patch lẻ bằng **1 master hook `0xE08519EE` (`crm_prop0a_hook`)** chỉ kích hoạt (`crm_prop0a_enable=1`) khi chạy `FULL SETUP` trong Movie mode để mở sạch **cả 11 caller `PROP 0x0A`** (Test #48) |
| run48 | Hook `0xE08519EE` chạy thật (`p0a_en=1 hits=56`, `0xE0773E04(1)=1`, `armgate=1`), passthrough quay MP4 sạch (`MVI_7743/7744.MP4`); nhưng vừa bấm REC là treo **trước `CreateSC`** (không `MVI_*.DAT`, không `CRASH*`). `lvlut.mo` nạp `clog2.lut` `187500 B rc=0` nhưng dính `ASSERT05/06` `fio-ml.c:641` (`count<=8192`) | Mở đồng loạt cả 11 caller `PROP 0x0A` làm 1 caller ngoài `ImgSche` (`0xE012..0xE017` `Prima/MovieCtrl` hoặc `0xE07D/A1/BF` `Sensor/Develop`) làm kẹt ngay khi bắt đầu REC; `lvlut.c:306` đọc 187,500 B vào malloc cacheable thay vì `fio_malloc` | Thêm lọc `lr` (`crm.p0a_mask=1` = chỉ mở `ImgSche` `0xE077xxxx`) + đếm `img/sns/pri/oth` + fix `fio_malloc`/chunk 8 KiB trong `lvlut.c` + thêm dump `ML/LOGS/TONE_0..3.BIN` (2,048 B) trong `ogprobe.c` + chép `mono.lut → look.lut` (Test #49) |
| run49 | `CRM.LOG` ghi `hits=31(31/12/12/0)`; **20 ms sau `CRM: FULL SETUP` (`12241→12261 ms`, chưa kịp `CreateSC`)** nổ **`ASSERT: nullptr at Prima::SensorDriverState.c:2841 (ImgSche:e0c686d3)`** (`CRMDM2.LOG`); `CRASH03..05` là `:2858 **INT-10h**:e0c68973`. Goal 2: `lvlut` nạp `mono.lut` sạch 0 ASSERT; `ogprobe` quét mù `0 hit(s)` (đã soi ROM thấy `0xE0840C5C` & ghi thiết kế hook vào `CLOG2_ON_R8.md §8`) | Cả 6 caller `ImgSche` đều đi qua `0xE0773E04`: cho `PROP 0x0A=1` lúc LiveView MP4 idle khiến `0xE0C9D06A` / `0xE0C97632` / `0xE0CA3FD8` chuyển mode RAW hoặc bắn event RAW vào `SensorDriverState` đang ở `State=0` → `EvDispatch State=%d Event=%d` trả `NULL` ở `:2841` | Nâng `crm_prop0a_tramp` (ARM naked đọc `caller_sp+4`) lọc **từng caller bên trong `0xE0773E04`**: `bit0(1)=J314 (0xE0CA2156)`, `bit1(2)=Arm/Buf (0xE0CA13E8/0xE0CA4080)`, `bit2(4)=SetS60 (0xE0CA3FDC)`, `bit3(8)=C9xx (0xE0C97636/0xE0C9D06E)`, `bit4(16)=Sns`, `bit5(32)=Pri`. Đặt mặc định `crm.p0a_mask = 3` (`J314 + Arm/Buf`, tắt `S60` & `C9xx`) (Test #50) |
| run50 | Trampoline đọc `caller_sp+4` chạy chuẩn 100% (`hits=21(j21=9 arm=12 s60=6 c9=6 sns=12 pri=12 oth=0)`, `ilr=E0CA13E8`); ngay `+308 ms` sau `CRM: FULL SETUP` (`16635→16944 ms`) vẫn nổ `:2841` kèm `Alloc CVrmWork`, sau đó 8 s `CRASH06.LOG` (`DistortMgrState.c:765`) | `crm.arm=1` + `crm.lv_stop=1` ép sẵn `st8=0, st18=1` ngay lúc LiveView idle nên khi `0xE0CA13E4` (`bit 1`) nhận `PROP 0x0A=1`, nó gọi `0xE0A9E032`, thấy `st8=0 && st18=1` → tưởng đang REC RAW → trả `1` → kích hoạt sớm `Alloc CVrmWork` khi sensor chưa start exposure → nổ `:2841` | Tắt `crm.arm=0` & `crm.lv_stop=0` để `st8=1, st18=0, s60=0` sạch trong LiveView idle, giữ `crm.p0a_mask=7` (`J314 + Arm/Buf + SetS60_1`, tắt `C9xx`) (Test #51) |
| run51 | **#51a (FHD 25p):** hết hẳn `:2841`, chạy sạch 514 frame LV; bấm REC Canon tự mở cả 4 cổng (`st8=0 st18=1 s60=1 rf=03`), qua `algsmgrPrepareEncode` + `CreateSC` tạo `MVI_7745.DAT` (0 B), dừng tại `CRM[P135] t=299ms ... ASSERT: (none)` rồi treo. **#51b (4K 25p):** 1 frame sau khi đóng menu (chưa bấm REC, `st8=1 st18=0`) nổ `CRASH07.LOG`: `SensorDriverState.c:2858 **INT-10h**:e0c68973` (`isp: comp=24000001 wait=56 miss=56`); `CRDM07.LOG` ghi rõ `Prev-Job is Not Complete (NotComp=0x56: MainRaw, VectDetY_0, VectDetY_1, EvaRaw) -> PathErrorCBR` | Tắt `arm`/`lv_stop` đã chữa triệt để `:2841` và chứng minh Canon tự mở cổng REC. Riêng lỗi `:2858` ngay sau đóng menu ở 4K LV là do `bit 0` (`J314`: `0xE0CA2152` đặt `[job+0x314]=1`) chạy liên tục mỗi frame 4K LiveView trong khi các caller Sensor/ISP còn lại vẫn thấy `PROP 0x0A=0`, làm trễ/hỏng chu kỳ ISP job | Giữ `crm.arm=0, crm.lv_stop=0`, **tắt `bit 0` (`J314`)** → đặt `crm.p0a_mask = 6` (`Arm/Buf + SetS60_1`) trên 4K 25p (Test #52) |
| run52 | **ĐỘT PHÁ 4K 25p:** **0 CRASH, 0 ASSERT** (`ASSERT: (none)`, `en=1`, không `CRASH08.LOG`, `R8DIAG row=14 slot=7 mv=1 fps=25`), tạo [MVI_7746.DAT](../../DCIM/100CANON/MVI_7746.DAT) (0 B), mở trọn 4 cổng (`st8=0 st18=1 s60=1 rf=03 edw=0CAFA000 ck=3 p0a=125/240/120/120`), chạy tới `t=350ms` (`FCS_CreateTimedMeta` + lấy đủ 6 frame Bayer Pool 10) rồi dừng êm với `bayer full [%d](%d)` (`0xE05B01A8`) → `LOCAL_MOVIE_RECORD_BUFFERFULL`. Chưa có `CRMDM2.LOG` vì không crash và `edw0 != 0` | Hết hoàn toàn `:2841` & `:2858` ở 4K 25p! 6 buffer Bayer đã được `GetRawMovieBuffer` cấp hết trong ~240 ms nhưng chưa có buffer nào được `StartEncCRM`/`AlgsMgr` nén xong & trả về pool, nên `EncDrvWrapperRaw` báo `bayer full`; đồng thời `quiet=2` chưa kích hoạt dump khi không có ASSERT/stop | Bổ sung tự động ghi `CRMDM2.LOG` sau `P135 + 800 ms` + dòng `B0` lên LCD (Test #53) |
| run53 | Chạy sạch 4K 25p y hệt Test #52 (**0 CRASH, 0 ASSERT**), tạo `MVI_7747.DAT` (0 B); trên LCD đã hiện dòng xanh `CRMDM2.LOG WRITTEN (P135)` + `B0 st=...` nhưng trên thẻ vẫn **không có `CRMDM2.LOG`** | `CreateSC` giữ handle `MVI_7747.DAT` mở trong `ExFAT_WoL<B>` (`SuspendFlush(1)`), nên mọi `FIO_CreateFile` mới đều nằm trong RAM/cache ExFAT và mất khi tắt máy | Đưa toàn bộ `LV`/`BY`/`B0..B2`/`DM`/`C:` lên Zero-FIO LCD HUD (Test #54) |
| run54 | Máy **treo/crash khi REC** (`CRM.LOG` ghi `FULL SETUP`, `MVI_7747.DAT` `17:55` 0 B, không có `CRASH*.LOG` mới) | `crm_lcd_dump_diag()` ở prio `0x0A` bị nhồi quét nặng (`1,200` dòng × 7 `crm_has_sub` + `800` dòng lọc `C:` + 21 `bmp_printf` + đọc uncached `B0..B2`) **mỗi 5 ms** ngay trong vòng lặp REC → chiếm sạch CPU, làm đói task LiveView/Movie của Canon | **Test #55:** trả vòng lặp 5 ms về `crm_lcd_dump_diag()` nhẹ y hệt Test #52/#53 (0 quét DM nặng, 0 đọc uncached); chuyển bảng báo cáo 21 dòng `crm_lcd_show_final_report()` thành **1 lần duy nhất (Zero-FIO)** tại mốc `P135 + 800 ms` rồi **`break` thoát task ngay** |

---

## 6. Còn thiếu gì để đến đích

1. **Mục tiêu 1 — `.CRM` native (Test #55, `4K 25p`, `crm.arm=0, crm.lv_stop=0, crm.p0a_mask=6`):**
   - Đọc trực tiếp trên ảnh chụp LCD lúc `HUD READY (P135) - PHOTO LCD`:
     - (a) `LV` + `DM se/ce/we/ws/gb/al/bf` + 9 dòng `C:` cho biết `StartRawEncode` đã gọi `StartEncCRM` (`0xE07BAF68`) chưa hay đang dừng ở `Waiting For Exposure` / `Wait StartExposure` / lỗi `AlgsMgr`.
     - (b) `BY` + `B0/B1/B2` cho biết 6 buffer Pool 10 đang có **Bayer thật** hay toàn `FFFFFFFF`.
     - (c) `SIT=... CRW=...` (chỉ đọc khi `al>0` hoặc ctx `0x2BEC8` hợp lệ): Sitter ver `0xD2710074`
       (kỳ vọng `0x107F0249`), CRaw `0xD2721000/1008/101C`.
     - (d) `DM se= ce= we= ws= gb= cr3= ec= bw= bf= al= af=`: `cr3`=`MVR_GetInputBufferCR3`,
       `ec`=`AlgsEncCompCBR`, `bw`=`BufferWriteCompleteCBR`, `bf`=`bayer full`, `af`=`Algs FreeEncBuff`;
       nhóm key (`cr3/ec/bw/bf`) đứng trước `al/af` để không bị truncate 74 ký tự.
     - (e) `LV ... prv=%d`: gate của `GetRawMovieMainAddr 0xE0A9EC0C` là
       **`[0x8E60+0x1C]` = `prv` != 2** (literal `0xE0A9EF88 = 0x8E60`), không phải
       `ctrl+0x1c`; `LV` giữ `lf` (`ctrl+0x58`) như cũ.
   - Tuỳ kết quả (a) & (b): gỡ nút thắt ở `StartRawEncode`/`AlgsMgr` (nếu đã có Bayer thật), hoặc dùng `I2iDmac` nối từ Movie RAW ring (`MemoryNavigator` type `0x12`) vào buffer Pool 10 trước `StartEncCRM` (nếu Pool 10 toàn `FFFFFFFF`).
2. **Mục tiêu 2 — C-Log 2 tầng 1D tone (tạm gác sau khi chốt Goal 1):**
   - Đã ghi toàn bộ bằng chứng `0xE0840C5C` và kế hoạch hook dump `TONE_LIVE.BIN` (2,048 B) vào [CLOG2_ON_R8.md](CLOG2_ON_R8.md).

---

## 7. File / commit / artifact

- Code module: [crm_exp.c](ml_build_r8_150/modules/crm_exp/crm_exp.c).
- Script: [prepare_crm_card.sh](scripts/prepare_crm_card.sh) (hỗ trợ `--p0a-mask <N>`, mặc định `3`; tự archive `CRASH00..99` nếu đầy, xoá `CRMDM2.LOG` cũ khi prep), [build_r8_ml.sh](scripts/build_r8_ml.sh), [collect_crm_logs.sh](scripts/collect_crm_logs.sh).
- Log các lần chạy: `analysis/runs/run4…run54`.
- Tài liệu: `CRM_STATUS_AND_PLAN.md` (bản này), `CLOG2_ON_R8.md`, `CRM_PHASE1_STATIC_DIG.md`, `CRM_ROM_AUDIT_SUMMARY.md`,
  `R8_CRAW_RE_MAP.md`, `CRAW12_REMAINING_RE.md`, `R8_CRM_RAW_MOVIE_RE.md`.

---

## 8. Checklist & Cây quyết định Test #55

### 8.1 Checklist sau khi cài & chạy Test #55 (chỉ bật `crm_exp.en`, tập trung Goal 1)
1. Trên thẻ chỉ có `ML/SETTINGS/crm_exp.en` (không bật `lvlut.en`/`ogprobe.en`); `crm_exp.cfg` có `crm.rawpath=1`, `crm.p0a_mask=6` (default mới), `crm.arm=0`, `crm.lv_stop=0`, `crm.quiet=2`, `crm.pool20=1`, `crm.small_p20=1`, `crm.crash_rec=1`.
2. Đưa máy về **Movie 4K 25p** (`4K-U 25.00P`, đúng bảng `3840×2160` của RAW Movie), mở ML menu → **`CRM: FULL SETUP`** → **đóng menu bằng nút Thùng rác/Trash** (KHÔNG dùng `MENU`).
3. Bấm **REC**, đợi **1–2 s** cho tới khi dưới màn hình hiện dòng xanh **`HUD READY (P135) - PHOTO LCD`**, rồi **chụp ảnh rõ nét toàn màn hình LCD** gửi lên! Báo cáo 21 dòng: header 2, `LV`, `BY`, `B1`, **`SIT/CRW`**, `DM`, `C:`×7, `T1:`×2, `T0:`×2, `I:`×2.

### 8.2 Cây quyết định ngay sau ảnh chụp LCD Test #55
- **`B0/B1/B2` có dữ liệu khác `FFFFFFFF` + `DM`/`C:` chỉ rõ bước kẹt sau `bayer full`:** front-end đã ghi Bayer thật — vá đúng 1 nút thắt ở `StartRawEncode` / `AlgsMgr` là quay được `.CRM` native!
- **`B0/B1/B2` toàn `FFFFFFFF`, `DM se>0` tới được `StartEncCRM`:** giữ nguyên back-end `.CRM` native, chỉ cần dùng `I2iDmac` copy từ Movie RAW ring (`type 0x12`) vào buffer Pool 10 trước `StartEncCRM`.
- **`we>0` / `ws>0` (`Waiting For ExposureFrame` / `Wait StartExposure`):** mở hàm set `[ctrl+0x10]` / `MVR_StartExposure` (`0xE0A9ED24`) hoặc `[job+0x1C4]`.


---

## 9. Step 0 — đã làm 2026-12-19 (chưa chạy Test #55)

1. **Default an toàn**: `crm.p0a_mask` trong `crm_exp.c` và `P0AMASK` trong `prepare_crm_card.sh`
   đổi **3 → 6** (`Arm/Buf + S60`, tắt `J314` và `C9`); menu help ghi rõ default 6. Tránh
   footgun `CRASH07 :2858` nếu prep quên `--p0a-mask 6`.
2. **HUD Test #55**: `crm_lcd_show_final_report` thêm dòng **`SIT=ver ctl=... CRW=power/status/101C gC8=...`**;
   chỉ đọc MMIO khi `c_al > 0` (DM có Algs/Sitter) hoặc `0x2BEC8` là pointer RAM hợp lệ; nếu không
   in `SIT=skip(al=0)`. Đồng thời giảm `C:` 9→7, `T1` 3→2, `T0` 3→2, `I` 3→2 để tổng **20 dòng**
   + HUD, không tràn khỏi 21 dòng (code cũ vẽ 24 dòng, `I:` bị trôi khỏi màn hình).
3. **Static trace**:
   - `0xE0731028` = `ldr r0,[r0]; cmp r0,#1; return *ptr==1`; **23 callers** đầy đủ (9 trong
     `0xE07312xx..16xx` + 14 trong `0xE0C96/9D/A1/A3/A4`, gồm `0xE0CA1F2E`).
   - `0xE0CA1E3A` (job builder): `r5 = 0xE0773890(1)`; `0xE0CA1F2E` gọi `0xE0731028(r5)` rồi
     `[job+0x1C4] = kết quả`; trước đó `[r5+0x6C]==1 → [job+0x1C0]`; consumer tại
     `0xE08E9730` so `[job+0x1C4]` với 2 (`bls 0xE08E9778`), nên đây là **mode code 0/1** cho
     raw-movie DMA. Nếu Bayer vẫn `FF`, ứng viên vá **chỉ khi REC/rawflag** tại nhánh này
     (không bật lúc LV idle).
   - `StartEncCRM`: `0xE07BB066` (10 direct callers, gồm `0xE0A9D9D8`) và `0xE07BAF68`
     (3 callers, gồm `0xE0A9E766`); `StartRawEncode 0xE0A9E706` gate `rawflag bit0`,
     `ctrl+8==0`, `ctrl+0x18!=0`; `0xE0A9D9D8` gọi `0xE0A7...` rồi `StartEncCRM`.
4. **EDW Raw release trace (round 13/14/15)**: `FreeEncodeData` `0xE05B0950` (gọi
   `FreeEncBuffer` `0xE05B0AD2`/`0xE05B0AFA`) có **1 caller `0xE05CEA92`** nằm trong
   **`encdrwrapH26XCheckVes`/VES debug** (`0xE05CE910`: `testStopMultiEnc`, `B:/ves.bin`) —
   **không phải CRM**; `fe`/`rl` chỉ là chẩn đoán. `0xE086472C/4772/4844/8E18` = **`MainFrame::Job.c`**
   (JPEG/HEIF still), không phải CRM. `0xE07C1E44` = **`AlgsFreeEncBuff 0xE07C1E0E`**
   (`MovieRecorder.c`, string `Algs FreeEncBuff FrameNo`): caller duy nhất `0xE07BC2C0`
   = vùng `MVR_StopRecord`/`testUnitRecord` (stop/test), không phải per-frame REC. Vậy
   release buffer trong REC phải qua callback `AlgsEncCompCBR`/EDW Raw hoặc
   `MVR_GetInputBufferCR3`/`0xE07C1E5E` — trace tiếp. `MVR_GetInputBufferCR3 0xE07C14B2`
   **chỉ gọi từ `0xE0A9ECD4` trong `GetRawMovieMainAddr 0xE0A9EC0C`** (1 caller `0xE0CA40C0`,
   ImgSche); gate: `rawflag bit0` + `[ctrl+0x1c] != 2`. `GetRawMovieBuffer 0xE0A9E8AA` caller
   `0xE0CA40BC`. → `cr3=0` = GetRawMovieMainAddr không chạy/gate fail/log bị cắt;
   `AlgsEncCompCBR 0xE05AF926` body không trực tiếp gọi `FreeEncBuffer`.
   `BufferWriteCompleteCBR` `0xE05AF518`
   callers `0xE05B0500`/`0xE05B0D9E`; `AlgsEncCompCBR` `0xE05AF926` (callback pointer, không
   BL caller); `StartEncode` caller `0xE05AF904`.
5. **Sitter trace (round 11)**: sửa nhãn sai — `0xE05F41C4` là **`VCodecGvCme.c` init của H.26X**
   (string `Sitter is not booted.` `0xE05F43C4`), callers `0xE05ACD22`/`0xE05AE022` trong
   `MovieDS::EncDrvWrapperH26X.c`; **không phải Sitter init**. Sitter boot thật: `Codec::SitterKick.c`
   `0xE0537030`, `SitterInit` `0xE07B53E4`, firmware Xtensa `0xE1D11ECC` (`SitterMainInitialize`/
   `SitterMainTask`/`BootCmp`). Vì H26X LV bình thường đã gọi `VCodecGvCme` (và nó không báo
   "not booted"), Sitter HW trên R8 **có boot** cho movie; CRaw có thể dùng chung.
   `StartEncCRM 0xE07BB066` gọi `0xE05CFCCE`/`0xE05CFD18` nằm trong **`MovieDS::EncDrvWrapper.c`**
   (strings `EDW Create`, `CRM Instance Create`, `testEDWCRMmvr*`) = **EDW CRM wrapper**; callback
   table `0xE05CF96C` gồm `0xE05CF513/F4E1/F4C5/F4B1/F4A5/F491` (log `testEDWCRMmvrAlgsBufferCBR/
   ErrorInfo/IdentifyDoneCBR/BufferUsageCBR/TransferCBR/EncodeCBR`; `AlgsBufferCBR`/`EncodeCBR`
   chỉ log) — đọc tiếp `0x05CFCCE`/`0x05CFD18`/EDW CRM để tìm release buffer; `0xE07B5134` callers
   `0xE07BC172`/`0xE07C1ECC`.
   - **EDW Raw (`EncDrvWrapperRaw.c`, `0xE05AF14C`)**: `ALGSMGR_StartEncode` caller `0xE05AF904`;
     `FreeEncBuffer` callers `0xE05B0AD2`/`0xE05B0AFA` + `0xE07C1E44`; callbacks
     `BufferWriteCompleteCBR 0xE05AF550`, `AlgsEncCompCBR 0xE05AF968`, `CRXStopEncode 0xE05AFAA0`,
     `ENCDRWRAP_StartupEncoder 0xE05B06A8`; string `Release after free ! 0xE05AF1D8`. Đây là nơi
     phải xác nhận buffer có được `AlgsEncCompCBR`/`FreeEncBuffer` trả về Pool 10 hay không.
6. Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**, staged `sd_card/ML/MODULES/crm_exp.mo`.
7. **Chưa làm**: chạy Test #55; nếu cần đọc Sitter khi `al=0` thì phải xác minh thời điểm H26X
   init (`0xE05ACD22`/`0xE05AE022`) đã chạy (hiện guard `al/ctx` để tránh bus fault).


---

## 10. Review Step 0 (2026-12-19)

**Đã sửa sau review (vòng 2):**
1. **Sửa nhầm `s1c` của vòng review trước**: literal `0xE0A9EF88 = 0x8E60`, nên
   `GetRawMovieMainAddr` đọc `[0x8E60+0x1C]` = **`prv`** (đã có sẵn trong `LV`), không phải
   `[ctrl+0x1C]`. Bỏ `s1c`, trả lại **`lf`** (`ctrl+0x58`); ghi đúng gate `prv != 2`.
2. **T1 fallback**: đổi `2u` → `n_crm` để khi `C:` không có dòng vẫn vẽ đủ T1 (trước chỉ 2 dòng).
3. **SIT/CRaw MMIO an toàn**: chuyển đọc MMIO `0xD2710074/0xD2711000/0xD2721000/1008/101C`
   xuống **sau lần `refresh_yuv_from_rgb()` đầu tiên** (đã vẽ đủ 19 dòng + `HUD READY`), rồi
   vẽ đè dòng `SIT` và flush lần 2. Nếu CRaw clock tắt gây bus fault, report chính vẫn còn trên LCD.
4. **Thứ tự `DM`**: `al` có thể lớn, nằm trước `ec/bw/cr3` → dễ bị cắt ở 74 ký tự. Đổi
   `DM se ce we ws gb cr3 ec bw bf al af` (key counts trước).
5. Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; staged; QEMU vẫn tắt.

**Rủi ro còn lại (chưa sửa/không sửa được không có máy):**
- `SIT` MMIO chỉ đọc khi `c_al>0` hoặc `0x2BEC8` valid pointer; nếu pointer stale mà Sitter
  clock tắt vẫn có thể bus fault, nhưng bây giờ **sau lần flush đầu** nên report chính không mất;
  `SIT=skip(al=0)` nếu không đủ điều kiện. Vẫn cần body xác nhận.
- `DM` counts chỉ quét **600 entry cuối** mỗi ring (C: 400, hiển thị 7); nếu >600 log trong
  cửa sổ REC, `se/ce/we/ws` có thể bị sót → đọc `C:`/`T1/T0/I` để đối chiếu. Có thể tăng
  scan lên 900–1200 (một lần tại P135, không nằm trong vòng 5 ms) ở Test #56 nếu cần.
- `T1` fallback chỉ chạy khi `C:` vẽ 0 dòng (C là T1 lọc CRM); nếu C có dòng, T1 không lặp lại —
  đúng thiết kế, không phải mất dữ liệu.
- `af` (`Algs FreeEncBuff`) chỉ tăng ở stop/test; **không phải** per-frame release. `SIT/CRW`
  đọc MMIO là read-only; chưa có bằng chứng body.
- Worktree qemu-r8 có các binary dirty không thuộc CRM (`build_R8_150_menu/autoexec.bin`,
  `platform/R8.150/build/*`); chỉ `crm_exp.mo` là artifact Test #55; autoexec vẫn `dfda...`.
- Không có body → mọi kết luận từ run52/53 + static; Test #55 chưa chạy.


**Review v2 — autoexec note:** `prepare_crm_card.sh` copy `build_R8_150_menu/autoexec.bin`
hiện md5 **`5bccc65d76a3897cea205b2d578dd4aa`** (commit `592b33be`), không còn `dfda...` của
run52; cùng size `275040 B` và cùng `R8_150.sym`. Nếu muốn tái lập đúng run52, phải restore
`autoexec.bin` cũ; nếu không, Test #55 dùng core `592b33be` (ogprobe/CLog2 commit, không đổi CRM).


### Review v3 — sửa mốc trigger final report (sau ảnh Test #55)
Ảnh Test #55 cho thấy màn treo ở `t=390 ms` (ngay `LOCAL_MOVIE_RECORD_BUFFERFULL`), **P135+800 ms** (và cả P135+200 ms) có thể không bao giờ tới. Đã đổi trigger:
- `used10 >= 135 MiB` (đủ 6 buffer Pool 10) **hoặc** `t >= 280 ms` → `crm_lcd_show_final_report("P10"/"EARLY")` rồi `break`; nếu P135 xảy ra sớm hơn thì vẫn ưu tiên mốc 280 ms (trước freeze 390 ms). Bỏ phụ thuộc `p135_t0 + 200/800`.
- Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; `P135` vẫn dùng cho live HUD; final report `why=P10/ EARLY`.
- Ảnh live cũng xác nhận: `0xE05B0950` (`EncDrvWrapperRaw`) chạy mỗi 40 ms với input Bayer khác 0 → `StartRawEncode`/`StartEncCRM` **đã thông**; nút thắt nằm trong `0xE05B016A`/AlgsMgr/Sitter hoặc Bayer DMA.


### Review v4 — ảnh Test #55 (P10 t=12ms): trigger P10 quá sớm
Ảnh final chụp **thành công** (`HUD READY (P10)`) nhưng snapshot ở **t=12 ms**, trước khi frame/encode bắt đầu:
- `SIT=107F0249` ⇒ **Sitter HW có thật, boot đúng version**; `ctl=0`, `CRW=0` (lúc 12 ms chưa init).
- `p10=140276K` = **6 buffer Pool 10 được cấp ngay lúc alloc**; `BY st=111111 w=0 bs=0/0`; `B0=1393EC00:FFFFFFFF`, `B1=15013A00:FFFFFFFF`, `B2=FFFFFFFF` (buffer state 1, chưa có frame).
- `ST st8=0 st18=1 s60=0 rf=03 ...`; `LV cur=0 prv=2 fc=712 ...`; `prv=2` (gate `GetRawMovieMainAddr` chặn `cr3`); `DM gb=1, se=0, cr3=0, ec=0, bw=0, bf=0`; `C:` chỉ tới `LVENCODE_CTRL_StartMovie`; `p0a=151/292/146/146`, `F=0`.
- **Kết luận**: `used10>=135 MiB` bắn ngay khi 6 buffer **được cấp** (không phải khi có frame) → P10 trigger vô dụng. Ảnh không cho biết Bayer thật/encode.
- **Sửa**: bỏ P10; trigger khi **`s60 != 0` (`ctrl+0x60`, First StartExposure) và t>=300 ms**, fallback **t>=330 ms** (freeze ~390 ms). Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; **card chưa cắm nên chưa cài**.
- Ảnh xác nhận thêm: `0xE05B0950` (RAW input) chạy mỗi 40 ms (live photo trước), nên `StartRawEncode`/`StartEncCRM` đã thông; cần snapshot sau `s60=1`/trước freeze.


---

## 11. Test #57a — NULL guard `EncDrvWrapper.c:865/:886` (2026-12-19)

Từ ảnh Test #56 (`CRM[DM0] t=218ms`): `ASSERT: nullptr at MovieDS::EncDrvWrapper.c:865 (ImgDevelop:e05cfcdb)`;
`0xE07BB066` (MVR MP4 path) gọi `0xE07BAF18(1)` tìm context `kind=1` nhưng đang ở CRM (`ck=3`) → `r0=NULL`
→ `0xE05CFCCE` assert. Thêm 2 patch vào `crm_apply_rawpath_patch` (rawpath=1):
- `0xE05CFCD4`: `0xF29CD107` → **`0xBD70D107`** (`bne 0xE05CFCE6 ; pop {r4,r5,r6,pc}`)
- `0xE05CFD24`: `0xFCCAF29C` → **`0xFCCABD70`** (`pop {r4,r5,r6,pc}`)
- `struct patch ps[7]→[9]`, `mmu_reserve_pages_for_patches(ps,9)`, `apply_patches(ps,9)`;
  stock check + readback note thêm 2 word. `r0!=NULL` giữ nguyên đường stock; `r0==NULL` trả 0, không assert.
- Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**, staged `sd_card/ML/MODULES/crm_exp.mo`;
  **card chưa cắm (`NO_CARD`) nên chưa cài**. Test #57a **chưa bật** gate Bayer `[job+0x1C4]`
  (chỉ sửa assert; giữ p0a_mask=6, trigger s60+300/330).
- Next: cài thẻ → Test #57a; đọc `ASSERT` hết chưa, `CRW`, `B0/B1`, `cr3/ec/bw`; nếu `B0/B1` vẫn
  `FFFFFFFF` → Test #57b mở gate `[job+0x1C4]` có điều kiện REC (kế hoạch §Giai đoạn 2A).


### Test #57a result (ảnh `CRM[EXP] t=307ms`, build `2dda561b…`)
- **NULL guard thành công**: không còn `ASSERT: EncDrvWrapper.c:865`; `en=1`, `F=0`, `p0a=755/1500/750/750`; final report chạy ở 307 ms.
- `ST st8=0 st18=1 s60=1 rf=03 edw=0CAFA000 ck=3`; `LV cur=1 prv=0 fc=1058 c0C=1 exp=1052 lf=1058 s0=1057:1A667200 s1=1058:000` → **gate `prv != 2` đã pass**.
- `DM se=0 ce=1 we=1 ws=0 gb=1 cr3=0 ec=0 bw=0 bf=1 al=0 af=0`:
  - **`StartRawEncode` chưa gửi (`se=0`)**; `ce=1` (`cannot StartRawEncode`, có thể log cũ), `we=1` (`Waiting For ExposureFrame`); chưa `cr3/ec/bw`.
  - `BY st=222222 w=0 bs=0/0`; **cả 6 buffer state 2**; `B0=1393EC00:FFFFFFFF`, `B1=15013A00:FFFFFFFF`, `B2=FFFFFFFF` → **vẫn toàn `FF`**; `bf=1`.
  - `SIT=107F0249 ctl=0 CRW=0/0/0` → Sitter top sống, CRaw core chưa bật vì encode chưa chạy.
  - `C:`: `mvrStartWriteStreamCBR` → nhiều `[MOVIEWAIT]` → `bayer full` (41991.600); không có `StartEncCRM`/`Algs`/`MVR_GetInputBufferCR3`.
- **Kết luận**: Test #57a đã gỡ assert; giờ kẹt ở **`StartRawEncode`/Waiting For Exposure** + **Bayer front-end vẫn FF** (gate `[job+0x1C4]` chưa mở).
- **Next Test #57b (đề xuất)**: mở `[job+0x1C4]` (`0xE0CA1F2E`/`0xE0731028`) **chỉ khi REC CRM** (`st8==0 && st18==1 && rf&1`); chạy lại; kiểm tra `BY` có khác FF không, `se/we/cr3` có tiến không. Nếu `BY` vẫn FF hoặc `we` vẫn 1 → trace `0xE0A9E730..E75A` (`RawEncode Waiting For ExposureFrame`) để tìm điều kiện exposure.


---

## 12. Test #57b — conditional `0xE0731028` hook (`crm.bayer_dma=1`)

Từ Test #57a: `StartRawEncode` không được gọi vì **cùng predicate `0xE0731028`**
(`return *(uint32_t*)r0 == 1`) trả 0 ở cả `0xE0CA1F2E` (Bayer DMA gate) và
`0xE0CA4136` (`LvCompIF` → `StartRawEncode`).

- **Hook `0xE0731028`** (10 bytes stock: `ldr r0,[r0]; cmp r0,#1; beq +2; movs r0,#0; bx lr`):
  - `0xE0731028`: `0x28016800` → **`0xF000F8DF`** (`ldr.w pc,[pc,#0]`)
  - `0xE073102C`: `0x2000D000` → **`&crm_israw_tramp`**
  - `crm_israw_tramp` (ARM, `push {r4,lr}; ldr r1,[sp,#4]; bl crm_israw_hook_c; pop {r4,pc}`)
    → `crm_israw_hook_c(r0=ptr, r1=caller_lr)`:
    - nếu `caller_lr&~1` là **`0xE0CA1F32`** hoặc **`0xE0CA413A`** **và** REC CRM
      (`ctrl@0x8E60` hợp lệ, `st8==0`, `st18!=0`, `rawflag bit0=1`) → trả **1**;
    - ngược lại chạy stock `*(uint32_t*)r0 == 1`.
  - Idle LiveView (`st8=1, st18=0`) và 21 caller còn lại giữ nguyên stock → tránh `:2858`.
- Config mới **`crm.bayer_dma`** default `0`; `prepare_crm_card.sh` thêm `--bayer-dma`;
  Test #57b bật `--bayer-dma 1` (rawpath=1, p0a_mask=6). `crm_mod_deinit` unpatch 2 word.
- Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; đã cài thẻ + eject.
- **Kỳ vọng Test #57b**: `B0/B1/B2` khác `FFFFFFFF`; `DM se>0`, `CRW` khác 0, `cr3/ec/bw`
  bắt đầu; nếu vẫn `FF`/`we=1` → trace `0xE0A9E730..E75A` / gate `I2iDmac`.


---

## 13. Test #57c — bypass `MemIfSelfRefresh.c:25` assert (`crm.sr_bypass=1`)

Từ Test #57b: hook `0xE0731028` đưa được vào CRX/MovWriter (`crxuInitializeCrxLibParam`,
`RawWidth/RawHeight`, `gMovWriter_1 CreateSC(MVI_7756)`, `algsmgrPrepareEncode`), rồi assert
`Peripheral::MemIfSelfRefresh.c:25` (`MovWriter_1:e09238fd`). Helper `0xE09238EA` kiểm bit
`(1<<(r0-1))` trong `*r1`; thiếu bit → assert; `r1` valid (không phải null deref).

- Patch `0xE09238F4`: `0xD008420A` → **`0xE008420A`** (`tst r2,r1 ; beq 0xE092390A` →
  `tst r2,r1 ; b.n 0xE092390A`) ⇒ luôn return, bỏ assert (diagnostic; mọi caller helper).
- Config mới `crm.sr_bypass` default 0; `prepare_crm_card.sh --sr-bypass`; `crm_mod_deinit` unpatch.
- Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; cài thẻ cùng `bayer_dma=1`,
  `sr_bypass=1`, `rawpath=1`, `p0a_mask=6`; đã eject.
- **Kỳ vọng Test #57c**: `MovWriter_1` qua assert → `CRW` bật? `C:` tới `StartEncCRM`/`Algs`?
  `B0/B1` có dữ liệu Bayer thật? `isp wait/miss` giảm? Nếu nổ assert khác/hang → logs.
- Rủi ro: bypass toàn bộ bit-check của helper (không chỉ 1 bit); chỉ dùng diagnostic; nếu qua
  được phải làm Test #57d set đúng bit mask/khởi tạo self-refresh thay vì bypass.


### Test #57c result (ảnh `CRM[EXP] t=312ms`, build `ed4964a7…`, `sr_bypass=1`)
- **Assert `MemIfSelfRefresh.c:25` đã hết**; `en=1`, `F=0`, `p0a=128/246/124/123`; HUD final ở `t=312ms`.
- Nhưng **chưa tiến tới encode/Bayer**:
  - `LV cur=0 prv=1 fc=442 c0C=1 exp=437 lf=442 s0=442:1A867200 s1=441:19492400` → `exp` trễ 5 frame; `prv=1` (gate pass).
  - `DM se=0 ce=1 we=1 ws=0 gb=1 cr3=0 ec=0 bw=0 bf=0 al=0 af=0` → `StartRawEncode` **chưa gửi**; `we=1` (Waiting For ExposureFrame).
  - `BY st=222222 w=0 bs=0/0`; `B0=1393EC00:FFFFFFFF`, `B1=15013A00:FFFFFFFF`, `B2=FFFFFFFF` → **vẫn toàn FF**; `bf=0`.
  - `SIT=107F0249 ctl=0 CRW=0/0/0`; Sitter top sống; CRaw chưa bật.
  - `C:` `mvrStartWriteStreamCBR` + nhiều `[MOVIEWAIT]`; `T0: GCtrlSrv ExPAT_WoL(B)`, `AUTH...`; `I: 0x4000`; không thấy `StartEncCRM`/`Algs`/`CRX init` trong 7 dòng cuối.
- **Kết luận**: `sr_bypass` chỉ gỡ assert; có thể đang che **bit self-refresh cần thiết** khiến exposure/ISP không chạy (`exp` trễ, `we=1`) → `StartRawEncode` không gửi; **Bayer vẫn chưa chứng minh**.
- **Next Test #57d**: hook `0xE09238EA` ghi `r0/r1/*r1` + **set đúng bit** (không bypass) → kiểm tra `exp` có đuổi `lf`, `se/cr3`, `CRW`, `B0/B1`; nếu vẫn `we=1` → trace `0xE0A9E730..E75A`/`0xE0CA4136`/`0xE0A9D620`.


---

## 14. Test #57d — hook `MemIfSelfRefresh` helper (`crm.sr_fix=1`)

- Hook entry `0xE09238EA` (stock `W0=0x6809B510`, `W1=0x1E402201`):
  - `0xE09238EA`: → `0xF000F8DF` (`ldr.w pc,[pc,#0]`)
  - `0xE09238EE`: → `&crm_sr_tramp`
  - `crm_sr_hook_c(r0, r1)`: ghi `r0`/`r1`/`*r1`; nếu `r0>=1 && r0<=32` và thiếu bit
    `1<<(r0-1)` trong `*r1` thì **set bit** (`*r1 |= bit`, đọc lại `crm_sr_mask2`); trả
    `(r0-1)` như stock; không assert.
- Instrument:
  - HUD thêm dòng `SR r0=%d r1=%08X m=%08X/%08X b=%d IH=%d/%d` (bit index, mask ptr,
    old/new mask, bit, israw hits/forced).
  - `crm_israw_hook_c` đếm `crm_israw_hits` (mọi call `0xE0731028`) và `crm_israw_forced`
    (2 call site + REC CRM).
- Config `crm.sr_fix` default 0; `--sr-fix 1` (sr_bypass=0); build `crm_exp.mo`
  **`5d9784961fcce92a95c6dc3333466f62`**; `SYM_OK`; **card chưa cắm nên chưa cài**.
- **Đọc Test #57d**:
  - `SR` + `IH`: hook có được gọi không; `m old/new` bit nào thiếu; `IH hits/forced` israw
    hook có hit không.
  - `exp` có đuổi `lf`; `we/se`; `cr3/ec/bw`; `CRW`; `B0/B1` thật/FF.
- Run: `--bayer-dma 1 --sr-fix 1` (sr_bypass=0), giữ `rawpath=1, p0a_mask=6`.


**Review Test #57d (vòng code):**
- Đã sửa: (1) SR line từng bị chèn nhầm vào `crm_lcd_dump_diag` (biến `n/lbuf` không tồn tại);
  (2) comment lồng `/*`; (3) reset `crm_sr_mask/mask2/bit` đầu hook (tránh stale); (4) cho phép
  mask ptr ở alias `0x4/0x5...` (`<0x60000000`); (5) HUD `b=%08X` (bit 31 không âm).
- Verify object: `crm_sr_tramp` ARM `push {r4,lr}; bl crm_sr_hook_c; pop {r4,pc}`; relocation
  `R_ARM_ABS32 crm_sr_tramp`; stock `0xE09238EA=0x6809B510`, `0xE09238EE=0x1E402201`.
- Row budget: 8 base (gồm SR) + C7 + T0 2 + I2 = 19/21; assert case 19/21.
- Build **`5d9784961fcce92a95c6dc3333466f62`**; `SYM_OK`; card vẫn `NO_CARD`.
- Rủi ro còn lại: việc set bit mask có thể chưa đủ/không đúng nghĩa; nếu `r1` ngoài range hoặc
  mask không phải RAM ghi được → `SR m=0/0`, hook vẫn return (không assert); phải đọc `SR`/`IH`
  trên ảnh. Nếu `exp` vẫn trễ `lf`, trace `0xE0A9E730..E75A`; nếu `IH=0/0` → israw hook không hit.


### Fix boot/menu crash (Test #57d v3)
- Nguyên nhân: hook `0xE09238EA` ghi `*r1 |= bit` **ngay cả khi đang boot/LV/mở menu**; helper
  còn được dùng ngoài `MovWriter_1`; ghi mask sớm làm hỏng self-refresh → treo khi mở menu.
- Sửa: chỉ ghi mask khi **REC CRM** (`st8==0 && st18!=0 && rawflag bit0`, qua
  `crm_israw_force_state()`); ngoài REC chỉ ghi nhận `r0/r1/mask` (không ghi mask), vẫn return
  như `sr_bypass`; không assert.
- Build `crm_exp.mo` md5 **`5d9784961fcce92a95c6dc3333466f62`**; `SYM_OK`; card hiện `NO_CARD`.
- Nếu vẫn treo khi mở menu với `sr_fix=1` → lỗi ở entry hook/trampoline, không phải ghi mask;
  khi đó bỏ entry hook, quay lại `sr_bypass` (bản 57c boot được) và instrument cách khác.


---

## 15. Test #57e — bỏ `sr_fix` lỗi, thay bằng `sr_probe` chỉ đọc tại entry thật `0xE09238E8`

**Đọc lại ROM (sửa nhận định trước):**
- Hàm `MemIfSelfRefresh` bắt đầu ở **`0xE09238E8`** (4-byte aligned; **153 caller**), không phải `0xE09238EA`.
  - `0xE09238E8: ldr r1,[pc,#0x20]` → literal **`0xDFFC4FA8`** (thanh ghi trạng thái self-refresh DRAM).
  - `0xE09238EC: ldr r1,[r1]` → mask = `*(0xDFFC4FA8)`.
  - `tst r2,r1; beq 0xE092390A` ⇒ **bit CLEAR mới return; bit SET mới assert** (trước đó hiểu ngược).
- `sr_fix` cũ patch lệch 2 byte tại `0xE09238EA` → `ldr.w pc,[pc,#0]` đọc rác → crash cứng lúc boot; còn tưởng mask là con trỏ RAM. **Đã xoá hoàn toàn** khỏi code/config/script.

**Thay bằng `sr_probe` (chỉ đọc, không ghi):**
- Patch entry thật `0xE09238E8`: `W0 0xB5104908 → 0xF000F8DF`, `W1 0x22016809 → &crm_sr_tramp`.
- `crm_sr_probe_c(r0)`: đọc `*(0xDFFC4FA8)`; ghi `SR r0/mask/bit/assert`; **không ghi bất kỳ đâu**; trả `r0-1` (bypass assert).
- HUD: `SR r0=%d m=%08X b=%08X a=%d IH=%d/%d` (`a=1` = bit đang set = điều kiện assert).
- Config mới `crm.sr_probe` default 0; script `--sr-probe`; `sr_bypass` vẫn giữ nhưng loại trừ; build
  **`5d9784961fcce92a95c6dc3333466f62`**; `SYM_OK`; card hiện `NO_CARD`.
- **Kỳ vọng Test #57e**: boot/menu ổn (không ghi MMIO); `SR` cho biết `r0`/bit nào/`a=0|1`;
  `IH` cho biết israw hook hit; nếu `a=1` mà bypass → nhiều khả năng exposure stall như 57c;
  hướng sửa tiếp là xử lý trạng thái self-refresh (không ghi bừa vào `0xDFFC4FA8`).

---

## 16. Test #59a — build 72eca1b5 (Prima gated bit9 + ED HUD row)

- Code changes in `ml_build_r8_150/modules/crm_exp/crm_exp.c`:
  - `crm_prop0a_hook_c`: add `bit == 32u` (Prima) allowed only when `crm_p0a_mask & 512` and `crm_in_rec_crm()`.
  - `crm_lcd_show_final_report`: add read-only row
    `ED e4=%u s128=%u f110=%u e30=%u cb28=%08X sm=%u`
    (`[edw+4]`, `[edw+0x128]`, `[edw+0x110]`, `[edw+0x2FE30]`, `[edw+0x28]`, `SMode=[0x1392BC+0x10]`).
  - `n_crm` reduced 7→6 (normal) / 4→3 (assert) to keep ≤21 rows.
- Build: `crm_exp.mo` md5 **`72eca1b54a3deaa2a579cc96a5313ba7`**; staged `sd_card/ML/MODULES/crm_exp.mo`; 0 warning; **SYM_OK**.
- Card: **NO_CARD** (not installed yet).
- When card mounted, install:
  `./scripts/prepare_crm_card.sh --enable 1 --pool-target 10 --pool20 1 --small-p20 1 --rawpath 1 --bayer-dma 1 --sr-probe 1 --sr-bypass 0 --skip-algs 0 --crash-rec 1 --quiet 2 --p0a-mask 902`
  then run 4K 25P → CRM FULL SETUP → Trash → REC → `HUD READY (EXP)`.
- Decision table (from plan):
  - `s128==0` → StartupEncoder chưa chạy; `cb28==0` → mvrEncode callback chưa có; `f110!=0` → CRX EmptyEncode rẽ nhánh; all OK → trace `0xE053E8C4`/`0xE05CE854`.
  - `B0/B1/B2` + `sm` → xác nhận sensor mode / Bayer; còn FF thì chuyển I2iDmac.

---

## 17. Test #60 — Mở khóa front-end `Engine::PprchMvRawPro` + `Gmt row[2]+0x6C` (`crm.rawpro_unlock=1`)

Chi tiết ROM đầy đủ: [CRM_BAYER_MODE_DEEP_DIG.md](file:///Users/tungdl/Documents/qemu-r8/analysis/CRM_BAYER_MODE_DEEP_DIG.md) (v2.2.1, §2.2).

### 17.1 Chuỗi ROM đã xác minh (`gang100.bin`)
- `0xE071B532..0xE071B556` (`MovieSize == 10`) → `Gmt row[2] + 0x6C = 1` → `0xE0CA1F18` ghi `[job + 0x1C0] = 1`.
- `0xE0C1AF34` / `0xE0C1B256` chỉ mở đường `0xE0BE4002` → `0xE0C09088` (assert `Engine::RawPro.c:2243` nếu `[0x181550 + 0x1C] == 4`) khi `[job + 0x1C0] != 0`.
- `0xE0C1B100` → `0xE0BE2D3E` → `0xE0C0B89C([0xF544])` (**`Engine::PprchMvRawPro.c`**, bảng Case-0 `0xE224315C` → descriptor `0xE22434E0`, bảng kênh DMA `0xE22439E4`).
- R8 **vẫn giữ nguyên descriptor RAW-movie**: `desc[3]/desc[4]` (6K FF `6192×3496`, 60/65 word giống `desc[0]`) và `desc[5]/desc[6]` (4K Crop `3760×2116`, 61/65 word giống `desc[8]`), với `rp[1] = 3` (ON) và `r7[1] = [55, 3, 1, 9, 10, 7, 93, 94]` (đảo kênh DMA 1↔3).
- `0xE0C076B0` (**`Engine::RawPro.c`**) chép 56 B vào `0x181550`; khi `[0x181550 + 0x1C] != 4`, `0xE0C0772A..0xE0C077A8` mở kênh DMA và `0xE0C08CEA` (`0xE0C08D18`) nạp `[job + 0x168]` (`GetRawMovieMainAddr`) mỗi frame qua `0xE0847518`.

### 17.2 Bản vá & sửa lỗi review trong `crm_exp.c`
- `0xE071B54C` (`0xE0710000`): `0x2600D033` → `0x2601D033` (ép `Gmt row[2] + 0x6C = 1`).
- **`0xE0C09094` guard (`0xE0C00000`)**: `0xF463D107` → `0xBD70D107` (tránh assert `Engine::RawPro.c:2243` khi máy đang ở FHD/Photo/4K stock `desc[0]`/`desc[8]` có `md1 == 4`; chỉ các mode đã remap `desc[4]`/`desc[5]` kèm `[job + 0x1C0] == 1` mới cho `md1 == 3`).
- **`0xE224315C` (`0xE2240000`)**: remap **15 mode** — toàn bộ 12 mode 4K FF `desc[0]` (`0..2, 4..6, 25..30` → `desc[4], r7[1]`) + 3 mode 4K Crop (`17..19` → `desc[5], r7[1]`).
- **Sync RAM lúc boot**: sau `apply_patches()`, nếu `[0x12A68 + 0x14]` hợp lệ thì ghi ngay `row[2] + 0x6C = 1` trong RAM (tránh race timing).
- `static struct patch ps[32];` (0 B stack); mọi địa chỉ patch đều có `unpatch_memory()` tương ứng; `crm_rawpro_note[128]`.
- `crm_bp_*`: sửa hết `%u` → `%d`/`%X`, `dwExecuteMode` → `u32`, thêm đọc `PROP 0x0A` trực tiếp từ `[0x12A84] + 10*16`, MVR-aware REC, **Zero-FIO trong lúc REC** (`crm_bp_rbuf[4096]`), kèm hex dump `0x181550` (`0x38` B).

### 17.3 Kiểm chứng & MD5 build Test #60
- Ngân sách boot đầy đủ: **11 trang** (trần `28`), **11 bảng L2** (trần `24`), **58 patch** (trần `96`).
- `grep -n "%u" ml_build_r8_150/modules/crm_exp/crm_exp.c`: **0 match**.
- `bash -n scripts/prepare_crm_card.sh scripts/test_crm_probe.sh`: **OK**.
- `python3 scripts/lint_ml_modules.py`: **PASS** (18 module source clean).
- `./scripts/build_r8_ml.sh`: **PASS** (`lint_prop_ids.py` PASS, audit **24/24**).
- `./scripts/test_crm_probe.sh`: **PASS 5/5** (`ro`, `auto`, `init`, `hang`, `rawpro` — readback `g6c=2601D033 grd=BD70D107 m0=4/1 m25=4/1`, 0 crash/assert).
- MD5:
  - `sd_card/ML/MODULES/crm_exp.mo`: **`dcaf8f0fd76e76c749fd54148d37e707`**
  - `build_R8_150_menu/autoexec.bin`: **`3f5e623dc11d00b4cb3a742d32f8867d`**

### 17.4 Review lần 2 (Round 2) — phát hiện blocker DMA overflow `+6.36 MiB/frame` & đã sửa toàn bộ
> **Không flash bản `dcaf8f0f…` ở §17.3 lên 4K FF!** Review lần 2 đối chiếu `0xE0C1AF54` → `0xE1F88CF8[2]=2` → `0xE0C083C4` (`12-bit packed`) → `Engine::RshDegen` (`0xE0C5DDC6`) và literal kích thước slot Bayer `0xE05B0C38` (`0xE05B0876`):
- **BLOCKER (đã sửa):**
  - `desc[4]` (6K FF `6024×3388 @ 12-bit`): **`30,613,968 B` (`29.20 MiB`)/frame**, trong khi slot Bayer hardcode tại `0xE05B0C38` chỉ **`0x016D4DE0 = 23,940,576 B` (`22.83 MiB`)** → tràn **`+6.36 MiB`/frame** vào slot kế tiếp và ra ngoài Pool 10!
  - `desc[5]` (4K Crop `3760×2116 @ 12-bit`): **`11,934,240 B` (`11.38 MiB`)/frame < `22.83 MiB`** → **dư `+11.45 MiB`/slot, không tràn**.
- **Đã sửa hết trong `crm_exp.c`, `prepare_crm_card.sh`, `test_crm_probe.sh`:**
  1. Tách `crm.rawpro_unlock`:
     - `0` = OFF
     - `1` = **4K Crop Safe (Pool 10)**: `G6C` + `GRD` + đủ **15 mode Crop** (`17..19, 34..39, 44..49` → `desc[5], r7[1]`); giữ nguyên FF ở `desc[0]` (`md1=4`).
     - `2` = **6K FF Safe (auto Pool 11 + 30 MiB/slot)**: `G6C` + `GRD` + `0xE05B0C38: 0x016D4DE0 → 0x01E00000` (`30.00 MiB`) + **12 mode FF** (`0..2, 4..6, 25..30` → `desc[4], r7[1]`).
     - `3` = **Crop + 6K FF (auto Pool 11 + 30 MiB/slot)**: cả 15 Crop + 12 FF + `SLOT` (57 patch).
  2. Tự động ép `crm_pool_sel = 11` trong `crm_mod_init()` khi `rawpro_unlock` là `2` hoặc `3` (vì `6 × 30 MiB = 180 MiB > 155.17 MiB` Pool 10; Pool 11 = `482.38 MiB`).
  3. Thêm **guard runtime `crm_check_rawpro_safety()`**: cảnh báo `STALE(md1!=3)` nếu chưa gạt Photo↔Movie / bật-tắt Crop, và **chặn cứng (`rc=-2`)** nếu 6K FF chạy với `slot < 30,613,968 B` hoặc `bayer_pool != 11`.
  4. Chuyển menu `crm_exp` từ `Debug` sang **`Movie → CRM RAW (Native)`**, thêm **5 preset độ phân giải (`crm.res_preset`)**, mục **`Live RawPro Status`** trực tiếp trong menu, và nhóm công cụ nâng cao vào submenu **`CRM: Advanced / Debug Tools`**.
  5. Nâng log & HUD: `crm_lcd_draw_header()` hiện cả `p10/p11/p21`; dòng `RP` hiện thêm `sl=%dM p=%d`; `crm_dump_status()`/`FULL SETUP` ghi rõ `res_preset`, `slot`, `bpool`, `m17/m34/m0/m25`, `6c`, `safety`.
- **Kiểm chứng Round-2 build (2026-12-20):**
  - `grep -n "%u" crm_exp.c`: **0 match**; `bash -n`: OK; `lint_ml_modules.py`: **PASS** (18 source clean).
  - `./scripts/build_r8_ml.sh`: **PASS** (24 module, `lint_prop_ids.py` PASS, audit **24/24**).
  - `./scripts/test_crm_probe.sh`: **PASS 6/6** (`ro`, `auto`, `init`, `hang`, `rawpro` Crop-safe 32 patch/Pool 10/22.8M slot/FF untouched `m0=0/0`, `rawpro_ff` Crop+6K FF 57 patch/auto Pool 11 `0x4E2C2C29`/30M slot `0x01E00000`/`m17=5/1 m34=5/1 m0=4/1 m25=4/1`).
  - MD5 mới:
    - `sd_card/ML/MODULES/crm_exp.mo`: **`2199e0d14b2bf7b01d17185d8566c35a`**
    - `build_R8_150_menu/autoexec.bin`: **`8761b2f47fffb0cd635f7b60b6d35bd7`**

### 17.5 Lệnh cài thẻ & tiêu chí quyết định (ưu tiên test 4K Crop Safe trước!)
Chưa tự ghi đè thẻ `/Volumes/EOS_DIGITAL`:
- **Bước 1 — 4K Crop Safe (Pool 10, không tràn DMA):**
  ```bash
  ./scripts/prepare_crm_card.sh --enable 1 --pool-target 10 --pool20 1 --small-p20 1 \
    --rawpath 1 --p0a-mask 6 --rawpro-unlock 1 --res-preset 0 --skip-algs 0 --quiet 2
  ```
- **Bước 2 — 6K FF (auto Pool 11 + 30 MiB/slot, chỉ chạy SAU KHI 4K Crop thấy `B0 != FFFFFFFF`):**
  ```bash
  ./scripts/prepare_crm_card.sh --enable 1 --pool-target 11 --pool20 1 --small-p20 1 \
    --rawpath 1 --p0a-mask 6 --rawpro-unlock 3 --res-preset 2 --skip-algs 0 --quiet 2
  ```
- **Thao tác bắt buộc:** mở máy ở **Photo** → gạt sang **Movie** (4K Crop 25p cho bước 1; 4K FF 25p cho bước 2) → vào **`Movie → CRM RAW (Native)`** kiểm `Live RawPro Status` là `md=*/3 ch=1` (không `STALE`) → chạy **`CRM: FULL SETUP (apply & arm)`** → bấm REC.
- **Sống thật (unlock native `.CRM`)**: dòng LCD **`RP m=... ch=55/3/1 md=*/3 6c=1 sl=...M p=...`** **và** **`B0=XXXXXXXX:YYYYYYYY`** khác `FFFFFFFF`.
- **Khóa cứng tầng dưới**: `RP` đã là `ch=55/3/1 md=*/3 6c=1` nhưng `B0` vẫn `FFFFFFFF` → Branch A bị chặn dưới `Engine::RawPro` (ISP/sensor microcode hoặc silicon).

### 17.6 Kết quả thực tế Run C & bản vá `0xE0CA1F1C` (`[job + 0x1C0] = 1`)
- **Log phần cứng Run C (2026-12-20)**:
  - `CRASH08.LOG`: `ASSERT: nullptr at Prima::SensorDriverState.c:2858` khi bật Movie Cropping **sau** khi đã chạy `Start CRM Setup` (`p0a_en=1`). → Bắt buộc chuyển mode **4K Crop 25p trước**, kiểm `Status`, rồi mới bấm `Start CRM Setup` ngay trước lúc bấm REC.
  - `CRM.LOG` (`m=17`, `m17=5/1`, `g6c=2601D033`): **`RP m=17/0 ch=111/1/3 md=1/4 6c=1 safety=STALE`** (`md1 = 4`, RawPro vẫn tắt!).
  - **`crm_exp.cfg`** trên thẻ đang giữ `crm.res_preset = 1` (`3840x2160`) — phải đặt `0` (`4K Crop 3728x2100`).
- **Nguyên nhân `[V]` trong ROM (`gang100.bin`)**:
  - `0xE071A76C..0xE071A776` (`str r1, [r0, #0x6C]` với `r1 = 0`) xóa `Gmt row[2] + 0x6C` về `0` khi đổi mode, trước khi `0xE079ED08` snapshot sang `ImgSche S` → `[job + 0x1C0] = 0` → `0xE0BE2ED4` ép `md1 = 4` dù `m = 17` đã remap sang `desc[5]` + `r7[1]`.
- **Bản sửa sạch hơn (1 word, tiết kiệm 1 trang MMU `0xE0710000`)**:
  - Bỏ patch `0xE071B54C` (`G6C`) và bỏ ghi RAM `Gmt row[2] + 0x6C` khi boot.
  - Thay bằng **`0xE0CA1F1C` (`0x2000D000 → 0x2001D000`, `beq.n +0; movs r0, #1`)** ngay trên trang `0xE0CA0000` đã remap sẵn: ép trực tiếp `[job + 0x1C0] = 1` cho mọi Movie job (miễn nhiễm với `0xE071A776`; Photo `[job + 0x1C8] == 3` tại `0xE0C1AF6E` ghi cứng `0`, không bị ảnh hưởng).
  - Rủi ro `[U]`: vì Run C thực chất chạy với `md1 = 4`, lần test tiếp theo là lần đầu `md1 = 3` chạy thật trên silicon R8.

### 17.7 Đọc thẻ sau màn đen (`0xE0CA1F1C`) & cô lập `md1 = 3` tại `0xE0BE2ED8`
- **Bằng chứng trên thẻ `/Volumes/EOS_DIGITAL` (2026-12-20 17:31–17:52)**:
  - **`R8DIAG.LOG` vẫn ghi được lúc `t = 9 s`**: `[LATE] r8diag: row=13 slot=6 mv=1 res=0 fps=25 crop=1 pch=58/96 sdrs=(st=0 last=1)`.
  - **`magic.cfg` được lưu & `LOADING.LCK` đã bị xóa** → máy tắt sạch bình thường, **không crash (`CRASH09.LOG`), không treo cứng CPU/MMIO**.
  - Kết luận: đen màn + đứng `t` là **soft stall ở tầng ISP/sensor (`sdrs=(st=0 last=1)`)**, không phải bus lockup. *(Chưa có `RP_HANG.LOG` vì `crm_rpmon_cbr` chưa kích hoạt trước đó.)*
- **Bản sửa cô lập (`0xE0BE2ED8`)**:
  - Bỏ patch `0xE0CA1F1C` (`[job + 0x1C0] = 1` kéo theo 6 chỗ đọc ngoài `Engine::RawPro`).
  - Thay bằng **`0xE0BE2ED8`: `0x2104D032 → 0x2104E032`** (`beq.n 0xe0be2f40 → b.n 0xe0be2f40` trong `0xE0BE2D3E`): chỉ nạp `md1 = [desc + 4]` (`3` trên `desc[5]`/`desc[4]` đã remap, `4` trên `desc[0]`/`desc[8]` stock), giữ `[job + 0x1C0] = 0`.
  - Thêm telemetry `rp_cfg:` + `r8rp:` trực tiếp vào **`r8_diag_task()`** (`ML/LOGS/R8DIAG.LOG`, chắc chắn ghi ở `t = 9 s` kể cả khi màn đen) và đổi path `RP_HANG.LOG` / `RPDM.LOG` sang `ML/LOGS/...` (hạ ngưỡng dump `t>=2, st>=2`).

### 17.8 `MMIO_CHK.LOG` (`ALL 12 OK`) & cô lập VD-kick Frame-0 (`0xE0C07E80`)
- **Kết quả phần cứng `MMIO_CHK.LOG` (2026-12-20, 4K Crop 25p `m=17/0 md=1/4 ch=111/1/3`)**:
  - **12/12 thanh ghi đọc sạch — Canon KHÔNG cắt silicon hay tắt clock cho nhánh `md1 = 3`!**
  - `RashOut0` `D2420078=1`, `RashOut1` `D2420080=0` (đang tắt vì `md1=4`), `Degeen0` `D2420204=1`, `Degeen1` `D2420294=1`, `Ygamma1` `D2420704=1`, `Ygamma0` `D2420644=1`, `Ygamma0_rst` `D242065C=0`, `Ygamma0_en` `D2420030=0`, `VdKick42` `D24322DC=1`, `VdKick43` `D24322E4=0`, `VdKick43_sel` `D24323A4=0`, `LouisClkGate` `D2420A14=1`.
- **Giả thuyết tiếp theo**: treo cứng khi bật `md1 = 3` là do **DMA `ch = 1` nhận VD-kick (`0xE0C07E86`) ở Frame-0 LiveView khi chưa có buffer Bayer (`[job + 0x168] == 0`)**, xả đè 11.38 MiB lên RAM.
- **Bản sửa kiểm chứng**: thêm 1 word tại **`0xE0C07E80`** (`0x68E0D01D → 0x68E0E01D`, `beq.n → b.n` bỏ VD-kick `ch = 1` trên cùng trang `0xE0C00000` đã remap sẵn), giữ `0xE0BE2ED8` (`md1 = 3`) để xác nhận 4K Crop lên hình với `m=17 md=1/3 ch=111/3/1`.

### 17.9 Log `18:47` (`CRASH10..12`, `RP_HANG.LOG`, `RPDM.LOG`) & **Bisect A (`crm.rawpro_bisect=1`)**
- **Bằng chứng trên thẻ `/Volumes/EOS_DIGITAL` (`18:47:04..22`)**:
  - Lần ghi log cuối là máy boot thẳng ở **Movie 4K Crop 25p** (`row=13 slot=6 mv=1 crop=1 pch=0/96`), dính **`Prima::SensorDriverState.c:2858`** tại `fc = 62` (`2081 ms`) trước khi `crm_exp.mo` kịp nạp (`MODULES.LOG`: `ok`, `pch = 59/96`).
  - Watchdog **`crm_rpmon_cbr`** hoạt động đúng, tự ghi `RP_HANG.LOG` (895 B) + `RPDM.LOG` (20,873 B) lúc `18:47:10` (`md=1/4 ch=111/1/3`).
  - Người dùng xác nhận **khi bật từ Photo rồi gạt sang Movie 4K Crop vẫn đen màn cứng** kể cả khi đã có `0xE0C07E80` (lần treo đó không kịp ghi log hoặc bị lần boot sau ở Movie ghi đè).
- **Lỗ hổng chưa tách `[V]`**: trên R8 stock, **không có mode Photo/Movie nào dùng `r7[1]` (`ch = [55, 3, 1]` — đổi kênh LV chính `DMA ch=1 → ch=3`)**; chỉ 5 mode CRM ẩn (`m = 3, 13..16`) mới dùng. Các lần test D/E/F bật đồng thời cả `desc[5]+r7[1]` lẫn `md1 = 3`.
- **Bisect A (config-only `crm.rawpro_bisect=1`, không thêm item menu)**:
  - Bỏ qua 3 code patch `0xE0BE2ED8` (`md1b`), `0xE0C09094` (`grd`), `0xE0C07E80` (`k1`) → giữ `md1 = 4`, chỉ remap bảng mode Crop `m = 17..19, 34..39, 44..49 → desc[5] + r7[1]` (`np = 30`).
  - Thêm `k1=%08X bs=%d` vào dòng `PAT` của `RP_HANG.LOG`.
  - Diễn giải: lên hình với `md=1/4 ch=111/3/1` → `DMA ch=3` + `desc[5]` sống sạch, thủ phạm là 3 lệnh của `md1 = 3`; vẫn đen màn → thủ phạm là `r7[1]` (`ch = 3`) hoặc 3 word khác của `desc[5]`.

### 17.10 Kết quả Bisect A (`md1 = 4`, đen màn) & **Bisect B (`crm.rawpro_bisect=2`)**
- **Xác nhận phần cứng Bisect A (`2026-12-20 19:11`)**:
  - Photo lên bình thường + hiện 2 dòng vàng `RPM` → vừa gạt sang **Movie 4K Crop 25p** là **đen màn cứng trước `t = 8 s`** (trên thẻ chỉ có `LOADING.LCK`, chưa kịp ghi `MODULES.LOG` / `R8DIAG.LOG` / `RP_HANG.LOG` / `CRASH13.LOG`).
  - **Chốt 100% `[V]`**: thủ phạm ở mọi lần treo D/E/F/Bisect A **KHÔNG phải `md1 = 3`**, mà nằm trong `r7[0] → r7[1]` (`DMA ch=1 → ch=3` làm kênh LV chính) hoặc `desc[8] → desc[5]`.
- **Bisect B (config-only `crm.rawpro_bisect=2`, `np = 15`, không thêm item menu)**:
  - Chỉ remap `desc[8] → desc[5]` (`a + 0`) cho 15 mode Crop; giữ nguyên `r7[0]` (`ch = 111/1/3`, LV chính trên `DMA ch = 1`) và giữ `md1 = 4`.
  - Mở rộng `crm_probe_rawpro_mmio()` từ 12 → **22 thanh ghi** (thêm `DMA ch=1/2/3`: `0xD241C000/D000`, `0xD241C100/D040`, `0xD241C200/D080`, `sub7/sub18` `0xD241D640/D680/D510/D514`).
  - Diễn giải: lên hình → chốt thủ phạm là `r7[1]` (`DMA ch = 3` làm LV chính); vẫn đen màn → chốt thủ phạm là 2 cờ của `desc[5]` (`+0x28`/`+0x30`).

### 17.11 Kết quả Bisect B (PASS!) & mở `md1 = 3` sạch (`crm.rawpro_bisect = 3 / 4`)
- **Xác nhận phần cứng Bisect B (`2026-12-20 19:16`)**:
  - `R8DIAG.LOG`: `mv=1 res=0 fps=25 crop=1 pch=41/96 sdrs=(st=0 last=6) isp=20000001/56/56 vd=1`.
  - `RP_HANG.LOG`: **`MGR 0x297C4 + 0x54 = E22441A0`** (`desc[5]` nạp thật!), chạy êm >23 s (`CRM.LOG t=23151`), **0 crash**, tắt máy sạch (`LOADING.LCK` tự xóa).
  - **`MMIO_CHK.LOG`: `ALL 22 OK`** — cả 12 thanh ghi RawPro/VdKick/LouisClkGate lẫn 10 thanh ghi `DMA ch = 1/2/3` (`sub7/sub18`) đều đọc sạch!
  - **Chốt 100% `[V]`**: thủ phạm duy nhất gây treo đen màn ở D/E/F/Bisect A là **`r7[1]` (đổi LV chính từ `DMA ch = 1` sang `DMA ch = 3`)**, KHÔNG phải `md1 = 3` hay `desc[5]`.
- **Bản sửa sạch (giữ LV chính 100% stock trên `DMA ch = 1`, không skip `k1`)**:
  - **`crm.rawpro_bisect = 3`** (3 patch, cài test trước): `0xE0BE2ED8` (`md1b`) + `0xE0C09094` (`grd`) + **`0xE22444B0` (`desc[8]+4: 4 → 3`)** → chỉ 15 mode 4K Crop bật `md1 = 3`, `ch = 111/1/3`.
  - **`crm.rawpro_bisect = 4`** (4 patch, dự phòng): thêm **`0xE22439EC` (`r7[0][2]: 3 → 2`)** → đẩy kênh Bayer sang `DMA ch = 2` (`ch = 111/1/2`, `cap = 0x5eaf21`).

### 17.12 `bisect = 3/4` phần cứng & sửa 2 crash `Start CRM Setup` + lưu `CRM_B0.LOG`
- **Bisect 3 (`ch=111/1/3`, `md1=3`)**: treo màn đen/kẹt vì `DMA ch = 3` (`base=0xD241C200`, `cap=0x5eb621`) treo trên R8 cả ở vai trò Main LV (Bisect A) lẫn vai trò Bayer (`bisect=3`).
- **Bisect 4 (`ch=111/1/2`, `md1=3`, `desc[8]+4=3`)**: lên LiveView sạch và quay MP4 `MVI_7771.MP4` (44.8 MB) bình thường (`analysis/runs/run_bisect4/`).
- **Sửa 2 crash khi bấm `Start CRM Setup` (`SET`) sau khi đã quay MP4**:
  - `crm_sample_live_snap()`: bỏ điều kiện dính `ck0 > 0 || ck1 > 0` (trigger giả sau `MVI_7771.MP4`), đổi sang `RECORDING || edw0 != 0u || edw1 != 0u || st18 != 0u || used22 != 0u`.
  - `crm_lcd_show_final_report()`: gate nhánh đọc `sit_can` (`0xD271xxxx`/`0xD272xxxx`) bằng `crm_state_snap[5] != 0u` (`edw0 != 0`) để không bao giờ đọc MMIO CRaw khi đang tắt clock.
- **Lưu trữ Zero-FIO**: thêm `crm_b0_snap` / `crm_b0_exp` / `crm_write_b0_log()` — chỉ flush `B:/ML/LOGS/CRM_B0.LOG` và `CRMDM2.LOG` khi dừng (`END`/`DM0`/`AMSG`), giữ nguyên dòng `EXP`/`TIME` trên LCD.

### 17.13 Đột phá `MVI_7772` (`B0=FBF1C318 u=449/C939`) & `PathErrorCBR`
- **Ảnh LCD `20:22:12` (`analysis/runs/run_bisect4_bayer/`, `media_1797772165385_30f8e907.jpg`) `[V]`**:
  - `LV cur=0 prv=1 fc=809 c0C=1 exp=808 lf=809 s0=809:15013A00 s1=808:1393EC00`
  - **`BY st=211111 w=0 bs=0/0 B0=1393EC00:FBF1C318 u=449/C939`** — cùng địa chỉ `0x1393EC00` nhưng **nội dung khác hẳn `FFFFFFFF u=512/1FE00`** (63 byte `0x00`, 449 byte khác 0).
  - `B1=15013A00:FFFFFFFF u=512/1FD61`, `B2=FFFFFFFF u=512/1FAF3`, `RP m=17/0 ch=111/1/2 md=1/3 6c=0 sl=22M p=10 IH=0/0`.
  - Dừng ngay sau frame 1 (`t=122ms`, `DM0`): `I:1022 Size:%d` (`0xE0C1B614`) → `I:1023 PathErrorCBR` (`0xE0C68214`) → `ASSERT at ImgSche::ImgScheStateShootNormal.c:1350` (`0xE0CA65EA`).
- **Truy ROM `[V]`**: `0xE0BF8E3A` (`Prev-Job is Not Complete`, kiểm `NotComp & 0x02` = `RawPro`), `0xE0C07ADC` set mask hoàn thành `0x181544[slot] = 6` (`ch1` bit `2` | `ch2` bit `4`), kiểm trong callback DMA `0xE0C07494`.

### 17.14 Telemetry `D2` (`5640×2116`), bác bỏ `testLoadYuv` & phát hiện gốc DMA Bit 21
- **Lần chạy `20:50:06` (`analysis/runs/run_bisect4_d2/`) `[V]`**:
  - `CRM_B0.LOG`: `[ACT] t=98ms dm=1 edw=0CAFA000 ck=3`, `LV fc=456 exp=0 lf=456 s1=456:1393EC00`, `BY B0=1393EC00:FFFFFFFF u=512/1FE00`, **`D2 n=00000000 sz=0 5640x2116 ef=0/2 WC=56/2000005`**.
  - `CRASH14.LOG`: `AutoExposure::AEWBState.c:835` (`LensDeliverTask:e0737f01`), `isp: comp=2000005 wait=56 miss=52`, `r8rp: en=1/1` (`STATE+0x48=1`).
  - `CRMDM2.LOG`: `24195.901 mvrRecStart CRM` → `24227.685 [NotRec]GetRawMovieBuffer` → `24270.300 First StartExposure ON` → `24270.558 Prev-Job is Not Complete` (`NotComp=0x52`, bits 1/4/6) → `24270.639 PathErrorCBR`.
  - **Xác nhận kích thước DMA `[V]`**: `5640 × 2116` khớp 100% với Bayer 12-bit `3760 × 2116` (`3760 * 12 / 8 = 5640 B/line = 11,934,240 B`).
- **Bác bỏ kết luận `testLoadYuv` của Claude `[V]`**:
  - `8404: 24195.887 c=82 CC] ERROR ExtractWorkIbusAddr:34,2,0,0` xảy ra **trong `AllocRecCBR`** (`8401..8406`), KHÔNG phải `testLoadYuv` (`0xE07B9D48`, hàm này log `"testLoadYuv"` ngay đầu và không chạy).
  - Ngoài ra ở `20:50:06`, `exp=0` nên `B0` còn `FFFFFFFF`; ảnh `MVI_7772` (`20:22:12`, `exp=808`) mới là lần `B0` đổi sang `FBF1C318 u=449/C939`.
- **Phát hiện nguyên nhân gốc trong ROM — DMA Bit 21 (`0xE1C038D8`, `0xE1C04474`, `0xE1C01E78`) `[V]`**:
  - `ch=1` (`0xD241C000`): `cap = 0x7eaf21` — **kênh DUY NHẤT có bit 21 (`0x200000`)**, cần cho `0xE0847F2E(ch, 3)` (ghi `0x400` vào `[base+0xC8]`).
  - `ch=2` (`0xD241C100`): `cap = 0x5eaf21` — giống hệt `ch=1` trừ bit 21 = 0 (`cap[1]^cap[2] = 0x200000`), tên stock `TekariRaw` (không đụng `VectDetY_0=ch9`, `VectDetY_1=ch10`, `EvaRaw=ch7`).
  - `ch=3` (`0xD241C200`): `cap = 0x5eb621` — khác `0x1900` so với `ch=2`, treo cứng trên R8 ở cả hai vai trò.
  - Crossbar `0xE1C01E78` (`0xE0846AA6`): cả `port_sel=60` (Main LV) và `port_sel=27` (Bayer) đều có `mask = 0x800007` (cho phép `ch = 1, 2, 3`).
  - `desc[5]` (`0xE22441A0`: `md1=3, +0x28=1, +0x2C=2, +0x30=1, +0x100=1`) khác `desc[8]` (`0xE22444AC`: `md1=4, +0x28=0, +0x2C=2, +0x30=0, +0x100=0`): `+0x30=1` dời `0xE0847F2E(ch, 3)` sang Bayer `ch2`, buộc Bayer phải dùng **`DMA ch = 1`**.

### 17.15 Triển khai `crm.rawpro_bisect = 5` (`desc[5]` + `r7[1] = [55, 2, 1]`)
- **Cấu hình (`np = 33` cho `mode = 1`, không skip `k1`, không thêm item menu)**:
  - `0xE0BE2ED8` (`md1b`): `0x2104D032 → 0x2104E032`
  - `0xE0C09094` (`grd`): `0xF463D107 → 0xBD70D107`
  - **`0xE2243A08` (`r7[1][1]`: `3 → 2`)** → `r7[1] = [55, 2, 1, 9, 10, 7, 93, 94]` (**Main LV = `ch2`**, **Bayer = `ch1` có bit 21**, loại hoàn toàn `ch3`!)
  - Remap 15 mode 4K Crop (`m = 17..19, 34..39, 44..49`) sang `desc[5] + r7[1]`.
- **Telemetry động**: dòng vàng `D%d` trong `crm_lcd_show_final_report()` đọc động `ch2 = rd32(0x181550 + 0x0C)` và chọn base DMA tương ứng (`0xD241C000 + (ch2 - 1) * 0x100`), nên ở `bisect = 5` sẽ in **`D1 n=... sz=... 5640x2116`**.
- **Lưu ý bước kế tiếp nếu `bisect = 5` vẫn kẹt**: khi `[job+0x1C0] == 0`, `0xE0C1B256` còn bỏ qua `0xE0C09088` (`Engine::RashYgamma.c` `0xE0C612A2` → `0xD2420684/065C/0030`).

### 17.16 Kết quả `bisect = 5` (`CRASH16/17`) & thí nghiệm cuối đo sống `DMA ch = 3` (`MMIO_CHK.LOG` 41 reg)
- **Xác nhận phần cứng `bisect = 5` (`analysis/runs/run_bisect5/CRASH16.LOG`, `CRASH17.LOG`) `[V]`**:
  - Cả 2 lần boot đều assert giống hệt nhau ngay khi vào **Movie 4K Crop 25p** (`StartCapture → srdvLvStartSsg`, `pch = 59/96`):
    - `ASSERT: nullptr at Prima::SensorDriverState.c:2858, **INT-10h**:e0c68973`
    - `isp: comp=4000055 wait=56 miss=2 corr=0 vd=1 sd=0 dp=0`
    - `r8rp: rp=6/7 r1=0/2 rs=0/0 ol=0/0 en=1/1 c5=0`
  - **Chốt 100% `[V]`**: mọi khối ISP khác hoàn thành sạch, **chỉ duy nhất `r1` (`ch1 = DMA ch 2`) đứng ở `0/2`**. Kết hợp với `bisect = 4` (`D2 n=00000000 sz=0` khi `ch = 2` làm Bayer) và ROM audit (**0** chỗ gọi `ConnectMux(ch=2, ...)`), **`DMA ch = 2` (`0xD241C100`) không hoạt động trên R8 ở cả `port 27` lẫn `port 60`**.
- **Thí nghiệm đọc thuần cuối cùng (`0` ROM patch khi boot)**:
  - Mở rộng `crm_probe_rawpro_mmio()` từ 22 → **41 thanh ghi** (thêm `MUX_ch1/2/3` `0xD241E360/364/368`, `RST/VD_ch1/2/3` `0xD241E214..228`, trạng thái `ch1_ctrl/irqst/hb/vl/now` `0xD241C020..0D8` và `ch3_ctrl/irqst/hb/vl/now` `0xD241C220..2D8`), `msleep(20)` mỗi bước.
  - `Status` (`SET`) in `M=%X/%X/%X C3=%X/%X` (`MUX_ch1/2/3`, `ch3_ctrl`, `ch3_now`) để xác định dứt điểm `ch = 3` đang bị module khác chiếm (`MUX_ch3 != 0` / `ch3_ctrl != 0`) hay bị khóa/bỏ không. Nếu `ch = 3` bế tắc → chuyển trọng tâm sang review Gyroflow R8.

### 17.17 Đột phá `MMIO_CHK.LOG` (`MUX_ch3 = 0x2D`) & triển khai `bisect = 6` (`BoomerSelector:358`)
- **Kết quả phần cứng `MMIO_CHK.LOG` 41 thanh ghi (`analysis/runs/run_mmio_ch3/MMIO_CHK.LOG`, 4K Crop 25p stock) `[V]`**:
  - `MUX_ch1 (0xD241E360) = 0x30` (`port 60` Main LV đang chạy: `hb=0xEC0`, `vl=0x843`, `now=0x0C37EB00`).
  - `MUX_ch2 (0xD241E364) = 0x00` (trống, đã chốt chết ở `bisect = 4` & `5`).
  - **`MUX_ch3 (0xD241E368) = 0x2D` (`port 44`)**, trong khi `RST_ch3 = 0`, `VD_ch3 = 0`, `ch3_ctrl = 0x10`, `ch3_hb/vl/now = 0/0/0` (nằm rảnh hoàn toàn).
  - Trong ROM, `ConnectMux` (`0xE0840530`, `Engine::BoomerSelector.c:358`) assert nếu `cur != 0 && new != 0 && cur != new` → giải thích cả 2 lần treo ở Bisect A (`ch1 = 3`) lẫn `bisect = 3` (`ch2 = 3`). **`DMA ch = 3` KHÔNG bị cắt silicon.**
- **Triển khai `crm.rawpro_bisect = 6` (`np = 4`, giữ nguyên menu 4 item)**:
  - `md1b` (`0xE0BE2ED8`), `grd` (`0xE0C09094`), `desc[8]+4 = 3` (`0xE22444B0`), giữ `r7[0] = [55, 1, 3]` (Main LV stock trên `ch = 1`, Bayer trên `ch = 3`).
  - Thêm 1 patch **`0xE0840548`: `0xD00742A0 → 0xE00742A0`** (`beq.n → b.n` bỏ assert `Engine::BoomerSelector.c:358`) để cho phép `RawPro` ghi đè `0x2D` trên `MUX_ch3` bằng `0x1C` (`port 27`).
  - Dòng vàng `D%d` trên LCD bổ sung `m=%X` (`MUX_ch[ch2]`): kỳ vọng **`D3 n=... sz=... 5640x2116 ... m=1C`**.

### 17.18 Đột phá `bisect = 6` — Front-end Bayer 12-bit SỐNG 100% ở 25 fps & truy vết cổng consumer (`MVR`)
- **Archive**: `analysis/runs/run_bisect6_bayer/` (`CRM.LOG`, `R8DIAG.LOG`, `crm_exp.cfg`, `lcd_bisect6_bayer.jpg`, `CARD_INFO.txt`; `autoexec.bin` MD5 `e29e989fa59e6967ce1d98a1e82e246c`, `crm_exp.mo` MD5 `7012c9e8334acddaafea17c1408a8a38`).
- **Bằng chứng phần cứng `[V]` (`MVI_7776.DAT` `0 B`, 0 `CRASH18.LOG`)**:
  - LiveView 4K Crop 25p sạch (`R8DIAG.LOG`: `rp_cfg: m=17/0 md=1/3 ch=111/1/3 e=1/0`, `r8rp: rp=0/7 r1=0/2 rs=0/8 ol=0/3 isp=20000001/56/56 vd=1`).
  - Khi bấm REC (`CRM[EXP] t=312ms`), `RawPro` (`md1=3`) + `DMA ch=3` (với bypass `BoomerSelector:358` ở `0xE0840548`) đã ghi trọn **6 frame Bayer 12-bit `3760×2116`** (`5640×2116 = 11.93 MB/frame`, `0xB61A80`) vào cả 6 slot của Pool 10 (`0x1393EC00` .. `0x1AB67200 + 0xB61A80 = 0x1B6C8C80`, `D3 n=1B6C8C20 sz=7D8A020 5640x2116 ef=0/2 m=0 WC=56/2000005`).
  - Dữ liệu Bayer cảnh thật khác hẳn fill `0xFF` (`1FE00`):
    - `B0=1393EC00:FC81263B u=512/8AB9` (mean ~69.3)
    - `B1=15013A00:13B2241C u=512/9281` (mean ~73.2)
    - `B2=34A22417 u=512/88A6` (mean ~68.3)
  - `BY st=222222`: cả 6 slot đầy (state 2), kích `bayer full` 2 lần (`23985.541`, `24025.529`, `bf=2`), không assert / không `PathErrorCBR` / không `Prev-Job is Not Complete`.
  - **Chốt 100% `[V]`**: Front-end Bayer native trên Canon EOS R8 hoạt động thật, không bị khóa silicon.
- **Truy vết ROM cổng consumer còn lại (`ED e4=3 s128=1 f110=0 e30=0 cb28=E053B21D sm=0`, `CRW=0`, `DM ec=0 bw=0 al=0`) `[V]`**:
  - `StartRawEncode` (`0xE0A9E706`) đã chạy (`DM ce=1 we=1`; `se=0` chỉ do chuỗi `"send StartRawEncode"` log ở level 1).
  - `mvrFirstExposure` (`MSG #3`, `0xE053D595`) đã chạy — `mvrStartWriteStreamCBR` log lúc `24040.393 ms` và đã tạo file `MVI_7776.DAT`.
  - Trong bảng state MVR `0xE1383718`, `MSG #4` (`mvrSendRawEncode`, `0xE07BAF68`) map:
    - `s2->s4`, `s4->s4`, `s8->s8` → `mvrCreateCvram` (`0xE053DE9D` → `edw_fn_910` `0xE05B0950` → chuyển slot `st: 2->3`, tăng `e30 = [edw+0x2FE30]`).
    - `s1/s3/s5/s6/s7/s9` → `mvrIgnore` (`0xE053DE17` → `0xE05CFD18` giải phóng slot `st: 2->1`).
  - Thực tế không slot nào đổi từ `2` sang `1` hay `3` (`BY st=222222`, `e30=0`), và `act` vẫn giữ `1` dù `bayer full` (`0xE07BB494 → 0xE053AC5E`) đã gửi `MSG #1` dừng quay (nên `END` chưa bao giờ tự flush `CRM_B0.LOG`/`CRMDM2.LOG`).
- **2 giả thuyết cuối cùng `[I]`**:
  1. MVR task bị kẹt/đứng trước khi rút `MSG #4` và `MSG #1`.
  2. Độ trễ mở file trên thẻ SD (`>240 ms`) làm `bayer full` (`23985 ms`) xảy ra sớm hơn `mvrStartWriteStreamCBR` (`24040 ms`) đúng 55 ms; ảnh HUD hiện chỉ chụp tại `t=312ms`.
- **Bước chẩn đoán kế tiếp (giữ nguyên `bisect = 6`, menu 4 item)**:
  - Thêm 1 dòng LCD read-only `MVR st=%d c=%d fn=%d e=%d f=%d/%d/%d a8=%d mw=%d/%d` (`StateObject+0x1C`, `+0x23CC`, `+0x22A0`, `+0x2368`, `+0x2704/+0x2708/+0x2748`, `+0x26A8`, `mw` type/state).
  - Nếu tại `t >= 2000 ms` mà `e30 == 0`, tự làm mới HUD (`T2S`) và ghi `CRM_B0.LOG` + `CRMDM2.LOG` ra thẻ (vẫn giữ Zero-FIO nếu encoder chạy thật `e30 > 0`).


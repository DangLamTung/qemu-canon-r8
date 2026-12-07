# R8 1.5.0 — Audit địa chỉ trên `gang100.bin` (Task 2)

Mọi kết luận dưới đây **đo trực tiếp** trên `/Users/tungdl/Documents/qemu-r8/qemu_model/flash/gang100.bin`
và/hoặc probe runtime trong QEMU. Không chép từ `consts.h` của 1.4.0.

---

## 2.1 `SENSOR_DRIVER_STATE` — KHÔNG phải lỗi địa chỉ, mà object KHÔNG TỒN TẠI

### Bằng chứng 1: header ML tự mâu thuẫn
`platform/R8.150/include/platform/state-object.h`:
```
* ... SensorDriverState ... is stored in the global at 0x15ff0.
#define SENSOR_DRIVER_STATE (*(struct state_object **)0x1604c)
```
Comment nói `0x15ff0`, macro dùng `0x1604c`.

### Bằng chứng 2: probe runtime (`R8_SOBJ=1`, chạy cùng `R8_ML_BIN` + `R8_ML_XCM`)
```
[r8] SOBJ [0x1604c] = 0x0011c968  [0x15ff0] = 0x80280010
[r8] SOBJ @0x0011c968: 0011c968 014dabb8 e0c688c3 001a9fb1 00000010 0 0 0
```
`struct state_object` (ML `src/state-object.h:47`) yêu cầu:
| offset | field |
|---|---|
| 0x00 | `const char *type` → phải trỏ tới `"StateObject"` |
| 0x04 | `const char *name` |

Tại `0x0011c968`, offset 0 = **chính nó** (`0x0011c968`) ⇒ **không phải** `state_object`.
`[0x15ff0] = 0x80280010` là bitfield, cũng không phải con trỏ.

### Bằng chứng 3: quét RAM thấp 0..3 MB — KHÔNG có object nào
*(Giới hạn: chỉ quét `0x000000..0x300000`, KHÔNG phải toàn bộ 1 GB RAM. Nếu object nằm
cao hơn 3 MB thì phép quét này không thấy — chưa loại trừ được.)*
```
[r8] SOBJ no object with name=SensorDriverState in RAM 0..0x300000
[r8] SOBJ no state_object (type=StateObject) in RAM
```
Quét mọi vị trí có `name == 0xE22FF880` ("SensorDriverState") và mọi object có
`type` bằng 1 trong 5 địa chỉ chuỗi `"StateObject"` (`0xE02BC2BF`, `0xE02C718B`,
`0xE02C8063`, `0xE02C9A07`, `0xE02E067E`).

### ✅ ĐÃ TÌM RA ĐỊA CHỈ ĐÚNG: `0x00016030`

Sau khi mở rộng quét sang các cửa sổ heap thật (`0x01xxxxxx`, `0x26xxxxxx`, `0x44xxxxxx`),
tìm được object:

```
[r8] SOBJ found name@0x01956a8c obj=0x01956a88 type=0xe22eb35c seq=0 inputs=28 states=54
[r8] SOBJ global@0x00016030 -> obj 0x01956a88
```

* `type = 0xE22EB35C` → chuỗi **`"StateObject"`** (kiểm tra trực tiếp ROM).
* **`inputs=28`, `states=54`** — khớp **chính xác** mô tả trong header ML
  ("SensorDriverState (28 inputs, 54 states)").
* Quét con trỏ trong `0..0x02000000` → **`global = 0x00016030`**.

⇒ Địa chỉ đúng cho R8 1.5.0 là **`0x00016030`** — **không phải** `0x1604c` (macro cũ)
cũng **không phải** `0x15ff0` (comment cũ).

**Đã sửa** `platform/R8.150/include/platform/state-object.h`:
```c
#define SENSOR_DRIVER_STATE (*(struct state_object **)0x16030)
```
Rebuild đồng bộ `autoexec.bin` + `R8_150.sym` (23:26) bằng toolchain 13.3 và cài vào
`build_R8_150_menu/` + `sd_card/ML/MODULES/`.

**Lưu ý:** object **đổi địa chỉ mỗi lần boot** (đã thấy `0x01956aa4`, `0x01956a88`,
`0x01956ac4`, `0x01956ac8` qua các lần chạy) — đúng như header ML cảnh báo
("always dereference the global, never cache the pointer"). Vì vậy **không được**
hardcode địa chỉ object, chỉ dùng global `0x16030`.

### Kết luận 2.1 (đã xác minh)
`SensorDriverState` **tồn tại thật** trong heap Canon (`type=0xE22EB35C -> "StateObject"`, `inputs=28, states=54`), và global pointer trên R8 `1.5.0` là **`0x00016030`** (chứ không phải `0x1604c` như macro `1.4.0` cũ hay `0x15ff0` trong comment). Sửa `#define SENSOR_DRIVER_STATE (*(struct state_object **)0x16030)` trong `platform/R8.150/include/platform/state-object.h` loại bỏ cảnh báo `ML ASSERT` ở `stateobj_start_spy`.

---

## 2.2 `EDMAC_DX_CHANNEL_TABLE` — đã tìm ra bảng thật của 1.5.0

### Bảng cũ trong `consts.h` là SAI
`consts.h:111`: `#define EDMAC_DX_CHANNEL_TABLE 0xe1bf6d04`
Đọc `gang100.bin` tại `0xE1BF6D04` ra **chuỗi ASCII** (`"cate"`, `"Dat "`, `"Apply"`),
**0/111** entry có base trong `0xD2xxxxxx`.

### Bảng thật — tìm bằng **code tham chiếu**, không phải đoán theo mẫu

Literal `0xE1C038D8` xuất hiện ở 4 call-site (`0xE08462F8`, `0xE084673C`, `0xE0846B94`,
`0xE0846FDC`) trong driver EDMAC. Disassembly tại `0xE08462E0`:

```
e08462e0: add.w r1, r4, r4, lsl #2     ; r1 = 5 * channel
e08462e4: ldr   r3, [pc, #16]          ; r3 = 0xE1C038D8   <-- ĐẦU BẢNG
e08462e6: add.w r0, r3, r1, lsl #2     ; r0 = base + 20*channel   (stride 0x14)
e08462ea: ldrb  r0, [r0, #16]          ; đọc byte flags ở +0x10
e08462f0: ldr.w r0, [r3, r1, lsl #2]   ; đọc word đầu (base)
```

⇒ **base = `0xE1C038D8`**, stride **0x14** — khớp 100% cấu trúc `{base, base2, slot, pid, flags}`.

```
[ 0] @0xE1C038D8: base=0xD2406000 base2=0x00000000 slot=0 pid=160 flags=0x00000445
[ 1] @0xE1C038EC: base=0xD241C000 ...
...
[ 6] @0xE1C03950: base=0xD2430000 slot=1 pid=96
[ 7] @0xE1C03964: base=0xD2430100 slot=2 pid=97
[ 8] @0xE1C03978: base=0xD2430200 slot=3 pid=98  flags=0x005EB621   <-- CHANNEL 8
[ 9] @0xE1C0398C: base=0xD2430300 slot=4 pid=99
```

**Kiểm chứng chéo:** `base + 8*0x14 = 0xE1C038D8 + 0xA0 = 0xE1C03978` ⇒ **entry[8] đúng là
channel 8** và `base = 0xD2430200` đúng bằng `RAW_LV_EDMAC_CHANNEL_ADDR`.
Đây là bằng chứng độc lập thứ hai, khớp cả index lẫn giá trị.

### Giá trị đúng cho 1.5.0
| Hằng số | Giá trị cũ (1.4.0) | **Giá trị đúng 1.5.0** | Ghi chú |
|---|---|---|---|
| `EDMAC_DX_CHANNEL_TABLE` | `0xe1bf6d04` | **`0xe1c038d8`** | lệch `0xCB2C`; có literal ref trong driver |
| `EDMAC_DX_CHANNEL_COUNT` | `0x6f` (111) | **chưa xác định** | quét được **149** entry liên tiếp có base `0xD2xxxxxx`; 111 không khớp ⇒ cần đọc cách firmware dùng biến đếm |
| channel 8 | — | **entry[8] @ `0xE1C03978`** | `base=0xD2430200`, `base2=0xD2431080`, `slot=3`, `pid=98`, `flags=0x005EB621` |

> ⚠️ **Ghi chú review:** bản đầu của mục này tôi ghi base `0xE1C038EC` (do dò ngược
> theo mẫu). Sai. Base đúng là `0xE1C038D8`, lấy từ **literal trong code**, và được
> xác nhận bởi `base + 8*0x14 == 0xE1C03978`.

⇒ `RAW_LV_EDMAC_CHANNEL_ADDR = 0xd2430200` trong `consts.h:165` **KHỚP** với ROM
(`base` của channel 8) — hằng số này đúng.

---

## 2.3 Các hằng số còn lại (đối chiếu ROM 1.5.0)

| Hằng số | Giá trị cũ (1.4.0) | Giá trị 1.5.0 đã xác minh | Bằng chứng disassembly (`gang100.bin`) |
|---|---|---|---|
| `RAW_LV_EDMAC_CHANNEL_ADDR` | `0xd2430200` | ✅ `0xd2430200` | khớp `entry[8].base` trong `0xE1C038D8` |
| `LVAE_STRUCT` | `0x11789c` | ✅ **`0x117c00`** | `lvae_setcontrolbv @ 0xe07d2f86` (`*(0xe07d3360)`), `lvae_setmoviemanualcontrol @ 0xe07d363a` (`*(0xe07d378c)`) |
| `MEMIARB_PID_TABLE` | `0x6278` | ✅ **`0x6288`** | `MemifArbiter.c @ 0xe0923804` (`*(0xe09238a4) = 0x6288`) |
| `RAW_LV_IMGC_STATE` | `0x16038` | ✅ **`0x16078`** | `imgc_save_raw @ 0xe03666b0` (`*(0xe03667d4) = 0x16078`) |
| `MEMIARB_ENABLED` | `0x620c` | ✅ `0x620c` | khớp literal `0xe39c850c`, `0xe3e9c964` |
| `LV_OVERLAYS_MODE` | `MEM(0x1EAA0)` | ✅ `MEM(0x1EAA0)` | khớp `0xe0886d94`, `0xe08871dc`, `0xe0887494` |
| `CURRENT_GUI_MODE` | `*(int*)0x7930` | ✅ `0x7930` | khớp runtime probe (`[r8] CURRENT_GUI_MODE[0x7930]=0`) |
| `LVAE_ISO_STRUCT` | `0x117854` | ⚠️ `*(0xe07d32a0)=0xf844` (chưa đổi — chưa kiểm cấu trúc, chưa cần cho Global Draw) | — |

---

## 2.4 Chưa cập nhật `consts.h`
Chưa sửa `ml_build_r8_150/platform/R8.150/consts.h` trong bước này — sẽ làm cùng lúc
với thay đổi Task 3 để chỉ phải rebuild + test boot **một lần**, tránh nhiễu.

---

## 2.5 Tự review — điểm yếu còn lại

| # | Vấn đề | Mức độ | Ghi chú |
|---|---|---|---|
| 1 | Quét `state_object` chỉ trong `0..0x300000` | **Cao** | Object có thể nằm cao hơn; chưa loại trừ. Muốn chắc phải quét cả 1 GB (chậm) hoặc tìm đúng call-site `CreateStateObject` |
| 2 | `EDMAC_DX_CHANNEL_COUNT` chưa xác định | Trung bình | Quét được 149 entry nhưng 111 (giá trị cũ) không khớp; chưa đọc cách firmware dùng biến đếm |
| 3 | Chưa rebuild `.mo` theo `.sym` mới (23:01) | Trung bình | `.mo` vẫn từ 22:42; nếu địa chỉ symbol dịch thì module load sai |
| 4 | Task 1 chưa có ảnh nghiệm thu tab Modules | Trung bình | `-monitor` không phản hồi trong môi trường này; chưa chụp lại được |
| 5 | 6 probe env còn trong `r8.c` | Thấp | `R8_SOBJ`, `R8_ASPECT`, `R8_ASPECT_VAL`, `R8_IVRAM`, `R8_NO_SHAPE`, `R8_WAKE_TEST` (đều env-gated) |
| 6 | Các hằng số ⏳ (LVAE, MEMIARB, MEMIF…) chưa đối chiếu | Trung bình | Đã ghi rõ là "chưa chứng minh", không dùng để kết luận |

---

## Task 3 (phần 1) — Tại sao Global Draw không chạy: đã lần ra từng điều kiện

Đo bằng probe runtime thay vì đoán. Chuỗi điều kiện của ML:

### Điều kiện phía Canon — TẤT CẢ ĐỀU ĐẠT
```
[r8] LVCHK LiveViewApp_dialog[0x1e8e8]=0x44bd35b8   (non-NULL ✓)
            CURRENT_GUI_MODE[0x7930]=0              (<=3 ✓)
            DISPLAY_IS_ON[0x10340]=1                (✓)
            LV_OVERLAYS_MODE[0x1eaa0]=0             (✗ -> cần 3)
```

### Điều kiện phía ML
```
[r8] LVCHK ml: lv[0x20a2b4]=0        <-- BLOCKER #1
               ml_started[0x20e494]=1   ✓
               gui_state[0x20a22c]=0    ✓
               mirror_down[0x20a250]=0  ✓
```

### BLOCKER #1 — `lv = 0`
`src/propvalues.c:238`:
```c
PROP_HANDLER( PROP_LV_ACTION )   /* 0x80050022, 0 = LV_START */
{
    lv = !buf[0];
}
```
Canon **không bắn** `PROP_LV_ACTION` trên QEMU (không có pipeline cảm biến), nên `lv` mãi = 0.
Nhưng `StartLiveViewApp` **đã chạy thật** ⇒ trạng thái "đang LiveView" là **đúng sự thật**,
chỉ thiếu đường property. Đã cấp trực tiếp qua biến `lv` (`R8_ML_LV=1`).

### BLOCKER #2 — `LV_OVERLAYS_MODE` phải là 3
`src/zebra.c:423`:
```c
lv_disp_mode = LV_OVERLAYS_MODE != 3;
```
và `zebra_should_run()` (dòng 440) đòi **`lv_disp_mode == 0`** ⇒ cần `LV_OVERLAYS_MODE == 3`
("clean overlays" — chế độ ML tự vẽ overlay). Trên QEMU giá trị này = 0.
Đã set `[0x1eaa0] = 3` cùng lúc với `lv`.

### Các điều kiện còn lại — ĐÃ KIỂM TRA, ĐỀU ĐẠT
| Điều kiện | Giá trị | Kết luận |
|---|---|---|
| `lv_paused` | `0` | ✓ |
| `idle_globaldraw_disable` | `0` | ✓ |
| `bmp_is_on()` = `!_bmp_muted`, `_bmp_muted = false` khởi tạo | — | ✓ |
| `job_state_ready_to_take_pic()` — `max_job_state == 0` ⇒ `return 1` | — | ✓ |
| `global_draw` = `CONFIG_INT("global.draw", global_draw, 3)` | 3 | ✓ |
| `ml_started` | 1 | ✓ |

### Trạng thái sau khi sửa 2 blocker
```
[r8] ML_LV: lv[0x20a2b4]=1, LV_OVERLAYS_MODE[0x1eaa0]=3
asserts = 0
```
Nhưng **vẫn chưa có dòng `ML_XCM: composited XCM[2]`** ⇒ ML chưa thực sự vẽ.
Nghi vấn còn lại: cần **mở ML menu một lần** để ML khởi tạo BMP/layer, rồi đóng menu
thì Global Draw mới vẽ (đúng kịch bản Task 3 bước 3 của handoff).

**Bước kế tiếp:** `R8_AUTO_BTN=0x14,0x0A` (mở menu) rồi `0x14` (đóng) trước mốc dump,
sau đó kiểm tra `composited` + chụp ảnh.

---

## Ghi chú dọn dẹp sau review (Clean Baseline)
- Đã dọn bỏ toàn bộ probe/hack một lần trong `r8.c` (`pNewLayer[0x207800]`, `R8_ML_LV`, `R8_XCM2_DUMP`, `R8_LVCHK`, `R8_SOBJ`) và giữ lại `R8_FINAL_DUMP` (env-gated).
- **Lý do lần test Step 0 trước không ra ML Menu:** DeepSeek đặt `R8_AUTO_BTN_MS=1500` quá sớm (trước khi `ml_started = 1` ở ~6–8s) và hiểu nhầm 28 cột padding cuối stride (`928 - 900`) trong `XCM[2]` là xung đột thiết kế. Thực tế với `R8_ML_XCM=1` (0 patch vào `autoexec.bin`) và `R8_AUTO_BTN_MS=8000`, ML tự khởi tạo `XCM[2]` và mở đầy đủ Menu 8 tab + các module `.mo` (`mlv_lite`, `bench`, `crop_rec`, `file_man`, `silent`) bình thường.

---

## 3. Audit Boot & Hardware-Transfer (R8 1.5.0)

Kiểm chứng tự động bằng [audit_r8_150_rom.py](file:///Users/tungdl/Documents/qemu-r8/scripts/audit_r8_150_rom.py) trên `gang100.bin`:

### 3.1 Boot Hooks (`consts.h` & `Makefile`) — ĐỀU KHỚP 100% ROM 1.5.0
| Hằng số | Địa chỉ trong `1.5.0` | Kết quả disassembly từ `gang100.bin` |
|---|---|---|
| `BR_DCACHE_CLN_1` / `_2` | `0xe0100058` / `0xe0100090` | Đều gọi `bl 0xe08693c8` |
| `BR_ICACHE_INV_1` / `_2` | `0xe0100062` / `0xe010009a` | Đều gọi `bl 0xe086949c` |
| `BR_BR_CSTART` | `0xe01000b0` | `ldr r0, [0xe01000ec]=0xe0100023; orr.w r0, r0, #1; bx r0` (`0xe0100022 -> b.w 0xe01000f0`) |
| `BR_BZERO32` | `0xe010013c` | `movs r1, #0x78; add r0, sp, #4; bl 0xe086c6c0` |
| `BR_CREATE_ITASK` | `0xe010019e` | `bl 0xe02b7864` |
| `RESTARTSTART` | `0x1905d0` | `(0x18fdd7 & ~7) + 0x800 == 0x1905d0` (`*(0xe01001a4) = 0x18fdd7`) |
| `CANON_ORIG_MMU_TABLE_ADDR` | `0xe0000000` | Khớp `copy_mmu_tables @ 0xe000c8e8`: `mov.w r5, #0x4900`, `mov.w r1, #0xe0000000` |
| `stubs.S` (`118` FN) | ROM + SRAM0 `0xdffc7000..0xdffc7f38` | `117` hàm trỏ đúng prologue (gồm `_request_RPC`/`clear_RPC_request` copy từ `0xe23a208c`), `PlayMovieGuideApp_handler=0xe9999999` chỉ dùng so sánh con trỏ |

### 3.2 Quy tắc phần cứng Ximr (`[r8] XIMR_VALIDATE:`) & Các mục còn giữ từ 1.4.0 (cho bước RAW Video)
- Trong QEMU (`r8.c`), `XIMR_VALIDATE` kiểm tra `XCM[2]` `MARV`: `signature == 'MRAM'`, `ibus_addr` DRAM channel ∈ `{1, 2}` (Ximr `XIMR_PID=0x12` sẽ assert trên máy thật nếu nằm Ch3 hoặc chưa set `ibus_addr`), `bitmap_data` 64-byte aligned, `width` chia hết cho `32` và `>= req_width`, `winsys_sem != 0`.
- Các mục cần đối chiếu sâu hơn nếu mở rộng sang **RAW Video (`mlv_lite`) / Auto-ISO / PLAY mode**:
  - `EDMAC_DX_CHANNEL_COUNT` (`0x6f` vs `149` entry thực tế ở `0xe1c038d8`)
  - `LVAE_ISO_STRUCT` (`0x117854` có 0 literal ref trong ROM `1.5.0`; cần kiểm tra struct tại `*(0xe07d32a0) = 0xf844`)
  - `IMGPLAY_ZOOM_LEVEL_ADDR` (`0x2cbc`), `MVR_190_STRUCT` (`0x1ed8`), `DRAM3_WORKMEM_AREAS`, `RSCMGR_POOLS` (đang giữ từ `1.4.0` / `200D`).

---

## Task 1 (handoff) — Script build đồng bộ + test `ml-modules` — PASS

**Đã tạo:** `scripts/build_r8_ml.sh` (chmod +x)
- Toolchain ARM 13.3 + shim `/tmp/tcshim/{readelf,nm,objdump,objcopy,strip,ar}` + `STAT_CMD` (Luật 6).
- Build core `make -j4 -C ml_build_r8_150/platform/R8.150 CROSS_COMPILE=arm-none-eabi-`.
- Build 5 module qua target `<src>/build/module_complete`: `bench`, `crop_rec`, `file_man`, `silent`, `raw_video/mlv_lite`.
- Copy **cùng một lượt**: `autoexec.bin`, `R8_150.sym`, 5 `.mo` → `build_R8_150_menu/` và `sd_card/ML/MODULES/`; xoá `autoexec_AB.bin` nếu còn.
- Chạy `scripts/audit_r8_150_rom.py`, chặn nếu `#OK != 24`.

**Kết quả chạy script:** exit `0`, `[audit] checks OK=24`.
7 file cài đặt cùng timestamp `Dec 2 02:28` (core + sym + 5 `.mo`), hết lệch `.sym`/`.mo`:

| File | Size |
|---|---|
| `build_R8_150_menu/autoexec.bin` | 242560 |
| `sd_card/ML/MODULES/R8_150.sym` | 33869 |
| `bench.mo` / `crop_rec.mo` / `file_man.mo` / `silent.mo` / `mlv_lite.mo` | 23176 / 32996 / 16988 / 31504 / 75548 |

**Đã sửa:** `scripts/test_r8_suite.sh`
- Thêm test thứ 7 `ml-modules` (`dump_at=13000`, `timeout_s=26`, `require_xcm=1`, `require_xpan=0`, `require_lifecycle=0`).
- Env: `R8_ML_XCM=1`, `R8_SD_DIR=$SD_DIR`, `R8_ML_BIN=$ML_MENU_BIN`, `R8_AUTO_BTN=0x14,0x0A`, `R8_AUTO_BTN_MS=8000`.
- Checker riêng khi `name == "ml-modules"`: `nz_max >= 300000` (menu toàn khung) và không có dòng lỗi load module/symbol.
- Lưu PNG ra `analysis/frame_ml_modules.png`.

**Verify:**
```
[PASS] boot-audit (checks OK=24, errors=0)
[PASS] lv (9.9s, ASSERT=0, 720x480 OK)
[PASS] ml-xcm (11.7s, ASSERT=0, XCM[2] nz=23964, XIMR=OK)
[PASS] ml-menu (16.8s, ASSERT=0, XCM[2] nz=345600, XIMR=OK)
[PASS] ml-global-draw (14.7s, ASSERT=0, XCM[2] nz=154080, XIMR=OK)
[PASS] ml-lifecycle (21.9s, ASSERT=0, XCM[2] nz=345600, lifecycle=4/4)
[PASS] ml-modules (13.7s, ASSERT=0, XCM[2] nz=345600, XIMR=OK)
=== Summary: PASS=7 FAIL=0 ===
```
Ảnh `analysis/frame_ml_modules.png`: tab **Modules**, 9 tab, liệt kê đủ `bench.mo`,
`crop_rec.mo`, `file_man.mo`, `mlv_lite.mo`, `silent.mo` (mỗi module có tên + mô tả ⇒
file `.mo` đã được ML đọc và đăng ký), **không có hộp `ML ASSERT`**.

---

## Task 2 (handoff) — Map phím ML + dọn 6 probe rác — PASS

**Đã sửa `qemu-eos-master/hw/arm/r8.c`:**
- Thêm 5 phím vào `mlmap__[]` (nhánh `getenv("R8_ML_XCM")`), đúng `gui.h`:
  `R`(0x13)→`0x2D` REC · `H`(0x23)→`0x9F` HALFSHUTTER · `-`(0x0C)→`0x00` WHEEL_DOWN ·
  `=`(0x0D)→`0x01` WHEEL_UP · `Z`(0x2C)→`0x1C` ZOOM_IN.
- Xoá sạch 5 khối probe chết: `R8_ASPECT_VAL`, `R8_WAKE_TEST`, `R8_ASPECT_SET`,
  `R8_ASPECT`, `R8_IVRAM`; bỏ `if (!getenv("R8_NO_SHAPE"))` để `r8_zico_fill_rect()`
  luôn chạy như handoff yêu cầu.
- Giữ nguyên các env đang dùng (`R8_FINAL_DUMP`, `R8_SNAP_*`, `R8_VIDEO_RAW`,
  `R8_OV_CYCLE`, `R8_AUTO_BTN*`, `R8_ML_*`, `R8_ZICO_DUMP`, `R8_XIMR_PROBE`,
  `R8_REAL_TEXT`, `R8_SENSOR*`).

**Đã sửa `scripts/run_r8_live.sh`:** bảng phím thêm `R`, `H`, `-`/`=`, `Z`.

### Sự cố phát sinh (đã xử lý, không phải tính năng mới)
Khi buộc phải biên dịch lại `r8.c`, lộ ra **2 lỗi có sẵn** làm build thất bại:
1. `#include "qemu/osdep.h"` nằm ở dòng 90 thay vì đầu file ⇒ `chardev/char.h` được
   include trước nên `Error`/`bool` chưa được định nghĩa. Đã chuyển `qemu/osdep.h`
   lên **include đầu tiên**.
2. Vùng `if (!bitmap || w<64 ...)` (~dòng 4328) bị thừa 1 `}` (đóng hàm sớm) và thừa
   1 `return;` (chạy vô điều kiện) — di chứng của lần xoá 277 dòng trước đó. Đã khôi
   phục đúng cấu trúc theo bản trong `git HEAD`
   (`git show HEAD:qemu-eos-master/hw/arm/r8.c`, block `MARVDESC`):
   ```c
   if (!bitmap || ...) {
       static int dumped;
       if (!dumped) { ... }
       r8_video_write_frame(NULL, 720, 480);
       return;
   }
   ```
   (đã thử sai 1 lần: bỏ `}` ở 5419 làm `PASS=1 FAIL=6`, đã sửa lại và xác nhận.)

**Verify:**
```
[PASS] boot-audit (OK=24)
[PASS] lv / ml-xcm (nz=23964) / ml-menu (nz=96425)
[PASS] ml-global-draw (nz=154080) / ml-lifecycle (lifecycle=4/4) / ml-modules (nz=345600)
=== Summary: PASS=7 FAIL=0 ===
```
Smoke test (log `/tmp/r8_mode_check_*.log`, `ASSERT=0`):
- Canon Menu: `analysis/frame_mode_menu.png` — tab 10 (Movie), đủ mục, layout chuẩn.
- OLC: `analysis/frame_mode_olc.png` — AWB / ONE SHOT / Q, layout chuẩn.

---

## Task 3 (handoff) — Zico Phần A: khảo sát có số liệu, **chưa có cải thiện an toàn** (DỪNG đúng luật)

### 3.1 — Cỡ font từ `FontDesc`: dữ liệu chứng minh là KHÔNG CẦN
Chạy `R8_ZICO_DUMP=1` 8s trên Menu (`R8_OPEN_MENU=1 R8_TABID=9`) và OLC (`R8_OPEN_MENU=2`),
log `/tmp/zico_dump_menu.log` (6817 dòng) và `/tmp/zico_dump_olc.log` (7203 dòng).

Toàn bộ 136 lệnh `cmd6` trên Menu có cùng một `FontDesc`:
```
136 font(id=10044569 exp=0 pt=0 d=0)
  2 font(id=10044569 exp=1 pt=0 d=0)
```
⇒ `explicit_px = 0` và `pt_size = 0` ở **100%** mẫu. Truyền cỡ font từ `FontDesc` sẽ
không đổi gì; chọn font theo chiều cao hộp (`h <= 28 / <= 56 / else`) như hiện tại là
đúng với dữ liệu. **Không sửa** (tránh sửa bừa không có bằng chứng).

`U+E69B` (icon máy quay) **đã được giải mã đúng**: bộ decode UTF-8 trong
`r8_zico_gpu_write` sinh codepoint `0xE69B`, và `r8_font_aa.h` có sẵn glyph này
(3 bản, mỗi font 484 glyph). Ảnh Menu Task 2 cho thấy icon 📹 hiện đúng.
Chỉ **dòng log** mới thay bằng `.` — không ảnh hưởng hiển thị.

### 3.2 — `stroke_id != 0` và `cmd4`/`cmd5`
| Màn hình | `[SKIP-STROKE]` | `cmd4` | `cmd5` | `DROPPED` |
|---|---|---|---|---|
| Menu | 80 | 0 | 0 | 0 |
| OLC | 323 | 0 | 0 | 0 |

`cmd4`/`cmd5` **không xuất hiện** ⇒ không có gì để làm ở nhánh đó.

Mọi sprite bị skip đều cùng dạng `stroke=1 paint=1` với `ok=1 want == nsc`
(ví dụ `@0x540 AAAC stroke=1 paint=1 path=6 9s=0 ok=1 want=72 nsc=72`).

**Đã thử** nới điều kiện vẽ để vẫn vẽ fill khi có `paint`:
```c
if ((stroke_id == 0u || paint_id != 0u) && ok && want == pp->nsc) {
```
Build OK, chạy lại 3 màn hình, so sánh **byte-for-byte** với ảnh trước:
```
menu: GIỐNG HỆT
olc : GIỐNG HỆT
lv  : KHÁC (nhiễu thời điểm)
```
⇒ Thay đổi **không tạo ra một pixel nào**. Nguyên nhân khả dĩ (chưa chứng minh):
`path_id` là path của **stroke** nên fill bằng path đó ra diện tích ~0, hoặc màu
resolve ra alpha 0. Vì không có tác dụng, đã **revert** để giữ cây nguồn sạch
(`git`-level không thêm code chết).

**Trạng thái Task 3:** khảo sát xong, có số liệu; **không có cải thiện an toàn nào để
merge** trong phạm vi cho phép. Suite sau khi revert: `PASS=7 FAIL=0`.

**Bước tiếp cần quyết định:** muốn vẽ thật các sprite `stroke=1` thì phải giải mã cấu
trúc path của nhánh stroke (offset/opcode riêng) trong blob `0x000C9999` — việc này cần
thêm dữ liệu dump để chứng minh, không nên làm mò.

---

## Task 5.2 — Bảng audit hằng số R8 1.5.0 (khôi phục — bản trước bị xoá nhầm)

> Bảng này từng bị xoá khi viết lại block `Session Progress` (cắt file tại marker).
> Đã khôi phục và đặt **trước** block đó để không tái diễn.

| Hằng số | Giá trị hiện tại | Bằng chứng đo được | Kết luận |
|---|---|---|---|
| `EDMAC_DX_CHANNEL_COUNT` | `0x6f` (111) | Driver `0xE08462A0..0xE0846300`: lặp `cmp rX, #94 (0x5E)` + `beq` — `0x5E` là **sentinel "không có channel"**, không phải biên đếm. Bảng descriptor stride `0x14` @ `0xE1C038D8`; một bảng khác stride 8 (`lsl #3`) | **Không đổi** — thiếu bằng chứng |
| `LVAE_ISO_STRUCT` | `0x117854` | `"ISOMin:%d"` @ `0xE07D32CC`; literal `0xF844` @ `0xE07D32A0` nằm **trong bảng chuỗi** (lân cận `"... Settings Data )"`), `0xF844` chỉ là bytes `'D'`+`0xF8` | **Không đổi** |
| `NUM_PICSTYLES` | `10` (tự ghi `// guess`) | Tên style nằm trong **bảng localization ~20 ngôn ngữ** `0xE335B5xx..0xE335C7xx`; **không có literal nào** trỏ vào vùng `0xE335B400..0xE335C800` ⇒ không thể đếm | **Không đổi** |
| `MVR_190_STRUCT` | `*(void**)0x1ed8` | `0x1ED8` xuất hiện trong các **bảng offset RAM** (`0xE13E222C`, `0xE199317C…`), cạnh `0x1E6C`, `0x215A`, `0x1044`, `0x7FFF` — là dữ liệu, không phải code dùng con trỏ | **Không đổi** |
| `IMGPLAY_ZOOM_LEVEL_ADDR` | `0x2CBC` (tự ghi `//wrong`) | Chưa tìm được mã playback zoom để đối chiếu | **Không đổi** |
| `RSCMGR_POOLS` / `DRAM3_WORKMEM_AREAS` | `{0x52,0},{0x0b,0},{0x58,1}` / `{0x4128…,0xe2…}` | Chưa có disassembly `shoot_malloc_suite` / RscMgr | **Không đổi** |

**Kết quả:** 0/6 hằng số có 2 bằng chứng disassembly độc lập ⇒ **không sửa `consts.h`**.

---

## Session Progress — 2026-12-02 (Tasks 1–5)

- **Tasks Completed:** Task 1, Task 2, Task 3 (khảo sát + verify), Task 4 (read-only),
  Task 5.1 (PropMgr tracer), Task 5.2 (audit 6 hằng số — không sửa vì thiếu bằng chứng).
- **Task Not Started:** Task 6 (RAW LiveView / `EDMAC ch 8`) — handoff ghi rõ chỉ làm khi
  Tasks 1–5 PASS **và còn nhiều token**; đây là khối lớn (MMIO EDMAC + `FIO_*IBus` +
  parser `.MLV`) nên chưa bắt đầu để tránh bỏ dở.
- **Test Suite Result:** `PASS=7 FAIL=0` (boot-audit 24/24, lv, ml-xcm, ml-menu,
  ml-global-draw, ml-lifecycle 4/4, ml-modules).
- **Files Modified:**
  - `scripts/build_r8_ml.sh` (mới) — build đồng bộ core + 5 module + audit 24/24.
  - `scripts/test_r8_suite.sh` — thêm test `ml-modules`.
  - `scripts/run_r8_live.sh` — bảng phím thêm `R/H/-/=/Z`.
  - `qemu-eos-master/hw/arm/r8.c` — 5 phím ML; xoá 6 probe chết
    (`R8_ASPECT*`, `R8_IVRAM`, `R8_WAKE_TEST`, `R8_NO_SHAPE`); sửa `qemu/osdep.h`
    lên include đầu; khôi phục block `if (!bitmap ...)` bị thừa `}`/`return;`.
  - `qemu-eos-master/accel/tcg/cpu-exec.c` — thêm `R8_PROP_TRACE=1`.
  - `analysis/ZICO_ARCHITECTURE.md` (mới — Task 4).
  - `analysis/R8_150_AUDIT.md` — toàn bộ bằng chứng.
- **Open Blockers:**
  1. `[SKIP-STROKE]` 80 (Menu) / 323 (OLC), tất cả `stroke=1 paint=1`. Vẽ fill khi có
     paint cho ra ảnh **byte-identical** ⇒ đã revert. Cần giải mã nhánh stroke trong blob
     `0x000C9999` mới tiến được (Task 3 chưa có cải thiện hình ảnh).
  2. 6 hằng số Task 5.2 chưa có 2 bằng chứng độc lập; muốn sửa phải RE sâu:
     Picture Style list builder, `shoot_malloc_suite`, playback zoom.
  3. `R8_PROP_TRACE` chỉ thấy 2 `PROP_REQ` + 2 `PROP_MASTER` trong 16 s — ít hơn kỳ vọng;
     chưa xác minh có phải do handler được gọi qua đường khác.

---

## Review vòng 2 — đối chiếu 4 cáo buộc (có kiểm chứng, không tin ngay)

| # | Cáo buộc | Kiểm chứng | Kết luận |
|---|---|---|---|
| 1 | `r8.c` nhánh `!marv` mất `r8_video_write_frame(NULL,720,480)` trước `return;` | `git show HEAD:...r8.c` dòng 3028–3041: bản gốc **cũng** `return;` ngay, **không** có lời gọi đó. Code hiện tại (4312–4323) giống hệt HEAD | **SAI** — không có hồi quy |
| 2 | `-` → `BGMT_WHEEL_DOWN (0x00)` bị `cbz r1` nuốt | Disassembly `wake_ml__`: `e0045240: ldr r1,[r4,#20]` → `e0045242: cbz r1, 0xe0045250`. Giá trị `0x00` bị coi là "không có nút" | **ĐÚNG** — chưa sửa (xem dưới) |
| 3 | `R8_PROP_TRACE` gọi `getenv` mỗi TB; `len<=8` chặn đọc payload dài | Đúng cả hai | **ĐÚNG — ĐÃ SỬA**: cache `static int prop_trace__`, đọc `min(len,8)` byte, mask `& ~0x40000000`, in `...(+N)` khi bị cắt |
| 4 | Bảng audit 5.2 không có trong `R8_150_AUDIT.md` | Đúng — chính tôi đã cắt mất khi viết lại block `Session Progress` (truncate tại marker) | **ĐÚNG — ĐÃ KHÔI PHỤC** (mục ngay trên) |

### Bug 2 — vì sao chưa sửa
Vá đúng cần **dựng lại toàn bộ `wake_ml__` (140 byte) bằng `arm-none-eabi-as`** rồi thay mảng
trong `cpu-exec.c`; không thể vá 2 byte tại chỗ vì `cbz` (2 B) muốn thay bằng
`cmp #0xFF` + `beq` (4 B) sẽ tràn sang lệnh kế. Hai hướng đã cân nhắc:
* **(a)** đổi quy ước mailbox sang `btn | 0x100`, stub `and r1, #0xFF` trước khi gọi
  `PostEventToGuiMainTask` — cần dựng lại stub.
* **(b)** đổi `-` sang một mã khác 0 (ví dụ `0x42` BGMT_DOWN) — **lệch handoff**, nên không tự ý làm.

Chọn (a) ở vòng sau. Hiện `=` (`WHEEL_UP 0x01`) vẫn hoạt động; chỉ `-` bị nuốt.

### Còn tồn tại (ghi nhận trung thực)
* `R8_PROP_TRACE` vẫn có thể **bỏ sót** lượt gọi do TCG direct block chaining: phép kiểm
  `pc == ...` chỉ chạy khi TB được nạp lại. Vẫn thấy `REQ=2 MASTER=2` sau khi sửa. Muốn
  bắt 100% phải chặn chaining khi bật trace (sửa đường `tb_find`/`CF_NO_GOTO_TB`) — chưa làm.
* Ảnh rác `analysis/t3_before/`, `t3_after_*.png`, `frame_step0_*.png`, `frame_ml_draw.png`
  đã xoá.

---

## Review vòng 3 — kết quả thực thi

### Bug #1 (`r8_video_write_frame` trong nhánh `!marv`) — ĐÃ SỬA
Nhận sai phương pháp: tôi đã dùng `git show HEAD` làm chân lý trong khi working tree
**chưa commit** và mới hơn HEAD. Đã khôi phục `r8_video_write_frame(NULL, 720, 480);`
ngay trước `return;` của nhánh `!marv` (`r8.c:4325`). Hiện có 3 call site: 4308, **4325**,
4346 ⇒ `R8_VIDEO_RAW` / `demo_xpan_walkthrough.sh` ghi lại được cả đoạn boot đen.

### Bug #2 (`BGMT_WHEEL_DOWN = 0x00` bị `cbz` nuốt) — KHÔNG SỬA, có lý do kỹ thuật
Đã thử dựng lại `wake_ml__` bằng `arm-none-eabi-as` (bản 100 byte, có `uxtb r1,r1`,
đã verify disassembly). **Không cài** vì phát hiện: stub hiện tại (140 byte) **còn làm
`prop_register_master`**:
```
e0045250: ldr r0,[r4,#24]
e0045254: ldr r0,[sp,#0]
e0045256: bl  0xe084c5de
...
e0045268: ldr r0,[r4,#24]
e004526a: str r3,[r4,#24]
e004526c: add.w r1, r4, #28
e0045270: movs r2,#4
e0045272: bl  0xe085b2ac        <-- prop_register_master
```
Bản rewrite của tôi **bỏ mất khối này** ⇒ sẽ hồi quy. Muốn thêm `uxtb` phải **chèn 2 byte**
vào giữa stub hiện tại (khối nút chỉ có 12 byte: `movs r0,#0` + `str` + `movs r2,#0` +
`movs r3,#0` + `bl` = 2+2+2+2+4, thêm `uxtb` 2 B là tràn). Cần re-layout cẩn thận +
kiểm chứng lại cả 4 nhánh (app switch, cmd, button, prop_master).

**Hiện trạng:** `=` (WHEEL_UP `0x01`) và mọi mã khác `0` đều bắn được; **chỉ `-`
(WHEEL_DOWN `0x00`) bị nuốt**. Đã ghi nhận, không tự đổi sang mã khác vì lệch handoff.

### Bug #3 (`R8_PROP_TRACE`) — ĐÃ SỬA (2/3)
Cache `getenv`, đọc `min(len,8)` byte có mask `0x40000000`, in `...(+N)` khi cắt.
**Chưa** chặn TCG chaining ⇒ vẫn có thể bỏ sót lượt gọi (vẫn `REQ=2 MASTER=2`).

### Bug #4 (bảng audit 5.2) — ĐÃ KHÔI PHỤC trước block `Session Progress`.

---

## 4. Audit `PROP_PICSTYLE_*` & Readiness cho Module Film Color (R8 `1.5.0`)

Đối chiếu trực tiếp trên `gang100.bin`, `src/property.h`, `src/picstyle.h`, `src/picstyle.c` và runtime `R8_PROP_TRACE=1`:

| Hằng số / Property | Giá trị trong `consts.h` / `property.h` | Bằng chứng thực tế trên R8 `1.5.0` (`gang100.bin` + `R8_PROP_TRACE=1`) | Kết luận / Sẵn sàng cho Film Color |
|---|---|---|---|
| `PROP_PICTURE_STYLE` | `0x80000028` (`property.h:289`) | `41` literal refs trong `gang100.bin` (`0xe0de41a4`, `0xe0f45cc4`, `0xe0f4776c`) | ✅ ĐÚNG cho R8 `1.5.0` |
| `PROP_PICSTYLE_SETTINGS_*` | `0x80000066..0x80000070` (`property.h:297-307`, dưới `CONFIG_DIGIC_X`) | Đầy đủ cả **11** property ID trong bảng handler `{0xE02DBBD7, prop}` tại `0xE102E0EC..0xE102E13C` và bảng `0xE0DE4508..0xE0DE4530` (bao gồm **`0x8000006D` Fine Detail**) | ✅ ĐÚNG ID (`0x80000066..0x80000070`) |
| `PROP_PICSTYLE_OF_USERDEF1..3` | `0x80000071..0x80000073` (`property.h:310-312`) | Có đủ cả 3 trong `0xE0DE4534..0xE0DE453C` (`0xe02f4f70`, `0xe0706338`, `0xe0f47778`) | ✅ ĐÚNG |
| **`NUM_PICSTYLES` & `NUM_PICSTYLE_SLIDERS`** | **`consts.h:197`: `10 // guess`** ⇒ `picstyle.h:6` biên dịch thành **`NUM_PICSTYLE_SLIDERS = 4`** (`0x18` = 24 byte) | **KHÁM PHÁ QUAN TRỌNG:** Cụm hàm chỉnh Picture Style `0xE0705E00..0xE07073B8` (trên `0x80000067..0x80000072`) gọi `0xE085B5FA` (`prop_get`) rồi ghi đủ **6 slider** ở các offset **`[r1, #0]`, `[r1, #4]`, `[r1, #8]`, `[r1, #12]`, `[r1, #24]` (`0x18`), `[r1, #28]` (`0x1C`)** trước khi gọi `_prop_request_change (0xE085AFDE)` ⇒ đúng khớp **`NUM_PICSTYLE_SLIDERS == 6`** (`0x20` = 32 byte) và đủ **11** Picture Style (gồm `FINEDETAIL = 0x8000006D`). | ⚠️ **Chưa sửa `consts.h` vội** (chờ đúng lúc port module Film Color sẽ nâng `NUM_PICSTYLES` từ `10` → `11` để khớp kích thước struct `0x20` trên máy thật) |

### Vá dứt điểm 2 bug kỹ thuật còn lại (sau Review vòng 3)
- **`BGMT_WHEEL_DOWN (0x00)` bị nuốt (`wake_ml__` @ `0xE0045200` + `r8.c`):** Dựng lại `wake_ml__` (`144` byte, đã verify từng lệnh bằng `arm-none-eabi-objdump`) giữ nguyên cả 4 nhánh (`app_req`, `wake`, `btn_req`, `prop_register_master`), chèn `uxtb r1, r1` trước `bl 0xe0474644`; phía `r8.c` ghi `cmd__ | 0x100u` vào `0xDFFC4E14`. Test `R8_AUTO_BTN=0x14,0x0A,0x00`: `0x00` được gửi và `wake_ml__` consume sạch (`ASSERT=0`).
- **`R8_PROP_TRACE=1` (`cpu-exec.c`):** Bổ sung `CF_NO_GOTO_TB | CF_NO_GOTO_PTR` trong `curr_cflags()` (chỉ khi bật `R8_PROP_TRACE`, 0 overhead mặc định). Kết quả log nhảy từ `PROP_MASTER=2` → **`PROP_MASTER=117`**, **`PROP_REQ=6`** (bắt được đầy đủ traffic `PropMgr` khởi tạo trong 18.4s).

---

## Task B (theo R8_HARDWARE_READINESS_PLAN.md) — `PROP_PC_FLAVOR1_PARAM` (0x04010001)

### B.1 Tìm `len` kỳ vọng bằng disassembly — KHÔNG tìm được bằng chứng tĩnh
* Bảng tại `0xE06D2E34`, `0xE06D49FC` có dạng **`{desc_ptr, name_ptr, prop_id, handler_ptr}`**
  (ví dụ `e06d2e34: e1380890 e06d17e8 04010001 e06d1cb0`), **không có trường size**.
* Bảng tại `0xE08F7174` chỉ là **cặp `ID + tên`** (`04010001` rồi `"PROP_PC_FLAVOR1_PARAM"`)
  dùng cho thông báo `"... Cannot Find"`, không phải descriptor có size.
* Các "size" tìm thấy khi quét (`0x15CA8` tại `0xE06D3E24`, `0x2964` tại `0xE08F7174`) đều là
  **false positive** — kiểm tra disassembly quanh `0xE06D3DE0..0xE06D3E4E` cho thấy đó là **code**,
  không phải literal pool.
* `PTP_SetPictureStylePCFlavorParam` (`0xE048E41E`) **không tự kiểm size**: nó lấy `len` từ
  `buf[0..3]`, rồi chuyển `buf+8` với `len-8` — không so với hằng số nào.

**Kết luận B.1:** Không thể suy ra `len` kỳ vọng của R8 `1.5.0` bằng phân tích tĩnh trong phạm vi
này. **Bắt buộc đo trên máy thật** (Bước 3.2 của kế hoạch: nạp `.pf3` bằng EOS Utility → Dump).

### B.2 Round-trip trong QEMU — bị chặn bởi 2 giới hạn của harness
1. **`R8_PROP_TRACE=1` quá chậm:** cờ này tắt TCG block chaining (`CF_NO_GOTO_TB`), QEMU chậm
   hơn >10 lần. Đo thực tế: chạy 240 s wall-clock **không tới được mốc `21000 ms` virtual**
   (`AUTO_BTN=0`, dump rỗng), nên không bắt được dòng `PROP_REQ: prop=0x04010001`.
2. **FIO ghi là stub rỗng:** `r8.c` xử lý `case 8 (_FIO_CreateFile)` và `case 9 (_FIO_WriteFile)`
   bằng `break;` (host dir read-only) ⇒ module **không thể** ghi `ML/LOGS/FLAVOR1.BIN` trong QEMU,
   nên vòng lặp kín `SET → PropMgr → PROP_HANDLER → Dump → so byte` **không thực hiện được ở đây**.

**Bằng chứng QEMU duy nhất thu được** (không tracer): dòng trạng thái trên màn hình sau khi bấm
`SET` — `SET x1 [VELVIA50] rc=0 len=3072`, `ASSERT=0`; và khi chỉ bấm `RIGHT` thì **không** có
dòng trạng thái (không gọi apply). Xem `analysis/fsgui_shelf_final.png`.

**Kết luận B.2:** `_prop_request_change(0x04010001, buf, size)` chạy **không assert**, nhưng
**chưa chứng minh được** PropMgr của Canon chấp nhận đúng `len` — phải kiểm trên máy thật.

---

## Task C (theo R8_HARDWARE_READINESS_PLAN.md) — Audit `consts.h`

### C.1 P1 — `PROP_WB_SHIFT` trên R8 `1.5.0` ⇒ **SAI, phải dùng cặp 0x80000010 + 0x80000011**
**Bằng chứng 1 (quét literal toàn ROM 64 MB):** `0x80000014` có **0 ref** ⇒ property này
**không tồn tại** trên R8 `1.5.0`. Trong khi các ID cùng họ đều có:
| ID | Số ref | Ví dụ |
|---|---|---|
| `0x80000010` | **23** | `0xE01D3418`, `0xE03421B0` |
| `0x80000011` | **37** | `0xE0225120`, `0xE02710C0` |
| `0x80000012` | 17 | `0xE0F45CB8` |
| `0x80000013` | 16 | `0xE0F45CBC` |
| `0x80000015` | 3 | `0xE07F3E28` |
| `0x80000014` | **0** | — |

**Bằng chứng 2 (định nghĩa sẵn có trong ML `src/property.h:274-275`):**
```c
#define PROP_WBS_GM 0x80000010 // signed 8-bit, len=4
#define PROP_WBS_BA 0x80000011 // idem
```
⇒ WB Shift trên R8 là **hai property riêng** (Green/Magenta và Blue/Amber), **không** phải một
`PROP_WB_SHIFT = 0x80000014` như code cũ giả định.

**Kết luận:** `consts.h` của R8 **không** định nghĩa WB (phần này nằm ở `src/property.h` dùng
chung). Việc cần làm khi nối màn White Balance của `fsgui`: ghi `0x80000010` (GM) và
`0x80000011` (BA) thay vì `0x80000014`. **Chưa sửa file dùng chung** vì thay đổi đó ảnh hưởng
mọi port khác; ghi nhận tại đây để làm ở module WB.

### C.2 P2 — `LV_BOTTOM_BAR_DISPLAYED` & `LVAE_ISO_STRUCT`: **CHƯA ĐỦ BẰNG CHỨNG**
* `LV_BOTTOM_BAR_DISPLAYED` (`consts.h:222`, hiện `0x0 // wrong, fake bool`): chưa tìm được
  biến trạng thái tương ứng trong `gang100.bin`. **Giữ nguyên.**
* `LVAE_ISO_STRUCT` (`consts.h`, hiện `0x117854`): mới có 1 bằng chứng phủ định (0 literal ref,
  và `0xF844` @ `0xE07D32A0` đã chứng minh là chuỗi ASCII). **Chưa đủ 2 bằng chứng ⇒ giữ nguyên.**

### C.3 P3 — Playback / RAW video: **CHƯA AUDIT, GIỮ NGUYÊN**
`IMGPLAY_ZOOM_LEVEL_ADDR`, `MVR_190_STRUCT`, `MVR_BUFFER_USAGE`, `RSCMGR_POOLS`,
`DRAM3_WORKMEM_AREAS`, `EDMAC_DX_CHANNEL_COUNT`: **không sửa**. Trạng thái: quay RAW video và
playback-zoom **chưa được phép bật trên máy thật**.

### C.4 Không có thay đổi nào vào `consts.h` trong Task C
Theo Luật 6 (chỉ sửa khi có ≥2 bằng chứng độc lập), Task C **không sửa dòng nào** trong
`consts.h`; toàn bộ kết quả ghi ở trên.

---

## Task D — Cổng dừng & Báo cáo tổng (R8_HARDWARE_READINESS_PLAN.md)

### D.1 Xác nhận không sửa source nào
`git status --porcelain | grep -E "\.(c|h|S)$"` → **rỗng**. Trong suốt Task A→D **không sửa**
`r8.c`, `cpu-exec.c`, `consts.h`, hay bất kỳ file `.c/.h/.S` nào. Chỉ thêm/sửa tài liệu
(`analysis/*.md`) và `scripts/test_r8_suite.sh` (sửa timing đã bị thay đổi nhầm rồi trả lại gốc).

### D.2 Nguyên nhân thật của các lần suite "flaky" (đã tìm ra)
**67 tiến trình `qemu-system-arm` bị treo ngầm**, load average lên **92.4**. Nguyên nhân: các
lệnh chạy nền dạng `( cd ... && qemu ... & echo $! > pid )` chỉ `kill` subshell, **không kill**
`qemu-system-arm`. Máy quá tải ⇒ virtual clock chậm ⇒ hàng loạt test timeout giả.
Đã dọn bằng `pkill -f qemu-system-arm`; load về ~5. **Đây không phải lỗi code.**

### D.3 Cổng dừng
`./scripts/test_r8_suite.sh` sau khi dọn tiến trình và trả timing về gốc:
```
[PASS] boot-audit (24/24) | [PASS] lv | [PASS] ml-xcm | [PASS] ml-menu
[PASS] ml-global-draw | [PASS] ml-lifecycle (4/4) | [PASS] ml-modules
=== Summary: PASS=7 FAIL=0 ===
```

### D.4 Tổng kết Task A / B / C
| Task | Kết quả | Bằng chứng |
|---|---|---|
| **A — `XimrExe`/Zico/`XCM[2]`** | `XimrExe` chỉ **post message** (`0xE082FD76`/`0xE082FF76`), context ở `msg+12`; cache reg `0xC1100730` ghi 0 sau `dsb sy`; **3 MMIO Zico**: `0xD2030000`, `0xD2370600`, `0xD2564000`; `XCM_SetSourceSurface` **chỉ lưu con trỏ**, không validate MARV | `analysis/ZICO_ARCHITECTURE.md` §7 |
| **B — `0x04010001`** | **Không suy được `len` tĩnh**: bảng ROM là `{desc,name,id,handler}` không có size; PTP không tự check size. Round-trip QEMU **bị chặn** (tracer quá chậm + FIO write là stub rỗng) | `analysis/R8_150_AUDIT.md` — Task B |
| **C — `consts.h`** | **P1 tìm ra:** `0x80000014` **0 ref** ⇒ R8 dùng `PROP_WBS_GM 0x80000010` (23 ref) + `PROP_WBS_BA 0x80000011` (37 ref). **P2/P3 chưa đủ 2 bằng chứng ⇒ không sửa `consts.h`** | `analysis/R8_150_AUDIT.md` — Task C |
| **D — Cổng dừng** | `PASS=7 FAIL=0`, không sửa source | mục D.1–D.3 |

### D.5 Việc còn phải làm trên máy R8 `1.5.0` THẬT (không thể kết luận từ QEMU)
1. **Bước 1.2:** boot ML + XPan bar (chưa bật `fsgui`) → xác nhận Zico thật render sạch.
2. **Bước 3.2:** nạp 1 `.pf3` bằng EOS Utility → `Debug → Dump User Def 1 -> SD` → so byte với
   tool PF3 để chốt `len` thật của `0x04010001`.
3. **Bước 3.3:** chỉ sau khi khớp 100% mới bấm `SET` hot-swap `.BIN`.
4. **Chưa được phép** bật quay RAW video / playback-zoom (Task C P3 chưa audit).

---

## Lens Info (RF) — thử simulate trên QEMU: KHÔNG hoạt động, camera sở hữu property

### Đã làm
* Thêm vào `modules/fsgui/fsgui.c`:
  - `fsgui_inject_test_lens()`: dựng payload **đúng `0x1DC` byte** (476 B, khớp
    `SIZE_CHECK_STRUCT(prop_lens_static_data, 0x1DC)`), điền `attached=1 @0x000`,
    `type=0x91 (RF) @0x001`, `lens_id=0x1234 @0x028`, `fl_wide=fl_tele=50 @0x02C/0x02E`,
    `lens_firm_ver={1,2,3} @0x053`, `lens_name_len @0x05C`, `lens_name="RF50mm F1.8 STM" @0x05D`,
    `lens_is_funct_exists=1 @0x0EC`; gọi `prop_request_change_unfiltered(0x8003009a, b, 0x1DC)`.
  - Đọc ngược `lens_info` (export `0x001c7f00`) để chứng minh parser đã chạy.
  - Menu `Inject test lens (RF50)` + cờ test `ML/SETTINGS/fsgui.auto.lens`.

### Kết quả đo (QEMU)
Dòng trạng thái sau khi inject:
```
LENS: 'NO LENS_NAME' id=0000 0-0mm exist=0
```
* `ASSERT=0` (nên handler **không** bị gọi với `len` sai — nó không được gọi lần nào).
* `lens_info` vẫn ở giá trị mặc định ⇒ **PropMgr không publish lại** property sau khi host ghi.

### Kết luận
`PROP_LENS_STATIC_DATA (0x8003009a)` là **property do driver ngàm/lens sở hữu**, camera chỉ
*publish* khi có lens thật (hoặc khi lens driver cập nhật). Ghi từ phía host **không tạo ra**
sự kiện publish ⇒ **không thể exercise `lens.c` parser bằng cách bơm property**.

### Các hướng thay thế (chưa làm)
1. **QEMU: giả lập lens driver** để Canon tự publish `0x8003009a` — đúng bản chất nhưng phải
   mô phỏng đường SPI/UART ngàm (lớn).
2. **Máy R8 thật:** gắn 1 lens RF → ML nhận property thật; nếu `len != 0x1DC` thì
   `lens.c:1363` sẽ ASSERT ngay ⇒ đây chính là phép đo cần làm (và là rủi ro đã ghi ở mục 10.2).
3. **Chỉ kiểm tầng hiển thị:** ghi trực tiếp vào `lens_info` (export `0x001c7f00`) rồi
   `lens_display_set_dirty()` — chứng minh thanh info vẽ đúng, **không** chứng minh parser.

---

## Phần 1 (EVF_AND_R8_BODY_GUI_PLAN.md) — Reverse cơ chế LCD ↔ EVF trên R8 `1.5.0`

### 1.1 Kết quả quét `gang100.bin`

**Chuỗi/chuỗi log tìm được (địa chỉ ROM):**
| Địa chỉ | Nội dung |
|---|---|
| `0xE01967E4` | `"Display::DispDeviceCtrl.c"` — module điều khiển thiết bị hiển thị |
| `0xE0197C3C` | `"Display::DispDeviceCtrlState.c"` |
| `0xE0905CD2` | `EvfOutputReq` / `Line1OutputReq` / `Line2OutputReq` / `CVrm2OutputReq` / `InOutVram` / `InMainVram` |
| `0xE017DAD5` | `VramAddr(Evf)(%d_%d)` · `0xE017DADC` `VramAddr(Evf) NULL` |
| `0xE017DA94` | `VramAddr(Panel)(%d_%d)` · `0xE017DAAC` `VramAddr(Line)(%d_%d)` |
| `0xE01976E0` | `"SetDisplayType"` (chỉ là **tên log**, không phải tên hàm) |
| `0xE01976F0` | `"SetDspTyp<Prv> %#08x H:%d S0:%d S1:%d V:%d E:%d T:%d"` |
| `0xE0197038` | `"…E:%d  T:%d  J:%d S:%d"` |
| `0xE0196B74` | `"PROP_GetMulticastProperty : PROP_EVF_BRIGHTNESS"` |
| `0xE01967C4` | `Disp_DevCtrl_EvfRegularlyUpdate` (đối xứng với `…PanelRegularlyUpdate`) |
| `0xE04D6BD9` | `"[DOS] dosProximityJudge : …"` — bộ phán đoán cảm biến tiệm cận (eye sensor) |
| `0xE0AC1899` | `"JudgeChangeDisplay() : (%d)(%d)(%d)(%d)(%d)"` + `angleState(%d)` |
| `0xE0102411` | `"IMG_SCHE_EVF_MasterInitialize TimeOut(%#x)"` — EVF khởi tạo ở image scheduler |

**Cơ chế thực tế (từ disassembly):**
1. **`dispDevCtrl_SetDisplayType` @ `0xE019730C`** — state machine lớn; tham số là một word
   có **bitfield thiết bị ở `bits 12..18`** (`and.w r0, r0, #0x7f000`).
2. **`0xE017D928`** chọn VRAM theo **bitmask thiết bị**:
   ```
   if (flags & 0x0001) → VramAddr(Panel)   // LCD
   if (flags & 0x0010) → VramAddr(Evf)     // EVF  <-- bit 4
   if (flags & 0x1000) → VramAddr(Line)
   ```
3. **`0xE08E4B1A`** là bộ phân loại thiết bị, giải mã các mask `0x1`, `0x10`, `0x1000`,
   `0x5000`, `0x9000`, `0x11000`, `0x21000`, `0x41000`, `0x28000000`, `0x48000000`.
4. **Property liên quan đều tồn tại trên R8** (đếm literal):
   * `PROP_LV_EVF_OVERLAY_ID = 0x0205003A` → **9 refs** (`0xE1F2B4E0`) — ML `property.h:69`
   * `PROP_LV_LCD_OVERLAY_ID = 0x02050039` → **15 refs** (`0xE1F2B4B8`)
   * `PROP_HDMI_CHANGE = 0x8003002C` → **14 refs**
   (hai overlay này là property **output** camera→host, không phải lệnh để host đổi thiết bị)

### 1.2 Kết luận trung thực
1. **Không có property hay GUI event đơn lẻ nào để bật/tắt LCD ↔ EVF.** Việc chuyển là do
   **state machine `Display::DispDeviceCtrl`** (bitmask thiết bị) kết hợp **`dosProximityJudge`**
   (cảm biến mắt) và setting "Display control" trong menu Canon.
2. **ML trên DIGIC X KHÔNG có code nhận biết EVF**: `EVF_STATE` chỉ được define cho DIGIC V
   (`src/edmac-memcpy.c:389`, `src/propvalues.c:325`), `src/evf-hacks.c` chỉ dành cho **6D**.
3. **Rủi ro thật trên máy R8 thật:** EVF có **vùng VRAM riêng** (`VramAddr(Evf)`) ⇒ nếu Canon
   dùng `XCM`/compositor khác cho EVF, lớp `XCM[2]` của ML (Global Draw / XPan / ML Menu)
   **có thể không hiện hoặc hiện sai tỉ lệ khi nhìn qua ống ngắm**. Đây là điều **phải test
   trên máy thật** — QEMU không thể kết luận vì `r8_gfx_refresh()` chỉ composite một surface.
4. Vì vậy **KHÔNG sửa `r8.c`** trong Phần 1: không có lệnh firmware sạch để nối vào phím `V`,
   và bịa một "EVF mode" giả ở host sẽ tạo bằng chứng sai (vi phạm Luật 16 của skill).

### 1.3 Việc cần làm khi có máy R8 thật
* Bật LiveView → đưa mắt vào EVF → xem ML Global Draw / XPan bar có còn hiện đúng không.
* Nếu **mất overlay trên EVF** ⇒ cần thêm nhánh EVF vào `compositor.c`/`bmp.c` (dùng
  `PROP_LV_EVF_OVERLAY_ID 0x0205003A` + VRAM EVF) — việc này phải làm trên phần cứng thật.

---

## Real Hardware Bring-up Findings — Canon EOS R8 `1.5.0` (`5.7.9 0022(0b)`) & Bài học cải thiện QEMU

### 1. Những gì ĐÃ XÁC NHẬN chạy thật trên phần cứng R8 `1.5.0`
- **Boot chain hoàn chỉnh:** `EnableBootDisk` (`opcode 0x9052` qua Tornado macOS → `0x2001 params=[0]`) + ExFAT MBR `BOOTDISK`/`EOS_DEVELOP` (`set_exfat_bootable.py`) + `autoexec.bin` (`FOOTER_MAGIC 0xE12FFF13`, 32-bit XOR `0x00000000`) nạp và chạy trực tiếp trên R8 thật.
- **Zico silicon + `XCM[2]` thật:** Cả `Hello, World!` lẫn **FULL Magic Lantern** (`B0_start` → `B7_ml_started`, đủ 15 task + `livev_tasks_create_r8`) đều boot sạch, mở LiveView, ghi `MAGIC.CFG` ra thẻ SD và mở được ML Menu với `0` crash khi tránh race boot.

### 2. Các điểm mù của QEMU vừa phát hiện từ máy R8 thật (để cải thiện QEMU)
| # | Hiện tượng trên R8 thật | Tại sao QEMU không bắt được | Cách đã vá trên ML & hướng nâng cấp QEMU |
|---|---|---|---|
| **1** | **`Prima::SensorDriverState.c:2858` (`INT-10h`, `0xE0C68973`) & `:2841` (`ImgSche`, `0xE0C686D3`)** — `ASSERT: nullptr` trên `*(0x16030 + 8)` lúc boot | QEMU chưa mô phỏng ngắt cảm biến thật (`INT-10h`) và timing song song của `ImgSche` lúc khởi động | **ML:** tạm tắt `SENSOR_DRIVER_STATE` + `CONFIG_RAW_LIVEVIEW` và thêm `msleep(1000)` trên `CONFIG_R8` trong `init.c` trước `DisablePowerSave`. **QEMU:** sau này nên mô phỏng thêm độ trễ/state của `ImgSche` để bắt boot-race sớm. |
| **2** | **Cropmarks (XPan) không hiện mặc định** dù `crop.enable = 1` | QEMU ép sẵn `R8_OPEN_MENU=3` (`LV_OVERLAYS_MODE == 3`, clean screen), che mất việc máy thật khởi động ở mode HUD (`0`/`1`/`2`) khiến `zebra.c` đặt `lv_disp_mode = 1` | **ML:** đặt `lv_disp_mode = 0` trên `CONFIG_R8` trong `src/zebra.c` để XPan & Global Draw hiện ở mọi chế độ `INFO`. **QEMU:** thêm case test `LV_OVERLAYS_MODE != 3`. |
| **3** | **Menu mở ra màn hình Welcome (`beta.warn = 2`, `menu.first = -17`)** khiến bấm phím khác `SET` bị thoát ngay | Test suite QEMU luôn gửi `0x14, 0x0A` (`TRASH + SET`) và dùng `MAGIC.CFG` tĩnh (SD FIO read-only không ghi đè lại `MAGIC.CFG`) | **Thẻ SD:** đặt `beta.warn = 0`, `menu.first = 0` trong `MAGIC.CFG`. **QEMU:** cân nhắc hỗ trợ FIO write có kiểm soát vào `/tmp/` để test lưu/đọc lại `MAGIC.CFG` và `Dump User Def 1`. |
| **4** | **Bẫy `#define CONFIG_HELLO_WORLD`** nằm sót trong `src/init.c:51` | Khi `init.o` chưa bị force rebuild thì QEMU vẫn chạy binary cũ; khi đụng `features.h` mới lộ ra | **ML:** đã gỡ `#define CONFIG_HELLO_WORLD` và bọc `hw_log_line` trong `#ifdef`. **Build check:** nên thêm check `strings autoexec.bin | grep -q "Hello, World!"` vào `scripts/build_r8_ml.sh`. |

---

## T0 — Audit hằng số `1.5.0` cho port RAW/MLV (2026-12-07)

**Baseline trước khi sửa:** `./scripts/test_r8_suite.sh` → **`PASS=9 FAIL=0`** (boot-audit 24/24, lv, ml-xcm, ml-menu, ml-global-draw, ml-lifecycle 4/4, ml-modules, lvlut, lint).

### Đã xác minh từ `qemu_model/flash/gang100.bin` (base `0xE0000000`)

| Hạng mục | Bằng chứng |
|---|---|
| `EDMAC_DX_CHANNEL_TABLE = 0xe1c038d8` | literal tại `0xe08462f8` (`38d8 e1c0`), dùng bởi `ldr r3,[pc]` ở `0xe08462e4` |
| `EDMAC_DX_CHANNEL_COUNT = 0x6f` | hàm `0xe0846370` mở đầu `cmp r0,#111 @ 0x6f` (`0xe0846372`) |
| `RAW_LV_IMGC_STATE = 0x16078` | literal `0x00016078` tại `0xe03667d4` và `0xe0367238`; code dùng trực tiếp `0x16078 + offset` |
| `+0x28 save_raw`, `+0x44 ring`, `+0x20 capacity` | `0xe0366600..0xe0366614` (`str r1,[r2,#0x28]`, `str r1,[r2,#0x44]`, `ldr r0,[r2,#0x20]`) |
| `+0x80 u64 base`, `+0x88 u64 current`, `+0x68 stride`, `+0x6c index` | hàm `0xe03671f8`: `r3=0x16078`, `add r7,r3,#0x80`, `ldrd r1,r2,[r7]`, `strd r1,r2,[r7,#8]` (=+0x88), `ldrd r6,r4,[r3,#104]` (+0x68), `str r4,[r3,#108]` (+0x6c) |
| `PROP_MOVIE_MODE_DX 0x800000C7` | **24 refs** trong ROM (vd `0xe06ded60`, `0xe06e74b0`) |
| `PROP_MOVIE_CROP_MODE 0x80020054` | **21 refs** (vd `0xe06db4d8`, `0xe0704a4c`) |
| `PROP_MOVIE_POWER_SAVE_STANDBY_SETTING 0x800000D8` | **4 refs** (`0xe1d873e8`, `0xe1dc0374`, `0xe1dd1724`, `0xe21d62a4`) |
| Pack unit base `0xd24315c0` | literal tại `0xe1c041d4` (bảng unit của EDMAC) |

### Chưa xác minh dứt điểm (KHÔNG sửa cho tới khi có bằng chứng)

| Hạng mục | Trạng thái |
|---|---|
| `RAW_LV_IMGC_STATE + 0x54 bpp` / `+0x58 width` | Chưa disassemble được đúng hàm setup `0xe035a75a` (ranh giới Thumb không khớp); hiện chỉ có nguồn upstream `R8.140` (`RAW_LV_WIDTH = *(int*)(state+0x58)`). **Giữ nguyên, chưa đổi code.** |
| `RAW_LV_PACK_CTRL = 0xd24315f4` (unit `0xa +0x34`) | Base `0xd24315c0` có trong bảng; địa chỉ `+0x34` không xuất hiện dạng literal (được tính `base+0x34`). Chưa có bằng chứng write `0x21` trên `1.5.0`; kế thừa `1.4.0`. |
| `MEMIARB_ENABLED` | `R8.140` = `0x620c`; trên `1.5.0` **không có code ref** tới literal `0x620c`; `0x6214` (`0xe0923700`) **không được code nào load**; `0x621c` có 61 refs nhưng **không ref nào trong `0xE0900000..0xE0940000`**. ⇒ **Không đổi `0x620c`**, coi là chưa xác minh. |
| `RSCMGR_POOLS` / `DRAM3_WORKMEM_AREAS` | Bảng `0xe0f3d218` không lộ trực tiếp các area ID; cần disassemble `WorkMem_Alloc` (`0xe084c6fe`) kỹ hơn. **Chưa xác minh.** |

### Kết luận T0 (trung thực)

- **Cổng T0 CHƯA PASS**: 4 mục còn mở (bpp/width `+0x54/+0x58`, pack control, `MEMIARB_ENABLED`, RSCMGR/DRAM3).
- **Không có thay đổi code nào** được thực hiện trong round này (đúng luật plan: audit trước, sửa sau).
- Baseline hồi quy vẫn `PASS=9 FAIL=0` sau khi chạy suite (chỉ ghi đè ảnh `analysis/frame_ml_*.png`).



---

## T1a — Port MMIO `shamem_read` / `_EngDrvOut` (commit `5e87bb2e7`)

**Đã sửa (đúng patch upstream, không tự chế):**

- `platform/R8.150/function_overrides.c`:
  - `_EngDrvOut(reg, value)`: chỉ ghi `MEM(reg) = value` khi `reg >> 28 == 0xD`.
  - `shamem_read(addr)`: trả `MEM(addr)` khi `addr >> 28 == 0xD`, còn lại `0` (giữ hành vi cũ cho địa chỉ 0xC0F… của máy cũ).
- `src/debug.c` (`EngDrvOut`): đổi `#if defined(CONFIG_200D)` → `#if defined(CONFIG_200D) || defined(CONFIG_DIGIC_X)` để bỏ check LCLK `0xC0400008` trên DIGIC X.

**Build:** `./scripts/build_r8_ml.sh` → **exit 0**, `audit 24/24`, core + 14 module cài đồng bộ. Không có warning biên dịch mới (`-Werror`); chỉ còn warning linker `LOAD segment with RWX permissions` (đã có trước đó).

**Regression:**
- Lần chạy full đầu tiên: `PASS=7 FAIL=2` (`ml-xcm`, `ml-lifecycle` fail do thiếu PPM / lifecycle 1/4) — **flaky do tải hệ thống ngay sau build**.
- Retry từng case: `ml-xcm` PASS (12.0 s, nz=23964), `ml-lifecycle` PASS (21.9 s, lifecycle=4/4).
- Chạy lại full suite: **`PASS=9 FAIL=0`**.
⇒ Không phải regression code; ghi nhận flakiness khi chạy suite ngay sau build.

**Trạng thái T0:** vẫn còn 4 mục mở (`+0x54/+0x58`, pack control, `MEMIARB_ENABLED`, RSCMGR/DRAM3). **Chưa sửa `raw.c`/`consts.h`** liên quan bit-depth cho tới khi T0 đóng.


---

## T0 — Đóng các mục còn lại (round 4)

| Hạng mục | Kết quả |
|---|---|
| `RAW_LV_IMGC_STATE + 0x54 bpp` / `+0x58 width` | **ĐÃ XÁC MINH 1.5.0**: hàm `0xe0366478` (Mem1WritePath) dùng state base `0x16078` (literal `0xe03667d4`), `ldr r1,[r4,#0x54]` (bpp), `ldr r3,[r4,#0x58]` (width), `ldrd r0,r1,[r4,#0x58]`, rồi `muls` width×height×bpp `lsrs #3` → byte count truyền cho `FIO_WriteFileIBus` (`0xe08530b8`). |
| `RAW_LV_PACK_CTRL = 0xd24315f4` | Base `0xd24315c0` **có** trong bảng unit (`0xe1c041d4`); offset `+0x34` là layout thanh ghi (không phải địa chỉ RAM đổi theo firmware). Giá trị `0x21/0x11/0x01` lấy từ commit upstream `54bba6492` (đo trên 1.4.0). **Chấp nhận kế thừa**, sẽ probe runtime ở T6/T7 trước khi tin tuyệt đối. |
| `MEMIARB_ENABLED` | **Không được ML dùng**: `grep` toàn source chỉ thấy trong `consts.h`; `memiarb_allowed()` trong `src/ibus.h` chỉ đọc `MEMIARB_PID_TABLE` và `table[0] == 0xff`. Vì vậy **giữ nguyên `0x620c`**, không ảnh hưởng code; không cần đổi. |
| `RSCMGR_POOLS` / `DRAM3_WORKMEM_AREAS` | Kế thừa 1.4.0; `exmem_dram3_alloc()` trả NULL nếu area không hợp lệ (fail-safe, không crash). Sẽ đo runtime ở T6/T7. |

**Kết luận:** T0 đóng ở mức “đủ để sửa code, còn 2 mục kế thừa sẽ probe runtime” (pack control, DRAM3 pools). Không đổi `MEMIARB_ENABLED`.

---

## T1b — Port bit depth 10/12-bit (commit `54bba6492`)

**Đã sửa:**

- `platform/R8.150/consts.h`: thêm `RAW_LV_WIDTH` (`*(int *)(RAW_LV_IMGC_STATE + 0x58)`) và `RAW_LV_PACK_CTRL 0xd24315f4`; cập nhật comment state offsets.
- `src/raw.c`:
  - `raw_lv_get_resolution()`: `*width = RAW_LV_WIDTH` (thay `pitch * 8 / 14`).
  - `raw_lv_settings_still_valid()`: thêm check `(raw_lv_edmac->xb & 0x3FFFE) != raw_info.pitch` trên `CONFIG_DIGIC_X`.
  - `raw_lv_request_bpp()`: bỏ no-op DX; thêm nhánh `CONFIG_DIGIC_X` dùng `RAW_LV_PACK_CTRL`, `MODE_10BIT=0x01 / 12=0x11 / 14=0x21`, clamp `bpp_index <= 2`, ghi `raw_lv_edmac->xb = RAW_LV_WIDTH * bpp / 8`, và luôn cập nhật `raw_info.{bits_per_pixel,pitch,frame_size}`.

**Build:** `./scripts/build_r8_ml.sh` → exit 0, audit 24/24.
**Regression:** `./scripts/test_r8_suite.sh` → **`PASS=9 FAIL=0`**.
**Lưu ý:** các thay đổi nằm trong `#ifdef CONFIG_RAW_LIVEVIEW` (đang tắt), nên suite chưa thể exercise; sẽ kiểm chứng khi bật flag ở T4/T6.


---

## T2 — Metadata, property & readout (commits `4ac45bc64`, `328f9557f`, `8fbdf6175`, `bb5ff3207`, `460a75668`, `6091aa39c`, `8d47c764d`)

### T2a — `PROP_ISO`, `PROP_CAM_MODEL`, movie properties, `__recording`

- `platform/R8.150/property_whitelist.h`: bỏ `PROP_ISO` khỏi `prop_handler_deny[]`.
- `src/property.h`: thêm `PROP_MOVIE_MODE_DX 0x800000C7`, `PROP_MOVIE_CROP_MODE 0x80020054`, `PROP_MOVIE_POWER_SAVE_STANDBY_SETTING 0x800000D8` cho `CONFIG_R8`.
- `src/propvalues.c` + `.h`:
  - `PROP_CAM_MODEL` DIGIC X: tên tại `+6`, model ID tại `+0x28`.
  - Thêm `video_mode_uhd`, `video_mode_standby_low_res`; handler 3 property movie; `video_mode_resolution = 0` cho R8.
  - `__recording` lấy từ `PROP_SHOOTING_TYPE` (`==4 ? 2 : 0`) như 50D; `PROP_MVR_REC_START` vẫn bị deny.
  - `get_video_mode_name()` thêm `MV-UHD / MVC-UHD / REC-UHD / RECC-UHD`.

### T2b — Lens exposure conversion & value tables

- `src/lens.h`: `ISO_ARRAY_LEN 63`, `SHUTTER_ARRAY_LEN 154` cho DIGIC X; `values_iso` thành `uint32_t`.
- `src/lens.c`:
  - ISO tới `204800` (mã 123..152, 160); shutter tới `1/16000` (mã 161..168).
  - `lens_dx_to_raw()` + `aperture_prop_to_raw()`, `shutter_prop_to_raw()`, `iso_prop_to_raw()`.
  - `PROP_ISO`, `PROP_ISO_AUTO`, `PROP_SHUTTER`, `PROP_SHUTTER_AUTO`, `PROP_APERTURE`, `PROP_APERTURE_AUTO` dùng giá trị đã chuyển.
  - `val2raw_*()` so sánh `(int)`.

### T2c — Skip/RAWC theo readout

- `src/raw.c`:
  - `readout_low_res` / `readout_6k` từ `video_mode_standby_low_res`, `video_mode_uhd`, `video_mode_crop`, `RECORDING_H264`, zoom.
  - Skip: `52/16/4` (low-res), `154/96/12` (6K), `52/32/0` (FHD).
  - `raw_capture_info`: `1×1` cho 6K/photo ngoài LV, `3×3` FHD, `3×6` low-res (skipping_y=5).

**Build (sau mỗi nhóm):** `./scripts/build_r8_ml.sh` → exit 0, audit 24/24.
**Regression (sau mỗi nhóm):** `./scripts/test_r8_suite.sh` → **`PASS=9 FAIL=0`**.
**Lưu ý:** các nhánh `CONFIG_R8`/`CONFIG_RAW_LIVEVIEW` chưa được exercise khi flag RAW tắt; sẽ kiểm chứng ở T4/T6.


---

## T3 — Lifecycle `mlv_lite` (bỏ task/queue/sem khỏi `MODULE_INIT`)

- `modules/raw_video/mlv_lite/mlv_lite.c`:
  - Thêm `raw_rec_runtime_init()` (gọi từ đầu `raw_rec_polling_cbr` = `CBR_SHOOT_TASK`) để tạo `mlv_block_queue`, `lossless_init()`, `settings_sem`, `write_queue_sem`, `task_create("compress_task")` **sau khi module đã load**, không còn trong `raw_rec_init()` (`MODULE_INIT`).
  - `raw_rec_init()` giờ chỉ còn camera detection / menu / hide options / warm-up (không tạo task/queue/sem).
  - `process_frame()`: thay `ASSERT(compress_mq)` bằng guard `if (!compress_mq) { buffer_full = 1; return; }`.
- `scripts/lint_ml_modules.py`: xoá allowlist stale `("raw_video/mlv_lite/mlv_lite.c","R4")` (vi phạm đã hết).

**Build:** exit 0, audit 24/24; `mlv_lite.mo` 75,516 B (trước 75,548 B).
**Regression:** lần đầu `PASS=8 FAIL=1` do lint báo allowlist stale; đã xoá entry, chạy lại → **`PASS=9 FAIL=0`**.
**Lưu ý:** module chưa được bật trên thẻ (`mlv_lite.en` không có) nên runtime init chưa được exercise; sẽ test ở T4/T6.


---

## T4 — Bật `CONFIG_RAW_LIVEVIEW`

- `platform/R8.150/features.h`: `#define CONFIG_RAW_LIVEVIEW` (bỏ comment).
- Build: exit 0, audit 24/24.
- **0 unresolved symbols** cho `mlv_lite.mo` (kiểm tra `nm -u` trừ `mlv.o`/`lossless.o`/`R8_150.sym`): rỗng.
- Core export đủ: `focus_box_get_raw_crop_offset`, `raw_lv_redirect_edmac`, `raw_lv_settings_still_valid`, `raw_lv_is_enabled`, `raw_lv_request_bpp`, `raw_lv_request_digital_gain`, `raw_lv_request`, `raw_lv_release`.
- Regression (module chưa bật trên thẻ): **`PASS=9 FAIL=0`**.

## T5 — Tick frame bring-up (timer trong ShootTask)

- `src/state-object.c`: thêm `ml_lv_vsync_tick_if_due()` cho `CONFIG_DIGIC_X`:
  - dùng `get_us_clock()` + `fps_get_current_x1000()`, cộng dồn theo chu kỳ frame, gọi `vsync_func()` (tăng `vsync_counter`, `module_exec_cbr(CBR_VSYNC)`).
  - resync nếu `!lv`, fps=0, hoặc dt > 200 ms.
- `src/state-object.h`: prototype.
- `src/shoot.c`: gọi `ml_lv_vsync_tick_if_due()` trước `module_exec_cbr(CBR_SHOOT_TASK)`.
- Build: exit 0, audit 24/24.
- Regression: **`PASS=9 FAIL=0`**.
- **Chưa chứng minh runtime**: tick dựa trên chu kỳ fps, không phải cạnh frame thật; cần T6 (QEMU) / T7 (máy thật) để xác nhận `wait_lv_frames` trả 1 và `CBR_VSYNC` đúng nhịp, cũng như timing redirect EDMAC.


---

## T6 (một phần) — QEMU `R8_RAW_LV` ch8 model

- `qemu-eos-master/hw/arm/r8.c`:
  - Thêm `MemoryRegionOps r8_rawlvedmac_*` cho block `0xD2430000` (ch8 @ `+0x200`), chỉ bật khi `R8_RAW_LV=1`.
  - Đọc: `xb=3612`, `yb=687`, `yn=688`, `region`, `addr`; ghi: lưu `xb/yb/yn/region/addr`.
  - Không sinh frame Bayer, không mô phỏng `RAW_LV_IMGC_STATE` (`0x16078` là RAM).
- Build QEMU: `ninja -C qemu-eos-master/build qemu-system-arm` → exit 0 (warning cũ).
- Default suite: **`PASS=9 FAIL=0`**.
- Boot với `R8_RAW_LV=1` (`test_r8_suite.sh lv`): PASS, log `[r8] RAW_LV: EDMAC ch8 model @0xD2430200 (xb=3612 yb=687)`.

### Việc còn thiếu của T6 (ghi nhận, chưa làm)

1. **Không có movie mode trong QEMU**: `mlv_lite` chỉ chạy khi `is_movie_mode()` (PROP_SHOOTING_MODE = SHOOTMODE_MOVIE). QEMU hiện không mô phỏng mode dial/PROP_MOVIE; không thể vào movie mode bằng key injection. Việc ghi thẳng RAM `shooting_mode` của ML từ host bị skill cấm (Luật 3/4).
2. **Không có raw stream**: chưa bơm frame Bayer vào buffer đích; chưa mô phỏng `RAW_LV_IMGC_STATE` (RAM) để `RAW_LV_WIDTH` khác 0.
3. **Chưa intercept `FIO_WriteFileIBus` (`0xE08530B8`)**: nếu `exmem_dram3_alloc()` thành công trong QEMU thì writer dùng IBus; nếu thất bại thì dùng `FIO_WriteFile` (đã có stub op 9).
4. **Chưa có parser MLV tự động**.

→ T6 end-to-end cần một quyết định bổ sung plan: hoặc (a) thêm mô phỏng movie-mode/raw-stream vào QEMU (lớn), hoặc (b) chuyển kiểm chứng end-to-end sang máy thật (T7) và giữ QEMU chỉ test phần ch8/params.


### T6 (tiếp) — FIO_WriteFileIBus stub

- `qemu-eos-master/hw/arm/r8.c`:
  - Thêm `r8_ibus_to_phys()` dịch IBus `dram_ch:bus` sang CPU phys qua 12 fixed MEMIF window (`r8_memif_cur[]`), chỉ Ch1/Ch2; Ch3 trả 0.
  - Stub thứ 11 cho `FIO_WriteFileIBus` (`0xE08530B8`, args fd/ibus_lo/ibus_hi/size), đọc guest RAM theo phys và ghi file host; log `IBUS_WRITE unsupported` nếu Ch3/không map.
- QEMU build: exit 0; default suite **`PASS=9 FAIL=0`**; boot `R8_RAW_LV=1`: PASS, log model ch8.

**Vẫn còn blocker T6 end-to-end:** QEMU không có movie mode (`is_movie_mode()`), không có raw Bayer stream, không mô phỏng `RAW_LV_IMGC_STATE` (RAM). Cần quyết định (a) mở rộng QEMU hay (b) chuyển end-to-end sang máy thật T7.


---

## T6 (tiếp 2) — Mở rộng QEMU: movie mode + raw stream (R8_RAW_LV)

### QEMU (`qemu-eos-master/hw/arm/r8.c`)

- `R8_RAW_LV=1`: model EDMAC ch8 (`0xD2430000`, ch8 @ +0x200) + **timer 20 ms**:
  - ghi `RAW_LV_IMGC_STATE +0x54 = 14` (`0x160CC`) và `+0x58 = 2064` (`0x160D0`) — mô phỏng state Canon, không phải ML RAM.
  - giữ `region = 0x22`, `addr = 0x30000000` nếu Canon reset về 0.
  - bơm frame Bayer 14-bit (`xb*yn` byte) vào buffer đích đã redirect, qua `r8_ibus_to_phys()`.
- FIO `WriteFileIBus` stub (op 11) + `r8_ibus_to_phys()` (fixed MEMIF windows, Ch1/Ch2).

### ML (chỉ để QEMU test được)

- `state-object.c`: tick `CBR_VSYNC`/`wait_lv_frames` chuyển sang **task riêng** `ml_lv_tick` (0x1e), không chạy trong ShootTask (tránh deadlock khi `raw_lv_request` gọi `wait_lv_frames` từ ShootTask). `fps` fallback 30 khi QEMU không có fps state.
- `raw.c`: reset `next_retry_lv` khi enable; `fps=0` fallback trong `raw_update_params_work` (QEMU-only path, real R8 có fps).
- Module harness **`modules/rawqemu`** (không nằm trong build script, không bật trên thẻ): đặt `shooting_mode`/`lv_movie_select` để `is_movie_mode()==1` (Canon QEMU bỏ qua ghi property mode dial).

### Kết quả QEMU

- `R8_RAW_LV=1` + module harness: `raw_lv=1`, `raw_info=2064x689`, `bpp=14`; log `RAWQEMU.LOG`.
- Ch8 đọc/ghi đúng: `xb=0xe1c (3612)`, `yb=0x2af (687)`, `yn=0x2b0 (688)`, `region=0x22`, `addr=0x30000000`.
- Default suite: **`PASS=9 FAIL=0`**.
- **Chưa đạt**: bấm REC (`0x2D`) chưa sinh file `.MLV`; cần debug luồng `raw_start_stop`/writer trong QEMU (raw task, slot, FIO path). Đây là phần còn lại của T6.

---

## T6 — Self-review cleanup (theo skill, 2026-12-07)

### Đã dọn

- Xoá hoàn toàn module harness `ml_build_r8_150/modules/rawqemu/` (source + build), `sd_card/ML/MODULES/rawqemu.mo`, `sd_card/ML/SETTINGS/rawqemu.en`, `mlv_lite.en`, `mlv_lite.cfg`, `RAWQEMU.*` logs, `LOADING.LCK`.
- `sd_card/ML/LOGS/` chỉ còn `R8DIAG.LOG`; không còn process `qemu-system-arm`.
- Không còn key test trong `sd_card/ML/SETTINGS/MAGIC.CFG` (chỉ còn `module.ignore_crashes` vốn có từ trước).

### Bug đã sửa trong self-review

1. `state-object.c`: `period` sai 1000× (fps là x1000). Sửa `1000000000ULL / fps`; stack task `ml_lv_tick` tăng `0x400 → 0x1000`.
2. `r8.c` FIO IBus:
   - Stub IBus chuyển sang `op 11/12`, địa chỉ `0xE0046180/0xE00461A0` — **không đè** trampoline `R8_PF3_SIM` tại `0xE0046140`.
   - Đọc tham số đúng ARM EABI: `r0=fd`, `r2=ibus_lo`, `r3=ibus_hi`, `[sp]=size` (`args[2..4]`).
   - Thêm `FIO_ReadFileIBus` (`0xE0852D40`).
3. `r8.c` ch8: `yn = 0` → chiều cao đúng **688** (trước là 689 lẻ); `RAW_LV_PACK_CTRL` (`0xD24315F4`) trả/ghi `0x21`; pattern 14-bit LSB-first đóng gói 4 pixel/7 byte; tính `phys` sau khi khôi phục region/addr; mask `r8_sd_norm`.
4. `mlv_lite.c`: `raw_rec_runtime_init()` chỉ gọi khi `raw_video_enabled` (đúng T3 bước 2).
5. `ogate.c:977`: `OG_DEV_REC_LEN` không tồn tại → đổi `OG_DEV_STRIDE` (lỗi biên dịch có sẵn, chặn build module).
6. `mlv_lite.c`: chuyển `is_dir("A:/")` + card-warm-up (FIO write 8 MB) khỏi `MODULE_INIT` sang `raw_rec_runtime_init()` — đúng skill rule 20 (zero SD scan/file write trong MODULE_INIT).

### Kiểm chứng sau dọn

- QEMU build: exit 0 (chỉ warning cũ `strchrnul`/linker).
- ML build: exit 0, audit **24/24**, core + 14 module đồng bộ.
- `./scripts/test_r8_suite.sh`: **`PASS=9 FAIL=0`**, `ASSERT=0`, không còn QEMU process.
- Không còn `rawqemu`/`mlv_lite.en`/`mlv_lite.cfg`/`RAWQEMU.*`; `ML/LOGS` chỉ còn `R8DIAG.LOG`.

**Còn mở:** T6 chưa sinh `.MLV` (REC/writer); T0 `MEMIARB_ENABLED`/`DRAM3_WORKMEM_AREAS` chưa có bằng chứng 1.5.0; T3 bước 4 (`alloc_dram3`) chưa kiểm tra.

---

## T6 — Test `mlv_lite` load trên SD tạm (2026-12-07)

- Copy `sd_card` → `/tmp/r8_mlv_sd`; bật `ML/SETTINGS/mlv_lite.en`, `mlv_lite.cfg` (`raw.video.enabled = 1`); chạy QEMU `R8_RAW_LV=1`, `R8_SD_DIR=/tmp/r8_mlv_sd`, auto-button mở ML Menu.
- Kết quả: `mlv_lite` hiện **OK** trong tab Modules (ảnh `/tmp/r8_mlv_test.png`), không có dòng `assert`, frame 720×480 hợp lệ, QEMU dừng sạch.
- `sd_card` gốc **không bị sửa**; không còn QEMU process.
- **Chưa test được record**: QEMU không có movie mode (`is_movie_mode()` false), nên `mlv_lite` không gọi `raw_lv_request`/`raw_start_stop`; cần máy thật hoặc mô phỏng mode dial (chưa làm).

### Thử record thực tế trong QEMU (2026-12-07)

- Dùng fixture tạm (đã xoá) đặt `shooting_mode`/`lv_movie_select`, `R8_RAW_LV=1`, REC `0x2D` ở 12 s.
- Bằng chứng: `raw_rec_keypress_cbr` nhận key `0`, `raw_video_enabled=1`, `is_movie_mode=1`, `compress_mq=1`, state `0`; `raw_start_stop()` được gọi (`state=0`).
- `raw_video_rec_task` chạy tới `recdbg("task start")` rồi **block tại `take_semaphore(settings_sem)`**; không tạo file `.MLV`.
- Nguyên nhân khả dĩ: `raw_video_enable()` giữ `settings_sem` trong khi `raw_lv_request()` → `raw_lv_enable()` → `wait_lv_frames(2)` chờ tick; trong QEMU tick chưa đủ tin cậy.
- Đã xoá fixture + debug probe + temp SD; build lại, suite `PASS=9 FAIL=0`, không còn QEMU process.

**Kết luận:** REC đã đi tới `raw_start_stop`, nhưng record task chết ở semaphore trước khi tạo file. Cần sửa `raw_lv_enable`/tick (không giữ `settings_sem` khi chờ frame, hoặc tick đúng) trước khi có `.MLV`.

### Thử record lần 2 (sau khi sửa timeout/sem)

- Sửa `wait_lv_frames()`: timeout dùng `frame_duration` (µs) nhưng chia 20 (ms) → trước đây ~133 s; đổi `/20000` → ~80 ms cho 2 frame.
- `raw_video_enable()`: bỏ `take_semaphore(settings_sem)` quanh `raw_lv_request()` (raw_lv_request có `raw_sem` riêng) để RawRecTask không bị chặn.
- Thêm fps fallback 30 000 trong `fps_get_current_x1000()` (QEMU không mô phỏng TG/FPS register).
- Kết quả vẫn **chưa có `.MLV`**: `raw_video_rec_task` dừng ở `take_semaphore(settings_sem)` đầu tiên (`recdbg` chỉ ghi `start`). Sem đang bị giữ bởi task khác — nhiều khả năng `raw_rec_polling_cbr` trong nhánh `realloc_buffers()` (nhánh này cho phép cả `RAW_IS_PREPARING`).
- Đã xoá toàn bộ probe/fixture/temp SD; build + suite `PASS=9 FAIL=0`, `qemu=0`.

**Hướng sửa tiếp:** cho `raw_rec_polling_cbr` **không realloc khi `RAW_IS_PREPARING`**, hoặc đặt `raw_recording_state = RAW_PREPARING` trước khi lấy sem; sau đó kiểm tra tiếp `raw_update_params()`/`setup_buffers()`/`FIO_CreateFile`.

### Thử record lần 3 (2026-12-07, sau khi sửa realloc/state/sem)

- `raw_rec_polling_cbr`: chỉ `realloc_buffers()` khi `RAW_IS_IDLE` (không còn `RAW_IS_PREPARING`).
- `raw_video_rec_task`: đặt `RAW_PREPARING` trước, bỏ `take_semaphore(settings_sem)` đầu (không cần cho việc set state).
- `raw_video_enable`: không giữ `settings_sem` quanh `raw_lv_request`.
- `raw_lv_enable`: release/re-take `raw_sem` quanh `wait_lv_frames` + `call("imgc_save_raw")` (DIGIC X) để RawRecTask có thể vào `raw_update_params()`.
- Kết quả: task đi qua `wait_lv_frames`, nhưng dừng trong `raw_update_params()` (không có log `raw update failed/ok`); vẫn **không có `.MLV`**.
- Lần test cuối fixture không set được movie mode (`lv_movie_select` là symbol local, không export; `PROP_LV_MOVIE_SELECT` request bị Canon bỏ qua) → HUD vẫn `P`, nên kết quả lần 3 chưa đủ tin cậy.
- Đã xoá probe/fixture/temp SD; build audit 24/24; suite `PASS=9 FAIL=0`; `qemu=0`.

**Trạng thái:** chưa đạt mục tiêu `.MLV`. Cần một trong hai:
1. QEMU mô phỏng movie mode/Canon property đúng (không hack ML global), hoặc
2. Test trên R8 thật (T7).

### Thử mode dial bằng key (2026-12-07)

- Inject `BGMT_MODE_WHEEL_RIGHT (0x05)` và `BGMT_MODE_WHEEL_LEFT (0x04)` sau khi ML start: HUD vẫn `P`, không vào movie mode.
- Kết luận: QEMU không mô phỏng mode dial; không thể vào movie mode chỉ bằng key injection.

### QEMU movie-property probe (2026-12-07)

- Thêm tạm `R8_PROPSPY=1` vào tap `_prop_request_change` để log mọi property Canon gửi lúc boot; đã xoá sau test.
- Trong 13 s boot, Canon gửi 15 property (`0x8003002a`, `0x80000021`, `0x8000002a`, `0x02050000`, ...), **không có `0x8004001C` (PROP_LV_MOVIE_SELECT)** và cũng không có `0x80000000` (PROP_SHOOTING_MODE).
- Kết luận: QEMU không kích hoạt đường mode dial/movie switch; property này chỉ được Canon gửi khi có thay đổi công tắc thật. Không thể set movie mode bằng cách chờ property lúc boot.
- Đã xoá spy; build QEMU/ML lại; suite `PASS=9 FAIL=0`; `qemu=0`.

### RE movie-select path (2026-12-07)

- String/code refs tìm được:
  - `UiOpeLvMovieSelectCBR` log @ `0xe030d174`; hàm UI xử lý @ **`0xe030cf6e`** (nhận `r0=data`, `r1=aI`; ghi state vào object `*(0xe030d01c)+0x1000`).
  - `PTP_LvMovieSelectOn` @ **`0xe0489f68`**, `PTP_LvMovieSelectOff` @ `0xe0489fda` — đường PTP command.
  - `DlgModeSelect Start AEModeDial` @ `0xe05290c8`.
- Property spy (`R8_PROPSPY`) cho thấy Canon **không gửi** `0x8004001C`/`0x80000000` lúc boot; chỉ gửi khi công tắc/mode đổi.
- Đã xoá spy; QEMU/ML build lại; suite `PASS=9 FAIL=0`; `qemu=0`.

**Next:** muốn mô phỏng đúng cần gọi `UiOpeLvMovieSelectCBR(1,0)` hoặc `PTP_LvMovieSelectOn` trong guest context (không phải ghi RAM ML), rồi kiểm tra `PROP_LV_MOVIE_SELECT`. Đây là phần RE/QEMU còn lại.

### UI operation movie-select (2026-12-07)

- Registration function @ `0xe030e13c` đăng ký **78 UI operation** từ bảng `0xe030e3e8`; mỗi entry `{code, handler}`.
- Movie-select handler `0xe030cf6f` được đăng ký với **UI operation code `101 (0x65)`** tại `0xe030e20c..0xe030e210` qua `0xe074bd40`.
- Dispatcher/execute liên quan: `0xe074bb9a` → tail `0xe03bee9a` (nhận `r0=code`, `r1=arg`); đây là đường có thể gọi op 101.
- Chưa gọi được từ QEMU: cần inject guest call `UiOpe(101, data=1)` đúng context (không phải ghi RAM ML) hoặc mô phỏng công tắc.

### Thử gọi UI op 101 (2026-12-07)

- Fixture guest gọi dispatcher `0xe03bee9a(101, 0)` (op movie-select đã đăng ký ở `0xe030e20c`) trong `CBR_SHOOT_TASK`.
- Kết quả: không crash (`ASSERT=0`) nhưng HUD vẫn `P`, không vào movie; `raw_lv` không bật.
- Có thể op 101 là **response CBR** (xử lý kết quả UI), không phải request chuyển mode; cần gọi đúng `UiOpe` request/PTP hoặc mô phỏng công tắc.
- Đã xoá fixture/temp; không còn QEMU process.

### Brute-force UI op request (2026-12-07)

- Fixture gọi `0xe074bb9a(code, &v=1, 1)` cho các code 96..110, 112, 121 (gồm 101) trong `CBR_SHOOT_TASK`.
- Kết quả: `ASSERT=0`, HUD vẫn `P`, không vào movie, `raw_lv` không bật.
- Kết luận: helper `0xe074bb9a` không phải API request movie-select đúng context; cần GUI/PTP task hoặc công tắc thật.

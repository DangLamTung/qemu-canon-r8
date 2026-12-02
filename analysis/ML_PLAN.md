# Plan: đi đường Magic Lantern (global draw) cho R8 1.5.0

Mục tiêu: **XPan 2.71:1 hiển thị trên LiveView/EVF** bằng cơ chế **global draw** —
vẽ đè lên lớp OSD ARGB của Canon, **không patch ROM, không đụng MMU**.

> **Điểm mấu chốt:** ta **không cần build Magic Lantern đầy đủ**. Repo ML local là bản
> `simplified` (0 file `.c`), nhưng nó cung cấp **đầy đủ địa chỉ stub cho R8.150** —
> đúng firmware `gang100.bin`. Ta viết payload `autoexec.bin` nhỏ của riêng mình
> (giống `nac1`/`nac2` đã có) dùng các địa chỉ đó.

---

## 0. Tài nguyên đã có (đã đối chiếu `platform/R8.150/stubs.S`)

## 0.1 Hạ tầng DryOS (đã verify ABI từ `gang100.bin`)
| Symbol | Địa chỉ | Chữ ký / Ghi chú |
|---|---|---|
| `task_create` | `0xE086BF26` | **`task_create(const char *name, uint32_t prio, uint32_t stack_size, void (*entry)(void*), void *arg)`** (đúng **5 tham số** — không phải 7!) |
| `task_create_ex` | `0xE086C198` | `task_create_ex(..., uint32_t cpu_flags)` (6 tham số, lấy thêm `[sp, #48]` trên stack) |
| `msleep` | `0xE084C406` | `msleep(uint32_t ms)` |
| `DryosDebugMsg` | `0xE086A8D8` | `DryosDebugMsg(int id, int level, const char *fmt, ...)` |
| `current_task` | `0x00001028` | DATA_PTR |
| `task_max` | `0x00004484` | DATA_PTR |
| `sync_caches` / D-cache | cần verify địa chỉ ROM | Clean D-cache sau khi CPU ghi ARGB pixel trên Cortex-A9 máy thật |

### 0.2 File I/O (để log ra thẻ)
| Symbol | Địa chỉ |
|---|---|
| `_FIO_CreateFile` | `0xE08526B0` |
| `_FIO_WriteFile` | `0xE0852F14` |
| `FIO_CloseFile` | `0xE0853A6E` |
| `_FIO_OpenFile` | `0xE08524F8` |
| `FIO_Flush` | `0xE0854EF2` |

### 0.3 Đồ hoạ — chính là global draw
| Symbol | Địa chỉ | Vai trò |
|---|---|---|
| `_rgb_vram_info` | `0x00018AF8` (DATA_PTR) | con trỏ tới MARV/VRAM của lớp OSD |
| `winsys_sem` | `0x00018B30` | semaphore của window system |
| `display_refresh_needed` | `0x00018B44` | cờ yêu cầu vẽ lại |
| `XimrExe` | `0xE01AC2C8` | engine blit |
| `XCM_GetSourceSurface` | `0xE01877C4` | lấy surface của layer |
| `XCM_SetSourceSurface` | `0xE0187562` | gán surface cho layer |
| `XCM_SetSourceArea` | `0xE01877FC` | đặt vùng nguồn |
| `XCM_SetLayerOffset` | `0xE018784E` | dịch layer |
| `XOC_SetLayerEnable` | `0xE0259F24` | bật/tắt layer |
| `_pXCM` | `0x00145950` (DATA_PTR) | gốc bảng layer |

### 0.4 Layout MARV (đã đo trong QEMU)
```
marv   = [0x18AF8]
bmp    = [marv + 0x04]      ; con trỏ bitmap ARGB8888
width  = [marv + 0x1C]      ; thường 2048
height = [marv + 0x20]      ; thường 1080
stride = width * 4          ; 8192
magic  = [marv + 0x00] == 0x5652414D ("MARV")
view   : 720x480 tại (152,30)  -> vùng 3:2 hiển thị thật
```

---

## Nấc 1 — Payload sống sót qua DryOS boot & ghi log ra thẻ
**Mục tiêu:** chứng minh payload của ta **sống được** trong DryOS (không treo máy) trên **cả QEMU lẫn R8 thật**, và **đọc được `_rgb_vram_info`** đúng.

### Lưu ý sống còn cho R8 thật (`0xE0xxxxxx` là SPI/NOR flash chỉ đọc!)
- Kiểu patch trực tiếp lên `0xE0474644` trong `nac2/payload.S` **chỉ chạy được trên QEMU** (vì QEMU map `0xE0000000` ghi được); lên R8 thật flash `0xE0xxxxxx` chỉ đọc nên ghi trực tiếp sẽ im lặng thất bại hoặc fault.
- **Cách đúng (chuẩn Magic Lantern `boot-hack` / `entry.S`):**
  1. `_start` tại `0x00800000` **relocate** payload vào vùng RAM an toàn không bị DryOS BSS/heap ghi đè (vd `0x30000000` hoặc cấp phát chuẩn ML).
  2. **Copy đoạn startup `cstart` từ `0xE0100000` sang RAM**, sửa duy nhất con trỏ `init_task` (hoặc lời gọi `create_init_task`) **trên bản copy RAM** để chèn `my_init_task`, clean D-cache + invalidate I-cache, rồi **chạy bản copy RAM** (không ghi vào `0xE0xxxxxx` và không chỉ `bx 0xE0100001` trần như `nac1`).
  3. Dùng đúng chữ ký 5 tham số `task_create("xpan_task", prio, stack_size, xpan_task, 0)` tại `0xE086BF26`.
  4. **Trong QEMU:** nạp payload bằng `R8_ML_BIN` (hoặc chạy full bản ML `autoexec_new.bin` với `R8_ML_XCM=1`).

### Verify
* QEMU: log hiện `magic=0x5652414D w=2048 h=1080`, **0 assert**, LiveView/Menu không crash.
* Máy thật (tuỳ chọn): file `A/MLGDRAW.LOG` trên thẻ có nội dung đúng.

---

## Nấc 2 — Vẽ thử an toàn lên đúng chế độ LiveView (Proof-of-draw)
**Mục tiêu:** chứng minh ta vẽ được lên màn hình đúng lúc, không bị firmware xóa, không làm hỏng Menu/Playback, và chạy đúng trên Cortex-A9 thật.

### Việc làm
1. **Kiểm tra trạng thái LiveView trước khi vẽ:** kiểm tra `LiveViewApp_dialog` (`0x1E8E8` / `LiveViewApp_handler`) và đọc `magic == 0x5652414D`, `w`, `h`, `bmp` **động từ MARV** (không hardcode `2048×1080` hay `(152, 30)` vì LCD/EVF/HDMI thật có thể khác kích thước/offset).
2. **Không đụng `display_refresh_needed` (`0x18B44 = 1`)** sau khi vẽ trực tiếp vào bitmap OSD — ghi `0x18B44 = 1` là yêu cầu `WinSys` của Canon **vẽ lại OSD** và Zico sẽ xóa sạch pixel mình vừa vẽ!
3. **Clean D-cache** (`sync_caches` / clean range, hoặc ghi qua uncached RAM alias) ngay sau khi CPU ghi pixel vào `bmp`, nếu không R8 thật sẽ không thấy hình hoặc bị rách sọc.
4. Vẽ thử **2 đường mảnh `2px`** tại biên vùng 2.71:1 (`y_top`, `y_bot`) hoặc 1 điểm marker dễ thấy.

### Verify
* QEMU: chụp `720×480`, thấy **đường kẻ / điểm thử** đúng tọa độ trong LiveView; không hiện đè lên Menu; **0 assert**.

---

## Nấc 3 — Tách Layer XCM riêng (Thiết kế chính cho XPan 2.71:1)
**Mục tiêu:** hiển thị khung **XPan 2.71:1** mượt, **không che thông số LiveView** (`P`, pin, `Tv/Av/ISO`, `AWB`, `DISP`) và **không flicker** — đưa thiết kế dedicated XCM layer lên làm đường chính thay vì vòng lặp ghi đè `33ms` lên `_rgb_vram_info`.

### Toán học (tham chiếu trên viewport 720×480 — tính động theo `vw, vh` thực tế)
```
XPan ratio    = 512 / 189        = 2.70899
chiều cao ảnh = round(vw / 2.709) = 266 px  (khi vw = 720)
mỗi thanh đen = (vh - 266) / 2    = 107 px  (khi vh = 480)
tỉ lệ kiểm    = 720 / 266         = 2.70677 (sai lệch 0.08%)

Trong hệ viewport 720×480:
  thanh trên = y 0..106   | vùng ảnh = y 107..372 (266 px) | thanh dưới = y 373..479
Trong MARV QEMU (offset 152, 30):
  thanh trên = y 30..136  | vùng ảnh = y 137..402          | thanh dưới = y 403..509
```

### Kiến trúc khuyến nghị (từ kinh nghiệm ML XCM của Bilal trên R8.150)
1. **Dùng dedicated XCM layer (`XCM_SetSourceSurface` `0xE0187562` + `XCM_SetSourceArea` `0xE01877FC` + `XCM_SetLayerOffset` `0xE018784E` + `XOC_SetLayerEnable` `0xE0259F24`):**
   - Đặt layer riêng trong `_pXCM` (`0x145950`), chỉ vẽ 1 lần khi bật/đổi chế độ và clean D-cache.
   - Đặt Z-order nằm dưới lớp HUD Canon (trên lớp ảnh) **hoặc** dùng nền bán trong suốt (`0x99000000`) + đường biên `2px` sáng để vẫn đọc được toàn bộ thông số ở cạnh trên/dưới LiveView.
2. **Fallback nếu vẽ trực tiếp OSD:** chỉ vẽ 2 đường mảnh `2px` tại `y=137` và `y=402` (hoặc thanh bán trong suốt) và chỉ chạy khi đang ở LiveView.
3. Gắn phím toggle bật/tắt (vd `INFO` / `M-Fn` sau khi verify keycode thật).

### Verify
* QEMU: ảnh `720×480` giữ nguyên HUD LiveView của Canon, có khung `2.71:1` (vùng giữa cao đúng **266 px**), **0 assert**.

---

## Nấc 4 — Nhãn `"XPan"` (không đụng MMU/ROM)
- **Không** sửa chuỗi `"16:9"` tại `0xE0620A90` (vì làm vậy đòi hỏi nạp lại ROM qua MMU/TTBR1 như `canon-r5-mod`, mâu thuẫn với mục tiêu không đụng ROM/MMU).
- Thay vào đó: vẽ trực tiếp chữ `"2.71:1 XPan"` lên **dedicated XCM overlay layer** hoặc gọi `dialog_set_property_str` (`0xE0821560`) trên UI khi ở LiveView.

---

## Mô phỏng ML XCM thật của Bilal trong QEMU (`autoexec_new.bin`)
Repo đã có sẵn bản build Magic Lantern R8 1.5.0 của Bilal tại `build_R8_150_helloworld/autoexec_new.bin` (dùng `CONFIG_COMPOSITOR_XCM` thật trong `compositor.c`).
- Khi chạy với `R8_ML_XCM=1`: `r8.c` bỏ qua `PATCH_V2`/`VRAMFIX`/`FIX3` để `compositor_layer_setup` (`0x0019F96C`) và `XimrExe` (`0xE01AC2C8`) chạy thật trên nền Canon LiveView (`R8_OPEN_MENU=3`), và `r8_gfx_refresh()` composite các layer hợp lệ từ `_pXCM` (`0x145950`).
- Lệnh chạy nhanh: `./scripts/run_r8_live.sh ml-xcm`.

---

## Rủi ro & cách giảm

| Rủi ro | Mức | Giảm thiểu |
|---|---|---|
| Ghi vào `0xE0xxxxxx` thất bại trên R8 thật | Cao | Tuyệt đối không patch trực tiếp flash; chỉ patch bản copy `cstart` trong RAM |
| `task_create` sai ABI | Cao | Dùng đúng 5 tham số `(name, prio, stack_size, entry, arg)` cho `0xE086BF26` |
| D-cache chưa flush khiến R8 thật mất hình | Trung bình | Clean D-cache sau khi ghi bitmap hoặc dùng uncached alias |
| Đè mất HUD LiveView / vẽ đè lên Menu | Trung bình | Tách dedicated XCM layer (hoặc chỉ vẽ line/alpha khi đang LiveView), không đặt `0x18B44 = 1` |
| Ghi sai địa chỉ VRAM → treo | Trung bình | Luôn kiểm `magic == 0x5652414D` và `w/h` hợp lệ trước khi ghi |

**Lợi thế tuyệt đối so với ROM patch:** payload chỉ **ghi RAM** và **tạo task** từ thẻ SD. Không sửa ROM, không đụng MMU, không ghi NVRAM ⇒ **rút thẻ là về zin**.

---

## Thứ tự thực hiện đề xuất

1. **Test nền ML XCM Bilal trong QEMU (`R8_ML_XCM=1`)** — kiểm chứng luồng XCM/Ximr + multi-layer composite trên Canon LiveView thật.
2. **Nấc 1** — relocate + hook `cstart`/`init_task` trên bản copy RAM, gọi đúng `task_create` 5 tham số, ghi log verify.
3. **Nấc 2** — proof-of-draw an toàn (LiveView guard + MARV động + D-cache clean, không ghi `0x18B44=1`).
4. **Nấc 3 & 4** — XPan 2.71:1 + nhãn `"XPan"` trên dedicated XCM layer & phím toggle.

---

## TIẾN ĐỘ THỰC THI (cập nhật)

### Mốc 1a — audit địa chỉ LiveView/Global Draw (một phần)
Đã đối chiếu trong `ml_build_r8_150/platform/R8.150`:
| Hằng số | Giá trị | Nguồn |
|---|---|---|
| `SENSOR_DRIVER_STATE` | `*(struct state_object **)0x1604c` | `include/platform/state-object.h:33` |
| `LVAE_STRUCT` | `0x11789c` | `consts.h:51` |
| `LVAE_ISO_STRUCT` | `0x117854` | `consts.h:74` |
| `CURRENT_GUI_MODE` | `*(int*)0x7930` | `consts.h:34` |
| `LV_OVERLAYS_MODE` | `MEM(0x1EAA0)` | `consts.h:71` |
| `EDMAC_DX_CHANNEL_TABLE` | **`0xe1bf6d04`** | `consts.h:111` |

**Đã chứng minh `EDMAC_DX_CHANNEL_TABLE` là STALE:** đọc `gang100.bin` 1.5.0 tại
`0xE1BF6D04` ra **chuỗi ASCII** (`"cate"`, `"Dat "`, `"Apply"`...), **0/111** entry có
base trong `0xd2xxxxxx` ⇒ không phải bảng EDMAC. Phải tìm lại cho 1.5.0 trước khi làm
RAW video (Mốc 4).

### Mốc 2 — build `.sym` + modules cho thẻ ảo (XONG)
* Toolchain homebrew `arm-none-eabi-gcc 16.2.0` **thiếu newlib** (`stdint.h`) nên
  **không rebuild được** `autoexec.bin`; nhưng **ELF `build/magiclantern` đã có sẵn**
  (1.8 MB, link thành công).
* Sinh `R8_150.sym` từ ELF theo đúng công thức Makefile
  (`readelf -sW | grep GLOBAL | ... | sort`): **1283 ký hiệu, 33.869 byte**.
* Cần shim `stat` cho macOS (`stat -c` → `stat -f`) mới chạy hết Makefile.
* Đã đặt vào `sd_card/ML/MODULES/`:
  ```
  R8_150.sym  bench.mo  crop_rec.mo  file_man.mo  mlv_lite.mo  silent.mo
  ```
  và tạo `sd_card/ML/CROPMKS/`.

### Kết quả sau Mốc 2 (verify trên QEMU)
```
[r8] ML_XCM: seen XCM[2] marv=0x0023ea50 bmp=0x01abb300 stride=928 h=600 vis=900
asserts = 0
```
Ảnh `720×480`: **ML bắt đầu vẽ ra màn hình** — thanh dưới có icon ML
(`EC`, `OFF`, bin, `A SLOW ON`, `-C OFF`). Bằng chứng: `analysis/frame_ml_draw.png`.

### ⚠️ ĐÍNH CHÍNH (sau khi đọc DEEPSEEK_HANDOFF.md) — 2 kết luận dưới đây của tôi là SAI

**(1) "ML bắt đầu vẽ ra màn hình" — SAI.**
Thanh dưới trong `frame_ml_draw.png` (`ECO OFF`, mic `OFF`, `A-SLOW ON`, `OFF`) là
**HUD LiveView zin của Canon trên `XCM[0]`**, KHÔNG phải ML Global Draw.
Lúc đó ML chưa mở menu, chưa bật Global Draw.

**(2) "Blocker: không đưa được phím vào ML" — SAI.**
Đường phím **đã hoạt động sẵn**: `cpu-exec.c` cài `wake_ml__` (96 byte) dùng mailbox
SRAM0 `0xDFFC4E00` gọi thẳng `PostEventToGuiMainTask(0xE0474644)`, kích hoạt khi
`(R8_KB || R8_AUTO_BTN) && R8_ML_BIN && R8_ML_XCM`.
Dùng: `R8_AUTO_BTN=0x14,0x0A` (`BGMT_TRASH` rồi `BGMT_PRESS_SET`).
Baseline đã mở & điều hướng được ML Settings Menu: `analysis/frame_ml_menu_real.png`,
`analysis/frame_ml_menu_nav.png`.

### Task 1 — rebuild đồng bộ (XONG)
Toolchain đúng: `/Users/tungdl/Documents/MagicLatern/toolchain/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin`
(không dùng Homebrew 16.2.0 vì thiếu newlib).

Cần thêm 2 shim mới build được trên macOS:
* `STAT_CMD='stat -f "%N: %z bytes"'` (Makefile mặc định `stat -c`).
* Shim `readelf` (tcc gọi tên trần) → `/tmp/tcshim/readelf` trỏ `arm-none-eabi-readelf`.

Kết quả **cùng một lượt build lúc 23:01**:
```
build/autoexec.bin  242,560 B   -> build_R8_150_menu/autoexec.bin   (sha256 eec0291e…)
build/R8_150.sym     33,869 B   -> sd_card/ML/MODULES/R8_150.sym
build/magiclantern 1,805,972 B
```
=> Hết lệch thời điểm giữa `.sym` và `autoexec.bin`.

### Khó khăn còn lại khi chụp ảnh nghiệm thu
* `-monitor unix:...` **không phản hồi** trong môi trường này (banner timeout) ⇒
  không dùng được `screendump` như handoff hướng dẫn.
* Đồng hồ **virtual ms** chạy chậm và **không ổn định** so với wall time:
  cùng `R8_AUTO_BTN_MS=1500`, nút #0 bấm ở 3.5–3.9 s virtual nhưng nút #2 có lần tới
  **91 s wall**. Vì vậy mốc dump phải chờ rất lâu và dễ lệch.
* Vì vậy tôi **chưa tự chụp lại được** tab Modules; baseline
  `frame_ml_menu_real.png` (22:04) do phiên trước chụp vẫn là bằng chứng hiện có.

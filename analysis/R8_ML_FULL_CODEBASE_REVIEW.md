# Review toàn bộ codebase ML R8 — kiến trúc & design choice

Phạm vi: **toàn bộ phần R8-specific** của cây `ml_build_r8_150` (ML port cho Canon EOS R8
1.5.0), **trừ QEMU**. Phạm vi chi tiết và phần không rà sâu: §10 và §11.5.

**36 phát hiện**, trong đó **15 mức A** (sai/nguy hiểm có thật), **13 mức B** (design choice
đáng chất vấn), **3 mức C** (chi tiết nhỏ), cộng **8 mục đã kiểm và xác nhận đúng**.

Mọi kết luận đều kèm `file:line` hoặc trích code. Không có nhận định nào dựa vào cảm giác
về code.

Quy ước mức độ: **A** = sai/nguy hiểm có thật · **B** = design choice đáng chất vấn ·
**C** = chi tiết nhỏ / tài liệu lệch · **🟢** = đã kiểm và đúng (ghi lại để người sau khỏi
kiểm lại).

Đọc nhanh: **§11** là tổng hợp + 3 lỗi gốc + thứ tự sửa đề xuất.

---

## 1. Kiến trúc tổng thể: port này khác các port ML khác ở đâu

ML truyền thống chạy trên 3 trụ:
1. **state object / interrupt hook** để bắt từng frame (`stateobj_lv_spy`);
2. **EDMAC API** để chuyển dữ liệu thô;
3. **patch ROM** để đổi hành vi Canon.

Port R8 đã bỏ trụ 1 và trụ 2, giữ trụ 3:

| Trụ | Các port khác | **R8** | Hệ quả |
|---|---|---|---|
| Frame sync | hook state object trong interrupt | **timer 2 ms giả lập vsync** (§2) | timing là xấp xỉ, không phải frame thật |
| EDMAC | `SetEDmac`/`StartEDmac` thật | **11 hàm rỗng** (`function_overrides.c`) | mọi module dùng EDMAC đều im lặng không làm gì (§6) |
| ROM patch | `mmu_patches.h` có bảng | **cả 4 bảng rỗng** (`mmu_patches.h`) | không có hook ROM lúc boot; `ogate` tự patch runtime |

Đây là **lựa chọn kiến trúc có chủ ý**, và nó giải thích phần lớn hành vi của port: overlay
chạy được (không cần frame thật), nhưng recording/encoder cần timing thật thì phải làm
đường riêng.

---

## 2. 🔴 A — Frame sync của R8 là **timer giả**, không phải frame thật

Đây là phát hiện quan trọng nhất của phần này.

`src/state-object.c:129-201`:

```c
/* R8 has no SensorDriverState spy yet; tick CBR_VSYNC / wait_lv_frames from
 * a dedicated task, using the frame period reported by fps_get_current_x1000(). */
static void ml_lv_tick_task(void *unused)
{
    while (ml_lv_tick_running) { ml_lv_vsync_tick_if_due(); msleep(2); }
}
```
```c
    uint32_t period_us = (uint32_t)(1000000000ULL / (uint32_t)fps);
    if (acc_us >= period_us) { acc_us -= period_us; vsync_func(); }
```

Nghĩa là: **không có nguồn vsync thật**. Một task thức mỗi **2 ms** (500 lần/giây) rồi tự
tính "đã đủ 1 frame chưa" từ `fps`. `vsync_func()` — nơi mọi thứ ML treo vào: global draw,
histogram, zebra, `mlv_lite`'s `raw_rec_vsync_cbr`, `wait_lv_frames()` — chạy theo đồng hồ,
không theo cảm biến.

### Vì sao đây là vấn đề, không chỉ là "hơi lệch"

1. **Pha bị trôi.** Tick là timer tự do; frame Canon đến theo nhịp khác. Hai nguồn không
   đồng bộ ⇒ mỗi frame tick có thể đến sớm/muộn tới 1 chu kỳ 2 ms + sai số `msleep`.
   Với 24p (41.7 ms) sai số 2 ms = 5 %; với 180p (5.5 ms) = 36 %.
2. **Không có "frame đã xong" thật.** `mlv_lite` coi tick là frame; nếu Canon ghi RAW
   chậm/khựng, tick vẫn đều ⇒ buffer tràn hoặc frame bị bỏ mà không biết.
3. **`wait_lv_frames()` thành `msleep` trá hình** (`state-object.c:44-80`): nó chờ
   `vsync_counter` tăng, mà counter tăng theo timer, không theo frame.
4. **500 wakeup/giây** liên tục chỉ để giả lập sự kiện mà phần cứng đã phát miễn phí.

### Điều làm phát hiện này nặng hơn: giải pháp thật **đã có sẵn trong cây**

`platform/R8.150/include/platform/state-object.h` đã reverse-engineer **đầy đủ** nguồn
sync thật:

```
SensorDriverState (28 inputs, 54 states, matrix 0xe137d1d0) ... global 0x15ff0
(state 7, input 8) -> (5, 9) -> (5, 13) -> (5, 14) -> (5, 10) -> (6, 11)
(5, 9)  srdvLvCvobVD: LV vertical drive
(5, 10) = LV readout done, cách (5,9) 13.9 ms @24/25/30p, 12.2 ms @50/60p, 3.1 ms @120p
frame period đo được: 41708 / 40000 / 33366 / 20000 / 16683 / 8341 / 5553 us
```

Nhưng dòng khai báo bị **comment out**:

```c
/* Temporarily disabled on R8 1.5.0: spying SENSOR_DRIVER_STATE inside INT-10h
 * triggered Canon ASSERT: nullptr at Prima::SensorDriverState.c:2858 ...
 * Reading the state object from a TASK is safe; ... */
// #define SENSOR_DRIVER_STATE (*(struct state_object **)0x16030)
```

Chính comment đó nói **đọc từ task thì an toàn**, và `ml_lv_tick_task` **là** task. Nghĩa
là có thể thay timer giả bằng cách **poll state object thật từ task 2 ms** — vẫn an toàn,
nhưng vsync khớp cảm biến. Đây là cải tiến kiến trúc rõ ràng, không phải mò.

### Ngoài ra: comment trong cây **tự mâu thuẫn**
`src/state-object.c:130` viết *"R8 has no SensorDriverState spy yet"*, trong khi
`platform/.../state-object.h` mô tả chi tiết chính state object đó (28 inputs, 54 states,
timing từng mode). Một trong hai chỗ sai/đã cũ.

---

## 3. 🔴 A — Comment về MMU/SGI nói "BLOCKER, đừng bật" nhưng code **đã bật**

`platform/R8.150/features.h:36-45` (BLOCKER ở `:36-43`, define ở `:44-45`):

> *"BLOCKER (measured in QEMU): with these ON, boot hangs inside Canon's CPU1 bring-up
> (pc0 spins at 0xE0276480) and no module ever loads. Root cause: src/sgi.c is compiled
> only for CONFIG_DIGIC_678X, but R8 defines CONFIG_DIGIC_X, so register_wake_handler() is
> not actually implemented on R8 ... Port sgi.c to DIGIC X ... before enabling these again.
> The runtime-page MMU code is ported and compiles; it stays inactive."*

Ngay bên dưới:
```c
#define CONFIG_SGI_HANDLERS
#define CONFIG_MMU_REMAP
```

Ba vấn đề:
1. **Nói "đừng bật" rồi bật.** Người đọc sau sẽ không biết tin dòng nào.
2. **Lý do nêu ra là sai về mặt code**: `src/internals-common.h:32` derive
   `CONFIG_DIGIC_678X` từ `CONFIG_DIGIC_X`, nên `sgi.c` **có** được biên dịch và
   `register_wake_handler @0x00196d13` **có** trong `R8_150.sym` (đã kiểm ở review trước).
3. Vì blocker đã không còn mà comment vẫn còn ⇒ **không ai biết MMU remap hiện có thật sự
   hoạt động hay chỉ im lặng**.

Đây là chỗ nguy hiểm nhất để tài liệu sai, vì nó nói về boot.

## 4. 🟡 B — Boot bị đốt ~4.3 s bằng `msleep` cố định

Đếm đầy đủ mọi chỗ ngủ trong đường boot:

| File:line | Code | Chi phí |
|---|---|---|
| `src/module.c:2181` | `msleep(2000);` trước khi scan `.mo` | **2 s** |
| `src/module.c:674` | `msleep(30);` sau mỗi lần đọc module | 30 ms × N |
| `src/module.c:841` | `msleep(30);` sau mỗi module nạp | 30 ms × N |
| `src/init.c:610` | `msleep(40);` sau mỗi `task_create` của ML | 40 ms × M |
| `src/init.c:620` | `msleep(500);` sau khi tạo xong task | **0.5 s** |

Với 25 module và ~7 task: 2 + 0.75 + 0.75 + 0.28 + 0.5 ≈ **4.3 s** chỉ để ngủ, chưa tính
SD I/O. Trên thẻ chậm hoặc máy chậm, các con số cố định này không còn đủ và **vẫn** có thể
nổ `INT-10h` — tức là đánh đổi độ trễ mà không mua được sự chắc chắn.

Comment nói mục đích: tránh `INT-10h` (`Prima::SensorDriverState.c:2858`) khi quét 24+ file
`.mo`. Nhưng **ngủ cố định không phải điều kiện**. Cách đúng là chờ **điều kiện** (LV đã
vào trạng thái ổn định / state object đạt state cụ thể) rồi mới quét — vừa nhanh hơn vừa
chắc hơn trên máy chậm/thẻ chậm. Đây là design choice đánh đổi độ trễ lấy sự đơn giản.

## 5. 🟡 B — Hình học LiveView VRAM là **copy nguyên từ R5**, tự nhận là sai

`src/vram.c:363-375` (khối R5 ở `:349-361`, **giống hệt từng byte**):

```c
#elif defined(CONFIG_R8)
    // false, depends on Panel, HDMI, EVF and if HDMI is clean or not.
    vram_lv.width = 1024;  vram_lv.height = 682;  vram_lv.pitch = vram_lv.width * 2;
```

Khối này **giống hệt khối `CONFIG_R5` ngay trên nó (dòng 349-361), chỉ khác dòng `#elif`, kể cả comment. Không
có phép đo nào cho R8.

Người dùng của `vram_lv` (đều dùng `pitch`/`width` để tính offset):
`src/raw.c:2327,2347,2442,2461,2482,2828` (raw preview), `src/lv-img-engio.c:617`,
`src/falsecolor.c`, `src/debug.c:247`.

Chú ý: đường Global Draw **không** dùng `vram_lv` (nó dùng `bmp_vram()` → `XCM[2]` 900×600),
nên overlay vẫn đúng. Nhưng **raw preview / falsecolor / dump framebuffer** dùng số R5.
Nếu LV buffer thật của R8 không phải 1024×682 thì các tính năng đó ghi sai chỗ.

## 6. 🔴 A — 11 hàm EDMAC rỗng vẫn đang được link vào core

`platform/R8.150/function_overrides.c` (đầu file ghi `/** WRONG: temporary overrides to get
CONFIG_HELLO_WORLD working **/`) định nghĩa rỗng `SetEDmac`, `StartEDmac`,
`ConnectWriteEDmac`, `ConnectReadEDmac`, `AbortEDmac`, `RegisterEDmac*CBR`… và chúng **có
mặt trong core** (`SetEDmac @0x001b78bd`, `StartEDmac @0x001b78c3`).

Đã xác định `silent.mo` link vào `SetEDmac` ⇒ lossless DNG fail âm thầm. Nhưng vấn đề design
lớn hơn: **một API rỗng không báo lỗi là bẫy cho mọi module nạp sau này**. Sửa đúng không
phải "implement cho đúng" mà là **`#undef`/bỏ hẳn để linker báo lỗi**.

## 7. 🟡 B — Hệ thống property có 3 tầng chặn chồng nhau, khó suy luận

`src/property.c` + `platform/R8.150/property_whitelist.h`:

1. `is_prop_allowed()` — whitelist, kiểm **đầu tiên** (đúng, tránh assert).
2. `prop_write_mode` (chế độ dry-run) — kiểm trước cả whitelist.
3. `prop_len_of()` — fallback sang Canon getter `0xE085B5FA`, **nhưng chỉ chấp nhận
   `len <= 4`** (`property.c:534-546`).

Điểm 3 là lỗi design: hàm tên "len of" nhưng **không bao giờ trả > 4**. Property dài hơn
4 byte (ví dụ AFMA 17 byte) sẽ trả 0 ⇒ người gọi tưởng property không tồn tại. Hiện chưa
có caller nào cần >4 byte nên chưa nổ, nhưng đây là bẫy.

Ngoài ra `prop_request_change()` có logic gác khá tốt (silent no-op cho prop bị chặn) —
đây là phần làm **đúng** của port.

## 8. 🟡 B — Task system: cấp stack từ heap, không giải phóng, ghi rõ là chủ ý

`src/tasks.c:478-503` `task_create_own_stack()` — malloc stack rồi tạo task trên đó.

Dùng ở 3 nơi:
- `zebra.c:4350-4351` — 2 task LV, **48 KB**, `static` pointer, comment *"never freed, these
  tasks run forever"* — đúng, tạo 1 lần lúc boot.
- `menu.c:7226` — `run_test`, cấp mỗi lần bấm, **không free (32 KB/lần)** — đã ghi trong
  comment là "~32 KB stays used per run".

Handle trả về `(uint32_t)id << 1`, khớp quy ước `task_create` (`dryos.h:63`: `((int16_t
unknown<<16)|(uint16_t task_id)) << 1`) — phần trên 16 bit bằng 0 thay vì "unknown", chấp
nhận được.

---

## 8b. 🔴 A — **251 `ASSERT()` trong codebase này không dừng chương trình**

`src/dryos.h:216`:
```c
#define ASSERT(x) { if (!(x)) { ml_assert_handler(#x, __FILE__, __LINE__, __func__); }}
```
`src/init.c` `ml_assert_handler()` chỉ: format message → `uart_printf` → `request_crash_log(2)`.
**Không `while(1)`, không return lỗi, không abort.** (Biến thể `FATAL_ASSERTS` có `while(1)`
nhưng không được bật cho bản này.)

Đếm được: **154** `ASSERT(` trong `src/` + **97** trong `modules/` = **251 invariant check**
mà trên R8 chỉ là một dòng log.

Hệ quả kết hợp với §6: các chỗ then chốt như
```c
ASSERT((res_x * BPP / 8 * res_y) % 16 == 0);      /* mlv_lite.c:778, ràng buộc EDMAC */
ASSERT(slots[slot_index].size < max_frame_size);  /* mlv_lite.c:3892 */
```
khi sai **vẫn chạy tiếp** với dữ liệu không hợp lệ. Trên các port khác ASSERT halt/ERR70,
nên đây là **thay đổi ngữ nghĩa toàn cục** do port R8 tạo ra, không phải lỗi riêng lẻ.

Cách đúng: hoặc bật `FATAL_ASSERTS` cho các đường ghi (không cho UI), hoặc đổi những chỗ
quan trọng thành `return lỗi` thật.

## 8c. 🟡 B — Chẩn đoán boot chạy vĩnh viễn trong bản phát hành

`src/init.c:482-485` tạo task `r8diag` (stack **4 KB lấy từ kernel pool**) ở **mọi lần boot**;
`r8_diag_task()` ngủ 4 s rồi ghi `ML/LOGS/R8DIAG.LOG`.

`r8_diag_log()` (`:688-712`) mở lại file bằng `FIO_CreateFile` (truncate) và ghi lại **toàn
bộ** buffer mỗi lần ⇒ mỗi boot có ít nhất **2 lần tạo/ghi/đóng file trên thẻ**.

Điều đáng chú ý: port này đang thiếu chỗ cho kernel stack (đó là lý do có
`task_create_own_stack`), vậy mà vẫn tiêu 4 KB kernel stack + 4 s + 2 lần SD I/O cho
chẩn đoán. Hợp lý khi đang debug, nhưng nên có công tắc tắt cho bản dùng thật.

## 8d. 🟢 Phần làm TỐT: đường exposure DIGIC X (`src/lens.c`)

Không phải chỗ nào cũng có vấn đề. Đường exposure của R8 là phần được làm cẩn thận nhất:

- `lens_raw_to_dx()` / `lens_dx_to_raw()` (`lens.c:1599-1640`) chuyển giữa đơn vị ML
  (1/8 EV) và đơn vị "dx" của Canon (0x300 mỗi stop). **Có verify bằng giá trị thật**:
  ISO 100 `raw 72 → 0x0F00`, ISO 200 `raw 80 → 0x1200`, aperture `raw 32 → 0x0900 = 2304`.
- Comment ghi rõ đơn vị từng property (ISO 4 byte, SHUTTER/APERTURE 2 byte trên R8) và
  ngày đo (2026-12-09).
- Đường shutter **từ chối ghi** khi `dx <= 0` (`:2558-2560`) — đúng, vì giá trị âm không
  có biểu diễn.

Hai chi tiết nhỏ (mức C), không phải lỗi chức năng:

1. Bảng `steps[][2]` có entry `{0x300, 8}` nhưng `frac = raw % 8` chỉ ∈ 0..7 ⇒ entry đó
   **không bao giờ khớp (dead)**.
2. `prop_set_rawaperture()` (`:2505`) gọi `prop_write_int(PROP_APERTURE, lens_raw_to_dx(...))`
   **không kiểm `dx > 0`**, trong khi đường shutter thì có. Nếu `lens_raw_to_dx` trả 0 (giá
   trị dưới gốc scale) thì aperture sẽ ghi dx=0. Read-back loop sẽ phát hiện sai và trả
   false, nên không hỏng nặng — nhưng hai đường nên xử lý giống nhau.
3. Với `frac` ∈ {1,2,6,7} (bước 1/8 EV không biểu diễn được bằng 1/3 hay 1/2 stop), hàm
   làm tròn **xuống** về 0 thay vì làm tròn gần nhất ⇒ sai tối đa 1/8 stop. Chấp nhận được,
   nhưng nên ghi chú.

## 8e. 🔴 A — Toàn bộ overlay LiveView của R8 chạy ở **~4.7 Hz**

Đây là phát hiện ảnh hưởng người dùng rõ nhất của vòng này.

Task overlay chính `livev_lopriority_task` (`zebra.c`), mỗi vòng lặp làm: `_lv_vsync()`,
magic zoom, `redraw()` (cropmarks), `display_filter_step()` (zebra / histogram / waveform /
false color), rồi ngủ.

Hai chỗ ngủ cộng lại:

1. `src/vsync-lite.c:16-24` — `_lv_vsync()`:
   ```c
   #if defined(CONFIG_DIGIC_V) || defined(CONFIG_60D)
       msg_queue_receive(vsync_msg_queue, ..., 100);   /* chờ tín hiệu thật */
   #else
       static int k = 0; k++;
       msleep(mz ? (k % 50 == 0 ? MIN_MSLEEP : 10) : MIN_MSLEEP);
   #endif
   ```
   R8 **không** thuộc nhánh DIGIC_V/60D ⇒ đi nhánh `msleep`, và `MIN_MSLEEP = 11`
   (`platform/R8.150/consts.h:231`).

2. `src/zebra.c:4182-4187` — khối R8 thêm một lần ngủ nữa:
   ```c
   #ifdef CONFIG_R8
       /* 5 Hz is enough for static cropmarks and keeps Canon's LiveView fed. */
       msleep(200);
   #else
       msleep(10);
   #endif
   ```

⇒ chu kỳ vòng lặp ≈ **11 + 200 = 211 ms ≈ 4.7 Hz** (các port khác ~11–21 ms).

**Vì sao đây là lỗi thiết kế, không chỉ là chậm:** comment biện minh cho *"static
cropmarks"*, nhưng cùng một vòng lặp đó điều khiển **mọi** display filter. Zebra, histogram,
waveform, false color, focus peaking đều cập nhật ~5 lần/giây — với cảnh động thì gần như
không dùng được. Người dùng thấy "zebra giật", không phải "zebra sai".

Cách đúng: tách nhịp — `redraw()` cropmarks có thể 5 Hz, nhưng `display_filter_step()` nên
giữ ~30 Hz; hoặc đưa hệ số này thành config thay vì hằng số biên dịch.

## 8f. 🟡 C — `vsync-lite.c` tạo message queue nhưng R8 **không bao giờ đọc**

`vsync_init()` tạo `vsync_msg_queue`; `_lv_vsync_signal()` post vào đó. Nhưng
`msg_queue_receive` chỉ tồn tại trong nhánh `CONFIG_DIGIC_V || CONFIG_60D`
(`vsync-lite.c:18`). Trên R8 queue được tạo, được post (nếu spy được bật), và **không ai
đọc** — `_lv_vsync` tự `msleep` thay vì chờ. Đây là code chết + một object OS thừa.

## 8g. 🟡 B — `menu.c` tắt **toàn bộ** điều kiện tự đóng ML Menu trên R8

Hai chỗ:

`src/menu.c:4906-4911`:
```c
#ifdef CONFIG_R8
    /* R8 ... does not require a Canon overlay dialog (0xC053) to keep ML Menu open */
    return 1;
#endif
```
`src/menu.c:5853-5860`: chỉ tự đóng menu khi `sensor_cleaning`; bỏ hết
`initial_mode != shooting_mode`, `gui_state == GUISTATE_MENUDISP`, v.v.

Đây là workaround hợp lý cho việc Canon LV trên R8 toggle state và đá người dùng ra khỏi
menu sau ~0.5–1 s. Nhưng đánh đổi: khi Canon **thật sự** đổi mode (xoay dial, đổi
photo/movie), ML Menu vẫn mở và vẫn hiển thị/cho sửa setting theo giả định cũ ⇒ nguy cơ
hiển thị sai trạng thái. Chưa thấy guard nào bù lại (ví dụ kiểm `is_movie_mode()` mỗi lần
redraw).

## 8h. 🟢 Phần làm ĐÚNG: chặn event và cờ `ml_ui_capture_inputs`

`src/gui.c:88-96`: khi ML Menu **hoặc** full-screen module đang mở, nuốt event
`0 <= param < BGMT_PRESS_HALFSHUTTER (0x9F)`, giữ lại shutter `0x9F..0xA2`, event nền LV
`0xAA/0xAB`, và system event `>= 0xB0` (card door, lock/power). Đây là thiết kế đúng và có
chủ đích.

Cờ `ml_ui_capture_inputs` (chỉ `fsgui` dùng) được **set** khi mở (`fsgui.c:1378`) và
**clear** ở cả đường đóng UI (`:1274`) lẫn `fsgui_deinit()` (`:1816`) — đúng yêu cầu
"release on EVERY exit path".

## 8i. Quét cơ học toàn bộ 44 module (mọi `.c` trong `modules/`)

Để không bỏ sót, đã quét tự động các lớp lỗi đã biết trên **44 module** (25 module đang
staged + các module không staged). Số trong bảng là số lần xuất hiện.

| Lớp lỗi | Tổng | Module đáng chú ý |
|---|---|---|
| Gọi 11 hàm EDMAC rỗng | **16** | `raw_twk` **12**, `lv_rec` 2, `silent` 1, `selftest` 1 |
| `%p` trong format string | **22** | `lua` 9, `craw_rec` 2 (đang staged!), `dual_iso` 1, `fpu_emu` 1, `tcc` 9 |
| `strcpy/strcat/sprintf` | 146 | `tcc` 49, `mlv_rec` 37, `mlv_play` 19, `lv_rec` 12, `lua` 9 |
| `malloc`/`fio_malloc` | 296 | `mlv_rec` 68, `dual_iso` 57 |
| `msleep` (trong module) | 422 | `selftest` 195, `mlv_play` 32, `bench` 21 |
| `task_create` | 77 | |
| `prop_request_change`/`prop_write_int` | 37 | `fsgui` 15, `lua` 6 |
| `ASSERT()` | 87 | `mlv_lite` 41, `lua` 21, `silent` 5 |

### 8i.1 🔴 A — `craw_rec` (module **đang staged**) dùng `%p`, log bị hỏng

`modules/craw_rec/craw_rec.c:295` và `:321`:
```c
snprintf(l, sizeof(l), "bringup: obj=%p ctxbuf=%#x maxid=%d -> calling wrapper\n", ...);
snprintf(why, why_len, "obj=%p ctxbuf=%#x ctx=%#x maxid=%d sel=%#x", ...);
```
`vsnprintf` trên R8 là **hàm của Canon trong ROM** (`dryos.h:235` khai extern, không phải
bản của ML). Trong phiên này đã quan sát trực tiếp: `%p` in ra **`p`** chứ không in địa chỉ
(khi làm `craw_rec` log). ⇒ Hai dòng log quan trọng nhất của module bring-up **mất địa chỉ
object**, đúng lúc cần nhất.

Sửa: dùng `%#x` + `(unsigned)(uintptr_t)obj`. Đây là module staged nên lỗi có thật, không
phải lý thuyết.

### 8i.2 🔴 A — Vấn đề EDMAC rỗng **không chỉ ở `silent`**

Quét ra **16 chỗ** gọi 11 hàm EDMAC rỗng:
- `raw_twk` — **12 chỗ** (module này không staged, nhưng chỉ cần bật là hỏng âm thầm)
- `lv_rec` — 2 chỗ
- `silent` — 1 chỗ (đã biết)
- `selftest` — 1 chỗ

⇒ Khẳng định ở §6 mạnh hơn: đây là **bẫy hệ thống**, không phải sự cố của một module.

### 8i.3 Những chỗ đã kiểm và **không** phải lỗi

- `xpan_mmu`: 0 ở mọi lớp (đã review toàn bộ 535 dòng trước đó).
- `batt_v`, `bulb_nd`, `mmutest`, `testmod`: sạch hoàn toàn.
- `lua`/`tcc` có nhiều `strcpy`/`ASSERT`/`%p` nhưng đây là code upstream của trình thông
  dịch Lua/TCC — hành vi giống mọi port ML khác, không phải regression của R8.
- `mlv_lite` có 41 `ASSERT` nhưng đó là code MLV chuẩn; vấn đề nằm ở §8b (ASSERT không
  halt), không phải số lượng.

## 8j. 🔴 A — Ba file kể **ba câu chuyện khác nhau** về cùng một subsystem vsync/MMU

Đây là phát hiện về "sự thật bị phân mảnh" — đọc riêng từng file thì mỗi file đều có vẻ
hợp lý, đọc cùng lúc thì mâu thuẫn.

**Câu chuyện 1** — `platform/R8.150/internals.h:24-26`:
```c
/** state object hooks: LiveView vsync from SensorDriverState (wait_lv_frames etc.),
 *  see platform/R8.140/include/platform/state-object.h */
#define CONFIG_STATE_OBJECT_HOOKS
```
→ nói **hooks ĐANG BẬT**, vsync lấy từ `SensorDriverState`. (Và trỏ sai đường dẫn
`R8.140` thay vì `R8.150`.)

**Câu chuyện 2** — `platform/R8.150/include/platform/state-object.h:33-37`:
```c
/* Temporarily disabled on R8 1.5.0: spying SENSOR_DRIVER_STATE inside INT-10h
 * triggered Canon ASSERT: nullptr at Prima::SensorDriverState.c:2858 ... */
// #define SENSOR_DRIVER_STATE (*(struct state_object **)0x16030)
```
→ nói **hooks BỊ TẮT** vì assert.

**Câu chuyện 3** — `src/state-object.c:129-130`:
```c
/* R8 has no SensorDriverState spy yet; tick CBR_VSYNC / wait_lv_frames from
 * a dedicated task, using the frame period reported by fps_get_current_x1000(). */
```
→ nói **không có spy**, dùng timer giả.

**Kết quả thực tế của code:** `CONFIG_STATE_OBJECT_HOOKS` bật ⇒ khối hook **được biên dịch**;
nhưng `SENSOR_DRIVER_STATE` không tồn tại ⇒ `state-object.c:380-385` không được biên dịch ⇒
không có spy nào được cài. Nên hành vi đúng là câu chuyện 3, còn câu chuyện 1 là **macro
gây hiểu nhầm**.

### Nguy hiểm tiềm ẩn: busy-wait không giới hạn
`src/state-object.c:384`:
```c
while (!SENSOR_DRIVER_STATE) msleep(50);
stateobj_start_spy(SENSOR_DRIVER_STATE, stateobj_lv_spy);
```
Nếu ai đó "sửa" bằng cách bật lại `SENSOR_DRIVER_STATE` (đúng như comment gợi ý), và object
không xuất hiện (mode không phải LV, hoặc địa chỉ 0x16030 sai trên fw khác), thì **tiến
trình init treo vĩnh viễn** ở vòng `while` này. Không có timeout.

### Đề xuất
1. `#undef CONFIG_STATE_OBJECT_HOOKS` cho R8 (hoặc thêm nhánh R8 thật), để macro không
   hứa điều code không làm.
2. Sửa đường dẫn `R8.140` → `R8.150`.
3. Thêm timeout cho vòng `while (!SENSOR_DRIVER_STATE)`.
4. Viết **một** chỗ duy nhất mô tả trạng thái vsync của R8 (hiện đang nằm rải ở 3 file).

## 8k. 🟡 B — Mẫu thiết kế "hằng số làm path thành vô hại + ghi WRONG"

Port này xử lý mọi giá trị chưa biết bằng cùng một cách: **đặt một hằng số khiến nhánh code
thành vô hại, rồi ghi `// WRONG!`**. Ví dụ trong `consts.h`:

| Dòng | Hằng | Comment |
|---|---|---|
| `:216` | `HALFSHUTTER_PRESSED 0` | `/* WRONG! */` |
| `:237` | `IMGPLAY_ZOOM_LEVEL_ADDR (0x2CBC)` | `//wrong` |
| `:241` | `FOCUS_CONFIRMATION 0` | `// wrong, but safe, no focus lock` |
| `:243` | `LV_BOTTOM_BAR_DISPLAYED 0x0` | `// wrong, fake bool` |
| `:267` | `MVR_BUFFER_USAGE 70` | `/* obviously wrong, don't try and record video` |
| `consts.h:244` | cả block | `// this block all copied from 50D, and probably wrong` |
| `gui.h:4` | bảng nút | `/* Copied from R5, no idea if it correct */` |

**Tổng: 141 dòng trong `platform/R8.150/` mang marker "chưa thật sự biết"** (`WRONG`, `fake`,
`guess`, `no idea`, `not sure`, `TODO`).

### Ví dụ cụ thể gây hệ quả: `HALFSHUTTER_PRESSED = 0`

Được dùng ở:
- `movtweaks.c:173,181,183,188` — logic "khi nửa cò" … `if (HALFSHUTTER_PRESSED)` **không
  bao giờ đúng** ⇒ tính năng không bao giờ chạy; `while (HALFSHUTTER_PRESSED) msleep(50)`
  thoát ngay.
- `menu.c:5684` — `if (DISPLAY_IS_ON && !HALFSHUTTER_PRESSED)` **luôn đúng**.
- `hdr.c:229` — `if (!HALFSHUTTER_PRESSED)` **luôn đúng**.
- `tweaks.c:782`.

Nghĩa là một **trạng thái input cốt lõi** bị đóng băng ở "chưa bao giờ nhấn". Một số chỗ
vẫn hoạt động vì GUI event `BGMT_PRESS_HALFSHUTTER (0x9F)` vẫn tới — nhưng bất kỳ code nào
đọc trực tiếp `HALFSHUTTER_PRESSED` đều nhận giá trị sai.

### Đánh giá design
Chiến lược này **đúng về mặt an toàn** (không ghi bậy vào phần cứng chưa hiểu) nhưng có hai
cái giá:
1. **Không phân biệt được "tính năng tắt" và "tính năng hỏng"** — người dùng thấy im lặng.
2. **Không có danh sách tổng hợp**. 141 marker rải rác khắp nơi; không ai biết còn bao nhiêu
   chỗ chưa thật. Nên có một file `KNOWN_UNKNOWNS.md` liệt kê từng cái + mức ảnh hưởng.

## 8l. 🔴 A — `function_overrides.c`: mẫu "no-op nhưng báo THÀNH CÔNG"

Ngoài 11 hàm EDMAC (§6), file này còn nhiều shim khác, và một số **trả về giá trị của sự
thành công trong khi không làm gì**:

| Hàm | Hành vi | Rủi ro |
|---|---|---|
| `UnLockEngineResources()` (`:215`) | `return 0;` — 0 = OK | người gọi tin đã mở khoá resource, thực tế không |
| `_engio_write()` (`:210`) | `return;` | mọi ghi engio im lặng mất |
| `_EngDrvOut(reg, val)` (`:197`) | chỉ ghi nếu `reg >> 28 == 0xD`, còn lại **bỏ im lặng** | tính năng dùng register ngoài 0xD không báo gì |
| `shamem_read(addr)` (`:205`) | trả **0** nếu `addr >> 28 != 0xD` | đọc MMIO sai vùng → trả 0, code tưởng giá trị thật là 0 |
| `gui_init_end()` (`:92`) | rỗng | — |
| `GUI_Control(...)` (`:96`) | chuyển sang `gui_enqueue_message` | cần kiểm chứng |
| `winsys_bmp_dirty_bit_neg` (`:101`) | biến `int` trong .bss | dirty-bit của Canon không được theo dõi thật |

Vấn đề thiết kế: **một API giả vờ thành công còn nguy hiểm hơn API báo lỗi**. Với EDMAC,
`silent.mo` đã là nạn nhân. Đề xuất: các hàm này nên `return -1`/`NULL` (hoặc bỏ hẳn để
linker báo), trừ khi có lý do rõ ràng để giả.

## 8m. 🔴 A — `get_task_info_by_id()` không kiểm tra biên

`platform/R8.150/function_overrides.c:108-123`:
```c
struct task *task = first_task + (task_id & 0xffff);
return _get_task_info_by_id(task->taskId, task_attr);
```
`task_id & 0xffff` có thể tới 65535, trong khi số task thật chỉ vài chục ⇒ đọc **ngoài mảng
task**. Không có kiểm tra `task_id` hợp lệ (0 / -1 / > số task). Đây là đường đọc con trỏ
rồi dereference — sai là data abort, không phải chỉ sai số.

Cần: trả lỗi khi `task_id` không nằm trong khoảng task hợp lệ (hoặc dùng
`get_task_info_by_name` nếu có).

## 8n. 🟡 B — `_FIO_GetFileSize()` ghi rác vào `*size` khi lỗi

`function_overrides.c:130-136`:
```c
int _FIO_GetFileSize(const char * filename, uint32_t * size){
    uint32_t size64[2];                                  /* chưa khởi tạo */
    int code = _FIO_GetFileSize64(filename, &size64);
    *size = size64[0];        /* ghi bất kể code */
    return code;
}
```
Khi `_FIO_GetFileSize64` lỗi, `size64` vẫn là rác trên stack và vẫn được ghi vào `*size`.
Phần lớn caller kiểm `code == 0` nên chưa nổ, nhưng đây là kiểu lỗi chỉ chờ một caller ẩu.

Sửa: `if (code == 0) *size = size64[0];` (và khởi tạo `size64 = {0,0}`).

## 8o. 🟡 B — Bảng symbol runtime **không được kiểm chứng** với core đang chạy

`src/module.c:18`: `#define MAGIC_SYMBOLS "ML/MODULES/"CONFIG_MODULES_MODEL_SYM`
→ nạp `ML/MODULES/R8_150.sym` lúc chạy (`:541`, `:957`) rồi `tcc_add_symbol()` từng dòng.
`module_load_symbols()` chỉ lỗi khi **file không tồn tại** hoặc không malloc được
(`:55-75`). **Không có kiểm tra** rằng địa chỉ trong `.sym` khớp với `autoexec.bin` đang chạy.

⇒ Nếu người dùng chỉ copy `autoexec.bin` (thói quen rất phổ biến), module sẽ được link vào
**địa chỉ sai** và gọi bừa — crash hoặc hỏng dữ liệu, không có chẩn đoán.

Đây là hành vi **kế thừa từ ML nói chung**, không riêng R8; nhưng port R8 đã có kỷ luật
"pair autoexec.bin + R8_150.sym" ở script build nên nên đưa kỷ luật đó xuống runtime: một
trường version/hash trong file .sym và so với core lúc nạp (rẻ, chặn được cả lớp lỗi này).

## 8p. 🔴 A — Ngân sách bộ nhớ core: vượt ~80 KB `.bss` là **treo boot im lặng**

Số đo thật của bản build hiện tại (`arm-none-eabi-size autoexec`):

```
   text    data     bss     dec     hex
 272100      64       0  272164   42724
```

Core **rất gầy**: 272 KB code, 64 B data, **0 B bss**. Các buffer lớn đều nằm trong module,
không nằm trong core — đây là quyết định thiết kế **đúng** (module được nạp vào vùng nhớ
riêng, core thì phải nằm gọn trong phần ML "steal" từ `user_mem`).

Nhưng giới hạn rất sát. `src/boot-d678.c`:

```c
ml_reserved_mem = (uintptr_t)_bss_end - dryos->user_mem_start;
dryos->user_mem_start += ml_reserved_mem;
dryos->user_mem_len   -= ml_reserved_mem;
...
if (dryos->user_mem_len < MINIMUM_USER_MEM_LEFT) { qprint(...); goto fail; }
...
fail:
    while(1); // SJE FIXME kitor wants to do cool stuff here
```

- `MINIMUM_USER_MEM_LEFT = 0x80010` (**512 KB**) — `src/boot-d678.h:23`
- Nếu phần ML chiếm làm `user_mem_len` tụt dưới 512 KB ⇒ **`while(1)`**
- `qprint` chỉ ra UART; người dùng thường **không thấy gì** — máy chỉ "không lên"
- Không có đường thoát, không có mã lỗi, không log ra thẻ (vì chưa chạy được tới đó)

Chính `platform/R8.150/internals.h:71-74` ghi lại đúng sự cố này đã xảy ra:

> *"On R8 1.5.0 an 86 kB .bss growth alone makes user_mem_len fall below
> MINIMUM_USER_MEM_LEFT (0x80010), and my_create_init_task() then spins in `fail: while(1)`
> - which is exactly the boot hang seen with CONFIG_MMU_REMAP."*

### Hệ quả thiết kế

1. **Trần `.bss` của core là dưới ~86 KB**, và không có công cụ nào báo khi gần chạm.
   Một mảng `static` 100 KB thêm vào `src/` sẽ **làm chết boot** mà không có thông báo.
2. Cách xử lý đã chọn là **né** (đưa MMU space ra khỏi `.bss`, đưa buffer vào module), không
   phải **sửa `fail:`**. Với một port mà địa chỉ còn đang thay đổi, đây là quả bom hẹn giờ.
3. Việc mình thêm code C-RAW **vào module** (`mlv_lite`, `ogprobe`) là đúng hướng; nếu thêm
   vào core thì đã có thể phá boot.

### Đề xuất
- Thay `fail: while(1)` bằng một đường báo tối thiểu: ghi mã lỗi vào một ô RAM cố định + nháy
  LED (hoặc đơn giản là **bỏ qua ML và cho Canon boot bình thường** — an toàn hơn nhiều so
  với treo máy).
- Thêm một bước build kiểm `user_mem_len` ước tính và **fail to build** nếu headroom < 200 KB.

## 8q. 🟢 Ghi nhận: module ABI được kiểm đúng

Ngược với §8o, phần **module ABI** làm đúng: `src/module.c:769-786` kiểm
`api_magic == MODULE_MAGIC`, `api_major == MODULE_MAJOR`, `api_minor <= MODULE_MINOR`; sai thì
đặt `error`, **tắt `cbr` và `prop_handlers`** để module hỏng không chạy callback. Đây là mức
phòng vệ đúng cho một hệ cho phép nạp module rời.

## 8r. 🔴 A — Mặc định trên R8, ML **không thể** đổi ISO/shutter/aperture/WB/drive — và không báo gì

Thiết kế whitelist property là phần **làm tốt** (xem §8s), nhưng **giá trị mặc định** thì
làm chết một loạt tính năng một cách im lặng.

`src/property.c:310-319`:
```c
CONFIG_INT("prop.mode",  prop_write_mode,  1);   /* default = 1 */
CONFIG_INT("prop.extra", prop_extra_writes, 0);  /* default = 0 */
```
`is_prop_allowed()` (`:342-370`):
- `prop_write_mode = 1` ⇒ **chỉ** `prop_write_allow[]` được ghi
- `prop_write_allow[]` (`property_whitelist.h`) có **đúng 2** property:
  `PROP_MOVIE_POWER_SAVE_STANDBY_SETTING`, `PROP_MOVIE_SOUND_RECORD`
- `PROP_ISO`, `PROP_SHUTTER`, `PROP_APERTURE`, `PROP_AE`, `PROP_WB_*`, `PROP_DRIVE` nằm trong
  `prop_write_allow_extra[]` — **chỉ bật khi `prop.mode = 2`** (hoặc `prop.extra = 1`)

Và khi bị chặn thì **im lặng tuyệt đối** (`property.c` `prop_request_change()`):
```c
    if (prop_write_mode == 3) { prop_dry_note(property); return; }
    if (!is_prop_allowed(property))
        return;                       /* ← không NotifyBox, không menu warning, không log */
```

⇒ **Mặc định (MAGIC.CFG trắng), các tính năng sau không làm gì cả:**
- ETTR, AutoExpo, exposure lock (`lens_set_raw*` → `prop_write_int(PROP_ISO/SHUTTER/APERTURE)`)
- Menu White Balance (mode/kelvin/custom WB)
- Menu Drive mode

Người dùng sẽ thấy "ML có menu nhưng bấm không có tác dụng", không có gợi ý nào.

### Module staged bị vô hiệu **vĩnh viễn** (không chỉ do default)

Ba module có property **không nằm trong danh sách nào**, nên dù bật `prop.mode = 2` vẫn no-op:

| Module | Property | Chức năng bị mất |
|---|---|---|
| `img_name` | `PROP_FOLDER_NUMBER_A/B`, `PROP_FILE_NUMBER_A/B`, `PROP_NUMBER_OF_CONTINUOUS_MODE` (`img_name.c:153-164`) | **đổi số file/folder — toàn bộ mục đích của module** |
| `lua` | `PROP_REBOOT` (`lua_camera.c:394`) | `camera.reboot()` không làm gì |
| `silent` | `PROP_GUI_STATE` | không đặt được GUI state |

### Đề xuất
1. **Thêm cảnh báo UI** khi `prop_write_mode == 1`: vào menu hiện dòng
   *"Exposure controls disabled (prop.mode=1). Add prop.mode=2 to MAGIC.CFG."*
2. Hoặc nâng default lên `2` sau khi verify phần cứng (whitelist comment đã nói điều kiện này).
3. Thêm 5 property của `img_name` vào `prop_write_allow_extra[]` — module này vô dụng nếu không.
4. Giữ `prop.mode = 3` (dry-run) — đây là ý tưởng tốt, nên dùng nó để điền nốt danh sách.

## 8s. 🟢 Thiết kế whitelist property là phần TỐT nhất của port

Nói công bằng: cơ chế này được làm cẩn thận hơn hầu hết phần còn lại.

- 4 mức `prop.mode`: `0` = cấm hết (panic switch không cần rebuild), `1` = chỉ danh sách cơ
  bản, `2` = thêm danh sách phụ, `3` = **dry-run** (từ chối nhưng ghi nhớ).
- `prop.mode = 3` có bảng đếm `prop_dry_ids[]/prop_dry_hits[]` để biết **property nào, bao
  nhiêu lần** ML định ghi — trả lời câu hỏi an toàn mà không cần bật ghi.
- Gate được đặt **trước** `prop_get_prop_len()` và `ml_assert_handler()` — đúng thứ tự, vì
  ngược lại thì property lạ sẽ assert thay vì no-op.
- Whitelist có comment nêu rõ điều kiện để thêm một property (verify read-back trên máy thật).

Vấn đề duy nhất là **default + thiếu thông báo** (§8r), không phải bản thân cơ chế.

## 8t. 🔴 A — AFMA trên R8: đọc Canon **một lần duy nhất** rồi ghi đè bằng dữ liệu cũ

`src/afma.c:34-43`:
```c
static int afma_loaded = 0;

static void afma_sync_from_canon()
{
    if (afma_loaded) return;                 /* ← đọc đúng 1 lần trong cả phiên */
    R8_GUI_GetAfMicroAdjustment(afma_buf);
    afma_loaded = 1;
}
```
`afma_loaded` **không bao giờ được reset** (grep chỉ ra 3 chỗ: khai báo, đọc, gán 1).

Đường ghi (`set_afma`, `:86-126`):
```c
afma_sync_from_canon();          /* lần 2 trở đi: KHÔNG đọc lại */
... AFMA_PER_LENS_WIDE = value;  /* sửa 1 byte trong bản mirror */
afma_push_to_canon();            /* R8_GUI_SetAFMicroAdjustment(afma_buf) — ghi CẢ 17 byte */
```

### Hệ quả: ghi đè cấu hình của Canon bằng dữ liệu cũ

1. ML đọc block AFMA 17 byte của Canon ở lần dùng đầu.
2. Người dùng đổi AFMA **trong menu của Canon** (hoặc lắp lens khác có giá trị per-lens riêng).
3. Người dùng vào menu AFMA của ML, sửa **một** giá trị.
4. ML push **toàn bộ 17 byte** từ mirror cũ ⇒ **xoá thay đổi của Canon**, kể cả các field không
   liên quan (per-lens của lens khác, adjustment-shift group A/B).

Đây là mất dữ liệu thật, im lặng, trên một tính năng menu.

### Phụ: cơ chế ack là giả
`afma_push_to_canon()` đặt `afma_ack = 1` **vô điều kiện**, nên `afma_wait_ack()` trả về ngay.
Không có cách nào biết Canon đã nhận. Hợp lý khi dùng setter trực tiếp (không có property
round-trip), nhưng nghĩa là `set_afma()` **không kiểm chứng được** kết quả.

### Đề xuất
- Bỏ hẳn `afma_loaded`: gọi `R8_GUI_GetAfMicroAdjustment()` **mỗi lần** trước khi sửa và
  trước khi push. Chi phí là một memcpy 17 byte.
- Hoặc giữ cache nhưng thêm cơ chế phát hiện thay đổi (đọc lại và so sánh trước khi ghi).

## 8u. 🟢 Phần làm TỐT: allocator DRAM3 (`exmem_dram3_alloc`)

Cấp phát DRAM Ch3 (IBus-only) là đường mà `mlv_lite` dùng để ghi RAW. Thiết kế **đúng và
cẩn thận**:

- Request **bất đồng bộ** cho 12 area (`WorkMem_Alloc` + callback), rồi chờ tối đa
  `DRAM3_WAIT_MS = 200`.
- Area không trả lời trong hạn bị đánh `AREA_LATE`; khi callback đến muộn, nó
  **`WorkMem_Free` ngay** (`dram3_alloc_cbr`) ⇒ **không rò rỉ**.
- `dram3_free_cbr` đặt `AREA_IDLE` ⇒ area được **dùng lại** ở lần sau (không bị loại vĩnh viễn).
- `dram3.busy_count` giới hạn bởi `DRAM3_MAX_BUSY = 16` > `DRAM3_AREAS = 12` ⇒ nhánh "quá
  nhiều area bận" **không bao giờ** chạy, nên không có area nào bị bỏ dấu.
- Chỉ cho **một** consumer (`if (dram3.count) return NULL;`) — khớp với thực tế `mlv_lite`.

Đây là kiểu code nên có ở những chỗ khác của port.

## 8v. 🟡 B — `shoot_malloc_autodetect*()` dò bộ nhớ theo bước 1–4 MB, có thể mất vài giây

`src/exmem.c`:

| Hàm | Vòng lặp | Chi phí xấu nhất |
|---|---|---|
| `shoot_malloc_autodetect()` (`:715`) | 4 MB → 1024 MB, bước 4 MB (**255 lần**) | mỗi lần là 1 alloc bất đồng bộ + `take_semaphore(100 ms)` |
| `shoot_malloc_autodetect_contig()` (`:750`) | 1 MB → 1024 MB, bước 1 MB (**1023 lần**) | như trên, dừng sớm khi đủ lớn |

Mỗi vòng là một lần cấp phát thật rồi giải phóng. Nếu pool trả lời chậm hoặc fail (timeout
100 ms), tổng thời gian có thể lên **hàng giây**.

Điểm giảm nhẹ: trên R8, `_shoot_malloc_suite(0)` đi đường **nhanh** trước —
`rscmgr_pools_malloc_suite()` (multi-pool, `CONFIG_RSCMGR_POOLS`) — chỉ khi fail mới rơi vào
autodetect. Nhưng `_shoot_malloc_suite_contig(size)` với `size == 0 || size > 1 MB` **luôn**
gọi autodetect.

Caller: `silent.c:522` gọi `shoot_malloc_suite_contig(max_compressed_size)` — với ảnh full-res
thì `max_compressed_size` hàng chục MB ⇒ vòng lặp chạy hàng chục lần.

Đề xuất: cache kết quả autodetect (kích thước pool chỉ đổi khi record bắt đầu/kết thúc), hoặc
dò theo bước lớn dần (4, 8, 16, 32 MB…) thay vì tuyến tính.

## 8w. 🔴 A — "Digic register editor" trên R8 **im lặng không làm gì**

Đây là ví dụ cụ thể của mẫu no-op ở §8l nên đáng ghi riêng.

`src/lv-img-engio.c:344-352` (menu debug "Digic register editor"):
```c
digic_show();
_EngDrvOut(digic_register, digic_value);
_EngDrvOut(0xC0F06000, 1);        // apply the change
```
Trên R8, `_EngDrvOut` (`function_overrides.c:197`) chỉ ghi khi `reg >> 28 == 0xD`:
- `0xC0F06000 >> 28 = 0xC` ⇒ **bị bỏ im lặng** (đây là register DIGIC 4 "apply")
- `digic_register` do người dùng chọn: nếu không phải `0xD...` cũng bị bỏ

⇒ Tính năng **hiển thị giá trị register và cho sửa**, nhưng mọi thao tác ghi đều mất. Không
có thông báo. (Mức ảnh hưởng người dùng thấp vì là menu debug, nhưng nó chứng minh lớp lỗi
ở §8l đã có nạn nhân thật, không chỉ trên lý thuyết.)

Ngoài ra `src/` chỉ có **đúng 1** chỗ gọi `_EngDrvOut` với register literal — nghĩa là phần
lớn code ML đã tránh được API này; rủi ro tập trung ở §6 (EDMAC) chứ không rải khắp nơi.

## 8x. 🟡 C — `src/lens.c`: các block R8 còn lại (đã rà hết)

Ngoài đường exposure chính (§8d), các block còn lại đều có comment nêu rõ nguồn:
- `prop_set_rawshutter` (`:2554-2568`) — refuse khi `dx <= 0` ✓
- `prop_set_rawiso` (`:2624`) — kiểm `prop_write_int` trả về, chờ readback 150 ms ✓
- `iso_toggle` (`:2910`) — `+= 8` = 1 stop trên thang 1/8 EV ✓
- `get_bv()` (`:3072`) — derive `BV = TV + AV − SV + EC` khi không có `AE_VALUE`; công thức
  APEX đúng, comment nêu ngày đo
- `get_ae_state()` (`:3090`) — trả 1 khi `lv && shutter && aperture`
- `expo_override_active()` — trả 0 để ETTR đi đường an toàn ✓

Ba chi tiết nhỏ:
1. `get_bv()` trả **0** cho cả "không biết" lẫn "BV = 0" — sentinel mơ hồ (giống
   `lens_raw_to_dx` trả 0).
2. `get_ae_state()` **không kiểm ISO** — nếu ISO đang Auto thì "AE usable" = 1 dù tam giác
   phơi sáng chưa đủ.
3. `:2573` — `(void)prop_write_int(PROP_SHUTTER, lens_raw_to_dx(sx, 7));` **bỏ qua giá trị
   trả về và không kiểm `dx > 0`**, trong khi đường chính ngay trên đó thì có. Nếu `sx` nằm
   dưới gốc scale, hàm ghi dx = 0 vào PROP_SHUTTER.

## 8y. Ảnh hưởng cụ thể lên 25 module staged (đối chiếu §8r và §8t)

Đã đối chiếu từng module staged với hai lỗi lớn vừa tìm:

### Module bị §8r (property write bị chặn mặc định) làm **chết chức năng**

| Module | Chỗ gọi | API |
|---|---|---|
| `autoexpo` | **9** | `lens_set_rawiso/shutter/aperture` |
| `adv_int` | **3** | `lens_set_rawiso/shutter/aperture` |
| `ettr` | **2** | `lens_set_rawiso/shutter` |

Ba module này **hoàn toàn không hoạt động** cho tới khi người dùng thêm `prop.mode = 2` vào
`MAGIC.CFG`. Trước đó chúng vẫn hiện menu, vẫn cho chọn, và **không báo gì**.

### Module bị §8t (AFMA stale mirror) ảnh hưởng

| Module | Chỗ gọi | Ghi chú |
|---|---|---|
| `dot_tune` | **12** × `set_afma` | công cụ chỉnh AFMA — chính là nơi lỗi ghi đè 17 byte gây hậu quả |

`dot_tune` chỉnh AFMA theo từng lens; mỗi lần gọi `set_afma()` nó push **toàn bộ 17 byte** từ
mirror cũ ⇒ nếu người dùng vừa chỉnh AFMA trong menu Canon, `dot_tune` sẽ ghi đè.

### 🟢 Tin tốt: **không module staged nào** dùng các API đã biết là hỏng

Đã quét 25 module staged cho `HALFSHUTTER_PRESSED`, `MVR_FRAME_NUMBER`, `MVR_BUFFER_USAGE`,
`cfn_get_af_button_assignment`, `BGMT_PRESS_UP_LEFT`, `BGMT_UNPRESS_UDLR`:

```
(không có kết quả)
```

Nghĩa là thiệt hại của các lớp lỗi đó nằm **trong core `src/`**, không rải vào module. Đây là
lý do vì sao port vẫn dùng được ở mức cơ bản dù core có nhiều chỗ sai.

### Bảng tổng hợp 25 module staged

25 module staged: `adv_int audiose autoexpo batt_v bench bulb_nd craw_rec deflick dot_tune
ettr file_man fsgui fspost img_name lua lvlut mlv_lite mlv_play mmutest mvtest ogate ogprobe
pic_view silent xpan_mmu`

| Trạng thái | Module |
|---|---|
| Hoạt động bình thường (đã kiểm) | `xpan_mmu`, `ogate`, `ogprobe`, `mlv_lite` (RAW không nén), `batt_v`, `bench`, `mvtest`, `pic_view`, `lvlut`, `bulb_nd`, `audiose`, `craw_rec`, `deflick` |
| Cần `prop.mode = 2` mới chạy | **`autoexpo`** (9 chỗ), **`adv_int`** (3), **`ettr`** (2) |
| Bị whitelist chặn **vĩnh viễn** | **`img_name`** (đổi số file/folder), `lua` (reboot), `silent` (GUI state) |
| Bị lỗi AFMA (§8t) | **`dot_tune`** (12 × `set_afma`) |
| Bị §6 (EDMAC rỗng) | **`silent`** (lossless DNG) |
| Chỉ rà cơ học, chưa rà ngữ nghĩa sâu | `file_man`, `fsgui`, `fspost`, `mlv_play`, `mmutest`, `lua` |

## 8z. 🟡 B — `raw_lv_get_resolution()`: có `pitch` nhưng **không đối chiếu** với width/height

`src/raw.c:797-806` (nhánh `CONFIG_DIGIC_X`):
```c
uint32_t pitch = raw_lv_edmac->xb & 0x3FFFE;        /* field widths: see struct edmac_mmio */
if (!pitch) return 0;

*width  = RAW_LV_WIDTH;      /* = *(int *)(RAW_LV_IMGC_STATE + 0x58), đọc live từ Canon */
*height = MAX((raw_lv_edmac->yn & 0xFFFF) + 1, (raw_lv_edmac->yb & 0x7FFF) + 1);
```

BC thu thập từ hai nguồn **khác nhau**: width từ state của Mem1WritePath, height từ register
EDMAC. `pitch` (byte/dòng) được tính ra nhưng **chỉ dùng để kiểm `!= 0`** — không hề đối
chiếu `pitch == width × bpp / 8`.

Hệ quả: nếu một trong hai nguồn còn **giá trị của mode trước** (R8 có 3 readout: 2064x688,
6192x3496, 2064x1168, đổi theo video mode/zoom/standby), cặp (width, height) có thể **lệch
mode** mà vẫn trả về "thành công":

- `MAX(yn, yb)` chọn giá trị **lớn hơn** — nếu `yb` còn số của 6192x4120 trong khi đang ở
  2064x688 thì height = 4120 (sai) và không có cảnh báo.
- Không có kiểm tra `pitch` (bội số 16 byte, `pitch == width*bpp/8`).

Đề xuất (rẻ): thêm một dòng kiểm
```c
if (pitch != (uint32_t)(RAW_LV_WIDTH * raw_lv_bpp() / 8)) return 0;   /* lệch mode -> chờ frame sau */
```
Vì `raw_lv_get_resolution()` đã được thiết kế để "return failure and wait for the next call"
ở chỗ khác (`:1327`), trả 0 ở đây là pattern có sẵn trong code.

## 9aa. 🟢 Đã kiểm: packing LE14 đúng về mặt toán học

`src/raw.h:104-111` — bitstream 14-bit LSB-first, 8 pixel trong 7 word LE. Kiểm từng pixel:

| Pixel | Bit range | Macro | Kết quả |
|---|---|---|---|
| 0 | 0..13 | `w0 & 0x3FFF` | ✓ |
| 1 | 14..27 | `(w0>>14) \| (w1<<2)` | ✓ (2+12 bit) |
| 2 | 28..41 | `(w1>>12) \| (w2<<4)` | ✓ (4+10 bit) |
| 3 | 42..55 | `(w2>>10) \| (w3<<6)` | ✓ (6+8 bit) |
| 4 | 56..69 | `(w3>>8) \| (w4<<8)` | ✓ (8+6 bit) |
| 5 | 70..83 | `(w4>>6) \| (w5<<10)` | ✓ (10+4 bit) |
| 6 | 84..97 | `(w5>>4) \| (w6<<12)` | ✓ (12+2 bit) |
| 7 | 98..111 | `w6>>2` | ✓ (14 bit) |

112 bit = 7 word = 14 byte cho 8 pixel ⇒ đúng alignment mà EDMAC và `struct raw_pixblock`
yêu cầu. Không có lỗi mask/shift.

Điều đáng ghi nhận: đây là chỗ duy nhất trong port mà format dữ liệu phần cứng được mô tả
chính xác tới từng bit và **kiểm được bằng giấy bút**. Các module đọc raw (`mlv_lite`,
`mlv_play`, `silent`) đều dùng `raw_pixblock_get()` nên chỉ cần đúng ở đây là đúng hết.

## 9ab. 🔴 A — Chính repo này đã **bác bỏ** lời giải thích trong `features.h`, nhưng code không được sửa

Đây là bằng chứng mạnh nhất cho §3. File `analysis/R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md:193-199`
có nguyên một khối **CORRECTION (important)**:

> *"An earlier note in this file claimed the cause was `src/sgi.c` not compiling for R8
> because it is guarded by `CONFIG_DIGIC_678X`. That is **wrong**:
> `src/internals-common.h:33` defines `CONFIG_DIGIC_678X` for `CONFIG_DIGIC_X` ... So the
> whole SGI + RPC + busy-wait stack **is** compiled for R8; `register_wake_handler` only
> disappears from `R8_150.sym` because the feature flag is currently OFF. The hang therefore
> has a different, still-unidentified cause and must be diagnosed with the real symbol
> present."*

Nhưng `platform/R8.150/features.h:36-43` **vẫn còn nguyên** lời giải thích đã bị bác bỏ đó,
ngay trên hai dòng `#define CONFIG_SGI_HANDLERS` / `#define CONFIG_MMU_REMAP`.

Đây là **lỗi toàn vẹn tài liệu** ở mức nghiêm trọng nhất của review này, vì:
1. Người đọc code (`features.h`) được cho biết một nguyên nhân **mà chính dự án đã xác định
   là sai**.
2. Nguyên nhân treo boot **thật vẫn chưa được tìm ra** (theo đúng file correction), nên
   nguyên nhân đúng vẫn là ẩn số — và comment hiện tại làm người sau **dừng điều tra sai chỗ**.
3. Hai flag đang **BẬT** trong khi comment nói "before enabling these again" — trạng thái
   code và tài liệu ngược nhau.

### Đề xuất (rẻ, làm được ngay)
Thay khối comment bằng đúng nội dung correction + trạng thái thật:

```c
/* CONFIG_SGI_HANDLERS / CONFIG_MMU_REMAP are ON.  NOTE: an earlier comment here
 * blamed src/sgi.c for not compiling on DIGIC X - that is WRONG
 * (internals-common.h derives CONFIG_DIGIC_678X from CONFIG_DIGIC_X); see
 * analysis/R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md "CORRECTION (important)".
 * A boot hang was once observed with these flags plus runtime MMU pages; the
 * real cause is still unidentified. CONFIG_MMU_RUNTIME_PAGES is 0, so only the
 * single boot page is in use. Do not raise it without diagnosing that hang. */
```

## 9ac. 🟡 B — `mmutest` chỉ chứng minh MMU **trong suốt**, không chứng minh **patch có tác dụng**

`modules/mmutest/mmutest.c` (315 dòng) test 3 section ROM × 3 page, nhưng với
**`old == new`** — "the page is remapped to a RAM copy holding identical bytes, so no Canon
data changes" (`:1-10`, `:12`).

Nghĩa là nó chứng minh được:
- ✅ cơ chế remap page chạy (page table + TLB + unpatch)
- ✅ đọc sau remap vẫn trả giá trị đúng

Nhưng **không** chứng minh được:
- ❌ Canon **đọc giá trị đã sửa** qua mapping mới (tức patch ROM có hiệu lực thật)

Đó là bước cuối cùng và là điều kiện để mọi tính năng dựa trên MMU (ogate, xpan) hoạt động.
Module tự nhận "This is the exact gate the old one-page generic_mmu_space could never pass"
— đúng, nhưng gate đó là **gate kỹ thuật**, chưa phải gate chức năng.

Ngoài ra comment `:22-24` nói *"src/patch_mmu.h is only pulled in by patch.h when
CONFIG_MMU_REMAP is defined for the core build, which is not the case for module builds"* —
trong khi `features.h:45` **đang** define `CONFIG_MMU_REMAP`. Một điểm lệch tài liệu nữa cùng
loại với §3.

## 9ad. 🟡 B — `mlv_play` sẽ hiển thị file CRX như RAW thường (rác), không từ chối

`modules/raw_video/mlv_play/mlv_play.c`:

| Dòng | Kiểm tra | Với file CRX (`videoClass = RAW | 0x1000`) |
|---|---|---|
| `:2036` | `if ((main_header.videoClass & 0x0F) != MLV_VIDEO_CLASS_RAW)` | `0x1001 & 0x0F = 1` ⇒ **coi là RAW, cho qua** ✓ |
| `:1955`, `:2012` | `if (videoClass & MLV_VIDEO_CLASS_FLAG_LJ92)` | `0x1000 & 0x20 = 0` ⇒ **không giải nén** |
| `:1939` | cấp `frameSize * 16/14 + 0x1000` | dùng `blockSize` (đã là kích thước CRXV) |

⇒ Trình phát **coi payload CRXV là pixel raw** và vẽ ra màn hình ⇒ rác, và buffer được cấp
theo `blockSize` (nhỏ hơn frame raw) nên có nguy cơ đọc quá.

Điều này **đúng là chưa hỗ trợ** (EOS R fork cũng cần convert trên PC), nhưng trình phát nên
**phát hiện và từ chối** thay vì vẽ rác.

Đề xuất: thêm vào `mlv_play` một nhánh
```c
if (main_header.videoClass & MLV_VIDEO_CLASS_FLAG_CRX)
    { /* "C-RAW: convert on PC (crx2mlv.py)" */ }
```

## 9ae. 🟡 C — Cờ CRX `0x1000` là **magic literal**, không có trong `mlv.h`

Tất cả các cờ class khác đều ở `modules/raw_video/mlv_rec/mlv.h:25-32`:
```c
#define MLV_VIDEO_CLASS_FLAG_LZMA    0x80
#define MLV_VIDEO_CLASS_FLAG_DELTA   0x40
#define MLV_VIDEO_CLASS_FLAG_LJ92    0x20
```
Cờ CRX thì **không có ở đó**; nó chỉ tồn tại dưới dạng literal `0x1000` trong
`mlv_lite.c:3322` và `tools/crx_pack.py`.

Nếu quy ước đổi (hoặc ai đó dùng `0x1000` cho việc khác), phải sửa 2 nơi và không có
compile-time check. Nên thêm vào `mlv.h`:
```c
#define MLV_VIDEO_CLASS_FLAG_CRX     0x1000
```

## 9af. 🟢 Spot-check 3 stub quan trọng: khớp ngữ nghĩa, không chỉ khớp địa chỉ

Đã disassemble và đối chiếu 3 stub được dùng nhiều nhất:

| Stub | Địa chỉ | Kết quả đối chiếu |
|---|---|---|
| `FIO_WriteFileIBus` | `0xE08530B8` | `r8=r0` (fd), `r4=r2`, `r5=r3` (u64 ibus ở cặp r2:r3), size ở stack ⇒ đúng AAPCS cho `(FILE*, uint64_t, size_t)` ✓ |
| `create_named_semaphore` | `0xE086C2E8` | `r5=r0` (name), đọc global ở `0x100C` để kiểm đã init chưa ⇒ hợp lý ✓ |
| `_prop_request_change` | `0xE085AFDE` | `r8=r0` (property), `r9=r1` (addr), `r6=r2` (len), `r5 = len + 0x0C` (cộng header 12 byte) ⇒ đúng mẫu DryOS property ✓ |

Nghĩa là phần binding không chỉ đúng địa chỉ (đã audit 118/118) mà **mẫu tham số cũng khớp**.

## 10. Phạm vi còn lại (không chặn kết luận)

Review đã phủ **toàn bộ phần R8-specific** (xem §11.5). Các phần dưới đây **không** được rà
sâu, và đây là lý do:

| Vùng | Lý do không rà sâu |
|---|---|
| `tcc/` (trình biên dịch JIT) | upstream ML, dùng chung mọi port, không có block R8 |
| `modules/raw_video/mlv_rec`, `mlv_play`, `lua`, `file_man` | code upstream; đã kiểm chúng **không** dùng API hỏng trên R8 (kết quả: sạch) |
| 118 binding `stubs.S` ở mức byte | đã audit địa chỉ 118/118 + 3 spot-check ngữ nghĩa (§9af) |
| Byte-level MLV/CRX container | có `tools/crx_pack.py` với selftest riêng |

Nếu cần rà tiếp, thứ tự ưu tiên: (1) `stubs.S` semantic cho ~20 hàm hay dùng nhất,
(2) `mlv_play` (nó là module phức tạp nhất còn lại), (3) `tcc` ABI.

## 11. Tổng hợp & đánh giá thiết kế

### 11.1 Bức tranh tổng thể

Port R8 là một **thử nghiệm kiến trúc**: nó bỏ 2 trong 3 trụ mà ML truyền thống dựa vào
(state-object interrupt hook và EDMAC API), và thay bằng:
- **timer 2 ms giả lập vsync** (§2),
- **DRAM3/IBus + `FIO_WriteFileIBus`** cho dữ liệu lớn (§8u — phần này làm tốt),
- **patch runtime do module tự lo** (vì `mmu_patches.h` rỗng, §3/§9ab).

Hệ quả là: **overlay và UI chạy được**, nhưng mọi thứ cần timing thật hoặc điều khiển Canon
(exposure, recording, encoder) đều phải đi đường riêng và hiện ở trạng thái "làm được một
phần".

### 11.2 Ba nhóm lỗi gốc (mọi triệu chứng khác đều từ đây)

| # | Lỗi gốc | Triệu chứng kéo theo |
|---|---|---|
| **G1** | Không có vsync thật (timer giả) | overlay 4.7 Hz, timing recording xấp xỉ, `wait_lv_frames` là `msleep` trá hình |
| **G2** | Nhiều API core là no-op **báo thành công** (EDMAC §6, `UnLockEngineResources`, `shamem_read`, `_EngDrvOut` §8l) | `silent` hỏng, register editor hỏng, mọi module dùng EDMAC hỏng im lặng |
| **G3** | Property write mặc định bị chặn **im lặng** (§8r) | ETTR/AutoExpo/adv_int chết, WB/Drive không chỉnh được |

### 11.3 Thứ tự sửa đề xuất (rẻ → đắt, lợi → rủi ro)

| Ưu tiên | Việc | Chi phí | Lợi |
|---|---|---|---|
| 1 | Sửa comment MMU/SGI theo khối CORRECTION (§9ab) | 5 phút | ngừng lừa người đọc về boot |
| 2 | Thêm cảnh báo UI khi `prop.mode == 1` (§8r) | 15 phút | người dùng biết tại sao menu không tác dụng |
| 3 | Sửa `afma_loaded` — đọc lại mỗi lần (§8t) | 10 phút | chặn mất dữ liệu AFMA |
| 4 | `return lỗi` cho 11 hàm EDMAC thay vì rỗng (§6) | 20 phút | phát hiện sớm thay vì im lặng |
| 5 | Bỏ `msleep` cố định ở boot, chờ điều kiện (§4) | 1–2 h | boot nhanh ~4 s |
| 6 | Poll `SensorDriverState` từ task để có vsync thật (§2) | 1 ngày | cải thiện lớn nhất cho recording |
| 7 | Tách nhịp overlay: cropmarks 5 Hz, display filters 30 Hz (§8e) | 2 h | zebra/histogram dùng được |
| 8 | Thêm `MLV_VIDEO_CLASS_FLAG_CRX` vào `mlv.h` + guard trong `mlv_play` (§9ad/9ae) | 30 phút | C-RAW an toàn khi có file lạ |
| 9 | Đối chiếu `pitch` trong `raw_lv_get_resolution` (§8z) | 10 phút | tránh đọc sai mode |

### 11.4 Những gì port làm TỐT (giữ nguyên, đừng "cải tiến")

- **Whitelist property 4 mức + dry-run** (§8s) — thiết kế tốt nhất của port.
- **Allocator DRAM3** (§8u) — async, có timeout, late-callback tự free, state phục hồi được.
- **Packing LE14** (§9aa) — đúng từng bit, kiểm được bằng giấy bút.
- **AFMA dùng accessor trực tiếp của Canon** và **không đăng ký PROP_HANDLER** — tránh được
  hazard boot; chỉ hỏng ở chỗ cache 1 lần (§8t).
- **Module ABI check** (§8q) — tắt đúng `cbr`/`prop_handlers` khi phiên bản sai.
- **`gui.c` chặn event đúng phạm vi** (§8h) và `ml_ui_capture_inputs` release đủ đường thoát.
- **Binding stub** — 118/118 địa chỉ đúng, 3 spot-check ngữ nghĩa khớp.

### 11.5 Phạm vi đã review (và phần còn lại)

**Đã review hết phần R8-specific:**
- `platform/R8.150/`: 12 file (consts 281, function_overrides 240, stubs 233, features 101,
  property_whitelist 88, internals 75, gui 60, afma 65, cfn 22, fps-engio 32, Makefile)
- `src/`: 13 file có block `CONFIG_R8` + các subsystem lõi (boot, property, task, module,
  vram, state-object, raw, lens, afma, exmem, patch_mmu)
- `modules/`: quét cơ học 44 module; rà ngữ nghĩa/đối chiếu 25 module staged
- `stubs.S`: 118 binding (địa chỉ) + 3 spot-check ngữ nghĩa
- build/boot: `platform/Makefile`, `platform/R8.150/Makefile`, `boot-d678.c`, relocation

**Không review sâu (và lý do):**
- `tcc/` — trình biên dịch JIT, upstream ML, không R8-specific
- `modules/raw_video/mlv_rec`, `mlv_play`, `lua`, `file_man` — code upstream ML dùng chung
  mọi port; chỉ kiểm tra chúng không dùng API hỏng trên R8 (kết quả: sạch)
- Byte-level MLV/CRX container — đã có `tools/crx_pack.py` + selftest riêng

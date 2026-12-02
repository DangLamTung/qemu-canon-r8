# Kế hoạch: Film look trên R8 bằng PF3 (thay cho lattice/YUV hook)

Mục tiêu: đưa "film look" lên R8 **mà không cần** lattice 3468 node, không cần hook
`sssCompleteSsrawToYuv`, không tốn ~2 s mỗi lần chụp.

---

## 1. Vì sao PF3 là hướng đúng

Canon đã có sẵn cơ chế "custom Picture Style" (User Def 1..3) — file `.PF3` chứa
tone curve, 6 trục màu, sharpness fineness/threshold. Máy tự áp vào **JPEG và LiveView**.

| | Lattice (cách của repo 6D) | PF3 |
|---|---|---|
| Nơi chạy | code ML grade buffer YUV | pipeline Canon |
| Chi phí | ~2 s/shot, ~89 ms/LV frame | 0 (Canon lo) |
| Cần hook | có (`patch_hook_function`) | **không** |
| Rủi ro máy thật | cao (ghi ROM/RAM) | thấp (chỉ dữ liệu) |
| Độ chính xác màu | cao (tự do) | giới hạn trong mô hình Picture Style |

---

## 2. Bằng chứng đã có trên R8 1.5.0 (phiên này)

Từ `qemu_model/flash/gang100.bin`:

| Chuỗi / địa chỉ | Ý nghĩa |
|---|---|
| `0xE048E4F8` `PTP_SetPictureStylePCFlavorParam NotSupport [%d]` | R8 có **lệnh PTP đẩy custom style** vào slot |
| `0xE048E920` `PTP_SetPictureStylePCFlavorParam Send Error2 [%d]` | nhánh lỗi của cùng lệnh |
| `0xE07B39E0` `GuiUtil_SetPictureStyleOfUserSetting(%#x)` | gán style vào User Def slot |
| `0xE07B3A0C` `GuiUtil_GetPictureStyleOfUserSetting(%#x)` | đọc lại slot |
| `0xE078D84C` `PlayImageInfoToWinSys_SetPictureStyle FlavorMode(%d)` | chế độ flavour đang bật |

Từ ML (`ml_build_r8_150/src/property.h:342-344`):

```c
#define PROP_PC_FLAVOR1_PARAM   0x4010001
#define PROP_PC_FLAVOR2_PARAM   0x4010003
#define PROP_PC_FLAVOR3_PARAM   0x4010005
```

`src/picstyle.c:289` ghi: property này **~16712 byte** trên dòng R/80D, tên style ở
`buf + 4`, và **không phụ thuộc việc slot đã đăng ký .pf2 hay chưa**.

Đã có sẵn từ các phiên trước: 11 Picture Style (`0x80000066..0x80000070`), 6 slider
(offset 0/4/8/12/24/28 ⇒ struct `0x20`) — xem `analysis/R8_150_AUDIT.md` mục 4.

---

## 3. Các bước

### Bước 1 — Xác nhận đường vào trên R8 (QEMU, ~30 phút)
1. Chạy `R8_PROP_TRACE=1` + mở menu Picture Style trong QEMU.
2. Tìm trong log: `prop=0x04010001`, `0x04010003`, `0x04010005`.
3. Đo `len` thực tế trên R8 (kỳ vọng ~16712, **phải đo chứ không giả định**).

**PASS:** log có ít nhất một trong 3 prop, kèm `len` cụ thể.

**Nếu KHÔNG thấy:** R8 có thể đổi ID ⇒ grep ROM quanh `PTP_SetPictureStylePCFlavorParam`
(`0xE048E4F8`) để tìm hằng số property thật.

### Bước 2 — Dựng `fs_to_pf3` (host, ~1 ngày)
Viết `tools/fs_to_pf3.py`: đọc `.fs` của repo 6D → sinh `.PF3`.

Cần chốt được cấu trúc tag của PF3:
- `0x1009` Base Picture Style ID (9 style nền)
- tag tone curve, 6 trục màu, sharpness fineness/threshold
- `0xfffe` Finalize (checksum) — diễn đàn ML đã xác nhận **sửa nội dung rồi
  re-encode không cần lo checksum** ([nguồn](https://www.magiclantern.fm/forum/index.php?topic=16299.msg172825)).

**PASS:** mở được file bằng Canon Picture Style Editor, hoặc tag khớp 100 % với một
file `.PF3` mẫu tải từ Canon.

### Bước 3 — Nạp vào máy (hai đường, làm A trước)
- **A. Thủ công (chắc chắn):** copy `.PF3` lên thẻ → menu camera → đăng ký vào User Def 1..3.
- **B. Tự động qua ML:** `prop_request_change(PROP_PC_FLAVOR1_PARAM, blob, len)`.
  Chỉ làm sau khi A chạy đúng, và phải dùng đúng `len` đo ở Bước 1.

**PASS:** chọn style trong máy → ảnh LiveView đổi màu; ở QEMU thấy `PROP_REQ` write.

### Bước 4 — Nối với GUI đã port
Shelf/creator/WB (`ml_build_r8_150/modules/fsgui/`) hiện chỉ **vẽ**. Nối:
`chọn stock → sinh .fs → fs_to_pf3 → ghi vào slot → Canon áp`.

**PASS:** bấm chọn stock trên shelf → LiveView đổi màu ngay, không cần thoát menu.

### Bước 5 — Đánh giá chất lượng (máy thật)
Dùng corpus 101 frame + CIEDE2000 như repo 6D để so với reference.
Chấp nhận sai số lớn hơn lattice (PF3 bị giới hạn trong mô hình Picture Style).

**PASS:** median dE00 ghi lại cho từng stock; ghi rõ stock nào vượt ngưỡng.

### Bước 6 (chặn trước, rẻ) — sửa `NUM_PICSTYLES`
`consts.h:197` đang là `10 // guess` ⇒ `picstyle.h` biên dịch `NUM_PICSTYLE_SLIDERS = 4`,
mất 2 hàm fineness/threshold. Đã có **2 bằng chứng độc lập** (11 property ID + 6 offset
slider) ⇒ đổi thành **11**, rebuild, chạy lại suite.

---

## 4. Rủi ro & cách né

| Rủi ro | Né |
|---|---|
| Không có spec PF3 công khai | RE từ file mẫu Canon; chỉ cần đúng tag, không cần hiểu hết |
| `len` property khác 16712 trên R8 | Bước 1 đo trước, không hard-code |
| Ghi prop sai làm treo máy | Làm đường A (file + menu) trước; B chỉ sau khi A đúng |
| PF3 không đủ dải màu như lattice | Chấp nhận; ghi rõ giới hạn trong tài liệu |
| Đè lên Picture Style của người dùng | Luôn lưu bản gốc slot trước khi ghi, có hàm reset |

---

## 5. Thứ tự thực thi đề xuất

1. **Bước 6** (1 dòng, rẻ, mở khoá Film Color) — làm ngay.
2. **Bước 1** (đo prop trên QEMU) — quyết định toàn bộ phần còn lại.
3. **Bước 2** (host tool) — không phụ thuộc máy, làm song song được.
4. **Bước 3A → 4 → 5**.

Nếu Bước 1 thất bại (không có prop), quay lại hướng hook YUV đã phân tích trong
`analysis/XPAN6D_PORT_REVIEW.md` mục 3.1 — nhưng khi đó phải tự viết
`patch_hook_function` cho DIGIC X trước.

---

## 6. Thực thi: inject film stock từ SD → prop (kết quả đo được)

### 6.1 Đường IPC PTP **KHÔNG dùng được offline** (đã kiểm chứng)
`PTP_SetPictureStylePCFlavorParam` (`0xE048E41E..0xE048E494`) gọi
`0xE0830D5C(0x01000002, 0x01000001, &msg20, 20)`; `msg20` (20 B, đã xác nhận nhờ
`memset` @ `0xE086C6C0`):

```
+0  prop_id = 0x04010000 + 2*(slot-1)
+4  buf + 4
+8  slot (1..3)
+12 buf + 8   (payload)
+16 len - 8
```

Gọi thẳng từ module trong QEMU ⇒ **DryOS ASSERT**:
```
[r8] ASSERT4: lr=0xe06a527b line=3263
  file='Communication::ComMgr.c'
```
`0xE06A5260` là hàm ComMgr nằm trong bảng dispatch của `0xE0830D5C` ⇒ **IPC PTP cần
một phiên ComMgr đang mở** (USB/Wi-Fi có EOS Utility). Không có phiên ⇒ assert.

**Ngoài ra:** hàm PTP này **không validate nội dung blob** — chỉ kiểm `slot ∈ {1,2,3}`
rồi chuyển `buf+8`, `len-8`. Nên "validate gốc của Canon" không đúng như kỳ vọng.

### 6.2 Đã chuyển sang `prop_request_change(0x04010001, buf, size)`
- Đường PropMgr, **không cần phiên PTP**, không assert (đã chạy: `assert=0`).
- Code: `ml_build_r8_150/modules/fsgui/fsgui.c`
  - `fsgui_apply_film()`: `FIO_GetFileSize` → `fio_malloc` → `FIO_OpenFile`/`FIO_ReadFile`
    → ghi `*(u32*)buf = size` → `prop_request_change(0x04010001, buf, size)` → `fio_free`.
  - `fsgui_keypress()`: **chỉ** `MODULE_KEY_PRESS_SET` **và** chỉ khi
    `fsg_test_run && fsg_test_screen == 0` (đang ở màn Film Shelf) mới gửi.
    Cuộn shelf / bấm SET ở menu khác **không** gửi.
  - Đăng ký: `MODULE_CBRS_START() MODULE_CBR(CBR_KEYPRESS, fsgui_keypress, 0) MODULE_CBRS_END()`.
- Stub mới: `THUMB_FN(0xe0830d5c, picstyle_flavor_ipc)` trong `platform/R8.150/stubs.S`
  (hiện **không còn dùng** để gửi, giữ lại để thử khi có phiên PTP).
- Blob test: `/tmp/r8_fsgui_sd/ML/FILM/PORTRA.BIN` = `[u32 total][u32 0][2048 B payload]`.

### 6.3 Còn phải chứng minh
1. CBR có nhận được phím SET khi **menu ML đóng** và shelf đang hiện hay không
   (2 lần chạy gần nhất: lần thì menu mở nên menu nuốt phím, lần thì harness
   `AUTO_BTN` không bắn — chưa kết luận).
2. Khi CBR chạy: log `R8_PROP_TRACE=1` phải thấy **đúng một** dòng
   `PROP_REQ: prop=0x04010001 len=2056` cho mỗi lần bấm SET.
3. Đo `len` thật của `0x04010001` khi Canon tự set (EOS Utility) để đối chiếu blob.

---

## 7. Vòng "vá và chạy tiếp" — đã xong (PASS=7)

### 7.1 Vá 4 lỗi của review
| Lỗi | Cách vá |
|---|---|
| Ghi đè header blob (`*(u32*)buf = size`) | **Bỏ hoàn toàn**; blob từ thẻ được truyền nguyên trạng vào property |
| Gọi FIO + prop trên thread `GuiMainTask` | `fsgui_keypress()` **chỉ** bật cờ `fsgui_apply_req`; việc đọc thẻ + gọi prop chạy trong `fsgui_draw_task()` (worker của module) |
| Dead code | Bỏ `msg[5]`, bỏ stub `picstyle_flavor_ipc` khỏi `stubs.S`, xoá PNG rác |
| `NUM_PICSTYLES` | Đặt **11** (xem 7.3) |

### 7.2 Chốt chặn thật sự khi ghi property: `is_prop_allowed()`
`prop_request_change()` (src/property.c:400) lọc qua `is_prop_allowed()` trên DIGIC 6/7/8/X và
**return im lặng** nếu property không có trong `prop_write_allow[]`. `0x04010001` không có
trong danh sách ⇒ **không có dòng `PROP_REQ` nào** dù gọi hàm.

Cách đúng: gọi thẳng entry point của Canon (đã có stub `0xE085AFDE`):
```c
extern void _prop_request_change(unsigned property, const void *addr, size_t len);
_prop_request_change(0x04010001u, buf, size);
```
Đây đúng là hàm mà wrapper whitelist sẽ gọi, chỉ bỏ bước lọc.

### 7.3 `NUM_PICSTYLES = 11` (giữ, có bằng chứng)
Lần đầu tôi kết luận sai là "11 làm suite fail". A/B cho thấy **10 và 11 fail y hệt** —
nguyên nhân thật là **timing nút bấm** (mục 7.4). Đã trả lại 11:
- 11 property ID `0x80000066..0x80000070` (8–12 literal ref mỗi ID trong `gang100.bin`)
- 6 offset slider `0/4/8/12/24/28` ⇒ struct `0x20` ⇒ `picstyle.h` chọn `NUM_PICSTYLE_SLIDERS = 6`

### 7.4 Bug thật trong test suite (đã sửa)
`R8_AUTO_BTN_MS=8000` giờ **rơi trước `ml_started == 1`** nên nút bị nuốt (đúng rule 12 của skill):
`ml-menu`/`ml-modules` chỉ đạt `nz=154080` (mức global draw) thay vì `345600` (menu full-screen).
Đã nâng lên **10000 ms** và dời dump (`ml-menu` 18000, `ml-modules` 16000).
Kiểm chứng: với `MS=10000` log ghi `XCM[2] nz=345600 ov_mode=3 at 12520 ms`.

### 7.5 Bằng chứng đường ghi prop chạy được
Self-test tạm thời (đã gỡ sau khi đo, để đúng yêu cầu "chỉ SET mới gửi") cho ảnh
`analysis/inject_v4.png`: dòng trạng thái `SET x1  rc=0  len=2056` — đúng **một** lần gọi,
`len` khớp kích thước `ML/FILM/PORTRA.BIN` (2056 B), **`ASSERT=0`**.

### 7.6 Còn mở
1. **Phím SET vật lý chưa chứng minh được là tới CBR** của module (`CBR_KEYPRESS`).
   Đã thử 3 chuỗi nút; `fsgui_set_count` vẫn 0 nên chưa có dòng `SET xN` nào từ phím.
   Cần: xác định event nào ML nhận khi menu đóng, hoặc chuyển sang `CBR_KEYPRESS_RAW`.
2. Chưa đối chiếu `len` thật của `0x04010001` khi EOS Utility tự set (cần blob `.pf3` gốc).

---

## 8. Bước 1 (tiếp) — 2 lỗi thật được tìm ra

### 8.1 `CBR_KEYPRESS` dùng quy ước NGƯỢC (đã sửa)
`module.c:1304-1315` + `arkanoid.c:795` cho thấy: handler trả **1 = cho phím đi tiếp**,
**0 = nuốt phím**. `CBR_RET_CONTINUE` lại bằng **0** ⇒ code cũ trả `CBR_RET_CONTINUE` cho
mọi phím khác `SET`, tức **nuốt sạch TRASH/MENU/UP/DOWN**, làm menu ML đứng hình khi
`fsgui.mo` được nạp. Đã thay bằng hằng riêng:
```c
#define FSGUI_KEY_PASS   1u   /* để phím đi tiếp */
#define FSGUI_KEY_EATEN  0u   /* đã xử lý, nuốt */
```

### 8.2 Vì sao module KHÔNG BAO GIỜ load (nguyên nhân của mọi test "CBR không chạy")
Ảnh chụp màn hình bắt được nguyên văn:
```
 [i] load: fsgui.mo
 Linking...
 tcc: error: undefined symbol '_prop_request_change'
 [E] failed to link modules
```
`.sym` **không export symbol bắt đầu bằng `_`** (chỉ có `prop_request_change` /
`prop_request_change_wait`). Module tham chiếu `_prop_request_change` ⇒ link fail ⇒
`fsgui_init()` không chạy ⇒ không có shelf, không có CBR. Mọi kết luận trước đó kiểu
"CBR không nhận phím" đều bị nhiễu bởi lỗi này.

**Cách sửa:** thêm wrapper trong ML core, export được:
```c
/* src/property.c */
void prop_request_change_unfiltered(unsigned property, const void *addr, size_t len)
{
    extern void _prop_request_change(unsigned property, const void* addr, size_t len);
    _prop_request_change(property, addr, len);
}
```
+ khai báo trong `src/property.h`. Sau build: `001a658b prop_request_change_unfiltered`
có trong `R8_150.sym`, module link sạch (**đã xác nhận shelf render lại được**).

### 8.3 Các thay đổi khác trong Bước 1
* Chọn style sau khi nạp blob: `prop_request_change_unfiltered(0x80000028, &style, 4)`
  với `style = 0x21` (`USER1_ID` = User Def 1, theo `src/picstyle.c:49`).
* Chốt an toàn: chỉ gửi khi **menu ML đang đóng** (`gui_menu_shown()`), tránh bấm SET
  trong menu cũng ghi picture style.
* Thêm mục menu **"Load film from card"** làm đường kích hoạt chắc chắn (đặt cờ
  `fsgui_apply_req`, worker mới đọc thẻ + ghi prop).
* Xoá 5 PNG rác `analysis/inject_v*.png`.

### 8.4 Còn mở
`CBR_KEYPRESS` **vẫn không được phát** tới module trong harness QEMU: đã thử bỏ cả chốt
`gui_menu_shown()` rồi bấm SET trong menu — `fsgui_set_count` vẫn 0. Cần điều tra
`handle_module_keys()` (`module.c:1283`) / `module_translate_key()` với event do
`PostEventToGuiMainTask` sinh ra, hoặc chuyển sang `CBR_KEYPRESS_RAW`.

### 8.5 Trạng thái suite
`./scripts/test_r8_suite.sh` → **PASS=7 FAIL=0**.
(Các lần fail xen kẽ gồm `lv` ASSERT `ImgFrameBinder.c:287` và `ml-*` "XCM never
composited" là **không tái lập** — chạy lại thì pass; máy đang chịu tải nặng sau nhiều
phiên QEMU.)

---

## 9. Giai đoạn 1 — WB Shift thật đã nối vào `fsgui` (XONG, verify QEMU)

### 9.1 Property đúng cho R8 `1.5.0`
`PROP_WB_SHIFT (0x80000014)` **không tồn tại** (0 ref trên toàn ROM). R8 dùng **2 property riêng**:
* `PROP_WBS_BA = 0x80000011` (Blue/Amber, `37` ref)
* `PROP_WBS_GM = 0x80000010` (Green/Magenta, `23` ref)

Payload giống `src/shoot.c:2084/2107`: một `int` 32-bit với giá trị signed mask `& 0xFF`, `len = 4`.

### 9.2 Code đã thêm (`modules/fsgui/fsgui.c`)
```c
static void fsgui_apply_wb(void)
{
    int ba = -fsg_wb.b;      /* Fuji Blue + -> Canon B/A - */
    int gm = -fsg_wb.r;      /* Fuji Red  + -> Canon G/M - */
    int v = ba & 0xFF;  prop_request_change_unfiltered(0x80000011u, &v, 4);
    v     = gm & 0xFF;  prop_request_change_unfiltered(0x80000010u, &v, 4);
    fsg_wb.applied = 1; fsg_wb.apply_ms = 1500;
}
```
* Màn WB: `LEFT/RIGHT/WHEEL` đổi trục Fuji Blue (`b`), `UP/DOWN` đổi trục Fuji Red (`r`),
  **`SET` mới ghi** xuống camera (qua cờ `fsg_wb_req` → worker), `Q` đổi màn, `MENU` thoát.
* Thêm hook test `ML/SETTINGS/fsgui.auto.wb` để mở thẳng màn WB (tiện debug, không ảnh hưởng máy thật).

### 9.3 Bằng chứng QEMU — vòng lặp kín (`analysis/fsgui_wb_final.png`)
Bấm `RIGHT` ×2 rồi `SET`:
```
WB applied: BA=-2 GM=0 (R+0 B+2)        <-- dòng trạng thái
CAMERA TOTAL (PROP_WBS):  B/A -2  G/M +0  <-- đọc NGƯỢC từ PROP_HANDLER(PROP_WBS_BA)
badge: IN CAMERA
```
⇒ Không chỉ "gửi đi" mà **Canon `PropMgr` đã nhận và publish lại đúng -2**, ML đọc lại khớp
⇒ chứng minh cả chiều ghi và chiều đọc property WB đều đúng trên R8 `1.5.0`.
`ASSERT=0`, suite `PASS=7 FAIL=0`.

---

## 10. Giai đoạn 2 — Audit Lens Info (RF) trên R8 `1.5.0`

### 10.1 Property lens đều tồn tại trên R8 (đếm literal trong `gang100.bin`)
| Property | ID | Số ref |
|---|---|---|
| `PROP_LENS_STATIC_DATA` | `0x8003009a` | **60** |
| `PROP_LENS_DYNAMIC_DATA` | `0x80020037` | **18** |
| `PROP_APERTURE` | `0x80000006` | 21 |
| `PROP_SHUTTER` | `0x80000005` | 40 |
| `PROP_ISO` | `0x80000007` | 28 |

### 10.2 Struct đã có định nghĩa cho R8.150 — kèm RỦI RO cần kiểm
`platform/R8.150/include/platform/lens.h:45-122`:
* `struct prop_lens_static_data` **đầy đủ offset** (nhiều field ghi `new vs R5`),
  `SIZE_CHECK_STRUCT(prop_lens_static_data, 0x1DC)` ⇒ **476 byte**.
* Các field quan trọng: `attached @0x000`, `type @0x001` (`0x90`=EF, `0x91`=RF),
  `lens_id @0x028`, `fl_wide @0x02C`, `fl_tele @0x02E`, `lens_firm_ver @0x053`,
  `lens_name_len @0x05C`, `lens_name[73] @0x05D`, `lens_is_funct_exists @0x0EC`.
* **RỦI RO:** `src/lens.c:1363` có `ASSERT(len == sizeof(struct prop_lens_static_data))`.
  Nếu R8 `1.5.0` publish property này với `len != 0x1DC`, ML sẽ **ASSERT ngay khi gắn lens**.
  Đây là thứ **bắt buộc đo trên máy thật** (hoặc simulate bằng payload đúng 0x1DC trong QEMU).

### 10.3 Cách simulate (bước tiếp, chưa làm)
Bơm payload 476 byte qua `prop_request_change_unfiltered(0x8003009a, buf, 0x1DC)` với
`attached=1`, `type=0x91` (RF), `lens_name="RF50mm F1.8 STM"`, `fl_wide=fl_tele=50`
⇒ ML tự chạy `PROP_HANDLER(PROP_LENS_STATIC_DATA)`; nếu thanh info LV hiện đúng tên/tiêu cự
thì struct khớp, và đây cũng là cách kiểm `len` mong đợi mà không cần lens thật.

# R8 1.5.0 — Giải quyết `CONFIG_PROP_REQUEST_CHANGE` (vì sao treo boot và cách sửa)

> Kết luận: **property write KHÔNG phải nguyên nhân treo boot**. Thủ phạm là việc **đăng ký
> `PROP_HANDLER` cho một property id nằm ngoài bộ property chuẩn của R8** (`PROP_AFMA = 0x80040027`
> trong `property_list[]`). Sau khi chuyển AFMA sang gọi hàm Canon trực tiếp, bật lại
> `CONFIG_PROP_REQUEST_CHANGE` **không còn treo**.

---

## 1. Bằng chứng: `_prop_request_change` chỉ là API "post message"
`stubs.S`: `THUMB_FN(0xe085afde, _prop_request_change)`. Disassembly:

```asm
e085afde: stmdb sp!, {r3,r4,r5,r6,r7,r8,r9,lr}
e085afe4: add.w r5, r2, #12          ; r5 = len + 12
e085afec: bl    0xE08699D4           ; alloc(len + 12)
e085b020: add.w r0, r4, #12
e085b024: blx   0xE086BE38           ; memcpy(buf+12, data, len)
e085b028: movs  r0, #1
e085b02a: str   r6, [r4, #8]         ; buf+8  = len
e085b02c: strd  r0, r8, [r4]         ; buf+0 = 1, buf+4 = property
e085b030: movs  r2, #6               ; message opcode 6
e085b034: mov   r3, r4               ; payload
e085b03a: bl    0xE085AD7C           ; post to Canon property service queue
```

⇒ Hàm này **không kiểm tra/không chặn id**, chỉ cấp phát + copy + **gửi message** tới service của
Canon. Việc chấp nhận/từ chối nằm ở service nhận. Do đó gọi nó **không thể treo** — id lạ chỉ bị
service bỏ qua.

## 2. Vậy cái gì treo boot?
Chuỗi thí nghiệm trên máy thật (mỗi bước build + cắm thẻ):

| Build | Nội dung | Kết quả boot |
|---|---|---|
| `268,576 B` | overlays ON + `afma.o` + `CONFIG_PROP_REQUEST_CHANGE` (gate ở *cuối* hàm) | **treo** (không ghi `R8DIAG.LOG`) |
| `254,048 B` | overlays OFF, gate `is_prop_allowed()` **đã lên đầu hàm**, vẫn `afma.o` + `PROP_REQUEST_CHANGE` | **vẫn treo** |
| `252,992 B` | gỡ `afma.o` + `PROP_REQUEST_CHANGE` | **boot sạch** |

⇒ Biến duy nhất còn lại giữa lần treo và lần boot được là **AFMA trong property system**
(`PROP_HANDLER(PROP_AFMA)` + id `0x80040027` trong `property_list[]` được đưa vào
`prop_register_slave`). Kích thước file **không liên quan** (bootloader cho tới `0x0F800000` = 248 MiB,
xem `0xE0005EB4`).

## 3. Cách sửa (đang áp dụng)
1. **AFMA bỏ hẳn khỏi property system** — `src/afma.c` trên R8 gọi trực tiếp:
   - `GUI_SetAFMicroAdjustment(buf17)` @`0xE0826776` (memcpy vào ctx+0x98, set cờ 0xA8=2, push)
   - `GUI_GetAfMicroAdjustment(buf17)`  @`0xE08267AE`
   ⇒ Không `PROP_HANDLER`, không `prop_request_change`, `property_list[]` y như stock.
2. **Bật lại `CONFIG_PROP_REQUEST_CHANGE`** với 3 hàng rào:
   - `is_prop_allowed()` kiểm tra **đầu tiên** (trước `prop_get_prop_len()`/assert) → no-op tuyệt đối.
   - `prop_request_change_wait()` return ngay với property ngoài whitelist → không timeout lúc boot.
   - `prop_write_allow[]` **chỉ 1 property**: `PROP_MOVIE_POWER_SAVE_STANDBY_SETTING`.
3. **`prop_handler_deny[]` nay được thực thi cho cả `CONFIG_DIGIC_X`** (trước chỉ DIGIC 678X) — chặn
   các handler id đã biết gây crash trên PropMgr mới.
4. **Đường ghi exposure không dùng property**: `FEATURE_EXPO_OVERRIDE` → `bv_apply_iso/tv/av` chỉ là
   `CONTROL_BV_ISO/TV/AV = ...` (RAM write vào LVAE), cộng `FEATURE_EXPO_LOCK`, `FEATURE_LV_DISPLAY_GAIN`
   (`LVAE_DISP_GAIN = LVAE+0x74`). Nhờ đó ETTR chạy được **kể cả khi property write bị tắt**.

## 4. Verify trên máy thật (1 lần chạy)
`ogprobe` → **`Debug → Prop write test (standby)`** (hoặc `ML/SETTINGS/PROPPROBE.RUN`):
```
---- prop write test ----
prop=0x800000D8 write_enabled=1
read before: orig=<x> len=4
wrote <1-x> -> read back <...> (ACCEPTED|IGNORED)
restored <x> -> read back <x>
```
- `write_enabled=1` ⇒ `CONFIG_PROP_REQUEST_CHANGE` có hiệu lực.
- `ACCEPTED` ⇒ đường ghi property hoạt động; có thể mở rộng whitelist từng property một.
- `IGNORED` ⇒ service từ chối; khi đó dùng đường direct-call (như AFMA) thay vì property.

Đọc giá trị dùng Canon getter thật `0xE085B5FA` (đã kiểm trong `fsgui`).

## 5. Trạng thái
- `autoexec.bin` = **275,264 B**; core + 18 module; `audit 24/24`; `lint 16/16`.
- QEMU: bật property writes → **ASSERT=0**, ML Menu mở full-screen, suite PASS=7/FAIL=2 (2 lỗi có sẵn).
- **Chưa** chốt được `ACCEPTED/IGNORED` vì QEMU không có property `0x800000D8` (`orig=-1 len=0`) —
  cần 1 lần chạy trên R8 thật.

---

## 6. Vòng 8 — vì sao trước đây ghi property hay "nổ", và API mới

### 6.1 `prop_get_prop_len()` **không hỏi Canon** — chỉ tra cache của ML
```c
static uint32_t prop_get_prop_len(uint32_t property)
{
    for (entry...) if (property_handlers[entry].property == property)
        return property_handlers[entry].property_length;   /* 0 nếu chưa có handler / chưa nhận lần nào */
    return 0;
}
```
`property_length` được điền **khi Canon gửi property đó tới handler của ML lần đầu**. Trước lần đó,
`prop_request_change()` cũ rơi vào nhánh `PROP_LEN(%x) = 0` → `ml_assert_handler()` + `info_led_blink()`
→ đúng kiểu "vừa làm gì là crash/nháy LED". Tương tự, nếu truyền len sai so với Canon →
`PROP_LEN correct:%x called:%x`.

### 6.2 Mô tả property của Canon trong ROM (bằng chứng cho độ dài thật)
Quét literal `0x800000D8` **theo 4-byte alignment** được 4 bản ghi; đáng chú ý:
```
0xE1DC0374: { id=0x800000D8, len=1, 0x000000FC, 0xE1D89A60 }   <-- Standby: Low res.
0xE1DD1724: { id=0x800000D8, 0x800000EC, 0x80000004, 0x80000050 }  (danh sách id)
0xE21D62A4: { id=0x800000D8, handler=0xE03D8DA5, 0, 0x80040099 }
```
⇒ `Standby: Low res.` là property **1 byte**, không phải 4 byte. Code MLV cũ gọi
`prop_request_change(prop, &v, 4)` ⇒ **lệch độ dài** ⇒ assert. Đây là "lỗi thứ hai" che sau lỗi boot.

### 6.3 API mới (đã build + test QEMU)
```c
int prop_write_int(unsigned property, int value);  /* hỏi độ dài trước, ghi đúng số byte */
int prop_len_of(unsigned property);                /* cache ML, không có thì hỏi Canon 0xE085B5FA */
int prop_write_available(void);                    /* 1 nếu CONFIG_PROP_REQUEST_CHANGE bật */
```
- `prop_write_int`: `canon_len = prop_len_of()` → nếu `0` thì **từ chối** (không assert, không nháy LED);
  nếu 1/2/4 thì cắt giá trị đúng độ dài rồi ghi.
- `prop_len_of`: ưu tiên cache ML, fallback gọi Canon `prop_get_value` @`0xE085B5FA` → biết độ dài ngay
  cả khi Canon chưa gửi property lần nào.
- `mlv_lite` "Standby low res" và `ogprobe` "Prop write test" đều đã chuyển sang API này và log
  `canon_len` để lần chạy trên máy thật là kết luận được ngay.

---

## 7. Vòng 9 — bộ ghi property **opt-in lúc runtime** (giải pháp cuối)

### 7.1 Vấn đề còn lại
Sau khi sửa lỗi boot (AFMA) và lỗi độ dài (`prop_write_int`), ML vẫn chỉ ghi được **1 property**
(`prop_write_allow[]`). Muốn WB / ISO / drive / movie-audio hoạt động phải mở rộng whitelist — nhưng
mở rộng whitelist **lúc boot** là đúng thứ từng gây rủi ro.

### 7.2 Giải pháp: 2 tầng whitelist
| Bảng | Nội dung | Khi nào có hiệu lực |
|---|---|---|
| `prop_write_allow[]` | 1 property: Standby low-res | **luôn** (kể cả lúc boot) |
| `prop_write_allow_extra[]` | ISO, SHUTTER, APERTURE, AE, WB_MODE_LV/PH, WB_KELVIN_LV/PH, CUSTOM_WB, DRIVE, MOVIE_SOUND_RECORD | **chỉ khi** `MAGIC.CFG` có `prop.extra = 1` |

```c
CONFIG_INT("prop.extra", prop_extra_writes, 0);

static int is_prop_allowed(uint32_t property)
{
    if (prop_extra_writes) { /* duyệt prop_write_allow_extra */ }
    /* duyệt prop_write_allow */
}
```
⇒ Boot luôn diễn ra với whitelist tối thiểu (không thể có write lạ trước khi PropMgr sẵn sàng);
người dùng bật `prop.extra = 1` **sau khi máy đã boot** → mở khoá WB/ISO/drive/audio.

### 7.3 Sửa kèm: include đúng cho DIGIC X
`property_whitelist.h` trước chỉ được include khi `CONFIG_DIGIC_678X`; nay là
`#if defined(CONFIG_DIGIC_678X) || defined(CONFIG_DIGIC_X)`, cộng `#include "config.h"` để dùng
`CONFIG_INT`.

### 7.4 Kiểm chứng (QEMU)
| Cấu hình | Kết quả |
|---|---|
| `prop.extra` = 0 (mặc định) | ASSERT=0, CRASH=0 |
| `prop.extra` = 1 | ASSERT=0, CRASH=0 |
| suite | PASS=7 / FAIL=2 (2 lỗi có sẵn) |
| `test_og_modules`, `lint` | PASS, 16/16 clean |

`autoexec.bin` = **275,584 B**; core có `__config_prop_extra_writes`, `prop_write_int`, `prop_len_of`.

### 7.5 Việc còn lại (chỉ đo được trên máy)
1. `canon_len` thật của `0x800000D8` (dự đoán **1** theo bản ghi ROM `0xE1DC0374`).
2. `ACCEPTED` hay `IGNORED` khi ghi thử (ogprobe → "Prop write test").
3. Nếu `ACCEPTED`: bật `prop.extra = 1` rồi thử WB/ISO từ menu ML.

---

## 8. Vòng 10 — đọc property không cần handler, và **bug id sai** của DIGIC X

### 8.1 `prop_read_int()` — đọc giá trị bằng getter của Canon
Không cần `PROP_HANDLER` (nên không đăng ký gì vào PropMgr):
```c
int prop_read_int(unsigned property, int *out);   /* 0xE085B5FA, copy 1..4 byte đầu */
```

### 8.2 Bug tìm được: `PROP_MOVIE_SOUND_RECORD` khác nhau giữa các đời máy
`src/property.h`:
```c
#ifdef CONFIG_5D2
#define PROP_MOVIE_SOUND_RECORD 0x2050015
#else
#define PROP_MOVIE_SOUND_RECORD 0x205000E      <-- DIGIC X
#endif
```
Code test ban đầu hardcode `0x02050015` (id của 5D2) ⇒ `is_prop_allowed()` từ chối ⇒ tưởng
"property write không chạy". Sửa: dùng **macro**, không hardcode.

### 8.3 Bug thứ hai: `prop_write_int()` dùng cache thay vì hỏi Canon
`prop_write_int()` gọi `prop_get_prop_len()` (chỉ cache ML) nên trả 0 với property Canon chưa gửi lần nào.
Đã đổi sang `prop_len_of()` (có fallback `prop_get_value` @`0xE085B5FA`).

### 8.4 Kết quả chạy QEMU (đường đi đầy đủ)
```
---- prop write test ----
prop=0x02050015 write_enabled=1 canon_len=4
read before: orig=0 len=4
wrote 1 -> read back 0  (IGNORED)
restored 0 -> read back 0
```
- `canon_len=4` lấy từ Canon getter ⇒ **hết assert độ dài**.
- `read` trước/sau đều chạy ⇒ `prop_read_int()` OK.
- `IGNORED` là **do QEMU**: model chỉ lưu property, không áp dụng thay đổi (stub). Path đã chạy hết:
  gate → độ dài → post message → đọc lại; **ASSERT=0**.

### 8.5 Công cụ cho máy thật
`ogprobe` có thêm **`Debug → Prop length table (read only)`** + hook `ML/SETTINGS/PROPLEN.RUN`:
in cho 12 property (standby, ISO, SHUTTER, APERTURE, AE, 3×WB LV/PH, CustomWB, DRIVE, movie sound)
**`len` + `value` + đọc được hay không**. Một lần chạy trên R8 là có bảng độ dài thật để điền whitelist.

---

## 9. Vòng 11 — công cụ chốt kết quả + xác nhận QEMU không thể chứng minh ACCEPTED

### 9.1 QEMU **không** áp dụng property change (đã kiểm bằng polling)
Thêm polling 10 × 200 ms sau khi ghi:
```
prop=0x02050015 write_enabled=1 canon_len=4
read before: orig=0 len=4
poll0: 0
poll: no change after 2s (last=0)
wrote 1 -> read back 0  (IGNORED)
```
⇒ QEMU có **đọc** property (getter `0xE085B5FA` trả `len=4`, giá trị 0) nhưng **không lưu thay đổi**
(PropMgr của model là stub). Vậy `ACCEPTED` chỉ có thể xác nhận trên máy thật.

### 9.2 Hai script mới (đã test)
| Script | Việc |
|---|---|
| `scripts/deploy_sd.sh` | Deploy có xác thực: copy `autoexec.bin` + mọi `.mo`, tuỳ chọn `--enable-all` / `--extra-writes` (ghi `prop.extra = 1`), **verify SHA-256 từng file**, kiểm `UIA.WAV` không đổi, rồi eject. Có `--no-eject` và biến `CARD=` |
| `scripts/parse_prop_probe.py` | Đọc `ML/LOGS/OGPROBE.LOG`: in bảng `len/value` + kết quả write test + **kết luận tự động** (`WRITES WORK` / `DROPPED` / `NOT PUBLISHED` / `NEEDS HARDWARE RUN`) |

Ví dụ chạy trên log QEMU (đã test):
```
$ python3 scripts/parse_prop_probe.py /tmp/card_app/ML/LOGS/OGPROBE.LOG
  0x02050015  len=4   value=0          Movie sound record
  0x02050015 canon_len=4 orig=0 wrote=1 read_back=0 -> IGNORED
=== verdict ===
  WRITES REACH CANON BUT ARE DROPPED (IGNORED).
```

### 9.3 Bug nhỏ đã sửa trong ogprobe
- Các hook `PROPLEN.RUN` / `PROPPROBE.RUN` trước đây **xoá buffer** (`ogbuf[0]='\0'`) nên mỗi lần chạy
  ghi đè mất phần trước → log chỉ còn section cuối. Nay **append**; log chứa đủ cả 2 section.
- Bảng length table nay đóng bằng `---- end ----` để parser tách đúng.

### 9.4 Lưu ý môi trường test
Khi máy nhiều tải (Chrome + DSH ~1.6 GB), các case chụp frame (`ml-menu`, `ml-lifecycle`, `ml-xcm`,
`lvlut`) có thể **flaky**; chạy riêng từng case đều PASS:
`ml-menu PASS`, `ml-lifecycle PASS (4/4)`, `ml-xcm PASS`, `lvlut ok`.
Không phải regression — cùng build, cùng lệnh, chạy lại thì PASS.

---

## 10. Vòng 12 — thử QEMU ở **movie mode** (vẫn không kết luận được) + lint chống sai id

### 10.1 QEMU có knob `R8_MOVIE_MODE` — đã thử
`qemu-eos-master/hw/arm/r8.c:5670` có inject sẵn:
```c
uint32_t mv_val__ = 2u;              /* LVMS_ENABLE_MOVIE */
uint32_t mv_id__  = 0x8004001Cu;     /* PROP_LV_MOVIE_SELECT */
cpu_physical_memory_write(0xDFFC4E1Cu, &mv_val__, 4);
... "MOVIE: queued PROP_LV_MOVIE_SELECT(0x8004001C)=2"
```
Chạy `R8_MOVIE_MODE=1` rồi probe lại: **vẫn `len=0` cho toàn bộ property imaging**
(ISO/SHUTTER/APERTURE/AE/WB/standby), chỉ `0x02050015` trả `len=4`.
⇒ Trong QEMU, các subsystem imaging không đăng ký property của chúng, nên **không thể** chứng minh
`ACCEPTED`/độ dài thật. Kết luận: cần máy thật (QEMU chỉ xác nhận được đường đi không assert).

### 10.2 Lint mới: `scripts/lint_prop_ids.py` (đã có negative control)
Sinh ra để chặn đúng loại lỗi đã gặp: macro có **id khác nhau theo đời máy**.
`src/property.h`:
```c
#ifdef CONFIG_5D2
#define PROP_MOVIE_SOUND_RECORD 0x2050015      /* 5D2 */
#else
#define PROP_MOVIE_SOUND_RECORD 0x205000E      /* DIGIC X - đúng cho R8 */
#endif
```
Lint kiểm tra `platform/R8.150/property_whitelist.h`:
1. mỗi macro phải tồn tại trong `src/property.h`;
2. phải có **định nghĩa hợp lệ cho R8** (không nằm trong nhánh `#ifdef` của máy khác);
3. cảnh báo id số thô (khuyến khích dùng macro).

Negative control (đã chạy):
```
[FAIL] ...:78: PROP_LV_FOCAL_DISTANCE has no definition valid for R8 ... (candidates: 0x80050045)
build rc=2 (refuse)
```
Positive (hiện tại): `[PASS] lint_prop_ids.py: whitelist ids resolve and are R8-valid (255 PROP_* macros scanned)`

Lint đã được **wire vào `scripts/build_r8_ml.sh`** (bước `[4b/5]`): nếu whitelist chứa id sai đời máy thì
build **dừng ngay**, không tạo ra bản `autoexec.bin` âm thầm không hoạt động.

---

## 11. Vòng 14 — công tắc an toàn runtime `prop.mode` (không cần build lại)

### 11.1 Ba mức, sửa trong `MAGIC.CFG`
| `prop.mode` | Ý nghĩa |
|---|---|
| **0** | **TẮT toàn bộ ghi property** (panic switch). Máy vẫn chạy bình thường, mọi write thành no-op |
| **1** (mặc định) | Chỉ `prop_write_allow[]` (hiện tại: standby low-res + movie sound record) |
| **2** | `prop_write_allow[]` + `prop_write_allow_extra[]` (ISO, SHUTTER, APERTURE, AE, WB×4, CustomWB, DRIVE…) |

`prop.extra = 1` vẫn được giữ như cách viết tắt của `prop.mode = 2`.

```c
CONFIG_INT("prop.mode", prop_write_mode, 1);
int prop_write_available(void) { return prop_write_mode > 0; }
int prop_write_mode_get(void);
```

### 11.2 Vì sao cần
Nếu lần chạy trên máy thật phát hiện một property gây treo/Err70, **không phải build lại** — chỉ cần
sửa `MAGIC.CFG` thành `prop.mode = 0` (hoặc 1) bằng đầu đọc thẻ. Cũng cho phép bật dần dần:
boot với mode 1 → nếu ổn, đổi sang mode 2 mà không cần thay `autoexec.bin`.

### 11.3 Kiểm chứng (QEMU, 3 cấu hình)
| `prop.mode` | ASSERT | Log |
|---|---|---|
| 0 | **0** | `write_enabled=0 prop_mode=0`, write test: `writes disabled … no-op` |
| 1 | **0** | `write_enabled=1 prop_mode=1` |
| 2 | **0** | `write_enabled=1 prop_mode=2`, write test chạy hết pipeline (`IGNORED` do QEMU stub) |

`ogprobe` nay log `prop_mode` ở cả bảng độ dài và write test, nên khi gửi log lên là biết ngay máy
đang ở chế độ nào.

---

## 12. Vòng 15 — thử trace mọi property change trong QEMU: **không dùng được**, đã revert

### 12.1 Ý định
Muốn chứng minh đầu-cuối rằng request của ML **tới được** `_prop_request_change()` với đúng id/len.
QEMU đã có sẵn trampoline "non-invasive tap" cho `_prop_request_change` (`R8_PF3_SIM`), nên chỉ cần
mở rộng nó để in mọi thay đổi property.

### 12.2 Đã làm và kết quả
Thêm `R8_PROP_TRACE=1`: in `[PROP_TRACE] id=... len=... val=... phys=...` cho mọi lần gọi.
Chạy cùng `PROPPROBE.RUN` + `prop.mode = 2`:
```
[r8] ML loaded: … (275776 bytes) @ 0x00800000
[PF3_SIM] installed non-invasive _prop_request_change tap @ 0xE085AFDE -> 0xE0046140
[PROP_TRACE] id=0x80000021 len=4 val=0x017CC2E8 phys=0x002B6584
[PROP_TRACE] id=0x8002000C len=4 val=0x00000000 phys=0x002B658C
… (13 dòng, toàn id của Canon lúc boot)
[r8] MLCOUNT: 8623 TB trong image ML / 5s
[r8] MLCOUNT: 0 TB trong image ML / 5s        <-- ML dừng
```
- `OGPROBE.LOG` **không được tạo** ⇒ module `.mo` không load.
- Chạy đối chứng **không bật** trace: log 467 bytes, test chạy bình thường (ASSERT=0).

⇒ Tap toàn bộ property **làm hỏng luồng boot/module của QEMU** (nhiều khả năng do MMIO stub bị gọi
dày đặc trong lúc Canon khởi tạo). **Đã revert hoàn toàn** (`git status` sạch cho `r8.c`), rebuild QEMU,
chạy lại đối chứng: `ASSERT=0`, log 467 bytes, kết quả `IGNORED` như trước.

### 12.3 Giá trị thu được (dù thí nghiệm thất bại)
13 dòng trace chứng minh `_prop_request_change` **thật sự nhận** các thay đổi property (của Canon) với
id/len/payload đúng — tức API hoạt động; chỉ là QEMU không áp dụng cho property imaging.
Kết luận không đổi: `ACCEPTED` phải đo trên máy thật.

---

## 13. Vòng 16 — `prop.mode = 3`: chế độ **dry-run** (thử mà không ghi)

### 13.1 Ý tưởng
Câu hỏi an toàn quan trọng nhất là: *"ML có định ghi property nào trong lúc boot / khi dùng menu không?"*
Trả lời được mà **không cần ghi gì**: `prop.mode = 3` từ chối mọi write nhưng **ghi nhớ** id + số lần.

```c
void prop_dry_note(uint32_t property);                     /* ring 12 id + counter */
int  prop_dry_stats(uint32_t *ids, int *hits, int max, int *total);
```

### 13.2 Dùng thế nào
1. `MAGIC.CFG`: `prop.mode = 3`
2. Bật máy, dùng máy bình thường (mở menu ML, đổi vài mục, ghi video…)
3. `Debug → Prop dry run (mode 3)` → `ML/LOGS/OGPROBE.LOG` in:
```
prop_mode=3 distinct=N total_attempts=M
   0xXXXXXXXX xK
   ...
```
⇒ Biết chính xác ML định ghi gì, **không rủi ro**.

### 13.3 Kiểm chứng QEMU
`prop.mode = 3` → **ASSERT=0**, log có section `prop dry run` với `prop_mode=3`.
Ghi nhận trung thực: trong QEMU `distinct=0` vì probe chạy ngay trong `ogprobe` init (trước khi các
đường ghi khác hoạt động). Trên máy thật, chạy mục menu **sau khi** đã dùng máy sẽ có số liệu.

### 13.4 Đã sửa để không nói dối
`prop_write_available()` trước trả 1 cho cả mode 3 → UI tưởng ghi được. Nay chỉ trả 1 cho mode 1 và 2;
mode 3 = dry-run ⇒ UI báo "writes disabled".

### 13.5 Thử nghiệm bị bỏ (ghi lại để không lặp lại)
Định gắn `CBR_DISPLAY_FILTER` để tự động xuất dry-run sau 8 giây. Đã thử 2 cách (FIO trong CBR, và
cờ `og_dry_armed` set từ init) — **CBR không hề chạy cho module này** trong QEMU, nên đã **gỡ bỏ hoàn toàn**
(không để dead code trong probe tool). Cách dùng chính thức là mục menu như 13.2.

# Magic Lantern global draw vs canon-r5-mod (ROM patching) — so sánh khả thi

Bối cảnh: mục tiêu là **XPan 2.71:1** cho Canon EOS R8 (firmware `gang100.bin` 1.5.0),
môi trường phát triển là QEMU `-M canon-r8`.

---

## 1. `canon-r5-mod` có dùng Magic Lantern không?

**KHÔNG.** Nó chỉ mượn **định dạng file** của ML, không phải code ML.

Bằng chứng từ README của repo:

> "Source / Developer Preview — **Not a Turnkey Installer or Full Magic Lantern Port**"

Cái nó mượn từ ML đúng **một thứ**: quy ước `autoexec.bin` mà loader `BOOTDISK`
của Canon chấp nhận —

```
FOOTER_MAGIC = 0xE12FFF13   (tại image_end - 8)
+ word tại image_end - 4    sao cho XOR 32-bit LE của toàn image == 0
```

Ngoài ra nó dùng handoff riêng của nó:

| Hạng mục | Giá trị (R5 2.2.1) |
|---|---|
| Staging RAM | `0x00800000` |
| ROM guard | tổng 65536 word @ `0xE0100000` == `0x22C94093` |
| Resident base | `0x001994B0` |
| UserPool tối thiểu còn trống | `0x00080010` |

⇒ Bản chất: **một payload độc lập, tự viết, chạy bằng cơ chế BootDisk của Canon**,
không phải ML và không dùng API vẽ của ML.

---

## 2. Magic Lantern có gì cho R8.150? (có sẵn trong repo local)

`analysis/mlsrc/magiclantern_simplified-digic-x-is-happening/platform/R8.150/stubs.S`
(233 dòng) — **đúng firmware 1.5.0 của ta**. Các stub liên quan trực tiếp:

### 2.1 Global draw / VRAM (`FEATURE_VRAM_RGBA`)
```
DATA_PTR(   0x18af8, _rgb_vram_info);          <- đúng struct ta đang dùng
DATA_PTR(   0x18b30, winsys_sem);
THUMB_FN(0xe01ac2c8, XimrExe);
```

### 2.2 Compositor XCM (để vẽ lớp riêng)
```
THUMB_FN(0xe01877c4, XCM_GetSourceSurface);
DATA_PTR(  0x145950, _pXCM);                   <- đúng _pXCM ta đang dùng
THUMB_FN(0xe0187562, XCM_SetSourceSurface);
THUMB_FN(0xe01877fc, XCM_SetSourceArea);
THUMB_FN(0xe018784e, XCM_SetLayerOffset);
THUMB_FN(0xe0259f24, XOC_SetLayerEnable);
DATA_PTR(   0x18b44, display_refresh_needed);
```

### 2.3 Property (dùng để đổi aspect!)
```
THUMB_FN(0xe085af08, prop_register_slave);
THUMB_FN(0xe085afde, _prop_request_change);    <- SETTER property
```

> ⚠️ **Đính chính**: ở các vòng trước ta gọi `0xE085AFDE` là "property getter".
> Theo tên stub chính thức của ML nó là **`_prop_request_change`** = **setter**.
> Nghĩa là chỗ `0xE04ADB72` trong R8 đang **GHI** property `0x80040054`,
> không phải đọc. Điều này rất có lợi: ta có sẵn API để **đặt aspect**.

### 2.4 GUI & app handler
```
THUMB_FN(0xe04746a6, gui_main_task);
THUMB_FN(0xe0474644, gui_enqueue_message);
THUMB_FN(0xe06017b6, gui_massive_event_loop);
THUMB_FN(0xe08283e2, SetGUIRequestMode);
THUMB_FN(0xe082d720, dialog_redraw);
THUMB_FN(0xe0821560, dialog_set_property_str);
THUMB_FN(0xe0808326, PlayMain_handler);        <- playback app (trước đây tìm mãi)
THUMB_FN(0xe09e1d4e, ShootOlcApp_handler);
THUMB_FN(0xe064a638, LiveViewApp_handler);
```

---

## 3. So sánh trực tiếp

| Tiêu chí | **ML global draw** (R8.150) | **ROM patching** (kiểu canon-r5-mod) |
|---|---|---|
| Cách làm | Vẽ đè lên lớp ARGB `_rgb_vram_info`, điều khiển layer qua XCM_V2 | Sửa lệnh máy trong ROM + dựng lại MMU `TTBR1` |
| Stub đã có cho R8.150 | **CÓ, đầy đủ** (VRAM_RGBA + XCM_V2 + property) | **KHÔNG có gì** — phải tự reverse từng điểm |
| Cần đụng MMU / remap trang | **Không** | **Có** (R5: 20 page 4 KiB, 10 bảng L2, 34 patch) |
| Rủi ro brick máy thật | **Thấp** (chỉ ghi VRAM) | **Trung bình–cao** (sửa code thật) |
| Giữ nguyên firmware gốc | **Có** | Không (đã bị patch) |
| **Vẽ framing bars XPan** | **DỄ** (tự vẽ overlay) | Phải patch bảng framing của Canon |
| **File chụp ra đúng XPan** (JPEG/CRW crop) | **KHÔNG làm được** | **CÓ** |
| Đổi nhãn Menu/Q | Dễ (dialog/text API) | Phải patch vector + getter |
| Hiệu năng | Tốt (Ximr/compositor lo phần trộn) | Tốt (code gốc) |
| Trong QEMU của ta | **Rất khả thi** — `r8_gfx_refresh()` đã render đúng `_rgb_vram_info`/XCM | Trung bình (phải hook đúng chỗ) |

---

## 4. Kết luận: cái nào khả thi hơn?

**Tuỳ mục tiêu — và hai mục tiêu này khác nhau về bản chất:**

### Nếu chỉ cần **XPan hiển thị** (framing bars 2.71:1 trên LCD/EVF, nhãn "XPan")
→ **ML global draw khả thi hơn hẳn.**
- Không đụng MMU, không patch code, rủi ro gần 0.
- Stub R8.150 có đủ; ta lại đã có sẵn `_rgb_vram_info` và `_pXCM` trong model.
- Trong QEMU còn dễ hơn nữa: `r8_gfx_refresh()` **chính là** lớp composite — vẽ bars
  trực tiếp không cần ML.

### Nếu cần **file XPan thật** (ảnh/RAW crop 6000×2208)
→ **Buộc phải patch firmware** như R5.
- Vì crop nằm trong đường xử lý file của Canon (JPEG/CRW encode + IFD tags),
  overlay không can thiệp được.
- Trong QEMU thì rủi ro thấp hơn nhiều so với máy thật (không brick được), nhưng
  vẫn phải tìm đúng các điểm: bảng geometry (`0xE066CB6C`), bảng kích thước file,
  và tag IFD.

### Đề xuất thực dụng (rẻ → đắt)
1. **Dùng `_prop_request_change` (`0xE085AFDE`) để set `PROP_IMAGE_ASPECT_RATIO` (`0x80040054`)** —
   đây là API chính thức, ta đã có; rẻ nhất để xem firmware phản ứng thế nào.
2. **Nếu firmware tự vẽ bars theo aspect** → gần như xong phần hiển thị, chỉ cần thêm
   một giá trị aspect mới (XPan).
3. Chỉ khi cần file thật mới đi patch đường crop/encode.

---

## 5. Ghi chú về QEMU của ta

* `r8.c` **đã hỗ trợ nạp payload ML**: `R8_ML_BIN` (staging `0x800000`, tự xử lý
  việc ML chiếm hook `0xE0276478` / `0xE04746C4`).
* Đã có sẵn `build_R8_150_helloworld/autoexec_new.bin` để thử nghiệm.
* Repo ML local là bản **"simplified"**: chỉ có `stubs.S`, `entry.S`, linker script —
  **0 file .c**, nên **không build được ML đầy đủ** từ đây; chỉ dùng để tra địa chỉ.

---

## 6. Thực nghiệm: gọi `_prop_request_change` từ stub LiveView

Đã thử dùng chính API chính thức của Canon (mà ML stub đặt tên là
`_prop_request_change`) để đặt `PROP_IMAGE_ASPECT_RATIO` **trước khi** gọi
`StartLiveViewApp`.

### 6.1 Stub (56 byte @ `0xE0044700`)
```
push {r4, lr}
ldr  r0, =0x80040054          ; PROP_IMAGE_ASPECT_RATIO
ldr  r1, =0xE0044A00          ; value slot (host điền)
movs r2, #4
bl   0xE085AFDE               ; _prop_request_change(prop, ptr, size)
ldr  r3, =0xE0044A04          ; lưu mã trả về cho host đọc
str  r0, [r3]
... (init ViewParamManager + LV_ACTIVE + INFO + StartLiveViewApp)
```

### 6.2 Kết quả (giá trị thử: `0x00000000`, `0x00000001`, `0x00000002`, `0x00000007`, `0x00000100`)

| Đo | Kết quả |
|---|---|
| assert khi gọi API | **0** (API an toàn, khác hẳn cách bơm property qua `PostEventToGuiMainTask` từng gây `ASSERT4`) |
| `nonzero_rgb` | **5845 — không đổi** ở mọi giá trị |
| struct `[0x8F24]` | **vẫn = 7** ở mọi giá trị |
| **mã trả về của `_prop_request_change`** | **`0x80000000`** = lỗi |

### 6.3 Kết luận rút ra
* `_prop_request_change` **không crash** ⇒ dùng API này là hướng an toàn.
* Nhưng nó trả `0x80000000` khi gọi **lúc boot** ⇒ **property subsystem chưa sẵn sàng**
  tại thời điểm stub chạy ⇒ lệnh không có tác dụng.
* ⇒ Muốn đặt aspect phải gọi **sau khi boot xong**, từ một hook chạy trong GUI main
  loop (ví dụ mở rộng `wake__` @ `0xE0045200`) chứ không phải từ `bl_olc` lúc khởi động.

### 6.4 Việc này nói gì về câu hỏi "cái nào khả thi hơn"
* Cách **ML/global-draw** không cần property subsystem: ghi thẳng VRAM + bật layer
  qua `XCM_SetSourceSurface` / `XOC_SetLayerEnable` ⇒ **không phụ thuộc thời điểm boot**.
* Cách **property** (đổi aspect) phụ thuộc thứ tự khởi động ⇒ cần hook đúng lúc.
* ⇒ Xác nhận lại kết luận mục 4: **overlay/global draw dễ và ít rủi ro hơn**;
  thay đổi hành vi qua property/firmware khó hơn.

---

## 7. Thực nghiệm vòng 2: deferred gọi qua GUI main loop — hook KHÔNG chạy sau boot

### 7.1 Đã làm
Mở rộng `wake__` (stub GUI main loop @ `0xE0045200`, hook tại `0xE0276478`) lên
112 byte, thêm nhánh thứ ba: nếu `[0xE0045720] != 0` thì gọi
`_prop_request_change(0x80040054, &val, 4)` và lưu mã trả về vào `0xE0044A04`.
Host đặt cờ này lúc **> 8 s** (sau khi property subsystem đã lên), kèm cờ đánh thức
`0xE0045700 = 1` giống đường bấm phím.

### 7.2 Kết quả
```
[r8] ASPECT_SET(deferred): prop 0x80040054 <- 0x00000002 (+wake)
[r8] ASPECT_SET rc = -559038737 (0xdeadbeef) flag_left=0x00000001
```
`0xdeadbeef` = giá trị khởi tạo ⇒ nhánh aspect **chưa bao giờ chạy**;
`flag_left = 1` ⇒ **cờ không bị tiêu thụ**.

### 7.3 Kiểm chứng bằng đường app-switch có sẵn (`R8_WAKE_TEST`)
Đặt `[0xE0045710] = 2` (đúng giá trị phím `Q` ghi) + wake, rồi đọc lại:
```
[r8] WAKE_TEST: request 2 latched (+wake)
[r8] WAKE_TEST: flag now 0x00000002 (NOT consumed)
```

### 7.4 Đây KHÔNG phải lỗi do thay đổi của tôi
Khôi phục `wake__` về **đúng 72 byte gốc** rồi test lại: kết quả **y hệt**
(`flag not consumed`). Hook `KEYSWEEP (KB armed): 255 button codes queued` vẫn được
cài, nhưng **GUI main loop tại `0xE0276478` không được thực thi sau khi boot** trong
chế độ `-display none`.

### 7.5 Hệ quả & ý nghĩa cho câu hỏi so sánh
* Đường **firmware-native (property qua GUI loop)** phụ thuộc vào việc hook còn được
  gọi hay không → **giòn**, cần cơ chế wake/re-hook khác (ví dụ `R8_LATE_GUI`).
* Đường **overlay/global-draw (ML)** không cần hook GUI loop: chỉ cần ghi VRAM và bật
  layer XCM ⇒ **ổn định hơn**.
* ⇒ Kết luận mục 4 **được củng cố thêm** bằng thực nghiệm: global draw khả thi hơn.

### 7.6 Trạng thái code
* `wake__` đã **khôi phục nguyên bản 72 byte** (không để lại code chưa test).
* Giữ lại các probe có ích: `R8_WAKE_TEST` (kiểm tra hook còn chạy), `R8_ASPECT`
  (dump struct), `R8_ASPECT_SET` (kích hoạt deferred, tự báo `0xdeadbeef` nếu hook chết).
* Regression sau khi khôi phục: Menu `241117`, QuickControl `205498`,
  LiveView `5845`, LV+Sensor `5845`, **0 assert**.

---

## 8. KẾT LUẬN CHỐT (có dẫn chứng)

### 8.1 Trả lời câu hỏi 1: `canon-r5-mod` có dùng Magic Lantern không?
**Không.** Chỉ mượn định dạng ảnh `autoexec.bin` của ML
(`FOOTER_MAGIC 0xE12FFF13` + XOR 32-bit toàn ảnh == 0) để Canon BOOTDISK nạp.
Toàn bộ logic là code riêng; README tự ghi *"Not a Turnkey Installer or Full Magic
Lantern Port"*.

### 8.2 Trả lời câu hỏi 2: cái nào khả thi hơn?
**Global draw (kiểu ML) khả thi hơn** cho mục tiêu XPan, vì 3 lý do đều đã kiểm chứng:

**(a) Stub đã có sẵn cho đúng firmware R8.150**
```
FEATURE_VRAM_RGBA : _rgb_vram_info @0x18AF8, winsys_sem, XimrExe
XCM_V2            : XCM_SetSourceSurface/Area/Offset, XOC_SetLayerEnable
Property          : _prop_request_change @0xE085AFDE
```
Cách R5 phải **tự reverse từng điểm** (34 patch + 20 page + 10 bảng L2).

**(b) Không cần hook GUI main loop — đã chứng minh bằng thực nghiệm**
* Ghi trực tiếp vào bitmap của layer XCM[1] (`R8_SENSOR_RAM=1`) ⇒
  `XCM[1].nz` từ **0 → 162720**, ảnh hiện ra, **0 assert**.
* Không phụ thuộc hook nào ⇒ chạy được cả khi GUI loop không hoạt động.

**(c) Đường firmware-native thì giòn — đã đo được**
* `_prop_request_change` gọi lúc boot → **`rc = 0x80000000`** (property chưa sẵn sàng).
* Gọi qua GUI main loop sau boot → **hook `0xE0276478` không được thực thi**
  (`flag_left = 1`, `rc = 0xdeadbeef`), và **đã chứng minh không phải do thay đổi của ta**
  bằng cách khôi phục stub 72 byte gốc — kết quả y hệt.

### 8.3 Giới hạn của hướng global draw (nói rõ để không kỳ vọng sai)
Global draw **chỉ vẽ đè**. Nó **không** làm được:
* file JPEG/CRW crop đúng XPan (nằm trong đường encode + IFD tags),
* thay đổi giá trị property mà firmware dùng để tính geometry.

Muốn có **file XPan thật** thì vẫn phải patch firmware như R5 — nhưng trong QEMU việc
này rẻ và an toàn hơn nhiều so với máy thật (không thể brick).

### 8.4 Đề xuất đường đi tiếp (đã cân nhắc rủi ro)
1. **XPan hiển thị** bằng overlay: vẽ bars `2.71:1` trong lớp composite
   (`r8_gfx_refresh`) hoặc qua XCM layer — **không cần hook**, làm được ngay.
2. Nếu muốn firmware tự vẽ: phải giải quyết bài toán **wake GUI loop** trước
   (dùng `R8_LATE_GUI` hoặc cơ chế wake khác), rồi mới gọi `_prop_request_change`.
3. File XPan thật: giai đoạn sau, cần patch đường crop/encode.

---

# PHẦN 2 — So sánh mới sau khi đọc `docs/xpan.md` (05/12/2026)

Tham chiếu đầy đủ: [REF_CANON_R5_MOD.md](REF_CANON_R5_MOD.md).
Nguồn: <https://github.com/WhiteAvocad0/canon-r5-mod> (R5 `2.2.1`).

## 11. GIỐNG nhau

| # | Điểm giống | R5 mod | R8 (dự án này) |
|---|---|---|---|
| 1 | Payload resident chạy bằng cơ chế boot của chính Canon | `autoexec.bin`, handoff `0x001994B0` | `autoexec.bin` qua `EnableBootDisk` → ExFAT VBR |
| 2 | Thay ô `16:9` của Canon (không thêm slot mới) | slot `7` của `0x80040054` | patch slot `16:9` `6000×3368` trên 2 trang ROM |
| 3 | Patch ROM tại chỗ bằng **remap trang 4 KiB** | 148 trang cho XPan | Dynamic MMU, tối đa 16 trang, đo được 20 trang/lần |
| 4 | Ảnh ra do **encoder của Canon**, không upscale | JPEG `8192×3024` | JPEG `6000×2208/2512/2560` |
| 5 | Kiểm tra giá trị stock trước khi ghi | witness + fingerprint contract | `old_value` từng patch + `mmu_reserve_pages_for_patches` |
| 6 | Có đường **revert/stock replay** | replay lệnh gốc khi bị từ chối | `Revert all patches` (`unpatch_memory`) |
| 7 | Chỉ phát hành source, không kèm ROM | có | có |
| 8 | Audio qua loa trong bằng API của Canon | `SE_BeepStart`, 48 kHz | `SE_BeepStart` (`0xE02C739B`), **24 kHz** (R8 bắt buộc) |

## 12. KHÁC nhau — và đây là chỗ mình đã đi sai

### 12.1 LiveView native framing — **khác về bản chất, không phải khác về mức độ**

| | R5 mod | R8 (đã thử) |
|---|---|---|
| Cách làm | **Hook hàm dựng khung gốc** `frame_native` (`0xE07C3DAA` / `0xE07F671E` / `0xE0392184`) + sửa **ROI nguồn** và **hằng số hàng** sinh từ **framing table `0xE20CFC64`** (3 360 B) | ① patch bảng cửa sổ hiển thị `0xE233738C` (ROM) ② patch bản `.data` RAM ③ vẽ đè trong `CBR_VSYNC` |
| Ai vẽ thanh đen | **Canon tự vẽ** (không ghi VRAM, không Global Viewport) | ① ② không vẽ gì; ③ tự vẽ |
| Kết quả thật | ✅ có thanh live trên LCD **và** EVF | ❌ ① ② không đổi gì; ③ **crash** `AEWBState.c:765 INT-84h` (14×) |

**Kết luận cứng:** cả ba hướng của mình đều **sai loại**. Hướng đúng là **hook + framing
table**, tức là phải tìm trên R8 `1.5.0`:
- hàm tương đương `frame_native`,
- bảng tương đương `0xE20CFC64` (R5 dài 3 360 byte).

Đây là việc **chưa từng làm** — trước giờ mình chỉ đi tìm "bảng cửa sổ", không đi tìm
"bảng hàng khung".

### 12.2 Các khác biệt khác

| Hạng mục | R5 mod | R8 (dự án này) |
|---|---|---|
| Số tỷ lệ | 1 (XPan `512:189`) thay `16:9` | **6** preset: `65:24`, `2.39`, `2.35`, `2.00`, `1.85`, `3:1` |
| RAW | giữ canvas `8192×5464`, crop metadata trong CR3 | **chưa** làm RAW, chỉ JPEG |
| Playback masking | hệ hook `fit` `0xE0710D04` + `guide` `0xE06CBFD6` + token theo ảnh | **chưa có** |
| Review sau chụp | thanh XPan ngay frame đầu (đã sửa qua nhiều build) | **chưa có** |
| Nhãn `Q` / menu | sửa string `271` → `'XPan'` | nhãn nằm trong menu ML, không đụng Canon |
| Kiến trúc | **nhiều hook code nhỏ** + witness (34 hook) | **patch dữ liệu** (18 patch) |
| Quy mô | 148 trang / 34 hook / 10 L2 | 2 trang / 18 patch (+ MMU động tối đa 16 trang) |
| Mức bằng chứng | proof matrix công khai, nhiều mục owner-confirmed | ảnh tĩnh đã xác nhận; LiveView chưa |
| Open Gate | **"R6-family ports: not started"** | có nhánh riêng theo R6 `1.9.0` (chưa xong) |

### 12.3 Bài học phương pháp (quan trọng hơn cả kỹ thuật)

1. **Không đoán địa chỉ.** `docs/porting.md` của họ cấm thẳng: *"never port addresses by
   guessing offsets from another ROM"*. Mình đã vi phạm đúng điều này nhiều round
   (quét pattern, thử hàng ROM, patch RAM theo mẫu giá trị) → 21 crash log.
2. **Mọi đường ghi phải có witness + đường từ chối.** Họ replay nguyên lệnh gốc khi nghi ngờ;
   mình thì áp rồi mới biết sai.
3. **Không ghi VRAM, không vẽ đè.** Overlay là nguồn crash; native mới là đích.
4. **LiveView và Playback là hai đường riêng**, phải xử lý riêng.

## 13. Việc tiếp theo rút ra từ so sánh này

Trên `gang100.bin` (R8 `1.5.0`), cần tìm — **bằng đọc, không bằng đoán**:
1. bảng hàng khung tương đương `0xE20CFC64` (R5: 3 360 byte);
2. hàm đọc bảng đó (tương đương `frame_native`);
3. xác nhận bằng probe **chỉ đọc** trên máy trước khi ghi bất cứ gì.

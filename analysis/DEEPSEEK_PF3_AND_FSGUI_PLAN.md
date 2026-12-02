# Kế hoạch kỹ thuật cho DeepSeek: Spec `.pf3` chuẩn Canon, Sửa lỗi `fsgui` an toàn cho máy thật & Tạo `.pf3` 3D LUT

> **Mục tiêu tài liệu:** Giao đầy đủ thông số đã verify từ binary chính chủ Canon (`EdsCFParse`, `MLib`) và từ codebase R8 (`ml_build_r8_150`) để thực thi chính xác **không phải đoán**.
> **Tuyệt đối tuân thủ các quy tắc an toàn ở Mục 4** — KHÔNG chạy bản `autoexec.bin` có `LCD_Palette` hiện tại trên máy R8 thật!

---

## Mục 1: Đặc tả định dạng `.pf3` chuẩn Canon (Ground-Truth từ `EdsCFParse.bundle` & `MLib.bundle`)

Toàn bộ dữ liệu dưới đây được disassemble trực tiếp từ thư viện chính chủ Canon trên máy Mac này (không suy đoán):
- **`EdsCFParse`:** `/Applications/Canon Utilities/EOS Utility/EU3/EOS Utility 3.app/Contents/PlugIns/EdsCFParse.bundle/Contents/MacOS/EdsCFParse`
  - Mach-O Universal binary; **slice `arm64`** nằm tại file offset `0x9C000`, size `0x8E650`.
- **`MLib`:** `/Applications/Canon Utilities/EOS Utility/EU3/EOS Utility 3.app/Contents/PlugIns/MLib.bundle/Contents/MacOS/MLib`

### 1.1. Header 12 byte (Big-Endian `'MM'`, KHÔNG mã hóa)
Xác minh từ `CEdsFileParserPSE::Initialize(CEdsStream*)` (`arm64` @ `0x14520`):

| Offset | Kiểu | Giá trị / Ý nghĩa |
|---|---|---|
| `+0x00` | `uint16 BE` | **`0x0000`** (bắt buộc bằng `0`; nếu `!= 0` → trả mã lỗi `0x2C`) |
| `+0x02` | `uint16 BE` | **Version:** `0x2000`/`0x2001` = PF2 (`CPseInterfaceVer2`); **`0x3000`/`0x3001`** (hoặc `0x30xx` / `0x40xx`) = **PF3** (`CPseInterfaceVer3`) |
| `+0x04..+0x07` | `char[4]` | Magic **`"PSP\0"`** (`50 53 50 00`) |
| `+0x08` | `uint32 BE` | **`body_len`** — độ dài phần thân đã mã hóa bắt đầu từ `+0x0C` |

> **Lưu ý:** Header `"PF3\0"` little-endian ở `lut2pf3.py` cũ là sai định dạng và bị `EdsCfpCreateRefFromUserBuffer(..., 0x2E504633, ...)` từ chối ngay với mã lỗi `0x2C`.

### 1.2. Mã hóa XOR phần thân (`CipherBuffer` / `DecipherBuffer`)
Xác minh từ `__Z12CipherBufferPhmm` (`0x28D8`) & `__Z14DecipherBufferPhmm` (`0x295C`) trong `EdsCFParse`:
- Áp dụng đối xứng (XOR tự nghịch đảo) cho `buf[12 .. 12 + body_len)` với **tham số vị trí khởi đầu = `12`** (`0x0C`):

```python
# i = 0 .. body_len - 1 (tương ứng file offset 12 + i)
out[i] = data[i] ^ tableA[(12 + i) % 512] ^ tableB[(12 + i) % 513] ^ 0x37
```

- **`tableA` (512 byte):** arm64 VA `0x4F160` → file offset `0x9C000 + 0x4F160 = 0xEB160`, 16 byte đầu: `f1779e9719717defd72c58a482223724`
- **`tableB` (513 byte):** arm64 VA `0x4F360` → file offset `0x9C000 + 0x4F360 = 0xEB360`, 16 byte đầu: `5b02b7075b5e8bb5e6f97f9807d7d79c`
- **Chu kỳ khóa:** `512 * 513 = 262,656` byte.
- **Quan trọng:** Khi viết tool Python, đọc `tableA` (512 B) và `tableB` (513 B) **động từ binary `EdsCFParse` trên máy** thay vì hardcode bảng hằng vào repo git.

### 1.3. Cấu trúc bản ghi TLV sau khi giải mã (`CPseItem::Deserialize` @ `0xE48C`)
Hàm `Initialize` gọi `CPseInterfaceVer3::Deserialize(body, body_len, 0x4D4D)` với byte order **`0x4D4D` (`'MM'`, Big-Endian)**. Mỗi item gồm:

```c
// Header 8 byte Big-Endian, tiếp theo là `length` byte payload (mỗi phần tử BE theo data_type)
struct PseItemHeader {
    uint16_t tag_id;     // PseDataID (Big-Endian)
    uint16_t data_type;  // 0x0002 = uint8[] / ASCII string
                         // 0x0003 = uint16[] (BE trong file -> host khi get)
                         // 0x0004 = int32[] / uint32[] (BE trong file -> host khi get)
                         // 0xFFFF = raw opaque bytes
    uint32_t length;     // số byte payload phía sau
};
```

### 1.4. Toàn bộ 31 tag `PseDataID` của PF3
Trích từ `CPseInterfaceVer3::serializeItem` (`0x529C8`), `SetMandatoryItem` (`0x52A44` / `0x52A6C`), `DefaultCreator::tbl` (`0x50050`), và các hàm `CProfileMaker`:

| Nhóm | Tag ID | Type (`PseDataType`) | Kích thước mặc định / Nội dung |
|---|---|---|---|
| **Metadata** | `0x1002` | `2` (`u8[]`) | Tên Picture Style (`char[32]`, Caption) |
| | `0x1008` | `0xFFFF` | Thông tin/cờ phụ |
| | `0x100A`, `0x100D` | `2` (`u8[]`) | Chuỗi thông tin tác giả / chú thích |
| | `0x1054`, `0x1055`, `0x1080` | `4` (`i32[]`) | Metadata PSE / cờ *Disable subsequent editing* |
| **Base Style & Mono** | `0x1009` | `3` (`u16`) | **Base Picture Style ID** (`0x81` Standard, `0x82` Portrait, `0x83` Landscape, `0x84` Neutral, `0x85` Faithful, `0x86` Monochrome, `0x87` Auto, `0x88` Fine Detail) |
| | `0x100C` | `3` (`u16`) | Cờ Monochrome / Filter / Toning |
| **Sliders cơ bản (PF2+PF3)** | `0x1030` | `4` (`i32`) | Sharpness Strength |
| | `0x1031` | `4` (`i32`) | Contrast |
| | `0x1032` | `4` (`i32`) | Saturation |
| | `0x1033` | `4` (`i32`) | Color Tone |
| **Sliders mới (CHỈ PF3)** | `0x1034` | `4` (`i32`) | **Sharpness Fineness** |
| | `0x1035` | `4` (`i32`) | **Sharpness Threshold** |
| **Tone Curve** | `0x1011`, `0x1012` | `4` (`i32`) | Cờ kích hoạt Gamma / Tone curve |
| | `0x1018`, `0x1019` | `4` (`i32[75]`) | Bảng Gamma / Tone curve (`300` byte mỗi tag — `GetGammaData`) |
| **Color Matrix** | `0x1021`, `0x1029` | `4` (`i32[3][20]`) | Color Matrix sRGB (`0x1021`) & AdobeRGB (`0x1029`), `240` B (`GetMatrixData`) |
| **Specific Colors** | `0x1023`, `0x102B` | `4` (`i32[]`) | Selective color (sRGB / AdobeRGB — `GetPartialInfoData`) |
| **6-Axis Color (CHỈ PF3)** | `0x1060` | `4` (`i32`) | Cờ / chế độ mở rộng PF3 |
| | `0x1061`, `0x1062` | `4` (`i32[]`) | **Six Color-Axes** HSL (`GetPartialInfo6AxisData`) |
| **Internal Partial (CHỈ PF3)** | `0x1063`, `0x1064`, `0x1065` | `4` (`i32[]`) | `GetCanonInternalColorPartialInfoData` |
| **3D LUT (CHỈ PF3)** | **`0x1070`** | `3` (`u16[]`) | **3D LUT không gian sRGB** (`tagPSE_FILE_LUT`) |
| | **`0x1071`** | `3` (`u16[]`) | **3D LUT không gian AdobeRGB** (`tagPSE_FILE_LUT`) |

- **Mandatory items (`SetMandatoryItem::typeCommon` @ `0x52A6C`):** `0x1009`, `0x1002`, `0x100C`, `0x1022`, `0x102A` (trong đó `0x1022` / `0x102A` là bảng Lucky/Lacky đã biên dịch cho camera do `CProfileMakerPF3` tự sinh khi build `PROP_DEVICE_DATA`).

### 1.5. Cấu trúc nhị phân chính xác của 3D LUT (`tagPSE_FILE_LUT`, tag `0x1070` / `0x1071`)
Xác minh từ `CProfileMaker::GetLutFileParam` (`EdsCFParse` @ `0x1F78C`) và `_MLIBcalcLuckyFromFileLUT` (`MLib` @ `0x145BC`):

```c
// Lưu trong file .pf3 với data_type = 0x0003 (uint16[] Big-Endian).
// Khi EdsCFParse đọc vào RAM sẽ chuyển sang endianness của host:
struct tagPSE_FILE_LUT {
    uint16_t bit_depth;  // [x0 + 0] vd: 12 -> chuẩn hóa bằng (1 << bit_depth) - 1 = 4095.0
    uint16_t channels;   // [x0 + 2] = 3 (R, G, B)
    uint16_t grid_size;  // [x0 + 4] = N (vd: 33 -> lưới 33 x 33 x 33)
    uint16_t data[];     // [x0 + 6] gồm N * N * N * channels phần tử uint16 trong [0, 4095]
                         // Tổng size = 6 + 33^3 * 3 * 2 = 215,628 bytes
};
```

Cách `CProfileMakerPF3::MakeLackyTableFrom3DLut()` (`EdsCFParse` @ `0x370AC`) biên dịch xuống camera:
1. Gọi `GetLutFileParam(1, ...)` (`0x1070` sRGB) và `GetLutFileParam(2, ...)` (`0x1071` AdobeRGB).
2. Gọi `_MLIBcalcLuckyFromFileLUT`: chuẩn hóa từng giá trị `u16` qua `ldexp(1.0, bit_depth) - 1.0`, chạy `_calcLuckyFromLUT` để resample thành bảng màu phần cứng:
   - DSLR cũ (vd 6D): `9×9×9` hoặc `10×10×10` (`PackLuckyTable_J`).
   - Mirrorless DIGIC X / dòng R (vd R8): **`17×17×17`** (`4913` điểm — `MakeLackyTable17G` / `MakeSecondLuckyTable17G`).
3. **Trên máy ảnh:** DIGIC X ISP áp bảng 3D LUT này **trực tiếp từ dữ liệu cảm biến 14-bit RAW → YUV** trong phần cứng (`0 ms` CPU, có tác dụng cho cả LiveView, EVF, JPEG, Video), trong khi **file RAW `.CR3` 14-bit gốc hoàn toàn nguyên vẹn**.

---

## Mục 2: Phase 1 — SỬA KHẨN CẤP `fsgui` & `bmp.c` (An toàn cho máy R8 thật!)

### Các lỗi nghiêm trọng cần sửa ngay
1. **LỖI #1 (Gây crash/treo máy R8 thật):**
   - `ml_build_r8_150/platform/R8.150/stubs.S:203` khai báo `DATA_PTR(0x0, LCD_Palette)` (**NULL!**).
   - Hiện tại `ml_build_r8_150/src/bmp.c:519` và `ml_build_r8_150/modules/fsgui/gui/fsg_ml.c:54,97,119,154` đang đọc/ghi `LCD_Palette[3 * color + 2]` — tức là **đọc/ghi thẳng vào vùng RAM vật lý `0x000003C8 .. 0x00000B98`** (ATCM / biến kernel thấp của DryOS)! Trong QEMU không nổ do `0x0` ghi được, nhưng **lên máy R8 thật sẽ panic/treo ngay**.
2. **LỖI #2 (Vì sao nền `fsgui` vẫn cam-nâu `#A33800`):**
   - `ml_build_r8_150/modules/fsgui/fsgui.c` **chưa từng gọi `fsg_chrome_init()`**. Vì vậy các index chrome `240..246` đọc ra `alpha == 0`, rớt về `indexed2rgbLUT[4]` = **`0xFFA33800`** (cam-nâu — đã đo trực tiếp trên `analysis/fsgui_color_fixed.png`!).
3. **LỖI #3 (Sai chuẩn YUV trong `bmp.c:531-533`):**
   - `fsg_ml.c` đóng gói `U/V` dạng signed, còn `bmp.c` lại trừ `128` theo unsigned → sai màu; đồng thời hoàn toàn thừa thãi trên DIGIC X vốn chạy **RGBA trực tiếp**.

### Các bước thực hiện chính xác

1. **Sửa `ml_build_r8_150/src/bmp.h` & `ml_build_r8_150/src/bmp.c`:**
   - Trong `src/bmp.c`: đổi `indexed2rgbLUT[RGB_LUT_SIZE]` thành **`static uint32_t indexed2rgbLUT[256]`**, giữ nguyên 80 phần tử đầu (`0..79`), phần `80..255` mặc định là `0x00000000` (hoặc `0xFF404040` ở những slot chưa gán — dùng `0` ở runtime nếu chưa init, hoặc fallback `indexed2rgbLUT[4]` khi `color >= 256` — thực ra `uint8_t` luôn `< 256`, nên để `80..255` khởi tạo `0xFF404040` hoặc giữ `if (indexed2rgbLUT[color] == 0 && color >= RGB_LUT_SIZE) return indexed2rgbLUT[4];` để an toàn debug).
   - **XÓA SẠCH** đoạn đọc `LCD_Palette[3 * color + 2]` và YUV→RGB trong `indexed2rgb(uint8_t color)`! Chỉ cần:
     ```c
     uint32_t indexed2rgb(uint8_t color)
     {
         return indexed2rgbLUT[color];
     }
     ```
     (hoặc nếu muốn cảnh báo slot chưa nạp: với `color >= RGB_LUT_SIZE` nếu `indexed2rgbLUT[color] == 0` trả `0xFF404040`).
   - Thêm hàm mới và khai báo trong `src/bmp.h` (gắn `extern` để `.sym` export cho module):
     ```c
     void bmp_set_palette_rgba(uint8_t idx, uint32_t argb)
     {
         if (idx >= RGB_LUT_SIZE)
         {
             indexed2rgbLUT[idx] = argb;
         }
     }
     ```
     *(Kiểm tra `R8_150.sym` sau khi build phải có symbol `bmp_set_palette_rgba`!)*

2. **Sửa `ml_build_r8_150/modules/fsgui/gui/fsg_ml.c`:**
   - Bọc dưới `#ifdef FEATURE_VRAM_RGBA`: giữ một mảng tĩnh `static uint32_t fsg_pal_saved_rgba[256];` trong module để save/restore nếu cần, và cho `fsg_pal_write()`, `fsg_chrome_init()`, `fsg_chrome_reset()`, `fsg_pal()`, `fsg_pal_reset()` gọi trực tiếp:
     ```c
     bmp_set_palette_rgba((uint8_t)entry, 0xFF000000u | (uint32_t)(rgb & 0x00FFFFFF));
     ```
   - **TUYỆT ĐỐI KHÔNG** chạm `LCD_Palette` hay `EngDrvOut` trong nhánh `#ifdef FEATURE_VRAM_RGBA`!

3. **Sửa `ml_build_r8_150/modules/fsgui/fsgui.c`:**
   - Gọi **`fsg_chrome_init();`** ở đầu `fsgui_draw_task()` (sau khi chờ `while (!display_is_on() || !bmp_is_on()) msleep(100);` nếu cần) để toàn bộ màu chrome `240..246` (`FSG_BG`, `FSG_BG_DEEP`, `FSG_PANEL`…) được nạp đúng ARGB.
   - Gọi `fsg_chrome_reset();` và `fsg_pal_reset();` khi task kết thúc / `fsgui_deinit()`.

4. **Rebuild & Kiểm chứng bắt buộc:**
   - Chạy `./scripts/build_r8_ml.sh` (cập nhật `build_R8_150_menu/autoexec.bin` và `sd_card/ML/MODULES/R8_150.sym`), sau đó rebuild `fsgui.mo` vào `/tmp/r8_fsgui_sd/ML/MODULES/fsgui.mo`.
   - Kiểm tra an toàn tĩnh:
     - `grep -n "LCD_Palette" ml_build_r8_150/src/bmp.c` → **KHÔNG còn** trong `indexed2rgb()`.
     - `arm-none-eabi-nm ml_build_r8_150/modules/fsgui/fsgui.mo | grep -E "LCD_Palette|EngDrvOut"` → **0 hit**!
   - Chụp thử `fsgui` ra `/tmp/fsgui_fixed_rgba.png` (KHÔNG để file ảnh debug mới trong `analysis/`!), kiểm tra bằng Python pixel nền `(100, 200)` phải là màu tối đúng thiết kế `FSG_BG` (KHÔNG phải `0xa33800`!).
   - Chạy `./scripts/test_r8_suite.sh` → phải đạt **`Summary: PASS=7 FAIL=0`**.

---

## Mục 3: Phase 2 — Viết & kiểm chứng `scripts/pf3_tool.py` (Tạo `.pf3` nhúng 3D LUT chuẩn Canon)

Mục tiêu: Đọc file `.cube` 3D LUT (17³/33³/65³) → resample 33×33×33 12-bit → đóng gói chuẩn container `.pf3` thật của Canon → **verify round-trip qua chính thư viện `EdsCFParse` của Canon**.

### 3.1. Tạo `scripts/pf3_tool.py`
Hỗ trợ tối thiểu 3 subcommand:
- `decode <input.pf3>` — Đọc header 12-byte BE (`0x0000`, `ver`, `"PSP\0"`, `body_len`), giải mã XOR bằng `tableA`/`tableB` lấy runtime từ `EdsCFParse`, liệt kê toàn bộ TLV items (`tag_id`, `type`, `len`, giá trị đọc được, kích thước `tagPSE_FILE_LUT` nếu có `0x1070`/`0x1071`).
- `encode --cube <in.cube> --name "<Name>" [--base 0x84] -o <out.pf3>` — Tạo file `.pf3` chuẩn Canon:
  - Resample `.cube` sang lưới `33×33×33`, 3 kênh, 12-bit (`0..4095`). Lưu ý kiểm tra **thứ tự trục (`R` chạy nhanh nhất → `G` → `B`, hay ngược lại)** dựa theo hàm `_MLIBcalcLuckyFromFileLUT` + đối chiếu với `_calcLuckyFromLUT` để không bị đảo kênh!
  - Ghi header BE `00 00 30 00 50 53 50 00 <body_len BE>` + mã hóa XOR phần TLV body.
- `verify <input.pf3>` — Gọi `EdsCFParse` qua `ctypes`:
  1. `EdsCfpCreateRefFromUserBuffer(buf, len, 0x2E504633, 0, &ref)` → phải trả **`rc == 0`**.
  2. Thử set model ID nếu cần (`EdsCfpSetPropertyData` / check `CPseInterfaceVer3::GetUserPictureStyleData`) rồi đọc `PROP_DEVICE_DATA (0x01000203)`.

### 3.2. Kiểm tra điều kiện để `EdsCFParse` kích hoạt `MakeLackyTableFrom3DLut()`
Trước khi chốt danh sách tag trong `encode`:
1. Disassemble `CPseInterfaceVer3::GetUserPictureStyleData` (`0x38924`) và `CProfileMakerPF3::MakeLackyTableFrom3DLut` (`0x370AC`) trong `EdsCFParse` (`arm64` slice) để kiểm:
   - Các tag bắt buộc phải có khi `.pf3` mang 3D LUT (`0x1002`, `0x1009`, `0x100C`, `0x1070`, `0x1071`, có cần `0x1060` hoặc `0x1018`/`0x1019` không?).
   - Điều kiện `GetModelID()` trong `MakeLackyTableFrom3DLut` (`0x370F4..0x37220`): R8 / mirrorless dùng Model ID nào, và tag nào kích hoạt nhánh `MakeLackyTableFrom3DLut` thay vì `MakeLackyTableFromSeed`?
2. **Kiểm chứng chéo (BẮT BUỘC):**
   - Tạo 2 file `.pf3`: một file dùng **Identity `.cube`**, một file dùng **B&W hoặc Warm LUT** (ví dụ `/Users/tungdl/Documents/MagicLatern/magiclantern/modules/film_sim/tools/warm_negative.cube`).
   - Cho cả 2 đi qua `EdsCFParse` lấy `PROP_DEVICE_DATA`:
     - Cả 2 phải trả `rc == 0` khi parse (`EdsCfpCreateRefFromUserBuffer`).
     - Bảng `PROP_DEVICE_DATA` xuất ra giữa Identity và Warm/B&W **phải khác nhau rõ rệt** ở vùng payload LUT (chứng minh `MakeLackyTableFrom3DLut` thực sự đọc `0x1070`/`0x1071` của mình chứ không bỏ qua!).

---

## Mục 4: Nghiên cứu read-only cho bước sau & Guardrails

### 4.1. Kiến trúc Hybrid cho Canon EOS R8 (bước kế tiếp sau `.pf3`)
- **Màu sắc (3D LUT + Tone Curve):** Chạy bằng phần cứng ISP qua `.pf3` nạp vào `User Def. 1–3` bằng EOS Utility (**0% rủi ro brick**, **0 ms CPU**, ăn cả LiveView/EVF/JPEG/Video, giữ `.CR3` RAW nguyên vẹn).
- **Grain & Halation (nếu làm sau này trên máy thật):** Dùng in-shutter YUV hook ngay trước bộ nén JPEG phần cứng (ước lượng `~50–120 ms` cho Grain NEON và `~150–350 ms` cho Grain+Halation trên R8 Cortex-A9 + L2 PL310, so với `~1–2 s` trên 6D).
- **Việc read-only trên `gang100.bin` (nếu còn dư thời gian):**
  1. Disassemble quanh `0xE0135E30` (`Retry JpegEncode`) và tham chiếu tới `JpegEncSetIOAddress` (`0xE09193F4`) để ghi lại bảng thanh ghi/struct truyền buffer YUV full-res.
  2. Ghi chú rõ hàm clean L1 + L2 cache PL310 (`0xC1100730` — đã audit trong `analysis/ZICO_ARCHITECTURE.md`) cần gọi trước khi nhả buffer cho JPEG DMA.

### 4.2. Guardrails bắt buộc cho DeepSeek
1. **KHÔNG** đụng `qemu-eos-master/` trừ khi thật sự cần thiết.
2. **KHÔNG** ghi đè `sd_card/` gốc với module thử nghiệm (`fsgui.mo`/`.en` giữ ở `/tmp/r8_fsgui_sd`); chỉ cập nhật `sd_card/ML/MODULES/R8_150.sym` và `build_R8_150_menu/autoexec.bin` sau khi build sạch `bmp.c` + `bmp.h`.
3. **KHÔNG** để rác file ảnh/script trong `analysis/` — mọi ảnh test `fsgui_*.png` mới phải xuất vào `/tmp/`, và nhớ dọn các PNG thử nghiệm thừa (`ab_*.png`, `fsgui_*.png`, `gd_*.png`) hoặc kiểm tra `git status` gọn trước khi kết thúc.
4. **TUYỆT ĐỐI KHÔNG** dereference các symbol stub `0x0` như `LCD_Palette`.
5. **KHÔNG** tự ý chạy `git push`.

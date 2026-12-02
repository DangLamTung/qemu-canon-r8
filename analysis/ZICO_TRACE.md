# ZICO_TRACE — Phân tích Zico Firmware, Font Canon & `DrawStringCore` ABI

> **Nguồn kiểm chứng:** `qemu_model/flash/gang100.bin` (64 MB, ánh xạ tại `0xE0000000`), disassemble Thumb-2 bằng `capstone`.

---

## 1. Trace `Load_Zico` (`0xE010A990`) & `EnableZicoAccess` (`0xE010070A`)

### 1.1. Luồng gọi thực tế trong `gang100.bin`
| Thành phần | Địa chỉ ROM | Chi tiết |
|---|---|---|
| Chuỗi `"Load_Zico"` | `0xE010AC28` | Tham chiếu PC-relative `adr r0, #0x288` tại **`0xE010A99C`** |
| Hàm `Load_Zico` | `0xE010A990` | Tạo/lấy semaphore `"Load_Zico"`, gửi RPC `0x40E00000` qua `0xE03F42FC`, đăng ký `0xE0109F7D` qua `0xE03F43C6`, chờ semaphore `0x1388` ms, gọi `0xE011847C`, `0xE03F43D8`, rồi set flag `0x40000000` qua `0xE0109EC2`. |
| Chuỗi `"ERR:EnableZicoAccess"` | `0xE01009F8` | Tham chiếu PC-relative `adr r2, #0x2e0` tại **`0xE0100716`** (trong `Main::Startup.c`, assert line `0xBEA`). |
| Hàm `EnableZicoAccess` | `0xE03F44D4` | Gọi ngay trước `0xE0100716` (`bl #0xe03f44d4` @ `0xE010070A`). |
| Hàm nạp Zico (`ZicoKick.c`) | `0xE0409852` | `"Graphic::ZicoKick.c"` / `"ZicoKick/ZicoKick.c"`: khởi tạo clock/bus/VRAM Zico, chép các blob firmware Zico từ flash vào IRAM/DRAM Zico rồi giải phóng reset. |

### 1.2. Các blob Zico firmware tách được từ `gang100.bin`
Trong `0xE0409852..0xE0409A8A`, hàm `memcpy` nội bộ `0xE04097C2(dst, src, len)` được gọi cho 3 blob liên tiếp trong `gang100.bin`:

| Blob | Địa chỉ bảng mô tả (Flash) | Địa chỉ payload (Flash) | Kích thước | Đích nạp Zico | File đã trích xuất |
|---|---|---|---|---|---|
| **Zico IRAM/Boot** | `0xE1DDD6EC` (`w0=0xBFF20000, w1=0x7440`) | `0xE1DDD6F8` (`0xE1DDD6F4`..) | `0x7440` (29,760 B) | `0xBFF20000` | `analysis/zico/zico_iram.bin` |
| **Zico Vectors** | `0xE1DE4B34` (`w0=0xBFF00000, w1=0x86D0`) | `0xE1DE4B3C` | `0x86D0` (34,512 B) | `0xBFF00000` | `analysis/zico/zico_vec.bin` |
| **Zico Main FW** | `0xE1DED20C` (`w0=0x80000000, w1=0x13BA80`) | **`0xE1DED214`** | **`0x13BA80` (1,292,928 B)** | **`r7 + 0x000000` (Zico DRAM base)** | **`analysis/zico/zico_fw.bin`** |

- Header tại `0xE1DED214` (`zico_fw.bin`): 16 byte đầu `00 00 00 00  01 00 00 00  02 00 00 00  03 00 00 00`, sau đó là bảng bitmask `0000 0001 0003 0007 ...` và toàn bộ hệ điều hành DryOS Xtensa của Zico (`"I'm ZicoAppMain"`, `"Dry[ZICO]> "`, `"SflwWrp*"`, `"JediWrapper*"`, `"9SLICE STROKE"`, `"RptrDrv*"`).
- Lưu ý: `zico_fw.bin` không nén — chuỗi và bảng SFNT (`FFCC`, `ttcf`, `loca`, `glyf`, `cmap`, `COLR`, `CPAL`, `head`, `hhea`, `hmtx`) đọc trực tiếp được.

---

## 2. Font Canon thật trong `gang100.bin`

Dù không có `OTTO` (OpenType CFF) không nén, Zico dùng **TrueType (SFNT `0x00010000`)** qua lớp `SflwWrp*` (`SflwWrpLoadFontOnMem` @ `0xE0A8CBE4` ← `WINSYS_InstallFont` @ `0xE0A43084` ← bảng 14 font @ `0xE137C12C`).

Quét vùng `0xE3800000..0xE4000000` của `gang100.bin` tìm được **7 file TrueType (`.ttf`) hoàn chỉnh, không nén**, đã tách ra `analysis/zico/fonts/`:

| # | Địa chỉ Flash | Kích thước | Số bảng | Tên font (`name` table ID=4) | File trích xuất |
|---|---|---|---|---|---|
| 0 | `0xE3A4A188` | 202,176 B | 18 | `sw04SJArabic` | `analysis/zico/fonts/canon_font_00_0xE3A4A188.ttf` |
| **1** | **`0xE3A7B74C`** | **41,288 B** | **19** | **`CU-Gothic-BET6-Fixed-ASCII`** | `analysis/zico/fonts/canon_font_01_0xE3A7B74C.ttf` |
| **2** | **`0xE3A85898`** | **324,936 B** | **17** | **`ICP2gaijiVer6`** | `analysis/zico/fonts/canon_font_02_0xE3A85898.ttf` |
| 3 | `0xE3AD4DE4` | 105,280 B | 19 | `sw04SJHindi` | `analysis/zico/fonts/canon_font_03_0xE3AD4DE4.ttf` |
| **4** | **`0xE3B0DBC0`** | **186,860 B** | **17** | **`CUD Gothic`** | `analysis/zico/fonts/canon_font_04_0xE3B0DBC0.ttf` |
| 5 | `0xE3B3B5B0` | 9,666 B | 13 | `ICP2_GAIJI` (COLR/CPAL) | `analysis/zico/fonts/canon_font_05_0xE3B3B5B0.ttf` |
| 6 | `0xE3B61138` | 57,600 B | 19 | `sw02SJThai-DB` | `analysis/zico/fonts/canon_font_06_0xE3B61138.ttf` |

### Bảng mapping cỡ chữ trong ROM (`0xE137BE84..0xE137BFF0`)
Mỗi entry `size_delta` (`-3..+2`) trong bảng cài đặt font (`0xE137C12C`) map sang fixed-point `16.16` (px trên canvas `1024×540`):
- Nhóm 0 (`0xE137BE84`): `-3→25px`, `-2→28px`, `-1→34px`, `0→40px`, `+1→42px`, `+2→44px`
- Nhóm 2 (`0xE137BEE4`): `-3→28px`, `-2→32px`, `-1→38px`, `0→44px`, `+1→46px`, `+2→48px`
- Nhóm 3 (`0xE137BF14`): `-3→28px`, `-2→32px`, `-1→39px`, `0→45px`, `+1→48px`, `+2→50px`
- Bảng style/height theo `style_id` nằm tại `0xE1B17E2C` (stride 10 byte).

### Khuyến nghị cho Bước 1.4
- **Nhánh B+ (dùng chính TTF Canon thật vừa tách!):** Dùng Python (`Pillow` / `fontTools`) đọc trực tiếp **`CUD Gothic`** (`canon_font_04_0xE3B0DBC0.ttf`) + **`CU-Gothic-BET6-Fixed-ASCII`** + **`ICP2gaijiVer6`** để sinh bảng glyph anti-aliased 8-bit alpha (`r8_font_aa.h`) cho các cỡ chữ thật đo được ở Bước 1.2 (và map các ký tự Gaiji/PUA của Canon như `•`, `±`, `°`, `→`, icon quay phim…). Cách này vừa **dùng 100% nét chữ Canon thật** từ ROM, vừa không cần nhúng cả bộ rasterizer TrueType/FreeType vào QEMU.

---

## 3. ABI đầy đủ của `DrawStringCore` (`0xE027DCB8`)

Tại đầu hàm `0xE027DCB8`:
- `push.w {r0..r8, sb, sl, fp, lr}` (13 thanh ghi = `0x34` B) + `sub sp, #0x84` ⇒ tổng frame = `0xB8` B.
- `[sp + 0x84]`..`[sp + 0x90]` là `r0..r3` ban đầu; `[sp + 0xB8 + 4*i]` là `[caller_sp + 4*i]`.

| Tham số | Vị trí lúc vào hàm | Kiểu / Ý nghĩa | Bằng chứng disassembly |
|---|---|---|---|
| `arg0` | `r0` (`[sp+0x84]`) | `int32 x` | `0xE027DCD2`, `0xE027DD28` |
| `arg1` | `r1` (`[sp+0x88]`) | `int32 y` | `0xE027DCDC`, `0xE027DD28` |
| `arg2` | `r2` (`[sp+0x8C]`) | `int32 box_w` | `0xE027DCD8`, `0xE027DD2E` |
| `arg3` | `r3` (`[sp+0x90]`) | `int32 box_h` | `0xE027DCDE`, `0xE027DD2E` |
| `arg4` (`s0`) | `[caller_sp + 0x00]` (`[sp+0xB8]`) | `const char *str` (UTF-8 / ký tự điều khiển Canon) | `0xE027E05A`: `bl #0xe098eac8`, `0xE027E062`: `bl #0xe0a8d1ee` |
| `arg5` (`s1`) | `[caller_sp + 0x04]` (`[sp+0xBC]`) | `uint32 style_id` (tra bảng `0xE1B17E2C` để lấy shadow/outline/color) | `0xE027E106`: truyền vào `0xE027D982` |
| `arg6` (`s2`) | `[caller_sp + 0x08]` (`[sp+0xC0]`) | `uint32 fg_color` (ARGB8888, đi qua `0xE027D04E` điều chỉnh alpha/channel) | `0xE027DDE0..0xE027DDF4` |
| `arg7` (`s3`) | `[caller_sp + 0x0C]` (`[sp+0xC4]`) | `uint32 align_h` (`0` = left, `1` = center, `2` = right) | `0xE027DEC4..0xE027DECE`, `0xE027DF12..0xE027DF32` |
| `arg8` (`s4`) | `[caller_sp + 0x10]` (`[sp+0xC8]`) | `int32 x_pad / margin` | `0xE027E02C`, `0xE027E080` |
| `arg9` (`s5`) | `[caller_sp + 0x14]` (`[sp+0xCC]`) | `uint32 rotate` (`0` = 0°, `1` = -90°, `2` = +90°) | `0xE027DD1E..0xE027DD26`, `0xE027DEDA..0xE027DEF2` |
| `arg10` (`s6`) | `[caller_sp + 0x18]` (`[sp+0xD0]`) | `const AttrStruct *attr` (`+0`: mode, `+1`: bold/style, `+2`: fg/bg mode, `+3`: fit_mode `1..3`, `+4`: `uint16 max_w`) | `0xE027DCC2`: `ldr r4, [sp, #0xd0]`, `0xE027DD0E..0xE027DD14` |
| `arg11` (`s7`) | `[caller_sp + 0x1C]` (`[sp+0xD4]`) | `const FontDesc *font` (`+0`: `font_id`, `+4`: `explicit_px`, `+8`: `uint8 pt_size`, `+9`: `int8 size_delta`) | `0xE027DD7C`, `0xE027DE52`, `0xE027DC84..0xE027DCB4` |

**Lưu ý quan trọng:** Stub `zico_cmd6__` hiện tại ([cpu-exec.c:971](file:///Users/tungdl/Documents/qemu-r8/qemu-eos-master/accel/tcg/cpu-exec.c#L971)) chỉ copy 3 word stack (`s0..s2`) vào `r8_zico_regs[5..7]`, nên **chưa truyền `fg_color` sang `r8_zico_draw_text`**, và **mất toàn bộ `align_h`, `rotate`, `attr`, `font_desc`** (`s3..s7`).

---

## 4. Kết quả Dump Lệnh Zico thật (`R8_ZICO_DUMP=1`, Bước 1.2)

Chạy headless 12s trên cả 2 màn hình (`asserts=0` cả hai):
- **Menu (`R8_OPEN_MENU=1 R8_TABID=9`)**: `analysis/zico_menu_cmds.txt` — 5,553 dòng (`cmd1=190`, `cmd2=1253`, `cmd3=400`, `cmd4=0`, `cmd5=0`, `cmd6=136`).
- **OLC (`R8_OPEN_MENU=2`)**: `analysis/zico_olc_cmds.txt` — 6,156 dòng (`cmd1=334`, `cmd2=720`, `cmd3=400`, `cmd4=0`, `cmd5=0`, `cmd6=0`; OLC vẽ toàn bộ chữ `"P"`, `"AUTO"`, `"-3 2 1"`, `"ONE SHOT"` bằng sprite `cmd3` `0x000C9999`).
- Không có sprite nào bị overflow `R8_SPR_MAX_PATHS`/`R8_SPR_MAX_SC` hay có opcode `>= 0x10` (`Overflows=0, hi_op>=0x10=0`).

### 4.1. Nguyên nhân #1 (chính): Đọc nhầm `0x2222` làm `(otx, oty)` → gây lệch toàn bộ icon, tụt `y=522` trên OLC & tụt `FHD` trên Menu
`r8_zico_draw_sprite()` đọc `blob[off+8..9]` (`hw[4]`) thành `otx = tx / 4.0f` và `blob[off+10..11]` (`hw[5]`) thành `oty = ty / 4.0f`. Thực tế trong dump:
1. **Dạng 12-byte (`2222 000c ... 8000`):** xuất hiện `143` lần ở các khung **9-slice `0xCC20`** trên OLC (`0xe3814e58`, `0xe38149fc`). `hw[5] = 0x8000` (`-32768`) bị dịch thành **`oty = -8192.0`**, làm tọa độ sau transform nhảy lên `y = -8579.3 .. -3387.2` khiến **219 lần `r8_fill_edges` bị `[DROPPED]`** (mất toàn bộ khung bo góc trên OLC).
2. **Dạng 16-byte (`2222 0010 <w1> 0000 <flags> <mode> <w6> <w7>`):**
   - `hw[4]` luôn là **`0x00C1` (193)** hoặc **`0x0081` (129)** (word cờ), **không phải `tx`**. Code hiện tại cộng **`otx = +48.2`** (hoặc `+32.2`) vào mọi sprite:
     - Trên **Menu**: đẩy toàn bộ icon thanh tab (`SPRITE #1..#6`) lệch phải **`+8.7 px`** (`48.2 × 36/200`), ví dụ `SPRITE #6` `dst=(179,35)` → `post.x = 188.4`.
     - Trên **OLC**: đẩy icon đáy `SPRITE #106` lệch phải **`+13.0 px`** (`dst.x=175` → `post.x=190.7`).
   - `hw[5]` là **`0x0200` (512)** trên block nền/bóng hoặc `0x0000`, **không phải `ty`**. Code cộng **`oty = +128.0`**:
     - **Gây lỗi `y=522` trên OLC:** `SPRITE #106` (`0xe39af58c`, `dst=(175,445, 54×54)`) nằm hoàn toàn trong khung `y=30..509`, nhưng `oty=+128.0` kéo nó xuống `+34.56 px` thành **`post.y = 482.3..522.8`** (tụt ra ngoài mép dưới `y=509`). Tương tự `SPRITE #10` (`dst=(436,452, 40×40)`) bị kéo xuống `477.6..513.6`.
     - **Gây lỗi `FHD` tụt dưới `ALL-I` trên Menu:** `SPRITE #7` (`FHD`, `0xe3988814`, `dst=(566,148, 62×40)`, `cw=310, ch=200`) có block 1 (`@0x4f4`) mang `hw[5]=0x0200` → `oty=+128.0` kéo xuống `+25.6 px` (`post.y = 175.6..209.6`), tụt khỏi hàng `148.0..172.5` của `ALL-I` (`SPRITE #8`).

### 4.2. Nguyên nhân #2: Sai định dạng màu `0xBBB1` (`0xRRGGBBAA` vs `0xAARRGGBB`) → gây icon thành khối trắng đặc
Tất cả thẻ `0xBBB1` trong cả Menu lẫn OLC chỉ dùng 2 màu: `0xffffffff` (400 lần) và **`0x000000ff`** (140 lần trong OLC, 20 lần trong Menu).
- Theo chuẩn OpenVG (`0xRRGGBBAA` little-endian), `0x000000ff` là **màu ĐEN đục (`R=0, G=0, B=0, A=255`)**.
- `r8_span_fill()` lại hiểu `c.color` là **ARGB (`sa = argb >> 24`)**, nên `0x000000ff >> 24 == 0` → **trong suốt 100%, bỏ vẽ hoàn toàn**.
- Kết quả: Ở các icon 2 lớp trên OLC (`SPRITE #15`, `#16`, `#17`, `#10`, `#106`), lớp 1 vẽ tấm nền trắng (`0xffffffff`), còn lớp 2 vẽ hình icon màu đen (`0x000000ff`) đè lên trên thì **bị tàng hình**, để lại toàn bộ là **khối chữ nhật trắng đặc**. (Đồng thời viền đen quanh chữ `FHD` / `A-SLOW ON` trên Menu cũng mất).

### 4.3. Nguyên nhân #3: Text Menu (`cmd6`) — `...ISO speed settings` & tham số font thật
- Trong `zico_menu_cmds.txt`, chuỗi `"...ISO speed settings"` và `"... Auto slow shutter"` có 3 byte đầu là **`EE 9A 9B`** — chính là mã UTF-8 của ký tự Private Use Area **`U+E69B`** (biểu tượng máy quay trong font `ICP2gaijiVer6`). Bộ lọc từng byte ASCII ở `r8.c:5214` biến 3 byte này thành 3 dấu chấm `"..."`.
- Các tham số thật từ `DrawStringCore` trên Menu:
  - Ô text: chiều cao chuẩn `box_h = 52` (`360×52`, `268×52`, `542×52`, `628×52`), `fg = 0xffffffff`, `align = 0` (trái), `rot = 0`, `attr = [00 02 02 01/00 maxw=0]`.
  - `style_id` dùng các giá trị `{20, 335, 661, 753, 3952..3965, 6117, 7913}`.
  - `r8_zico_draw_text()` hiện dùng font 8×8 nhân 2 (`16px`), bỏ qua `fg_color`, `align_h`, và không giải mã UTF-8 (`U+E69B`).

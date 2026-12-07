# Kế hoạch chi tiết: Port Live View 3:2 Full-Screen & Playback in-camera cho Canon EOS R8 `1.5.0` Open Gate (`3840×2560`)

**Ngày:** 2026-12-07  
**Nền tảng đã đạt được:** Quay thật `MVI_7374.MP4` (`3840×2560`, 25p, H.264 High L6.1, 136.6 Mbps, 0 crash), đã vá xong dải tím `HIVSHD` (`0xE0D75D38`) và Digital IS Standard (`p=5` + `rec[20]`).  
**Mục tiêu kế tiếp:**
1. Mở trần `MAX_PATCHES` (`64 → 96`) để có dư 32 slot ROM sạch.
2. **Live View 3:2 Full-Screen** (hiện toàn bộ chiều cao 3:2 trên LCD/EVF/HDMI, hết letterbox 16:9 và giảm/hết tearing).
3. **Playback in-camera** cho clip `3840×2560` (xem lại ngay trên R8 không bị báo *"Cannot play back image"* hay treo máy).

---

## GIAI ĐOẠN 0 — Mở ngân sách patch ROM (`MAX_PATCHES: 64 → 96`)

**Lý do:** `ogate` hiện đang dùng đúng **`64/64`** slot ROM. Mọi patch ROM mới (cho LV `Y2V` hoặc Playback) hoặc bật lại `xpan_mmu` sẽ bị `E_PATCH_TOO_MANY_PATCHES` nếu giữ 64.

**Thay đổi chính xác (2 file core):**
- `ml_build_r8_150/src/patch.h:127`: `#define MAX_PATCHES 64` → `#define MAX_PATCHES 96`.
- `ml_build_r8_150/src/patch.c:476`: `#if MAX_PATCHES != 96` + bổ sung `PATCH_ENTRY(64)..PATCH_ENTRY(95)` vào `patch_menu`.
- **Chi phí RAM:** `+32 × sizeof(struct patch) ≈ 1.5 KB` BSS (an toàn tuyệt đối, R8 còn >980 KB free).
- **Kiểm chứng:** `build_r8_ml.sh` (`audit 24/24`), `OGATE_DOT2.RUN` (QEMU `0` panic), `num_patches = 64/96`.

---

## GIAI ĐOẠN 1 — Live View 3:2 Full-Screen (LCD / EVF / HDMI)

### Hiện trạng đo được trên R8 thật (`clip2160 [LV]` & `[REC]`)
1. **Khi đang quay (`REC`):**
   - `PostDev` (`og_crop_copy`, từ `0xE2262FE4 / 0xE2263444`) đang cắt cửa sổ hiển thị `y = 200, h = 2160 → 1024×576` (tỷ lệ 16:9) gửi sang `Gracca` / LCD.
   - `DevPathParam` (`0xE1042D58`, bản RAM copy `og_devpath_copy`) vẫn giữ `+0xB4 = 1024, +0xB8 = 576` (và `+0x14 = 2048, +0x18 = 576`).
2. **Khi chờ quay (`Movie LV standby, rec = 0`):**
   - `MvPostDevelop` đang chạy **`p = 10` (`0xE2263D24`: `1920×562`)** (Digital IS Off) hoặc **`p = 11` (`0xE2263E34`: `2000×562`)** (Digital IS On) — đều là đường preview 16:9 nửa chiều cao.
   - `OrcaController` nhận `+e4 = 1920, +e8 = 562`.
3. **Tầng cửa sổ hiển thị LCD/EVF (`.data` RAM):**
   - Đã định vị sẵn bảng cửa sổ màn hình trong `.data` RAM (`delta = 0xE2314898`):
     - `900×600` (LCD 3:2): `ROM 0xE233735C..0xE2337374` → **`RAM 0x00022AC4..0x00022ADC`**
     - `900×506` (LCD 16:9 letterbox): `ROM 0xE233742C..0xE2337434` → **`RAM 0x00022B94..0x00022B9C`**
     - `1024×682` (3:2): `ROM 0xE2337544` → **`RAM 0x00022CAC`**
   - Tầng `Y2V` (`og_disp_words` trên R6: ép `mode=0, aspect=0` sang cửa sổ Photo 3:2) nằm trong cụm `Display::DispVramCtrlPanel.c` (`0xE01FC760`) / `DispVramCtrl.c` (`0xE021426C`).

### Lộ trình triển khai 3 bước (từ an toàn → hoàn chỉnh)

| Bước | Nội dung kỹ thuật | Slot ROM | Rủi ro |
|---|---|---|---|
| **1A — Khảo sát tĩnh bảng cửa sổ LV** | Disassemble reader của `RAM 0x00022AC4..0x00022CAC` (`900×600` vs `900×506` vs `1024×682`) và `Display::DispVramCtrlPanel.c` (`0xE01FC760`) + `DispVramCtrlEvf.c` (`0xE01D0E84`) để tìm đúng điểm chọn 16:9 vs 3:2 trên LCD/EVF/HDMI (twin của R6 `og_disp_words` & `CONFIG_LV_DISPLAY_WINDOW`). | 0 | Rất thấp (chỉ đọc ROM) |
| **1B — Full 3:2 LCD khi đang REC** | Trong **RAM copy có sẵn** (`0` slot ROM):<br>1. `og_crop_copy`: đổi `+0x04 = 0, +0x0C = 2560` (thay vì `y=200, h=2160`) và `+0x14 = 682` (hoặc `680`/`684`, kiểm tra yêu cầu chia hết cho 2/4/8 của `Gracca`) thay vì `576`.<br>2. `og_devpath_copy`: đổi `+0xB8 = 682` (thay vì `576`) nếu `Gracca` / `DispVramCtrl` đọc từ đây.<br>3. Vá cửa sổ hiển thị `900×506 → 900×600` trong `.data` RAM (hoặc twin `og_disp_words` 2 word ROM) để tắt 2 dải đen trên/dưới LCD. | 0–2 | Thấp (revert sạch khi tắt OG) |
| **1C — Full 3:2 khi Movie Standby LV (`rec = 0`)** | Soi `PostDev p = 10` (`0xE2263D24`, `1920×562`) & `p = 11` (`0xE2263E34`, `2000×562`) + đường `MvDevelop` standby tương ứng (`1920×562` → `1920×640` hoặc trỏ sang cấu hình 3:2 giống `p = 20` `1920×1280`). **Chỉ làm sau khi 1B đã chạy ngon trên máy thật**, tránh làm vỡ đường LV standby ổn định hiện tại. | 0–2 | Trung bình (cần check buffer LV standby) |

### Ghi chú về tearing ngang ở giữa LV
- Sau khi 1B chạy ổn, kiểm tra xem tearing có tự giảm khi `og_crop_copy` không còn cắt lệch giữa 2 tile hay không. Nếu vẫn còn do `m7[0x01].cnt = 2` (vì Region 4 chỉ còn `77.33 MB`), cân nhắc phương án chỉ giảm `cnt` khi bắt đầu REC hoặc giữ `cnt = 2` ở REC (MP4 không bị tearing) và `cnt = 3` ở LV standby.

---

## GIAI ĐOẠN 2 — Playback in-camera cho clip Open Gate (`3840×2560`)

### Khám phá quan trọng vừa tìm được trong ROM R8
Bản phân tích cũ (`R6_PLAYER_PORT_PLAN.md`) đã xác nhận 7 mảnh từ R6 (`P2b` đã có ở Patch #1 `0xE0B195BA`; `P2/K/T/W/R/D/N/F` ở `MovPlayer*` R8 mềm dẻo hơn R6), **NHƯNG bỏ sót module tương thích riêng của R8**:

- **`MovieDS::MovPlayerCompati_K487.c`** (`0xE0904990`):
  - Giữ **2 bảng whitelist `(3840, 2160)`** (stride `0x24 = 36` byte, `+0x04 = W`, `+0x08 = H`):
    - Bảng 1: **`0xE1388994`** (literal `@0xE09049E4`)
    - Bảng 2: **`0xE1388BB0`** (literal `@0xE09049CC`)
  - Khi gặp clip `3840×2560`, nhiều khả năng hàm đối chiếu trong `MovPlayerCompati_K487.c` so `H == 2160` và trả về *"Cannot play back image"* trước cả khi vào `MovPlayerDec`!

### Lộ trình triển khai 4 bước (an toàn, opt-in, không bao giờ làm hỏng playback clip thường)

| Bước | Nội dung kỹ thuật | Slot ROM | Kiểm chứng |
|---|---|---|---|
| **2A — Test baseline trên máy thật (0 code)** | Thử bấm nút **PLAY** mở `MVI_7374.MP4` ngay trên R8 (với Patch #1 đang bật và đang tắt) để xem chính xác Canon phản ứng thế nào: (i) hiện dấu `?` / *"Cannot play back"*, (ii) đen màn hình, hay (iii) crash (`CRASH*.LOG`). Đây là dữ liệu vàng tránh vá thừa. | 0 | Biết chính xác điểm chặn đầu tiên |
| **2B — Soi & mở cổng `MovPlayerCompati_K487.c`** | Disassemble `0xE0904800..0xE0904B00` quanh 2 literal `0xE09049CC / 0xE09049E4`:<br>- Nếu là vòng lặp đối chiếu `W == entry.W && H == entry.H`: có thể cho phép `H <= 2880` khi `W == 3840` (1–2 word ROM), **hoặc** copy 2 bảng `0xE1388994 / 0xE1388BB0` sang RAM và thêm/nới entry `3840×2560` (2 literal ROM).<br>- Giữ 100% nguyên vẹn cho mọi clip ≤ 2160 dòng. | 1–2 | Mở được `MVI_7374.MP4` không bị từ chối |
| **2C — Kiểm tra bộ đệm Decode & Resize (`MovPlayerDec` / `MovPlayerRsz` / `MovPlayerMemory`)** | Chỉ sau khi qua được 2B:<br>- Kiểm tra `MovPlayerMemory.c` (`0xE0946248`) xem buffer decode cho size-index 3 (`3840`) cấp bao nhiêu MB (`4096×2176` vs `4096×2560`). Nếu thiếu bộ nhớ (đứt/treo khi decode 2560 dòng), port đúng mảnh `N` (giảm số frame decode `6 → 4` hoặc cấp lại kích thước frame buffer cho clip `H > 2160` giống R6).<br>- Kiểm tra `MovPlayerRsz.c` (`0xE0918510`) xem ORCA resize khi phát lại có bị tràn chiều cao `> 2160` không (nếu có thì áp cơ chế đọc cách dòng `pitch 2w, rows h/2` như mảnh `D` của R6, chỉ kích hoạt khi `H > 2160`). | 0–6 (chỉ vá nếu thực tế cần) | Phát mượt `MVI_7374.MP4` + tua/pause/thoát PLAY không crash |
| **2D — Kiểm tra hiển thị 3:2 trong Playback & hồi quy clip thường** | - Kiểm tra clip `3840×2560` hiển thị đúng tỷ lệ 3:2 (không bị méo sang 16:9).<br>- Bắt buộc test hồi quy với **clip 4K 16:9 thường** và **clip FHD 16:9 thường** trong cả 2 trạng thái: Open Gate ON và Open Gate OFF (tính năng playback nên hoạt động độc lập, mở được clip Open Gate kể cả khi Open Gate đang OFF như R6). | 0–2 | Clip OG 3:2 + clip thường 16:9 đều phát mượt 100% |

---

## Thứ tự thực hiện đề xuất (ngắn gọn, ít lượt rút thẻ nhất)

1. **Lượt test 1 (ngay khi bạn cắm thẻ lại):** Deploy bản `ogate.mo 049e23b5…` đã build sẵn → bạn test 3 việc cùng 1 lần rút thẻ:
   - Quay 1 clip Digital IS = Off → kiểm tra **hết đường tím `Y = 2190..2262`** chưa.
   - Quay 1 clip Digital IS = Standard → kiểm tra **Digital IS Open Gate** chạy chưa.
   - Bấm nút **PLAY** thử mở `MVI_7374.MP4` trên R8 → ghi nhận kết quả thực tế cho **Bước 2A**.
2. **Lượt code tiếp theo (song song trong 1 lần build):**
   - Tăng `MAX_PATCHES: 64 → 96` (Giai đoạn 0).
   - Soi & cài **Bước 1A + 1B** (LV 3:2 full-screen khi REC + cửa sổ LCD `900×600`).
   - Soi & cài **Bước 2B** (`MovPlayerCompati_K487.c` mở cổng playback `3840×2560`).
3. **Lượt hoàn thiện cuối:**
   - **Bước 1C** (LV standby `rec = 0` full 3:2) + **Bước 2C/2D** (nếu playback cần chỉnh buffer/resize sau khi qua 2B) + bật lại các module `.en` cũ của bạn (`audiose`, `batt_v`, `fsgui`, `xpan_mmu`).

---

# TIẾN ĐỘ THỰC HIỆN (round 2026-12-07 11:5x)

## ✅ GIAI ĐOẠN 0 — HOÀN TẤT
- [`ml_build_r8_150/src/patch.h:127`](../ml_build_r8_150/src/patch.h#L127): `MAX_PATCHES 64 → 96`
- [`ml_build_r8_150/src/patch.c`](../ml_build_r8_150/src/patch.c): `#if MAX_PATCHES != 96` + `PATCH_ENTRY(64)..PATCH_ENTRY(95)`
- [`scripts/test_og_modules.sh:296`](../scripts/test_og_modules.sh#L296): assertion `MAX_PATCHES=64` → `=96`
- Kết quả: `lint 16/16 PASS` · `build_r8_ml.sh` **audit 24/24 PASS** · `test_og_modules.sh` **PASS** · `test_r8_suite.sh lv` **PASS**
- Hash build mới: `autoexec.bin 600ac00ce814…` · `ogate.mo 491087bba243…` · `R8_150.sym 023b887a2841…`
- **Ngân sách patch: giờ còn dư 32 slot ROM** (ogate dùng 64/96).

## ✅ GIAI ĐOẠN 1B — ĐÃ CÀI (chờ test máy thật)
Thêm config `ogate.lvfull` (mặc định **1**), sửa `ogate_postdev_apply()` trong
[`ogate.c`](../ml_build_r8_150/modules/ogate/ogate.c):

| Trường crop | Stock | Trước (1B cũ) | Bây giờ (`lvfull=1`) |
|---|---|---|---|
| `+0x04` (src y) | 0 | `(th-2160)/2 = 200` | **0** |
| `+0x0C` (src h) | 2160 | 2160 (center crop) | **`th` = 2560** |
| `+0x14` (dest h, LCD) | 576 | 576 (16:9 letterbox) | **682** (3:2 box) |
| `+0x1C` (dest h, 2nd) | 576 | 576 | **682** |

⇒ LV giờ lấy **toàn bộ** khung 3:2 (`3840×2560`) thay vì chỉ 2160 dòng giữa, và đưa vào
hộp LCD **3:2 `1024×682`** (đúng cặp kích thước Canon dùng trong `.data`: `RAM 0x022CAC =
1024,682`), không còn letterbox 16:9 `1024×576`.
Log mới để kiểm chứng: `postdev LV: src=3840x2560 y=0 FULL-3:2 dst=1024x682`.
Tắt bằng `ogate.lvfull = 0` (không cần build lại).

## 📍 GIAI ĐOẠN 2 — ĐÃ ĐỊNH VỊ ĐÚNG CỔNG PLAYBACK (chưa vá, cần test 2A)

### `MovieDS::MovPlayerCompati_K487.c` — bảng tham số decoder
Hàm chọn bảng tại `0xE0904900` (yêu cầu `r0 == 4`, tức movie *playback*):
```asm
e0904924  ldr  r0,[pc,#140]   @ lit 0xE09049B4 (hằng so sánh codec)
e0904926  cmp  r1, r0
e0904928  bne  0xE0904938
e090492a  ... "DecParam:H265Mp4"  -> return 0xE1388BB0     (bảng B, HEVC)
e0904938  ... "DecParam:H264Mp4"  -> return 0xE1388994     (bảng A, H.264)
```
Hai bảng **whitelist kích thước decode**, stride `0x24 = 36 B`, mỗi entry 9 word:
`{0, W, H, fps/codec, x, y, level, 0, bitrate}`:

| # | Bảng A (`0xE1388994`, H.264) | Bảng B (`0xE1388BB0`, HEVC) |
|---|---|---|
| 0 | `3840 2160 30 … 59 … 230200000` | `3840 2160 30 2 2 59 … 340200000` |
| 1 | `3840 2160 24 … 50` | `3840 2160 24 2 2 50` |
| 7 | `1920 1080 30 … 59` | `1920 1080 30 2 2 59` |

⇒ **Không có entry nào cho `H = 2560`** → đây là lý do clip Open Gate không phát lại được
trên máy. Mỗi bảng chỉ có **1 ROM literal** trỏ tới (`0xE09049E4` và `0xE09049CC`), nên có thể
copy bảng ra RAM + vá 2 literal (**2 slot ROM**, giờ đã có dư) rồi thêm entry
`{0, 3840, 2560, 30, …, level 61, …, bitrate}` — **giữ nguyên 100% entry cũ** cho clip ≤2160.

### Bằng chứng phụ đã loại trừ
- `0xE0B195BA` (`MVP_GetMovieSize`, mảnh `P2b` của R6) **đã port** từ trước.
- `MovPlayerDec/MovPlayerRsz/MovPlayerMemory` **không** hard-code `2160`; số frame/buffer chọn
  theo size class (`ctx+0x4B8`, class 6 = 4) và do caller truyền ⇒ như đã kết luận trước, **N/A**.
- Whitelist `(3840,2160)` ở trên là **cổng thật** mà phân tích cũ bỏ sót.

### Việc cần làm ngay khi có thẻ (2A)
1. Bật OG, bấm **PLAY** mở `MVI_7374.MP4`; ghi lại: (a) báo *"Cannot play back"*, (b) màn đen,
   (c) crash → kiểm tra `CRASH*.LOG`.
2. Nếu là (a)/(b): làm 2B (copy 2 bảng + thêm entry `2560`), test lại.
3. Nếu vẫn lỗi: mới xét tới buffer decode (2C).

## Trạng thái tổng
| Hạng mục | Trạng thái |
|---|---|
| Giai đoạn 0 (`MAX_PATCHES 96`) | ✅ xong, đã kiểm chứng |
| Giai đoạn 1B (LV 3:2 full, RAM only) | ✅ code xong + build sạch, **chờ test máy thật** |
| Giai đoạn 1A (reader của bảng `.data` `900×600`/`900×506`/`1024×682`) | ⬜ chưa cần: 1B đã chỉnh trực tiếp crop record |
| Giai đoạn 1C (LV standby `rec=0`, `PostDev p=10/11`) | ⬜ để sau khi 1B ổn |
| Giai đoạn 2A (test playback baseline) | ⬜ **cần thẻ** |
| Giai đoạn 2B (mở cổng `MovPlayerCompati_K487`) | 📍 đã định vị chính xác, chờ 2A |
| Giai đoạn 2C/2D | ⬜ phụ thuộc 2B |

---

# DÒ TĨNH: CÁC TỶ LỆ KHÁC CÓ PLAYBACK ĐƯỢC KHÔNG?

## Bảng 1 — các chiều cao mà ML/Canon tạo ra
| Mode | Kích thước | Cao hơn 2160? |
|---|---|---|
| Canon UHD 16:9 | `3840×2160` | = (chuẩn) |
| Canon FHD | `1920×1080` | dưới |
| XPan (ML) | `3840×1424` | **dưới** |
| Scope (ML) | `3840×1608` | dưới |
| Univisium (ML) | `3840×1920` | dưới |
| DCI (ML) | `3840×2024` | dưới |
| **Open Gate 3:2** | `3840×2560` | **TRÊN** |
| **Open Gate 4:3** | `3840×2880` | **TRÊN** |

## Bảng 2 — mọi chốt kiểm tra chiều cao trong đường playback (quét toàn ROM)

| # | Địa chỉ | Module | Logic | Ảnh hưởng khi H ≠ 2160 |
|---|---|---|---|---|
| 1 | `0xE0B195BA` | `Prima::CaptureModeConvert.c` (`MVP_GetMovieSize`) | `width==3840 → height phải ==2160`, nếu không trả **-1 (unsupported)** | **ĐÃ VÁ** = Patch #1: NOP `bne` tại `0xE0B195DC` ⇒ `3840 × MỌI chiều cao` → index UHD (1). **Áp dụng cho TẤT CẢ các tỷ lệ trên.** |
| 2 | `0xE0B19E14` | `MVP_GetMovieSizeIndex` | `width==3840` → cả 2 nhánh (`==2160` và `!=2160`) đều tới `movs r4,#3` | **Không chặn** — chỉ in 1 dòng log lỗi rồi trả index 3 |
| 3 | `0xE05E77F8` | `Codec::CVrmCalc.c` | mode 6: `h > 2160 → h/8`, ngược lại `h/4` (mode 5 luôn dùng `h/2`) | **Không chặn** — chỉ đổi độ chia khi tính descriptor VRM (tỉ lệ theo h, vẫn đúng) |
| 4 | `0xE09E7A88`, `0xE09E8152` | `OrcaDS::OrcaController.c` | `height == 2160` → chọn layout `Cumulo DISP`; khác → nhánh `CODEC` (`+0x2C` = giá trị khác) | **Đổi nhánh hiển thị** — đây là chỗ DUY NHẤT cần kiểm chứng thực nghiệm cho H>2160 |
| 5 | `0xE09D174E` | `OrcaDS::OrcaCtrlUtil.c` | chỉ hợp lệ `(8192,4320) / (4096,2160) / (2048,1080)`; width 3840 → 0 | **Không liên quan** (không có cặp nào width 3840) |
| 6 | `0xE05FEABA`, `0xE05FEB7E`, `0xE05FF5D2` | `MovieDS::MovTranscoderState.c` | chặn **transcode** clip >2160 | Chỉ ảnh hưởng "Compress & save", **không** phải PLAY |
| 7 | `0xE0BB35BE` | `MovieDS::MovEditor.c` | editor cắt clip | Không phải PLAY |
| 8 | `0xE0228072` | `Display::PanelFunction.c` | timing panel theo 2160 | Không phải decode/play |
| 9 | `0xE1F80BAC` (bảng) | movie size table, 41 entry `[w,h,code,idx1,idx2]` | không entry nào > 2160 | Đã được `ogate_table_apply()` sửa rec `7..13` → `3840×th` khi OG bật |

## Bảng 3 — bảng "whitelist" từng bị coi là cổng playback: **HOÁ RA LÀ CODE CHẾT**
`MovieDS::MovPlayerCompati_K487.c` (`0xE0904900`) trả về 1 trong 2 bảng tham số decoder
(`0xE1388994` H.264 / `0xE1388BB0` HEVC, mỗi bảng 15 entry stride `0x24`, chỉ có
`3840×2160` và `1920×1080`, kèm `{fps, x, y, level, 0, bitrate}`).

**Nhưng đã kiểm tra tĩnh 6 cách — không có bất kỳ tham chiếu nào tới module này:**
- `bl` / `blx` tới `0xE0904900/0xE0904901` và `0xE0904946/47`, `0xE090496E/6F`: **0 hit**
- `b.n` / `b.w` (branch): **0 hit**
- literal u32 `0xE0904901`, `0xE0904900`: **0 hit**
- `movw/movt` dựng địa chỉ `0xE090xxxx`: **0 hit**
- quét **toàn bộ** ROM (0xE0000000..0xE2400000) tìm mọi u32 rơi vào `0xE0904800..0xE0904C00`
  (bắt cả con trỏ hàm trong bảng/vtable): **0 hit**

⇒ Hai bảng `3840×2160` đó **không phải** cổng chặn playback trên R8 `1.5.0`
(module compat K487 không được nối vào firmware này). **Không cần vá 2B nữa.**

## KẾT LUẬN DÒ TĨNH
1. **Chốt metadata duy nhất** là `MVP_GetMovieSize`, và **Patch #1 đã mở nó cho `3840 × MỌI H`**
   ⇒ mọi tỷ lệ (1424 / 1608 / 1920 / 2024 / 2560 / 2880) đều **qua được cửa kích thước**.
2. Với các tỷ lệ **cao < 2160** (XPan 1424, Scope 1608, Univisium 1920, DCI 2024) thì **không còn
   chốt nào khác** trong đường playback ⇒ **dò tĩnh dự đoán: phát lại được ngay** (chúng còn
   "an toàn" hơn 2560 vì không đổi nhánh `OrcaController`, và buffer decode coi như UHD là dư).
3. Với **H > 2160** (2560 / 2880) chỉ còn **1 chỗ đổi hành vi**: `OrcaDS::OrcaController`
   (`0xE09E7A88` / `0xE09E8152`) rẽ sang nhánh khác `2160`. Decoder/VRM thì đã tỉ lệ theo H.
4. **Thí nghiệm phân biệt rẻ nhất** (mỗi mode 1 clip 2 giây rồi bấm PLAY):
   `3840×1424` (dự đoán OK) · `3840×2024` (OK) · `3840×2560` (?) · `3840×2880` (?).
   Nếu 1424/2024 phát được mà 2560 không → thủ phạm chắc chắn là nhánh `OrcaController`, và đó
   là chỗ duy nhất cần vá (1–2 word ROM, ngân sách còn 32 slot).

---

# XPan (và mọi preset tỷ lệ) bị crop Ở TRÊN THAY VÌ GIỮA — nguyên nhân & cách sửa

## 1. Cơ chế đúng của Canon (chứng minh từ `xpan_mmu` — đường ẢNH TĨNH đã chạy đúng)
[`ml_build_r8_150/modules/xpan_mmu/xpan_mmu.c`](../ml_build_r8_150/modules/xpan_mmu/xpan_mmu.c) vá **cặp (y0, H)**
của resizer/cropper ảnh tĩnh, và công thức của nó thoả mãn **chính xác** quan hệ:
```
h    = 6000 / aspect          (bội số 16 = MCU JPEG)
y0   = (4000 - h) / 2          viết trong code là  316 + (3368 - h) / 2
```
Kiểm chứng bằng chính 7 preset của nó (mọi dòng đều khớp công thức):

| Preset | `h_l` | aspect = 6000/h | `y0` |
|---|---|---|---|
| 16:9 stock | 3368 | 1.781 | 316 |
| 65:24 XPan | **2208** | **2.717** | **896** |
| 2.39:1 Scope | 2512 | 2.389 | 744 |
| 2.35:1 Cinema | 2560 | 2.344 | 720 |
| 2.00:1 Univisium | 3008 | 1.995 | 496 |
| 1.85:1 Flat | 3248 | 1.847 | 376 |
| 3:1 Pano | 2000 | 3.000 | 1000 |

⇒ **Cửa sổ đọc cảm biến phải CAO = `6000/aspect`**, và **vị trí dọc là `(4000-h)/2`** —
Canon **tự căn giữa** cửa sổ khi chiều cao nhỏ hơn vùng ảnh 4000 dòng (16:9 `h=3368` → y0=316 đúng
bằng `(4000-3368)/2 = 316`).

## 2. Vì sao XPan trên `ogate` bị "ở trên top"
`ogate` chỉ đổi **chiều cao ĐẦU RA** (`og_th = 1424`) và các bảng develop/PostDev/encoder theo nó,
**nhưng KHÔNG đổi cửa sổ đọc cảm biến**: `ogate_senwin_apply()` luôn đẩy `3368 → 4000`,
`ogate_imgsize_apply()` đẩy `→ 4120`, `ogate_sap_all/OrbitParam` → `4120`.
Với `og_th < 2160`, `ogate_scaler_apply()` rơi vào nhánh **không-full**: `inH = 3374`
và **nén** 3374 dòng vào 1424 dòng ra (tỉ lệ DDA `v554 ≈ 2^27/outH`).
⇒ Ảnh bị **bóp dọc 2.8×** và khung vẫn **neo ở đỉnh cửa sổ 3368/4000** thay vì căn giữa.
Đó chính là hiện tượng "quay ở trên top, không ở giữa".

**Chứng minh không có "núm" y0 nào bị bỏ sót:** quét toàn ROM tìm cặp `(316, …, 3368)` theo đúng
layout của `xpan_patches` → **chỉ có 3 địa chỉ `0xE1F8E11C / 0xE1F8E41C / 0xE1F8E4DC`, đều là
resizer ẢNH TĨNH**. Chuỗi movie (`PprchMvDevelop` rec[13..22], `MultiDirect md[0..9]`,
`DevPathParam`) **không có** cặp `(y0, H)` nào ⇒ vị trí dọc của movie do **cửa sổ đọc cảm biến**
quyết định (và Canon tự căn giữa cửa sổ đó).

## 3. Cách sửa (đề xuất, đúng theo cơ chế Canon)
Thêm chế độ **aspect-crop** cho `ogate`: thay vì nén toàn khung, đặt **cửa sổ đọc = `6000/aspect`**
rồi để Canon tự căn giữa.

| Preset (`ogate.video_ar`) | `og_th` | `hin = round16(th × 6000/3840)` | y0 Canon tự đặt `(4000-hin)/2` |
|---|---|---|---|
| 3:2 Open Gate | 2560 | **4000** (đang đúng ✓) | 0 |
| DCI | 2024 | 3168 | 416 |
| Univisium | 1920 | 3008 | 496 |
| Scope | 1608 | **2512** (= preset 2.39:1 của Canon) | 744 |
| XPan | 1424 | **2224** (≈ 2208 = 65:24 của Canon) | 888 (896) |

Các điểm cần vá khi `og_th ≠ 2560` (tất cả đều **đã có** hàm trong `ogate`, chỉ cần dùng `hin`
thay cho `4000/4120`):
1. `ogate_senwin_apply()`: `3368 → hin` (thay vì luôn `→ 4000`)
2. `ogate_imgsize_apply()`: `OutImageSize col6/col13 → hin` (thay vì `→ 4120`)
3. `ogate_sap_all_apply()` (`10 bảng SAP 3496 → hin`) + `ogate_orbit_ram` (`4120 → hin`)
4. `ogate_scaler_apply()`: `og_dev_apply_v(rec19, b0, b1, th)` / `og_md_apply_v(md0, hin, th)` với
   `b0 = round(hin×2176/4000)`, `b1 = hin - b0` (giữ đúng tỉ lệ band 2176/1824 của 3:2)
5. `ogate_table_apply / devpath / postdev / orcactrl / encsize2`: **giữ nguyên** (đầu ra = `og_th`)

Rủi ro: (1)(2)(3) đụng **cửa sổ đọc cảm biến** — đây là vùng đã gây `INT-10h` trước đây, nên phải
test từng preset một, bắt đầu từ **XPan 1424** (preset có sẵn số của Canon: `2208/896`).

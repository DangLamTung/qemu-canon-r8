# Runbook Thực Thi Chi Tiết Cho DeepSeek — Chuẩn Hóa Canon EOS R8 (`1.5.0`) Trước Khi Chạy Máy Thật

> **Cách dùng:** Chạy tuần tự **Task A → Task B → Task C → Task D**.
> Trước khi bắt đầu, **BẮT BUỘC** đọc skill `.dsh/skills/r8-qemu-ml/SKILL.md` và tuân thủ 100% các luật thép bên dưới.

---

## 0. Baseline Hiện Tại (ĐÃ XÁC MINH — KHÔNG PHÁ)

- **QEMU binary:** `/Users/tungdl/Documents/qemu-r8/qemu-eos-master/build/qemu-system-arm`
- **ROM:** `/Users/tungdl/Documents/qemu-r8/qemu_model/flash/gang100.bin` (`64 MB`, base `0xE0000000`)
- **ML build tree:** `/Users/tungdl/Documents/qemu-r8/ml_build_r8_150/`
  - `NUM_PICSTYLES = 11`, `prop_request_change_unfiltered()` exported trong `R8_150.sym`
  - `bmp_set_palette_rgba()` cập nhật cả `indexed2rgbExt[]` và `display_lut[]` (0 ref `LCD_Palette`)
  - `modules/fsgui/build/fsgui.mo` (`53,332 B`): 40/40 symbol khớp `R8_150.sym`, 0 ref `LCD_Palette`/`EngDrvOut`, interactive `LEFT/RIGHT/SET/Q/MENU` + `Dump User Def 1 -> SD` đã verify hoạt động trong QEMU (`SET x1 [VELVIA50] rc=0 len=3072`, `ASSERT=0`).
- **Regression gate:** `./scripts/test_r8_suite.sh` (7 test: `boot-audit`, `lv`, `ml-xcm`, `ml-menu`, `ml-global-draw`, `ml-lifecycle`, `ml-modules`).

---

## 1. Luật Thép Bắt Buộc (Vi phạm = Dừng ngay & Revert)

1. **KHÔNG sửa `qemu-eos-master/hw/arm/r8.c` hay `cpu-exec.c`** trong runbook này (trừ khi thật sự cần 1 dòng log tạm → **PHẢI xóa lại trong cùng bước** trước khi chuyển task).
2. **KHÔNG dùng Python regex để sửa file `.c` / `.h` / `.S`** — luôn dùng tool `read` rồi `edit`.
3. **KHÔNG dùng `stdout=subprocess.PIPE`** khi chạy QEMU từ Python (deadlock >64 KB) — luôn redirect `>"/tmp/<name>.log" 2>&1`.
4. **KHÔNG lưu ảnh debug vào `analysis/`** — mọi `.ppm` / `.png` thử nghiệm phải đặt trong `/tmp/`.
5. **KHÔNG sửa `sd_card/ML/SETTINGS/MAGIC.CFG`**, **KHÔNG chép `fsgui.mo`/`.en` vào `sd_card/` gốc** (giữ nguyên mọi thứ thử nghiệm `fsgui` ở `/tmp/r8_fsgui_sd`).
6. **KHÔNG sửa bất kỳ hằng số nào trong `consts.h`** nếu chưa có **đủ 2 bằng chứng độc lập** (disassembly `gang100.bin` + xác nhận runtime/cross-ref). Thiếu bằng chứng → **ghi "CHƯA ĐỦ BẰNG CHỨNG" và giữ nguyên**, tuyệt đối không đoán.
7. **KHÔNG tự ý `git commit` hay `git push`**.
8. **Toolchain bắt buộc khi build ML:** ARM GNU Toolchain `13.3` (`/Users/tungdl/Documents/MagicLatern/toolchain/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin`) + `/tmp/tcshim` + `STAT_CMD='stat -f "%N: %z bytes"'` (hoặc gọi `./scripts/build_r8_ml.sh`).
9. **Timing nút bấm QEMU:** Luôn bắn `R8_AUTO_BTN_MS >= 10000` (hoặc `>= 21000` khi load thêm `fsgui.mo`) để đảm bảo nút rơi **sau `ml_started == 1`**.

---

## 2. Task A — Xác minh `XimrExe` (`0xE03ED1E0`) & So sánh `XCM[0]` vs `XCM[2]` MARV (Read-Only)

**Mục tiêu:** Chứng minh 100% rằng `XCM[2]` do ML tạo trong `compositor.c` có đầy đủ và đúng mọi field mà silicon Zico thật trên R8 yêu cầu (không bị lệch pitch/format/flags/cache gây treo hoặc nháy màn hình trên máy thật).

### A.1. Disassemble `XimrExe` → `0xE03ED1E0` & `ZicoKick` constant pool
Chạy script Python đọc trực tiếp `gang100.bin` (base `0xE0000000`) và dùng `arm-none-eabi-objdump -D -b binary -m arm -M force-thumb`:
1. Disassemble `0xE01AC2C8..0xE01AC310` (`XimrExe`) và hàm lõi **`0xE03ED1E0..0xE03ED500`** (hoặc đến `pop {..., pc}`).
   - Liệt kê mọi offset đọc từ `r0` (`XimrContext *`) và mọi địa chỉ MMIO (`0xC0xxxxxx` / `0xC1xxxxxx` / `0xD0xxxxxx` / `0xD2xxxxxx`) được đọc/ghi.
   - Xác định rõ lệnh clean L1/L2 cache (vd `*0xC1100730 = 0` hay `dcache_clean`).
2. Đọc bảng hằng 32-bit của `ZicoKick` tại **`0xE0409A90..0xE0409AD4`** (in giá trị 32-bit thực sự của từng literal pool entry, không chỉ in dòng `ldr`!).
3. Disassemble các hàm mà `ZicoKick` gọi tới (đã ghi trong `analysis/ZICO_ARCHITECTURE.md`: `0xE044F180`, `0xE063EF6C`) để ghi rõ địa chỉ MMIO trigger Zico.

### A.2. Đối chiếu từng word giữa `XCM[0]` MARV (Canon) và `XCM[2]` MARV (ML)
1. Đọc `ml_build_r8_150/src/compositor.c` (các hàm `compositor_layer_setup()`, `XCM_MakeContext` / `XCM_GetSourceSurface`) và `ml_build_r8_150/src/bmp.c` (`refresh_yuv_from_rgb()`, `display_scale_from_indexed()`, `bmp_init()`).
2. Kiểm tra chính xác 4 câu hỏi và trích số dòng code:
   - `XCM[2]` MARV được tạo bằng hàm ROM nào (`XCM_SetSourceSurface` / `CreateMarv` / `compositor.c`)?
   - `bitmap_data` của `XCM[2]` có bit `0x40000000` (uncacheable alias) hay không? Nếu có bit `0x40000000` → có cần `dcache_clean()` trước khi gọi `XimrExe()` không?
   - Pixel format của `XCM[2]` (`0xAARRGGBB` trong `display_lut[]`) có khớp byte order của `XCM[0]` Canon không?
   - `XimrContext` truyền vào `XimrExe()` có giữ nguyên mọi layer (`layer 0..N`) của Canon hay chỉ đè layer 2?
3. Kiểm tra thêm bằng QEMU log có sẵn (hoặc 1 lần chạy `ml-xcm` với `R8_DUMP_AT=12000`): đối chiếu `marv`, `bmp`, `raw`, `stride=928`, `vis=900x600`, `winsys_sem` của `XCM[2]` so với `XCM[0]`.

### A.3. Tiêu chí PASS cho Task A
- Cập nhật mục mới vào **`analysis/ZICO_ARCHITECTURE.md`** gồm:
  1. Bảng disassembly & MMIO của `0xE03ED1E0` và `ZicoKick` constant pool `0xE0409A90..0xE0409AD4`.
  2. Bảng đối chiếu `XCM[0]` vs `XCM[2]` (từng field: `magic`, `bitmap_data`, `stride`, `vis_w`, `vis_h`, `pixel_format`, `uncached_bit`, `cache_clean`).
  3. Kết luận rõ: **Sẵn sàng / Có rủi ro nào** khi chạy `XimrExe` thật trên silicon Zico của R8.

---

## 3. Task B — Xác minh `PROP_PC_FLAVOR1_PARAM` (`0x04010001`) Trên ROM & QEMU Round-Trip

**Mục tiêu:** Biết chính xác kích thước (`len`) và cấu trúc header của `0x04010001` trên R8 `1.5.0`, và chứng minh round-trip `SD .BIN → fsgui SET → PropMgr → Dump User Def 1` chạy sạch trên QEMU.

### B.1. Tìm kích thước (`len`) & handler của `0x04010001` trong `gang100.bin` (Read-Only)
1. Quét các hàm tham chiếu tới `0x04010001` (đã biết 35 refs, nổi bật: `0xE0125A98`, `0xE06D1828`, `0xE06D2E34`, `0xE06D39F4`, `0xE06D3E24`, `0xE06D49FC`, `0xE06E2270`, `0xE06F4188`, `0xE08F7174`).
2. Đặc biệt kiểm tra **`0xE08F7174`** (ngay cạnh chuỗi `"Size Over (%d <-> %d)"` và `"PROP_PC_FLAVOR1_PARAM Cannot Find"`):
   - Disassemble hàm gọi chuỗi `"Size Over (%d <-> %d)"` quanh `0xE08F7000..0xE08F7170` để đọc **chính xác hằng số kích thước max/expected** mà R8 `1.5.0` kiểm tra cho `PROP_PC_FLAVOR1_PARAM`!
3. Kiểm tra bảng handler `0xE102E058` (`0xE02DBBD7`, `0x04010004`, `0x04010005`...) và `0xE06D1828` xem Canon lưu `0x04010001` có gắn với `0x04010000` (metadata/name) hay không, và khi ghi `0x04010001` có cần ghi cả `0x04010000` không.

### B.2. Test Round-Trip `SET` + Kiểm tra Serial Flash trong QEMU
1. Dùng SD tạm `/tmp/r8_fsgui_sd` (đã có `fsgui.mo`, `fsgui.en`, `fsgui.auto`, `ML/FILM/PORTRA400.BIN`, `VELVIA50.BIN`, `TRIX400.BIN`).
2. Chạy 1 phiên QEMU **KHÔNG bật `R8_PROP_TRACE`** trước (tốc độ bình thường) để kiểm tra nhanh:
   - `R8_AUTO_BTN=0x3C,0x0A` với `R8_AUTO_BTN_MS=21000`, `R8_FINAL_DUMP=/tmp/taskb_set.ppm`, `R8_DUMP_AT=25500`.
   - Xác nhận: `ASSERT=0`, ảnh `/tmp/taskb_set.ppm` hiện `SET x1 [VELVIA50] rc=0 len=3072`.
3. Chạy 1 phiên QEMU **CÓ `R8_PROP_TRACE=1`** (nhớ: `R8_PROP_TRACE=1` tắt chaining làm QEMU chậm ~5–8×, nên tăng wall-clock timeout lên `240s` và poll theo `FINAL_DUMP` hoặc grep log thay vì sleep cứng ngắn!):
   - Bắn `R8_AUTO_BTN=0x3C,0x0A` sau khi thấy `ML_XCM_STATE: XCM[2] nz=345600` (hoặc `R8_AUTO_BTN_MS=21000`, `R8_DUMP_AT=24000`, poll tới 300s).
   - Xác nhận trong `/tmp/taskb_trace.log`:
     - Có **đúng 1 dòng** `PROP_REQ: prop=0x04010001 len=3072 ...`
     - Có **đúng 1 dòng** `PROP_REQ: prop=0x80000028 len=4 ... bytes=21000000`
     - **0 dòng** `PROP_REQ: prop=0x04010001` khi chỉ bấm `0x3C` (`RIGHT`).
   - Kiểm tra xem log có xuất hiện truy cập ghi Serial Flash (`[SF]` / `upd` / `eep`) sau khi gọi `0x04010001` hay không.

### B.3. Tiêu chí PASS cho Task B
- Ghi lại **exact expected `len`** của `PROP_PC_FLAVOR1_PARAM` trên R8 `1.5.0` (từ disassembly quanh `0xE08F7174` / `0xE06D1828`, kèm địa chỉ lệnh).
- Ghi rõ quan hệ giữa `0x04010000` và `0x04010001`.
- Có bằng chứng log `PROP_REQ` khớp 100% (chỉ 1 lần khi bấm `SET`, 0 lần khi trượt `RIGHT`, `ASSERT=0`).

---

## 4. Task C — Audit Các Hằng Số `consts.h` Còn Thiếu / `// wrong`

**Thứ tự ưu tiên (làm P1 trước, rồi P2, rồi P3):**

### C.1. P1 — Tìm đúng `PROP_WB_SHIFT` trên R8 `1.5.0`
- Hiện tại `0x80000014` có **0 ref** trong `gang100.bin`, trong khi `PROP_WB_MODE_LV` (`0x80000013`, 16 refs) và `PROP_WB_KELVIN_LV` (`0x80000015`, 3 refs) đều tồn tại.
- **Cách tìm:**
  1. Grep `gang100.bin` các chuỗi `WBShift`, `WbShift`, `WB_SHIFT`, `WbsBA`, `WbsGM`, `ColorTemp`, `WbBracket`.
  2. Tìm các hàm tham chiếu chuỗi đó → xem property ID `0x8000xxxx` nào nằm trong literal pool truyền vào `_prop_request_change (0xE085AFDE)` hoặc `prop_get (0xE085B5FA)`.
  3. Đối chiếu với bảng property gần `0xE0F45CBC` (nơi chứa `0x80000013`) và `0xE102D6FC` (bảng handler PropMgr).
- **Kết quả mong muốn:** Tìm ra ID chính xác + cấu trúc payload (bao nhiêu byte, thứ tự Blue/Amber và Green/Magenta) để bước sau nối vào màn White Balance của `fsgui`.

### C.2. P2 — Audit `LV_BOTTOM_BAR_DISPLAYED` & `LVAE_ISO_STRUCT`
1. **`LV_BOTTOM_BAR_DISPLAYED`** (hiện `0x0 // wrong, fake bool` ở `consts.h:222`):
   - Kiểm tra vùng RAM quanh `LiveViewApp_dialog (0x1E8E8)` và `LV_OVERLAYS_MODE (0x1EAA0)` trong `gang100.bin` xem có biến trạng thái nào phản ánh thanh bottom bar (info bar) đang hiện hay ẩn.
2. **`LVAE_ISO_STRUCT`** (hiện `0x117854`, 0 ref trong `1.5.0`):
   - Lần từ **`LVAE_STRUCT = 0x117c00`** (đã verify): tìm mọi hàm trong `gang100.bin` load literal `0x00117C00`, kiểm tra offset ISO/Av/Tv bên trong struct `0x117C00` và các struct lân cận (`0x117800..0x118000`).
   - *(Nhớ: `0xF844` @ `0xE07D32A0` đã chứng minh là chuỗi ASCII, không quay lại đó.)*

### C.3. P3 — Audit nhóm Playback / RAW Video (Chỉ đọc & lập bảng, KHÔNG sửa bừa)
Kiểm tra trong `gang100.bin` và ghi bằng chứng (có hoặc không đủ 2 bằng chứng):
- `IMGPLAY_ZOOM_LEVEL_ADDR` (hiện `0x2CBC // wrong`) — lần từ chuỗi `PlayMain` / `DlgPlayMain` / `ZoomMagnify`.
- `MVR_190_STRUCT` (hiện `*(void**)0x1ed8`) & `MVR_BUFFER_USAGE` — lần từ chuỗi `mvrSetDefQScale` / `mvrFixQScale` / `MvrState`.
- `RSCMGR_POOLS` & `DRAM3_WORKMEM_AREAS` — lần từ `WorkMem_Alloc (0xE084C6FE)` và bảng `0xE0F3D218` (đã ghi trong `stubs.S:173`).
- `EDMAC_DX_CHANNEL_COUNT` (hiện `0x6f`) — kiểm tra vòng lặp biên trên bảng `0xE1C038D8` (nhớ `0x5E` là sentinel "không có channel", tìm giới hạn thật của bảng).

### C.4. Quy tắc sửa `consts.h` trong Task C
- **Chỉ sửa** những hằng số có **đủ 2 bằng chứng độc lập**.
- Mọi hằng số khác → giữ nguyên và ghi rõ kết quả audit vào bảng trong `analysis/R8_150_AUDIT.md`.

---

## 5. Task D — Kiểm Chứng Tổng & Dọn Sạch (Cổng Dừng Bắt Buộc)

1. Nếu có sửa bất kỳ file `.c` / `.h` / `.S` nào trong `ml_build_r8_150/`:
   - Chạy `./scripts/build_r8_ml.sh` → bắt buộc `[PASS] build_r8_ml.sh: core + 5 modules installed, audit 24/24`.
   - Rebuild `fsgui.mo` nếu symbol đổi và copy vào `/tmp/r8_fsgui_sd/ML/MODULES/`.
2. Chạy `./scripts/test_r8_suite.sh`:
   - Bắt buộc đạt **`Summary: PASS=7 FAIL=0`**.
   - *(Nếu máy tải cao gây jitter 1 test timeout, chạy lại tối đa 1 lần khi máy rảnh; nếu vẫn fail cùng 1 test → điều tra regression thật, không bỏ qua.)*
3. Kiểm tra vệ sinh workspace:
   - Chạy `git status --short`: **KHÔNG được có thêm bất kỳ file `.png` / `.ppm` / `.log` rác nào trong `analysis/` hoặc root.**
   - Xác nhận `sd_card/ML/MODULES/` không chứa `fsgui.mo`, `sd_card/ML/SETTINGS/` chỉ có `MAGIC.CFG`.
4. Ghi báo cáo cuối phiên vào cuối `analysis/R8_150_AUDIT.md` theo mẫu:
   - Tóm tắt kết quả Task A / B / C / D (ghi rõ **đã chứng minh** vs **chưa đủ bằng chứng**).
   - Danh sách file đã sửa (nếu có) + kết quả `build_r8_ml.sh` và `test_r8_suite.sh`.
   - Sẵn sàng hay còn blocker nào trước khi chạy thử **Bước 1.2 & Bước 3.2 trên máy Canon EOS R8 `1.5.0` thật**.

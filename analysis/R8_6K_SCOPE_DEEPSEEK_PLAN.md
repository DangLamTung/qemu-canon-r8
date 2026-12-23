# Plan: Quay 6K Cinemascope trên Canon EOS R8 (FW 1.5.0) — giao cho DeepSeek

**Ngày:** 2026-12-15. **Người viết:** Claude, review cho Tung.
**Repo:** `/Users/tungdl/Documents/qemu-r8`. **ROM:** `qemu_model/flash/gang100.bin`, nạp tại `0xE0000000`.
**Module:** `ml_build_r8_150/modules/ogate/ogate.c`. Toàn bộ việc làm ở đây là phần mở rộng của Open Gate.

---

## 0. Mục tiêu và định nghĩa

| | Giá trị |
|---|---|
| Mục tiêu chính | **5952 × 2496** (tỉ lệ 2.385:1), HEVC 4:2:2 10-bit C-Log3, **24p / 25p** |
| Mục tiêu phụ | 29.97p, nếu encoder và bộ nhớ đủ |
| Fallback 1 | **4096 × 1716** (DCI-scope): lấy toàn bộ chiều ngang sensor rồi oversample xuống 4096. ROM đã có các record 4096×2160 (`0xE1F80BAC..`), nên rủi ro thấp |
| Fallback 2 | 3840 × 1608: preset "Scope" đã có sẵn trong ogate, oversample |
| Không làm | RAW/CRX 6K. Lý do: 6K 14-bit 24p cần khoảng 630 MB/s, CRX lossless cần khoảng 260 MB/s, trong khi thẻ chỉ ghi được khoảng 43 MiB/s |

**Lý do chọn 5952 × 2496:**
- Vùng active của sensor rộng 6000 px (ROM có 42 cặp `6000×4000`, ví dụ `0xE13AB648`).
- 5952 = 93 × 64 và 2496 = 39 × 64, nên chia hết cho CTB 32/64 của HEVC.
- Ở Phase 0 phải xác nhận lại yêu cầu căn lề (alignment) thật của encoder. Nếu encoder chỉ cần bội số 16 thì có thể dùng 6000 × 2512.

**Tốc độ pixel cần:**
- 24p: 14.86 Mpx × 23.976 = 356 Mpx/s
- 30p: 445 Mpx/s
- So sánh: stock 4K60 của Canon là 3840 × 2160 × 59.94 = 497 Mpx/s. Về lý thuyết encoder đủ sức, nhưng **chưa ai chứng minh encoder chấp nhận chiều rộng lớn hơn 4096**.

---

## 1. Luật làm việc (bắt buộc)

1. **Mỗi kết luận phải ghi rõ nhãn:** `[XÁC NHẬN]`, `[SUY LUẬN]` hoặc `[CHƯA BIẾT]`. Kèm bằng chứng: địa chỉ ROM cộng disasm, dòng code, hoặc dòng log trên thẻ. Không có bằng chứng thì không được viết là đã xong.
2. **Mỗi lần test chỉ đổi đúng 1 biến.** Không gộp patch timing, mnav và encoder trong cùng một build test.
3. **Không ghi SD trong movie LV hoặc khi đang REC.** Đây là cơ chế gây CRASH77/78 và CRASH58/59: SD bị khựng 20–30 ms làm lỡ INT-10h. Mọi log phải giữ trong RAM rồi dump sau, lúc `ogate_safe_point()` (tức `!RECORDING && !(is_movie_mode() && lv)`).
4. **Không sửa code đang chạy tốt của preset Open Gate 4K hiện tại.** Thêm preset mới với mảng patch riêng (`og_6k_*`). Preset cũ phải giữ hành vi y nguyên, và mọi patch dùng chung phải có tham số hoá.
5. **Mọi patch ROM phải có đủ:** đọc lại để kiểm tra (`ogate_verify`), có đường revert, và đi qua đường `patch_mmu.c` đã có `l2_invalidate_pa`. Lý do: lỗi PL310 L2 stale, xem `analysis/R8_OGATE_4K50P_DEBUG.md` §3.
6. **Trước mỗi lần cài lên máy phải pass 4 gate:**
   - `python3 scripts/lint_ml_modules.py`
   - `python3 scripts/verify_ogate_doc.py`
   - `./scripts/build_r8_ml.sh`
   - `./scripts/test_og_modules.sh` (QEMU)
7. **Không sửa file người khác đang sửa dở** khi chưa được Tung đồng ý. Trước khi bắt đầu thì chạy `git status` và ghi lại trạng thái.

---

## 2. Những bài học đã trả giá (đọc trước khi làm)

| # | Bài học | Nguồn |
|---|---|---|
| L1 | T6 là thời điểm ESync kênh 2, **không phải thời gian readout**. Công thức `T6 = 3000 + T2 × (T4/54) / 2`, với 1 HD = T4/54 µs ≈ 14.78 µs | `analysis/R8_OGATE_TIMING_ROM_ANALYSIS.md` |
| L2 | Bảng timing có stride **34 byte**, tức 17 cột fps kiểu u16. `ogprobe.c:1590` dùng stride 24 là sai | ROM `0xE138CFC4` |
| L3 | Readout slot 0 (toàn bộ sensor 6192×4120) = 1029 HD ≈ **15.2 ms** | blob `D2413064` |
| L4 | Ở 3840×2560, nếu bật lens correction thì PostDevelop mất **18.5 ms** và vượt mốc Vsync, gây `PhaseCount Diff(-2)`, rồi lag và stuck. Tắt lens correction thì còn **4.35 ms**. Ở 6K **bắt buộc tắt** lens correction | LIVE_DM 2026-12-13 |
| L5 | `LIVE_DM.LOG` hiện đang giải mã sai: (a) record text bị đọc như class/level; (b) không bung tham số của `%d`; (c) bảng tên class sai. Sửa trước theo §6.1 | Disasm `0xE086A8D8`, `0xE011FEB4` |
| L6 | Ring DM quá ngắn: `log008` chỉ phủ khoảng 1.1 s nên không bắt được REC fail | `log008.log` |
| L7 | HEVC ogate có lỗi **đường ngang** ở mép block, chỉ theo chiều ngang. Chưa rõ gốc. Lên 6K có thể nặng hơn, nên phải đo bằng metric ở §5.3 | MVI_7546/7555/7564 |
| L8 | Ở 50p, LV chạy nhưng REC fail (file `.DAT` 0 B), chưa rõ nguyên nhân. **6K chỉ nhắm 24/25/30p** | MVI_7563/7565 |
| L9 | Vùng bộ nhớ r3 đang dùng khoảng 125 / 127.3 MB với mnav case 4 (`e01` 15M×3) | `OGATE.LOG` |

---

## 3. Phase 0: Nghiên cứu ROM để quyết định làm tiếp hay dừng (chỉ đọc, không build)

**Sản phẩm:** file `analysis/R8_6K_SCOPE_PHASE0.md`, gồm các bảng dưới đây. **Không được viết code trước khi Phase 0 có kết luận.**

### 3.1 Switch chọn kích thước movie (điểm vào chính)
- `0xE017E86C`: switch `tbb` theo size index (`ldrb r3,[r1,#44]`, có 8 case).
  - Width mặc định nằm ở `0xE017E880` (`mov.w r2,#4096`).
  - Height mặc định nằm ở `0xE017E888` (`mov.w r1,#2160`), đã được ogate patch thành `OG_ORCAP_H`.
  - Case UHD nằm ở `0xE017E8B4` (`mov.w r2,#3840`).
- **Việc cần làm:**
  - Disasm đủ 8 case và lập bảng: size index → (W, H) → mode nào dùng.
  - Tìm mọi hàm đọc struct đầu ra (`out[+4]`, `out[+16]`, `out[+20]`) và ghi lại hàm đó dùng width làm gì: stride, buffer size hay cấu hình encoder.
- **Câu hỏi go/no-go:** patch `mov.w r2,#3840` thành `movw r2,#5952` thì có những chỗ nào phía sau tự tính theo width?

### 3.2 Các chỗ kiểm tra chiều rộng và chiều cao bằng hằng số
Đã quét sẵn các lệnh `cmp.w Rn,#imm` dạng T2 (vùng `0xE0000000..0xE2000000`):
- `#3840`: **44** chỗ, ví dụ `0xE05ADA6C` (enccls), `0xE0B195C8`, `0xE0B19E46`, `0xE09E762A`, `0xE05FEA30`, `0xE05FEB5E`, `0xE05FF5AC`, `0xE0909A1C`, `0xE09B528A..597E`…
- `#4096`: **162** chỗ. Phần lớn không liên quan tới movie, nên phải lọc.
- `#2160`: **16** chỗ, trong đó một số đã được ogate patch: `0xE0B195DA`, `0xE09E7A88`, `0xE05E77F8`.

Hãy quét lại bằng script có thể tái lập (`scripts/scan_cmp_imm.py`). Lưu ý script phải bắt cả dạng `mov rX,#imm` cộng `cmp rY,rX`, chứ không chỉ `cmp.w` với immediate.

**Lập bảng cho từng chỗ:** địa chỉ, hàm chứa nó (tên lấy từ chuỗi assert hoặc log gần đó), điều kiện, việc gì xảy ra khi khác 3840, và có nằm trên đường movie hay không.

### 3.3 Encoder H.264/HEVC (rủi ro lớn nhất)
- Các record encoder (ví dụ `0xE222984C`, `0xE222987C`, cùng vùng `0xE2228000..0xE222C000`) **không chứa width/height**. Chúng chỉ chứa level, bitrate và GOP. Vì vậy W/H đi vào encoder qua một đường khác. **Phải tìm được hàm ghi thanh ghi kích thước ảnh cho encoder phần cứng** (số MB/CTB theo mỗi chiều, stride, luma/chroma pitch).
- Tìm mọi giới hạn kiểu `cmp …,#4096` hoặc `#256` (4096/16) hoặc `#128` (4096/32) trong driver encoder.
- ROM **không có** bảng `7680×4320` hay `8192×4320` [XÁC NHẬN: quét cặp u32/u16 trả về 0 kết quả]. Chuỗi "4320" chỉ xuất hiện dưới dạng immediate trong `MovieRecorder.c` (xem comment `ogate.c` khoảng dòng 1958). Cần kiểm tra xem đó là code 8K còn sót lại thật hay chỉ là một hằng số.
- Kiểm tra VPS/SPS/PPS do phần cứng hay phần mềm sinh ra, và `pic_width_in_luma_samples` lấy giá trị từ đâu. Đối chiếu bằng `ffmpeg -bsf:v trace_headers` trên clip ogate: header ra `pic_width=3840`, `pic_height=2560`, CTB 32 (log2_min_cb 3 + diff 2), 8 slice mỗi frame.
- **Go/no-go:**
  - Nếu tìm thấy giới hạn width ≤ 4096 trong phần cứng (thanh ghi chỉ có 8 bit cho số CTB, hoặc line buffer cố định) thì **dừng 6K và chuyển sang Fallback 1**.
  - Nếu chỉ là kiểm tra trong phần mềm thì tiếp tục.

### 3.4 Scaler và develop (đường oversample)
- Các record scaler 6000×3375 → 3840×2160: `0xE22CAB9C`, `0xE22CAC0C`, `0xE22DA668`, `0xE22DA738`. Con trỏ literal ở `0xE021370C`, `0xE02138A8`.
- PprchMvDevelop `0xE22C3E80` (rec19, b0/b1 = 1840/1534), MultDirect `0xE22D9D50`, DevPathParam `0xE1042D58` (có 6 record 3840×2160, raw=`0x0138A980`).
- **Câu hỏi:**
  - Ở 6K tỉ lệ scale gần 1:1 (6000 → 5952). Scaler có hỗ trợ 1:1 không, và độ rộng line buffer tối đa là bao nhiêu?
  - b0/b1 có phải là chia dải (band) theo chiều dọc không? Ở 6K cần bao nhiêu band?
- Tìm xem stock có mode nào chạy 1:1 không: 4K crop, hoặc FHD crop, hoặc nhánh `crop=1` trong r8diag.

### 3.5 Bộ nhớ (MemoryNavigator `*0x88BC`)
- Theo log, mnav case 4 hiện tại gồm: `e00 = r3:40M×2`, `e01 = r3:15M×3` (`0x00F00000`), `e12 = r4:23.625M×3` (`0x017A0000`).
- Ước tính cho 6K [SUY LUẬN]:
  - `e01` hiện tốn 15 728 640 B cho 3840×2560 = 1.6 B/px. Ở 5952×2496 sẽ là **23.8 MB/frame**.
  - ×3 = 71.3 MB, so với 45 MB hiện tại, tức **tăng 26 MB trong r3**, trong khi r3 chỉ còn khoảng 2 MB trống. **Không vừa.**
  - `e12` (RAW toàn sensor) không đổi nếu vẫn đọc toàn bộ sensor. Nếu cắt cửa sổ sensor xuống khoảng 2600 dòng thì `e12` giảm khoảng 37% (≈ −27 MB trong r4).
- **Cần trả lời:**
  - (a) `e01` ×2 có chạy được không? Bản đo trước đây cho thấy x2 vẫn lên LV, còn x3 thì không làm mất lỗi 30p.
  - (b) Có thể giảm `e00` không?
  - (c) Có thể dời `e01` sang r4 sau khi cắt sensor không? Lưu ý: theo `OGPROBE round4`, `e12` bắt buộc nằm ở r4, còn `e01` chỉ nằm ở r3 trong 5/10 map của Canon.
  - Lập bảng ngân sách r3/r4 cho từng phương án.

### 3.6 Readout và cửa sổ sensor
- 24/25/30p dùng slot 0, row 13 → slot 0, timing row 11 (`T2=1244`, `T6=12192`) như Open Gate 30p hiện tại. Readout toàn sensor 15.2 ms, nhỏ hơn 33.4 ms, nên dư [XÁC NHẬN].
- Tuỳ chọn: cắt cửa sổ sensor (patch `senwin` đang đổi 3368 → 4000) xuống khoảng 2600 dòng ở giữa, sao cho chiều cao sau ISP vẫn ≥ 2496 cộng lề. Việc này giúp giảm `e12`, giảm băng thông và giảm rolling shutter. **Đây là bước tối ưu, không bắt buộc ở lần chạy đầu tiên.**

### 3.7 Kết luận Phase 0
Viết 1 bảng go/no-go, mỗi dòng ghi rõ nhãn [XÁC NHẬN]/[SUY LUẬN]/[CHƯA BIẾT]:

| Hạng mục | Câu hỏi |
|---|---|
| Encoder | Có nhận width > 4096 không? |
| Scaler | Có chạy được 1:1 ở 5952 không? |
| Bộ nhớ | Có phương án nào vừa ngân sách r3/r4 không? |
| Width gates | Có bao nhiêu chỗ phải patch? |

**Gửi Tung duyệt trước khi sang Phase 1.**

---

## 4. Phase 1: Chuẩn bị công cụ (làm song song với Phase 0)

### 4.1 Sửa bộ ghi `LIVE_DM` (bắt buộc trước mọi lần test trên máy)
Trong `ogate_livedm_append_ring`:
1. **Hai loại record.** Nếu `slot[8] != 0xFF` thì đây là record text, in từ `slot+8`, tối đa 72 byte, không có class/level. Nếu `slot[8] == 0xFF` thì đọc class = `slot[9]`, level = `slot[10]`, format string từ `slot+11`.
2. **Bung tham số.** Tham số được ghi ngược từ cuối record. Con trỏ `p` bắt đầu ở `slot + 80`. Duyệt format string; mỗi lần gặp `%`, bỏ qua các cờ `#+0 `, tối đa 2 chữ số width và `l`/`ll`; nếu là `ll` thì `p -= 8` rồi đọc u64, ngược lại `p -= 4` rồi đọc u32. Đọc theo từng byte vì `p` có thể không align. Sau đó `snprintf` đúng spec đó. Riêng `%s` đã được chép thẳng chuỗi vào text. Nguồn: `0xE011FEB4`, `0xE011FF8A`, `0xE011FFA4`.
3. **Bảng tên class.**
   - Bảng `0xE231B3E0`: class = index + 1. Ví dụ DISP=60, FIO=20, MR=33, MR_MOV=34, RSCC=47, JOB=51.
   - Bảng `0xE2318954`: class = 128 + index. Ví dụ LVGMT=146, LVEPP=147, RMT=151, LAETC=159, LVENCO=190, EPPVRM=201, EPPDEL=202, TVAF=210, CC=219, ICODEC=223.
   - Sửa các comment sai: 159 là LAETC (không phải AEWB); 149 là FCS (không phải PM).
4. **Ngưỡng log khi đi săn lỗi REC.** Đặt threshold = 1 cho 33, 34, 146, 190, 223, 219, 47, 51, 20. Đặt threshold = 3 cho 147, 201, 202 (ba class này spam nhiều nhất).
5. **Sửa watchdog.**
   - Bỏ điều kiện `miss = wait & ~comp`, vì ngay cả lúc LV bình thường nó cũng ra 0x52/0x56.
   - Bỏ `isp_vd`, vì giá trị này luôn bằng 1.
   - Tắt heartbeat ghi SD khi đang ở movie LV. Chỉ dump khi `ogate_safe_point()`.

### 4.2 Script kiểm clip: `scripts/check_6k_clip.py`
Script này đọc một file MP4 và in ra:
- codec, W×H, fps, số frame, bitrate
- số chỗ hở PTS (sau khi sort)
- lỗi khi decode (`ffmpeg -v error -f null`)
- header HEVC (`trace_headers`): pic size, số slice, cờ deblocking/SAO, QP trung bình theo từng loại slice
- **metric đường ngang:** tỉ lệ độ nhảy luma ở biên 16/64 hàng so với các hàng khác, và cùng tỉ lệ đó theo cột. Mức tham chiếu stock UHD là khoảng ×1.18 cho cả hai chiều; ogate 25p hiện là ×1.43 theo hàng, ×1.11 theo cột.
- percentile luma 10-bit, và số pixel nằm dưới mức đen C-Log (< 100)
- PASS khi: 0 gap, 0 lỗi decode, đúng W×H, và metric theo hàng ≤ 1.5

---

## 5. Phase 2: Cài đặt (chỉ làm khi Phase 0 kết luận GO)

Tạo preset mới `OG_PRESET_6K_SCOPE` (menu "Open Gate 6K Scope 24/25p"), có guard `fps <= 30`, và chỉ cho bật khi lens correction đang tắt (nếu đang bật thì hiện NotifyBox cảnh báo).

Thứ tự patch dưới đây cũng là thứ tự đưa vào test. **Mỗi bước là một build riêng.**

| Bước | Patch | Gốc hiện có trong `ogate.c` | Ghi chú |
|---|---|---|---|
| P1 | Timing slot 0 row 11/12 cho 24/25/30p | `og_r8_timing_slot0_cells` | Giữ nguyên như Open Gate 30p đang chạy |
| P2 | Height `OG_ORCAP_H` = 2496 | `ogate_orcaparam_apply` (`0xE017E888`) | Đã có, chỉ cần tham số hoá `th` |
| P3 | **Width** UHD case `0xE017E8B4`: `mov.w r2,#3840` → `movw r2,#5952` | Mới | 5952 không phải Thumb modified immediate, nên phải dùng `movw` (giống cách làm với 2560) |
| P4 | Các chỗ kiểm tra width theo bảng §3.2 (chỉ những chỗ nằm trên đường movie) | Mới (học theo mẫu `0xE05ADA6C`/`0xE0B195C8` cho 2160) | Mỗi chỗ phải kèm disasm trước/sau trong comment |
| P5 | Scaler records → out 5952×2496, input 6000×2516 (hoặc theo cách làm đã tìm ra ở §3.4) | `OG_TBL_FIRST`, `og_dev_apply_v`, `og_md_apply_v` | Lưu ý code hiện tại từ chối ghi nếu `w != 3840` (dòng `rec + 0 != 3840`). Phải mở rộng guard này cho preset 6K |
| P6 | RAM live enc pairs `0x23604..0x2364C`: 3840×2160 → 5952×2496 | `ogate_enclive_apply` (`OG_ENC_LIVE_H`) | Hiện code chỉ sửa H; cần thêm W |
| P7 | encsize2 (`tbb`, s2, s4, s5, s6) | `ogate_encsize2_apply` | Tính lại theo W và H |
| P8 | mnav: phương án bộ nhớ đã chọn ở §3.5 | `ogate_mnav_*` (case 4) | Làm case 6K riêng, không động vào case 4 |
| P9 | encpool / bitrate / level (HEVC L6.1, khoảng 300 Mbps ở 24p) | `encpool` (M1..M4, B1/B2, P11, CVrm) | Kiểm tra pool đủ chứa frame 14.9 Mpx |
| P10 | Display/Orca: giữ MEMNAVI stock (`orcadisp` OFF) | `og_orca_disp` | Giống bản 30p đang chạy ổn |
| P11 | (Tuỳ chọn) cắt cửa sổ sensor xuống khoảng 2600 dòng | `ogate_senwin_apply` | Làm sau cùng, chỉ để tối ưu |

**Với mỗi patch:**
- dùng `struct patch` với `old` = giá trị stock đã kiểm (nếu khác thì từ chối patch)
- ghi log apply/revert vào RAM
- thêm 1 dòng trong `ogate_verify` theo dạng `PATCHED(...)` / `stock(...)`
- thêm claim tương ứng trong `verify_ogate_doc.py`

---

## 6. Phase 3: Thang test trên máy

**Điều kiện chung cho mọi bước:**
- thẻ đã format
- lens correction tắt hết (Distortion, Peripheral, Diffraction, CA)
- Digital IS tắt
- quay 3 clip mỗi bước

**Sau mỗi bước, chép về:** `OGATE.LOG`, `LIVE_DM.LOG`, `CRASH*.LOG`, `log*.log` và clip; chạy `check_6k_clip.py`.

| Bước | Cấu hình | PASS khi |
|---|---|---|
| T0 | Build có preset 6K nhưng chưa bật. Quay Open Gate 4K 25p 10-bit | Hồi quy: kết quả y như MVI_7564 (metric theo hàng khoảng ×1.43), không có crash |
| T1 | Bật P1 + P2 + P3 + P4. **Chỉ xem LV** 25p, không REC | LV lên hình; `PostImgDevelopConfig Start` cách nhau 40 ms; 0 lần `PhaseCount`; không có CRASH sau 2 phút |
| T2 | Thêm P5 + P6 + P7. Chỉ xem LV | Như T1, và `ogate_verify` báo tất cả nhóm PATCHED |
| T3 | Thêm P8 + P9. REC **HEVC 25p 10-bit**, 10 s | File đúng 5952×2496 và đủ 250 frame ±1; 0 gap; decode sạch |
| T4 | REC 60 s | Không tự dừng; không CRASH sau khi stop (kiểm tra cả 5 s sau stop) |
| T5 | 23.976p | Như T3/T4 |
| T6 | 29.97p (tuỳ chọn) | Như T3/T4; PostDevelop trên ring cách nhau 33.37 ms, không có Diff(-2) |
| T7 | (Tuỳ chọn) P11 cắt cửa sổ sensor | Như T4; RAM `e12` giảm |

**Nếu fail:** dừng ngay, không đổi thêm biến nào. Lấy log qua đường dump an toàn, rồi viết phân tích theo mẫu: triệu chứng → bằng chứng (dòng log) → giả thuyết (ghi nhãn) → đúng 1 thay đổi để kiểm chứng.

---

## 7. Phương án dự phòng (nếu Phase 0 ra NO-GO về encoder)

**Fallback 1: DCI-Scope 4096 × 1716 oversample.**
- Đổi P3 thành `#4096`. Case `mov.w r2,#4096` (`0xE017E880`) vốn là mặc định của ROM.
- Scaler 6000 → 4096 (tỉ lệ 1.465).
- `e01` = 4096 × 1716 × 1.6 ≈ 11.2 MB. Bộ nhớ dư dả hơn hiện tại.
- Đây là phương án nhiều khả năng chạy được nhất, nên làm luôn nếu 6K bị chặn.

**Fallback 2:** dùng preset Scope 3840 × 1608 hiện có.

---

## 8. Báo cáo cho Tung

Báo cáo ngắn, bằng tiếng Việt dễ hiểu:
- Câu đầu tiên là kết quả: chạy được hay không, đang ở bước nào.
- 3–5 gạch đầu dòng bằng chứng, mỗi dòng có nhãn [XÁC NHẬN]/[SUY LUẬN]/[CHƯA BIẾT].
- Một việc cần Tung làm, nếu có (ví dụ: quay clip, cắm thẻ).
- Không dán log dài. Đưa đường dẫn file.

---

## Phụ lục A: Địa chỉ ROM đã biết

| Địa chỉ | Nội dung |
|---|---|
| `0xE017E86C..8B4` | Switch W/H theo size index (`0xE017E880` W mặc định 4096; `0xE017E888` H 2160; `0xE017E8B4` W UHD 3840) |
| `0xE05ADA6C`, `0xE05ADABC` | enccls: kiểm tra 3840 / 2160 |
| `0xE0B195C8`/`0xE0B195DA`, `0xE0B19E46`/`0xE0B19EB6` | Cổng chấp nhận clip (đã patch cho 2160) |
| `0xE09E762A`, `0xE09E7A88` | Gate ORCA (cmp 3840 / 2160) |
| `0xE22CAB9C`, `0xE22CAC0C`, `0xE22DA668`, `0xE22DA738` | Record scaler 6000×3375 → 3840×2160 |
| `0xE22C3E80` | PprchMvDevelop |
| `0xE22D9D50` | MultDirect |
| `0xE1042D58` | DevPathParam |
| `0xE2228000..0xE222C000` | Record encoder (level/bitrate/GOP, không có W/H) |
| `0xE138CFC4` | Bảng timing T0..T6 (stride 0x244 giữa các bảng, 34 B mỗi row) |
| `0xE1393C9C` | Row → slot (row 13 = `0xE1393CD0`) |
| `0xE086A8D8` | DryosDebugMsg |
| `0xE011FEB4` | Hàm đóng gói record DM |
| `0x4D80` | Con trỏ object DM |
| `0xE231B3E0`, `0xE2318954` | Bảng tên class DM |
| `0xE01A3D5C` | ReserveVRAM (PhaseCount) |
| `*0x88BC` | MemoryNavigator |

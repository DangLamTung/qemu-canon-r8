# Canon EOS R8 `1.5.0` — CRAW / CRX Lossless RAW Video Research Plan

## 1. Mục tiêu
Quay **RAW video 10-bit / 12-bit / 14-bit nén phần cứng CRX (C-RAW)** trên EOS R8 `1.5.0` (ghi trực tiếp xuống thẻ SD tốc độ 45 MB/s, mở khoá dải động tối đa & hậu kỳ C-Log 2 / ACES / DaVinci Resolve mà không bị giới hạn 8-bit hay tràn băng thông thẻ).

---

## 2. Tài nguyên phần cứng & địa chỉ ROM R8 `1.5.0` ĐÃ XÁC MINH

| Thành phần | Địa chỉ / Giá trị đã kiểm chứng | Trạng thái |
|---|---|---|
| **Live RAW buffer (`MEM1`)** | `0xE08488AC(1)` (đã xác nhận sống trong Movie LiveView) | ✅ Đã verify |
| **CRX Codec Global** | `*(0x0002BEC4)` → `table = *(global + 0x28)` (`0x013CD7C0`, 30 slot × 488 B) | ✅ Đã verify trên máy thật |
| **CRX Hardware Encoder API** | `EncIni` / `EncSet(id, params)` `@0xE088F66C` (`params + 0x18 = u64 src_raw_addr`) | ✅ Đã verify trong ROM |
| **Loại bỏ nghẽn thẻ 45 MB/s** | 1 frame 4K/6K RAW không nén = ~22–38 MB/frame (`550–950 MB/s` ❌); nén CRX phần cứng (~3:1–5:1) đưa 4K 24/25p xuống **`~30–42 MB/s`** (vừa thẻ SD UHS-I/II) | 🎯 Mục tiêu chính |

---

## 3. Lộ trình 4 bước (không đoán mò — mỗi bước đều verify trước khi sang bước sau)

### Bước 1 — Static RE & giải mã trọn vẹn `EncIni` / `EncSet` / `EncStart` / `EncWait` trong `gang100.bin`
- Disassemble đầy đủ caller của `0xE088F66C` (`EncSet`) trong `gang100.bin` để lấy:
  1. Layout chính xác của struct `params` (`width`, `height`, `bit_depth`, `src_addr`, `dst_addr`, `dst_max_size`, `quant/lossless_flag`).
  2. Hàm khởi động nén (`EncStart`) + hàm đợi hoàn thành / callback (`EncCompCBR`) + hàm đọc kích thước bitstream sau nén (`out_bytes`).
  3. Xác nhận `slot id` nào trong 30 slot tại `0x013CD7C0` là **CRX Lossless** vs **CRX Lossy (C-RAW)**.

### Bước 2 — Test nén **1 frame tĩnh (`1-frame CRX bench`)** trong `ogprobe` (read-only tới cảm biến, 0 sửa ROM)
- Lấy 1 frame RAW từ `MEM1` (`0xE08488AC(1)`), cấp buffer đích tạm (`8 MB` trong ExMem/SRM), gọi `EncIni → EncSet → EncStart → EncWait`.
- Đo 3 con số thật trên máy:
  1. **Thời gian nén phần cứng (ms/frame):** phải `< 35 ms` cho 24/25p (`40 ms/frame`).
  2. **Tỷ lệ nén & dung lượng thật (MB/frame):** xác nhận có vừa thẻ **45 MB/s** ở 24/25p (`<= 1.8 MB/frame` ở 25p, hoặc 4K crop / 10-bit).
  3. **Giải mã kiểm chứng trên Mac:** lưu ra file `.CRX` / `.MLV`, mở bằng `dcraw` / `libraw` / `mlv_app` xác nhận ảnh RAW sạch, đúng Bayer RGGB, không rác pixel.

### Bước 3 — Ring-buffer streaming & tích hợp vào `mlv_lite` (hoặc module `craw_rec.mo` gọn nhẹ)
- Dùng `EDMAC` / `MEM1` double-buffer (`2` slot RAW đầu vào) → nén CRX phần cứng liên tục theo ngắt khung hình (`vsync` / `RAW_READY`) → đẩy vào vòng bitstream `ExMem` (`64–128 MB`) → luồng ghi `FIO` nền ghi file `.MLV` (block `VIDF` chứa trực tiếp payload CRX hoặc container `.CRM` chuẩn Canon Cinema RAW Light!).
- **Điểm cộng lớn của container `.CRM` / `.MLV`:** nếu gói header chuẩn Canon **`.CRM` (Cinema RAW Light)** thì **DaVinci Resolve / Premiere / Canon RAW Development mở trực tiếp** mà không cần tool convert!

### Bước 4 — Kết hợp với Open Gate (`3840×2560` / `6000×4000` 3:2)
- Chạy song song cùng `ogate` (`slot 0` 3:2 `6192×4120`, `24/25p`):
  - Kiểm tra tổng RAM (`ExMem` + `SRM` + heap ML) đảm bảo không đụng `mnav m7`.
  - Tối ưu tỷ lệ nén C-RAW (Lossy nhẹ 4:1 vs Lossless 2.5:1) theo tốc độ thẻ SD (UHS-I 45 MB/s vs UHS-II V60/V90).

---

## 4. Các điểm mở cần theo dõi
- **Open point Open Gate 50/60p:** giữ nguyên dữ liệu RAM thật `OGPROBE_2026-12-10_hfr50_hw.log`; cần thêm bộ đếm dòng `MvRawPro`/`ShadingItg` + timestamp `µs` nếu quay lại mở khoá `slot 6` sau này.
- **Màu ám vàng Open Gate:** đã đặt mặc định `HIVSHD bypass = OFF` trong `ogate.c` (`7dbffcb`) để kiểm chứng trên máy thật.

---

## 5. TRẠNG THÁI THỰC HIỆN (cập nhật 2026-12-10)

### ✅ Bước 1 — Static RE: HOÀN THÀNH
Đã decode đầy đủ từ `gang100.bin` và ghi vào [R8_CRAW_RE_MAP.md](R8_CRAW_RE_MAP.md) mục 28–33:

| Mục | Kết quả | Bằng chứng |
|---|---|---|
| Function map | `EncIni @0xE088F4BC`, `EncSet @0xE088F66C`, `EncSta @0xE088F922` | mỗi hàm xác định bằng địa chỉ literal của chuỗi log riêng |
| `EncIni` cfg struct | `+0x08/+0x0C < 44`, `+0x10` bit depth (8..14), `+0x18 >= 4`, `+0x2C` DWT, `+0x34 == 19`, `+0x38 == 16`, `+0x50 == 1` | các lệnh `cmp`/`bcc`/`ASSERT` trong hàm |
| `EncSet` params struct | `+0x0A` width, `+0x0C` height, `+0x0E..+0x16` 5×u16 stride, **`+0x18` u64 IBus addr**, `+0x1C` encoder id | `ldrd r0,r1,[r4,#24]` + các `ldrh` copy sang core |
| Encoder core (record `+id*488`) | `+0x1BA` tiles, `+0x1BB` tile shift, `+0x1BC` tile w, `+0x1BF` mode (1/2), `+0x198` status, `+0x1C4` count, **`+0x18C` START CALLBACK** | §32 trong RE map |
| Descriptor builder | `0xE088FD2E` (build list 64-bit IBus addr + align8 size) — **không phải EncStart** | disassembly đầy đủ |
| Completion | `CRaw_WaitEvent(0x400)`, timeout **500 ms và ASSERT nếu timeout** (`0xE08908E0`) | §23.4 |
| Hardware | base `0xD2721000`, clock gate `0xD2720008`, IRQ/acq `0xE089BE28` | §9/§11/§23.5 |

### ✅ Probe đã sẵn sàng trên `ogprobe.mo`
Hai mục mới trong `Debug`:
1. **`CRX probe`** — dump `*(0x2BEC4)` global `+0x00..+0x40`, `CRawEvent *(0x2BED0)`,
   toàn bộ MMIO `0xD2720000..0xD2721064`, và mọi `record(id)` có mode 1/2.
2. **`CRX encode dry-run`** — resolve + validate toàn bộ đường encode một frame
   (`EncIni`/`EncSet`/`rec+0x18C` start callback/`CRaw_WaitEvent 0x400`) nhưng
   **không gọi gì** (an toàn tuyệt đối, không thể treo máy).

### ⏳ Bước 2 — Cần dữ liệu vàng từ máy (ĐANG CHỜ)
Chạy trên R8: **LiveView ảnh tĩnh** → `Debug → CRX probe` → chụp **1 ảnh tĩnh** (Canon
chạy CRX thật) → `Debug → CRX probe` lần nữa → `Debug → CRX encode dry-run`.
Cắm thẻ lại để đọc `ML/LOGS/OGPROBE.LOG`. Log cho biết:
- `rec+0x18C` có trỏ vào code hợp lệ không (nếu có → gọi encode từ ML được);
- `*(0x2BED0)` (CRawEvent) có khác 0 không (nếu có → `CRaw_WaitEvent(0x400)` không thể
  assert oan);
- hình học tile (`+0x1BA/+0x1BB/+0x1BC/+0x19C/+0x1C4`) của một `id` mode 1;
- MMIO `0xD2721000/08/1C` khi rảnh → biết có phải tự bật power/clock hay không.

### 🟡 Bước 3 — Container + module ghi: XONG phần không cần encoder
Writer MLV+CRX đã chạy và được kiểm chứng **hai chiều** ngay trong regression test QEMU:

- `ogprobe.mo` → menu **`Debug → CRX MLV writer selftest`** (và hook `OGPROBE_MLV.RUN`)
  ghi `ML/LOGS/CRX_MLV_T.MLV` = `60 + 3 × 2720 = 8220 B`, `videoClass = RAW(1)|CRX(0x10)`,
  mỗi `VIDF` mang 1 CRX unit `MainHeader 0x80 + SubHeader 0x600 + 1024 B tile`.
- `tools/crx_pack.py dump` trên host đọc lại đúng **3 frame**, `is_crx: true`,
  `video_class: 17`, **không còn block lạ** — cả hai phía không thể lệch nhau mà không
  làm test đỏ.
- Bug thật đã bị bắt bởi chính cross-check: `blockSize` của `VIDF` phải là **kích thước
  tổng gồm cả 16-byte block header** (giống `MLVI` = 60 = 16 + 44), không phải trừ đi.
- Writer giờ là **streaming thật** (`og_mlv_begin` / `og_mlv_add_frame` / `og_mlv_end`):
  ghi header 1 lần rồi **append từng VIDF một** khi có frame — đúng đường sẽ dùng khi quay.
- `videoFrameCount` được **vá tại chỗ lúc đóng file** (`FIO_SeekSkipFile(f,0,SEEK_SET)` rồi
  ghi lại header), y như `mlv_rec.c:3029`. Regression assert nghiêm ngặt
  `video_frame_count == 5` sau khi host tool đọc lại.
- Còn lại của Bước 3 (sau khi có Bước 2): thay tile payload giả bằng bitstream CRaw thật.

#### Module `craw_rec.mo` — integration target của Bước 3 đã có
`ml_build_r8_150/modules/craw_rec/craw_rec.c` (menu **`Movie → CRAW recorder`**):

- Sở hữu nửa *container* của pipeline: `craw_mlv_begin` / `craw_mlv_add` / `craw_mlv_end`,
  ghi `videoClass = RAW|CRX(0x10)`, `blockSize` = tổng gồm header, `videoFrameCount`
  vá tại chỗ lúc đóng file.
- **Một điểm nối duy nhất** cho encoder: `craw_frame_source()` — hiện sinh CRX unit
  tổng hợp (`MainHeader 0x80 + SubHeader 0x600 + tile`), Bước 2 chỉ cần thay *thân hàm
  này* bằng lời gọi CRaw hardware encoder; toàn bộ đường container không đổi.
- Có guard: từ chối chạy khi `RECORDING`, giới hạn `1..600` frame, và hook
  `CRAWREC.RUN` để chạy tự động trong QEMU.
- **Đã kiểm chứng**: QEMU chạy hook ghi `ML/LOGS/CRAW_TEST.MLV` = **24 frame /
  65340 B**, host `tools/crx_pack.py dump` đọc lại thấy `is_crx: true` và
  `videoFrameCount == 24 == số frame walk được`.
### ⏳ Bước 4 — Ghép Open Gate: chưa bắt đầu (phụ thuộc Bước 2)

### Ghi chú kỹ thuật đã kiểm chứng thêm
- `IMG_2068.CR3` (mẫu ngoài repo) xác nhận container `.CR3` = ISO-BMFF: `moov` + `uuid`
  (Canon metadata `85c0b687-…`, `be7acfcb-…` chứa CRAW, `eaf42b5e-…`) + `mdat`.
  Nếu sau này chọn container `.CRM` thì header cần sinh ra chính là MainHeader 0x80 B +
  SubHeader 0x600 B mà §15 của RE map đã decode.

### 🔧 Công cụ PC-side đã viết (Bước 3, phần không cần máy ảnh)

**`tools/crx_pack.py`** — đóng gói bitstream CRX từng frame thành file `.MLV` chuẩn, và dump
ngược lại để kiểm tra.

- Header/block viết đúng `mlv.h` của ML repo (`mlv_hdr_t` 16 B, `mlv_file_hdr_t` 60 B,
  `mlv_vidf_hdr_t` 32 B — selftest assert cả 4 kích thước struct).
- Mở rộng MLV được **ghi tài liệu trong chính file**: `videoClass = RAW(1) | FLAG_CRX(0x10)`.
  Mỗi frame mang **một CRX unit tự chứa** = `MainHeader 0x80 B + SubHeader 0x600 B +
  payload tile`, đúng thứ tự mà các builder trong ROM sinh ra (RE map mục 15/17).
  Consumer không biết CRX vẫn đọc được file như RAW class (an toàn).
- Lệnh:
  ```bash
  python3 tools/crx_pack.py selftest          # PASS (struct size + round-trip)
  python3 tools/crx_pack.py pack out.MLV --width 3840 --height 2560 --fps 25 \
                                    [--bit-depth 10] frame0.crx frame1.crx ...
  python3 tools/crx_pack.py dump out.MLV      # JSON: header + từng frame
  ```
- Đã kiểm chứng: `selftest` PASS 11/11 (4 assert kích thước struct + 7 assert round-trip:
  số frame, video class, cờ CRX, fps, kích thước payload, hai header, frameCount trong header).

Việc còn lại của Bước 3 sau khi có dữ liệu vàng: thay payload giả bằng bitstream thật từ
encoder CRaw (Bước 2) và thêm module `craw_rec.mo` để ghi trực tiếp trên máy.

---

## 6. Bước 4 — Ngân sách RAM & băng thông cho C-RAW video (phân tích số thật)

### 6.1 RAM đệm: dư rất nhiều
Từ `platform/R8.150/consts.h` (đo trên R8, movie mode, RAW LV on):

| Nguồn | Dung lượng | Ghi chú |
|---|---|---|
| `RscMgr` generic pool (type 0) | **47 MB** | `shoot_malloc` / `fio_malloc` |
| pool `0x0b` | **47 MB** | |
| pool `big` (`0x5/0x52/0x56...`) | **170 MB** | bị chặn khi RAW LV giữ area `0x40` |
| pool `0x58` | **24 MB** | |
| **DRAM3 WorkMem** (`exmem_dram3_alloc`, IBus-only) | **1549 MB / 19 range, range lớn nhất 4 × 220 MB** | nguồn tốt nhất cho **ring buffer IBus** |

⇒ **Ring buffer cho C-RAW không phải nút thắt.** Có thể đặt vòng 100–200 MB trên DRAM3
(IBus) cho bitstream CRX, đúng kiểu encoder cần địa chỉ IBus 64-bit.

### 6.2 Nút thắt thật: tốc độ ghi thẻ
Số liệu tính từ kích thước Bayer thật:

| Định dạng | pixel | raw 14-bit | C-RAW ~4:1 | 25p cần | 24p cần |
|---|---|---|---|---|---|
| 4K 16:9 `3840×2160` | 8.29 MP | 14.5 MB/frame | **3.6 MB/frame** | **90 MB/s** | 87 MB/s |
| Open Gate `3840×2560` | 9.83 MP | 17.2 MB/frame | **4.3 MB/frame** | **107 MB/s** | **103 MB/s** |
| 4K crop `1920×1080` | 2.07 MP | 3.6 MB/frame | **0.9 MB/frame** | 23 MB/s | 22 MB/s |

Kết luận thực tế:
- **`3840×2160` C-RAW 25p (~90 MB/s)** → cần thẻ **UHS-II V60/V90**; thẻ UHS-I 45 MB/s **không đủ**.
- **Open Gate `3840×2560` C-RAW 24p (~103 MB/s)** → **sát trần V90**, chỉ khả thi nếu tỉ lệ nén
  thực tế ≥ `4.5:1` (C-RAW có smoothing giúp việc này) **hoặc** hạ xuống 24p và crop nhẹ.
- **`1920×1080` C-RAW (~23 MB/s)** → chạy thoải mái cả thẻ 45 MB/s.

⇒ Bước 4 nên làm theo thứ tự: **1080p C-RAW (chắc chắn chạy) → 4K 16:9 25p (cần V90) →
Open Gate 3:2 24p (biên cuối)**. Không nên bắt đầu bằng Open Gate.

### 6.3 Điều cần đo trong Bước 2 để chốt các con số trên
1. **Tỉ lệ nén thật** của `EncIni`/`EncSet` với `cfg.bit_depth = 10/12/14` và `cfg.DWT` khác nhau
   (Lossless vs C-RAW) — đây là số quyết định mọi thứ.
2. **Thời gian nén phần cứng mỗi frame** — phải `< 40 ms` cho 25p.
3. `src`/`dst` phải là **địa chỉ IBus 64-bit** (params `+0x18`), nên input lấy từ `MEM1`
   (`0xE08488AC(1)`) và ring buffer đặt trên DRAM3 WorkMem là khớp tự nhiên.

### 🔧 Công cụ đo trên máy (Bước 2) — sẵn sàng chạy
- **`scripts/prepare_craw_card.sh`** — dọn thẻ, chỉ bật `ogprobe` + `craw_rec` với
  `arm = 2` (an toàn, không gọi code Canon), xoá mọi `*.RUN`, kiểm tra cặp
  `autoexec.bin` + `R8_150.sym` cùng build, verify `UIA.WAV`, in quy trình 3 điểm.
- **`Debug → CRX ctx snapshot`** (ogprobe) — read-only, in `*(0x2BEC4)`, `*(0x2BED0)`,
  `*(0x2BED8)`, `ctx[0x28]` (bảng channel), `ctx[24]` (active id), `ctx[26]`, và
  `record(active_id)` + **start callback `+0x18C`**.
- **`scripts/analyze_crx_ctx.py`** — đọc log, so 3 điểm, kết luận 1 trong 3:
  (i) ctx SỐNG ở Movie LV → mode 2 dùng được;
  (ii) ctx chỉ có ở still LV → phải tạo lại trong movie (cần Dengen/task);
  (iii) Canon chưa từng tạo ctx → chụp ảnh chưa đúng bước.
  `--selftest` PASS 3/3; regression test QEMU cũng gọi cả selftest lẫn log thật.
- **`scripts/rehearse_craw_session.sh`** — diễn tập **toàn bộ** phiên đo trong QEMU:
  `prepare_craw_card.sh` → boot → hook `CRAWCTX.RUN` → `analyze_crx_ctx.py` → verdict.
  Đã chạy PASS end-to-end; chỉ khác máy thật ở chỗ QEMU không có đường chụp ảnh tĩnh
  nên verdict là "never built the ctx" (đúng kỳ vọng). Mục đích: **không đốt một
  chuyến ra máy thật vì lỗi dây chuyền**.

# 6K Scope trên R8 — Kết quả Phase 0 (nghiên cứu ROM, chỉ đọc)

**Ngày:** 2026-12-15. **ROM:** `gang100.bin`, base `0xE0000000`. Disasm bằng capstone (Thumb).
**Plan gốc:** `R8_6K_SCOPE_DEEPSEEK_PLAN.md`.

## Kết luận: **ĐI TIẾP** (GO có điều kiện)

Đường movie của R8 vẫn giữ nguyên nhánh **8K (7680 / 8192 × 4320)** của DIGIC X ở mọi tầng: encoder driver, CodecMgr, MovieRecorder, MP4 writer/sender và Orca resize. Vì vậy chiến lược cho 6K là: **đi qua slot 8K rồi patch hằng số của slot đó thành 5952×2496.** Open Gate hiện tại cũng đang làm đúng như vậy với CodecMgr ring (S8/S9/S10).

**Điều kiện còn mở:** ngân sách bộ nhớ LV (`e01`, vùng r3) và việc test thật encoder ở chiều rộng 5952.

---

## 3.1 Switch W/H ở `Prima::ImgDevOrcaParam.c` (`0xE017E86C`) — [XÁC NHẬN]

Bảng `tbb` tại `0xE017E894` (8 byte: `10 13 13 10 04 04 04 08`):

| Index | Nhảy tới | W × H |
|---|---|---|
| 0, 3 | `0xE017E8B4` | **3840 × 2160** (`mov.w r2,#0xF00`; H = `r1` = `0x870` tại `0xE017E888`) |
| 1, 2 | `0xE017E8BA` | assert (index không hợp lệ) |
| 4, 5, 6 | `0xE017E89C` | 4096 × 2160 (W mặc định `0xE017E880`) |
| 7 | `0xE017E8A4` | 2048 × 1080 |

- Struct đầu ra: `out[+4]` = W, `out[+0x10]` = W, `out[+0x14]` = H.
- Đây là tham số **Orca** (develop/hiển thị), không phải encoder. Ogate đã patch H ở đây (`OG_ORCAP_H`). Với 6K thì đổi thêm `0xE017E8B4` thành `movw r2,#5952`.

## 3.2 Các chỗ dùng hằng 3840/2160 trên đường movie — [XÁC NHẬN cho các dòng dưới]

Script quét `cmp.w`/`mov.w`/`movw` có immediate: `python3 scripts/scan_cmp_imm.py` (bản tái lập được, quét cả vùng Sitter; 1521 instruction start, 8 ứng viên bị loại là data). Kết quả ban đầu: 178 lệnh có #3840. Các chỗ liên quan tới movie:

| Địa chỉ | File | Việc nó làm | Có nhánh 8K? | Việc cho 6K |
|---|---|---|---|---|
| `0xE05ADA54..ADD8` | EncDrvWrapperH26X.c | Map W → H → **size class**: 1280→0, 1920→1, 2048→2, **3840→3**, 4096→4, **7680→5**, **8192→6** (H 4320 = `0x438<<2`) | **Có** | Dùng class 3 (đang chạy, đã patch H) hoặc class 5. Phải thêm W=5952 vào chỗ so sánh |
| `0xE05ACFC2..D03A` | EncDrvWrapperH26X.c | Đặt `[r1+0x78]` (0x67/0xE7) theo W ∈ {1920, 2048, 3840, 4096} và fps 50/60 | — | Ở 24/25/30p field này = 0 (comment `ogate.c` dòng khoảng 1971). Kiểm tra lại khi W = 5952 |
| `0xE0902D0C..D66` | CodecMgr.c | Ring size theo class: 0→1280×720, 1→1920×1080, 2→2048×1080, 3→3840×2160, 4→4096×2160, **5, 6 → 8192×4320** | **Có** | Ogate đã đổi class 3 sang slot 8K (S8 `0xE0902D1C`) và sửa W/H (S9 `0xE0902D60`, S10 `0xE0902D64`). Với 6K chỉ cần đổi giá trị thành 5952/2496 |
| `0xE07BCE14`, `0xE07BD16A` (+ case `#0x1E00` / `#0x2000`) | MovieRecorder.c | Ghi W/H vào `[r0+0x20/0x24]` theo size, có case 7680 và 8192 | **Có** | Ogate đã patch H tại `0xE07BCDE0`/`0xE07BD136`. Thêm W |
| `0xE06CAC60..AC92` | MovMp4Writer.c | **Danh sách W được phép**: 640/1280/1920/2048/3840/4096/7680/8192. Ngoài danh sách này thì log rồi `return 3` | **Có** | **Bắt buộc patch**, ví dụ đổi `cmp.w r0,#0x1E00` (`0xE06CAC88`) thành `#5952` |
| `0xE06B4824..4850` | MovMp4Sender.c | Danh sách giống MP4 writer | **Có** | Patch giống trên (`0xE06B4846`) |
| `0xE09C0854..086C` | OrcaCtrlResizeDSML.c | Map 2048→1920, 4096→3840, 8192→7680 | **Có** | Kiểm tra khi đi slot 8K |
| `0xE0CD47EC` | ImgSche::MemWrapService.c | `mov.w r5,#3840` rồi gọi `0xE0A49F8A(3840,0,0)`, là **tính kích thước bộ nhớ** | ? | **Phải đọc tiếp**: đây có thể là buffer LV/develop |
| `0xE0130A12` | Prima::DevelopCmd.c | Ghi 3840 vào một tham số develop | ? | Đọc tiếp |
| `0xE0115006`, `0xE0115464` | Cop.c, ImgScheCmd.c | Chỉ in debug (`printf`) | Không | Bỏ qua |

Hằng số 2160 trên đường movie (một phần đã được ogate patch): `0xE07BCDE0`, `0xE07BD136`, `0xE06AEAB8` (Mp4Sender), `0xE09D174E` (OrcaCtrlUtil), `0xE09E7A88` (OrcaController), `0xE05E77F8` (CVrmCalc), `0xE0B195DA`.

**Chọn 5952 × 2496 là có lý do kỹ thuật [XÁC NHẬN]:**
- `5952 = 0x1740 = 0xBA ror 27` và `2496 = 0x9C0 = 0x9C ror 28` đều là **Thumb modified immediate**, nên patch được bằng 1 lệnh `cmp.w`/`mov.w` 4 byte.
- `6000 = 0x1770` thì **không** encode được, sẽ phải dùng `movw` và tốn thêm chỗ.

## 3.3 Encoder — [XÁC NHẬN có code 8K; SUY LUẬN phần cứng làm được]

- **Không có** bảng số liệu nào chứa cặp 7680×4320 hay 8192×4320 (quét u16/u32 ra 0 kết quả). Nhưng **code** có xử lý 8K ở EncDrvWrapperH26X (class 5/6), CodecMgr (ring 8192×4320), MovieRecorder, MP4 writer/sender và Orca.
- Các record encoder (`0xE2228000..0xE222C000`) không chứa W/H. Chúng chỉ chứa level/bitrate/GOP, đã được ogate nâng lên L6.1.
- Suy luận: phần cứng là DIGIC X giống R5 (máy quay được 8K30), và firmware R8 vẫn giữ toàn bộ đường 8K. Vì vậy encoder **không bị chặn ở 4096**.
- Tốc độ pixel 6K24 là 356 Mpx/s, thấp hơn 8K30 (995 Mpx/s).
- **Cổng encoder đều là whitelist cặp (W,H), có nhánh 8K:** `0xE05AD9F2` nhận 1280/1920/2048/3840/4096/**7680/8192**; `encsize2` (`0xE05CF098`), MovieRecorder (`0xE07BCE14/2C`), CodecMgr (`0xE0902D50..66`) đều có nhánh 7680×4320/8192×4320. **[XÁC NHẬN]** chi tiết: `R8_6K_SCOPE_PHASE0_ENCODER.md`.
- **Sitter tự guard** W ∈ [320, 8192], H ∈ [240, 4320] (`0x6003D758..6A`), warning `PIC SIZE Error` @ `0xE1D1FF68`: 5952×2496 lọt. SPS builder lấy W/H từ context u16 `+142/+144` → SPS `+58/+60` → ue(v) `0x6002DB1E/2C` (không hardcode 3840). **[XÁC NHẬN]**
- **Rào cản thật là buffer Suite B (10-bit 4:2:2)** tại `0xE087A8BC` (assert `:0x511/0x518/0x51F`): 4K50 cần B1=0x1900000 (25 MiB) / B2→B3=0x500000; **5952×2496 cần B1 ≥ 0x2700000 (39 MiB), B2 ≥ 0x1500000 (21 MiB), B3 = 0x540000**. Phải tăng tại `0xE05AC300/304`: `0x900370AA→0x9003701C`, `0x7088F04F→0x70A8F04F` ⇒ Heap 11 (Pool 11) cần thêm ~15.25 MiB (B1+B2+B3 = 65.25 MiB). **[XÁC NHẬN]**
- **Không có giới hạn cứng W ≤ 4096.** Đường W/H: `encsize2` → wrapper `+0x2FE40/44` → AllocCvram (`0xE05AE23C`) → gate `0xE05AD9F2` → CodecMgr `0xE0902C64` → VCodec ctx `+0x8C/0x90` (`0xE05AC772..7E`) → DRAM init-param `+0x43C/+0x440` (`0xE087A5C8/D2`, base `[[0x1C898]+4]`). Không có ghi MMIO W/H nào từ ARM (nằm trong Sitter).
- **Patch cổng W chính:** `0xE05ADA6C` `0x6F70F5B9→0x5FBAF5B9` (cmp W 3840→5952; 5952 encode được imm12 `0xDBA`); `0xE05ADABC` `0xD10E428E→0xBF00428E` (nop check H). 5952×2496 = 93×64 / 39×64 (CTB32: 186×78) → khuyến nghị **5952×2496** (6000×2512 không chia hết 32/64 và 6000 không encode được làm cmp immediate).
- **Chưa biết:** 78 CTB rows / 8 slice có bị đòi chia đều không; ánh xạ chính xác ARM DRAM `+0x43C/+0x440` ↔ Sitter context `+48/+56`; thanh ghi VCE/VE cụ thể (trong Sitter).

## 3.4 Scaler / develop — [XÁC NHẬN có record 1:1 ở chiều rộng 6000]

- 4 "record scaler" `0xE22CAB9C/AC0C` (PprchMvDevelop) và `0xE22DA668/DA738` (MultDirect md[0]) thực chất là 4 khối 16 B `{outW, inW, outH, inH}` = `{3840, 6000, 2160, 3374}` nằm trong `PprchMvDevelop` rec[19] (`+0x4E8/+0x558`) và `MultDirect` md[0] (`+0x908/+0x9D8`); phía FHD có bản `{1920, 6000, 1080, 3374}`. `inH = 3374 = 3375−1`. `b0/b1 = 1840/1534` là 2 đoạn dọc (`b0+b1=inH`), không phải band ngang. **[XÁC NHẬN]** chi tiết: `R8_6K_SCOPE_PHASE0_SCALER_MEM.md`.
- **Ogate hiện chỉ đổi H** (`+0x4F0/+0x4F4`, `+0x560/+0x564`, `+0x910/+0x914`, `+0x9E0/+0x9E4`); các ô W `og_dev_apply_v`/`OG_SCALER_*` chưa được dùng. Stock đã có mode **1:1** (`{3744,3744,2106,2106}`); `inW` max 6000; **`outW` stock max 5484 trong các record downscale**, còn record 1:1 có `outW = 6000` (0xE22D4800) → 5952 vẫn là giá trị mới, phải patch W ở ≥5 chỗ hard-code 3840 (Orca W `0xE017E8B4`, MovieRecorder `0xE07BCE14/6A`, enccls `0xE05ADA6C`, MVP `0xE0B195C8` + size table/live RAM/encsize2) và YUV stride hiện 4096. **[XÁC NHẬN format / CHƯA BIẾT phần cứng]**
- ROM **đã có** các record 1:1 6000→6000 ở `0xE22D4800` (khoảng 20 record, dạng `{6000,6000,3374,3374,3008,…,1534}`) và 1:1 3744 (`0xE22CC18C..`) — khớp `b7b0a54`/`R8_6K_DATAFLOW_RAM.md`. 5952×2496 **biểu diễn được** trong format này [SUY LUẬN].
- **Guard `rec+0 != 3840`** (plan §4.1) thực tế là `ogate.c:757` (nay `og_sensor.c` `ogate_table_apply`) — kiểm bảng size table `0xE1F80BAC`, không phải 4 khối scaler. Các chỗ khác sẽ từ chối/không khớp khi outW=5952: DevPathParam (`0xE1042D58`, 6 record 3840×2160), encsize2 S2, live pairs (`0x23604..`), PostDev `W−1=3839` cứng, playback `MVP` (`0xE0B195C8`).
- **Việc cho Phase 2:** dùng record 1:1 `0xE22D4800` làm mẫu 6K (5952 ← 6000, 2496 ← ~2516) thay vì ép record oversample 3840; đồng thời patch W ở 4 khối scaler và các chỗ trên.

## 3.5 Bộ nhớ — [SUY LUẬN, cần đo trên máy]

| Khối | Hiện tại (3840×2560) | 6K (5952×2496) | Ghi chú |
|---|---|---|---|
| M1 image ring (CodecMgr) | 15.00 MiB × 5 = 75 MiB (heap 5: 106.58 MiB, hoặc 166.08 MiB khi dùng kind-1) | **23.25 MiB × 5 = 116.25 MiB** (5952×2560×1.6 B) | **Không vừa** heap 106.58. **Vừa** heap kind-1 166.08 (chỗ `0xE0770BCC`, ogate đã dùng cho 10-bit 50p): 116.25 + M2 22 + M3 6.75 ≈ 145 MiB. `og_r8_enc_*_6k_cells` trong `og_memory.c` đã dựng theo hướng này (M1 120 MiB, M2 22 MiB, Ring 5) — **suy luận, chưa đo** |
| B1/B2/B3 (10-bit 4:2:2, Suite B) | B1=25.0, B2→B3=5.0 MiB (4K50: 0x1900000 / 0x500000) | **B1 ≥ 39 MiB (0x2700000), B2 ≥ 21 MiB (0x1500000), B3 = 0x540000** | Bắt buộc theo assert `0xE087A8BC`; patch `0xE05AC300/304` (`0x900370AA→0x9003701C`, `0x7088F04F→0x70A8F04F`); Heap 11 cần thêm ~15.25 MiB (tổng 65.25 MiB). **[XÁC NHẬN]** |
| `e01` YUV LV (mnav, r3) | 15 MB × 3 (r3 dùng 125.00/127.31 = dư 2.31) | **`e01 = stride×H×1.5 B`** (4K dùng stride 4096 → 4096×H×1.5): 5952×2496 = **21.25** (stride 5952) / **21.94** (6144) / **29.25** (8192) MiB/khung → `×2` = 42.50/43.88/**58.50**; `×3` = 63.76/65.81/**87.75** | `e00×2` = 80 M. `e01×3 + e00×2` vượt r3 16.4–18.5 M (stride 5952/6144) / 40.4 M (8192). **`e01×2` vừa r3 chỉ khi stride ≤ 6144** (dư 4.81/3.44 M); stride 8192 ×2 = 138.50 > 127.31 (vượt 11.19 M). Cần **đo stride thật**; `e01×2` là tổ hợp chưa có tiền lệ (tiền lệ cũ: `e01×2` ở **r4** + `e12×2`). Dời `e01` sang r4 chỉ vừa khi cắt sensor |
| `e12` RAW (r4) | 23.625 MB × 3 (r4 dùng 70.875/77.33 = dư 6.46) | `e12 = 6048×H_raw`: full 23.625 M/khung; cắt sensor ~2600 dòng → 15.11 M/khung (×3 = 45.34 M) | r4 luôn là r4; đủ chỗ cho `e01` chỉ sau khi cắt sensor |

Số liệu/ngân sách đầy đủ ở `R8_6K_SCOPE_PHASE0_SCALER_MEM.md` §2.5 (r3 = 127.31 M, r4 = 77.33 M; các phương án A–M: `e01×2` r3 vừa; `e01×3` r3 không vừa; `e01`→r4 cần cắt sensor; `e00` consumer = [CHƯA BIẾT]).

## 3.6 Readout — [XÁC NHẬN]
Slot 0 đọc toàn sensor mất 15.21 ms, thấp hơn khung 24/25/30p (41.7/40/33.4 ms). **Đính chính plan §3.6:** chỉ **30p** dùng row 11 (T2=1244, T6=12192); **24/25p dùng row 12** (T2=2068, T6=18281) — cả hai đều slot 0 (row 13→slot 0); dư V-blank 12.48/6.93/8.65 ms. Readout không chặn 6K. **[XÁC NHẬN]** (ROM `0xE138CFC4` stride 34; row→slot `0xE1393C9C`; chi tiết `R8_6K_SCOPE_PHASE0_SCALER_MEM.md` §3). Cắt sensor ~2600 dòng: cần H=`0x0A28` (`0x0A2816C8/0x0A281518`) + kéo theo develop/aegrid/shading; centering/Y-offset = [CHƯA BIẾT] → lần chạy 6K đầu **không cắt sensor**.

---

## Bảng go/no-go

| Hạng mục | Trạng thái | Nhãn |
|---|---|---|
| Encoder nhận W > 4096 | **GO**: whitelist có 7680/8192, Sitter guard W≤8192, SPS lấy W u16; **rào cản = buffer Suite B** B1/B2/B3 (patch 0xE05AC300/304, thêm ~15.25 MiB Heap 11); gate W `0xE05ADA6C` → `0x5FBAF5B9` | XÁC NHẬN (code) / CHƯA BIẾT phần cứng |
| Scaler/develop ở chiều rộng 6000 | Có record 1:1 6000; phải patch W ở 4 khối scaler + 5 chỗ hard-code 3840; outW stock max 5484 | XÁC NHẬN format / CHƯA BIẾT HW |
| MP4 writer/sender | Danh sách W cứng: 2 chỗ `0xE06CAC88`, `0xE06B4848` (T1, thay 7680→5952); + OrcaParam/MovieRecorder×2/enccls/MVP (T2) | XÁC NHẬN |
| Codec ring M1 | Vừa nếu dùng heap kind-1 (166 MiB): M1 120 + M2 22 + M3 6.75; Ring 5 | SUY LUẬN |
| `e01` LV (r3) | `e01×3` vượt r3 16.4–18.5 M (stride 5952/6144) / 40.4 M (8192); `e01×2` vừa r3 (dư 3.4–4.8 M) **chỉ khi stride ≤ 6144**, stride 8192 vượt 11.2 M; dời r4 cần cắt sensor | SUY LUẬN, **cần đo stride/e00** |
| Readout / timing | Dư: 30p row 11, 24/25p row 12, slot 0 15.21 ms | XÁC NHẬN |

## Đính chính & bổ sung (review 15/12/2026)

Bản Phase 0 đầu (do Claude viết) đã được đối chiếu lại bằng 2 báo cáo RE chi tiết; các đính chính đã gộp vào §3.2–3.6 ở trên:

1. **§3.6:** 24/25p dùng timing **row 12** (T2=2068, T6=18281), chỉ 30p dùng row 11 (T2=1244, T6=12192) — không phải "24/25/30p row 11".
2. **§3.5:** `e01 = 4096×H×1.5 B` (không phải 1.6 B/px): 5952×2496 = 21.25/21.94/29.25 MiB tuỳ stride 5952/6144/8192; `e01×3 + e00×2` vượt r3 16.4–18.5 M, `e01×2` **vừa** r3 (dư 3.4–4.8 M) với stride ≤6144, stride 8192 thì vượt 11.2 M; r3 = 127.31 M, r4 = 77.33 M.
3. **§3.3:** không có giới hạn cứng W≤4096; Sitter guard W∈[320,8192]; **rào cản thật là buffer Suite B** (B1≥39 MiB, B2≥21 MiB, B3=0x540000) — patch `0xE05AC300/304`; gate W `0xE05ADA6C`.
4. **§3.4:** 4 khối scaler là `{outW,inW,outH,inH}` trong `PprchMvDevelop` rec[19] / `MultDirect` md[0]; ogate chỉ đổi H; `outW` stock max 5484; guard `rec+0!=3840` là bảng size table (không phải scaler).
5. **§3.2:** script rà soát tái lập được: `python3 scripts/scan_cmp_imm.py` (thay `scan.py`); loại 8 ứng viên là data.

**Báo cáo chi tiết (appendices, bằng chứng + disasm):**
- `R8_6K_SCOPE_PHASE0_ENCODER.md` — §3.3: đường W/H, whitelist, Sitter, SPS, buffer Suite B, bảng patch words, go/no-go encoder.
- `R8_6K_SCOPE_PHASE0_SCALER_MEM.md` — §3.4/3.5/3.6: scaler records, memory map 3.5, ngân sách r3/r4 (phương án A–M), timing/readout/senwin.

## Việc tiếp theo (Phase 1, cần Tung duyệt vì phải sửa code)

1. Đọc nốt `MemWrapService` (`0xE0CD47EC` → `0xE0A49F8A`) và `DevelopCmd` (`0xE0130A12`) để biết hai chỗ này tính buffer gì.
2. Chạy probe trên máy (module `ogprobe`, chỉ đọc) để dump map mnav r3/r4 thật ở Open Gate 25p, rồi chốt phương án bộ nhớ cho `e01`.
3. Sau đó mới vào Phase 2: preset riêng `og_6k_*`, đi qua slot 8K, mỗi bước một build.

# Review: C-RAW (CRX) encoder cho `mlv_lite` — lỗi còn lại, khả năng thành công, thông tin còn thiếu

Phạm vi: `modules/raw_video/mlv_lite/craw_crx.{c,h}` (273 dòng) + các điểm tích hợp trong
`mlv_lite.c` (5086 dòng): `crx_write_vidf()`, hook start/stop, nhánh ghi trong
`write_frames()`, menu, cờ video class.

Phương pháp: đọc code + đối chiếu với `analysis/R8_CRAW_INTO_MLVLITE_PLAN.md` (địa chỉ ROM đã
verify bằng disassembly) và `analysis/CRAW_RECORDING_REVIEW.md`. Build lại module để xác nhận
trạng thái: **`mlv_lite.mo` build sạch, 0 warning, 82 256 byte**.

---

## 1. Kết luận ngắn

| Câu hỏi | Trả lời |
|---|---|
| Code có biên dịch & tích hợp đúng chỗ? | **Có.** Đường raw uncompressed không bị ảnh hưởng; CRX chỉ thay phần body của VIDF. |
| Còn bug? | **Có, 12 lỗi** — 3 lỗi mức cao có thể làm hỏng file hoặc treo encoder, 5 mức trung bình, 4 mức thấp. |
| Khả năng thành công? | **API (gọi encoder) ~85%**; **ra file CR3 đọc được ngay lần đầu ~15–25%**; **khả thi tổng thể ~60–70%** nếu có 2–4 lượt máy để đo các ẩn số ở §4. |
| Thông tin còn thiếu? | **10 ẩn số**, trong đó 3 cái chặn hoàn toàn (descriptor layout, address space của source, kênh DRAM của output). |

Lý do ước lượng: phần *giao tiếp với encoder* đã được verify bằng disassembly (manager tồn tại,
`StartEncode` gọi được, callback/event, cờ init). Nhưng phần *dữ liệu vào/ra* — thứ quyết định
file có decode được hay không — **chưa có một byte nào được verify trên máy**.

---

## 2. Lỗi đã xác nhận

### B1 — 🔴 Dùng buffer sau khi đã trả lại encoder
`craw_crx.c:195`

```c
/* hand the buffer back before returning ... */
((alg_free_t)(ALG_FN_FREE | 1u))(crx_handle, 0, 0);
crx_handle = 0;
return 0;
```

`FreeEncBuffer` **post event 4** vào queue `mgr+0x4` (kế hoạch §3d) — tức là **bất đồng bộ**.
Sau khi `craw_crx_encode()` return, `crx_write_vidf()` mới bắt đầu
`FIO_WriteFileIBus(f, fr.hdr_fio, fr.hs)` và các chunk (`mlv_lite.c:3539-3543`). Trong khoảng
đó task `algsmgr` có thể đã xử lý event free và **tái sử dụng buffer cho frame khác**.

Hậu quả: bitstream ghi ra thẻ là dữ liệu của frame khác (hoặc dữ liệu đang bị ghi đè) ⇒ file
hỏng, mà **không có lỗi nào được báo**.

**Sửa:** trả handle ra ngoài (`craw_crx_encode(..., uint32_t *handle_out, ...)`), gọi
`FreeEncBuffer` **sau** khi ghi xong trong `crx_write_vidf()`, và free cả ở nhánh lỗi ghi.

---

### B2 — 🔴 Descriptor làm mất kênh DRAM của địa chỉ nguồn
`craw_crx.c:157`, `mlv_lite.c:3491-3497`

```c
/* mlv_lite.c */
src = dram_ch ? (((uint64_t)dram_ch << 32) | (uint32_t)ptr) : (uint64_t)(uint32_t)(uintptr_t)ptr;
src += VIDF_HDR_SIZE;
/* craw_crx.c */
desc[6] = (uint32_t)(src_ibus & 0xFFFFFFFFu);   /* ← bỏ mất dram_ch */
```

`src` được dựng dạng `(ch<<32)|phys` giống `write_buffer()` (dòng 3435) — nhưng khi đưa vào
descriptor chỉ lấy 32 bit thấp. Nếu encoder cần địa chỉ dạng IBus (có marker/kênh), nó sẽ đọc
sai vùng nhớ; nếu nó cần `ch:addr` 64-bit thì field đó phải là 64-bit (2 word).

Đây là **cùng loại lỗi với `crx_ibus_to_fio()`** nhưng ngược chiều: ở output ta *thêm* kênh
(đoán Ch2), ở input ta *bỏ* kênh — hai chỗ không nhất quán.

---

### B3 — 🔴 Giả định sai về pitch/packing của frame nguồn
`mlv_lite.c:3757`

```c
int crx_rc = craw_crx_start(res_x, res_y, 14, res_x * BPP / 8);
```

- `line = res_x * BPP / 8` là **pitch của container**, trong khi pitch thật của EDMAC là
  `raw_lv_edmac->xb & 0x3FFFE` (`raw.c:799`) và R8 có nhiều chế độ readout
  (2064×688 / 6192×3496 / 6192×4120 / 2064×1168).
- Slot chỉ chứa `res_x*res_y*BPP/8` byte (`mlv_lite.c:806`), nhưng nếu frame thật trong slot là
  **readout đầy đủ** lớn hơn `res_x` thì các dòng bị lệch pitch ⇒ encoder đọc rác.
- Chưa chứng minh encoder chấp nhận **LE14 LSB-first** (định dạng mlv_lite đang ghi) hay cần
  16-bit word / packed 10–12 bit.

Ba giả định này độc lập nhau; sai một cái là bitstream vô nghĩa.

---

### B4 — 🟠 Cắt chunk im lặng thay vì báo lỗi
`craw_crx.c:182`

```c
if (n > CRAW_CRX_MAX_CHUNKS) n = CRAW_CRX_MAX_CHUNKS;
```

Header CRXV ghi `n` đã bị cắt và `blockSize` chỉ tính các chunk đã cắt ⇒ **file trông hợp lệ
nhưng thiếu dữ liệu**. Đúng ra phải `return -5` và ghi log.

---

### B5 — 🟠 Không kiểm tra `hs` / chunk size trước khi ghi
`mlv_lite.c:3526-3543`

`fr.hs` và `fr.chunk_size[i]` lấy thẳng từ ROM API rồi dùng làm độ dài `FIO_WriteFileIBus` và
`blockSize`. Nếu API trả 0 hoặc giá trị rác (handle sai, callback sớm), ta ghi 0 byte hoặc ghi
hàng trăm MB từ một địa chỉ rác.

**Sửa:** chặn `hs` trong khoảng hợp lý (ví dụ 32 B .. 1 MB), `chunk_size[i] > 0`,
`sum < res_x*res_y*BPP/8 + 1 MB`.

---

### B6 — 🟠 C-RAW và H.264 proxy không loại trừ nhau
`mlv_lite.c:3755-3770`

`craw_crx_start()` (xoá cờ init encoder) chạy **trước** nhánh `use_h264_proxy()`, mà nhánh đó
`free_buffers()` + `movie_start()` — tức Canon khởi động encoder movie của nó. Hai bên dùng
**cùng một algsmgr manager**. Không có `if (OUTPUT_CRX && use_h264_proxy())` chặn.

**Sửa:** từ chối C-RAW khi H.264 proxy bật (hoặc ngược lại), báo NotifyBox rõ ràng.

---

### B7 — 🟠 Timeout làm rò ring buffer
`craw_crx.c:170-175`

Khi hết `timeout_ms` mà không có callback: `crx_handle` = 0 nên không free được; encoder vẫn
giữ buffer. Ring chỉ có ~8 slot ⇒ sau ~8 frame timeout, **mọi encode sau đều fail**. Không có
`FreeAllEncBuffer()` (event 7) để reset.

**Sửa:** khi `wait_rc != 0` gọi `FreeAllEncBuffer()` một lần và báo lỗi cứng để dừng clip.

---

### B8 — 🟡 Xoá cờ init nhưng không gọi `algsmgrEncInit`
`craw_crx.c:127`

Code chỉ `RD32(crx_flag_addr) = 0` rồi dựa vào việc Canon sẽ gọi init sau đó. Nếu không, encoder
vẫn ở trạng thái Canon init lần trước (profile khác) và descriptor của ta bị bỏ qua một phần.

**Sửa:** log giá trị cờ sau frame đầu; nếu vẫn `0` thì gọi `algsmgrEncInit` trực tiếp
(`0xE088280C`) hoặc báo lỗi.

---

### B9 — 🟡 `stop()` khôi phục cờ có thể đè trạng thái Canon
`craw_crx.c:137`

`RD32(crx_flag_addr) = crx_flag_old` ghi đè **bất kể** Canon đã đổi cờ trong lúc quay. Nếu Canon
tự init encoder giữa clip, ta ghi lại giá trị cũ ⇒ lần quay sau Canon bỏ qua init.

**Sửa:** chỉ khôi phục nếu cờ hiện tại vẫn là `0` (giá trị ta đặt).

---

### B10 — 🟡 Có thể không khớp geometry với crop/offset
`mlv_lite.c:806, 3757`

Slot chứa `VIDF_HDR_SIZE + res_x*res_y*BPP/8 + 4`, nhưng `update_cropping_offsets()` có thể làm
frame bắt đầu lệch trong slot. `crx_write_vidf()` luôn dùng `ptr + VIDF_HDR_SIZE` làm nguồn. Nếu
mode có crop offset ≠ 0, nguồn lệch.

**Sửa:** dùng đúng offset đang dùng cho đường uncompressed, và assert `slot.size` khớp
`frame_size_uncompressed`.

---

### B11 — 🟢 Log ghi chunk[1], chunk[2] khi `n < 3`
`mlv_lite.c:3516`

`fr.chunk_size[1]`, `[2]` được truyền vào log dù `n` có thể = 1 (đã memset 0 nên không rác, chỉ
gây hiểu nhầm khi đọc log).

### B12 — 🟢 `craw_crx_log_flush()` chỉ chạy ở stop
Nếu clip bị dừng do crash/treo, mất toàn bộ log — trong khi log chính là thứ cần nhất lúc đó.
Cân nhắc flush mỗi N frame hoặc khi `craw_crx_encode` fail liên tiếp.

---

## 3. Những gì code đang làm **đúng** (không nên sửa)

- `StartEncode` được gọi qua `(fn | 1)` (Thumb bit) — đúng.
- `desc` là 22 word = `0x58` byte, khớp `mul r0, r7, #0x58` trong ROM.
- `GetMainHeader` / `GetRingList` chỉ gọi **sau** callback — đúng theo kế hoạch §3d.
- Drain semaphore trước mỗi encode — chống stale signal, đúng.
- UTF: `crx_flag_old` phải ∈ {0,1} mới cho chạy — guard tốt, tránh poke nhầm field.
- VIDF: dùng `hdrbuf[VIDF_HDR_SIZE]` zeroed thay vì ghi 64 byte từ struct 32 byte — đúng.
- Nhánh CRX nằm **sau** kiểm tra 4 GB — đúng.
- `num_frames = 1` khi CRX — đúng (mỗi VIDF là CRXV kích thước biến đổi).
- Đường uncompressed không bị đụng (tách translation unit) — đúng thiết kế.

---

## 4. Thông tin **chưa patch / chưa có** (10 ẩn số)

| # | Ẩn số | Vì sao chặn | Cách đo |
|---|---|---|---|
| 1 | **Layout descriptor** `desc[1..7]` | Đang suy từ EOS R fork. R8 có bảng type 0..22 nhưng ý nghĩa từng word trong 0x58 byte chưa verify | Dump descriptor Canon tự dựng: hook `StartEncode` caller `0xE05AF904` hoặc dùng probe hiện có để chụp vùng nhớ quanh descriptor |
| 2 | **Không gian địa chỉ của `desc[6]` (source)** | IBus form? kênh? 64-bit? | So sánh với descriptor Canon dựng cho movie (cùng ẩn số #1) |
| 3 | **Kênh DRAM của buffer output** | `CRX_DEFAULT_DRAM_CH = 2` là **đoán** | Đọc `state[0xa0]` của object tương ứng (consts.h:154-175), hoặc ghi thử + so SHA-256 |
| 4 | **`desc[0]` type nào = lossless CR3** | Đang dùng 0 | Bảng type 0..22 ở `0xE0A2D0EC`; cần map type → codec |
| 5 | **Định dạng pixel nguồn** (LE14? 16-bit? 10-bit packed?) | Chưa verify | Ghi 1 frame rồi decode trên PC; hoặc so với buffer Canon đưa vào encoder |
| 6 | **Pitch/stride thật encoder mong đợi** | Đang dùng `res_x*14/8` | Như #5 |
| 7 | **Latency encode thực tế** | Timeout 1000 ms là đoán | Đo `ms` trong `CRAW_TEST.LOG` frame đầu |
| 8 | **Số chunk tối đa** | Giả định ≤ 8 | Log `n` thực tế |
| 9 | **CMP1 main header có cần bọc thêm gì** (container CR3) | Đang ghi nguyên `hs` byte | So header với file CR3 mẫu (hoặc EOS R fork) |
| 10 | **Có cần `NotifyEndEncode` (event 10) mỗi clip?** | Chưa gọi | Thử không gọi → nếu Canon treo/không free thì phải gọi |

Thêm: **chưa có bằng chứng nào encoder chấp nhận frame từ DRAM3 của mlv_lite.** Canon đưa frame
cho encoder từ buffer nội bộ của nó (develop path), không phải từ DRAM3 IBus-only. Đây có thể là
ẩn số lớn nhất trong tất cả.

---

## 5. Khả năng thành công — ước lượng có lý do

| Tầng | Đã verify | Ước lượng |
|---|---|---|
| Manager tồn tại, gọi được `StartEncode` | ✅ disassembly + probe Phase 0 | **85 %** |
| Callback đến, lấy được handle | ✅ disassembly (event 2 → cb) | **80 %** |
| `GetMainHeader`/`GetRingList` trả dữ liệu hợp lý | Một phần (offset đọc từ ROM) | **60 %** |
| Descriptor đúng (encoder nhận frame) | ❌ | **35 %** |
| Địa chỉ/kênh/định dạng nguồn đúng | ❌ | **35 %** |
| Bitstream ra là CR3 decode được | ❌ | **25 %** |
| **End-to-end lần chạy đầu** | — | **~15–25 %** |
| **Sau 2–4 lượt máy có đo đạc** | — | **60–70 %** |

Không nên hứa hơn: phần khó không phải gọi API mà là **đúng định dạng dữ liệu** — thứ mà mỗi
lượt máy chỉ trả lời được một phần.

---

## 6. Thứ tự sửa đề xuất

### Nhóm A — sửa ngay, không cần máy (an toàn, rẻ)
1. **B1** trả handle, free sau khi ghi — *quan trọng nhất*, sửa được ngay.
2. **B4** fail thay vì cắt chunk.
3. **B5** kiểm tra `hs`/chunk size.
4. **B6** chặn C-RAW + H.264 proxy.
5. **B7** `FreeAllEncBuffer` khi timeout.
6. **B9** chỉ khôi phục cờ nếu vẫn là 0.
7. **B11/B12** log đúng và flush khi lỗi.

### Nhóm B — cần máy (theo thứ tự)
1. Chạy probe Phase 0 hiện có → xác nhận manager + cờ (đã có sẵn trong `ogprobe`).
2. Probe mới: **dump descriptor Canon tự dựng** (giải ẩn số #1, #2, #4) — cách rẻ nhất là
   hook `0xE05AF904` hoặc copy vùng descriptor của Canon khi quay movie.
3. Encode 1 frame, ghi ra file, decode trên PC (giải #5, #6, #7, #8).
4. Chỉ sau đó mới bật ghi CRX hàng loạt.

### Nhóm C — chỉ làm khi A+B xong
- Ghi trực tiếp không qua slot (Direct source), 4K, HFR.

---

## 7. Đã sửa ngay trong lượt review này (nhóm A)

Các lỗi dưới đây đã được sửa và **build lại sạch (0 error / 0 warning)**, harness PASS:

| Lỗi | Sửa cụ thể |
|---|---|
| **B1** dùng buffer sau khi free | `craw_crx_encode()` giờ trả `handle` ra ngoài; `crx_write_vidf()` gọi `craw_crx_release(handle)` **sau** khi ghi xong toàn bộ payload (và cả ở nhánh `write_fail`) |
| **B4** cắt chunk im lặng | `n > CRAW_CRX_MAX_CHUNKS` → `goto fail` (báo lỗi) thay vì cắt |
| **B5** không kiểm tra size | thêm `CRAW_CRX_MAX_HDR` (1 MB) và `CRAW_CRX_MAX_CHUNK` (64 MB); `hs`/chunk size rác → fail, không ghi |
| **B6** C-RAW + H.264 proxy | từ chối bằng NotifyBox + `goto cleanup` khi cả hai bật |
| **B7** timeout rò ring | gọi `FreeAllEncBuffer` (event 7, `0xE0A2D730`) khi không có callback |
| **B9** đè cờ Canon | chỉ khôi phục cờ init nếu nó **vẫn là 0** (giá trị ta đã ghi) |
| **B11** log sai khi n<3 | chỉ truyền `chunk_size[1..2]` khi `n` tương ứng |

**Chưa sửa** (cần máy hoặc cần quyết định thiết kế): **B2** (descriptor làm mất kênh DRAM của
source), **B3** (pitch/packing/geometry giả định), **B8** (không gọi `algsmgrEncInit`),
**B10** (crop offset), **B12** (flush log khi crash).

---

## 8. Tóm tắt mức độ

| Mức | Số lỗi | Ghi chú |
|---|---|---|
| 🔴 Cao (hỏng file / treo) | 3 (B1, B2, B3) | B1 sửa được ngay không cần máy |
| 🟠 Trung bình (hỏng im lặng) | 5 (B4–B8) | Đều sửa được ngay |
| 🟡 Thấp | 2 (B9, B10) | Sửa được, cần cân nhắc |
| 🟢 Cosmetic | 2 (B11, B12) | Tuỳ |

---

## 9. Nhóm A hoàn tất + nhóm C đã code xong (lượt tiếp theo)

### 9.1 Nhóm A — **đủ 7/7**
B1, B4, B5, B6, B7, B9, B11 đã sửa ở lượt trước; lượt này thêm **B12**:
`crx_write_vidf()` flush `ML/LOGS/CRAW_TEST.LOG` **ngay lần đầu encode lỗi**, vì nếu lỗi đó là
triệu chứng đầu của encoder treo thì clip sẽ chết trước `stop()` và mất log.

### 9.2 Nhóm C — Direct source + 4K + HFR

**C1. Direct source** (`craw.direct`, mặc định **0 = tắt**)

Encode thẳng từ frame RAW LiveView của Canon thay vì slot DRAM3 của mlv_lite:

| Field | Nguồn |
|---|---|
| địa chỉ frame | `*(u64 *)(RAW_LV_IMGC_STATE + 0x88)` (consts.h:163) |
| kênh/region | `*(u32 *)(RAW_LV_IMGC_STATE + 0xa0)`, lấy `& 0x0F` (0x22 ⇒ Ch2) |

Mỗi frame log `C-RAW direct src=0x<hi><lo> region=0x<rr>` để lượt máy sau đối chiếu được ngay
mà không cần thêm probe.

**Tự động lùi về slot path** (theo tiêu chí Phase 3 của plan: encode > 60 % chu kỳ frame):

```
nếu ms*10 > frame_ms*6 hai lần liên tiếp  →  crx_direct_fallback = 1
   log "direct source too slow (%d ms of %d ms frame) - falling back"
```
`frame_ms` lấy từ `fps_get_current_x1000()` nên tự đúng cho 23.98 / 25 / 29.97 / 50 / 59.94 / HFR.

**C2. 4K** — không còn chặn cứng; thêm log/kiểm tra để lỗi hiện ra thay vì im lặng:
- log `C-RAW geometry: WxH line=… bpp=14 enc=..-bit fps=.. direct=.. surface=..` mỗi đầu clip
- **cảnh báo B3**: nếu `surface width != res_x` thì pitch encoder chắc chắn lệch → in WARNING
- **cảnh báo slot không phải IBus**: nếu `dram_ch == 0` (DRAM3 alloc thất bại, ví dụ 4K cần
  ~38 MB) thì nguồn là địa chỉ CPU mà encoder không đọc được → in WARNING một lần

**C3. HFR / Open Gate** — không có guard nào chặn CRX theo fps hay crop; đường này dùng chung
`res_x/res_y` và `video_mode_fps`. Việc còn lại là **đo trên máy** (bits/px, MB/s, có tụt frame
không) — log đã có sẵn `frame N rc= ms= hs= n= chunk= total=`, cộng thêm fps + geometry ở trên.

### 9.3 Kiểm chứng
- build `-Werror`: **0 error, 0 warning**; `mlv_lite.mo` 83 856 byte
- harness **PASS** (C-RAW CRX MLV test + tất cả check khác)
- strings trong module đã staged có đủ 5 thông điệp mới + key config `craw.direct`

### 9.4 Còn lại sau nhóm C
| Việc | Vì sao chưa |
|---|---|
| **B2** (descriptor mất kênh DRAM của source) | cần biết layout descriptor — nhóm B |
| **B3** pitch/packing | giờ đã **phát hiện** được nếu lệch (warning), nhưng chưa **sửa** được vì chưa biết encoder cần gì |
| **B8** gọi `algsmgrEncInit` | cần đo trên máy xem cờ có được Canon set lại không |
| **B10** crop offset | cần đo |
| C1/C2/C3 **giá trị thật** (encode bao nhiêu ms, direct có nhanh hơn không, 4K có tụt frame không, HFR có chạy không) | **chỉ có máy mới trả lời** — code đã sẵn sàng ghi lại hết |

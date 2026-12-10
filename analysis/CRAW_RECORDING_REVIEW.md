# Review: C-RAW recording — đã viết chưa, đã ghép vào `mlv_lite` chưa?

Ngày review: 2026-12-10. Cây build: `ml_build_r8_150` (repo `qemu-r8` @ `d63d043`),
bản ML: `/Users/tungdl/Documents/magic-lantern-r8_build150` @ `095ec7d`.

## Kết luận ngắn

| Câu hỏi | Trả lời |
|---|---|
| **C-RAW recording đã viết chưa?** | **CHƯA.** Không có đường ghi C-RAW nào. Chưa có chỗ nào trong code *ghi* gọi encoder để lấy frame thật. |
| **Đã ghép vào `mlv_lite` chưa?** | **CHƯA BẮT ĐẦU.** `mlv_lite.c` có **0** tham chiếu tới `CRX`/`CRAW`/`algsmgr`. |

Bằng chứng đầy đủ ở dưới. Đây là review trung thực: cái đang có là **2 mẩu thử nghiệm**,
không phải recorder.

---

## 1. Bằng chứng: `mlv_lite` không có C-RAW

```
$ grep -n "CRX\|CRAW\|algsmgr" ml_build_r8_150/modules/raw_video/mlv_lite/mlv_lite.c
(0 kết quả)
```

Chế độ nén duy nhất mà `mlv_lite` có là **LJ92**, không phải CRX:

- `mlv_lite.c:193` — `#define OUTPUT_COMPRESSION (output_format>2)`
- `mlv_lite.c:3291-3292` — `videoClass = MLV_VIDEO_CLASS_RAW | (OUTPUT_COMPRESSION ? MLV_VIDEO_CLASS_FLAG_LJ92 : 0)`
- `MLV_VIDEO_CLASS_FLAG_LJ92 = 0x20` — định nghĩa ở `modules/raw_video/mlv_rec/mlv.h:32`
- **Không tồn tại cờ CRX `0x1000`** trong cây này (grep toàn bộ: không có).

Và ngay chính `mlv_lite` đã ghi rõ đường lossless đó **không chạy trên DIGIC X**
(`mlv_lite.c:1583-1585`):

> *"DIGIC X: take DRAM Ch3 for this recording. Uncompressed output only: lossless
> compression is not ported to DIGIC X, and its output path needs a CPU address
> (CreateMemorySuite)."*

⇒ Trên R8 hiện tại **không có nén nào hoạt động**: không nén (OK) hoặc LJ92 (chết trên
DIGIC X). Đây chính là lỗ hổng mà C-RAW phải lấp.

Thêm một điểm phải sửa khi ghép: `alloc_dram3()` **bỏ qua DRAM3 khi bất kỳ `OUTPUT_COMPRESSION`**
(`mlv_lite.c:1588`) — nhưng CRX **cần** DRAM3 (output đi ra bằng IBus), nên điều kiện phải
thành `(OUTPUT_COMPRESSION && !OUTPUT_CRX)`.

---

## 2. Bằng chứng: chỉ có 1 chỗ gọi `ALGSMGR_StartEncode`, và nó là probe

```
$ grep -rn "0xE0A2D0EC\|ALGSMGR_StartEncode\|alg_start_t" ml_build_r8_150/{src,modules}
modules/ogprobe/ogprobe.c:2377  #define ALG_FN_START 0xE0A2D0ECu
modules/ogprobe/ogprobe.c:2526  rc = ((alg_start_t)(ALG_FN_START | 1u))(desc, 1u, og_crx_alg_cb, 0);
```

Không có chỗ nào khác. Và đó là **Phase-0 probe viết hôm nay**: chạy **menu-only**, có
timeout 8 s, chỉ encode **1 frame** rồi trả buffer — không ghi ra thẻ, không lặp.

⇒ **Chưa có recorder.** Chưa có task nào encode liên tục, chưa có đóng gói `CRXV`, chưa
có đường ghi chunk ra thẻ.

---

## 3. Cái đang thực sự tồn tại

### 3.1 `modules/craw_rec/craw_rec.c` (462 dòng) — **khung MLV + frame GIẢ**

Đây **không phải** recorder C-RAW. Nó là harness:

- `craw_frame_source()` (`:174-208`) điền **pattern giả**:
  ```c
  for (k = 0; k < CRAW_TILE; k++)
      tile[k] = (uint8_t)((idx * 37 + k) & 0xFF);
  ```
  và chính comment của nó nói: *"This is the SINGLE seam where plan step 2 (the CRaw
  hardware encoder) plugs in: it will fill `unit` with the real MainHeader/SubHeader/
  bitstream instead of the synthetic pattern below."*
- Phần bring-up encoder dùng đường **đã bị chứng minh là bế tắc** (CRaw internals):
  comment `:243-249` ghi lại `ASSERT: line=256 msg='0' file='CRaw/AHD/CRaw.c'`. Mode 2
  chỉ **reuse** ctx có sẵn rồi `return 0` — **không encode gì cả**.

⇒ Có ích: khung đóng MLV (file hdr, `MLV_FILE_HDR`, cập nhật `frameCount` ở `:160-166`)
có thể tái dùng cho Phase 2. Nhưng dữ liệu frame là giả.

### 3.2 `modules/ogprobe/ogprobe.c` (+~350 dòng) — **Phase-0 probe** (mới)

Đã implement đúng Phụ lục A của plan: dump manager, kiểm cờ init, gọi `StartEncode` 1 lần,
đọc `GetMainHeader`/`GetRingList`, tính bits/px, `FreeEncBuffer`, khôi phục cờ.

Trạng thái: build sạch `-Werror`, `scripts/test_og_modules.sh` **PASS**. **Chỉ chạy được trên
máy thật** — QEMU không có encoder trong ROM.

---

## 4. Review code: lỗi tìm được và đã sửa

### 4.1 ĐÃ SỬA — probe xoá cờ init mà không kiểm giá trị (rủi ro ghi bậy)

Code cũ xoá thẳng `mgr+0x1A8` rồi mới encode:

```c
flag_old = RD32(flag_addr);
RD32(flag_addr) = 0u;        /* ← không kiểm tra flag_old có phải 0/1 không */
```

`algsmgrEncInit @0xE088280C` làm `cmp r0,#0 / bne done`, nên trên máy thật giá trị **phải**
là `0` hoặc `1`. Nếu ở mode khác mà `mgr+0x1A8` là field khác (không phải cờ), probe sẽ
zero một word quản lý không liên quan trong tối đa 8 giây.

**Đã sửa:** gate trước khi xoá —

```c
if (flag_old != 0u && flag_old != 1u)
{
    og("STOP: flag is not 0/1 — wrong offset for this mode, NOT clearing it");
    NotifyBox(5000, "CRX probe: init flag\nis not 0/1 — aborting\n(nothing changed)");
    return;
}
```

Đã build lại (`46 620 B`), stage, và `test_og_modules.sh` **PASS** lại toàn bộ.

### 4.2 Đã kiểm, KHÔNG phải lỗi

- **Mọi đường thoát đều khôi phục cờ**: 3 `return` trước khi xoá, 3 nhánh sau khi xoá đều
  `RD32(flag_addr) = flag_old` (đã đối chiếu từng nhánh).
- **`MEM(0x12938)` là 1 lần dereference**, không phải 2 (`StartEncode` làm
  `ldr r9,=0x12938; ldr r0,[r9]`). Plan từng viết sai `MEM(MEM(...))` — đã sửa.
- **4 symbol mới** (`create_named_semaphore`, `give_semaphore`, `take_semaphore`,
  `take_semaphore_now`) đều export trong `R8_150.sym`.
- **`mlv_lite` build sạch** và `.mo` staged khớp source (`77 612 B` cả hai).
- **`craw_rec.c` build được và đã stage** — chỉ là dữ liệu giả, không phải lỗi code.

### 4.3 Hạn chế đã biết của probe (by design, có ghi trong plan)

- Nếu resource manager không cấp output buffer → task algsmgr có thể treo ⇒ **phải restart
  camera**. Probe cảnh báo đúng điều này trong NotifyBox.
- Cờ init bị xoá tối đa 8 s. Nếu `StartEncode` fail, cờ được khôi phục ngay.
- `desc[6]=addr` chỉ lấy **32 bit thấp** của địa chỉ IBus 64-bit (giống EOS R). Nếu R8 cần
  word cao thì `desc[?]` phải bổ sung — Phase 0 sẽ lộ ra qua bits/px sai.

---

## 5. Danh sách thiếu để ghép thật vào `mlv_lite` (Phase 2)

Đây là **toàn bộ** khoảng trống, kèm điểm chạm chính xác:

| # | Việc | Điểm chạm |
|---|---|---|
| 1 | Thêm `OUTPUT_CRX` + mục menu (vd. `output_format` index 6/7 "10-bit CRX") | `mlv_lite.c:193`, `:4356-4367` |
| 2 | Nới `alloc_dram3()` cho CRX | `mlv_lite.c:1588` (`OUTPUT_COMPRESSION && !OUTPUT_CRX`) |
| 3 | Clear/restore cờ init `mgr+0x1A8` quanh start/stop clip | mới |
| 4 | Task compressor: `StartEncode` → semaphore từ callback → `GetMainHeader`/`GetRingList` | mới |
| 5 | Đóng gói `CRXV` (`'CRXV'`+ver+`n`+`hs`, sizes `+32`, `CMP1` `+192`) vào `VIDF` | mới, tái dùng seam `craw_frame_source` |
| 6 | `videoClass = RAW \| 0x1000` (cờ CRX) | `mlv_lite.c:3291-3292`; cần `#define 0x1000` |
| 7 | `max_frame_size` theo kích thước CRX biến thiên, không theo `w*h*bpp/8` | `mlv_lite.c:793` |
| 8 | Bỏ qua assert EDMAC 16-byte cho đường CRX | `mlv_lite.c:778` (assert ở `:778`) |
| 9 | Backpressure: chỉ `StartEncode` frame kế sau khi callback + `FreeEncBuffer` xong | mới |

**Đã có sẵn, không phải viết:** đường ghi DRAM3/IBus (`mlv_lite.c:3435`
`FIO_WriteFileIBus`, lớp `slot_ibus/slot_read32/slot_write32`), khung MLV, `exmem_dram3_alloc()`.

---

## 6. Verdict

**Chưa xong.** Tình trạng thật:

- ✅ **Đã có**: địa chỉ API algsmgr của R8 (đã verify), probe Phase 0 chạy được trên máy,
  khung MLV, đường ghi IBus.
- ❌ **Chưa có**: bất kỳ recorder C-RAW nào; bất kỳ dòng nào trong `mlv_lite` liên quan CRX.
- ⏭ **Bước kế tiếp bắt buộc**: chạy probe Phase 0 trên máy thật (Movie LV) và đọc
  `ML/LOGS/OGPROBE.LOG`. Nếu `bits/px` ∈ 2..4 thì mới có cơ sở viết Phase 2; nếu sai thì
  phải chỉnh descriptor trước, **không** viết compressor task vội.

Không nên nói "C-RAW đã ghép vào mlv_lite" ở bất kỳ mức nào — hiện tại **chưa có một dòng
code nào** trong `mlv_lite` cho việc đó.

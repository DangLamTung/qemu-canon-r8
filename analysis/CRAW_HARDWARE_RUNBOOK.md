# Runbook: lấy dữ liệu C-RAW từ máy (thẻ đã nạp ngày 2026-12-10)

Thẻ hiện có: core mới + 21 module + `mlv_lite` bật với `raw.output_format = 6` (10-bit CRX)
+ logger `CRAW_TEST.LOG` v3. Mục tiêu: **một lượt máy** lấy đủ dữ liệu để biết encoder có
chạy đúng profile lossless hay không.

> Nguyên tắc: **clip đầu thật ngắn** (5–10 s), ở **1080p 25p**, không bấm gì khác. Nếu có
> bất thường thì dừng ngay — mỗi lượt máy đắt.

---

## Bước 0 — Kiểm tra boot & menu (2 phút)

1. Cắm thẻ, bật máy, bấm **Trash** mở ML Menu.
2. Tab **Movie** phải thấy **2 mục**: `CLog2 profile` và `Realtime 3D LUT` → **không crash**.
   (Đây là lỗi `new_entry->name` vừa sửa; nếu crash thì log `ASSERT*.LOG` sẽ có.)
3. Tab **Film** phải thấy menu `fspost` (Auto after shot, Post Aspect, …).
4. Nếu boot/menu crash → **dừng**, gửi `ASSERT*.LOG` / `CRASH*.LOG`, không cần quay.

## Bước 1 — Cấu hình (an toàn trước)

| Mục | Giá trị |
|---|---|
| Chế độ | **Movie** |
| Độ phân giải / fps | **1080p 25p** (đừng 50p ở lượt đầu — `CRASH00.LOG` cũ xảy ra ở `fps=50`) |
| Canon Log | để như bạn muốn; lần đầu nên OFF cho dễ nhìn |
| ML Movie | kiểm tra đang là **"10-bit CRX"** (đã set sẵn trong `mlv_lite.cfg`) |
| Lens | để **MF**, không chạm vòng lấy nét trong lúc quay |

## Bước 2 — Quay thử

1. Bấm **REC**, đếm **5–10 giây**, bấm **REC** lần nữa để dừng.
2. Quan sát màn hình, ghi lại (hoặc chụp ảnh) bất kỳ dòng nào xuất hiện:
   - `C-RAW start: rc=...` (in ra console ML)
   - `C-RAW: encoder not available (rc)` → algsmgr chưa sẵn sàng
   - `C-RAW: aborted - Canon took the encoder back` → Canon tranh encoder
   - `C-RAW: encode failed rc=...` → descriptor/encoder sai
3. Nếu **treo máy**: tháo pin, ghi lại thời điểm (trước/sau khi bấm REC), rồi cắm lại thẻ.

## Bước 3 — Thu thập (gửi lại mình)

Từ thẻ:

| File | Có thì gửi |
|---|---|
| `ML/LOGS/CRAW_TEST.LOG` | **quan trọng nhất** — logger v3 (chỉ được ghi khi clip dừng hoặc lần encode lỗi đầu tiên) |
| `MVI_*.MLV` | file đầu tiên, **~20 MB đầu** là đủ để kiểm tra cấu trúc |
| `ML/LOGS/OGATE.LOG` | nếu có (trạng thái ogate) |
| `ASSERT*.LOG`, `CRASH*.LOG` | nếu có — gửi hết |

## Bước 4 — Đọc kết quả (bảng nhanh)

Trong `CRAW_TEST.LOG`:

| Dòng / giá trị | Ý nghĩa | Kết luận |
|---|---|---|
| `mgr=0x00000000` | algsmgr chưa up | phải ở **Movie mode** rồi quay lại |
| `flag_old=2,3…` | offset cờ sai → code từ chối | báo lại, đổi offset |
| `frames ok=0 fail=N` | `StartEncode` từ chối descriptor | descriptor sai (ẩn số #1) |
| `timeout=N` | callback không về | encoder treo — giảm clip ngắn hơn |
| `takenover=N` | Canon dùng encoder song song | tắt proxy, không bấm chụp |
| `encode_ms avg` > frame budget | encode không kịp | giảm res hoặc bật `craw.direct=1` |
| `first_hdr raw=0x… fio=0x…` | kênh DRAM đoán (Ch2) | so với 0x02… để xác nhận |
| **bits/px 2.0–4.0** | ✅ encoder chạy đúng lossless | sang bước decode file |
| **bits/px ≈ 14** | ❌ trả raw thô | cờ init/descriptor chưa đúng |
| **bits/px < 1** | ❌ bitstream rỗng | sai handle hoặc sai kênh |
| **bits/px > 20** | ❌ đọc sai vùng nhớ | sai address conversion |

`bits/px = (total bytes × 8) / (w × h)`; script `scripts/analyze_craw_test.py` tính sẵn.

## Bước 5 — Lượt 2 (chỉ sau khi lượt 1 sạch)

Sửa `ML/SETTINGS/mlv_lite.cfg`: `craw.direct = 1` → so `encode_ms avg` với lượt 1.
Nếu encode > 60 % frame budget 2 lần liên tiếp, code **tự lùi** về slot path và log.

---

## Lưu ý về module `ogprobe` (Phase-0 probe)

`ogprobe.mo` có trên thẻ nhưng **đang TẮT**, và bản trên thẻ vẫn còn
`FIO_GetFileSize` trong `MODULE_INIT` — đúng pattern gây `INT-10h`
(`ASSERT: nullptr at Prima::SensorDriverState.c:2858`). **Đừng bật** cho tới khi
mình nạp bản đã sửa (đã build xong, chờ cắm thẻ lại để copy).

## Nếu muốn quay raw bình thường lại

`ML/SETTINGS/mlv_lite.cfg` → `raw.output_format = 0` (raw 14-bit không nén).


---

## ĐÍNH CHÍNH sau crash 22:03 (CRASH01.LOG) — **50p là nguyên nhân**

`CRASH01.LOG`:
```
ASSERT: nullptr
at Prima::SensorDriverState.c:2841, ImgSche
lv:1 mode:3   isp: comp=2000005 wait=56 miss=52
r8diag: row=6 slot=6 mv=1 res=0 fps=50 crop=0
```
- `row=6 slot=6` = **họ readout 4K 50/60p** (map `0xE1393C9C`: row 6 = 4K 50/60p, row 13 = 4K crop/HI_FPS)
- `fps=50` → camera đang ở **50p movie**
- `miss=52` → rất nhiều frame/interrupt bị nhỡ

⇒ **Bật RAW (hoặc CRX) khi đang ở 50p sẽ assert Canon's image scheduler** (`ImgSche`).
`CRASH00.LOG` trước đó là cùng bản chất ở `:2858` (INT-10h) với `row=9 slot=9`, cũng `fps=50`.

**Đã sửa trong code (bản trên thẻ):**
1. `raw_main_update()`: nếu bật RAW khi `video_mode_fps > 30` → tự tắt lại, hiện
   `OFF (need 24/25/30p)` thay vì để raw path chạy.
2. Đầu clip: từ chối bằng NotifyBox nếu `video_mode_fps > 30`.

⇒ **Bắt buộc đặt 24 / 25 / 29.97 / 30p** trước khi bật RAW video hoặc quay C-RAW.
Đây không phải hạn chế tạm của code — port này chưa hỗ trợ raw tap ở 50p; 50p là
readout nhanh khác hẳn (row 6) và Canon's image schedule không chấp nhận.

# Giao thức thí nghiệm C-RAW (CRX) — lấy dữ liệu trên máy thật

Mục tiêu: trả lời **một câu hỏi duy nhất** — encoder lossless của Canon trên R8 có
chạy đúng descriptor của ML không, và nó cho ra bao nhiêu bit/pixel.

Chỉ cần **một lượt máy ~10 phút**. Kết quả quyết định có viết tiếp Phase 2 hay phải
sửa descriptor trước.

---

## 0. Chuẩn bị thẻ (trên Mac)

```bash
./scripts/build_r8_ml.sh                 # nếu chưa build
./scripts/prepare_craw_test_card.sh --eject
```

Script sẽ:
- copy `autoexec.bin`, `R8_150.sym`, `mlv_lite.mo`, `ogprobe.mo`;
- **bật đúng 2 module**: `mlv_lite`, `ogprobe`;
- ghi `ML/SETTINGS/mlv_lite.cfg` với `raw.output_format = 6` (10-bit CRX);
- xoá mọi `*.RUN` cũ, `LOADING.LCK`, log cũ;
- kiểm `UIA.WAV` không đổi (sha256 trước/sau);
- **không** ghi vào repo `sd_card/` hay `MAGIC.CFG` gốc.

Muốn 12-bit CRX: `--format 7`.

---

## 1. Lượt chạy trên máy

| Bước | Việc | Ghi chú |
|---|---|---|
| 1 | Cắm thẻ, bật máy, chờ ML load xong | |
| 2 | **Debug → "CRX algsmgr probe (Phase 0)"** | chỉ 1 lần, ~5 s. Nếu hiện `NO HANDLE` thì **dừng, gửi log** |
| 3 | Vào **Movie mode**, chọn **1080p 25p** (hoặc 4K nếu thẻ nhanh) | 1080p trước cho an toàn |
| 4 | Bấm **REC**, quay **~10 giây**, bấm REC dừng | |
| 5 | Đợi máy ghi xong, tắt máy | |

**Nếu máy treo ở bước 4**: tắt nguồn, bật lại, ghi lại thời điểm treo. Đó là dữ liệu
quan trọng (nghĩa là resource manager không cấp được output buffer).

---

## 2. Dữ liệu cần gửi lại

| File | Nội dung |
|---|---|
| `ML/LOGS/CRAW_TEST.LOG` | **chính** — mỗi frame encode: `rc`, thời gian, `hs`, `n`, chunk sizes, tổng bytes |
| `ML/LOGS/OGPROBE.LOG` | dump manager + kết quả probe Phase 0 |
| `MVI_xxxx.MLV` (chunk đầu, ~20 MB) | để kiểm container `CRXV` bằng `crx_pack.py` |
| `ML/LOGS/CRASH*.LOG` nếu có | |

---

## 3. Phân tích trên Mac

```bash
./scripts/analyze_craw_test.py CRAW_TEST.LOG
```

Ví dụ kết quả **PASS**:

```
geometry: 3840x2160 @ 14 bpp, line 6720, manager 0x01956A88 flag_old=1
frames: 3
  hs      : 448..448
  chunks  : [2]
  each total: 3109748..3111056 bytes
  latency : 39..43 ms

  [PASS] bits/px in lossless range 2.0..4.0     3.00 bits/px
  [PASS] frame smaller than raw                 3110550 bytes vs 14515200 raw (21%)
  ...
RESULT: PASS - encoder is producing real lossless data
```

### Bảng chẩn đoán

| Kết quả | Nghĩa | Việc tiếp |
|---|---|---|
| `PASS` toàn bộ, 2.0–4.0 bits/px | Encoder chạy lossless đúng | Sang Phase 2: ghi thật ra thẻ, verify DNG |
| bits/px ≈ **14** | Encoder chạy profile 14-bit thô ⇒ **cờ init/descriptor chưa đúng** | Sửa `desc[5]`/cờ init theo log |
| bits/px ≈ **7** | Nén một nửa — có thể chỉ nén DC hoặc sai bit depth | So `desc[5]` với `bpp` báo cáo |
| `frames_logged 0` + rc lỗi | `StartEncode` từ chối descriptor | So `rc` với bảng: `bit0=1` = reject |
| `NO HANDLE`, ms = 1000 | Callback không bao giờ tới ⇒ treo resource manager | **Restart camera**, gửi log; cần tìm offset "outstanding" |
| Máy treo hẳn | Như trên nhưng nặng hơn | Ghi lại mode/fps, đừng thử lại quá 2 lần |

---

## 4. Những gì thí nghiệm này CỐ TÌNH không làm

- Không patch ROM, không MMU, không đụng `ogate`.
- Không ghi log trong lúc quay: mọi số liệu giữ trong RAM (tối đa 64 frame) và chỉ
  flush **một lần** khi clip dừng (`craw_crx_log_flush`).
- Không tự bấm REC: người dùng chủ động quay.

---

## 5. Tiêu chí ĐẠT của lượt máy này

1. `MEM(0x12938) != 0` trong Movie LV (probe log).
2. Probe Phase 0 trả về handle (không timeout).
3. `CRAW_TEST.LOG` có `frames_logged ≥ 5`.
4. Tất cả frame `rc=0`.
5. `2.0 ≤ bits/px ≤ 4.0`.
6. `max(ms) < 1000` (không frame nào chạm timeout).
7. Không có `CRASH*.LOG` mới.

Đạt 7/7 ⇒ chuyển Phase 2 (ghi chunk ra thẻ + verify DNG bit-identical).

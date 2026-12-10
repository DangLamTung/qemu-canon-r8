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

---

## 6. CRAW_TEST.LOG v3 — đọc và chẩn đoán (bản build 2025-12-10)

Từ bản này log tự mô tả đủ để chẩn đoán **không cần chạy lại**. Định dạng:

```
CRAW_TEST 3
clip w=1920 h=1080 line=3360 bpp=14 enc_bpp=10 fps=23.976 direct=0
mgr=0x0129xxxx flag_old=1 flag_final=0
source lo=0x00000000 hi=0x00000000 region=0x00
frames total=25 ok=25 fail=0 timeout=0 takenover=0
encode_ms min=31 max=58 avg=39 (frame budget at this fps: 41 ms)
first_hdr raw=0xBB990000 fio=0x02000000BB990000
first_chunk0 raw=0xBB9A0000 fio=0x02000000BB9A0000 size=48213
per_frame 25
frame 0 rc=0 ms=45 hs=1536 n=3 chunk=48213,47120,46002 total=198119
...
```

### 6.1 Bảng chẩn đoán — đọc dòng nào trước

| Dòng | Giá trị | Ý nghĩa | Bước tiếp |
|---|---|---|---|
| `mgr=` | **0x00000000** | algsmgr chưa up (không phải Movie LV?) | phải vào **Movie mode** rồi mới quay |
| `mgr=` | khác 0 | manager OK | tiếp |
| `flag_old` | **0** | Canon đã init encoder trước đó | bình thường |
| `flag_old` | **2, 3…** | offset cờ **sai** ⇒ code từ chối (`rc=-3`) | báo lại, đổi offset |
| `flag_final` | **1** | Canon đã init lại trong clip ⇒ ta bị đá ra | xem `takenover` |
| `source region` | 0x22 | Canon RAW LV = DRAM Ch2 (khớp consts.h) | — |
| `frames ok=0 fail=N` | — | `StartEncode` từ chối descriptor | descriptor sai (ẩn số #1) |
| `timeout=N` | >0 | callback không về ⇒ encoder treo | nguy hiểm, giảm clip ngắn lại |
| `takenover=N` | >0 | Canon dùng encoder song song | tắt proxy / không bấm chụp |
| `encode_ms avg` | **> frame budget** | encode không kịp | giảm resolution hoặc bật `craw.direct=1` |
| `hs=0` | — | `GetMainHeader` trả rỗng ⇒ sai offset/handle | ẩn số #2 |
| `n=0` | — | `GetRingList` trả rỗng | ẩn số #2 |
| `first_hdr fio=` | **0x02000000…** | kênh DRAM đoán = Ch2 | kiểm bằng decode |
| `first_hdr fio=` | 0x00…, 0x03… | kênh khác ⇒ **đoán sai** | sửa `CRX_DEFAULT_DRAM_CH` |

### 6.2 Chỉ số quyết định: bits/px

```bash
python3 scripts/analyze_craw_test.py ML/LOGS/CRAW_TEST.LOG
```

| bits/px | Kết luận |
|---|---|
| **2.0 – 4.0** | ✅ Encoder chạy đúng profile lossless ⇒ sang bước decode file |
| **≈ 14** | ❌ Encoder trả raw thô ⇒ cờ init/descriptor chưa đúng |
| **< 1.0** | ❌ Bitstream rỗng/lỗi ⇒ sai handle hoặc sai kênh DRAM |
| **> 20** | ❌ Đọc sai vùng nhớ ⇒ sai address conversion |

### 6.3 Bật thử direct source (lượt 2, sau khi lượt 1 sạch)

Sửa `ML/SETTINGS/mlv_lite.cfg`:
```
craw.direct = 1
```
Rồi so `encode_ms` với lượt 1. Nếu `avg` giảm rõ ⇒ direct có lợi. Nếu encode > 60 % frame
budget 2 lần liên tiếp, code **tự lùi** về slot path và log `direct source too slow`.

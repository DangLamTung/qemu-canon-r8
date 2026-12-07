# OPEN GATE — TRẠNG THÁI HIỆN TẠI (cập nhật Round 162)

> **File duy nhất cần đọc** để biết Open Gate đang ở đâu.

## 0. Bản đồ tài liệu (đọc mục này trước)

| Vai trò | File |
|---|---|
| **Trạng thái hiện hành (file này)** | `analysis/OGATE_STATUS_NOW.md` |
| **Kịch bản test trên máy R8** | `analysis/OGATE_M8_HARDWARE_TEST.md` |
| Bản đồ địa chỉ/RE chi tiết (§1–§34) | `analysis/og_r8_150_map.h` |
| Nhật ký từng round (§73–§123) | `analysis/R8_MENU_CLEANUP_PLAN.md` |
| Quy tắc bắt buộc (24 rule) | `.dsh/skills/r8-qemu-ml/SKILL.md` |

Các file sau là **LỊCH SỬ, đã đánh dấu cảnh báo, KHÔNG dùng làm hướng dẫn**:
`OGATE_EXECUTION_PLAN.md`, `OGATE_EXECUTION_PLAN_V2.md`, `OPEN_GATE_STATUS.md`,
`R8_OPENGATE_STATUS.md`, `R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md`
(chúng còn nói 4 patch / quy trình "B1..B6" đã bỏ).

---

## 1. Mục tiêu

Quay video **3840×2560 (3:2)** trên Canon EOS R8 `1.5.0`.
Canon chỉ cho **3840×2160 (16:9)**; chiều cao lấy từ bảng size nên **bắt buộc patch**.
Cảm biến R8: **6000×4000 (3:2)**. Open Gate = đọc đủ 4000 dòng thay vì 3368.

---

## 2. `ogate.mo` — 5 nhóm patch

| # | Menu | Địa chỉ | Stock → Mới | Đường sống (chứng minh) |
|---|---|---|---|---|
| 1 | Playback size index | `0xE0B195DC` | `D1076F07` → `BF006F07` | ✅ bảng `0xE1B13790` → wrapper `0xE013F094` → `b.w` |
| 2 | Encoder size class | `0xE05ADABC` | `D10E428E` → `BF00428E` | ✅ tail-call từ `0xE05AE352` vào hàm `0xE05AD9F2` |
| 3 | Patch 4K table height | `0xE1F80BAC` rec[7..13] | H `2160` → `2560` | ✅ reader `0xE0209610`, key theo W, **không validate H** |
| 4 | Image size full height | `0xE1F64788`/`0xE1F647F8` | `3496` → `4120` | ✅ reader `0xE03900AC` qua ptr `0xE13897B0` → RAM `0x00166A28` |
| 5 | Sensor window 3:2 (exp) | `0xE10349D0`/`0xE10349D4` | `0D2816C8`/`0D281518` → `0FA016C8`/`0FA01518` | ⚠️ **không tìm được consumer** |
| **6** | **Encoder level bump (exp)** | `0xE2229208` 15 rec `+20` | `LEVEL 51/52` → `ogate.lvl` | ✅ opt-in, dự phòng MaxFS |
| **Dir A** | **Sensor slot remap (R6 `OG_LVCAP`)** | `0xE1393CD0` ([#13]) | `6` → `0` (slot0 6192x4120) | ✅ QEMU `58/64`, không đụng CMOS/DIGIC |

### 2b. Direction A (`ogate.slot_mode`) — đường chính để dứt Err 70 `SensorDriverState.c:2858`
`0xE1393C9C` là **bảng `row → sensor_slot` duy nhất trong toàn ROM**; 4K 24/25/30p đi
`Mode2Row(0xE0B26EB8)` → `row 13` → `slot 6` (16:9). Vá **1 word `0xE1393CD0: 6 → 0`** để dùng
**Slot #0 gốc nhà máy** (`HEAD 6192×4120`, readout `1030` HDs, `HD-1 = 797`, CMOS nguyên bản)
⇒ pha `SYNGEN1 (INT-10h)` giữ chuẩn Canon. Chi tiết + kết quả QEMU: [OGATE_DIR_A_SLOT0_PLAN.md](OGATE_DIR_A_SLOT0_PLAN.md).

`ogate.slot_mode`: `0` = Slot0 remap (mặc định), `1` = Slot0 + timing T0/T4, `2` = legacy sblob (Slot #6).

---

## 3. Bốn chứng minh static quan trọng (đã xong)

1. **Không có guard thứ ba.** Quét toàn ROM: `movw rX,#2160` = **0 chỗ**, `#1080` = **0 chỗ**.
   Chiều cao 2160/1080 không hardcode ở đâu; chỉ đến từ bảng ⇒ patch #3/#4 là đường duy nhất.
2. **Patch #4 end-to-end.** Reader `0xE03900AC` ghi `{W,H,64}` vào RAM `0x00166A28`
   (`lsl #4` = record 16 B). Default của chính Canon trong hàm đó là **`6192×4120`** ⇒ 4120 hợp lệ.
3. **Chứng minh SỐ HỌC: 4120 cho ra đúng 2560.** Toàn bộ 17 entry `OutImageSize`
   nhất quán với **OB = 192 ngang / 120 dọc**:
   `6192−192 = 6000`, `4120−120 = 4000`, `3496−120 = 3376` (6000/3376 ≈ 16:9).
   ⇒ Cửa sổ 3:2 `6000×4000` scale về width 3840: `3840 × 4000 / 6000 = **2560.00**` **chính xác**.
   (Stock 16:9: `3840 × 3376 / 6000 = 2160.64 → 2160`, đúng chiều cao 4K hiện tại.)
   ⇒ Patch #4 (H 3496 → 4120) đổi output 2160 → **2560**, không lẻ.
   *Nếu máy ra số khác 2560* (ví dụ 2554) thì giả thiết OB dọc = 120 sai → thử `H = 4128`.

4. **Patch #1/#2 chỉ phân loại, không set chiều cao.**
   `MVP_GetMovieSize` trả `-1/0/1`; patch làm mọi `3840×H` trả `1`.
   ⇒ Cần **đủ #1+#2+#3+#4** thì phân loại và nguồn chiều cao mới cùng nói 2560.
5. **Bảng size tra theo `W`** (không theo `code`), quét tối đa **42** record, **không validate H**.

---

## 4. Quy trình test trên máy — 1 lệnh + 3 bước

```bash
./scripts/prepare_ogate_card.sh --apply --eject
```

Trên R8:
1. Bật máy, vào **Movie → Verify patches (log)** → đọc `ML/LOGS/OGATE.LOG`,
   phải thấy `==== VERIFY: 5/5 groups PATCHED ====`.
2. Bấm **REC 10 giây** ở 4K.
3. Cắm thẻ lại Mac, kiểm file:

```bash
ffprobe -v error -select_streams v:0 \
  -show_entries stream=width,height,nb_frames,r_frame_rate \
  -of default=noprint_wrappers=1 /Volumes/EOS_DIGITAL/DCIM/100CANON/MVI_XXXX.MP4
```

| Kết quả | Kết luận | Bước tiếp |
|---|---|---|
| **3840×2560** | ✅ **THÀNH CÔNG** | Chốt |
| 3840×2160 + `5/5 PATCHED` | Bộ patch không sai; hỏng ở tầng cảm biến | Đào blob CMOS/DIGIC |
| 3840×2160 + `<5/5` | Patch không áp được | Xem nhóm nào stock trong log |
| File hỏng / treo | Buffer không đủ | Bỏ patch #5 trước, rồi #4 |

**Rollback:** menu "Revert all patches" hoặc tắt máy. Patch chỉ ở RAM, **không ghi flash**.

---

## 4b. RỦI RO CHƯA GIẢI QUYẾT: H.264 Level (có thể cần patch #6)

`3840×2560` = **240 × 160 = 38,400 macroblock/frame**, trong khi **MaxFS của
Level 5.1 và 5.2 đều chỉ 36,864** ⇒ theo chuẩn H.264 cần **Level ≥ 6.0** (MaxFS 139264).

| chế độ | MB/frame | MB/s @30 | Level tối thiểu |
|---|---|---|---|
| 3840×2160 (4K hiện tại) | 32,400 | 972,000 | 5.1 ✅ |
| **3840×2560 (Open Gate)** | **38,400** | 1,152,000 | **6.0** |

Bảng bitrate→level của R8 (`0xE1D13998`) và bảng 37 record encoder (`0xE2229208`)
chỉ dùng `LEVEL ∈ {51, 52, 61, 62}`. Nếu với 4K Canon chọn `LEVEL=52` thì encoder có
thể **từ chối hoặc ra file không chuẩn**.

**Đã có patch #6 (opt-in, mặc định TẮT):** đặt `ogate.cfg` → `ogate.lvl = 61` rồi bấm
menu **"Encoder level bump (exp)"** (hoặc dùng hook `OGATE_LEVEL.RUN`, hoặc bật
`OGATE_APPLY.RUN` cùng `ogate.lvl=61` — apply-run tự gọi level khi `ogate.lvl ≥ 51`).

Patch chỉ đụng **15 record** có `MAX_KBPS == 120000` (bitrate IPB của 4K) vì `MAX_PATCHES`
tổng chỉ 32 và 5 nhóm chính đã dùng 13 (13 + 15 = 28 ✓). Verify sẽ in
`enclevel: 30 record(s) >=60, 7 at 51/52`.

**Nếu REC hỏng vì lý do khác** (không phải level), đây vẫn là nghi phạm số 1 để thử trước.

*(Chiều cao 2560 là bội số 16 nên không có vấn đề alignment.)*

## 5. Ba hook CI (thêm/xoá file trong `ML/SETTINGS/`)

| Hook | Hành vi | Dùng khi |
|---|---|---|
| `OGATE_ALL.RUN` | apply → report → revert | self-test |
| `OGATE_VERIFY.RUN` | apply → verify 5/5 → revert → verify 0/5 | chứng minh apply+revert |
| `OGATE_APPLY.RUN` | apply → verify → **giữ patch** | **test REC trên máy thật** |

Menu **"Verify patches (log)"** đọc lại cả 5 nhóm và log `stock`/`PATCHED`/`UNKNOWN`
kèm `OutImageSize col6/col12/col13` thật.

---

## 6. Công cụ & kiểm chứng

| Công cụ | Kết quả hiện tại |
|---|---|
| `./scripts/build_r8_ml.sh` | core + 12 module, audit **24/24** |
| `./scripts/test_r8_suite.sh` | **PASS=8 FAIL=0** |
| `./scripts/test_og_modules.sh` | **PASS, 21 sub-check** |
| `./scripts/lint_ml_modules.py` | **16/16 clean** |
| `./scripts/verify_ogate_doc.py` | **77 claim** khoá toàn bộ hằng số |
| `./scripts/analyze_ogprobe_log.py` | đọc đủ R1–R4 + bảng cửa sổ cảm biến |
| `qemu-system-arm` | **0 process** |

---

## 7. Kết luận trung thực

- **Đã làm được:** 4/5 patch có bằng chứng disassembly đầy đủ (đường sống + consumer +
  không bị guard chặn); công cụ verify tại chỗ trên máy; chuẩn bị thẻ 1 lệnh.
- **Chưa làm được:** **chưa có bằng chứng nào cho thấy máy quay được 3840×2560.**
  Toàn bộ vẫn là chuẩn bị; chưa có lần chạy thật nào.
- **Blocker duy nhất:** cần thẻ SD + một lần bấm REC.
- **Rủi ro còn lại:** patch #5 (`senwin`) chưa có consumer — có thể vô tác dụng nhưng an toàn
  (2 word, revert được, không ghi flash).

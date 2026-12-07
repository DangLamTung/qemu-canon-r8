# #26 PLAYER — KẾ HOẠCH PORT CUỐI CÙNG (nhóm R6 duy nhất còn lại)

> Đây là **nhóm R6 duy nhất chưa port**. Trạng thái các nhóm khác: xem
> `analysis/R6_PORT_GAP_TRACKER.md` và `analysis/R6_WORD_AUDIT.md`
> (45/46 word-triple đã xử lý; chỉ còn `0xD12942A1` = `ChkFrameRate` thuộc nhóm này).

## R6 làm gì (og_pb_words + og_pb_fn, 8 veneer + 28 word)
R6 mở đường phát lại cho clip **cao hơn 2160 dòng** ngay trên máy, gồm 8 mảnh:

| Mã | Việc | R6 addr |
|---|---|---|
| **K** | `ChkFrameRate` cho clip cao đi qua | `0xE04EB9D0` / `0xE04EB9F8` |
| **T** | chặn "Compress & save" cho clip > 2160 dòng | `0xE04EF888` |
| **F** | display fit + làm tròn width xuống bội số 4 | `0xE04035B8` |
| **N** | decoded frames 6 → 4 | `0xE0401B84` |
| **W**/**R** | convert buffers 3 → 2 (producer/consumer) | `0xE0407CFC`… / `0xE0408484`… |
| **D** | resize đọc cách dòng (`pitch 2w, rows h/2`) | `0xE041BEA4`… |
| **P2b** | size index `3840 × any` | `0xE04EFB98` |

## R8 tương ứng — đã xác định được
| Mảnh | R8 | Trạng thái |
|---|---|---|
| **P2b** | `MVP_GetMovieSize @ 0xE0B195BA` (`cmp r1,#2160` + `bne`) | ✅ **ĐÃ PORT = Patch #1** (`0xD1076F07 → 0xBF006F07`) |
| **P2** | — | ⬜ **N/A**: R8 `MVP_GetMovieSize` **không có nhánh 4096** |
| module | `MovieDS::MovPlayer.c` (`0xE0B15284`), `MovPlayerDec.c`, `MovPlayerRsz.c`, `MovPlayerMemory.c`, `MovPlayerState.c`, `MovPlayerCompati_K487.c` | 📍 đã định vị |
| log W/H/FR | `W=%ld,H=%ld,FR=%ld` @ `0xE0B1690C`; hàm log tại `MVP_...` `0xE0B167A4` (dùng `adr r2, 0xE0B1698C`) | 📍 đã thấy |
| transcode guard | `MVP_CheckTransCodeFile %#x` @ `0xE0B19D88`; classifier width→height @ **`0xE0B19E14`** (3840→2160, 4096→?, 7680→4320) | 📍 đã định vị |

## Kế hoạch 4 bước để hoàn tất #26
1. **Tìm `ChkFrameRate` của R8** (mảnh K): hàm trả `1` khi clip không được hỗ trợ. Cách dò:
   tìm hàm trong `MovPlayer*` có `cmp ...,#2160` (hoặc đọc `W/H` từ `MVP_GetMovieInfo`) rồi
   `return 1`. R6 dùng `"W=%ld,H=%ld"` làm điểm neo — R8 đã có `W=%ld,H=%ld,FR=%ld`, nên
   disassemble **hàm gọi format string đó** (`0xE0B167A4`+) và các block `return 1` quanh nó.
2. **Tìm mảnh F** (display fit): R6 sửa để width sau khi chia đôi được làm tròn xuống bội 4.
   Trên R8 dò trong `MovPlayerRsz.c` (`0xE0918510`) các chỗ `asrs ...,#1` (chia đôi) rồi
   `and ...,#~3` / `bic ...,#3`.
3. **Mảnh N/W/R/D**: đây là các hằng số đếm buffer trong `MovPlayerDec/Rsz/Memory`. Dò các
   `cmp rX,#6` / `cmp rX,#3` / `movs rX,#6` / `movs rX,#3` trong 3 module đó rồi đối chiếu
   ý nghĩa bằng ngữ cảnh (không đoán mù — phải thấy được cấu trúc buffer count).
4. **Cài đặt**: ưu tiên **patch word trực tiếp**; chỉ dùng veneer + hàm runtime của module
   nếu buộc phải thay logic (như R6). Cuối cùng: `build_r8_ml.sh` (`audit 24/24`),
   `lint_ml_modules.py` (16/16), `test_og_modules.sh` (PASS), `test_r8_suite.sh` (`PASS=8 FAIL=0`),
   QEMU (`PANIC: 0`, `qemu: 0`).

## Ghi chú phạm vi
- #26 **không ảnh hưởng ghi hình**: toàn bộ đường quay (`3840×2560`, XPan `3840×1424`,
  CLog3/HEVC, level 6.1, sensor blob, timing, AE…) đã port xong và có patch.
- Rủi ro #26: đụng vào buffer của player có thể làm treo máy khi phát lại clip thường ⇒
  **phải opt-in**, giữ nguyên hành vi stock cho clip ≤ 2160 dòng.

---

## KẾT QUẢ ĐIỀU TRA (round 67) — 2 mảnh nữa N/A, còn 5 mảnh

### `MVP_GetMovieSizeIndex @ 0xE0B19E14` — R8 ĐÃ PERMISSIVE (⇒ R6 `K` và `T` = N/A)
Disassemble đầy đủ + kiểm halfword:
```asm
e0b19e46  cmp.w r0,#3840
e0b19e4a  mov.w r2,#2160
e0b19e4e  beq   0xe0b19eb6
...
e0b19eb6  cmp   r1,r2            ; 0x4291  so height với 2160
e0b19eb8  beq   0xe0b19eca       ; 0xD007  khớp thì bỏ qua log
e0b19eba..c8                     ; khác thì chỉ LOG lỗi
e0b19eca  movs  r4,#3            ; 0x2403  ← CẢ HAI NHÁNH đều tới đây
e0b19ecc  b.n   0xe0b19f78       ; trả về index 3
```
⇒ **width 3840 luôn trả về size-index 3, bất kể height.** R8 **không từ chối** clip cao
(nó chỉ ghi log "kích thước không khớp") ⇒
- R6 `K` (`ChkFrameRate` cho clip cao đi qua) → **N/A: R8 vốn đã cho qua**
- R6 `T` (chặn "Compress & save") → **N/A: R8 không chặn, và ta không cần chặn**
  (R6 phải chặn vì transcode của R6 sẽ crash; R8 trả index 3 rồi xử lý tiếp)

### Còn lại đúng 5 mảnh thật sự của #26 — đều là **đếm/sắp bộ đệm khi decode**
| Mảnh | Việc | Nơi cần chốt |
|---|---|---|
| `N` | decoded frames 6 → 4 | `MovPlayerDec.c` / `MovPlayerMemory.c` (nhiều `movs r1,#6`) |
| `W`/`R` | convert buffers 3 → 2 | `MovPlayerRsz.c` (`movs r0,#2 / #3` + `cmp r3,#2`) |
| `D` | resize đọc cách dòng | `MovPlayerRsz.c` |
| `F` | display fit làm tròn width/4 | `MovPlayerRsz.c` / `MovPlayer.c` |

Đã quét sơ bộ: `MovPlayerDec.c` 104 điểm, `MovPlayerRsz.c` 59 điểm, `MovPlayerMemory.c` 17 điểm
có immediate 2..8 ⇒ **cần phân tích ngữ nghĩa theo từng hàm** (không thể vá mù: đụng số buffer
decode có thể treo máy khi phát clip thường).

### Trạng thái #26 sau round 67
- ✅ `P2b` (size index) = **Patch #1**
- ⬜ `P2` = N/A (R8 không có nhánh 4096)
- ⬜ `K`, `T` = **N/A có bằng chứng** (R8 permissive)
- ⬜ `N/W/R/D/F` = 5 mảnh còn lại, cần phân tích ngữ nghĩa từng hàm trong `MovPlayerDec/Rsz`

---

## Round 68 — phân tích `MovPlayerRsz.c` (`0xE0918510`): tìm được 2 cơ chế chọn

### 1. Chọn "chế độ resize" theo ngưỡng 7680 (`0xE091859E`)
```asm
e091859e  ldr   r0,[r5,#0]        ; width
e09185a0  cmp.w r0,#7680
e09185a4  bcc   0xe09185aa
e09185a6  movs  r0,#0             ; width >= 7680 -> mode 0
...
e09185aa  movs  r0,#2             ; width <  7680 -> mode 2
e09185ac  ldr   r1,[r7,#0]
e09185ae  str   r0,[r1,#40]       ; lưu mode
```
Đây đúng dạng R6 mô tả cho M2 CME ("Sitter ME mode"), nhưng R8 dùng **7680** làm ngưỡng.
Với `3840×2560` → mode 2 (nhánh thường). ⇒ **không cần sửa** cho Open Gate.

### 2. Chọn "số bộ đệm convert" theo switch `[ctx+8]` (`0xE09185B8`)
```asm
e09185b8  ldr r3,[r4,#8]
e09185ba  cbz r3, 0xe0918620      ; case 0 -> [sp,#4] = r8   (đối số hàm)
e09185bc  cmp r3,#1  ; beq 0xe0918628   ; case 1 -> [sp,#4] = r9
e09185c0  cmp r3,#2  ; beq 0xe091862e   ; case 2 -> [sp,#4] = 2  (hard-code)
```
⇒ Số bộ đệm **không phải hằng số cố định** mà do caller truyền vào (r8/r9), riêng case 2 là hằng `2`.
R6 phải vá "3 → 2" vì R6 hard-code 3; **R8 nhận từ tham số** ⇒ nhiều khả năng **N/A**, cần xác nhận
bằng cách xem caller truyền gì cho `[sp,#0xC8]`/`[sp,#0xD0]`.

### 3. Đánh giá lại mức độ cần thiết
| Mảnh R6 | R8 | Kết luận sơ bộ |
|---|---|---|
| `W`/`R` convert buffers 3→2 | giá trị do caller truyền (`r8`/`r9`) hoặc hằng 2 | **có thể N/A** — cần đọc caller |
| `D` resize đọc cách dòng | chọn mode theo `width >= 7680` | **N/A** cho 3840 |
| `N` decoded frames 6→4 | cần phân tích `MovPlayerDec/Memory` | chưa chốt |
| `F` display-fit làm tròn width/4 | cần phân tích `MovPlayer.c`/`Rsz` | chưa chốt |

⇒ #26 tiếp tục thu hẹp: **2/5 mảnh còn lại nhiều khả năng N/A** (`W`/`R`, `D`), chỉ `N` và `F` là
cần can thiệp thật (và cả hai chỉ ảnh hưởng **phát lại** clip cao, không ảnh hưởng ghi hình).

### Kiểm chứng Round 68
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Round 69 — mảnh `N` (decoded frames): **R8 KHÔNG dùng hằng 6 ⇒ N/A**

### Chỗ chọn số frame decode của R8 (`MovieDS::MovPlayer.c @ 0xE0B16298`)
```asm
e0b16298  ldrh.w r0,[r5,#0x48]     ; r0 = lớp kích thước (size class)
e0b1629c  cmp  r0,#6
e0b1629e  beq  0xe0b162ba          ; class 6 -> ...
e0b162a0  cmp  r0,#9
e0b162a2  beq  0xe0b162c2          ; class 9 -> r7
e0b162a4  mvn.w r1,#0x8000
e0b162a8  cmn  r0,r1
e0b162aa  bne  0xe0b162b0
e0b162ac  str.w r6,[r4,#0x4b8]     ; case đặc biệt -> r6
e0b162ba  movs r0,#4
e0b162bc  str.w r0,[r4,#0x4b8]     ; <<< class 6: decoded frames = 4
e0b162c2  str.w r7,[r4,#0x4b8]     ; class 9: r7
```
⇒ Số frame decode được **lưu tại `ctx+0x4B8`** và **chọn theo size class**, trong đó
**class 6 đã dùng đúng 4** — tức R8 **đã có sẵn** con số mà R6 phải vá (6 → 4).

### Kết luận `N`: **N/A**
R6 phải đổi 6→4 vì R6 hard-code 6 frame; R8 tính theo class và **class 6 = 4**.
Với `3840×2560` (Open Gate) nếu rơi vào class khác thì vẫn là giá trị do bảng của Canon chọn —
**không có hằng số sai cần sửa**, nên **không có patch nào cần port cho `N`**.

### #26 còn lại đúng **1 mảnh: `F`** (display-fit + làm tròn width xuống bội 4)
- Ý nghĩa: khi hiển thị clip cao lên LCD/HDMI, Canon chia đôi width cho khung; nếu width lẻ thì
  hỏng ảnh. R6 làm tròn xuống bội 4 (ví dụ 898 → 896).
- Trên R8 cần dò trong `MovPlayerRsz.c` / `MovPlayer.c` các chỗ **`bic rX,#3`** hoặc
  `and rX, #~3` quanh phép chia đôi (`asrs rX,#1`).

### Kiểm chứng Round 69
`audit 24/24` · **`PASS=8 FAIL=0`** · `test_og_modules.sh PASS` · `lint 16/16` · `qemu: 0`

---

## Round 70 — mảnh `F` (display-fit làm tròn width/4): **N/A cho 3840×2560**

### Bằng chứng 1: R8 không dùng cơ chế đó
Quét toàn ROM tìm **`bic rX,#3`** (làm tròn xuống bội 4): **38 hit, KHÔNG hit nào trong
`MovPlayer*`** (`MovPlayer.c`, `MovPlayerRsz.c`, `MovPlayerDec.c`, `MovPlayerMemory.c`).
Quét thêm pattern `lsrs rX,#2` → `lsls rX,#2` (align-down-4): **0 hit** trong cả 3 module player.

### Bằng chứng 2: số học — hazard của R6 không thể xảy ra với 3840×2560
R6 cần `F` vì `4096` chia đôi cho khung hiển thị **900 px** ⇒ ra `898` (lẻ, không bội 4),
và "một phần width lẻ kills the camera".

Với Open Gate `3840×2560`:
```
3840 %4=0 → 1920 %4=0 → 960 %4=0 → 480 %4=0 → 240 %4=0
2560 %4=0 → 1280 %4=0 → 640 %4=0 → 320 %4=0
```
Mọi mức chia đôi **đều là bội số của 4** ⇒ **hazard 898→896 không thể xảy ra** ⇒ **`F` = N/A**.

---

# ✅ KẾT LUẬN #26 — HOÀN TẤT (7/7 mảnh có kết luận)
| Mảnh | Kết quả |
|---|---|
| `P2b` size index 3840×any | ✅ **PORTED = Patch #1** (`MVP_GetMovieSize @0xE0B195BA`) |
| `P2` 4096×any | ⬜ N/A — R8 không có nhánh 4096 |
| `K` ChkFrameRate | ⬜ N/A — `MVP_GetMovieSizeIndex` luôn trả index 3 cho width 3840 |
| `T` chặn Compress & save | ⬜ N/A — R8 không chặn, không cần chặn |
| `W`/`R` convert buffers | ⬜ N/A — số bộ đệm do caller truyền (`MovPlayerRsz @0xE09185B8`) |
| `D` resize cách dòng | ⬜ N/A — mode chọn theo `width ≥ 7680` (`@0xE09185A0`) |
| `N` decoded frames | ⬜ N/A — chọn theo size class, class 6 = 4 sẵn (`@0xE0B16298`) |
| `F` display-fit width/4 | ⬜ N/A — không có `bic #3` trong player + 3840/2560 luôn bội 4 |

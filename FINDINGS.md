# Canon EOS R8 QEMU — Tổng hợp findings

Tài liệu này tổng hợp toàn bộ kết quả đã **đo đạc và kiểm chứng** trong phiên làm việc
với Canon EOS R8 firmware 1.5.0 chạy trên QEMU (`-M canon-r8`).

Mọi kết luận dưới đây đều kèm bằng chứng đo được (log, ảnh, địa chỉ). Những gì **chưa**
chứng minh được sẽ được ghi rõ là chưa.

---

## 1. Thành quả: ML "Hello, World!" hiển thị đúng

**Trạng thái: HOÀN THÀNH** — bằng chứng: `analysis/frame_final.png`

Ảnh framebuffer 900×600 chụp từ QEMU cho thấy ba dòng chữ do Magic Lantern vẽ:

```
Hello, World!
firmware signature = 0x65478373
firmware signature = 0x65478373
```

Khung viền đỏ, nền đen, chữ trắng, đúng chiều, đọc được. Không crash
(`ASSERT/UDEF/PANIC/NULLHIT = 0/0/0/0`).

### 1.1. Chuỗi thực thi của ML (đã xác nhận)

```
my_big_init_task (0x1ADFEC)
  → init_bmp_indexed (0x1AE050)
    → hello_world_loop (0x1AE0A4)
      → bmp_printf (0x19FF68)
        → rbf_draw_string (0x1A13B4)
          → bmp_fill (0x1A0044)
```

### 1.2. Định dạng font RBF (giải mã từ `rbf_font.h` / `rbf_font.c`)

```c
typedef struct {
    int magic1, magic2;      // 0x0DF00EE0, 3
    char name[64];
    int charSize;            // bytes/glyph
    int points, height, maxWidth;
    int charFirst, charLast;
    int _unknown4;
    int _wmapAddr;           // offset bảng width
    int _cmapAddr;           // offset bảng bitmap
    int descent, intline;
} font_hdr;                  // 13 int + name = 116 byte  ← ĐIỂM MẤU CHỐT
```

**Lỗi gốc khiến 14 round đầu thất bại**: header là **116 byte**, không phải 120.
Tôi đã pack thừa 4 byte → mọi offset lệch → glyph bị cắt thành sọc dọc.

Công thức ML dùng (`rbf_font.c:114`):

```c
f->width = 8 * f->hdr.charSize / f->hdr.height;   // = 8*8/8 = 8
```

Và render (`rbf_font.c:303`):

```c
cdata[yy*width/8 + xx/8] & (1 << (xx%8))    // stride = 1 byte/hàng, LSB = pixel trái
```

### 1.3. Font tối thiểu đã tạo

`analysis/mini.rbf` — **971 byte**, 95 glyph 8×8 ASCII 32–126, LSB-first, row-major,
`wmap = 116`, `cmap = 211`.

### 1.4. Giả lập FIO để ML nạp font

ML gọi FIO của firmware. Đã viết stub assembly 172 byte (`analysis/fio_inline.S`)
patch trực tiếp 5 hàm firmware:

| Hàm | Địa chỉ | Hành vi |
|---|---|---|
| `_FIO_OpenFile` | `0xE08524F8` | trả handle nếu path chứa `"FONT"`, ngược lại `-1` |
| `FIO_CloseFile` | `0xE0853A6E` | trả 0 |
| `_FIO_GetFileSize64` | `0xE0853D20` | `"FONT"` → 971, ngược lại `-1` |
| `FIO_SeekSkipFile` | `0xE0852E4E` | trả offset |
| `_FIO_ReadFile` | `0xE0852A60` | copy từ `0x130000` |

**Bài học quan trọng**: non-FONT phải trả **`-1`** (truthy), không phải `0`.
Trả `0` làm ML đi nhánh lỗi và dừng trước `init_bmp_indexed`.

### 1.5. Đường hiển thị

- ML vẽ vào buffer indexed **`0x03400000`**, pitch **960**, 720×480
- `VRAMFIX`: patch `bmp_vram()` tại `0x0019FCA6` bằng
  `movs r0,#0x34; lsls r0,r0,#20; bx lr` (6 byte, trả `0x03400000`)
- LUT ở **`0x001B7F4C`** (`.rodata`), 80 entry, clamp `i < 80 ? i : 4`
- `R8_IDXFB` đọc `0x03400000 + y*960`, ghi ra ARGB tại `0x03100000` (stride 900)

**Cảnh báo**: `VRAMFIX` bản cũ dùng `ldr r0,[pc,#0]` + `.word` + `bx lr` — CPU thực thi
4 byte hằng số như mã lệnh (`0x0340` = `lsls r0,r0,#13`) → trả **NULL** → ML ghi vào
RAM kernel → hỏng. Đã sửa.

---

## 2. Canon menu — CHƯA ĐẠT

**Trạng thái: KHÔNG KHẢ THI** trong mô hình QEMU hiện tại (72 round, đã đánh dấu blocked).

### 2.1. Firmware không khởi tạo các subsystem nền

| Subsystem | Bằng chứng đo được |
|---|---|
| Task | Chỉ **2** task: `RcpR000` (prio 0x10, stack 0x800) và `ClockSaverTask` — ở **mọi** cấu hình, kể cả boot sạch không ML |
| Property | **0 lần** gọi `_prop_request_change` (`0xE085AFDE`), `prop_register_slave` (`0xE085AF08`), `_prop_cleanup` (`0xE085B500`) trong 25 s |
| GUI object | Cấu trúc tại **`0x4ED8`**: 28 word liên tiếp **đều bằng 0** |
| RscMgr | Cờ `[0x6E70] == 0` — không bao giờ được đặt. Hàm `0xE04ECBEE` (`RscMgrTask.c:141`) assert với thông báo **"Not Initialized"** |

### 2.2. CPU ngủ vĩnh viễn sau ~500 ms

```
IDLECNT 1     ← wfi tại 0xE027647E chỉ thực thi ĐÚNG 1 LẦN
```

Init chạy **liên tục** từ 0 → ~490 ms (đo bằng PCRING, mẫu mỗi 30 ms), rồi chuyển idle
tại 505 ms. Sau đó CPU **halt vĩnh viễn**.

Firmware **mask toàn bộ IRQ** trước khi `wfi`. Timer tick của QEMU (`R8_INTC_TICK`)
không giới hạn số lần nhưng **không đánh thức được**.

### 2.3. Các cách đánh thức đã thử

| Cách | Kết quả |
|---|---|
| `CPU_INTERRUPT_HARD` | Đánh thức được, nhưng IRQ giả → assert `RscMgrTask.c:141` |
| `R8_NO_HALT` (bỏ chặn `cpu_handle_halt`) | CPU chạy nhưng rơi vào **vòng exception `0xFFFFFFxx`** (high vectors) |
| Quét IRQ 0–95 (`R8_WAKE_SCAN`) | Không kết luận được (IRQ liên tục làm CPU không vào idle) |

### 2.4. Chuỗi phụ thuộc của GUI (đã vẽ đầy đủ)

```
0xE02FD66A  (callback ngoài cùng)
  └→ 0xE02FD690  bl 0xE0474892
       └→ 0xE0474892  (hàm quyết định khởi tạo GUI)
            ├→ bl 0xE0407FF6               (điều kiện — trả 0 → bỏ qua)
            └→ bl 0xE0474644               (post message vào GuiMainQueue)
                 └→ 0xE0474610 … 0xE04747CE  task_create("GuiMainTask", sl, 0x2000, 0xE04746A7, 0)
```

Tham số thật của `0xE0474892`: `r0 = 0xE02FDBD7` (chính là `pInitEndCBR`,
khớp chuỗi `"Initialize pInitEndCBR == NULL"`), `r1 = arg`, `r2 = flag`.

### 2.5. Stub tạo queue — đã chạy nhưng bị chặn

`analysis/gui_boot.S` (96 byte) thực hiện:
1. gọi constructor `GmtLibResource` (`0xE04ECD89`)
2. đặt cờ `[0x6E70] = 1`
3. `queue_create("GuiMainQueue", 16)`
4. ghi handle vào `[GUI + 0x38]` = `0x4F10`
5. gọi `0xE0474893` (GUI init)

**Đã chứng minh stub chạy**: baseline (không stub) = **0 assert**; có stub =
assert `RscMgrTask.c:141`. Nhưng stub **dừng ngay tại constructor GmtLibResource**,
không tới được `queue_create` (`STUBTRACE` cho thấy `queue_create` chỉ được gọi từ
firmware với `lr = 0xE0119AE1`, không phải từ stub).

### 2.6. Điểm vá đã dùng và vấn đề của chúng

| Điểm | Vấn đề |
|---|---|
| `0xE0100562` | Là `movs r5,#0` **giữa hàm in banner** `"ICU Firmware Version 1.5.0 ( K487 )"` — hàm dùng `r5` ngay sau đó |
| `0xE0276480` | `b` 2 byte — vá 4 byte sẽ phá hàm kế tiếp |
| **`0xE0276478`** | `bl 0xE084C5DE`, 4 byte, **chạy mỗi vòng** — điểm vá an toàn (nhưng vòng không chạy lại sau khi CPU ngủ) |

### 2.7. Nguyên nhân gốc

```
GUI init → post message → cần GuiMainQueue
GuiMainQueue → queue_create → cần RscMgr
RscMgr → cần pool + prop + Winsys
        TẤT CẢ đều chưa được firmware khởi tạo
```

Mọi lần gọi vào chuỗi này đều assert vì **tầng nền chưa có**. Để thành công phải tự
khởi tạo RscMgr + pool + prop + Winsys — tương đương viết lại một phần firmware.

### 2.8. Giả thuyết đã bị dữ liệu bác bỏ

- Thiếu tham số thứ 5 của `task_create` (`[sp+32] ≠ 0`, hook `TCFIX` không kích hoạt)
- Call site assert `0xE084BC70` — đó là **scheduler** (`0xE084B920` = chuyển context), `lr` là rác
- Wrapper `0xE04BF440` trả `-1` — chỉ gọi 2 lần, đều trả task id hợp lệ (`0x001E0005`, `0x01130049`)
- Firmware chờ semaphore — chỉ 2 lệnh semaphore trong 25 s, đã take/give
- Firmware kết thúc init sớm — nó chạy ~490 ms
- `0xE04746A6` là "GUI creator" — thực ra là **hàm dispatch trong `GUI::GUI.c`**
- `[0x4F10]` là "handle GUI" — thực ra là **vùng đệm boot sớm** (chứa `"ait"`, bị xoá tại `0xE0100040`)
- `0xC0820204`/`0xC082021C` là nút thắt — một là vòng chờ `bit0 = 0` (thoát bình thường), một dùng trong **blit đồ hoạ**

### 2.9. Thiếu hụt công cụ

**Không có bản đồ firmware ARM.** `analysis/ghidra_out/ghidra_functions.txt` (2404 dòng)
và `ghidra_decomp.txt` đều chứa địa chỉ **x86 `0x00xxxxxx`** (EDSDK DLL) —
**0 địa chỉ `0xE0xxxxxx`** nào. Vì vậy mọi phân tích phải disassemble thủ công từng
đoạn 60 byte.

**Lưu ý kỹ thuật**: hook trong QEMU chỉ chạy ở **ranh giới translation-block**.
Muốn bắt từng lệnh phải dùng `-singlestep`.

---

## 3. Tài liệu tham khảo đã đọc

| File | Nội dung dùng được |
|---|---|
| `analysis/DIGIC_X_IBus_and_Memory_Guide.txt` | RscMgr sở hữu ~285 MB; pool `big` @ `0x31A84000` (170 MB), `generic` @ `0x062D6070` (47 MB), `0xb` @ `0x092D6000`, `0x58` @ `0x3E708080`; API `AllocateMemoryResource` = `0xe0a3c888`, `AllocateContinuousMemoryResource` = `0xe0a3c8ba`; `WorkMem_Alloc` cho DRAM Ch3 |
| `analysis/DRAM_Ch3_on_DIGIC_X_follow-up...` | Chi tiết WorkMem |
| `DIGIC_X_exposure_property_codes_-*.txt` | Property codes (chưa dùng) |

Các tài liệu này **chưa được dùng tới** vì Canon GUI xin bộ nhớ từ **heap DryOS**,
không phải RscMgr.

---

## 4. Bản đồ địa chỉ quan trọng

### Kernel DryOS / ML

| Địa chỉ | Ý nghĩa |
|---|---|
| `0xE086BF26` | `task_create(name, prio, stack, entry, arg)` |
| `0xE086C198` | `task_create_ex` |
| `0xE04BF440` | wrapper tạo task (lock/validate) |
| `0xE011A4CC` | hàm tạo task thật |
| `0xE084B920` | chuyển context (scheduler) |
| `0xE083F340` | `queue_create` |
| `0xE086C40C` / `0xE086C496` | `take_semaphore` / `give_semaphore` |
| `0xE086C2E8` | `create_named_semaphore` |
| `0xE0276480` | vòng idle (`0xE027647E` = `wfi`) |
| `0x1D1EA4` | buffer indexed của ML (pitch 960) |
| `0x1CA990` → `0x1B7F4C` | LUT màu (bản đúng ở `.rodata`) |

### GUI / Resource

| Địa chỉ | Ý nghĩa |
|---|---|
| `0xE04746A7` | entry `GuiMainTask` |
| `0xE04747CE` | `task_create("GuiMainTask", …)` |
| `0xE0474892` | hàm quyết định khởi tạo GUI |
| `0xE0407FF6` | hàm điều kiện (trả 0 → bỏ qua GUI) |
| `0xE0474644` | post message vào `GuiMainQueue` |
| `0xE04ECD88` | constructor `GmtLibResource` |
| `0xE04ECBEE` | hàm assert `RscMgrTask.c:141` ("Not Initialized") |
| `0x00006E70` | cờ "RscMgr initialized" (luôn = 0) |
| `0x00004ED8` | đối tượng GUI (toàn số 0) |

---

## 5. Script và hook đã tạo

**Script** (`analysis/`): `run_*.sh`, `probe_*.sh`, `dump_*.sh`, `scan_*.sh`, `find_*.sh`,
`gen_rbf.py`, `build_*.sh`, `patch_*.sh`

**Hook trong `qemu-eos-master/accel/tcg/cpu-exec.c`**:
`PCRING` (+`IDLEJUMP`, `GW2`, `POSTHALT`), `SEMDBG`, `PROPDBG`, `GUIINIT`, `STUBTRACE`,
`STUBCHK`, `IDLECNT`, `NO_HALT`, `LATE_GUI` (+`R8_LATE_R0/R1/R2`), `GUIFORCE`, `RBCHK`,
`GB2`, `TCLIM`, `TCHIT`, `TCBEQ`, `TCREAL`, `TC3`, `TCFIX`, `ASRTLR`, `POOLDBG`, `RSCPROBE`

**Hook trong `qemu-eos-master/hw/arm/r8.c`**:
`POOLDUMP3`, `GUIDBG`, `GUIWATCH`, `SF_LATE_GUI_BOOT`, `GUI_BOOT`, `R8_STUBLOG`,
`R8_KICK`, `R8_WAKE_SCAN`, `R8_FIO_EMU`, `R8_FONTS_REAL`, `VRAMFIX`, `IDXFB_V2`

---

## 6. Lệnh chạy

### ML hiển thị "Hello, World!"

```bash
cd qemu_model/flash && cp -f gang100_orig.bin gang100.bin
R8_FIO_EMU=1 R8_FONTS_REAL=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_SEED_XCM=1 \
R8_IDXFB=1 R8_DUMPFB=1 R8_FB_STRIDE_WORDS=900 R8_HWTIMER=1 \
R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
R8_ML_BIN=build_R8_150_helloworld/autoexec_new.bin \
qemu-system-arm -M canon-r8 -m 1G -display none -vnc :99
```

### Đo đạc Canon (ví dụ)

```bash
R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_SEED_XCM=1 R8_INTC_TICK=32 \
R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
qemu-system-arm -M canon-r8 -m 1G -display none -vnc :99 -singlestep
```

---

## 7. Kết luận

| Hạng mục | Trạng thái |
|---|---|
| QEMU model `canon-r8` boot được firmware | ✅ |
| ML nạp và chạy trong firmware | ✅ |
| ML vẽ "Hello, World!" | ✅ |
| ML nhận font qua FIO giả lập | ✅ |
| Firaware khởi tạo prop/GUI/RscMgr | ❌ không |
| Canon menu hiển thị | ❌ không khả thi trong mô hình hiện tại |

**Hướng duy nhất còn khả thi** (nếu muốn tiếp): emulate thêm peripheral trong
`hw/arm/r8.c` để firmware tự vượt qua kiểm tra phần cứng và chạy init đầy đủ —
hoặc cung cấp bản đồ hàm firmware (Ghidra, base `0xE0000000`, ARM Thumb).

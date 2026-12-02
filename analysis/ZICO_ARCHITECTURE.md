# ZICO_ARCHITECTURE — Giao thức ARM ↔ Zico, `Mzrm`, `XimrExe` & Xtensa trên Canon EOS R8 (1.5.0)

> **Nguồn kiểm chứng:** Disassembly trực tiếp trên `qemu_model/flash/gang100.bin` (`0xE0000000`) và phân tích nhị phân các blob đã trích trong `analysis/zico/` + log `R8_ZICO_DUMP=1`. Không suy đoán ngoài bằng chứng ROM.

---

## 1. Khởi động & Bản đồ MMIO Zico phía ARM (`ZicoKick`, `Load_Zico`)

### 1.1 `ZicoKick` (`0xE0409852`) — Đọc đầy đủ constant pool `0xE0409A8C..0xE0409AFC`
Khác với nhận định sơ bộ trước đó (tưởng `0xE0409A90..0xE0409AD8` chỉ là bảng nhảy nội bộ), đọc giá trị 32-bit tại constant pool cho thấy các địa chỉ MMIO & mô tả blob thật mà ARM ghi khi khởi động Zico:

| Địa chỉ literal | Giá trị | Vai trò trong `ZicoKick` (`0xE0409852..0xE0409954`) |
|---|---|---|
| `0xE0409A90` | **`0xD2030000`** | Thanh ghi reset/boot Zico tại `0xD2030200` (`+0x200`: ghi `1` rồi `3` để nhả reset core Xtensa) |
| `0xE0409AD0` | **`0xD2370600`** | Clock/power enable (`*0xD2370600 \|= 0x11` sau `0xE084C5CC`) |
| `0xE0409AD4` | **`0xD2564000`** | Ghi `1` vào offset `+0x104` (`0xD2564104 = 1`) |
| `0xE0409AD8` | **`0xD2046000`** | Cửa sổ **Zico MEMIF / remap**: ghi `+0xA0`, `+0x24`, `+0x28` (`~0x7FEA0000`), `+0x00 = 1`, `+0x140 = 1` |
| `0xE0409ACC` | **`0x7FEA0000`** | Mask cấu hình vùng địa chỉ ở `0xD2046028` |
| `0xE0409AC0` | `0xE1DED20C` | Mô tả blob #1 (**Zico Main FW** → `[0x112E0 + 0] = r7 + *(0xE1DED20C) + 0x80000000`) |
| `0xE0409AC4` | `0x000112E0` | Struct lưu con trỏ DRAM nạp firmware Zico (`+0x00`, `+0x04`) |
| `0xE0409AC8` | `0xE1F28C94` | Mô tả blob phụ #4 (tính vùng thứ 2 `[0x112E0 + 4] = r7 + 0x160000 + *(0xE1F28C94) + 0x7FEA0000`) |
| `0xE0409AE4` / `0xE0409AF0` | `0xE1DDD6EC` / `0xE1DE4B34` | Mô tả blob **Zico IRAM (`0xBFF20000`)** & **Zico Vectors (`0xBFF00000`)** |

Ngoài ra:
- **MemiArbiter PID Zico = `22` (`0x16`):** `e0409894: movs r1, #22; mov r0, r8; bl 0xe0923800` (kiểm tra quyền truy cập DRAM của Zico).
- **Doorbell / IRQ mask Zico (`0xD221B000` & `0xD221D000`):**
  - `0xE063EF6C` (lấy literal `0xE063EFBC = 0xD221B000`): sửa bit `0x10000` ở `[0xD221B050]`; `0xE063EF8C` sửa bit `0x1000` ở `[0xD221B120]`.
  - `0xE044F180` (lấy literal `0xE044F460 = 0xD221D000`): ghi `0/1` vào `[0xD221D018]` (`+0x18`) và `[0xD221D024]` (`+0x24`).

### 1.2 Bốn blob Zico nạp trong `ZicoKick`
| # | Nguồn Flash | Kích thước / Header | Đích nạp | File trong `analysis/zico/` |
|---|---|---|---|---|
| 1 | `0xE1DDD6F8` (desc `0xE1DDD6EC`) | `0x7440` B | `0xBFF20000` (Zico IRAM) | `zico_iram.bin` |
| 2 | `0xE1DE4B3C` (desc `0xE1DE4B34`) | `0x86D0` B | `0xBFF00000` (Zico Vectors) | `zico_vec.bin` |
| 3 | `0xE1DED214` (desc `0xE1DED20C`) | `0x13BA80` B | `r7 + *(0xE1DED20C) + 0x80000000` | `zico_fw.bin` |
| 4 | `0xE1F28C9C` (desc `0xE1F28C94`) | Header `w0=0x00F90000, w1=0` (bảng vector/handler phụ bắt đầu từ `0xE1F28CA0`: `0xE03D5499...`) | `[0x112E0 + 4]` | — |

### 1.3 `Load_Zico` (`0xE010A990`) & `EnableZicoAccess` (`0xE03F44D4`)
- `Load_Zico`: tạo task (`0xE086C2E8`), gọi `0xE03F42FC` → `0xE03F43C6`, chờ semaphore timeout `5000 ms` (`0x1388`), rồi gọi `0xE011847C`, `0xE03F43D8`, nhảy `b.w 0xE0109EC2` với `r0 = 0x40000000`.
- `EnableZicoAccess` (`0xE03F44D4`): phối hợp với `0xE05F8200` và các DryOS sync service (`0xE086xxxx`) dùng bảng tham số `0xE03F4588`.

---

## 2. Giao thức `Mzrm` (ARM → Zico Shared-Memory Queue)

### 2.1 Ba hàm lõi & cấu trúc `MzrmHandle` (`*(0x000058A8)`)
Kiểm chứng bằng disassembly `0xE082FD76..0xE082FFE0` (được tham chiếu bởi **135 call-site** qua global pointer `*(0x000058A8)` ở 14 literal pool trong ROM):

| Hàm | Địa chỉ ROM | Tham số & Hành vi thật |
|---|---|---|
| `Mzrm_CreateMsg` | `0xE082FD76` | `(MzrmHandle *h, uint32_t flags, uint32_t cmd_id, uint32_t size)`<br>1. Take semaphore `[h+0x04]`.<br>2. Kiểm tra `size <= [h+0x08]`.<br>3. Cấp phát `size + 12` byte từ pool `[h+0x00]` qua `0xE09C1EFE`.<br>4. Điền header 12 byte: **`+0x00 = cmd_id` (`r9`)**, **`+0x04 = flags` (`r8`)**, **`+0x08 = size` (`r7`)**, payload bắt đầu tại **`+0x0C`**.<br>5. Release semaphore `[h+0x04]` (nếu hết slot thì lock spin/wait kèm ghi **`*0xC1100730`**). |
| `Mzrm_SendMsg` | `0xE082FE7E` | `(MzrmHandle *h, void *msg)`<br>1. Đợi slot trống trong ring buffer **`[h+0x18]`** (`+24`) kích thước/wrap **`[h+0x10]`** (`+16`) và **`[h+0x28]`** (`+40`).<br>2. Ghi `msg` vào `[ring_base + idx*4]`, chạy **`dsb sy`** → **ghi MMIO `*0xC1100730`** (PL310 L2 Cache Sync, `0xC1100000 + 0x730`) → cập nhật write index `[h+0x10]` → `dsb sy` → **`*0xC1100730`** → gọi callback doorbell **`blx [h+0x20]`** (`+32`, đánh thức Zico).<br>3. Nếu `(msg->flags & 0x0F) != 0` (chế độ synchronous, ví dụ `flags=23` của `XimrExe`), đợi reply ring `idx` bắt kịp `[h+0x28]` qua `blx [h+0x24]` (`+36`) và trả kết quả `[h+0x2C]`. |
| `Mzrm_DestroyMsg` | `0xE082FF76` | Giải phóng block `msg` về pool `[h+0x00]`. |

**Xác nhận thanh ghi `0xC1100730`:** Cả `Mzrm_CreateMsg`, `Mzrm_SendMsg` (`0xE0830084 = 0xC1100730`), lẫn `XimrExe` (`0xE01AC2D8`) đều chạy `dsb sy` rồi ghi vào **`0xC1100730`** — đây là thanh ghi **`reg7_cache_sync` của ARM PL310 L2 Cache Controller (`0xC1100000 + 0x730`)** dùng để đồng bộ DRAM dùng chung trước khi chuyển quyền đọc cho Zico!

### 2.2 Bản đồ các nhóm `cmd_id` (từ 135 call-site tới `0xE082FD76`)

| Vùng ROM | Số call-site | Dải `cmd_id` & kích thước payload | Chức năng xác nhận |
|---|---|---|---|
| `0xE0359xxx` | 12 | `cmd 2..13` (`sz = 0..12`, vd `cmd 4 sz=12`, `cmd 9 sz=8`) | Quản lý khởi tạo / lifecycle / sync bề mặt Zico |
| `0xE0406xxx` | 9 | `cmd 17..24` (`sz = 0..52`, vd `cmd 20 f=19 sz=52`) | Truyền cấu hình / phiên vẽ (`WINSYS` / `Sflw`) |
| **`0xE03EDxxx`** | **3** | **`cmd 27, 28` (`f=1, sz=0`), `cmd 29` (`f=23, sz=4`)** | **`XimrExe` (`0xE03ED1E0` gửi con trỏ `XimrContext*` qua `cmd 29` đồng bộ `f=23`)** |
| `0xE0A8Cxxx..Exxx` | 83 | `cmd 32..110` (`sz = 0..48`) | **`SflwWrp` / Text / Font / Layout engine** (`SflwWrp*` trong Zico) |
| **`0xE018Axxx`** | **10** | **`cmd 117..126`** (`117:12B`, `118:4B`, `119:64B`, `120:72B`, `121:0B`, `122:56B`, **`123:80B = JediDrawRect`**, `124:0B`, `125:84B`, `126:4B`) | **`JediWrapper` 2D GPU commands** (`JediDrawRect`, `JediDrawShape`, `JediDrawSprite` đều dọn cache `0xE08693C8` rồi gọi `0xE018A456` `cmd=119` hoặc `0xE018A606` `cmd=123`) |
| `0xE0474xxx` | 3 | `cmd 135..137` (`f=3, sz=0..4`) | Trạng thái / flush GUI `Mzrm` |
| `0xE0B32xxx` | 15 | `cmd 140..154` (`sz = 0..60`) | Điều khiển lớp hiển thị / panel mở rộng |

---

## 3. `XimrExe` (`0xE01AC2C8`) & Mối quan hệ ARM ↔ XIMR (`0xD0060000`)

Disassembly trọn đường đi `XimrExe` (`0xE01AC2C8`) → `0xE03ED1E0`:
1. `0xE01AC2CE`: gọi `0xE09C01BE` kiểm tra Zico/XIMR sẵn sàng.
2. `0xE01AC2D4..0xE01AC2DC`: `dsb sy` → ghi **`*0xC1100730 = 0`** (flush PL310 L2 cache để `XimrContext` và bitmap layer nằm sạch trong DRAM).
3. `0xE01AC2E0`: gọi `bl 0xE03ED1E0(XimrContext *r0)`.
4. `0xE03ED1E0` (chỉ có 15 lệnh!):
   ```
   e03ed1ec: ldr  r0, [*(0x58A8)]
   e03ed1ee: bl   0xe082fd76          ; Mzrm_CreateMsg(h, flags=23, cmd_id=29, size=4)
   e03ed1f8: str  r5, [r4, #12]       ; payload[0] = (uint32_t)XimrContext*
   e03ed1fc: bl   0xe082fe7e          ; Mzrm_SendMsg(h, msg)  [chờ Zico hoàn tất vì (23 & 0xF) != 0]
   e03ed206: bl   0xe082ff76          ; Mzrm_DestroyMsg(h, msg)
   ```

**Kết luận dứt khoát:**
- `0xC1100730` **KHÔNG phải thanh ghi XIMR**, mà là **PL310 L2 Cache Sync (`reg7_cache_sync`)**.
- **ARM KHÔNG tự lập trình MMIO XIMR (`0xD0060000`) trực tiếp** — ARM đồng bộ cache L2 rồi gửi con trỏ `XimrContext*` qua **`Mzrm cmd_id=29` (sync `flags=23`) sang cho Zico thực thi** (và trên QEMU, vì `r8.c` tự blend các layer `XCM[0]`/`XCM[1]`/`XCM[2]` + stub `XimrExe -> 0`, hiệu ứng hiển thị hoàn toàn khớp mà vẫn kiểm tra ràng buộc phần cứng qua `[r8] XIMR_VALIDATE:`).

---

## 4. Giải phẫu Firmware Zico Xtensa (`analysis/zico/`) & Khả thi `qemu-system-xtensa`

- **Các core Xtensa có sẵn trong `qemu-eos-master/target/xtensa/`:** `core-dc232b`, `core-dc233c`, `core-de212`, `core-de233_fpu`, `core-dsp3400`, `core-fsf`, `core-sample_controller`, `core-test_kc705_be`, `core-test_mmuhifi_c3`.
- **Các blob:** `zico_vec.bin` (`0xBFF00000`, `34,512 B`, khởi đầu bằng `0`), `zico_iram.bin` (`0xBFF20000`, `29,760 B`, word 1 = `0x8004C6F0` trỏ vào vùng firmware), `zico_fw.bin` (`0x80000000`, `1,292,928 B`, DryOS Xtensa chứa `"I'm ZicoAppMain"`, `"Dry[ZICO]> "`, `"JediWrapper*"`, `"SflwWrp*"`, `"RptrDrv*"`, `"EDOMAIN_KOALA_RD0"`).
- **Lộ trình nếu muốn chạy Zico thật ở pha sau (không cần cho ML dev hiện tại):** cần xác định đúng cấu hình core Xtensa (windowed vs call0), chạy `qemu-system-xtensa` riêng chia sẻ RAM + vùng `Mzrm` (`*(0x58A8)`), nối doorbell `0xD221B000` / `0xD221D000` + reset `0xD2030200` + MEMIF `0xD2046000`. Hiện tại **Virtual Zico (`0xD006F000`) + `r8_gfx_refresh()`** đã đủ nhẹ, ổn định và không có `ASSERT`.

---

## 5. Giải mã cấu trúc `[SKIP-STROKE]` trong Sprite Blob `0x000C9999` (OLC / Menu)

Dump trực tiếp từ blob thật `0xE3836748` (`sz=480` B), `0xE3842794` (`sz=2332` B), `0xE39D8418` (`sz=1008` B) ở phần tử bị `[SKIP-STROKE]` trên OLC giải thích trọn vẹn tại sao lần thử nới fill của `stroke=1, paint=1` không tạo thêm pixel:

```
@0x054: BBB1 len=8  -> RGBA = 0x000000ff (paint_id = 1: ĐEN đục — màu viền!)
@0x05c: BBB1 len=8  -> RGBA = 0xffffffff (paint_id = 2: TRẮNG đục — màu chữ/icon!)
@0x064: CCC0 len=20 -> 01 00 01 00 [CCC4 len=12: 50 00 00 0a 00 00 00 00]  <-- BẢNG STROKE STYLE!
@0x178: 2222 len=16 -> hw[4]=0x0081 hw[5]=0x0200 ...
@0x188: AAAC len=12 -> stroke=0, paint=1 (ĐEN), path=1   (bóng/nền lót)
@0x194: AAAC len=12 -> stroke=1, paint=1 (ĐEN), path=2   (viền STROKE của icon/chữ trắng!)
@0x1a4: 2222 len=16 -> hw[4]=0x00c1 hw[5]=0x0000 ...
@0x1b4: AAAC len=12 -> stroke=0, paint=2 (TRẮNG), path=3..5 (thân icon/chữ)
```

1. **Ý nghĩa của `0xCCC0` / `0xCCC4`:** Trong `zico_fw.bin`, chuỗi `"9SLICE STROKE"` / `"MITER"` / `"ROUND"` / `"BEVEL"` / `"BUTT"` / `"SQUARE"` nằm cùng cụm parser vector `0xCCC0` (`88` lần xuất hiện trong `zico_fw.bin`) và `0xCCC4` (`3` lần). Tag `0xCCC0` định nghĩa bảng **Stroke Style (`stroke_id = 1..N`)**, với `0xCCC4` chứa **độ dày nét (`0x0050 = 80`)** + cờ cap/join/miter (`0x0a00`).
2. **Tại sao fill `path=2` ra 0 pixel:** Trên nhiều icon viền hở hoặc nét mảnh (`0xE3836748` `path=2` là polyline không khép kín hoặc nét viền trùng biên `path=3`), khi rasterize theo fill thay vì mở rộng nét (`stroke width`), nó bị triệt tiêu hoặc bị thân chữ đè lên.
3. **Hướng cải thiện nếu muốn làm đẹp OLC/Menu sau này:** đọc `stroke_id` → tra bảng `0xCCC0`/`0xCCC4` lấy độ dày nét (scale theo `cw/ch` sang `dw/dh`), rồi vẽ dày đường polyline của `pp` bằng màu `paint_id` (lớp viền đen ngoài chữ trắng trên OLC).

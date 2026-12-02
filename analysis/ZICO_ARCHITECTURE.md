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

---

## 7. Task A — `XimrExe` / Zico và cấu trúc `XCM[2]` (Read-only, R8 1.5.0)

### 7.1 `XimrExe` (`0xE01AC2C8`) — chỉ post message, KHÔNG đụng MMIO Zico
```
e01ac2c8: push {r4, lr}
e01ac2ca: movs r4, r0              ; context
e01ac2cc: beq 0xE01AC2EA           ; NULL -> log "XimrExe: null"
e01ac2ce: bl  0xE09C01BE           ; guard (kết quả phải != 0)
e01ac2d4: dsb sy                   ; <-- ĐỒNG BỘ BỘ NHỚ BẮT BUỘC
e01ac2d8: ldr r1, =0xC1100730      ; literal @0xE01AC33C
e01ac2dc: str r0(=0), [r1]         ; ghi 0 vào thanh ghi 0xC1100730
e01ac2e0: bl  0xE03ED1E0           ; lõi
e01ac2e8: pop {r4, pc}
```
* Thanh ghi **`0xC1100730`** được **ghi 0 ngay sau `dsb sy`** — đây là bước flush/coherence
  trước khi phần cứng đọc buffer. Trong QEMU nó bị bỏ qua vì `XimrExe` bị stub.
* Bảng hằng tại `0xE01AC340` = `0x524D4958` = **`"XIMR"`**; `0xE01AC358` = `"Grap"` (tên file log).

### 7.2 Lõi `0xE03ED1E0` — tạo message rồi post, không tự kick GPU
```
e03ed1e0: push {r4,r5,r6,lr}; mov r5, r0        ; context
e03ed1e4: ldr r6, =0x000058A8                   ; con trỏ global (RAM thấp)
e03ed1e6: movs r3,#4; movs r2,#0x1D; movs r1,#0x17
e03ed1ec: ldr r0,[r6]; bl 0xE082FD76            ; tạo message (id 0x17, len 0x1D, 4)
e03ed1f6: mov r1,r4; str r5,[r4,#12]            ; message+12 = context
e03ed200: ldr r0,[r6]; bl 0xE082FE7E
e03ed206: ldr r0,[r6]; mov r1,r4; bl 0xE082FF76 ; post message
```
⇒ `XimrExe` **chỉ đẩy context vào message queue**; việc chạm phần cứng Zico nằm ở **task nhận**
(gần `0xE03ED21A`: đọc `[ctx+3768]`, `ctx+0x3C`, `ctx+0x5B8`, `ctx+0x3000+0x8C0`, `ctx+0x9C0`,
`ctx+0x9A0`, … rồi gọi các hàm `0xE075xxxx`).

**Hệ quả cho QEMU:** stub `XimrExe -> 0` chỉ bỏ bước *post message*, KHÔNG bỏ bước đọc MARV
(việc đó nằm ở task khác). Vì vậy QEMU không thể phát hiện lệch field `XCM[2]` — đúng như
lo ngại trong kế hoạch.

### 7.3 Bảng hằng `ZicoKick` (`0xE0409A90..0xE0409AD4`) — có 3 địa chỉ MMIO
| Địa chỉ | Giá trị | Ý nghĩa |
|---|---|---|
| `0xE0409A90` | `0xD2030000` | **MMIO Zico** |
| `0xE0409A94..A0` | `"Grap" "hic:" ":Zic" "oKic" "k.c\0"` | tên file `Graphic::ZicoKick.c` |
| `0xE0409AA8..B8` | `"Zico" "Kick" "/Zic" "oKic" "k.c\0"` | tên hàm/ký hiệu |
| `0xE0409AC0` | `0xE1DED20C` | con trỏ bảng ROM |
| `0xE0409AC8` | `0xE1F28C94` | con trỏ bảng ROM |
| `0xE0409ACC` | `0x7FEA0000` | mask/hằng |
| `0xE0409AD0` | `0xD2370600` | **MMIO Zico** |
| `0xE0409AD4` | `0xD2564000` | **MMIO Zico** |

### 7.4 `XCM[2]` được tạo bằng chính hàm ROM của Canon
* `compositor.c:247` → `XCM_SetSourceSurface(_pXCM, newLayerID, pNewLayer)` — **cùng hàm Canon
  dùng cho `XCM[0]`**, ⇒ cấu trúc `MARV` do Canon tạo, không phải ML tự bịa.
* `compositor.c:59` → **`sync_caches()`** trước khi dùng layer (đúng yêu cầu coherence).
* `bmp.c:375/378` → `XimrExe((void *)XIMR_CONTEXT)` sau khi cập nhật buffer RGBA.
* Log QEMU xác nhận cấu trúc hợp lệ:
  `seen XCM[2] marv=0x0023cf48 magic=0x5652414d bmp=0x01ab0f00(raw=0x41ab0f00) stride=928 h=600 vis=900`
  và `XIMR_VALIDATE: XCM[2] OK (ibus=1:0x01ab0f00 ...)`.

**Lưu ý quan trọng:** `raw=0x41ab0f00` có **bit `0x40000000`** (uncacheable alias), trong khi
`bmp=0x01ab0f00` là địa chỉ đã mask. Vì buffer nằm ở alias uncacheable nên `sync_caches()`
là đủ; nếu máy thật yêu cầu alias cached thì cần `dcache_clean` thêm — **chưa chứng minh được
trong QEMU**.

### 7.5 Kết luận Task A
| Câu hỏi | Kết luận | Mức chắc chắn |
|---|---|---|
| `XimrExe` có tự kick Zico không? | **Không** — chỉ tạo + post message, context ở `msg+12` | ✅ Chắc chắn (disasm) |
| MMIO Zico nằm ở đâu? | `0xD2030000`, `0xD2370600`, `0xD2564000` (trong `ZicoKick`) | ✅ Chắc chắn (pool) |
| `XCM[2]` tạo bằng hàm Canon? | **Có** — `XCM_SetSourceSurface` | ✅ Chắc chắn (code) |
| Có gọi `sync_caches()` trước khi dùng? | **Có** (`compositor.c:59`) | ✅ Chắc chắn (code) |
| Field-level `XCM[0]` vs `XCM[2]` khớp 100%? | **CHƯA CHỨNG MINH ĐƯỢC** — cần dump MARV của cả hai, mà việc đó đòi sửa `r8.c` (bị cấm bởi Luật 1) | ⚠️ Còn mở |

### 7.6 Bổ sung Task A.2 — `XCM_SetSourceSurface` KHÔNG kiểm tra MARV
Disassemble thân hàm (`0xE018772C`, sau khi validate `pXCM != NULL` và `layer < 4`):
```
e018772c: add.w r1, r1, r1, lsl #3     ; r1 = layer * 9
e0187730: add.w r1, r4, r1, lsl #2     ; r1 = pXCM + layer*36
e0187734: add.w r4, r4, #0x1000        ; r4 = pXCM + 0x1000
e0187738: add.w r1, r1, #0x1000        ; r1 = pXCM + 0x1000 + layer*36
e018773c: str.w r2, [r1, #0x658]       ; <-- CHỈ LƯU con trỏ MARV
e0187740: movs  r1, #1
e0187742: strh.w r1, [r4, #0x6f0]      ; bật cờ layer-dirty tại pXCM+0x16F0
e0187746: pop   {r4, pc}
```
⇒ **Canon không kiểm tra bất kỳ field nào của `MARV`** khi set layer. Toàn bộ tính đúng đắn
của `XCM[2]` phụ thuộc vào việc ML điền đủ field mà **consumer Zico** đọc sau đó (task nhận
message từ `XimrExe`). Vì QEMU stub `XimrExe`, consumer này **không chạy** ⇒ QEMU **không thể**
phát hiện lệch field. Đây là giới hạn cố hữu của harness, không phải lỗi code.

`compositor.c:101-114` điền các field: `signature=0x5652414D`, `bitmap_data`,
`opacity_data=0`, `flags=XIMR_FLAGS_LAYER_RGBA`, `unused_0c=0`, `ibus_addr`, `req_width`,
`unused_2c=0`, `width=pitch`, `height`, `pmem=0` — khớp layout `MARV` của Canon; nhưng
**chưa đối chiếu được với consumer thật** (xem trên).

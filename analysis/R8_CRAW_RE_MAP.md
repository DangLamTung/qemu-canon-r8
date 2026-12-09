# R8 `1.5.0` — CRaw driver RE map (Phase 1, partial)

> Nguồn: `qemu_model/flash/gang100.bin`, vùng `0xe0880000..0xe0891000`.
> Công cụ: `radare2 -a arm -b 16`, đối chiếu log strings.
> Đây là **bước đầu của Giai đoạn 1**; chưa phải API hoàn chỉnh.

## 1. Hàm & entry point đã xác định

| Địa chỉ | Tên suy ra | Bằng chứng |
|---|---|---|
| `0xe088f4bc` | `CRawEncInit` | Prologue `push.w`; validate config; log `EncIni:Id%dF%d/%dT%d/%d`, `Bit%dDwt%dCo%dCt%d` |
| `0xe088f922` | `CRawEncSet` | Prologue; log `EncSet:Id%dT%dDup%dAddr0x%09llx`; nhận **IBus 64-bit** |
| `0xe088fb48` (cần xác nhận) | `AlgsEncSetStatic` | Log `Sta AlgsEncSetStatic` @ `0xe088fa28` |
| `0xe088fbe0..0xe088fcb0` | `AlgsEncSetDynamic` | Log `Sta AlgsEncSetDynamic` @ `0xe0890084`; xử lý địa chỉ/offset |
| `0xe088fd2e` | `AlgsEncStart` (ứng viên) | Log `Sta AlgsEncStart` @ `0xe08900a4` |
| `0xe08900b8` | `AlgsEncGetIrqReg` | Log `Sta AlgsEncGetIrqReg` |
| `0xe08900e4` | `AlgsEncGetErrReg` | Log `Sta AlgsEncGetErrReg` |
| `0xe0890534` | `EncAbort` | Log `EncAbort` |
| `0xe0890548` | `AlgsEncTerminate` | Log `Sta AlgsEncTerminate` |
| `0xe08903c4` | `QueEncIni` | Prologue; log `QueEncIni Id%d` |
| `0xe08904c2` | `QueEncReq` (ứng viên) | Log `QueEncReq Id%d` |
| `0xe089068a` | `QueEncRdyCb` / queue callback | Log `QueEncRdyCb` |
| `0xe0890828` | `CRawResourceInit` | Tạo `CRawEvent`, `CRawSem FreeTop`, `CRawMutex Dengen` |

## 2. `CRawEncInit` — tham số & validate

Chữ ký suy ra:

```c
int CRawEncInit(int id /*r0*/, struct craw_cfg *cfg /*r1*/);
```

`cfg` được validate:

| Offset | Điều kiện | Suy đoán |
|---|---|---|
| `+0x08` | `< 0x2c` | width/tile limit |
| `+0x0c` | `< 0x2c` | height/tile limit |
| `+0x10` | `>= 8`; nếu `== 0xe` (14) | bit depth (8/10/12/14) |
| `+0x18` | `>= 4` | tile count / buffer count |
| `+0x2c` | `== 3` khi `+0x34==0x13` | DWT level / mode |
| `+0x34` | `== 0x13` | codec profile? |
| `+0x38` | `== 0x10` | tile size / alignment |
| `+0x50` | `== 1` | flag |

Log `Bit%dDwt%dCo%dCt%d` lấy:
- `cfg+0x10` = bit depth
- `cfg+0x2c` = DWT
- `cfg+0x18` = Co
- `cfg+0x34` = Ct

→ Có thể map trực tiếp sang **Lossless (DWT=0)** và **C-RAW (DWT>0)**.

## 3. `CRawEncSet` — IBus 64-bit

Log:

```
EncSet:Id%dT%dDup%dAddr0x%09llx
```

- `%09llx` chứng minh input/output là **địa chỉ IBus 64-bit**, không phải CPU pointer.
- Hàm nhận `id`, `T` (tile?), `Dup`, `Addr`.
- Đây là điểm mấu chốt: **không cần `CreateMemorySuite`**, khác `lossless.c` D5.

## 4. `CRawResourceInit` — power/OS resources

`0xe0890828` tạo:
- `CRawEvent` (`CreateOSEvent`)
- `CRawSem FreeTop` (`CreateOSSemaphore`)
- `CRawMutex Dengen` (`CreateOSMutex`)

Chưa thấy MMIO trực tiếp trong driver này. Các thao tác thanh ghi `AlgsEnc*` được gọi qua con trỏ hàm/struct (global `0x2bec4`, `0x2bec8`), không phải hằng MMIO trong code.

→ **Cần RE tiếp `AlgsEncSetStatic/Dynamic` + `AlgsEncStart` để tìm base MMIO và IRQ.**

## 5. Việc còn thiếu của Phase 1

1. Xác nhận prologue/địa chỉ chính xác của `AlgsEncSetStatic`, `AlgsEncStart`, `AlgsEncTerminate` (một số hàm bị r2 nhận là `nofunc`).
2. Disassemble `0xe088fd2e..0xe0890300` để lấy:
   - thanh ghi điều khiển (`ALGS_ENC_CTRL`, `STATUS`, `IRQ`, `ERR`);
   - base MMIO (dải `0xD0xxxxxx`/`0xD2xxxxxx`).
3. Đọc global `0x2bec4`/`0x2bec8` trong RAM để lấy con trỏ bảng hàm `AlgsEnc*`.
4. RE `CRawResource.c` phần `Dengen` (bật clock/power) — hiện mới thấy tạo mutex, chưa thấy ghi PMIC/clock.
5. Xác định IRQ number của `AlgsEnc` (từ `AlgsEncGetIrqReg` hoặc GIC registration).

## 6. Kết luận tạm

- Đã xác định được **entry point init/set/start/stop** của CRaw encoder.
- Đã xác nhận **IBus 64-bit** và **bit depth/DWT** trong config.
- Chưa có base MMIO/IRQ/power sequence → chưa thể gọi thử.
- Bước tiếp theo là disassemble `0xe088fd2e..0xe0890300` và đọc bảng con trỏ `AlgsEnc*`.

## 7. Phát hiện quan trọng: không có MMIO trực tiếp trong driver ARM

Disassemble `AlgsEncStart` (`0xe088fd2e..0xe0890300`):

- Không có hằng MMIO `0xD0xxxxxx` / `0xD2xxxxxx`.
- Hardware được gọi qua **con trỏ hàm** trong struct/global:
  - `blx r0` với `r0 = [global 0x2bec4] + 0x00`
  - `bl 0xe089b3d0`
  - `bl 0xe089bd48`
  - `bl 0xe089be28`
  - `bl 0xe089b48a`
- `0xe089bd48` là wrapper quanh codec firmware:
  - `bl 0xe08d6b6c`, `0xe08d6a70`, `0xe08d6b44`, `0xe086a138` — các hàm cấp phát/cấu hình buffer codec.
- `0x2bec4` / `0x2bec8` là con trỏ tới **bảng hàm AlgsEnc** trong RAM, không phải địa chỉ ROM cố định.

**Hệ quả:** không thể "ghi thanh ghi CRaw" trực tiếp từ ML; phải:
1. Gọi đúng API `AlgsEnc*`/`CRawDirect*` qua bảng hàm.
2. Hoặc gọi các wrapper `0xe089b3d0` / `0xe089bd48` / `0xe089be28`.
3. Cấp buffer/struct đúng layout mà codec firmware yêu cầu.

## 8. Bước tiếp theo chính xác

1. Disassemble `0xe089b3d0`, `0xe089bd48`, `0xe089be28`, `0xe089b48a` — đây là **cầu nối ARM ↔ codec firmware**.
2. Tìm bảng hàm tại global `0x2bec4`/`0x2bec8` (RAM), dump khi Canon chụp ảnh.
3. Xác định entry point `CRawDirectCreateMainHeader/SubHeader` và cấu trúc `AlgsMgrState`.
4. Khi có API, làm proof 1 frame như Giai đoạn 4.

Chưa có thay đổi code; đây là kết quả RE tĩnh.

## 9. MMIO & power sequence — đã tìm thấy

Disassemble `0xe089be84..0xe089bf00`:

| Địa chỉ MMIO | Vai trò |
|---|---|
| `0xd2720008` | clock/global gate; `|= 0xd0000000` trước khi bật, restore sau |
| `0xd2721000` | control: write `2` để power-on; write `1 + (arg<<8)` để enable clock |
| `0xd2721008` | status; poll bit 5 (`lsrs #5; lsls #30`) |
| `0xd272100c` | config low 6 bits; `OR` với giá trị clock/divider |
| `0xd272101c` | status `ubfx #16, 5` |
| `0xd2721064` | base + 0x64; dùng để suy ra các reg trên |

### Chuỗi power-on (`0xe089be90`)
```c
old = read32(0xd2720008);
write32(0xd2720008, old | 0xd0000000);
write32(0xd2721000, 2);
while (!(read32(0xd2721008) & (1 << 5))) ;
write32(0xd2720008, old);
```

### Enable clock (`0xe089bec0`)
```c
write32(0xd2721000, 1 + (arg << 8));
if (arg == 1)
    while (!(read32(0xd2721000) & (1 << 16))) ;
```

### Set clock/divider (`0xe089beda`)
```c
v = read32(0xd272100c);
v = (v & 0x1f) | arg;
write32(0xd272100c, v & 0x3f);
```

### Đọc trạng thái (`0xe089be84`)
```c
return (read32(0xd2721000) >> 16) & 0x1f;
```

**Kết luận:** CRaw hardware base = **`0xd2721000`**, clock gate = **`0xd2720008`**. Đây là các thanh ghi cần dùng để bật/tắt khối nén và đọc trạng thái/IRQ.

## 10. Cập nhật bước tiếp theo

1. Disassemble `0xe08d6c28`, `0xe08d6c30`, `0xe08d6c38` — các hàm IRQ/power wrapper.
2. Xác định IRQ number từ `0xe08d6c28`.
3. Đọc `0xd2721000`/`0xd272101c` khi Canon chụp ảnh để lấy trạng thái thực.
4. Viết proof `craw_test`: bật clock, cấu hình, nén 1 frame.

## 11. IRQ / error status wrappers — đã xác định

| Địa chỉ | Chức năng |
|---|---|
| `0xe08d6c28` | `CRaw_GetIrqStatus()`: đọc `0xd2721008`, lấy low byte |
| `0xe08d6c30` | `CRaw_ClearIrq(mask)`: ghi `~mask` vào `0xd2721008` |
| `0xe08d6c38` | `CRaw_GetErrorStatus(out*)`: đọc `0xd272101c` (status +0x14), parse bitfield vào struct |

### Bitfield lỗi (`0xe08d6c38`)
- `[3:0]` → `out+0xc`
- `[19:16]` → `out+0x10`
- `[7:4]` → `out+0xf`
- `[23:20]` → `out+0x11`
- `bit 8` → `out+0xd`
- `bits 11:9` → `out+0xe`

### Clock/version
`0xe08d6cac` đọc `0xd2720000` (module ID/clock), rồi cấu hình `0xd2720000` bằng các bit:
- `[1:0]` từ `out+3`
- `[21:20]` từ `out+4`
- `[19:18]` từ `out+2`
- `[17:16]` từ `out+1`
- `[15:?]` từ `out+0`

## 12. Trạng thái Phase 1

Đã có:
- entry point `CRawEncInit/Set/Start/Abort/Terminate`;
- `QueEncIni/QueEncReq`;
- MMIO base `0xd2721000`, clock gate `0xd2720008`;
- power-on, enable clock, set divider;
- IRQ status/clear/error parse.

Còn thiếu:
- IRQ number / GIC registration;
- địa chỉ bảng hàm `AlgsEnc*` (global `0x2bec4/0x2bec8`);
- format input/output buffer chính xác;
- proof nén 1 frame.

Bước tiếp theo: tìm `RegisterInterrupt`/GIC cho CRaw, rồi viết `craw_test` trên R8 thật.

## 13. Completion mechanism: OS event, không phải GIC IRQ

| Địa chỉ | Chức năng |
|---|---|
| `0xe08908e0` | `CRaw_WaitEvent(id, timeout=500ms)` — `WaitEvent` trên `CRawEvent` |
| `0xe089091c` | `CRaw_SetEvent(id)` — `SetEvent` |
| `0xe08908ac` | `CRaw_DeleteResources()` — xóa event/sem/mutex |

- `CRawResourceInit` lưu handle event tại global `0x2bed0`.
- `WaitEvent` được gọi từ:
  - `0xe088eab0`
  - `0xe088ec6a`
  - `0xe0890192` (trong `AlgsEncStart`)
  - `0xe089047a` (trong queue request)
- **Không tìm thấy `RegisterInterrupt`/GIC number** cho CRaw.
- Kết luận: hoàn tất nén được báo qua **OS event `CRawEvent`**, không phải IRQ ARM. `craw_test` chỉ cần `WaitEvent(CRawEvent, 500ms)`.

## 14. Trạng thái Phase 1 — gần đủ để viết probe

Đã có:
- MMIO `0xd2720000/0xd2721000/0xd2721008/0xd272100c/0xd272101c`.
- Power-on / enable clock / set divider.
- IRQ status/clear/error parse (dù là event, vẫn cần clear status).
- Entry point init/set/start/abort/terminate.
- Completion: `WaitEvent(CRawEvent, 500)`.

Còn thiếu:
- Handle event thực tế (`CRawEvent`) lấy từ global `0x2bed0` sau `CRawResourceInit`.
- Cách signal event (codec CBR) — có thể chỉ cần wait sau start.
- Buffer format/align.

Bước tiếp theo: viết `craw_test` bật clock, cấu hình, start, wait event, đọc output size.

## 15. CRX header creation — đã decode

### MainHeader
- Hàm: `0xe0881514` (`CRawDirectCreateMainHeader`).
- Cấp **0x80 byte** cho header (`0xe0841882(0x3f, 0x80)`).
- Log `MainHeader[%d] %#x %#x`, `algsmgrCreateMainHeader %#x`, `CRawDirectCreateMainHeader %d`.
- Output: con trỏ header + size qua `out[0]`, `out[1]` (`r8`).
- Builder thực tế: `0xe088d6d4`.

### SubHeader
- Hàm: `0xe08843fa` (cùng vùng `algsmgrCreateSubHeader`).
- Cấp **0x600 byte** (`0xe086b954(0x600)`).
- Log `algsmgrCreateSubHeader %#x`; nếu builder trả 0 → log `CRawDirectCreateSubHeader Size=0`, free buffer, return 1.
- Builder thực tế: `0xe088d73a`.
- `AlgsMgrExec` log `ShiftAmount %d` @ `0xe08844c8`; `ShiftAmount` là tham số shift bit-depth khi tạo subheader.

### CRX header builder
- `0xe08d86b8` (thuộc `File::FcsCraw.c`):
  - nhận struct config (r2), output header (r3), image W/H, tile W/H.
  - ghi các field:
    - `header+0x00..0x06`: W/H/TileW/TileH (16-bit)
    - `header+0x08..0x1c`: các word từ config
    - `+0x38=9`, `+0x3a=0x10`, `+0x3c=9`, `+0x3e=0x80`
    - `+0x42`, `+0x43`: tile counts
    - `+0x1c8..0x1ca = 2`
    - `+0x1cc`, `+0x1ce`: image W/H
- Đây là header CRX/CR3; có thể dùng để đối chiếu với `LibRaw crx.cpp`.

## 16. Kết luận decode tĩnh

Đã decode được:
- entry point init/set/start/abort/terminate;
- MMIO/power/clock/status/error;
- completion event;
- **MainHeader 0x80 byte**, **SubHeader 0x600 byte**;
- builder CRX header và các field cơ bản.

Chưa decode:
- nội dung đầy đủ của 0x600 SubHeader (cần dump golden từ Canon);
- bảng hàm `AlgsEnc*` trong RAM;
- format bitstream wavelet.

Đây là mức tối đa có thể làm **không cần R8 thật/QEMU model**.

## 17. CRX header builder dispatch — decode thêm

### MainHeader builder
`CRawDirectCreateMainHeader` (`0xe0881514`) chọn builder theo byte `state+0x1bf`:

| Giá trị | Builder |
|---|---|
| `1` | `0xe08d1b9e` |
| `2` | `0xe08d2788` |

### SubHeader builder
`CRawDirectCreateSubHeader` (`0xe08843fa`) chọn:

| Giá trị | Builder |
|---|---|
| `1` | `0xe08d1ea0` |
| `2` | `0xe08d2bce` |

### Metadata builder `0xe088d794`
- Tính `out[0]`, `out[8]` từ `r2` với hằng `0x2710` (10000) — likely duration/timebase.
- `out[0x10] = 1001`.
- `out[0x14]` chọn theo `r5`:
  - `1` → `0x1d4c0` (120000)
  - `2` → `0x18704` (100100)
  - `3` → `0xea60` (60000)
  - `4` → `0xc382` (50000)
  - `5` → `0xbbb0` (48000)
  - `6` → `0xbb80` (48000)
- Các hằng này giống **time scale / duration** cho CRX; cần golden trace để xác nhận.

## 18. Ý nghĩa cho 4K/6K lossless

Đã decode được:
- header size + builder + dispatch mode;
- metadata layout sơ bộ.

Vẫn thiếu để encode:
- `AlgsEnc*` function table;
- buffer input layout (tile/stride);
- wavelet bitstream;
- proof.

Bước tiếp theo: decode `0xe08d1b9e`/`0xe08d1ea0` (mode 1) và `0xe08d2788`/`0xe08d2bce` (mode 2) để lấy field header đầy đủ.

## 19. MainHeader mode 1 — layout decode

Builder `0xe08d1b9e`:

| Offset header | Giá trị |
|---|---|
| `+0x00` | `0xFF` |
| `+0x01` | `0` |
| `+0x04` | `1` |
| `+0x05` | `0` |
| `+0x06..0x07` | `0` |
| `+0x08..0x0b` | BE32(state+0x130) |
| `+0x0c..0x0f` | BE32(state+0x134) |
| `+0x10..0x13` | BE32(state+0x138) |
| `+0x14..0x17` | BE32(state+0x13c) |
| `+0x18` | byte(state+0x140) |

- `state+0x130` là vùng metadata CRX (4 word).
- `state+0x14` là color count; code xử lý color table sau `+0x18` (chưa decode hết).
- Header 0x80 byte; phần còn lại chứa color table + padding.

## 20. SubHeader mode 1 — cấu trúc bước đầu

Builder `0xe08d1ea0`:
- Mỗi entry **0xc byte** (`0xe08d1f12: adds r0, #0xc`).
- `sl = 3 * byte(state+0x148) + 1` — số tile/entry.
- Gọi `0xe08d1df2` cho từng entry, tham số: base, index, `sb` (buffer descriptor), output.
- Entry chứa IBus/offset; cần decode `0xe08d1df2` để lấy layout đầy đủ.

## 21. Tiến độ cho 4K/6K lossless

Đã decode:
- MainHeader `0x80` + layout mode 1.
- SubHeader `0x600` + entry size `0xc`.
- Builder mode 1/2.
- Metadata/timebase sơ bộ.

Còn thiếu:
- `0xe08d1df2` entry layout;
- full color table;
- AlgsEnc table/buffer;
- proof.

Bước tiếp: decode `0xe08d1df2`, rồi `0xe08d2788`/`0xe08d2bce` (mode 2).

## 22. SubHeader entry 0xc byte — layout decode (`0xe08d1df2`)

Mỗi entry 12 byte:

| Offset | Giá trị |
|---|---|
| `+0x00` | `0xFF` |
| `+0x01` | `0x03` |
| `+0x02` | `0` |
| `+0x03` | `8` |
| `+0x04..0x07` | BE32(align8(buffer_offset + tile_offset)) |
| `+0x08` | bitfield: `[7:4]=tile_index`, `[3]=flag`, `[2:0]=byte>>5` |
| `+0x09` | bitfield: `[7:3]=byte`, `[2:0]=size>>16` |
| `+0x0a` | `(size >> 8) & 0xFF` |
| `+0x0b` | `size & 0xFF` |

Trong đó:
- `size = aligned_end - base` (byte length của tile).
- `buffer_offset` lấy từ `buffer_desc+4` tại index `ip`.
- `*out += 0xc`, `*total_size += size`.

Đây là **bảng tile offset/size** của CRX SubHeader; đủ để bắt đầu parse/ghi header nếu có dữ liệu nén.

## 23. Tiến độ

Đã decode:
- MainHeader 0x80 (mode 1 field layout).
- SubHeader 0x600, entry 0xc (offset/size).
- Builder mode 1/2.
- MMIO/power/event/entry point.

Còn thiếu:
- color table đầy đủ;
- mode 2 layout (`0xe08d2788`, `0xe08d2bce`);
- AlgsEnc table + buffer format;
- proof.

Bước tiếp: decode mode 2, rồi tìm buffer format từ `CRawEncSet`.

## 24. MainHeader mode 2 — layout (`0xe08d2788`)

| Offset | Giá trị |
|---|---|
| `+0x00` | `0xFF` |
| `+0x01` | `0x10` |
| `+0x04` | `2` |
| `+0x05` | `0` |
| `+0x06..0x07` | `0` |
| `+0x08..0x0b` | BE32(state+0x130) |
| `+0x0c..0x0f` | BE32(state+0x134) |
| `+0x10..0x13` | BE32(state+0x138) |
| `+0x14..0x17` | BE32(state+0x13c) |
| `+0x18` | byte(state+0x140) |

- Khác mode 1 chỉ ở header type/version (`0x10`/`2`).
- SubHeader mode 2 (`0xe08d2bce`): entry vẫn `0xc` byte; nếu `state+0x1c0 == 1` cộng thêm 8 byte/entry.
- `state+0x148` vẫn là tile count factor (`3*n+1`).

## 25. Tiến độ research 4K/6K

Đã decode:
- MainHeader mode 1/2 (0x80).
- SubHeader 0x600, entry 0xc.
- Header builder dispatch.
- MMIO/power/event.
- Entry point CRaw.

Còn thiếu:
- AlgsEnc function table + buffer descriptor.
- Wavelet bitstream.
- Proof.

Kết luận: header đã đủ để **parse**, chưa đủ để **encode**.

## 26. CORRECTIONS sau review (quan trọng)

Các mục trước có 4 lỗi đọc nhầm; sửa lại:

1. **`0xe08900b8`, `0xe08900e4`, `0xe0890534`, `0xe0890548` là địa chỉ STRING**, không phải địa chỉ hàm:
   - `"Sta AlgsEncGetIrqReg"`, `"Sta AlgsEncGetErrReg"`, `"EncAbort"`, `"Sta AlgsEncTerminate"`.
2. **`0xe088f922` là `CRawEncStart`, không phải `CRawEncSet`:**
   - Log bên trong là `EncSta Id%d`.
   - **`CRawEncSet` thực tế = `0xe088f66c`** (log `EncSet:Id%dT%dDup%dAddr0x%09llx` @ `0xe088f6d2`).
3. **`0x2bec4` không phải bảng hàm `AlgsEnc*`:**
   - `0x2bec4` là con trỏ tới **context toàn cục CRaw**; `[ctx+0x28]` là mảng channel, stride `0x1e8`.
   - `0x2bec8` là **log level** truyền vào `DryosDebugMsg(0x52, *0x2bec8, ...)`.
4. **Chưa có bằng chứng GIC IRQ hay không:**
   - Chưa tìm thấy `RegisterInterrupt`/IRQ number trong lát cắt đã disassemble.
   - `CRaw_SetEvent` có thể được gọi từ ISR, nhưng **chưa xác minh**; không nên kết luận "chỉ OS event" hoặc "có GIC IRQ".

### Hệ quả cho port
- API đúng để gọi: `CRawEncInit` (`0xe088f4bc`), `CRawEncSet` (`0xe088f66c`), `CRawEncStart` (`0xe088f922`).
- Cần dump `*0x2bec4` trên R8 thật để lấy context + channel table.
- Chưa đủ để encode; vẫn thiếu buffer/bitstream/proof.

## 27. Đối chiếu với LibRaw `crx.cpp` — xác nhận CRX format

Đã fetch LibRaw `src/decoders/crx.cpp` (Canon CR3 decoder). Header ROM khớp:

### `crxParseImageHeader` (CMP1)
| Offset | Field | ROM mode 1 | ROM mode 2 |
|---|---|---|---|
| `+4` | version | `1` → `0x100` | `2` → `0x200` |
| `+8` | f_width | BE32(state+0x130) | same |
| `+12` | f_height | BE32(state+0x134) | same |
| `+16` | tileWidth | BE32(state+0x138) | same |
| `+20` | tileHeight | BE32(state+0x13c) | same |
| `+24` | nBits | byte(state+0x140) | same |
| `+25` | nPlanes/cfaLayout | — | — |
| `+26` | encType/imageLevels | — | — |
| `+28` | mdatHdrSize | — | — |

→ Mode 1 = CRX **version 0x100**; mode 2 = **version 0x200**.

### SubHeader entry
ROM entry `FF 03 00 08` = `hdrSign=0xFF03`, `hdrSize=8`, `+4` subbandSize.
LibRaw check:
```c
if ((hdrSign != 0xFF03 || hdrSize != 8) &&
    (hdrSign != 0xFF13 || hdrSize != 16)) return -1;
```
→ Khớp hoàn toàn.

### Các header khác trong mdat
- Tile: `FF01 0008` hoặc `FF11` (8/16).
- Component: `FF02`/`FF12`, size 8.
- Subband: `FF03`/`FF13`.

**Kết luận:** Format bitstream CRX đã có decoder tham chiếu LibRaw; không cần RE wavelet. Encoder chỉ cần tạo đúng:
1. CMP1 header (0x80).
2. mdat header (tile/comp/subband).
3. bitstream wavelet.

Đây là bước tiến lớn: **header/bitstream format không còn là ẩn số**; còn thiếu buffer contract + proof.

---

## 28. Verified function map (disassembly 2026-12-10, corrects §1)

The names in §1 were guesses. Direct disassembly of `0xE0882000..0xE0891000` plus the
log-string cross references gives this authoritative map (each entry proven by the
literal address of its own log format string):

| Địa chỉ | Tên | Log string chứng minh | Signature suy ra |
|---|---|---|---|
| **`0xE088F4BC`** | **`EncIni`** | `EncIni:Id%dF%d/%dT%d/%d` @ `0xE088F9B4` (ref from `0xE088F5CC`) | `int EncIni(int id, struct enc_cfg *cfg)` |
| **`0xE088F66C`** | **`EncSet`** | `EncSet:Id%dT%dDup%dAddr0x%09llx` @ `0xE088F9E8` (ref from `0xE088F6D2`) | `int EncSet(int id, struct enc_set *p)` |
| **`0xE088F922`** | **`EncSta`** | `EncSta Id%d` @ `0xE088FA40` (ref from `0xE088F96A`) | `int EncSta(int id, void *out, void *ctx)` |

Callers (proven by BL decoding):

| Caller | Calls | Note |
|---|---|---|
| `0xE0882934` | `EncIni(id = *(u8*)(obj+0x1C), cfg_on_stack)` | builds `cfg` at `sp+24` (104 bytes) from the outer object |
| `0xE0882B5E` | `EncSet(id = *(u8*)(obj+0x1C), params_on_stack)` | params built by `0xE088223E` into `sp` (40 bytes) |
| `0xE08841C8` | `EncSta(id = *(u8*)(obj+0x1C), ctx+0x38, obj)` | after `blx` of the per-id ready callback |

**`*(u8*)(obj + 0x1C)` is the encoder id** used by all three.

## 29. Struct offset map — VERIFIED by scanning every `[r4, #n]` access

Done by disassembling each function separately and collecting every base-register
offset (2026-12-10). Offsets that appear only inside interleaved `.word` data were
discarded; each entry below is a real load/store instruction inside the function body.


> **Naming conflict with section 26.2 (unresolved).** Section 26.2 named
> `0xE088F922` **`CRawEncStart`** because its log string is `EncSta Id%d`. The body
> read here does **not** start hardware: it copies `ctx+0x1C4` into `out[0]`,
> copies up to `ctx+0x1C4` 64-bit IBus entries into `out[1]`-relative slots, and
> returns `out[2] = ctx+0x28`. That is a **descriptor/gather-list builder or status
> snapshot**. The real hardware kick is the callback at `record(id)+0x18C`
> (section 32.2). Keep both readings in mind until a hardware dump settles which
> caller triggers a frame.

### 29.1 `EncIni @0xE088F4BC` — config struct (`r1` -> `r4`)

| Offset | Access | Function |
|---|---|---|
| `+0x08` | `ldr` | `cmp #0x2C`; must be `< 44` |
| `+0x0C` | `ldr` | `cmp #0x2C`; must be `< 44` |
| `+0x10` | `ldrb` | `cmp #8` then `cmp #0xE` → **bit depth 8..14** |
| `+0x14` | `ldrd` (u64) | passed to the `EncIni` log varargs |
| `+0x18` | `ldr` | `cmp #4`; must be **`>= 4`** |
| `+0x2C` | `ldr` | `cmp #3` when `+0x34 == 0x13` → DWT / transform mode |
| `+0x34` | `ldr` | `cmp #0x13` → codec profile `19` |
| `+0x38` | `ldr` | `cmp #0x10` → must be `16` |
| `+0x50` | `ldr` | `cmp #1` → must be `1` |

⇒ **minimum size 0x54 (84 B)**; the only caller allocates **104 B** (`sub sp,#128` then
`add r3, sp, #24`), which is consistent.

### 29.2 `EncSet @0xE088F66C` — params struct (`r1` -> `r4`)

| Offset | Access | Meaning |
|---|---|---|
| `+0x00` | `ldrb` | log field `T` |
| `+0x02` | `ldrh` | log field `Dup` |
| `+0x04, +0x06, +0x08` | `ldrh` | presence flags (each `!= 0` → 1 written to `sp+0x78..0x7B`) |
| `+0x0A` | `ldrh` | **width** (`-> sp+0x3C`) |
| `+0x0C` | `ldrh` | **height** (`-> sp+0x3E`) |
| `+0x0E, +0x10, +0x12, +0x14, +0x16` | `ldrh` | 5 × stride/offset (`-> core+0x06..0x0E`) |
| `+0x18` | `ldrd` (u64) | **IBus source/dest address** (`-> sp+0x30`) |
| `+0x20` | `ldr` | log field `Dup` |

⇒ **size 0x24 (36 B)** minimum; the caller allocates **40 B**, consistent. `EncSet` does
**not** touch `+0x30/+0x34/+0x38/+0x50` — those belong to `EncIni`'s config (section 19.1).

## 30. Encoder object core layout (per id, `record(id)` at `table + id*488`)

`EncSet` receives the core object in `r6 = table + id*488` and writes:

| Core offset | Written value |
|---|---|
| `+0x06..+0x0E` | u16 stride/offset fields from `params+0x0E..+0x16` |
| `+0x130..+0x1A0` | per-tile parameter block (`+0x1A8 + 4*k` = per-tile flag array) |
| `+0x198` | completion status word (`EncSta` reads `+0x198+1 == 0` → busy) |
| `+0x1B8` | "has pending work" flag (from `sp+0x7A/0x7B`) |
| `+0x1B9` | "has pending work 2" flag (from `sp+0x78/0x79`) |
| `+0x1BA` | tile count |
| `+0x1BB` | tile-size shift |
| `+0x1BC` | tile width |
| `+0x1BF` | **codec mode: 1 = codec A, 2 = codec B** |
| `+0x1C0` | flag (used to gate the `+0x19C` size formula) |
| `+0x1C4` | buffer end / size (`EncSta` uses it) |
| `+0x19C` | u16 computed output-size/stride word |

## 31. Probe added (2026-12-10)

`ogprobe.mo` → `CRX RAM probe` now additionally dumps, read-only and safe in LiveView:

- **every word of the global struct `*(0x2BEC4)` (`+0x00..+0x40`)** — this is where the
  `AlgsEnc*` function table pointers live (analysis §7: can't be read statically);
- **`CRawEvent` handle `*(0x2BED0)`** and `*(0x2BEC8)`;
- **the CRaw hardware MMIO block** `0xD2720000/08/0C`, `0xD2721000/04/08/0C/10/14/18/1C`,
  `0xD2721064` — power/clock/status/error, per §9 and §11.

Workflow to collect golden data: enter **still photo LiveView**, press the probe, then take
one **still photo** (which runs the real CRX encode) and press the probe again — the two logs
show the idle vs. active global struct, event handle and MMIO state.

---

## 32. Phase 2 — the encode trigger and the completion event (disassembly 2026-12-10)

The functions from §1/§18 were mis-assigned to `AlgsEnc*`. The real control flow is below;
every address is a literal used by the code.

### 32.1 `0xE088FD2E` is **NOT** `AlgsEncStart` — it is the descriptor builder

```asm
0xE088FD2E  push {r4,r5,r6,r7,r8,lr}
            rsb  r1, r1, r1, lsl #3        ; r1 = 7*r1
            ldr  r3, [r0, #0x18]           ; base pointer array
            ldr  r6, [r0, #0x1C4]          ; count
            add  r4, r3, r1, lsl #3
            ldr  r5, [r4, #4]
            str  r6, [r2, #0]              ; out[0] = count / size
            ldr  r1, [r3, r1, lsl #3]
            str  r1, [r2, #4]              ; out[1] = base for this index
            ldr  r3, [r0, #0x28]
            str  r3, [r2, #8]              ; out[2] = word
            ...
            ; loop count times: copy 64-bit IBus addr from [src + i*16],
            ; then out[i] = align8(size)
```

Signature: `void enc_build_descr(void *core, int index, uint32_t out[3])`.
It fills a **gather/scatter descriptor list** of 64-bit IBus addresses plus their 8-byte
aligned sizes — i.e. exactly the layout the CRaw hardware needs for one frame.

### 32.2 The real hardware start is a **callback pointer**, `core + 0x18C`

At `0xE088FFDE..0xE0890022`:

```asm
0xE088FFDE  bl   0xE088FD2E                   ; build descriptors
0xE089000C  ldrb r0, [r4, #0x1BB]
0xE0890012  ldr  r5, [r4, #0x18C]             ; ★ callback
0xE0890016  ldrb r2, [r4, #0x1BA]             ; tile count
0xE089001A  adds r0, r0, #1
0xE089001C  uxtb r1, r0
0xE089001E  ldr  r0, [r6, #0]                 ; global
0xE0890020  ldrb r0, [r0, #24]                ; ★ id
0xE0890022  blx  r5                           ; ★ START(id, n, tiles, desc)
```

So **`*(u32 *)(record(id) + 0x18C)` is the per-id "start" entry point** provided by the
AlgsMgr layer at runtime. It is the only correct way to start the encoder; there is no
static `AlgsEncStart` to call.

### 32.3 `0xE089BD48` — per-tile configuration into the codec firmware

```asm
0xE088FEB0  ldrb r3, [r4, #0x148]
0xE088FEB2  ldrb r2, [r4, #0x15C]
0xE088FEB6  ldrb r1, [r4, #0x1BC]
0xE088FEDA  ldr  r0, [r4, #0x18]
0xE088FEDC  ldrb r2, [r4, #0x1BF]             ; codec mode 1/2
0xE088FEE2  bl   0xE089BD48
```
`r0 = tile data ptr`, `r1 = tile width`, `r2 = 0x74 + (tile_shift << 7)` entry,
`r3`/`[sp]` = `+0x148`, `[sp+4] = +0x1BC`, `[sp+8] = +0x148` again, `[sp+12] = ctx`,
`[sp]` = `+0x15C`. Return value `1`/`2`/`0` selects the per-tile slot value written back
at `0xE088FF28`, i.e. **1 = usable, 2 = usable (variant), 0 = unusable**.

### 32.4 Completion: OS event id `0x400`, timeout 500 ms, **asserts on timeout**

At `0xE0890186..0xE089019A`:

```asm
0xE0890186  mov.w r0, #0x20000000
0xE089018A  bl    0xE05E1334
0xE089018E  mov.w r0, #0x400            ; ★ event id
0xE0890192  bl    0xE08908E0            ; ★ CRaw_WaitEvent(id)
0xE0890196  ldmia.w sp!, {r4,lr}
0xE089019A  b.w   0xE089B5E4
```

`0xE08908E0` (`CRaw_WaitEvent`) is:

```c
void CRaw_WaitEvent(uint32_t id)          // 0xE08908E0
{
    void *ev = *(uint32_t *)0x0002BED0;   // CRawEvent handle
    if (WaitEvent(ev, id, 500) & 1)       // r1 = id, r2 = 500 ms
        ASSERT("CRaw WaitEvent Timeout");  // 0xE086C690
    ClearEvent(ev, id);                    // 0xE086BDB4
}
```

**Consequence for our probe:** the completion wait is `CRaw_WaitEvent(0x400)` and it
**hard-asserts after 500 ms**. Any real one-frame encode test must therefore be preceded
by a validated dry run, and must never be started while the camera is in a state where
the block cannot finish in 500 ms.

### 32.5 Status / IRQ / error registers (`0xE089BE28`, `0xE089BE84`, `0xE089BECC`)

`0xE088FE12` calls `0xE089BE28(ctx->[0x18] + 24)` and then treats the result as:

| Bits tested | Address | Meaning |
|---|---|---|
| `bit 2` (`lsls #29`) | `0xE088FE2E` | if set **and** `*global == 0`, `blx *global` → IRQ ack hook |
| `bit 1` (`bic #4` then `lsls #30`) | `0xE088FE44` | if set, `blx record+0x184` → per-id error handler |
| low bits | `0xE088FE3A` | OR'd into `record+0x1BD` "live flags" byte |

Confirms §9/§11: the CRaw hardware base is **`0xD2721000`**, clock gate **`0xD2720008`**.

## 33. Data needed from hardware before the first real encode

The dry-run probe logs all of it. Concretely we need, from a **still-photo** LiveView
session (Canon's own CRX path active):

1. `*(0x2BEC4)` global struct words `+0x00..+0x40` — this is where the AlgsMgr function
   table lives (§7: not statically readable).
2. `record(id) + 0x18C` for an id with mode 1 — the **start callback address**; if it
   resolves to executable RAM/ROM, a real encode is possible from ML.
3. `record(id) + 0x1C4` (count), `+0x1BA` (tiles), `+0x1BC` (tile width), `+0x1BB`
   (tile shift), `+0x19C` (stride word) — the geometry the descriptor builder uses.
4. CRaw MMIO snapshot `0xD2721000/08/1C` — proves the block is powered and error-free
   outside a capture, which tells us whether we must run the power sequence ourselves.
5. `*(0x2BED0)` (CRawEvent) non-zero — proves the event exists so `CRaw_WaitEvent(0x400)`
   cannot assert spuriously.

---

## 34. SubHeader mode-1 builder `0xE08D1EA0` — verified structure (partial)

Reached from the dispatch at `0xE088D73A` when `record(id)+0x1BF == 1`. Registry argument:
`r0 = id`, `r1 = buffer`, `r2 = arg2`, and stack arguments at `sp+0x28..0x30`.

### 34.1 What it reads from the record (`r5 = table + id*488`)

| Record offset | Use |
|---|---|
| `+0x04` (u8) | **outer loop bound** — compared with the outer counter at `0xE08D201E` |
| `+0x10` (u64) | accumulator added into the sub-header length (`0xE08D1EF8`) |
| `+0x148` (u8) | `sl = ((v * 3) + 1) & 0xFF` → **inner loop bound** per outer step (`0xE08D1EDA`) |
| `+0x1BA` (u8) | total tile count, checked after the loops (`0xE08D2034`) |
| `+0x1BC` (u8) | **inner loop bound** for the per-tile pass (`0xE08D1FB8`) |

### 34.2 Header block it writes last (`0xE08D1FC0..0xE08D2012`)

With `r6` = accumulated data length and `r3 = base + r8`:

| Byte | Value |
|---|---|
| `+0` | `0xFF` |
| `+1` | `0x01`  → `0xFF01` = **tile marker** (LibRaw `crx.cpp`: tile `FF01`, 8-byte or 16-byte variant) |
| `+2..+3` | big-endian `(size + 8)` where `size = 0xE08D253A(...)` (`0xE08D1FFC`) |
| `+4..+7` | big-endian `r6` (accumulated payload length) |
| `+8..+9` | big-endian `r3` (length so far) |
| `+10` | `(old & 0x80)` after `bic #0x7F` — preserves the top bit only |
| `+11` | `0` |

⇒ Confirms section 27: mode 1 emits `FF01` tile headers, and the subband entries inside are
produced by `0xE08D1DF2` (analysed in section 22).

### 34.3 Kết luận phạm vi

SubHeader **không cần** dựng lại bằng tay: đúng đường của Canon là gọi builder
`0xE088D73A` (mode 1 → `0xE08D1EA0`, mode 2 → `0xE08D2BCE`) như `CRawDirectCreateSubHeader`
(`0xE08843FA`) vẫn làm, nó tự malloc `0x600` byte và tự điền. Việc decode ở trên chỉ để
**đọc/kiểm tra** sub-header khi debug bitstream, không phải để tự sinh.

---

## 35. Bằng chứng CRX thật từ file `.CR3` của R8 (không cần máy ảnh)

Mẫu: `MagicLatern/card_backup/DCIM/100CANON/IMG_5423.CR3` (24.24 MB, `ftyp` = `crx `).
Cấu trúc ISO-BMFF: `moov` (chứa `uuid 85c0b687…` = metadata Canon + 4 `trak`) →
`uuid eaf42b5e…` (320 296 B) → `uuid` 65 560 B → `free` → **`mdat` @0x6C5F0, payload 0x6C600,
kích thước 23 797 410 B**.

Trong `mdat`: một **preview JPEG** (`FFD8…FFD9` @0x6C600 → EOI @0x234B13, ~1.8 MB), sau đó
vùng đệm/CRX.

### 35.1 Chuỗi header CRX quan sát được (byte-exact)

Tại `0x234C00`, chuỗi marker khớp **đúng** danh sách của LibRaw `crx.cpp` (§27):

```
@0x234C00  FF01 hdrSize=8  BE32=0x00134980 (1 264 000)   <- tile
@0x234C0C  FF02 hdrSize=8  BE32=0x00048278 (  295 544)   <- component
@0x234C18  FF03 hdrSize=8  BE32=0x00048278 (  295 544)   <- subband
@0x234C24  FF02 hdrSize=8  BE32=0x00052B08 (  338 696)
...
```

Mỗi header **12 byte** = `sig(2) + hdrSize(2) + BE32(4) + params(4)`, và header kế tiếp nằm
đúng `+12` khi `hdrSize == 8`. Đây chính là chuỗi mà builder mode 1 sinh ra (§34.2 ghi
`buf[0]=0xFF, buf[1]=0x01` rồi `buf[2..3] = BE(size+8)`), tức **format đã được xác nhận
hai chiều**: ROM builder ↔ file thật của R8.

### 35.2 Ý nghĩa cho Bước 3
Một frame CRX hoàn chỉnh = **CMP1 main header (`0x80`)** + **tile header `FF01`** + chuỗi
`FF02/FF03` + **payload wavelet**. `craw_rec.mo` đã có đúng chỗ để mang nguyên khối này
trong `VIDF` (xem `craw_frame_source()`), nên không cần biết định dạng wavelet để đóng gói:
chỉ cần chép nguyên unit mà encoder trả về.

### 35.3 Giới hạn của hướng này
Không tìm thấy CMP1 main header theo pattern `version∈{0x100,0x200}` + `6000×4000` trong
`mdat` — Canon có thể đặt nó ở offset không căn 4 hoặc mã hoá khác. Vì vậy **không kết luận**
được layout CMP1 từ file; muốn chốt phải có dump RAM lúc Canon đang encode (Bước 2).

---

## 36. CHỨNG MINH KHẢ THI: ctx CRaw do **caller cấp buffer**, không phải Canon giữ riêng

Đây là mắt xích quyết định cho câu hỏi "gọi được CRX từ Movie LiveView không". Kết quả
disassembly mới (2026-12-10) **gỡ bỏ rủi ro lớn nhất**.

### 36.1 `*(0x2BEC4)` được gán từ buffer của CALLER

Hàm tạo ctx `CRawCreate @0xE088D498(flags /*r0*/, param /*r1*/)`:

```asm
0xE088D4E6  ldr  r0, [r4, #4]        ; r0 = param->buf  (con trỏ buffer do caller truyền)
0xE088D4EA  adds r0, #31
0xE088D4EC  bic.w r0, r0, #31        ; r0 = align32(param->buf)
0xE088D4F4  str  r0, [r6, #0]        ; ★ *(0x2BEC4) = align32(param->buf)   (r6 = &0x2BEC4)
0xE088D4F0  add.w r1, r0, #99
0xE088D4F6  bic.w r1, r1, #31
0xE088D4FA  str  r1, [r0, #20]       ; ctx[0x14] = align32(buf+99)
0xE088D4FC  str  r1, [r0, #40]       ; ctx[0x28] = align32(buf+99)  <- bảng channel (stride 488)
0xE088D502  bl   0xE088D3B0          ; điền nốt ctx
```

⇒ **Canon không malloc ctx này.** Nó là vùng RAM do **người gọi** đưa vào qua `param+0x04`.
Nên ML **tự cấp buffer được** (đặt trên DRAM3 WorkMem, IBus) và tự dựng ctx.

### 36.2 Hợp đồng đầy đủ của `param` (tối thiểu 0x24 byte)

Suy ra từ `0xE088D498` + `CRawFillCtx @0xE088D3B0`:

| Offset | Size | Ý nghĩa | Ghi vào ctx |
|---|---|---|---|
| `+0x00` | u32 | word khởi tạo | `ctx[0x00]` |
| `+0x04` | u32 | **buffer ptr low** (IBus) | `ctx[0x08]` |
| `+0x08` | u32 | buffer ptr high | `ctx[0x0C]` |
| `+0x0C` | u8 | **max channel id** | `ctx[26]` ← chính là `max_id` mà `EncIni`/`EncSet` dùng |
| `+0x10` | 20 B | config block | `ctx[0x30..0x43]` (`memcpy`, `0xE086C57C`) |

`0xE088D3B0(ctx, param, r2)` còn đặt: `ctx[0x10] = ctx`, `ctx[0x28] = align32(buf+99)`,
`ctx[0x1C] = r2`.

### 36.3 `CRawResourceInit` tự tạo event/semaphore/mutex

`0xE0890828` ghi thẳng vào khối `0x2BED0`: `[+0]=CreateOSEvent(...)`, `[+4]=CreateOSSemaphore`,
`[+8]=CreateOSMutex`. ⇒ Nếu Movie LiveView chưa có CRawEvent, **ta gọi hàm này là có**,
không cần Canon.

### 36.4 Completion dùng HAI event bit: `0x20` và `0x400`

- `0xE088D3E2` (kết thúc đường encode qua `CRawCreate`) → `movs r0,#32` rồi
  `b.w CRaw_WaitEvent` = **`CRaw_WaitEvent(0x20)`**.
- `0xE0890186..0xE0890192` → `mov.w r0,#0x400` = **`CRaw_WaitEvent(0x400)`**.
Cả hai là bit trên **cùng một** event object do `CRawResourceInit` tạo; `CRaw_WaitEvent`
`ClearEvent` sau mỗi lần nên không xung đột.

### 36.5 Có sẵn trong Movie LiveView chưa? — bằng chứng nghiêng về "CHƯA"

| Kiểm tra | Kết quả |
|---|---|
| Toàn bộ 20 literal ref `0x0002BEC4` trong ROM | **đều nằm trong module CRaw** (`0xE088D000..0xE089B000`, `0xE08D1xxx..0xE08D3xxx`) |
| Literal ref `0x0002BED0` (CRawEvent) | **đúng 1 chỗ** (`0xE0890954`, trong `CRaw_WaitEvent`) |
| Hàm khởi tạo CRaw (`0xE088D418` → `CRawResourceInit`) có mấy caller? | **1** (`0xE088273C`), và nó chỉ được gọi từ `AlgsMgr init @0xE05E2220` |
| `AlgsMgr init` có caller trực tiếp? | **0** → là method gọi qua bảng lớp, chỉ dùng cho đường **ảnh tĩnh** |
| Code vùng movie (`0xE05F0000..0xE0620000`) có gọi AlgsMgr (`0xE05E2xxx`)? | **0 lần**. Chỉ gọi vài helper CRaw nhỏ (`0xE089AB48`, `0xE089ACAC`, `0xE089AAFE`, `0xE089ACAC`) — đều là accessor bảng trạng thái, không phải đường encode |

⇒ **Không có bằng chứng tĩnh nào cho thấy ctx CRaw tồn tại ở Movie LiveView.** Nhiều khả
năng phải tự chạy `CRawCreate` + `CRawResourceInit`.

### 36.6 Kết luận khả thi (cập nhật)

| Câu hỏi | Trả lời | Cơ sở |
|---|---|---|
| Có **API gọi được** từ ML không? | **CÓ** | 5 hàm địa chỉ cố định, gọi trực tiếp bằng con trỏ hàm: `0xE088D498` (create), `0xE0890828` (resources), `0xE088F4BC` (EncIni), `0xE088F66C` (EncSet), `0xE088F922` (EncSta) |
| Có bị Canon "khoá" ctx không? | **KHÔNG** | `*(0x2BEC4)` lấy từ buffer của caller (§36.1) |
| Có cần quyền riêng/tài liệu không? | **KHÔNG** | toàn bộ là C function trong ROM, không vtable |
| Rủi ro còn lại | **Thấp, đã cụ thể hoá** | (a) kích thước/align buffer cho `ctx[0x28]` (align32(buf+99) phải đủ chỗ cho `max_id` × 488 B); (b) `param+0x0C`/`+0x10..0x23` phải đúng giá trị Canon đặt (lấy từ dump RAM 1 lần); (c) assert 500 ms nếu hardware không báo xong |

**Kết luận:** khả thi **cao** và không còn phụ thuộc vào việc Canon đã init sẵn hay chưa —
nhưng vẫn cần **1 dump RAM lúc Canon encode ảnh tĩnh** để lấy đúng `param+0x10..0x23`
(20 byte config) và kích thước buffer. Đó chính xác là việc `CRX probe` đang chờ.

---

## 37. Nơi `param` thực sự sống: **`obj + 0xF0`**, và selector `4097 / 8192`

`CRawCreate` chỉ được gọi từ một wrapper duy nhất — `0xE088279E(obj /*r0*/, mode /*r1*/)`:

```asm
0xE08827A4  cmp  r1, #16
0xE08827A8  mov.w r7, #0x2000          ; 8192
0xE08827AE  movw r5, #0x1001           ; 4097   (khi mode < 16)
0xE08827BA  mov  r5, r7                ; 8192   (khi mode >= 16)
0xE08827BC  str  r0, [r4, #0x110]      ; obj[0x110] = (mode<16) ? 0 : 1
0xE08827C0  ldr  r3, [r4, #0x30]       ; obj[0x30] = selector đã cache
0xE08827C2  cmp  r3, r5
0xE08827C4  beq  skip                  ; đã đúng config -> khỏi tạo lại
0xE08827D4  add.w r0, r4, #0xF0        ; ★ r8 = param = obj + 0xF0
0xE08827DA  cmp  r1, r7
0xE08827E2  bl   0xE088D498            ; CRawCreate(0,    param)   khi obj[0x30] == 8192
0xE08827EA  bl   0xE088D498            ; CRawCreate(r5,   param)   luôn gọi sau đó
0xE08827F0  str  r5, [r4, #0x30]       ; cache selector
0xE08827F2  loop i=0..29: obj[0x1A8+4i]=0; obj[0x2C4+8i]=0
```

### 37.1 Hệ quả (rất quan trọng cho việc tự mang-up)

| Sự thật | Ý nghĩa |
|---|---|
| `param = obj + 0xF0` với `obj` **do caller cấp** | Ta tự cấp `obj` được; `param` chỉ là 0x24 byte nằm trong đó |
| `obj` cần **ít nhất `0x2C4 + 8*30 = 0x3B4`** byte (vòng lặp zero tới `obj[0x2C4+8*29]`) | vùng object ~**948 byte** (làm tròn 1024) |
| selector chỉ là `4097` (`0x1001`, mode<16) hoặc `8192` (`0x2000`, mode>=16) | **không phải kích thước buffer** — chỉ là "cấu hình encoder đã chọn"; đặt `obj[0x30]=0` để buộc khởi tạo |
| `param+0x04` (u64 buffer ptr) nằm ở `obj+0xF4` | đây là **buffer ctx** ta phải cấp: cần `align32(buf+99) + (max_id+1)*488` byte |
| `param+0x0C` (u8 max_id) ở `obj+0xFC` | số channel; `EncIni`/`EncSet` dùng `ctx[26]` làm giới hạn id |
| `param+0x10..0x23` (20 B config) ở `obj+0x100..0x113` | **giá trị duy nhất còn phải lấy từ dump RAM lúc Canon encode ảnh tĩnh** |

### 37.2 Trình tự bring-up tối thiểu (đã có đủ địa chỉ)

```c
obj = calloc_aligned(1024);                 // đặt trong ML heap (CPU), nội dung 0
ctxbuf = exmem_dram3_alloc(64*1024);        // IBus, align 32
*(u32*)(obj+0xF4) = ctxbuf_lo;              // buffer ptr (u64 tại obj+0xF4)
*(u32*)(obj+0xF8) = ctxbuf_hi;
*(u8 *)(obj+0xFC) = max_id;                 // 3..? lấy từ bảng channel của Canon
*(u8 *)(obj+0x100..0x113) = <20B config>;   // ← lấy từ dump
*(u32*)(obj+0x30) = 0;                      // buộc CRawCreate chạy
CRawCreate_wrapper(0xE088279E)(obj, 0);     // -> CRawCreate + CRawFillCtx
CRawResourceInit(0xE0890828)();             // tạo CRawEvent/Sem/Mutex tại 0x2BED0
// sau đó: EncIni(0xE088F4BC) / EncSet(0xE088F66C) / start cb / CRaw_WaitEvent(0x20|0x400)
```

Liệt kê trên là **toàn bộ** những gì còn thiếu để nén được frame đầu tiên — không còn mắt
xích ẩn nào khác trong chuỗi này.

---

## 38. KẾT QUẢ ĐO THẬT: dựng object tổng hợp **assert ngay** — chiến lược phải đổi sang "tái dùng ctx của Canon"

### 38.1 Thí nghiệm (QEMU, 2026-12-10)

`craw_rec.mo` gọi đúng chuỗi §37.2 với object 1 KB zeroed, `ctxbuf` 32 KB, `maxid=3`:

```
CRAWREC.LOG:
  craw_rec v3 init: begin
  bringup hook: entered
  bringup: obj=... ctxbuf=0x1d7d7c0 maxid=3 -> calling wrapper
```
rồi dừng. QEMU:
```
[r8] ASSERT3: line=256
  msg ='0'
  file='CRaw/AHD/CRaw.c'
```

⇒ Gọi `0xE088279E(obj, 0)` với **object tổng hợp** → **`CRaw.c:256 ASSERT(msg='0')`**.
Kết luận: **không thể tự dựng object CRaw bằng buffer zeroed.** Object thật là một instance
lớp AlgsMgr đã được cấu trúc hoá; thiếu field nào đó (chưa xác định) là assert.

### 38.2 Chiến lược đúng: **để Canon dựng ctx, rồi tái dùng `*(0x2BEC4)`**

`craw_rec.arm = 2` (mode an toàn, đã cài & test):
- **Không** gọi `CRawCreate`.
- Chỉ đọc `*(0x2BEC4)`; nếu khác 0 thì báo `ctx`, `ctx[0x28]` (bảng channel), `ctx[26]` (maxid),
  `*(0x2BED0)` (event).
- QEMU hiện trả `rc=-4 mode2: no ctx (Canon has not built it yet)` — đúng như dự đoán §36.5.

⇒ Quy trình đề xuất trên máy thật: **chụp 1 ảnh tĩnh (Canon tự init CRaw) → chuyển sang
Movie LiveView → `craw_rec.arm=2` đọc ctx**. Nếu ctx còn sống sau khi đổi mode thì toàn bộ
§37.2 phần "tạo ctx" **không cần làm nữa**, chỉ cần `EncIni`/`EncSet`/start cb/`WaitEvent`.

### 38.3 Hai bug ML phát hiện trong quá trình test (đã sửa)

| Triệu chứng | Nguyên nhân | Sửa |
|---|---|---|
| `craw_rec.cfg` bị bỏ qua hoàn toàn (`craw_rec.arm=2` không có tác dụng, `frames=5` vẫn ghi 24) | `MODULE_CONFIGS_START()/END()` để **rỗng** → `module->config == NULL` → `module_config_load()` return -1 ngay | liệt kê mọi `CONFIG_INT` bằng `MODULE_CONFIG(...)` |
| Log chỉ còn dòng cuối | `FIO_CreateFile` **truncate mỗi lần mở**; gọi lặp open/append thì sau lần đầu các write bị mất | gom vào buffer RAM, **mỗi lần flush ghi lại toàn bộ** (đúng kiểu `og_flush` của ogprobe) |

### 38.4 Trạng thái Bước 2 sau thí nghiệm này

| Câu hỏi | Trả lời |
|---|---|
| Tự dựng ctx được không? | **KHÔNG** (assert CRaw.c:256) — cần thêm hiểu biết object AlgsMgr |
| Tái dùng ctx Canon được không? | **Chưa biết** — phải đo trên máy: `*(0x2BEC4)` có khác 0 ở Movie LV không (mode 2 trả lời bằng 1 dòng log) |
| Còn phải làm gì | 1 lần chạy `CRX probe` + `CRAWBREC` mode 2 trên R8 để chốt hướng |

---

## 39. TÌM RA NGUYÊN NHÂN `CRaw.c:256` — và bước chặn tiếp theo (`KerRLock.c:205`)

### 39.1 Assert `CRaw.c:256` là kiểm tra **kích thước buffer**

Disassembly `0xE088D600..0xE088D630`:

```asm
0xE088D600  ldr  r1, [r4, #12]        ; param[0x0C] = max_id
0xE088D602  ldr  r2, [r0, #40]        ; r2 = ctx[0x28]  (bảng channel)
0xE088D604  add.w r3, r1, r1, lsl #1  ; 3*max_id
0xE088D608  rsb  r1, r3, r1, lsl #6   ; 61*max_id
0xE088D60C  add.w r1, r2, r1, lsl #3  ; r1 = ctx[0x28] + 488*max_id  = địa chỉ CUỐI
0xE088D610  str  r1, [r0, #20]        ; ctx[0x14] = địa chỉ cuối
0xE088D612  ldrd r0, r2, [r4, #4]     ; r0 = param[4] (base), r2 = param[8]
0xE088D616  adds r3, r0, r2           ; ★ r3 = base + param[8]
0xE088D618  cmp  r3, r1
0xE088D61A  bcs  0xE088D634           ; ok nếu base + param[8] >= cuối
0xE088D628  mov.w r2, #256            ; ★ line 256
0xE088D62C  add  r1, pc, #112         ; file 'CRaw/AHD/CRaw.c'
0xE088D630  bl   0xE086C690           ; ASSERT
```

⇒ **`param[0x04]` = địa chỉ base, `param[0x08]` = KÍCH THƯỚC buffer (byte)**, và điều kiện là
`base + size >= ctx[0x28] + 488 × max_id`. Trước đó ta để `param[0x08] = 0` nên assert nổ.

**Đã sửa trong `craw_rec.c`**: `obj+0xF8 = ctxkb*1024`. Sau khi sửa, **assert 256 biến mất** —
chứng minh chẩn đoán đúng.

### 39.2 Bước chặn mới: `SystemIF::KerRLock.c:205`

Sau khi qua 256, QEMU báo:

```
[r8] ASSERT4: lr=0xe083ecb5 line=205
  file='SystemIF::KerRLock.c'
```

⇒ Đường `CRawCreate`/`CRawResourceInit` **cần một kernel read-lock đang được giữ** (hoặc phải
chạy trong task Canon đúng chuẩn, không phải task module ML). Đây là yêu cầu **ngữ cảnh gọi**,
không phải dữ liệu — nghĩa là cách đúng là gọi từ trong một Canon task/lock, hoặc tái dùng ctx
mà Canon đã dựng (mode 2).

### 39.3 Tổng kết chuỗi chặn (đo được, không suy đoán)

| Bước | Kết quả đo |
|---|---|
| Gọi wrapper với object zeroed, `param[8]=0` | ❌ `ASSERT CRaw.c:256` |
| Sửa `param[8] = size` | ✅ **qua 256** |
| Bước kế tiếp | ❌ `ASSERT SystemIF::KerRLock.c:205` → cần kernel lock/task Canon |
| Mode 2 (tái dùng ctx Canon) | ✅ an toàn, chạy được, báo `no ctx` khi Canon chưa init |

⇒ Hướng còn lại rõ ràng: (a) gọi trong ngữ cảnh có kernel lock, hoặc (b) mode 2 sau khi Canon
đã dựng ctx. Cả hai đều **đã có code sẵn** trong `craw_rec.mo`.

---

## 40. Kernel-lock handle `*(0x2BED8)` — và chuỗi precondition khi tự bring-up

### 40.1 `KerRLock.c:205` là vì `*(0x2BED8) == 0`

Hai helper Dengen của CRaw đều mở lock y hệt nhau:

```asm
0xE089B4B6  ldr  r4, [pc, #844]   ; r4 = &0x0002BED8
0xE089B4BC  ldr  r0, [r4, #0]     ; r0 = *(0x2BED8) = KERNEL LOCK handle
0xE089B4BE  bl   0xE083EC78       ; KerRLock_lock(handle, 0)
```
(`0xE089B530` bản thứ hai giống hệt.)

`KerRLock_lock @0xE083EC78` assert khi **`r4 == 0` hoặc `r4` lẻ** (`0xE083ECAA..0xE083ECB4`,
line = 205). Vì ta chưa tạo resource nên `*(0x2BED8)` = 0 → assert.

### 40.2 `CRawResourceInit` chính là bên tạo lock handle đó

`0xE0890828` ghi ba OS object vào khối `0x2BED0`:

| Global | Nội dung | Caller |
|---|---|---|
| `0x2BED0` | `CreateOSEvent("CRawEvent")` (`0xE089082E`) | `CRaw_WaitEvent` |
| `0x2BED4` | `0xE086C2E8(...)` (`0xE0890858`) | semaphore |
| **`0x2BED8`** | **`0xE086B8A2("CRaw Lock")` (`0xE089087C`)** | **Dengen helpers gọi `KerRLock_lock`** |

⇒ **Phải gọi `CRawResourceInit` TRƯỚC wrapper tạo ctx.** Đã đổi thứ tự trong `craw_rec.c`.

### 40.3 Kết quả sau khi đổi thứ tự: `KerRLock` hết, lộ blocker kế tiếp

```
[r8] ASSERT4: lr=0xe0958c39 line=643
  msg =''
  file='Peripheral::DengenApi.c'
```

⇒ Chuỗi precondition khi tự bring-up ngoài task Canon:

| # | Chặn | Cách xử lý | Kết quả đo |
|---|---|---|---|
| 1 | `CRaw.c:256` | `param[0x08]` = **size** (không phải 0) | ✅ qua |
| 2 | `SystemIF::KerRLock.c:205` | gọi `CRawResourceInit` **trước** wrapper | ✅ qua |
| 3 | `Peripheral::DengenApi.c:643` | cần ngữ cảnh **power/Dengen của task Canon** | ❌ chưa xử lý |

### 40.4 Kết luận đo được (thay cho phỏng đoán)

Tự dựng CRaw từ đầu trong task module ML đòi **tái tạo cả ngữ cảnh task + power của Canon**
(Dengen), không chỉ vài field. Vì vậy đường đúng là:

- **Ưu tiên 1 — mode 2**: để Canon tự dựng ctx (chụp 1 ảnh tĩnh → nó chạy `AlgsMgr init` →
  `CRawCreate` → `CRawResourceInit`), rồi chỉ **tái dùng** `*(0x2BEC4)` và gọi
  `EncIni`/`EncSet`/start cb/`WaitEvent`.
- Ưu tiên 2 — chạy lời gọi bên trong task Canon (hook vào task/lock phù hợp) — chưa làm.

`craw_rec.arm` giữ **2** (mode an toàn) làm mặc định cho test.

---

## 41. HIỆU CHỈNH: bản đồ BL cũ có **dương tính giả** — đã sửa và xác nhận lại

### 41.1 Lỗi phương pháp

Bản đồ `bl_callers` dùng cho các mục §28–§40 quét ROM **từng 2 byte** và không nhảy qua
cặp halfword của lệnh BL. Hệ quả: **halfword thứ hai của một BL** (`xxxx 1111 xxxx xxxx`)
cũng khớp mẫu `0xF000/F800` và bị giải mã như một BL mới → sinh caller giả.

Bản đồ mới (dùng từ đây) **nhảy 4 byte sau mỗi BL**: 116 839 target (bản cũ: 144 217).
Các kết luận dưới đây đã tính lại bằng bản đồ đúng.

### 41.2 Kết quả ĐÚNG: code movie gọi CRaw ở **113 điểm** — nhưng chỉ là helper đổi endian/bộ nhớ

| Nhóm hàm CRaw được code movie gọi | Vai trò (disassembly) |
|---|---|
| `0xE089FB5C` (20 lần) | đọc 8 byte → ghép thành 2 word **big-endian** (byte swap) |
| `0xE089F8A4` (17 lần) | `rev` 32-bit + ghi ra: **đổi endian** khi đọc header |
| `0xE089F4C2 / F434 / F55E / F606 / F6AE / F7FC / F854 / F8A4 / F958 / FA38 / FA8A / FAC0 / FAE2 / FB1A / FB5C` | nhóm helper **byte-order / đọc-ghi metadata** |
| `0xE0887146 / 0xE0887BC4 / 0xE0887C68…CD0 / 0xE089AB48 / 0xE089AAFE / 0xE089AABE / 0xE089ACAC / 0xE089ADE2` | accessor bảng trạng thái nhỏ |

### 41.3 Sửa lại kết luận quan trọng

- ❌ **SAI** (nếu đọc theo bản đồ cũ): "code movie gọi hàm CRaw có dùng ctx `*(0x2BEC4)`" —
  đó là **dương tính giả**: `0xE088FED6` nằm giữa lệnh BL tại `0xE05F0D96`.
- ✅ **ĐÚNG**: hàm dùng ctx `*(0x2BEC4)` là `0xE088FE5E` — **0 caller trong toàn ROM**.
  Vậy đường encode dựa trên ctx **không được gọi từ code movie**.
- ✅ Code movie **không** gọi AlgsMgr (`0xE05E2xxx`): **0 điểm**.
- ✅ Chuỗi init CRaw `0xE088273C ← 0xE05E2222` chỉ từ **AlgsMgr init** (đường ảnh tĩnh).

⇒ Kết luận §36.5 **vẫn đứng vững và mạnh hơn**: **không có bằng chứng tĩnh nào cho thấy ctx
CRaw được khởi tạo ở Movie LiveView.** Điều này củng cố việc phải đo `*(0x2BEC4)` trên máy
thật trước khi chọn hướng (a) hay (b) của §40.4.

### 41.4 Ghi chú
Các mục §28–§40 vẫn đúng về **địa chỉ, offset, assert và thứ tự gọi** (chúng đến từ
disassembly trực tiếp, không phải từ bản đồ caller). Chỉ các **suy luận "ai gọi ai"** cần
đọc lại theo §41.

---

## 42. XÁC NHẬN (bản đồ caller đã sửa): ctx CRaw **chỉ** được tạo qua đường AlgsMgr (ảnh tĩnh)

### 42.1 Mọi đường dẫn tới `CRawCreate`

`*(0x2BEC4)` chỉ được gán trong `CRawCreate @0xE088D498` (§36.1). Wrapper duy nhất của nó là
`0xE088279E`, và **toàn bộ** caller của wrapper (bản đồ BL-aware, §41):

| Call site | Vùng | Đi lên tiếp |
|---|---|---|
| `0xE05E222A` | **AlgsMgr** (`0xE05E221C`) | 0 caller → **vtable method** |
| `0xE05E25D2` | **AlgsMgr** (`0xE05E25B6`) | `0xE05E2D1A` → 0 caller → vtable method |
| `0xE05E3A3E` | `0xE05E3A2C` | 0 caller → vtable method |
| `0xE05E3A90` | `0xE05E3A7A` | 0 caller → vtable method |
| `0xE088296A` | CRaw (`0xE0882946`) | `0xE05E2BBA` → 0 caller |
| `0xE0884F92` / `0xE0884FBA` | CRaw (`0xE0884DF0`) | `0xE05E34C2` → 0 caller |

⇒ **Tất cả đường tạo ctx đều nằm trong lớp AlgsMgr (encoder ảnh tĩnh) hoặc do nó gọi.**
Không có đường nào từ code movie (`0xE05F0000..0xE0620000`).

### 42.2 Hệ quả cuối cùng cho Bước 2

| Khẳng định | Trạng thái |
|---|---|
| Code movie **không** tạo ctx CRaw | ✅ chứng minh (mục 42.1) |
| Code movie **không** dùng hàm encode dựa trên ctx (`0xE088FE5E`, 0 caller) | ✅ chứng minh (§41.3) |
| Code movie có dùng helper endian/bộ nhớ của CRaw | ✅ 113 điểm (§41.2) |
| `*(0x2BEC4)` có sống ở Movie LV không | ❓ **chỉ đo được trên máy** |

### 42.3 Vì sao "chụp 1 ảnh tĩnh rồi sang Movie LV" là cách thử đúng

Vì ctx chỉ do AlgsMgr tạo, nên thao tác **chụp 1 ảnh tĩnh** chính là cách duy nhất **không cần
gọi ROM thủ công** để có ctx. `CRX probe` (menu) đọc `*(0x2BEC4)` ở 3 thời điểm sẽ trả lời:

1. Movie LV **trước** khi chụp ảnh → ctx = ? (kỳ vọng 0)
2. Ngay **sau** khi chụp 1 ảnh tĩnh → ctx = ? (kỳ vọng khác 0)
3. Quay lại Movie LV → ctx **còn** khác 0? (quyết định mode 2 dùng được hay không)

Đó là toàn bộ dữ liệu còn thiếu của Bước 2 — không cần thêm suy luận tĩnh nào nữa.

---

## 43. Thử map layout `ctx` bằng heuristic — **THẤT BẠI**, ghi lại để khỏi lặp

Mục tiêu: biết 20 byte config tại `ctx[0x30..0x43]` có được đọc ở đâu không (nếu không ai đọc
thì giá trị 0 là đủ, khỏi cần dump).

Cách làm đã thử: tìm mọi chỗ `ldr rN, =0x2BEC4` → `ldr rM, [rN, #0]` (46 điểm nạp ctx), rồi
quét 0x80 byte tiếp theo tìm các truy cập `[rM, #imm]`.

**Kết quả không dùng được.** Ví dụ với `0xE088FE62` (`ctx -> r0`): chỉ vài lệnh sau `r0` đã bị
ghi đè bởi giá trị khác, nên các truy cập `[r0, #n]` về sau **không** phải truy cập ctx.
Heuristic không theo dõi được việc tái sử dụng thanh ghi ⇒ cả dương tính giả (offset nhỏ
+0x00..+0x1D) lẫn khả năng âm tính giả ở cửa sổ `+0x30..+0x43`.

⇒ **Không kết luận gì** về việc 20 byte config có cần hay không. Muốn biết phải có **dataflow
thực sự** (emulate/step qua hàm) hoặc đọc giá trị thật từ RAM máy ảnh — tức vẫn là việc của
`CRX ctx snapshot`.

Bài học: đừng dùng "quét offset theo thanh ghi" làm bằng chứng; nó chỉ đáng tin khi thanh ghi
giữ nguyên giá trị, mà trong code CRaw thì không.

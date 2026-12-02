# QEMU model cho Canon EOS R8 (DIGIC X) — port từ r6-bionic

Hai artifact, khác nhau về mức độ:

| File | Là gì |
|---|---|
| **`r8.c`** | Port từ `r6.c` của r6-bionic: machine QEMU đầy đủ (RAM/flash/GIC shim/Marius/graphics), đã đổi hằng số sang R8. **Đây là bản chính.** |
| `qemu-r8.patch` | Patch tích hợp `hw/arm/r8.c` vào build QEMU (port từ `qemu-r6.patch`). |
| `digicx_r8.c` | Skeleton device sinh từ 1055 register MMIO quan sát được (dùng làm spec, không phải machine). |
| `prepare_flash.ps1` | Tạo `flash/gang100.bin` (64 MB) và `flash/gang200.bin` (32 MB) từ ROM dump. |
| `flash/` | Image đã tạo sẵn (gang100 = ROM0 @0xE0000000, gang200 = ROM1 @0xF0000000). |

Hướng dẫn build/chạy đầy đủ: **`../R8_BUILD_GUIDE.md`**.
Tổng quan port (một file đọc từ đầu đến cuối): **`../R8_PORT_REPORT.md`**.
Nhật ký kỹ thuật chi tiết từng bước: **`../R8_PORT_FROM_R6.md`**.

## Hằng số R8 đã xác minh trên ROM 1.5.0

| Hằng | Giá trị | Cách xác minh |
|---|---|---|
| `R8_ENTRY` | `0xE0100001` | entry: `ldr r0,[pc,#0x24]` + `mcr p15,c12,c0,0` |
| `R8_VBAR_VALUE` | `0xE034D6A0` | literal @ `0xE0100028` |
| `R8_IRQ_DISPATCHER` | `0xE0289354` | `push` + `mov.w r0,#0xC1000000` + `ldr.w r7,[r0,#0x10C]` |
| `R8_FLASH_BASE` | `0xE0000000` (64 MB) | ROM0 |
| `R8_GANG200_BASE` | `0xF0000000` (32 MB) | ROM1 (R6 dùng `0xE4000000` — **khác**) |
| GIC | `0xC1000000`, IAR `+0x10C`, EOIR `+0x110`, SGIR `0xC1001F00` | literal EOIR/SGIR có trong ROM |

## Vector table (đã kiểm chứng bằng emulator)

`r8_install_vectors()` ghi 8 entry Thumb-2 `ldr.w pc,[pc,#0x1c]` (bytes `df f8 1c f0`)
tại VBAR, literal ở `+0x20 + i*4`:

| i | Vector | Literal |
|---|---|---|
| 0 | reset | `0xE0100001` |
| 1–5 | undef/svc/pabt/dabt/hyp | safe loop `0x49235000\|1` |
| 6 | **IRQ** | **`0xE0289355`** (dispatcher) |
| 7 | fiq | safe loop |

Kiểm chứng trong harness Unicorn:

```
nhảy vào 0xE034D6B8 (vector IRQ)
  -> ldr.w pc,[pc,#0x1c] -> literal 0xE034D6D8 = 0xE0289355
  -> dispatcher -> blx handler 0xE013FFE4 (SGI 11) -> EOIR -> về idle 0xE013FED4
[WATCH #1] pc=0xe013ffe4 lr=0xe0289453 r1=0xb
```

## Cách dùng

```bash
# trong checkout qemu-eos (qemu 2.5.0)
cp r8.c                 qemu-2.5.0/hw/arm/r8.c
cp qemu-r8.patch        qemu-2.5.0/            # hoặc sửa Makefile.objs / model_list.c bằng tay
patch -p1 < qemu-r8.patch
make arm-softmmu
# chạy: nạp gang100.bin vào 0xE0000000, gang200.bin vào 0xF0000000
```

Chưa build được ở máy này (không có gcc/WSL) — phần *logic* đã được kiểm chứng
tương đương trong harness Unicorn (`analysis/digicx_emu.py`).

## TODO(R8) — chưa xác minh

- `UART_BASE 0xBF002000`, `MARIUS_BASE 0xC0208000`, `LED_BASE 0xD22390C0`: giữ nguyên của R6.
- `R8_BOOT00_SIZE`, `R8_VBAR_OLD`, `R8_VEC_SAFE_ADDR`: giữ nguyên, cần kiểm tra.
- Core-1 release (SGI 12) + per-core state `[0x4008]`/`0xE0DE40A8`: chưa hoạt động.
- Địa chỉ framebuffer MARV (`0x14B000`): chưa xác minh cho R8.

## Đã thêm (port-specific)

- `r8_install_vectors()` viết lại đúng format R8 (8 × `ldr.w pc,[pc,#0x1c]`, literal ở +0x20).
- Hằng số R8: `R8_TIMER_BASE 0xC0800000`, `R8_INTC_BASE 0xD231A000`,
  `R8_TIMERBLK2/3 0xC0242000/0xC0243000`.
- **Device timer** `0xC0800000`: status `+0x14`, tick 1 ms, raise `R8_TIMER_IRQ` (30) qua
  `r8_gic_raise()` vào GIC shim.

# R8: đường đi dữ liệu khi quay phim và cách sửa RAM cho 6K cinescope (5952×2496)

Nguồn bằng chứng:
- `ogate.c` (working tree 12-14 17:25, chỉ đọc), các dòng 3285–3330 và 4349–4451.
- `analysis/CLAUDE_PLAN_CVRAM.md`.
- `R8_6K_SCOPE_PHASE0.md`.
- ROM `gang100.bin`.

Nhãn: **[XÁC NHẬN]** có địa chỉ, số trong code hoặc log. **[SUY LUẬN]** suy ra từ số liệu, chưa đo trên máy. **[CHƯA BIẾT]** chưa có dữ liệu.

---

## 1. Đường đi một khung hình, từ sensor ra thẻ

```
 SENSOR 6192×4120
   │  đọc theo bảng timing (slot 0: 1029 HD ≈ 15.2 ms)
   ▼
 [e00] RAW ring ─── MemoryNavigator vùng 3 (LV)
   │
   ▼
 DEVELOP / PostDevelop (lens correction, khử nhiễu...) ── [e12] buffer làm việc, vùng 4
   │
   ▼
 ORCA resize/scaler → YUV 4:2:0 kích thước video
   │
   ▼
 [e01] YUV ring ─── MemoryNavigator vùng 3 (LV)        → (song song: nhánh DISP ra màn hình)
   │
   ▼  (chỉ khi REC)
 CodecMgr chép vào ring encoder ── Heap 5 (Suite A): M1 ring khung, M2 CME, M3 ảnh thu nhỏ, M4
   │
   ▼
 EncDrvWrapperH26X → chip encoder HEVC/H.264
   │
   ▼
 Bitstream ── Heap 11 / Pool 11 (Suite B): B1/B2
   │
   ▼
 MovieRecorder → MovMp4Writer/Sender → FIO → thẻ SD
```

| Bước | Nhãn | Bằng chứng |
|---|---|---|
| Đọc sensor full mất 15.2 ms ở slot 0 | [XÁC NHẬN] | Bảng timing `0xE138CFC4`, đo LV 50p |
| e00, e01 nằm vùng 3; e12 nằm vùng 4 | [XÁC NHẬN] | `ogate.c:4349–4377`, OGPROBE.LOG active_map=7 |
| e01 là khung YUV kích thước video | [SUY LUẬN] mạnh | Stock 12.75M = 4096×2176×1.5 đúng bằng YUV420. Ogate 15.00M = 4096×2560×1.5. Comment "YUV overlap" |
| e00 là RAW full sensor | [SUY LUẬN] | 40M ≥ 6192×4120×1.5 = 36.5 MiB (RAW 12-bit). Comment "RAW ring port". Chưa đọc chỗ ROM ghi vào e00 |
| e12 là buffer làm việc cỡ full sensor | [CHƯA BIẾT] vai trò cụ thể | Comment `ogate.c:4357`: 23.625M phải lớn hơn 6048×4020 |
| PostDevelop: 3.8–4.35 ms khi tắt lens corr, 18.5 ms khi bật | [XÁC NHẬN] | log MVI_7554 |
| M1 = ring khung encoder, M2 = CME, M3 = ảnh thu nhỏ, M4 nhỏ, đều nằm Heap 5 | [XÁC NHẬN] | `ogate.c:3285–3330`. Stock UHD60: M1 89.25 + M2 10.63 + M3 5.63 + M4 0.08 = 105.58 MiB, vừa khít Heap 5 106.58 MiB |
| Khe M1 bằng kích thước e01 | [XÁC NHẬN] | Stock 89.25 = 7 × 12.75; ogate 7 × 15.00 |
| B1/B2 là buffer bitstream, to theo bitrate, nằm Pool 11 | [XÁC NHẬN] | comment `ogate.c:3317` |
| Có 2 kiểu Heap 5: kind 0 = 106.58 MiB, kind 1 = 166.08 MiB | [XÁC NHẬN] | `0xE0770BA0` → `0xE076F78A` / `0xE076F8C4`, patch tại `0xE0770BCC` |

**Hai vùng RAM hoàn toàn khác nhau:**
- **Vùng LV (MemoryNavigator vùng 3 và 4).** Lúc nào xem LV cũng dùng. Vùng 3 = 127.33 MiB (`0x07F50000`), vùng 4 = 77.33 MiB (`0x04D55300`).
- **Vùng encoder (Heap 5 và Heap 11).** Chỉ cấp phát khi bấm REC (MRRSC_StartupRecwork). Vì vậy:
  - Hết RAM vùng LV thì vào LV là chết.
  - Hết RAM vùng encoder thì LV vẫn chạy, nhưng REC fail. Kiểu này giống lỗi REC 50p, file ra 0 B.

---

## 2. Bộ nhớ hiện tại (ogate 4K) và nhu cầu khi lên 6K

Kích thước khung YUV420:
- 6K scope: 5952×2496×1.5 = **21.25 MiB**.
- Nếu stride bị làm tròn lên 6144: **22.50 MiB** [CHƯA BIẾT stride thật]. Bảng dưới tính theo 22.5 cho an toàn.

### 2.1 Vùng 3 (LV), 127.33 MiB

| Cấu hình | e00 | e01 | Tổng | Vừa? |
|---|---|---|---|---|
| Ogate 4K hiện tại (Case4) | 40 × 2 = 80 | 15 × 3 = 45 | 125 | ✓ (còn 2.3) |
| 6K, giữ nguyên e00, e01 ×3 | 80 | 22.5 × 3 = 67.5 | 147.5 | ✗ |
| 6K, e01 ×2 | 80 | 22.5 × 2 = 45 | 125 | ✓ sát nút, giống hiện tại |
| 6K + **bỏ hàng khi đọc** (chỉ đọc 2560 hàng): e00 = 6192×2560×1.5 ≈ 22.7 → khe 24 | 24 × 2 = 48 | 22.5 × 3 = 67.5 | 115.5 | ✓ còn 12 MiB |

[SUY LUẬN] e01 ×2 nghĩa là chỉ còn 2 khung đệm giữa Orca và encoder. Nếu encoder chậm một nhịp là rớt khung. Bỏ hàng khi đọc sensor là cách duy nhất ở đây để giữ được 3 khung đệm và dư RAM.

### 2.2 Vùng 4 (LV), 77.33 MiB
e12 hiện chiếm 23.625 × 3 = 70.9 MiB, đã cỡ full sensor, nên 6K không cần thêm [SUY LUẬN]. Nếu bỏ hàng khi đọc thì vùng này còn được giảm.

### 2.3 Heap 5 (encoder), Suite A

Hệ số so với ogate 4K: (5952×2496) / (4096×2560) = 1.42.

| Mục | Ogate 4K | 6K [SUY LUẬN, tính theo tỉ lệ] |
|---|---|---|
| M1 ring 5 khe | 5 × 15 = 75 | 5 × 22.5 = 112.5 |
| M2 CME | 13.00 | ≈ 18.4 |
| M3 ảnh thu nhỏ | 6.75 | ≈ 9.6 |
| M4 | 0.10 | 0.10 |
| **Tổng** | 94.85 | **≈ 140.6** |
| Heap kind 0 (106.58) | ✓ | ✗ |
| Heap kind 1 (166.08) | ✓ | ✓ còn khoảng 25 |

Nếu thiếu thì giảm ring xuống 4: 90 + 28.1 = 118.1. Mức này vẫn không vừa kind 0, nên **bắt buộc dùng kind 1**. Patch kind 1 (`0xE0770BCC` `0xFDDDF7FE` → `0xFE7AF7FE`) đã có trong ogate cho 10-bit 50p.

### 2.4 Heap 11 / Pool 11 (bitstream), 482.38 MiB
B1/B2 tăng khoảng 22 MiB nếu bitrate lên khoảng 170–200 Mbps [SUY LUẬN]. Heap này còn rộng nên không đáng lo.

---

## 3. Danh sách "sửa RAM" cho 6K, theo thứ tự đường đi

| # | Chỗ sửa | Sửa gì | Địa chỉ / chỗ | Nhãn |
|---|---|---|---|---|
| R1 | Sensor | (Tùy chọn, rất nên làm) chỉ đọc khoảng 2560 hàng | Thanh ghi cửa sổ dọc | [CHƯA BIẾT] địa chỉ, cần so bảng mode crop 1.6x |
| R2 | e00 (vùng 3) | Nếu có R1: khe 40M → 24M, cnt 2 | MemoryNavigator m7[0x00] (`ogate.c:4363`) | [XÁC NHẬN] chỗ patch |
| R3 | e01 (vùng 3) | Khe 15M → 22.5M; cnt 3 nếu có R1, cnt 2 nếu không | m7[0x01] (`ogate.c:4367`) | [XÁC NHẬN] chỗ patch |
| R4 | Orca | Kích thước đầu ra 5952×2496 | `0xE017E86C` (ImgDevOrcaParam), `0xE09C0854` (Resize) | [XÁC NHẬN] chỗ |
| R5 | Heap 5 | Dùng kind 1 (166 MiB) | `0xE0770BCC` | [XÁC NHẬN] |
| R6 | M1 ring | Slot 8K: W 8192→5952, H 4320→2496, ring 5 | S8/S9/S10 `0xE0902D1C/60/64`, R1 `0xE0902D7C`, R2 `0xE053BBB4` | [XÁC NHẬN] chỗ; 5952/2496 là imm Thumb hợp lệ |
| R7 | M2/M3 | ≈ 18.4 / 9.6 MiB | `0xE0902C80` / `0xE0902C88` | [XÁC NHẬN] chỗ, [SUY LUẬN] size |
| R8 | CVrmCalc | Chiều cao plane | `0xE05E77F8` | [XÁC NHẬN] chỗ |
| R9 | B1/B2 | +bitrate | `0xE05AC300/304`, Pool 11 `0xE05AC4A0/C0` | [XÁC NHẬN] chỗ |
| R10 | MemWrapService | Tính size theo 3840 | `0xE0CD47EC` | [CHƯA BIẾT] chưa đọc |

---

## 4. Những gì phải đo trên máy trước khi tin bảng này

1. Đọc thật bảng MemoryNavigator m7 (e00/e01/e12: ofs, sz, cnt) ở mode ogate, để xác nhận tổng vùng 3 = 125 MiB.
2. Đọc `ctx+0x74` (size Heap 5) sau khi bật kind 1, để xác nhận 166.08 MiB.
3. Xác nhận stride của khe M1/e01 với width 5952: là 5952 hay làm tròn lên 6144.
4. Xác nhận e00 là RAW (dump 1 khe, xem có giống ảnh Bayer không).

Bốn việc này đều chỉ đọc RAM, không phải patch ROM.

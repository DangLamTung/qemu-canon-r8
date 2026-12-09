# Canon EOS R8 (1.5.0) — Kế hoạch xử lý Open Gate 10-bit (`miss=0x52`) & Open Gate 50/60fps

> Cập nhật: 2026-12-09 · Cơ sở: `CRASH97.LOG` + `OGPROBE_2026-12-09_round4_hw.log` + ROM `gang100.bin`

---

## Phần 1 — Open Gate 10-bit (C-Log 3 / HDR PQ): giải mã `miss=0x52`

### 1.1 Sự thật đã xác minh từ `CRASH97.LOG` & `round4_hw.log`
- `m7` trong `MemoryNavigator` (`*0x000088BC`) chỉ có đúng **3 entry** dùng Region 3 & 4:
  - `m7[0x00]`: `{ reg=3, ofs=0x00000000, sz=0x02A70000 (42.44 MB), cnt=3 }` → chiếm trọn 100% Region 3 (`127.31 MB`).
  - `m7[0x01]` (YUV): `{ reg=4, ofs=0x00000000, sz=0x00CC0000 (12.75 MB), cnt=3 }`.
  - `m7[0x12]` (RAW): `{ reg=4, ofs=0x02640000, sz=0x0138A980 (19.54 MB), cnt=2 }`.
- Khi thử **Case 3** (`m7[0x00].cnt 3→2`, dời `m7[0x01]` sang `reg=3, ofs=0x054E0000, sz=21M×2`, `m7[0x12]` về `reg=4, ofs=0`), toàn bộ patch nạp sạch và 1-click auto-cycle MENU quay lại LiveView thành công, nhưng nổ ngay frame 1 ở C-Log 3 với:
  ```
  ASSERT: Prima::SensorDriverState.c:2858, INT-10h
  isp: comp=2000005 wait=56 miss=52 corr=0 vd=1 sd=0 dp=0
  ```
- **Giải mã `miss=0x52` (`0x40 | 0x10 | 0x02`):**
  - `0x01` (SAP) + `0x04` (ObInteg) ✅ xong (`comp=0x2000005`).
  - `0x02` (`MvRawPro`) + `0x10` (`ShadingItg`) + **`0x40` (`Viton-HEAD` / Develop)** ❌ treo cả 3.

### 1.2 Kế hoạch khoanh vùng & xử lý (làm trên máy tính bằng ROM RE trước, KHÔNG đoán mù)
1. **Giữ an toàn 8-bit trước:** Đã trả `ogate.c` về **Case 1** mặc định (`15 MB YUV + 23.6 MB RAW` trong Region 4) để Open Gate 8-bit 1-click không bị hỏng.
2. **Bước A (RE ROM — làm ngay trên Mac):**
   - Tìm chủ sở hữu của **`m7[0x00]`** (`idx=0`, `42.44 MB × 3` trong Region 3) bằng cách trace các caller của `MemoryNavigator` truyền `id = 0` vs `id = 1` vs `id = 0x12`: xác định xem `Viton-HEAD (0x40)` có bắt buộc `m7[0x01]` nằm ở `reg=4` (cùng bank DRAM với `m7[0x12]`) hay không.
   - Trace nhánh **C-Log 3 / HDR PQ (10-bit)** trong `Prima::DevPathParam.c` / `PprchMvDevelop.c` (`0xE22C3E80`) / `PprchMvDevelopMultDirect.c` (`0xE22D9D50`) / `PostDev`: kiểm tra xem 10-bit có đọc thêm 1 bảng/field kích thước buffer nào khác (ngoài `r[0x170]` ở `DevPathParam`) khiến `Viton-HEAD (0x40)` tính sai stride/size 10-bit hay không.
   - Tìm `OrcaDS +0x2C` (`0194AA7C` ở 8-bit → `01950D54` ở 10-bit) và `+0x78` (`0194E76C` → `01952124`) từ log `round3`: đây là **2 con trỏ duy nhất đổi khác giữa 8-bit và 10-bit** ở LiveView!
3. **Bước B (cô lập A/B trên máy thật — 1 lần test):**
   - Test **Open Gate 8-bit** với Case 1 trước để xác nhận 1-click auto-cycle MENU + tự tắt Standby chạy sạch.
   - Sau đó mới bật bản sửa 10-bit đã có bằng chứng từ Bước A.

---

## Phần 2 — Kế hoạch **Open Gate 50p / 60p** (giới hạn vật lý cảm biến R8)

### 2.1 Con số vật lý cứng từ bảng timing nhà máy Canon (`ogate.c:2690-2701`)
| Chế độ đọc cảm biến | Số dòng sensor | Thời gian đọc `T6` | Khung 50p (`20.00 ms`) | Khung 60p (`16.67 ms`) |
|---|---|---|---|---|
| **Stock 4K 16:9** (`3840×2160`) | `3496` dòng | **`12.19 ms`** | ✅ dư `7.81 ms` | ✅ dư `4.48 ms` |
| **Open Gate 3:2 full** (`3840×2560`, Slot #0) | **`4120` dòng** | **`18.28 ms`** | ⚠️ **SÁT NÚT** (dư `1.72 ms`) | ❌ **BẤT KHẢ THI VẬT LÝ** (`18.28 > 16.67 ms`) |
| **4K Tall 60p** (~`3840×2368`, ~1.62:1) | ~`3700` dòng | ~`15.5–16.0 ms` | ✅ dư `4 ms` | ⚠️ **KHẢ THI** (cần custom sensor blob) |

### 2.2 Kết luận thực tế cho 50p & 60p
1. **4K 60p Open Gate full `3840×2560` (4120 dòng): KHÔNG THỂ** — cảm biến R8 đọc hết 4120 dòng mất **`18.28 ms`**, dài hơn chu kỳ 1 frame 60p (`16.67 ms`). Không có cách nào vượt vật lý ADC readout của cảm biến nếu giữ nguyên `4120` dòng full-res.
2. **4K 50p Open Gate `3840×2560` (4120 dòng): CÓ THỂ THỬ** (`18.28 ms < 20.00 ms`, còn `1.72 ms` blanking):
   - **Cần làm 4 việc:**
     1. Tìm bảng timing `T0..T6` cho **col 13, fps0/fps1 (60p/50p)** (hiện `ogate.c:2697` chỉ vá `fps2/3/4` = 30p/25p/24p).
     2. Tính `T0 VTOTAL` cho 50p (`~2257 × 30/50 = 1354`? Không — phải giữ `T2 RO_HD = 2068` ở tốc độ dòng 50p/60p, tức cần đọc bảng gốc `fps0/fps1` của Canon xem clock line-time `H-period` ở 50p có nhanh hơn 25p không!).
     3. Gỡ guard `fps > 30` trong `ogate.c:1569` và `ogate.c:1589` (nới lên `fps > 50`).
     4. **Băng thông thẻ:** 4K 50p 8-bit IPB = **230 Mbps (28.8 MB/s)** → thẻ 45 MB/s quay được; 4K 50p **10-bit** IPB = **340 Mbps (42.5 MB/s)** → sát trần thẻ 45 MB/s (cần thẻ V60/V90).
3. **4K 60p Tall (~`3840×2368` hoặc `3840×2304`, ~3700 dòng):**
   - Chỉ khả thi nếu chỉnh số dòng đọc trong `sblob` từ `3496 → ~3700` (không dùng Slot #0 `4120` dòng) + nâng `T2/T6` của `fps0` (60p) lên `~15.8 ms`.

### 2.3 Thứ tự thực hiện đề xuất
1. **Ưu tiên 1 (RE 10-bit `miss=0x52`):** Trace `m7[0x00]` + `OrcaDS +0x2C/+0x78` trong ROM để chốt nguyên nhân 10-bit treo `Viton-HEAD`.
2. **Ưu tiên 2 (RE timing 50p/60p):** Dump bảng timing `T0..T6` của `col 13, fps0/fps1` trong ROM `gang100.bin` để xem **line clock 50p/60p** có đọc kịp `4120` dòng trong `< 16.67 ms` hay `< 20.00 ms` không — 1 lệnh Python trên Mac là biết ngay!

---

## 2.4 CẬP NHẬT TỪ ROM `0xE138D17C` (đính chính: **4K 60p Open Gate KHẢ THI VẬT LÝ!**)

Dump trực tiếp bảng timing `T0 (VTOTAL)` & `T6 (RO_US)` (stride 24 byte) cho thấy **4K 50p/60p chạy ở `row=3` (KHÔNG phải `row=13`)**:

| Row | Chế độ | `T0` (VTOTAL) | `T6` (readout thực) | Tốc độ đọc / dòng |
|---|---|---|---|---|
| **`row=3`** | **4K 60p / 50p** | **`1127` (60p) / `1351` (50p)** | **`10,843 µs` (`10.84 ms`)** | **`3.10 µs/dòng`** (ADC video tốc độ cao!) |
| `row=13` | 4K 30p / 25p / 24p | `2255 / 2703 / 2818` | `11,686 µs` (`11.69 ms`) | `3.34 µs/dòng` |
| `row=12` | Photo 3:2 LV (Slot #0, 4120 dòng) | `2822` | `18,281 µs` (`18.28 ms`) | `4.44 µs/dòng` (ADC ảnh tĩnh chậm) |

⇒ **Đính chính tính toán §2.1:**
- `18.28 ms` chỉ là thời gian đọc của **ADC ảnh tĩnh (`row=12`, Slot #0)**.
- Ở **clock video tốc độ cao của `row=3`** (`3.10 µs/dòng`): **`4120 dòng × 3.10 µs ≈ 12.77 ms < 16.67 ms` (dư `3.90 ms` blanking ở 60 fps!)**.
- **Kết luận mới:** **4K 50p & 60p Open Gate `3840×2560` KHẢ THI VỀ MẶT VẬT LÝ CẢM BIẾN** — nhưng **không thể dùng Slot #0 (`row=12`, 18.28 ms)** mà phải:
  1. Giữ nguyên **clock/ADC mode của `row=3` (4K 50p/60p)**, chỉ nới số dòng đọc trong sensor blob của `row=3` từ `3496 → 4120` và nới `T2`/`T6` của `row=3` từ `10,843 µs → ~12,800 µs`.
  2. Bổ sung patch cho `row=3` trong `OutImageSize` / `MvRawPro` / `ShadingItg` / `DevPathParam` / `MemoryNavigator` + gỡ guard `fps > 30` trong `ogate.c`.
  3. **Băng thông thẻ:** 4K 60p 8-bit IPB = 230 Mbps (~29 MB/s, thẻ 45 MB/s quay được); 4K 60p 10-bit IPB = 340 Mbps (~42.5 MB/s, cần thẻ V60/V90).

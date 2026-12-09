# R8 — FACTS về Canon Log (CLog2 / CLog3) trên dòng EOS R · và các đính chính

> Mục đích: chốt **sự thật kiểm chứng được** để các phiên sau không trả lời sai.
> Nguồn: spec chính hãng Canon (ghi link từng dòng) + ROM R8 1.5.0 (`qemu_model/flash/gang100.bin`).

---

## 1. Bảng sự thật: body nào có Canon Log 2?

| Body | Canon Log 3 | **Canon Log 2** | Custom Picture (CP) | Nguồn |
|---|---|---|---|---|
| **EOS R8** (2023, 1.5.0) | ✅ Có | ❌ **Không** | ❌ Không | ROM R8: enum gamma chỉ có `Canon Log`, `Canon Log3`, `PQ` (`0xE0654638/50/6C`); hàm `GetCLog3LuckyParam` chỉ có nhánh `cmp #3` |
| **EOS R8 Mark II** | ✅ Có (14 stop) | ❌ **Không** | ✅ **Có CP**: Canon 709 / **Canon Log 3** / PQ / HLG / BT.709 Standard (5 preset + 15 user) | [Canon HK — EOS R8 Mark II](https://hk.canon/zh_HK/business/eos-r8-mark-ii/news), [Canon CNA — R8 Mark II specs](https://en.canon-cna.com/cameras/eos-r8-mark-ii/specifications/) |
| **EOS R6 Mark II** | ✅ Có | ❌ **Không** | ❌ Không | [Canon AU — R6 Mark II spec: Canon Log 3 = Yes, Canon Log 2 = No](https://www.canon.com.au/cameras/eos-r6-mark-ii) |
| **EOS R5 Mark II** | ✅ Có | ✅ **Có (16+ stop)** | ✅ Có | [Canon USA — R5 Mark II: "Canon Log 2 and Canon Log 3"](https://www.usa.canon.com/shop/p/eos-r5-mark-ii) |
| **EOS R1** | ✅ Có | ✅ Có | ✅ Có | [Canon CP guide (R1, R5 II)](https://cam.start.canon/ja/C018/guide2/html/CP-01_Overview_0070.html) |
| EOS R5 C / C70 / C80 (Cinema EOS) | ✅ | ✅ | ✅ | Canon CP guide |

**Kết luận 1:** Trong dòng EOS R **chỉ R5 Mark II / R1** có CLog2, và nó đi kèm tính năng **Custom Picture (CP)**.
R8 / R8 Mark II / R6 Mark II **chỉ có CLog3** — kể cả R8 Mark II đã có CP nhưng **CP của R8 II vẫn không có CLog2**
(chỉ 5 preset: Canon 709, CLog3, PQ, HLG, BT.709).

---

## 2. CLog2 trên 10-bit là CHUYỆN BÌNH THƯỜNG (đính chính)

- Canon ghi CLog2 ở **10-bit 4:2:2**, dải mã **full range 0–1023** khi quay nội bộ
  ([Canon CP guide — bảng gamma/range](https://cam.start.canon/ja/C018/guide2/html/CP-01_Overview_0070.html)).
- Toán: 1024 mức / ~15 stop ≈ **~65 code/stop** ⇒ **dư sức mượt**, không "dồn shadow vào vài chục code".
- **Sự khác biệt thật CLog3 vs CLog2** (cùng cảm biến):
  - **CLog3**: nén/toe mạnh vùng tối sâu → giấu noise, dễ grade nhanh, ~14 stop.
  - **CLog2**: đường log **thuần** tới shadow sâu → giữ thêm **~0.5–1.5 stop** chi tiết tối, khớp workflow
    CLog2 của R5 II / C70, nhưng **shadow nhiễu hơn** (không còn lớp giấu noise của CLog3).
- ⇒ Trên R8, **nếu** thay được đường cong OETF sang CLog2 thì **có cải thiện thật** (không phải "vô nghĩa"),
  nhưng **không vượt trần dynamic range vật lý** của cảm biến (~12.5–13.5 stop thực đo).

---

## 3. C-Log 3 trong ROM R8 lấy data từ đâu — **2 tầng tách biệt** (đính chính)

| Tầng | Chứa gì | Địa chỉ / bằng chứng | Trạng thái |
|---|---|---|---|
| **Tầng 1 — 1D OETF (đường cong tone)** | Hàm log biến linear → 10-bit CLog3 (quyết định shadow/highlight) | **CHƯA trace ra.** Ứng viên cần mổ: `[POSTDEV] NG CanonLogGamma[%d]` @`0xE017DFB8`, `CanonLogGamma=%x` @`0xE0B16434`, `Save CLogGamma:%d` @`0xE071B840`; họ bảng curve 305–321 điểm `0xE1547DE2`, `0xE1549012`, `0xE154AB5A`, `0xE1552192`, `0xE15656C2` | ❌ chưa có |
| **Tầng 2 — `Lucky` 3D LUT (25³)** | **Chỉ là colour cube** (chuyển gamut BT.709 / BT.2020 / Cinema Gamut), **KHÔNG phải tone curve** | `GetCLog3LuckyParam` @`0xE04FA58E` → worker `0xE029ADE6`; base = `*(0x0001845C) + 0xE214 + index*62500` (15625 entry × 4 B), index 3 = CLog3 @`0xE14A54EC`; dump ROM: `entry[0]=0`, `entry[1]=(0x20,0xD4,0x3F,0x01)` không đơn điệu ⇒ chứng minh không phải gamma | ✅ đã decode |

**Hệ quả (đính chính câu nói trước):**
> Repoint `*(0x0001845C)` / `*(0x00008EB8)` hoặc thay bảng `Lucky` 25³ **chỉ đổi MÀU**, **không biến CLog3 thành CLog2**.
> Muốn CLog2 nội bộ **bắt buộc trace Tầng 1** (bảng/thanh ghi OETF) rồi mới patch (MMU remap bảng 1D nếu là ROM table).

---

## 4. Danh sách ĐÍNH CHÍNH các câu trả lời SAI trước đây (để không lặp lại)

| # | Câu đã nói SAI | Sự thật (đã kiểm chứng) |
|---|---|---|
| 1 | "cRAW chỉ có ở ảnh tĩnh, **không có API video**" | ROM R8 có **`CRaw/AHD/CRawEnc.c`** (`0xE088F508`) + **`EncSet` @`0xE088F66C`** (nhận địa chỉ frame tại `params+0x18`) + **`EncIni` @`0xE088F4BC`** (bit depth tại `params+0x10`, có nhánh 14-bit) ⇒ **có encoder gọi được** |
| 2 | "Đường cong CLog3 nằm trong `Lucky` LUT, repoint là có CLog2" | `Lucky` 25³ = **colour cube 3D**, không chứa tone curve. Tone nằm ở Tầng 1 (chưa trace) |
| 3 | "CLog2 trên 10-bit không cải thiện gì / không vừa 10-bit" | **Sai.** Canon ship CLog2 10-bit 4:2:2 (R5 II, R1, R5C, C70). Cải thiện thật ~0.5–1.5 stop shadow, đánh đổi noise |
| 4 | "CR8 không có body R8 Mark II / chỉ có R8" | **EOS R8 Mark II tồn tại** (Canon HK/CN/CNA), có **Custom Picture** với Canon 709/CLog3/PQ/HLG/BT.709 — **vẫn không có CLog2** |
| 5 | "Không thể CLog2 vì firmware không có enum/LUT ⇒ bất khả thi" | Quá tuyệt đối: **cơ chế patch được** (RAM pointer `*(0x8EB8)`, MMU remap), nhưng **thiếu dữ liệu OETF CLog2** ⇒ phải tự dựng curve; chất lượng phụ thuộc Tầng 1 tìm được hay không |

---

## 5. Việc cần làm để trả lời dứt điểm "R8 có CLog2 được không"

1. **Mổ Tầng 1**: disassemble `[POSTDEV] NG CanonLogGamma[%d]` (`0xE017DFB8`) → xem OETF được nạp từ
   **bảng ROM** (⇒ patch bằng MMU remap, rẻ) hay **thanh ghi ISP** (⇒ phải tìm MMIO, đắt hơn).
2. Nếu là bảng: dump bảng CLog3 hiện tại, dựng bảng CLog2 (công thức CLog2 công khai) có cùng định dạng,
   remap 1–2 trang 4 KB → test trên MP4 10-bit (thẻ 45 MB/s đủ cho 4K25p 170 Mbps).
3. Nếu là thanh ghi: cần thêm RE, ưu tiên thấp hơn Track CRX lossless (vì RAW cho CLog2 thật ở hậu kỳ, chất lượng cao hơn).

---

## 6. Ghi chú thêm (đã xác minh trong phiên này)

- **QEMU R8 không thực thi module ML từ thẻ** (không có `ML/LOGS/OGPROBE.LOG`, log không có dòng `ogprobe`)
  ⇒ probe chỉ chạy được trên máy thật; QEMU dùng để audit boot (24/24) và kiểm tra RAM/thanh ghi tĩnh.
- **LVAE R8 không chứa AE_VALUE/AE_STATE**: dump `0x00117C00` giống hệt ở ISO 100 và ISO 1600
  ⇒ `get_bv()` phải suy từ `lens_info` (đã implement, có shim trong `src/lens.c`).
- **`is_prop_allowed` deny-list** + `prop_len_of()` đã chạy đúng trên máy thật: WB Kelvin `4700→5200 ACCEPTED`,
  ISO `6912(1600)→3840(100)` áp dụng thật.

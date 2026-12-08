# R8 1.5.0 — #10 Open Gate 10-bit (C-Log3 / HDR PQ): recon + kế hoạch

> Mục tiêu: quay **Open Gate 4K 3:2 (`3840×2560`) ở 10-bit** (H.264 High10 / HEVC Main10), thay vì 8-bit hiện tại.
> Trạng thái: **recon tĩnh xong, chưa patch gì.** Tài liệu này để quyết định có làm hay không.

---

## 1. Tin tốt: bit depth **không phải** hằng số cứng trong encoder

ROM R8 có struct **`MovieElement`** (OrcaDS) với bit depth là **field dữ liệu**, không phải đường code riêng:

| Field (log string) | Địa chỉ string |
|---|---|
| `MovieElementMain.BitDepth [%d]` | `0xE014EF88` |
| `MovieElementMain.ChromaSample [%d]` | `0xE014EFB0` |
| `MovieElementMain.Container / FrameField / GopStructure / MovieSize / Quality / dwFileFrameRate` | `0xE014EFD8` … `0xE014F0A0` |
| `MovieElement2nd.*` (bộ thứ 2) | `0xE014F0C8` … `0xE014F394` |
| `MovieElementStreming.*` (streaming) | `0xE014F3BC` … `0xE014F4F0` |
| **`SrcBitDepth [%d]`** | `0xE014F674` |
| `SrcImgSize.BaseWidth / Height / Width / XOffset / YOffset` | `0xE014F688` … `0xE014F6F8` |
| `SrcUvFormat`, `MagParam.Magnify`, `InputMode`, `DmacPort`, `VdKickSel`, `SensorMode(Discard)` | `0xE014F714` … `0xE014F610` |

⇒ Có **2 chỗ** phải là 10: `MovieElementMain.BitDepth` (bộ mã hoá) và `SrcBitDepth` (nguồn YUV từ pipeline).
Cả hai đều là field của struct OrcaDS — tức có thể patch bằng giá trị, **không cần đổi code**.

Hỗ trợ 10-bit của DIGIC X cũng có sẵn ở tầng file/giải mã:
`fmGetMainHevcTileInfo` (`0xE05449E8`), `fmSetHevcData(%#x)` (`0xE0549320`), `crxGetHevcInfo`,
`TrakType[%x] HEVC Width/Height`, `byBitDepth:%d` (`0xE0583DE0`).

**Kết luận §1:** encoder/định dạng 10-bit **không phải blocker**. Khi chọn HDR PQ trong menu Canon,
camera đã chạy 10-bit HEVC thật.

---

## 2. Blocker thật: **bộ nhớ**, không phải encoder

Đo trước đây (xem `R8_OPENGATE_AND_DYNAMIC_MMU_PLAN.md`):

| Hạng mục | Cần | Có (Region 4) |
|---|---|---|
| Open Gate 4K 3:2 @ 8-bit | đã chạy được | `77.33 MB` |
| + 10-bit HDR PQ | **+19.66 MB** | thiếu (`miss=52`) |
| + Digital IS Standard | **+18.59 MB** | thiếu |

Region 3 (`0xE0A2ABDC`, **127.31 MB**) đang **chưa dùng** — đó là nguồn RAM duy nhất còn lại.

⇒ #10 = **lấy được ~20 MB từ Region 3 và đưa vào pool mà OrcaDS/MovRec dùng cho encode 10-bit.**

---

## 3. Kế hoạch (theo thứ tự, dừng ngay nếu bước nào fail)

1. **Xác định allocator của Region 3** (read-only, an toàn):
   - Tìm cấu trúc mô tả region: `0xE0A2ABDC` (Region 3), `0xE0A2ABE0` (Region 4 head).
   - Tìm hàm cấp phát của Canon nhận region id (giống `WorkMem_Alloc` đã dùng cho DRAM3 ở `mlv_lite`).
   - Ghi lại: ai cấp, đơn vị, có alignment requirement không.
2. **Thử cấp 1 block nhỏ (1 MB) từ Region 3** bằng chính allocator đó, log địa chỉ nhận được, rồi **trả lại**.
   Nếu cấp + trả sạch ⇒ có đường.
3. **Tìm "memory pool" mà encoder 10-bit xin RAM**: so sánh log `[OrcaDS_Init] InputBitDepth(%d)` (`0xE0181368`)
   khi bật/tắt HDR PQ để thấy nó xin bao nhiêu và từ pool nào.
4. Nếu pool đó cho phép **append** (hoặc có biến "pool size" patch được): nối block Region 3 vào **trước** khi
   vào Movie mode, rồi mới bật Open Gate + HDR PQ.
5. Test theo bậc: HDR PQ 4K **16:9 stock** + Region 3 (chứng minh RAM mới dùng được) → sau đó mới thêm patch Open Gate.

**Điều kiện dừng:** nếu bước 2 không cấp được, hoặc bước 3 cho thấy pool là **cố định theo build** (không append được),
thì #10 **không khả thi** trên R8 1.5.0 mà không patch sâu vào allocator của Canon — rủi ro cao hơn giá trị.

---

## 4. Rủi ro
- Can thiệp allocator/region của Canon có thể gây **treo khi vào Movie mode** hoặc hỏng file ghi.
- Nếu patch sai `SrcBitDepth` mà encoder vẫn 8-bit ⇒ **màu bị dải/nhân sai**, dễ tưởng là lỗi sensor.
- Mọi thử nghiệm phải làm trên thẻ rác và có đường revert (không ghi flash).


---

## 6. Kết quả recon bước 1 (vòng 8)

Code của `Prima::MemoryNavigator` nằm quanh **`0xE0A2A880`–`0xE0A2AA20`** (4 chỗ ADR trỏ tới string
`Prima::MemoryNavigator.c` @`0xE0A2AB8C`). Phân tích cho thấy:

```asm
e0a2a8fe: ldrd  r0,r1,[r5]        ; đọc cặp 64-bit thứ nhất  (base?)
e0a2a902: mov.w r7, #0x10000      ; granularity = 64 KB
e0a2a908: bl    0xE0A2A87E        ; chuẩn hoá theo 64 KB
e0a2a90c: strd  r0,r1,[r4]        ; ghi lại
e0a2a912: ldrd  r0,r1,[r5,#8]     ; cặp 64-bit thứ hai (end/size?)
e0a2a916: bl    0xE0A2A87E
e0a2a91a: strd  r0,r1,[r4,#8]
```

⇒ **MemoryNavigator quản lý các cặp `{base, end/size}` 64-bit, chuẩn hoá theo 64 KB** — khớp với
descriptor Region 3 (`0xE0A2ABDC`) / Region 4 (`0xE0A2ABE0`) đã đo trước đây, và khớp luôn với
`CONFIG_MMU_RUNTIME_*` (trang 64 KB) của port ML.

Hàm phụ `0xE0A2A8C0` kiểm tra `{a,b}` và `{c,d}` khác 0 rồi mới chuẩn hoá (assert `line 279/280`),
tức đây là **hàm "đăng ký/di chuyển một range"**, không phải allocator.

**Hệ quả cho #10:** không có "malloc của Region 3" để gọi. Đường khả thi là **dịch chuyển một range**
(tức thu nhỏ Region 3 / mở rộng pool của Region 4 bằng chính hàm chuẩn hoá này), rồi để Canon dùng thêm
20 MB đó cho encoder 10-bit. Đây là thao tác trên **bảng range của Canon** ⇒ rủi ro cao, cần biết chính xác
ai đọc bảng đó và khi nào (trước khi vào Movie mode).

Bước tiếp theo của #10 (nếu tiếp tục): tìm **consumer** của bảng range — hàm nào đọc
`0xE0A2ABDC/E0` để quyết định vùng DRAM nào được cấp cho OrcaDS/MovRec.

## 5. Ước lượng
- Bước 1–3 (recon + cấp thử): **1–2 vòng**.
- Bước 4–5 (nối pool + test ghi thật): **2–5 vòng**, có thể thất bại giữa đường.

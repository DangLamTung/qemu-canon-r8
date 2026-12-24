# Điều tra sâu: Canon cấu hình CRX/C-RAW 12-bit thế nào (R8 1.5.0)

Phạm vi: chỉ RE tĩnh trên `qemu_model/flash/gang100.bin` (base `0xE0000000`, Thumb-2), disasm bằng
capstone 5.0.7. Đối chiếu với `craw_crx.c`, `mlv_lite.c`. **Không sửa file nguồn nào.** Mọi địa chỉ
dưới đây đều do mình tự disasm lại trong phiên này. Chỗ nào là suy luận thì ghi **SUY LUẬN**.

---

## 1. Kết luận ngắn

1. **Không có menu hay property người dùng nào cho "C-RAW 10/12-bit".** Grep ROM ra 0 kết quả cho
   `12bit`, `12Bit`, `14bit`. Chuỗi `BitDepth` duy nhất có ánh xạ 8/10/12 là
   `Unknown PropBitDepth %d` (`0xE09EA18C`, hàm `0xE09E9E0C`, module `OrcaDS::OrcaCtrlCodecMgr.c`).
   Đây là bit depth của **movie H.264/HEVC**, không phải RAW. Chỉ có một lệnh factory
   `FA_SetCRawBitNum:%lx` (`0xE013D61C`) ghi giá trị vào RAM `0x18694+0`. Mình không tìm thấy
   chỗ nào đọc lại giá trị này trong đường encoder.
2. **Thư viện CRX của Canon thì có hỗ trợ 12-bit thật, kể cả nhánh C-RAW (lossy).** Hàm dựng
   tham số phần cứng `0xE089BEF8` có nhánh riêng cho trường hợp
   `CtMode==3 && profile∈{3,5} && bpp==12` (và `profile==0x11 && bpp∈{10,12}`). Khi rơi vào nhánh này,
   nó bật cờ "bit extension" (`hw+0x20=1`) và đặt **depth nội bộ = bpp+2 = 14**
   (`0xE089BF80..0xE089BFB0`, `0xE089C096..0xE089C09E`). Sau đó qstep được dịch trái `(14-12)`
   bit (`0xE089D31E..0xE089D332`). Nói cách khác, 12-bit được nâng lên miền 14-bit trước khi lượng tử hoá.
3. **Câu "C-RAW bắt buộc 14-bit" trong các tài liệu trước là sai phạm vi.** Phép kiểm
   `cmp #0xe` (`0xE088F5A2`) chỉ chạy khi `profile == 0x13`. Profile này chỉ sinh ra từ
   `desc.type` 0x12/0x13. Với type ≤ 0xF, `algsmgrEncInit` chỉ cho ra profile **1 hoặc 5**
   (`0xE088263A`). Vì vậy nhánh này **là code chết** với mọi descriptor mà ta có thể gửi.
   Profile 0x13 thật ra đi qua init thứ hai `0xE0882946` và bị kiểm ở `0xE0890400..0xE089041C`.
4. **Chính Canon có một descriptor RAW 12-bit trong ROM:** caller 2 (`MovieDS::MovieRecorder`,
   khởi tạo ở `0xE07C1E5E`) dùng `type=0x10, W=5472, H=2886, bpp=12, stride=5648 px,
   +0x2C=0x176A`. Type 0x10 tương ứng id 0x1B, CtMode 3, Dwt 3, **profile 0x11**: đây là encoder CRX
   có rate control (họ Cinema-RAW-Light), đi qua `0xE0882946`/`0xE08903C4`. Đường này nằm trong
   test harness (`testAlgsEncCompleteCBR`, `SitterInit`, `Encode(RAW)` ở `0xE07B5324..0xE07B53E4`),
   **không** gắn với menu.
5. **Đường đúng cho format 8: giữ nguyên "lossless thường" như code hiện tại**: `desc.type=0`,
   `desc[0x14]=12`, `desc[0x20]=tap_w`, `desc[0x2C]=0`. ROM không có check nào cấm bpp=12 ở profile 1.
   Nếu muốn **C-RAW lossy 12-bit thật** thì dùng `type 0x0D/0x0E/0x0F` + `bpp=12`. ROM có hỗ trợ
   đường này, nhưng nó chưa từng được chạy.

> Ghi chú về tên gọi: clip mốc `M11-0959.MLV` dùng `craw.desc_type=0` (mặc định, `mlv_lite.c:158`),
> tức **CtMode 0 / Dwt 0 / profile 1 = CRX lossless**, chứ không phải C-RAW lossy. "CRX 14-bit" đang
> chạy được hiện nay vốn đã là profile lossless thường.

---

## 2. Chuỗi gọi và cách dựng `cfg` (đã disasm lại)

```
ALGSMGR_StartEncode 0xE0A2D0EC  (chỉ memcpy n*0x58, kiểm n<=3, dispatch desc[0])
  └ worker: 0xE05E25B6
       ├ 0xE088263A(mgr+0x114, desc.type, &req+0x1C=id, &dwt, &req+0x2C=profile)   @0xE05E25EC
       ├ req+0x24 = desc.W/0x2110 + 1, ASSERT nếu ∉{1,2}                            @0xE05E2630..52
       └ algsmgrEncInit 0xE088280C(mgr, dwt, req)                                    @0xE05E265C
            └ CRawEncIni 0xE088F4BC(id, &cfg)  ("CRaw/AHD/CRawEnc.c" @0xE088F508)    @0xE0882934
                 ├ 0xE088F100  (plane/subband count, tile count ≤255)
                 ├ 0xE088F1E6  (phân bổ bộ nhớ)
                 └ 0xE088F3B0 → 0xE089BEF8 (tham số phần cứng, nhánh +2 bit)
  (type 0x10..0x16: worker 0xE05E2A70 → 0xE0882946 → 0xE08903C4, init thứ hai)
```

### 2.1 Bảng type → (id, Dwt, profile), hàm `0xE088263A`, đã kiểm từng nhánh

Giá trị khởi tạo `r0=0, r3=1, r6=3` (`0xE0882642..48`). Nếu `mgr+0x114 & 2` thì ép Dwt=3
(`0xE08826C0..CA`). Nếu profile bằng 3 thì đổi thành 5 (`0xE08826CC..D4`).

| desc.type | id (req+0x1C) | Dwt | profile (req+0x2C) | CtMode (algsmgrEncInit) | Đường init |
|---|---|---|---|---|---|
| 0 | 0 | 0 | 1 | 0 | `0xE088280C` |
| 1 | 1 | 0 | 1 | 0 | 〃 |
| 2 / 3 | 2 / 3 | 3 | 5 | 0 | 〃 |
| 4 / 5 / 6 | 8 / 0xA / 0xB | 0 | 1 | 0 | 〃 |
| 7 / 8 | 0xC / 0xD | 3 | 5 | 0 | 〃 |
| 9 / 0xB | 0x12 / 0x14 | 0 | 1 | 0 | 〃 |
| 0xA / 0xC | 0x13 / 0x15 | 3 | 5 | 0 | 〃 |
| **0xD / 0xE / 0xF** | **0x16 / 0x17 / 0x18** | **3** | **5** | **3 (C-RAW)** | 〃 |
| 0x10, 0x14, 0x15, 0x16 | 0x1B | 3 | **0x11** | 3 (hằng, `0xE08829D0`) | `0xE0882946` |
| 0x11 | 0x1C | 3 | 0x11 | 3 | 〃 |
| 0x12 / 0x13 | 0x1B / 0x1C | 3 | **0x13** | 3 | 〃 |
| khác | ASSERT `0x577` (`0xE08826B0..BC`) | | | | |

CtMode được tính ở `0xE08828CA..0xE08828DE`: type ≤0xC thì 0, 0xD..0xF thì 3, >0xF thì ASSERT `0x608`.

### 2.2 Cấu trúc `cfg` mà `algsmgrEncInit` dựng (cfg = `sp+0x18`)

| cfg | Nguồn | Địa chỉ | Tên trong log `CRawEncIni` |
|---|---|---|---|
| +0x00 | desc+0x04 (W) | `0xE088283C..44` | F |
| +0x04 | desc+0x08 (H) | `0xE0882848..4A` | |
| +0x08 | W / req+0x24 (tile W) | `0xE088284C..54` | T |
| +0x0C | H (tile H) | `0xE0882858..60` | |
| +0x10 (u8) | desc+0x14 (**bpp**) | `0xE0882864..66` | `Bit%d` |
| +0x11 (u8) | 2 nếu Dwt≠0, ngược lại 1 | `0xE088286A..6E`, `0xE088289C` | |
| +0x14 | 0 ("Co"; 0 ⇒ 4 plane CFA) | `0xE0882874`, `0xE088F186..BA` | `Co%d` |
| +0x18 | Dwt (r1 của EncInit) | `0xE0882874` | `Dwt%d` |
| +0x2C | CtMode 0/3 | `0xE08828CA..DE` | `Ct%d` |
| +0x30 | desc+0x24 | `0xE0882886..8A` | |
| +0x34 | req+0x2C (profile 1/5) | `0xE08828BE..C2` | |
| +0x38 | 0x10 (hằng) | `0xE08828C4..C6` | |
| +0x64 (u16) | desc+0x20 × bpp / 8 (line bytes) | `0xE08828A4..B6` | |

Chuỗi log: `EncIni:Id%dF%d/%dT%d/%d` và `Bit%dDwt%dCo%dCt%d` (`0xE088F9B4..`, in ở `0xE088F5C4..EC`).

---

## 3. Kiểm tra trong ROM với profile lossless thường, bpp=12

Đây là **toàn bộ** các check mà một descriptor type 0 sẽ đi qua (đều là ASSERT, tức crash task algsmgr,
**sau khi** `StartEncode` đã trả 0):

| # | Địa chỉ | Điều kiện để **qua** | Với format 8 (tap 2064×N, bpp 12) |
|---|---|---|---|
| 1 | `0xE0A2D112..14` | n ≤ 3 | n=1 ✔ |
| 2 | `0xE05E2630..52` | `W/0x2110+1 ∈ {1,2}` ⇒ W < 16928 | ✔ |
| 3 | `0xE08826B0` | type có trong bảng | 0 ✔ |
| 4 | `0xE08828D6..EC` | type ≤ 0xF | ✔ |
| 5 | `0xE088F4DE..EC` | id < `[0x2BEC4]+0x1A` (số encoder) | id 0 ✔ |
| 6 | `0xE088F4FE..04` | **Dwt < 4** | 0 (hoặc 3 nếu `mgr+0x114&2`) ✔ |
| 7 | `0xE088F554..58` | **bpp ≥ 8** (không có cận trên) | 12 ✔ |
| 8 | `0xE088F56A..6E` | **tileW ≥ 44** (`bhs` bỏ qua assert) | ✔ |
| 9 | `0xE088F580..84` | **tileH ≥ 44** | ✔ |
| 10 | `0xE088F596..B2` | nếu profile==0x13 thì CtMode==3, bpp==14, cfg+0x38==0x10, cfg+0x50==1 | profile 1, **bỏ qua** |
| 11 | `0xE088F158..70` | ceil(W/tileW) ≤ 255, ceil(H/tileH) ≤ 255 | 1×1 ✔ |
| 12 | `0xE088F11C..2A` | CtMode ∈ {0,3} | 0 ✔ |
| 13 | `0xE088F1FA..08` | 8 chia hết cho số tile | 1 ✔ |
| 14 | `0xE088F3D0..E2` | cfg+0x38 ∈ {0x10, 0x20} | 0x10 (hằng) ✔ |

**Đính chính `CRX_DESC_R8_LAYOUT.md` §4.1:** ở đó ghi "tile < 44". Thực tế là `cmp #0x2c; bhs ok`,
tức cần **≥ 44**. Ngoài ra `+0x18` của cfg là **mức DWT**, không phải field bị bỏ trống.

Phía bộ giải mã (`Parse`, `0xE089B94A`, gọi từ `CRaw.c` `0xE088DC92`) có cùng bộ check:
`DwtLv%dERR`, `BitDepth%dERR` (bpp<8), `TileW%dERR`, `TileH%dERR` (`0xE089B9C2..E6`). Tức là
decoder trong máy cũng nhận bpp=12.

`EncSet` (`0xE088223E..0xE0882360`, chạy mỗi frame) **không** đọc bpp và không có check hình học nào.
Nó chỉ lấy địa chỉ `+0x18/+0x1C`, các offset `+0x34/+0x36/+0x3C/+0x40`, và
`x = (W/tiles)·tileIdx + desc+0x0C`, `y = desc+0x10`.

### 3.1 Phần cứng làm gì với bpp=12 (`0xE089BEF8`)

```
E089BF38  hw+0x08 = bpp            E089BF3C hw+0x09 = CtMode   E089BF48 hw+0x0C = profile
E089BF80  if CtMode==3:
E089BF86     if profile==0x11: if bpp∈{10,12} && hw+0x0F==0 → E089BFAC
E089BF8C     if profile∈{3,5}: if bpp==12              → E089BFAC
E089BFAC     if cfg+0x11 (Dwt≠0 ⇒ 2)==2 → E089C096
E089C096  hw+0x20 = 1 ; hw+0x21 = bpp+2          ; "mở rộng 12→14"
E089BFB2  (ngược lại) hw+0x20 = 0 ; hw+0x21 = bpp
E089BFBE..DC hw+0x1C = W·H·hw[0x21]/8           ; kích thước miền nội bộ
E089D30A..32 plane: +0x79=bpp, +0x7A=ext, +0x7B=hw[0x21]; qstep <<= (hw[0x21]-bpp)
```

⇒ Với **CtMode 0 (type 0) và bpp=12**: không mở rộng, encoder làm việc trực tiếp ở 12-bit (lossless).
Với **CtMode 3 (type 0xD..0xF) và bpp=12**: Canon tự nâng lên 14-bit nội bộ. Đây là đường "C-RAW 12-bit"
mà thư viện đã thiết kế sẵn.

---

## 4. Bảng field descriptor: 14-bit đã chạy so với các phương án 12-bit

`desc+0x48..0x54` do manager quản lý, luôn để 0. Cột "Canon 12-bit" là caller 2
(`0xE07C1E8C..0xE07C1EC2`; địa chỉ frame được vá mỗi lần ở `0xE07B5032..3A` từ bảng `0xE102F220`).

| Offset | Ý nghĩa (nơi tiêu thụ) | 14-bit đã chạy (fmt 6/7) | **12-bit lossless (fmt 8, khuyến nghị)** | 12-bit C-RAW lossy (thử nghiệm) | Canon 12-bit (caller 2, type 0x10) |
|---|---|---|---|---|---|
| +0x00 | type → id/Dwt/profile/CtMode (`0xE088263A`, `0xE08828CA`) | 0 | **0** | 0x0D / 0x0E / 0x0F | 0x10 (`0xE07C1E9C..A0`) |
| +0x04 | W → cfg+0x00 (`0xE088283C`) | w | tap_w | w | 0x1560 = 5472 (`0xE07C1EB4..B8`) |
| +0x08 | H → cfg+0x04/+0x0C (`0xE0882848`) | h | h | h | 0x0B46 = 2886 (`0xE07C1EAE..B2`) |
| +0x0C | x offset trong EncSet (`0xE088232E..44`) | 0 | 0 | 0 | 0 |
| +0x10 | y/EncSet+0xC (`0xE0882346..4C`) | 0 | 0 | 0 | 0 |
| +0x14 | **bpp** (ldrb, `0xE0882864`) | 14 | **12** | 12 | **12** (`0xE07C1EA2..A4`) |
| +0x18/+0x1C | địa chỉ IBus 64-bit của **nguồn** (`0xE088229E..A2`) | tap/slot | tap/slot | tap/slot | bảng `0xE102F220` |
| +0x20 | stride tính bằng **pixel**; line = ×bpp/8 (`0xE08828A4..B6`) | line·8/14 | **tap_w** (= xb·8/12) | tap_w | 0x1610 = 5648 (`0xE07C1EBA..C2`) |
| +0x24 | → cfg+0x30 (không bị kiểm) | 0 | 0 | 0 | 0 |
| +0x28 | chỉ dùng cho type ≥0x10 (`0xE08829FC..0xE0882A06`) | 0 | 0 | 0 | 0 |
| +0x2C | chỉ dùng cho type ≥0x10: tham số rate (bảng 2600/2100/2000/1800/…/210, `0xE0881D5E`) | 0 | **0** | 0 | 0x176A (`0xE07C1EA6..AA`) |
| +0x30 | type ≥0x10 không thuộc {0x10,0x12,0x14,0x15,0x16} → cfg+0x50 (`0xE0882A2A..3A`); còn lại cfg+0x50=1 (`0xE0882B48`) | 0 | 0 | 0 | 0 (không dùng) |
| +0x34/+0x36/+0x3C/+0x40 | offset theo dòng trong EncSet (`0xE08822B0..0E`) | 0 | 0 | 0 | 0 |
| +0x44 | cờ, chỉ được log | 0 | 0 | 0 | 0 |
| → id / flag | `mgr+0x1A8+4·id` (`0xE0882820..28`, `0xE0882938..3E`) | id 0 | id 0 | 0x16..0x18 | 0x1B |
| → CtMode/Dwt/profile | | 0/0/1 | 0/0/1 | **3/3/5** | 3/3/0x11 |
| → depth nội bộ hw+0x21 | `0xE089BFB8` / `0xE089C09E` | 14 | **12** | **14 (+2)** | **14 (+2)** |

Vì sao **không** nên bắt chước caller 2 (type 0x10):
- Đi qua init thứ hai, có rate control (`0xE0881D5E` tra bảng bitrate theo `+0x2C`, `0xE08814A8` theo `+0x28`).
  Header đi theo nhánh profile 0x11 (`0xE089D35C → 0xE089D200`), StartEncode đặt `request+0x50=0x64`.
- `crx_type_to_id()` (`craw_crx.c:525`) hiện từ chối type >0xF, và việc này **đúng** vì type >0xF
  ở `algsmgrEncInit` sẽ ASSERT. Muốn dùng type 0x10 thì phải xử lý worker `0xE05E2A70`, init flag
  id 0x1B, cùng các tham số rate mà ta chưa hiểu.
- Đó là test harness, không có bằng chứng Canon gọi nó khi dùng máy bình thường.

---

## 5. Code ta: đúng gì, thiếu gì cho format 8

Đã đúng theo ROM:
- `desc[0]=crx_desc_type=0`, và refuse nếu khác 0 (`mlv_lite.c:4253`) ⇒ CtMode 0 / profile 1.
- `desc[5]=crx_enc_bpp=src_bpp=12` (`craw_crx.c:624-625,831`).
- `desc[8]=crx_line*8/12=tap_w` khi `craw.desc_word8=0` (`craw_crx.c:835-836`), nhất quán với check
  `want_xb = tap_w*12/8` (`mlv_lite.c:4365-4366`).
- `desc[11]=0` (`craw_crx.c:842`): +0x2C không được dùng với type ≤0xF ⇒ an toàn.
- Init flag `mgr+0x1A8+4·id(0)` (`craw_crx.c:597`) khớp `0xE0882820..28`.

Còn thiếu hoặc sai (không chặn ROM, nhưng ảnh hưởng tới bằng chứng):
1. `mlv_lite.c:4275` vẫn in cứng `bpp=14` trong dòng `C-RAW geometry`. Cần in `crx_src_bpp_now`.
2. **Bố cục bit của pack `0x11` so với cách encoder unpack 12-bit**: ROM chỉ cho biết line bytes =
   `stride·12/8` (`0xE08828A4..B6`). Thứ tự bit/byte của 12-bit packed mà encoder mong đợi **không**
   suy ra được tĩnh. Chỉ decode một clip mới trả lời được câu này. Nếu sai, ảnh sẽ thành rác có cấu trúc
   (sọc/nhiễu theo chu kỳ 2 px), chứ không gây crash.
3. **nBits trong header CMP1**: với CtMode 0 thì hw+0x08 = hw+0x21 = 12, nên header **SUY LUẬN** sẽ
   ghi 12. Bộ giải mã (crx2mlv/MLVApp) phải đọc bpp từ header hoặc RAWI, không được giả định 14.
   Black/white phải scale `/4` (đã làm ở `mlv_lite.c` theo `CLAUDE_REVIEW_CRX12BIT_EXP.md` e5).
4. `mgr+0x114 & 2` ép Dwt=3 cho **mọi** type (`0xE08826C0..CA`). Với type 0 thì CtMode vẫn là 0,
   nên không bị mở rộng +2. Tuy vậy cfg+0x11 sẽ thành 2 và codec sẽ chạy wavelet 3 mức. Nên **log
   `RD32(mgr+0x114)`** trong `CRAW_TEST.LOG` để biết clip thật sự chạy ở Dwt 0 hay 3.
5. Điều kiện tiên quyết vẫn như cũ: RAW 12-bit **không nén** (format 1) phải decode sạch trước. Nếu
   không, ta không phân biệt được lỗi do tap hay do encoder.

Nếu muốn thử **C-RAW lossy 12-bit** (phương án cột 5): `craw.desc_type=0x0E` + nguồn 12-bit thật.
Code hiện tại **chặn** tổ hợp này ở format 8 (`mlv_lite.c:4253`). Muốn thử thì phải nới check đó
cho riêng type 0xD..0xF và giữ `desc_word8=0`. ROM chấp nhận (§3.1), nhưng chưa có bằng chứng
phần cứng nào, và output sẽ là lossy (qstep ×4 trong miền 14-bit).

---

## 6. Đã grep/disasm những gì

- Chuỗi: `C-?RAW`, `CRaw`, `[Bb]it ?[Dd]epth`, `12[Bb]it`, `12bit`, `14bit`, `10bit`, `RawBit`, `BitNum`,
  `nBits`, `CMP1`, `Crx`, `CRX` trên 32 MB đầu. Không có chuỗi menu nào cho bit depth của RAW.
- Quét BL/BLX toàn ROM tìm caller của `0xE0A2D0EC` (2 caller: `0xE05AF904`, `0xE07B50CE`),
  `0xE088280C` (`0xE05E265C`), `0xE0882946` (`0xE05E2BBA`), `0xE088263A` (`0xE05E25EC`,
  `0xE05E2A70`, `0xE05E31EC`), `0xE088F4BC` (chỉ `0xE0882934`), `0xE089BEF8` (chỉ `0xE088F460`),
  `0xE088F100` (`0xE088F5F6`, `0xE0890456`).
- **Chưa tìm được** nơi ghi `obj+0xE8` (bpp) của caller 1 (`EncDrvWrapperRaw`, đường
  `MovieDriverWrapper/Prima`). Không có `str` nào tới offset đó trong module `0xE05AC000..0xE05B2000`;
  các `memcpy` trong module đều không phủ `+0xD0..+0xE8`. Vì vậy không chứng minh được Canon có gửi
  bpp=12 ở đường người dùng hay không.
- `FA_SetCRawBitNum` (`0xE013D61C`) ghi `[0x18694]`. Literal `0x18694` chỉ có một pool
  (`0xE013D9B8`), và trong module FA không có lệnh nào đọc offset +0.
- Script disasm nằm ngoài repo (`/tmp/craw12/`), không có file nào trong repo bị sửa ngoài tài liệu này.

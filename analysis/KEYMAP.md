# Bản đồ GUI command của Canon EOS R8 (giải mã từ `gang100.bin`)

Tất cả số liệu dưới đây **đọc trực tiếp từ ROM R8 1.5.0** và **verify bằng ảnh chụp**
trong QEMU. Không có giá trị nào là phỏng đoán.

---

## 1. Nguồn gốc bảng mã

`ConvertKeyEventToGuiCommand` @ `0xE082BC44` chuyển **mã phím phần cứng** thành
**GUI command**. Hai bảng nhảy (TBB):

* Bảng 1 @ `0xE082BC70` — cho phím `0x809..0x822` (26 entry)
* Bảng 2 @ `0xE082BCAA` — cho phím `0x824..0x83A`

Kết quả giải mã:

| Mã phím | GUI cmd | Mã phím | GUI cmd |
|---|---|---|---|
| `0x809` | `0x3C` | `0x815` | `0x7F` |
| `0x80A` | `0x3D` | `0x816` | `0x7E` |
| `0x80B` | `0x3E` | `0x817` | `0x78` |
| `0x80C` | `0x3F` | `0x818` | `0x7A` |
| `0x80D` | `0x40` | `0x819` | `0x7C` |
| `0x80E` | `0x41` | `0x81A` | `0x76` |
| `0x80F` | `0x42` | `0x81B` | **`0x01`** |
| `0x810` | `0x43` | `0x81C` | `0x00` |
| `0x811` | `0x79` | `0x81D` | `0x03` |
| `0x812` | `0x7B` | `0x81E` | **`0x02`** |
| `0x813` | `0x7D` | `0x81F` | `0x05` |
| `0x814` | `0x77` | `0x820` | `0x04` |
| | | `0x821` | `0x07` |
| | | `0x822` | `0x06` |

Bảng 2 (từ `0x824`): `0x09`, `0x81`, `0x82`, `0x84`, `0x86`, `0x88`, `0x85`, …

---

## 2. Tác dụng đã VERIFY (bằng ảnh)

| GUI cmd | Tác dụng | Bằng chứng |
|---|---|---|
| **`0x01`** | **con trỏ XUỐNG 1 dòng** | `frame_kb_arrow_down.png` |
| **`0x02`** | **con trỏ LÊN 1 dòng** (wrap ở đầu) | sig quay lại đúng trạng thái cũ |
| `0x0A` | **SET** — mở panel/dropdown | `frame_kb_movie_size.png` |
| `0x0C` | **BACK** — đóng panel | quay về menu chính |
| `0x08` | tab TRƯỚC | `frame_kb_tab_prev.png` (tab 8) |
| `0x09` | tab KẾ | `frame_kb_tab_next.png` (tab AF) |
| `0x3C` | sub-tab kế | sub-tab 6 của AF |
| `0x3E` | panel chi tiết | "Servo AF Case 1..4" |
| `0x7C` | trang AF sub 3 | "One-Shot AF release prior." |
| `0x7F` | mở dropdown | giống SET |

## 2b. `0x04` / `0x05` — ĐỔI GIÁ TRỊ (không phải "không có tác dụng")

Test từ danh sách Menu thì không thấy gì, nhưng khi **panel giá trị đang mở**:

| Chuỗi | Kết quả trên panel "Movie rec. size" |
|---|---|
| `0x0A` (mở panel) | `3840x2160 29.97fps` / `Standard (IPB)` |
| `0x04` | **`1920x1080 59.94fps`** |
| `0x05` | **`3840x2160 29.97fps`** |
| `0x04` ×3 | mỗi lần một giá trị khác (pixel text 1640/1624/1636) |

⇒ **`0x04` = tăng/tiếp, `0x05` = giảm/lùi.** Đã gắn: `→`=0x04, `←`=0x05.

## 2c. Màn hình chụp ảnh (OLC) **KHÔNG** phản ứng với bất kỳ command nào
Đã test `0x01,0x02,0x04,0x05,0x0A,0x0C` với stub đã cài (`R8_KB=1`):
**cả 6 frame giống hệt** (`2199cfc78d`).
⇒ App Quick Control dùng **input path riêng**, không qua bảng command của Menu.
Vì vậy `INFO` và các phím chỉnh thông số trên màn hình chụp **không lấy được** bằng
cách inject command.

## 3. Tác dụng đã verify là **KHÔNG đổi gì** (trên Menu chính)
`0x00`, `0x04`, `0x05`, `0x06`, `0x07`, `0x76`, `0x7A`, `0x7B`,
`0x3D`, `0x3F`, `0x42`, `0x43`, `0x81`, `0x83`, `0x87`

## 4. KẾT LUẬN QUAN TRỌNG: `Q` / `INFO` / `MENU-thoát` **không nằm trong bảng này**

Đã quét **toàn bộ** không gian command (`0x00..0x0F`, `0x3C..0x43`, `0x76..0x7F`,
`0x81..0x88`) — tất cả đều là **điều hướng trong Menu**.

`Q`, `INFO`, `MENU` (thoát ra màn hình chụp) là nút **cấp ứng dụng**, được xử lý bởi
app chụp ảnh, **không** đi qua `ConvertKeyEventToGuiCommand` của Menu.

⇒ Muốn có `Q`/`INFO`/`MENU` phải **gọi thẳng hàm khởi động app**:
```
StartMenuMain       0xE0B1C69A
StartShootOlcApp    0xE09E24FA
StartLiveViewApp    0xE064B4F6
```
Việc này cần thêm 1 stub gọi hàm (khác cơ chế post-event hiện tại) — chưa làm.

## 5. Cái đã có trên Mac (dùng được ngay)

```bash
./scripts/run_r8_live.sh          # Menu
./scripts/run_r8_live.sh olc      # Quick Control HUD
```

| Phím | Tác dụng |
|---|---|
| `↑` `↓` | di chuyển con trỏ |
| `Enter` | SET (mở mục) |
| `Esc` | BACK |
| `[` `]` | tab trước / kế |
| `1`…`9`, `0` | nhảy thẳng tab |
| `F12` | chụp màn hình → `/tmp/r8_kb_0x<nn>.ppm` |

## 6. Cái chưa có

| Hạng mục | Vì sao |
|---|---|
| `←` `→` trong Menu | command tương ứng không có tác dụng đã đo được |
| `Q`, `INFO`, `MENU` | nút cấp app, cần stub gọi `StartXxxApp` |
| Màn hình chụp có ảnh nền | cần mô phỏng pipeline ảnh cảm biến (YUV) |

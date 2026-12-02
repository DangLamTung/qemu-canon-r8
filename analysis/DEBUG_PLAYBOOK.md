# Playbook & Skill Notes — Bài học thực chiến từ quá trình debug QEMU EOS R8

Tài liệu này tổng hợp **đúng các lỗi thực tế đã xảy ra** trong quá trình reverse-engineering & debug firmware Canon EOS R8 (DIGIC X) trong QEMU, cùng nguyên tắc bắt buộc để tránh lặp lại.

---

## 1. Quy tắc kiểm chứng trước khi kết luận ("Không được tự lừa mình")

### 1.1. Luôn xác nhận **code/probe của mình THỰC SỰ ĐÃ CHẠY** trước khi kết luận "không có tác dụng"
- **Lỗi đã gặp (Vòng 101–111, Đường A):** Gắn stub inject vào `msg_queue_receive`, rồi chạy 9 vòng kết luận "mã phím X không có tác dụng" — trong khi `GuiMainTask` bị block vĩnh viễn khi idle nên **stub chưa từng chạy 1 lần nào**.
- **Quy tắc:** Mọi stub/hook mới phải có **counter hoặc marker sống** (ví dụ ghi `0xABCD → 0xBEEF` vào RAM, hoặc in log 1 lần khi vào hàm). Nếu `hits == 0` thì **chỉ được kết luận "hook chưa chạy"**, tuyệt đối không kết luận về logic bên trong.

### 1.2. Luôn xác nhận **dữ liệu đo được là MỚI** (không phải file cũ / dump 1 lần)
- **Lỗi đã gặp (Bước 2.2, Keyboard `R8_KB`):** `R8_DUMP_NATIVE` chỉ dump `/tmp/r8_native_fb.ppm` **đúng 1 lần tại `t = 6s`** (`static int dumped_native__`). Script test đợi `13s` mới gửi `sendkey`, rồi đem so hash file `.ppm` chụp từ **5 giây trước khi bấm phím** → tưởng phím không đổi trang và chế thêm heartbeat làm tràn `msg_queue` (assert `0xE083F4E9`).
- **Quy tắc:** Khi test tác động runtime (phím, poke, switch tab), **không đọc file dump 1-shot lúc boot**. Đo trực tiếp bằng chữ ký framebuffer tại thời điểm *sau* sự kiện (`r8_marv_sig()` sau `t_event + 500ms`), hoặc xoá file cũ trước khi dump lại.

### 1.3. Luôn kiểm tra **build có thực sự biên dịch thành công** trước khi chạy binary
- **Lỗi đã gặp (Bước 1.1 & 2.2):** `ninja` báo lỗi compile (`undeclared identifier`, `too many arguments`), nhưng script bash vẫn chạy tiếp `./qemu-system-arm` **bản binary cũ trước khi sửa** rồi đọc log của bản cũ để suy luận.
- **Quy tắc:** Luôn nối lệnh bằng `&&` hoặc dừng ngay khi `[exit code: N]` khác 0. Không chạy test nếu bước build chưa `exit 0`.

### 1.4. Kiểm tra đủ cờ môi trường khi chạy trace
- **Lỗi đã gặp:** Quên bật `R8_SEQTRACE=1` hoặc thiếu `-d nochain` (TCG block chaining bỏ qua hook PC) → log trace ra `0 hits` rồi kết luận sai rằng hàm không chạy.
- **Quy tắc:** Trace theo PC trong `cpu-exec.c` **bắt buộc** đi kèm `-d nochain -D /dev/null` và đúng biến env bật trace.

---

## 2. Kỹ năng viết code & sửa ROM an toàn

### 2.1. KHÔNG BAO GIỜ gõ tay machine code ARM/Thumb
- **Lỗi đã gặp (3 lần liên tiếp):** Đảo endian, tính sai offset `BL` (`0x10` vs `0x0F`, `0x14` vs `0x0F`), nhảy lệch vào giữa chuỗi ASCII.
- **Quy tắc:** Luôn viết file `.s` thật, assemble bằng `arm-none-eabi-as`/`ld`/`objcopy` qua `scripts/embed_stub.py`, và **tự động disassemble lại + đối chiếu mọi đích `BL`** trước khi nhúng vào C.

### 2.2. Phân biệt rõ địa chỉ **ROM (`0xE0xxxxxx`)** và **RAM (`0x00xxxxxx`)**
- **Lỗi đã gặp:** Đọc `r8_ldl(0xB770A0)` (RAM) thay vì `0xE0B770A0` (ROM) và đọc `0x009E264C` thay vì `0x0001EC70` → ra dữ liệu rác.
- **Quy tắc:** Khi đọc literal pool trong ROM (`ldr rX, [pc, #imm]`), địa chỉ pool là `0xE0xxxxxx`, còn *giá trị nằm trong pool* mới là địa chỉ biến RAM `0x00xxxxxx`.

### 2.3. Kiểm tra kích thước mảng & biên dữ liệu trước khi dùng
- **Lỗi đã gặp:** Khai báo `uint32_t hdr[8]` rồi đọc `hdr[8]` (out-of-bounds) → `mh` nhận giá trị rác → hàm return sớm im lặng, mất 3 lần chạy debug.
- **Quy tắc:** Bật `-Wall` / kiểm tra warning của `r8.c` và `cpu-exec.c` sau mỗi lần sửa; nếu `hdr[k]` được dùng thì mảng phải có kích thước `>= k + 1`.

---

## 3. Kỹ năng dịch ngược định dạng nhị phân & đồ họa (tránh kết luận "blocked" oan)

### 3.1. Đối chiếu chuẩn công nghiệp trước khi kết luận "định dạng độc quyền không giải mã được"
- **Lỗi đã gặp (Đường B, Vòng 9–10):** Đánh dấu `blocked` vì nghĩ `AAA0/AAA1` là opcode độc quyền không giải mã được (do đọc nhầm `AAA1` theo từng cặp `(x,y)` nên thấy `count=12, 7` "không khớp 6 và 3 điểm").
- **Thực tế:** Đó là **chuẩn Khronos OpenVG 1.1 (`VGPathSegment`)** đúng từng byte:
  - `0x00` CLOSE (0), `0x02` MOVE (2), `0x04` LINE (2), `0x06` HLINE (1), `0x08` VLINE (1), `0x0A` QUAD (4), `0x0C` CUBIC (6); bit 0 (`op & 1`) là `_REL`.
  - `AAA1` là mảng **`int16_t` scalar** (fixed-point `<<2`), không phải mảng cặp điểm!
- **Quy tắc:** Khi thấy chuỗi opcode chẵn `0x00/0x02/0x04/0x06/0x08/0x0A/0x0C` đi kèm mảng toạ độ và số lượng phần tử lẻ (như `7`), **kiểm tra tổng số scalar theo bảng chuẩn OpenVG/SVG ngay lập tức**.

### 3.2. Kiểm tra ranh giới bản ghi (terminator) để không đọc tràn dữ liệu
- **Lỗi đã gặp (Vòng 11–17):** Lấy `size = hdr[7]` (7200B) thay vì `hdr[1]` (252B) trong sprite `0x000C9999` → parser đọc tràn qua terminator `0xEEEE/0xFFFF` sang ~20 sprite kế tiếp trong ROM rồi vẽ chồng thành blob trắng khổng lồ. Mất 7 vòng đi sửa triệu chứng (guard/clip/origin/subdivision) thay vì soi header.
- **Quy tắc:** Khi gặp hiện tượng "vẽ ra hình lạ / blob khổng lồ", **kiểm tra đầu tiên là byte kết thúc của 1 record** (`hdr[1]` vs vị trí `0xEEEE/0xFFFF` / magic kế tiếp `0x000C9999`), không đi vá bằng heuristic trước.

### 3.3. Kiểm tra ý nghĩa từng trường header bằng cách so sánh chéo ≥5 mẫu
- **Lỗi đã gặp:** Tưởng `hdr[4]×hdr[5]` là `width×height` của canvas (vì tình cờ gần khớp ở 1 icon nhỏ), nhưng thực chất đó là độ dài byte; canvas thật nằm ở `hdr[9] >> 18 × hdr[10] >> 18`. Hậu quả là icon phức tạp (nhiều byte) bị thu nhỏ 2–6 lần và chữ bị overlap.
- **Quy tắc:** Một giả thuyết về trường header chỉ hợp lệ khi **khớp trên ít nhất 5 mẫu có kích thước/độ phức tạp rất khác nhau** (nhỏ 250B, lớn 1400B, chữ dài, khung vuông).

### 3.4. Kiểm tra tài nguyên đã có sẵn trong repo trước khi nói "không có để đối chiếu"
- **Lỗi đã gặp:** Kết luận "không có firmware Zico Xtensa trong repo" trong khi `Graphic::JediShapeRenderer` nằm sẵn trong `gang100.bin` tại `0xE1E328BD`.
- **Quy tắc:** Luôn `grep`/tìm chuỗi trong ROM/repo trước khi khẳng định thiếu dữ liệu đầu vào.

---

## 4. Kỹ năng đồ họa vector 2D (tái dùng trực tiếp)

1. **Đục lỗ (even-odd) bắt buộc gom toàn bộ subpath của 1 path vào chung 1 edge-list** rồi mới scanline fill 1 lần. Fill rời từng `MOVE..CLOSE` sẽ làm mất lỗ (ống kính camera, khung TV icon Play).
2. **Tách bảng dữ liệu khỏi lệnh vẽ:** Sprite dạng display-list lưu riêng `paints[]` (`0xBBB1`) và `paths[]` (`0xAAA0/0xAAA1`), rồi lệnh vẽ (`0xAAAC`) mới bind `(paint_id, path_id)` theo đúng thứ tự lớp. Không ghi đè `color` hay dồn path khi đang parse.
3. **Thất bại thực nghiệm → revert ngay:** Khi thử `0x2222` làm stroke width thấy `nonzero_rgb` tăng vọt + blob quay lại → tắt/xoá ngay thay vì giữ lại gây nhiễu bước sau.

---

## 5. Checklist bắt buộc sau MỖI step không ra kết quả

Khi một thay đổi không cho kết quả như dự đoán, **DỪNG và kiểm tra đúng 5 câu này theo thứ tự** (mất < 1 phút, tránh đi sai hàng chục bước):

1. Build có thực sự **exit 0** (binary vừa chạy có phải bản mới nhất)?
2. Code/hook mới có **thực sự được thực thi** (`hits > 0`)?
3. File/log/ảnh đang kiểm tra có phải **tạo SAU thời điểm sự kiện** (không phải dữ liệu cũ / dump 1-shot)?
4. Cờ môi trường & `-d nochain` đã bật đúng chưa?
5. Dữ liệu đầu vào (địa chỉ RAM/ROM, độ dài record `size`, kích thước mảng) có khớp **≥3 mẫu độc lập** chưa?


---

## 6. KHÔNG xoá code C bằng regex khớp ngoặc (sự cố Vòng 32)

**Đã gặp:** Dùng `re.search(r"    /\* R8_T100C:.*?\n    \}\n", src, re.S)` để xoá một probe.
Mẫu `\n    }\n` (4 dấu cách) khớp với **dấu đóng của một khối lớn ở xa**, nên lệnh xoá
nuốt mất ~200 dòng: khối service bàn phím, sig reporter, driver `R8_KEYSWEEP`,
và làm mất 1 `}` đóng hàm → build lỗi hàng loạt.

**Quy tắc:**
1. **Không** dùng regex có `.*?` + mẫu ngoặc để xoá khối C.
2. Xoá theo **số dòng cụ thể** (sau khi đã `read` đúng vùng), hoặc dùng `edit` với
   `old_string` **đầy đủ và duy nhất**.
3. **Build ngay sau mỗi lần xoá** — lỗi ngoặc lộ ra tức thì.
4. Trước khi xoá lớn: ghi lại `wc -l` để biết mình mất bao nhiêu dòng.

**Cách tìm chỗ thiếu ngoặc khi đã lỡ:** đọc dòng báo lỗi đầu tiên của compiler
(`function declared in block scope`), rồi dò ngược về prototype/khai báo file-scope
gần nhất để tìm hàm chưa đóng.

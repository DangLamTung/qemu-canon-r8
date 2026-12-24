# Đã sửa và push các lỗi của PR #20, nhưng chưa chạy trên máy thật

Lỗi xé ảnh, EDMAC timeout, log bị ghi đè và đơn vị tốc độ đều đã có bản sửa trong [PR #20](https://github.com/DangLamTung/magic-lantern-r8_build150/pull/20). Code build được, nạp và mở menu tốt trong QEMU. **Chưa nên merge:** QEMU không có sensor, encoder hay EDMAC, nên chỉ máy thật mới cho biết ảnh đã hết xé chưa.

Tôi không động vào thẻ và không đăng comment nào lên PR.

## 1. Đã sửa gì

### Xé ảnh (lỗi chặn merge)
- **Cách sửa:** ML đặt dấu ở từ dữ liệu cuối cùng của vùng crop. Encoder chỉ bắt đầu khi sensor đã ghi đè dấu đó.
- **Giới hạn:** chờ tối đa 15 ms tính từ vsync. Quá hạn thì frame thành khối `NULL` và số thứ tự vẫn giữ nguyên. Năm frame liên tiếp quá hạn thì dừng clip và báo lỗi.
- **Chống nhận nhầm dấu cũ:** sau khi rớt hoặc bỏ qua frame, một buffer bị ghi hai lần nên dấu không còn đáng tin. Những frame đó chờ bằng thời gian dài nhất đã đo trong clip, cộng 3 ms.
- **Nhịp quay:** tôi ước tính sensor ghi xong khoảng 3–7 ms sau vsync. Nén và copy mất tối đa 10 ms, nên vẫn vừa 40 ms của 25p. Trong lúc chờ, task nén chiếm CPU vài ms mỗi frame.

### EDMAC timeout
- **Thời gian chờ:** giảm từ 200 ms xuống 30 ms, cộng 1 ms cho mỗi 256 KB. Phần này nằm trong core và áp dụng cho mọi lần copy bằng EDMAC.
- **Copy lại:** copy lỗi hoặc sai dữ liệu thì thử lại một lần rồi mới bỏ frame.
- **Kiểm tra mọi frame:** so từ đầu và từ cuối của từng khối. Khối nào nằm ở DRAM Ch3 thì CPU không đọc trực tiếp được, nên log đếm riêng.
- **Log khi lỗi:** ghi lý do (`m2m_last_error`), số frame và trạng thái thanh ghi EDMAC.
- **Chưa biết:** vì sao lần copy đó bị treo. Bản sửa giảm thiệt hại và lấy thêm dữ liệu, chưa chữa tận gốc.

### Log và đơn vị
- **Log riêng từng clip:** clip `M23-1136.MLV` có `ML/LOGS/M23-1136.LOG`. `RAWREC.LOG` thêm một dòng cho mỗi clip. Cả hai đều ghi nối tiếp, không ghi đè.
- **`CRAW_TEST.LOG` không còn nữa:** nội dung của nó nằm trong log của từng clip.
- **Tốc độ:** công thức cũ sai khoảng 2,4%. Log giờ in cả MiB/s và MB/s. Màn hình và menu vẫn ghi "MB/s", nhưng số thật là MiB/s.

## 2. Đã kiểm tra

| Kiểm tra | Kết quả |
|---|---|
| Mô phỏng sensor và vsync, 2.000 frame mỗi kịch bản | 0 frame xé |
| Đối chứng: cùng mô phỏng, không chờ | Xé cả 2.000 frame |
| QEMU: core mới + sym mới + module mới | 2/2 lần tốt: `loaded=1 err=0`, menu mở, không crash |
| QEMU: core cũ + sym cũ + module mới | 1/1 lần tốt |
| Lint module và các test có sẵn trên máy tính | Đạt |

Mô phỏng còn giúp tôi tìm và sửa hai lỗi trong chính bản nháp của mình, đều ở trường hợp sensor xong quá muộn.

## 3. Commit và file

- **`4c394ce`** (code): `mlv_lite.c`, `crx_tail.h` (mới), `craw_crx.h`, `edmac-memcpy-dx.c`, `edmac-memcpy.h`, `test_crx_tail.c` (mới).
- **`f33fc7e`** (tài liệu): `README.md`, `CRAW_WRITE_NOTES.md`, `RAW_CRAW_CRX.md`.

Bộ file build từ `4c394ce`, nằm ở `/tmp/pr20fix_out/`. Thư mục này có thể mất khi khởi động lại máy tính:

| File | MD5 |
|---|---|
| `autoexec.bin` | `995df629a4215067a23882dbf0e2ce8c` |
| `R8_150.sym` | `ca2ee4d23aa63d3cb82b3702f03e239a` |
| `mlv_lite.mo` | `8d3ca14bbe41e0129b503f8eefd34338` |

**Phải chép cả ba file cùng lúc.** Core và sym lệch nhau sẽ crash. Module mới vẫn nạp được với cặp core và sym cũ, nhưng khi đó thời gian chờ vẫn là 200 ms và log không có thanh ghi EDMAC.

## 4. Hình học khung hình

Chế độ đọc 1:1 cho 6192×3496 điểm, gồm cả viền đen. Khung 3520×1980 được cắt từ điểm (1408, 806), không thu nhỏ. So với sensor 6000×4000:

| Khung | Crop theo chiều ngang |
|---|---|
| 3520×1980 | **1,70×** |
| 2560×1440 | 2,34× |
| 1920×1080 | 3,13× |

Với 3520×1980, ống 35 mm cho góc nhìn ngang như ống khoảng 60 mm. Tính theo đường chéo thì crop là 1,79×, vì khung 16:9 còn cắt bớt chiều cao của sensor 3:2.

## 5. Có quay được 3K RAW Open Gate bằng binning 2×2 không?

**Hiện tại không.** Đường RAW của R8 chỉ có các kiểu đọc 1×1, 3×3 và 3×6 theo tài liệu của repo:
- 2×2 sẽ cho khoảng 3096×2060, đúng cỡ 3K 3:2, nhưng chưa ai tìm thấy kiểu đọc này trên R8.
- 3×3 chỉ rộng 2064 điểm, tức khoảng 2K.
- Kiểu gộp hàng 2:1 và 3:1 có tồn tại, nhưng thuộc đường quay video Open Gate, không phải đường RAW.
- Khung rộng 3K từ kiểu đọc 1:1 thì quay được, nhưng là ảnh crop chứ không phải toàn sensor.

Muốn có 2×2 phải tìm cách lập trình lại sensor. Tôi chưa thấy bằng chứng là làm được, và cũng không viết code cho phần này.

## 6. Việc tiếp theo

1. Chép cả ba file lên thẻ.
2. Quay 4K 25p, tắt H.264 proxy và IS. Lia ngang đều qua các vạch dọc, 10 giây mỗi clip: 1080p 14/12/10-bit và 1440p 12-bit. **Đạt khi** không frame nào xé, và log ghi `timeouts 0`, `bad 0`, `late 0`.
3. Quay 3520×1980 12-bit ba lần đến khi tự dừng. Nếu lỗi copy lặp lại, xem số `repaired by 2nd copy` và dòng `first copy error`.
4. Gửi lại file MLV và `ML/LOGS/M*.LOG`.

**Còn chưa thử:** clip trên 1 phút, 24p/30p và `craw.lsb_step`. ISO và cân bằng trắng trong MLV vẫn bằng 0, tôi chưa sửa.

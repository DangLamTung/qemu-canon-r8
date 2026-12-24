# Review cuối PR #20 và chuẩn bị test 6K

## 1. Kết luận

- **Test 6K được ngay [H].** Tôi không thấy lỗi P0/P1 nào trong code chặn việc thử 6016×2516 12-bit. Quay hai clip 1080p kiểm tra trước, vì bản sửa xé ảnh chưa chạy trên máy thật lần nào.
- **Chưa merge PR #20.** GitHub báo merge được, nhưng chưa có clip nào từ máy thật chứng minh bản sửa.
- **Chưa dùng cho quay marketing chính thức** cho đến khi các clip thử đạt. Hiện 6K mới có 11 frame, 6016×3400 14-bit, quay bằng code cũ.
- **Tôi chưa kiểm tra được thẻ**, vì thẻ không gắn vào Mac lúc review. Bạn cần tự so MD5 (mục 4).

*[V] = đã kiểm chứng, [H] = suy luận có cơ sở, [U] = chưa biết.*

## 2. Review code ở HEAD `47e45b9`

| Phần | Kết quả |
|---|---|
| **Chờ sensor (chống xé)** | **[V, đọc code và mô phỏng]** Logic đúng. Có chờ: 0/2.000 frame xé ở mọi kịch bản. Không chờ: xé cả 2.000. |
| **EDMAC** | **[V, đọc code]** Lỗi thì copy lại một lần rồi mới bỏ frame. Mỗi khối được so từ đầu và từ cuối; khối ở DRAM Ch3 chỉ được đếm là "not verified". Nguyên nhân treo vẫn **[U]**. |
| **6016×2516** | **[V]** Bắt đầu ở (160, 538), hết ở cột 6176 và hàng 3054, nằm trong vùng ảnh thật. Rộng chia hết cho 32, cao chẵn, đúng pha Bayer. |
| **Buffer** | **[V, tính toán]** Slot tối đa 19,3 MB, frame dự kiến 9,6–10,3 MB, dưới trần ghi 32 MB. |
| **Số thứ tự frame** | **[V, đọc code]** Frame trễ để lại khoảng trống số. Frame hỏng thành khối `NULL`. Không ghi đè buffer đang nén. |
| **Menu** | **[V, QEMU]** Với CRX, menu Format chỉ còn `CRX size` và `Data format`. |
| **Config cũ** | **[V]** Thiếu key hoặc giá trị sai thì về 1920×1080. |
| **Sau `4c394ce`** | **[V]** Chỉ thêm phần chọn cỡ khung. Phần chống xé và EDMAC không đổi. |

**6K có kịp 40 ms mỗi frame không?** Tài liệu PR ghi 20–59 ms, nhưng đó là 6016×3400 14-bit với code cũ. Clip 3520 mới nén trung bình 3 ms, tối đa 7 ms. Nhân theo số pixel, 6016×2516 mất khoảng 11 ms nén và copy, xấu nhất khoảng 22 ms, cộng thời gian chờ sensor. Có khả năng kịp **[H]**; test sẽ trả lời.

**6016×3400 rủi ro hơn [H]:** khung này lấy đến hàng cuối của sensor nên phải chờ lâu hơn. Nếu vượt 15 ms, frame bị bỏ; năm frame liên tiếp thì clip tự dừng.

### Lỗi nhỏ, không chặn test
1. `raw.video.enabled = 1` trong cfg **không có tác dụng [V, QEMU]**. Phải bật RAW video bằng menu sau mỗi lần mở máy.
2. Dòng cuối của cfg **bị bỏ qua nếu thiếu xuống dòng [V, QEMU]**. Khi đó `crx_size = 4` lại thành 1920×1080.
3. `raw.standby_low_res = 0` trong cfg **không đổi cài đặt của Canon [V, đọc code]**. Nó chỉ là bản ghi nhớ của ML.
4. Menu vẫn ghi 12/10-bit "Untested on camera", dù đã quay được.
5. `CRX_TEST_GUIDE.md` đã cũ: sai vị trí menu, và `CRAW_TEST.LOG` không còn.

## 3. Bộ file build

Tôi build lại từ `b1f82dd`; commit sau đó chỉ sửa tài liệu.

| File | MD5 bản cần có | So với bản build lại |
|---|---|---|
| `autoexec.bin` | `a09ffbae624a5529c95cf1de3e3f4912` | Lệch 14 byte: giờ build và checksum |
| `R8_150.sym` | `ca2ee4d23aa63d3cb82b3702f03e239a` | Giống hệt |
| `mlv_lite.mo` | `b221152778ea5beb11c7aab1cd9e789c` | Giống hệt |

**[V]** Cả bộ chạy trong QEMU 3/3 lần: `loaded=1 err=0`, không crash, menu hiện đúng `6016x2516 2.39:1` và `12-bit CRX`. QEMU không có sensor hay encoder, nên không chứng minh được việc quay.

**Backup `pre_6k` chưa đủ để quay lui:** nó thiếu `autoexec.bin` ở gốc thẻ. Các bản build đang nằm trong `/tmp` và có thể mất. Hãy chép chúng ra trước:

```bash
cp -R /tmp/crx6k /tmp/pr20fix_out ~/Documents/
```

## 4. Chuẩn bị thẻ và máy

**Trên Mac**
1. Kiểm tra MD5 của cả ba file. Sai một file thì chép lại cả bộ:
```bash
md5 /Volumes/EOS_DIGITAL/autoexec.bin /Volumes/EOS_DIGITAL/ML/MODULES/{R8_150.sym,mlv_lite.mo}
```
2. Chỉ để `mlv_lite.en` bật.
3. Chừa ít nhất 15 GB trống. Mỗi clip 6K khoảng 1,5–2,5 GB.
4. Giữ `crx_size = 0` cho hai clip đầu. Nội dung `ML/SETTINGS/mlv_lite.cfg`, **nhớ xuống dòng ở cuối**:
```ini
raw.output_format = 7
raw.crx_size = 0
raw.standby_low_res = 0
craw.lsb_step = 0
raw.h264.proxy = 0
raw.pre-record = 0
raw.rec-trigger = 0
raw.dolly = 0
```
Các giá trị: `crx_size` 0 = 1080p, 3 = 6016×3400, **4 = 6016×2516**; `output_format` 7 = 12-bit, 8 = 10-bit.

**Trên máy ảnh**
1. Movie **4K 25p**, zoom LiveView 1x, tắt Digital IS và IS ống kính.
2. Đặt **Standby: Low res. = OFF** trong menu Canon.
3. Phơi sáng tay, ISO và cân bằng trắng cố định. Ghi lại hai số này, vì MLV đang lưu bằng 0.
4. Pin đầy.

**Trong menu ML, tab Movie**
1. Bật **RAW video ON**.
2. Mở **RAW debug → Sensor readout**: phải là **`6192x3496 (6K 1:1)`**. Nếu không, xem lại 4K và Standby.
3. Mở **Format**: chọn `12-bit CRX` và cỡ khung. Đóng menu, chờ vài giây rồi quay.

## 5. Kế hoạch test

Sau khi dừng, **đợi dòng "Flushing buffers" biến mất** rồi mới tắt máy hoặc mở nắp thẻ. Với 6K có thể mất khoảng 30 giây.

| # | Chế độ | Cách quay | Mục đích |
|---|---|---|---|
| 1 | 1080p 10-bit | 10 s, lia ngang đều qua vạch dọc | Clip trước bị xé rõ |
| 2 | 1440p 12-bit | 10 s, lia như trên | Như trên |
| 3 | **6016×2516 12-bit** | **3 s**, tự dừng | 6K có chạy không |
| 4 | 6016×2516 12-bit | 5 s, lia ngang | Xé và rớt frame |
| 5 | 6016×2516 12-bit | Đến khi tự dừng | Độ dài thật |
| 6 | 6016×2516 10-bit | Đến khi tự dừng | Phương án dài hơn |
| 7 | 6016×3400 12-bit | 3 s, tùy chọn | Chỉ thử khi 3–5 đạt |

Nếu clip 1–2 lỗi thì dừng, chưa thử 6K. Sau clip 3, xem log trước khi quay tiếp.

**Dự kiến cho 6016×2516 [H]:**

| | 12-bit | 10-bit |
|---|---|---|
| Mỗi frame | 9,6–10,3 MB | khoảng 5,5 MB |
| Dữ liệu vào | 240–258 MB/s | khoảng 138 MB/s |
| Thời lượng tối đa | **6–8 s**, 155–210 frame | **15–18 s** |

**Đọc `ML/LOGS/<tên clip>.LOG`:**

| Trường | Đạt | Không đạt |
|---|---|---|
| Dòng đầu | `6016x2516 12-bit … crop 160,538` | Số khác |
| `bad`, `too big`, `late` | Đều 0 | `late` tăng đều: máy không kịp 25p |
| `timeouts` | 0 | Lớn hơn 0: sensor xong quá muộn |
| `without mark` | Khoảng 1 | Nhiều: các frame đó chỉ chờ theo thời gian ước tính |
| `sensor wait … max` | Dưới 12.000 µs | Gần 15.000 µs |
| `vsync to done … max` | Dưới 35 ms | Trên 40 ms |
| `copy errors` | 0. Có lỗi nhưng `repaired` thì tạm chấp nhận | Lỗi không sửa được |
| `double buffering` | `ok` | `FAILED` |
| `reason` | `no free slot` ở clip 5–6 là **bình thường** | `sensor data incomplete`, `encoder timeout` |

Log sạch chưa đủ: phải giải mã clip và xem từng frame có bị xé không.

**Dừng test ngay** nếu máy treo, có `CRASH*.LOG` mới, hoặc `encoder timeout`. Nếu treo, tháo pin và giữ nguyên thẻ.

**Gửi lại:** các file MLV, `ML/LOGS/M*.LOG`, `RAWREC.LOG`, `MODULES.LOG`, mọi `CRASH*`/`CRDM*` mới, cùng ISO, cân bằng trắng và tốc độ màn trập.

## 6. PR #20 và rủi ro còn lại

**Merge khi:** clip 1–2 hết xé, clip 3–5 giải mã được với `late 0` và `bad 0`, và một clip 1080p 12-bit dài 3 phút không rớt frame.

PR #20 nhắm vào nhánh `chore/module-review-docs` (PR #19), không phải `main`. Muốn vào `main` thì phải merge cả PR #19. PR cũng không có CI.

**Rủi ro còn lại:**
- Chưa rõ vì sao EDMAC từng treo, nên có thể gặp lại.
- Hai crash 00:09 ngày 23/12 chưa có lời giải. Chúng có trước các clip CRX.
- Chưa thử clip dài, 24p, 30p và độ ổn định nhiệt.
- Clip không có tiếng.

**Với marketing:** nếu test đạt, có thể nói *"6K 2.39:1 RAW 12-bit, 25p, quay đoạn ngắn khoảng 7 giây"*. Đừng nói "quay 6K liên tục", và đừng công bố con số giây trước khi có clip 5.

---
*Tôi không sửa repo, PR hay thẻ. File tạm của tôi nằm ở `/tmp/final6k_build` và `/tmp/final6k_qemu`.*

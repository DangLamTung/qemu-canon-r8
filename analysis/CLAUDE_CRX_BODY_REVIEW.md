# Review test CRX trên R8, ngày 23/12

## 1. Kết luận

**12-bit và 10-bit CRX chạy thật trên máy, nhưng chưa nên merge PR #20, vì có lỗi xé ảnh mà log không báo.**

- **[V] Bạn đã quay đủ 5 chế độ, không chỉ 3520.** `CRAW_TEST.LOG` và `RAWREC.LOG` bị ghi đè mỗi lần quay nên chỉ còn log của clip cuối.
- **[V] Cả 5 clip giải mã được 100%:** 1.875/1.875 frame, màu và vị trí cắt đúng, không có dải đen.
- **[V] Lỗi nặng nhất là ảnh bị xé ngang.** Ở một số frame, phần dưới là nội dung của 2 frame trước. Lỗi rõ ở 1080p 10-bit và 1440p 12-bit.
- **[V] Bộ ghi mới nhanh hơn khoảng 4 lần:** từ khoảng 11,5 lên 47,2 MiB/s.
- **Clip 3520 dừng là đúng dự kiến**, vì dữ liệu vào gấp 2,4 lần tốc độ thẻ. Frame hỏng ở giữa clip lại là lỗi riêng.

*[V] = đã kiểm chứng, [H] = suy luận có cơ sở, [U] = chưa biết.*

## 2. Nội dung 5 clip

| Clip | Chế độ | Frame | Thời lượng | Bit/pixel | Cần ghi (25p) | So với thẻ | Mất frame |
|---|---|---|---|---|---|---|---|
| M23-1128 | 1920×1080 **14-bit** | 404 | 16,1 s | 7,12 | 46,2 MB/s | 93% | 0 |
| M23-1133 | 1920×1080 **12-bit** | 328 | 13,1 s | 5,08 | 32,9 MB/s | 66% | 0 |
| M23-1134 | 1920×1080 **10-bit** | 278 | 11,1 s | 2,91 | 18,8 MB/s | 38% | 0 |
| M23-1135 | 2560×1440 **12-bit** | 332 | 13,2 s | 5,08 | 58,5 MB/s | 118% | 0 |
| M23-1136 | 3520×1980 **12-bit** | 533 | 21,5 s | 5,45 | 118,8 MB/s | 240% | 6 |

**Cách giải mã:** `crx2mlv.py` không có trong các thư mục tôi đã tìm. Tôi dùng `crxdec.cpp` trong `analysis/craw_hw/M13-2346_dng/`, build với LibRaw 0.21.4 trong `/tmp`.

**Bằng chứng 12/10-bit là thật [V]:**
- Header CMP1 ghi đúng 14, 12 và 10 bit, giống nhau ở mọi frame trong từng clip.
- Mức đen nằm quanh 512 (12-bit) và 128 (10-bit). Dữ liệu dùng đủ các bit thấp, không phải 14-bit đổi nhãn.
- Ảnh là bàn phím laptop, màu tự nhiên. Vùng cháy sáng bị hồng ở vài frame là do bản xem nhanh của tôi chưa xử lý highlight.
- Crop nằm giữa vùng ảnh: (2208,1256) cho 1080p, (1888,1076) cho 1440p, (1408,806) cho 3520.

**Phát hiện về 14-bit [V]:** trong clip 1128, mọi pixel dưới mức khoảng 3.800 đều là bội số của 4. Vùng tối và trung bình vì vậy chỉ có độ mịn 12-bit. Chỉ vùng sáng hơn mới dùng đủ 14 bit, và ở đó nhiễu lớn hơn 4 đơn vị nhiều lần. Do đó 12-bit gần như không mất gì mà nhẹ hơn khoảng 29% **[H]**. Hai clip khác cảnh nên cần quay A/B để chắc chắn.

## 3. Lỗi xé ảnh

**Ví dụ:** clip 1134, frame 211, hàng 784. Phần trên và phần dưới lệch nhau hơn 100 pixel. Ảnh ở `/tmp/crxrev/tear_1134_f211.png`.

**Phần dưới cũ đúng 2 frame [V].** Tôi đo chuyển động của hai phần riêng ở clip 1134:

| Chuyển tiếp | Phần trên dịch | Phần dưới dịch | Ý nghĩa |
|---|---|---|---|
| 211→212 | 20 | **82** | Phần dưới nhảy bù 3 frame (34+26+20 = 80) |
| 212→213 | 16 | **−19** | Phần dưới lùi về nội dung frame 211 |
| 213→214 | 7 | **44** | Lại nhảy bù (20+16+7 = 43) |

**Nguyên nhân [H, khá chắc]:**
- ML dùng luân phiên hai buffer A/B, nên dữ liệu cũ trong cùng buffer luôn là của 2 frame trước.
- Encoder bắt đầu khi sensor chưa ghi xong phần dưới của buffer, nên đọc phải dữ liệu cũ ở đó.
- Điểm xé tập trung quanh hàng sensor 2000–2250 ở cả hai clip, dù crop khác nhau.

**Mức độ:**

| Clip | Kết quả |
|---|---|
| 1134 (1080p 10-bit) | 59 vết gãy ở hàng 2000–2400, trên 278 frame |
| 1135 (1440p 12-bit) | 57 vết gãy ở hàng 2000–2100, trên 332 frame |
| 1133 (1080p 12-bit) | Có dấu hiệu ở 3/9 cặp frame đã đo, tín hiệu yếu **[H]** |
| 1128 (1080p 14-bit) | Chưa thấy vết xé chắc chắn |
| 1136 (3520 12-bit) | Không thấy trong 16 cặp frame đã đo |

- Đây là số ước lượng: cạnh phím thật có thể bị đếm nhầm, còn cảnh đứng yên thì che mất vết xé.
- Clip không có dấu hiệu cũng chưa chắc an toàn.
- Clip cũ M16-0006 không thấy ở 8 cặp frame đã đo, nên chưa rõ PR #20 tạo ra lỗi hay lỗi có từ trước **[U]**.

## 4. Giải thích log của clip 3520

**`bad 1` và `late 5` là cùng một sự cố:**
- **[V]** Frame 196 thành khối `NULL`, frame 197–201 bị bỏ. Frame 195 và 202 đều tốt. Khoảng trống là 281 ms.
- **[V]** Encoder nén xong frame đó (`ok 535, bad 0`). Bước copy kết quả vào bộ nhớ ghi mới lỗi.
- **[H, khá chắc]** EDMAC, bộ copy phần cứng, bị timeout. Thời gian chờ trong code là 200 ms cộng khoảng 4 ms, khớp đúng 5 frame ở 25p.
- **[U]** Chưa rõ vì sao EDMAC không báo xong. Khóa tài nguyên với Canon đang tắt (`EDMAC_DX_M2M_RESIDS` bị comment), nên tranh chấp là một khả năng.
- `encode + copy max 10 ms` không tính frame hỏng, nên log trông đẹp hơn thực tế.

**`no free slot` / `buffer_full=1`: đúng thiết kế, không phải bug.**
- Dữ liệu vào 118,8 MB/s, thẻ ghi 49,5 MB/s. Phần dư khoảng 69 MB/s dồn vào khoảng 1,45 GB RAM, nên đầy sau khoảng 21 s, khớp với 21,5 s thực tế.
- Máy ghi tổng cộng 51 s, tức còn khoảng 30 s xả bộ nhớ sau khi dừng quay.

**Các số khác:**
- **`48.35 MB/s`**: đơn vị trong log bị lẫn. Giá trị đúng là **47,2 MiB/s, hay 49,5 MB/s**, cao hơn mức 43 MiB/s từng biết.
- **`153/456 slots`**: 153 slot chứa được frame cỡ lớn nhất. Số còn lại là slot dự phòng, dùng khi frame nén nhỏ lại.
- **95 lần ghi, 26 MB mỗi lần**: khoảng 5–6 frame gộp một lần, gần mức trần 32 MB. Việc gộp hoạt động tốt.

**Vì sao là 3520 thay vì 1920?** Tên file cho thấy bạn quay lần lượt 1080p 14 → 12 → 10-bit, rồi 1440p, rồi 3520. `raw.res_x = 9` chỉ là lựa chọn cuối cùng được lưu lại.

## 5. Crash và R8DIAG

- **[V] CRASH00/01 không thuộc test này.** Chúng có giờ 00:09 ngày **23/12** (không phải 22/12), hơn 11 tiếng trước clip đầu. Không có crash mới.
- **[H]** Chúng nhiều khả năng thuộc phiên Open Gate, vì `OGATE.LOG` ghi việc vá lúc 00:13 cùng đêm.
- **Lưu ý:** core trên thẻ vẫn là bản build đã crash đêm đó. Năm clip không crash là tín hiệu tốt, chưa phải bằng chứng ổn định lâu dài.
- **`pch=0/96`**: đang có 0 bản vá trên tối đa 96. Bình thường, vì Open Gate đã tắt.
- **`res=0`**: mã chế độ video của Canon, không phải "độ phân giải bằng 0". Các lần ghi Open Gate cũng có giá trị này.

## 6. PR #20: đã chứng minh gì?

| Hạng mục | Trạng thái |
|---|---|
| Encoder nhận 14/12/10-bit, file giải mã được | **[V]** Đạt |
| 1080p, 1440p, 3520 | **[V]** Ghi được |
| Tốc độ ghi, gộp frame, dùng RAM Ch3 | **[V]** Đạt |
| Đầy bộ nhớ thì dừng và lưu phần đã quay | **[V]** Đạt |
| Mỗi frame là ảnh của một thời điểm | **[V] Không đạt** |
| Không mất frame khi còn chỗ | **[V] Không đạt** 1 lần ở 3520 |
| Quay dài trên 1 phút, `lsb_step`, 24/30p, 14/10-bit trên 1080p | **[U]** Chưa thử |

**Cần sửa, theo thứ tự:**

1. **Xé ảnh (chặn merge).** Phải chờ sensor ghi xong rồi mới nén. Cách gọn là đặt dấu ở hàng cuối vùng crop, chờ dấu bị ghi đè, có giới hạn khoảng 15 ms và bộ đếm trong log. Code đã có sẵn kiểu đánh dấu này (`CRX_REDIRECT_MARK`), nhưng chỉ kiểm tra giữa ảnh và chỉ một lần. Xử lý xong mỗi frame hiện mất tối đa 10/39 ms nên còn đủ thời gian.
2. **EDMAC timeout.** Copy lại một lần trước khi bỏ frame. Giảm thời gian chờ 200 ms xuống khoảng 30 ms, vì copy bình thường chỉ mất 2–3 ms; phần này nằm trong core. Ghi thêm số frame, chunk và `m2m_last_error`.
3. **Kiểm tra copy khi đang quay.** `crx_copy_verify` hiện chỉ chạy cho frame thử đầu clip. Nên bật cho mọi frame vì chỉ so vài từ dữ liệu.
4. **Log theo từng clip**, ví dụ `M23-1136.LOG`, để không mất log.
5. **Việc nhỏ:** sửa đơn vị tốc độ và cập nhật tài liệu. ISO và cân bằng trắng trong MLV đang bằng 0.

## 7. Test tiếp theo

**Đợt A: quay ngay với bản hiện tại, để đo lỗi xé**

Đặt 4K 25p, tắt H.264 proxy, tắt IS. **Lia máy ngang đều tay** qua cảnh có nhiều vạch dọc, 10 giây mỗi clip:

1. 1080p 14-bit
2. 1080p 12-bit
3. 1080p 10-bit
4. 1440p 12-bit

**Đợt B: sau khi sửa mục 1–3**

| Test | Đạt khi |
|---|---|
| Lặp lại đợt A | 0 frame xé, `bad 0`, `late 0` |
| 1080p 12-bit, **3 phút** | Không tự dừng, không mất frame |
| 1080p 10-bit, 3 phút | Như trên |
| 1080p 14-bit, 2 phút | Chỉ để tham khảo: đã dùng 93% tốc độ thẻ, có thể đầy bộ nhớ |
| 1440p 12-bit, đến khi dừng | Chạy khoảng 1–2,5 phút tùy cảnh, `bad 0` |
| 3520 12-bit, 3 lần | Dừng sau khoảng 20 s vì đầy bộ nhớ, `bad 0`, `late 0` |

**Đợt C: chất lượng ảnh.** Dùng chân máy, cảnh cố định, phơi sáng tay, có vùng tối:
- 14-bit so với 12-bit.
- 12-bit với `craw.lsb_step` 0 và 1; 10-bit cũng vậy.
- Đạt khi mức đen không lệch và vùng tối không có vân hay ám màu.

**Gửi lại:** các file MLV, cùng `CRAW_TEST.LOG` và `RAWREC.LOG` **chép ra sau mỗi clip**, và mọi file `CRASH*`/`CRDM*` mới.

## 8. Việc tiếp theo

1. **Giữ PR #20 ở trạng thái mở, chưa merge.** Sửa lỗi xé ảnh trước, rồi tới EDMAC timeout.
2. **Nếu cần quay ngay**, 1080p 12-bit hợp lý nhất về băng thông, nhưng cảnh chuyển động có thể bị xé.
3. **Đừng dùng thời lượng clip 3520 để đánh giá PR.** Giới hạn ở đó là tốc độ thẻ.

*Tôi không sửa thẻ hay repo. File tạm ở `/tmp/crxrev` (hơn 5 GB, gồm bản sao các clip), xóa được khi bạn không cần nữa.*

# R8 1.5.0 — Kiểm tra property write trên máy thật (chốt `CONFIG_PROP_REQUEST_CHANGE`)

> Mục tiêu: xác nhận Canon **có áp dụng** thay đổi property do ML gửi hay không, và **độ dài thật**
> của từng property. Đây là dữ kiện duy nhất còn thiếu — QEMU không trả lời được (xem
> `R8_PROPERTY_WRITES_SOLUTION.md` mục 9.1 và 10.1).

---

## 0. Chuẩn bị (1 lệnh trên Mac)
```bash
cd /Users/tungdl/Documents/qemu-r8
./scripts/deploy_sd.sh --enable-all --probes
```
`--probes` tạo sẵn `ML/SETTINGS/PROPLEN.RUN` + `PROPPROBE.RUN`, bật `ogprobe.en`, xoá `OGPROBE.LOG` cũ,
verify SHA-256 từng file rồi eject. **Không cần bấm menu trên máy.**

## 1. Trên máy (2 bước)
1. **Bật máy.** Nếu boot bình thường ⇒ `CONFIG_PROP_REQUEST_CHANGE` không còn treo boot.
   Nếu treo: tắt máy, cắm thẻ vào Mac, báo lại — mình sẽ tắt `prop.extra`/property writes và đi đường
   direct-call.
2. Đợi ~10 giây cho probe chạy xong (chúng tự chạy trong `ogprobe` init), rồi **tắt máy** và cắm thẻ.

## 2. Lấy kết quả (1 lệnh)
```bash
python3 /Users/tungdl/Documents/qemu-r8/scripts/parse_prop_probe.py \
        /Volumes/EOS_DIGITAL/ML/LOGS/OGPROBE.LOG
```

## 3. Đọc kết quả
| Kết luận parser in ra | Nghĩa | Bước tiếp |
|---|---|---|
| `WRITES WORK` | Canon **nhận** thay đổi ⇒ đường ghi property hoạt động | Bật `prop.extra = 1` (nếu chưa) rồi test WB/ISO từ menu ML |
| `WRITES REACH CANON BUT ARE DROPPED` | Gửi được nhưng Canon bỏ qua | Property đó phải đi **direct-call** (như AFMA) — gửi log để mình làm |
| `NO WRITE ATTEMPTED` | Property thử nghiệm không tồn tại trên R8 | Dùng bảng `len` trong log chọn id có `len>0` |
| `NEEDS HARDWARE RUN` | Log không có section | Probe chưa chạy: kiểm tra `PROPLEN.RUN`/`PROPPROBE.RUN` còn trên thẻ |

## 4. Bảng `len` dùng để làm gì
Mỗi dòng `0xXXXXXXXX len=N value=V read=ok/no` cho biết Canon công bố property đó với **độ dài N byte**.
`prop_write_int()` ghi đúng N byte, nên không thể lệch độ dài (nguồn gốc của mọi assert trước đây).
Dự đoán từ ROM (`0xE1DC0374`): `0x800000D8` (Standby low res) = **1 byte**; handler ML
(`propvalues.c: video_mode_standby_low_res = buf[0]`) cũng đọc 1 byte ⇒ khớp.

## 5. Nếu kết quả xấu (DROPPED)
Không mất gì: mọi tính năng quan trọng đã có đường không-property:
- **AFMA / dot_tune** → `GUI_SetAFMicroAdjustment` @`0xE0826776`
- **ISO / shutter / aperture / ETTR** → ghi LVAE `CONTROL_BV_*` (FEATURE_EXPO_OVERRIDE)
- **Display gain** → `LVAE_DISP_GAIN` (`LVAE+0x74`)
Chỉ còn **Standby low res** phụ thuộc property; nếu DROPPED mình sẽ RE setter nội bộ của Canon.

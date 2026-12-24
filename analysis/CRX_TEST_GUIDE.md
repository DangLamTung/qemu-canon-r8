# Hướng dẫn test CRX — thao tác menu và file cấu hình

## Trạng thái thẻ hiện tại
- core cũ 4827bbbf + sym cũ a2878f9b + mlv_lite mới 2757e49b
- chỉ `mlv_lite.en` bật; ogate/ogqpmax/gyroprb tắt
- `ML/SETTINGS/mlv_lite.cfg`: `raw.output_format = 6` (14-bit CRX), `raw.res_x = 4` (1920), `raw.aspect.ratio = 10` (16:9), `raw.standby_low_res = 0`

## Cách 1 — đổi trong menu ML (không cần sửa file)

1. Mở menu ML (nút Trash / như mọi lần).
2. Chọn tab **Movie**.
3. Chọn dòng **RAW video**. **Bấm PLAY** để mở submenu (không phải SET; SET là bật/tắt RAW video).
4. Trong submenu:
   - **Data format**: chọn **14-bit CRX** (bước 1) hoặc **12-bit CRX** (bước 2) hoặc **10-bit CRX** (bước 3);
   - **Resolution**: chọn **1920** (bước 1/2/3), sau này **2560** cho 1440p;
   - **Aspect ratio**: **16:9**.
   - Nếu menu có **Standby low res.**: đặt **OFF**.
5. Quay lại dòng **RAW video**; **bấm SET** để chuyển **RAW video ON**. Đèn/giá trị phải hiện ON.
6. Vào **RAW debug** (cũng trong submenu RAW video):
   - **CRX LSB step**: **OFF** cho bước 1/2/3 lần đầu;
   - **Standby low res**: **OFF**.
7. Đóng menu ML.
8. Trên máy ảnh: **Movie 4K 25p**, **H.264 proxy OFF**, **Digital IS OFF**, **lens IS OFF**.
9. Quay 5–10 giây.

## Cách 2 — sửa file config trên Mac

Thẻ gắn vào Mac, mở:

`/Volumes/EOS_DIGITAL/ML/SETTINGS/mlv_lite.cfg`

Thay toàn bộ bằng:

```ini
raw.video.enabled = 1
raw.output_format = 7      # 6=14-bit CRX, 7=12-bit CRX, 8=10-bit CRX
raw.res_x = 4              # 4=1920, 6=2560
raw.aspect.ratio = 10      # 10=16:9
raw.standby_low_res = 0
craw.lsb_step = 0          # 0=OFF, 1=ON (chỉ thử sau)
raw.write.speed = 4286
```

Lưu ý:
- **12-bit CRX = `raw.output_format = 7`**. Đây là nghĩa mới của PR #20; cfg cũ từng lưu 7 là C-RAW 14-bit B — không dùng cfg cũ.
- `raw.res_x = 4` là preset 1920; `6` là 2560.
- `craw.lsb_step = 0` là OFF; đây là experiment, không cần bật.
- Tắt máy đúng cách trước khi rút thẻ; menu có thể ghi đè cfg khi shutdown, nên nếu đã set bằng menu thì không cần sửa file.

## Ghi chú kiểm tra
- `ML/LOGS/MODULES.LOG`: `mlv_lite.mo ok`, `loaded=1 err=0`.
- `ML/LOGS/CRAW_TEST.LOG`: `CRX 1920x1080 12-bit`, `hw_pack=0x11`, `double buffering: ok`, `late 0`, `bad 0`.
- `ML/LOGS/RAWREC.LOG`: `write_speed`, `KB_per_write`, `written_frames`.

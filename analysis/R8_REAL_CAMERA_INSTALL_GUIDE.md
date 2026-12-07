# Cài Magic Lantern + module R8 trên máy thật (Canon EOS R8, firmware 1.5.0)

Tài liệu ngắn để đưa bản build trong repo này lên thẻ SD và chạy trên máy ảnh thật.
Mọi thứ ở đây **không ghi vào ROM** của máy — chỉ chạy từ thẻ, tháo thẻ là hết.

---

## 1. Chuẩn bị thẻ

1. Thẻ SD đã format trên máy ảnh (FAT32).
2. Copy **toàn bộ nội dung** thư mục `sd_card/` vào thư mục gốc của thẻ:

```
<THẺ SD>/
├── autoexec.bin                 <- ML core (từ build_R8_150_menu/)
└── ML/
    ├── MODULES/
    │   ├── R8_150.sym
    │   ├── audiose.mo
    │   ├── fsgui.mo
    │   └── (bench, crop_rec, file_man, mlv_lite, silent)
    ├── SOUNDS/
    │   ├── VINEBOOM.WAV  COIN.WAV  BONK.WAV
    │   ├── QUACK.WAV     WINDOWS.WAV  LEICA_M.WAV
    │   └── STOCK_SE3.WAV
    ├── CROPMKS/
    │   ├── XPAN271.BMP            <- thanh đen đặc (crop.index = 0)
    │   └── XPAN_LN.BMP            <- frameline mảnh 2 px (crop.index = 1)
    └── SETTINGS/
        └── MAGIC.CFG
```

3. **Bật module** — ML chỉ nạp `<tên>.mo` khi có file cờ `ML/SETTINGS/<tên>.en`
   (xem `ml_build_r8_150/src/module.c:622-636`). Có 2 cách:
   - Trên máy: menu ML → tab **Modules** → chọn `audiose` / `fsgui` → nhấn **SET** để bật; ML tự tạo file `.en`.
   - Trên máy tính: tạo file rỗng `ML/SETTINGS/audiose.en` và `ML/SETTINGS/fsgui.en`.

---

## 2. ⚠️ Phải xoá 2 file chỉ dùng để kiểm thử trong QEMU

Nếu 2 file này còn trên thẻ, máy sẽ **tự phát âm thanh lúc khởi động**:

| File | Tác dụng khi tồn tại |
|---|---|
| `ML/SOUNDS/TEST.PLAY` | module tự nạp + phát clip ngay trong `MODULE_INIT` |
| `ML/SOUNDS/DIRECT.ON` | dùng đường ghi thẳng DAC (`audiose_play_direct()`) thay vì engine Canon |

```bash
rm -f /Volumes/<THẺ>/ML/SOUNDS/TEST.PLAY /Volumes/<THẺ>/ML/SOUNDS/DIRECT.ON
```

Ngoài ra xoá `ML/MODULES/LOADING.LCK` nếu có (file khoá do lần tắt máy không sạch).

---

## 3. Cấu hình `ML/SETTINGS/MAGIC.CFG`

```
menu.first = -16
global.draw = 3
crop.enable = 1
crop.index = 0
module.ignore_crashes = 1
audiose.enabled = 1
audiose.clip = 1
audiose.slot = 2
audiose.gain = 100
audiose.startup = 0
```

- `audiose.clip`: `0` = `SHUTTER.WAV`, `1` Vine Boom, `2` Coin, `3` Bonk,
  `4` Quack, `5` Windows, `6` Leica M, `7` Canon stock.
- `audiose.slot`: **index 0..3** → slot Canon `1 / 2 / 3 / 8` (mặc định `2` = slot 3, 112.5 ms).
- `crop.index`: `0` = thanh đen đặc, `1` = frameline mảnh.

---

## 4. Kiểm tra trên máy

1. Bật máy, chờ ML khởi động, mở menu ML → tab **Modules**: `audiose` và `fsgui` phải hiện **ON**.
2. Menu ML → **Audio**:
   - `Custom Shutter Sound` = ON
   - `Sound Clip` chọn clip muốn nghe
   - `Load clip now` → NotifyBox báo `loaded ... ms`
   - `Test Play` → loa phát clip vừa nạp
3. Bấm nửa hành trình / chụp thử: âm thanh phát thay tiếng màn trập gốc.

---

## 5. Nếu không có tiếng

| Hiện tượng | Kiểm tra |
|---|---|
| `Test Play` báo `play failed (-2)` | chưa nạp clip → bấm `Load clip now` trước |
| `Load clip now` báo `err -3` | WAV sai định dạng: phải **24000 Hz / 1 kênh / 16-bit PCM** |
| `err -1` | sai đường dẫn: file phải nằm đúng `ML/SOUNDS/<tên>.WAV` |
| Không có menu **Audio** | `audiose.mo` chưa được nạp → thiếu `ML/SETTINGS/audiose.en` |
| Có tiếng nhưng rè | giảm `Gain (%)` xuống 60–80 |
| Không phát khi quay Movie | đúng thiết kế: module tự tắt trong chế độ Movie |

---

## 6. Gỡ bỏ an toàn

- Tắt module trong menu ML (Modules → SET), hoặc
- Xoá `ML/SETTINGS/audiose.en`, hoặc
- Tháo thẻ SD ra là máy trở về firmware gốc hoàn toàn (không có gì được ghi vào ROM).

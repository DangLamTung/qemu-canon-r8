# R8 (FW 1.5.0): đường đi một khung hình từ sensor tới file MP4, và ogate sửa những gì

Tài liệu này trả lời 3 câu cho **từng tầng** của pipeline quay phim:
1. Canon làm gì ở tầng đó.
2. Ogate (Open Gate 3840×2560) patch gì ở đó, trong file nào, ở địa chỉ nào.
3. Nếu không patch thì hỏng gì, và 6K (5952×2496) phải patch thêm gì.

Nhãn:
- **[XÁC NHẬN]** có địa chỉ ROM, số trong code hoặc log thật.
- **[SUY LUẬN]** suy ra từ số liệu, chưa đo trên máy.
- **[CHƯA BIẾT]** chưa có dữ liệu.

Địa chỉ lấy từ `modules/ogate/og_rom_r8_150.h` và các bảng `og_r8_*_cells` trong code. Ghi chú dài cho từng patch nằm ở `analysis/OGATE_PATCH_NOTES.md`. Phần RAM chi tiết nằm ở `R8_6K_DATAFLOW_RAM.md`.

---

## 0. Ý chính

- Canon R8 quay 4K bằng cách **đọc gần toàn sensor (6192 × 3496), develop ra 6000 rộng, rồi Orca thu nhỏ còn 3840 × 2160**.
- Con số 2160 (hoặc 3496/3388 ở tầng RAW) bị **viết cứng ở khoảng 15 chỗ khác nhau**. Mỗi tầng tự giữ bảng kích thước của nó. Không có một "công tắc" chung nào.
- Ogate đổi **từng chỗ** đó: đọc full 4120 dòng thay vì 3496, và cho mọi tầng sau dùng chiều cao 2560 thay vì 2160.
- Chỉ cần sót một tầng là có một trong các lỗi sau: assert hoặc crash, sọc màu, ảnh chỉ được lấp 2160/2560 dòng, REC ra file 0 byte, hoặc file không phát lại được.
- 6K dùng lại toàn bộ chuỗi này, nhưng **đổi cả chiều rộng**. Đồng thời phải chuyển encoder sang **đường 8K** có sẵn trong ROM.

---

## 1. Sơ đồ

```
 ① SENSOR 6192×4120 (CMOS)
    │  slot (chế độ đọc) + bảng timing → đọc bao nhiêu dòng, trong bao lâu
    ▼
 ② RAW FRONT-END  (e00 RAW ring, MemoryNavigator vùng 3)
    │  OutImageSize, SAP (khử điểm chết, HIVSHD), ObInteg (mức đen OB),
    │  shading, AE grid, MvRawPro
    ▼
 ③ DEVELOP / PostDevelop  (e12, vùng 4)
    │  demosaic, lens correction, khử nhiễu, scaler 6000 → 3840
    ▼
 ④ ORCA  (đọc e01 YUV, vùng 3)
    │  1 lần chạy ra nhiều output cùng lúc:
    ├──► LV: màn hình, EVF, waveform               (không cần encoder)
    └──► khe CVRAM do CodecMgr cấp (Heap 5: M1/M2/M3)
    ▼
 ⑤ ENCODER  (EncDrvWrapperH26X → chip HEVC/H.264)
    │  size class, level, bitrate
    ▼
 ⑥ BITSTREAM  (B1/B2 trong Pool 11 / Heap 11)
    ▼
 ⑦ MovieRecorder → MovMp4Writer / MovMp4Sender → thẻ SD
    ▼
 ⑧ (sau khi quay) PLAYBACK trên máy: MovPlayer kiểm tra kích thước file
```

Có **hai loại RAM**, và chúng hỏng theo hai kiểu khác nhau [XÁC NHẬN]:
- **Vùng LV** (MemoryNavigator vùng 3 = 127.33 MiB, vùng 4 = 77.33 MiB) dùng mọi lúc khi xem LV. Thiếu RAM ở đây thì **vào LV là chết**.
- **Vùng REC** (Heap 5 và Heap 11) chỉ được cấp phát khi bấm REC. Thiếu ở đây thì **LV vẫn chạy nhưng REC hỏng**, ví dụ file ra 0 byte.

---

## 2. Từng tầng

### ① Sensor: chọn slot và timing → file `og_sensor.c`

**Canon làm gì:**
- Mỗi chế độ quay (một "row", ví dụ row 13 = 4K 24/25/30p, row 6 = 4K 50/60p) trỏ tới một **slot** sensor qua bảng `0xE1393C9C` [XÁC NHẬN].
- 4K stock dùng slot 6: 6192 × 3496. Slot 0 là slot nhà máy, đọc 6192 × 4120 (full, kể cả OB) trong khoảng 15.2 ms [XÁC NHẬN].
- Bảng timing (T0 VTOTAL, T2, T6…) nằm ở `0xE138D…`, và quyết định thời gian đọc mỗi khung.

| Patch ogate | Địa chỉ | Sửa gì | Không patch thì |
|---|---|---|---|
| Slot remap (`ogate_slot_remap_apply`) | `0xE1393CB4` (row 6), `0xE1393CD0` (row 13) | slot 6 → 0 | Chỉ đọc 3496 dòng, không có open gate |
| DAF mode (`og_r8_dafmode_cells`) | `0xE0C2277C`, `0xE0C227A4` | daf_mode 4 → 2 | Slot 0 map sang row 1, có giá trị `0xFFFFFFFF` → **assert line 1757** [XÁC NHẬN theo comment] |
| DAF capture table | `0xE1397E48`, `0xE1398244` (chép ra RAM, đổi literal) | Bảng điểm AF khớp slot 0 | AF/DAF đọc sai vùng [SUY LUẬN] |
| Timing slot 0 (`og_r8_timing_slot0_cells`) | `0xE138D180…` | 30p chép row 11 (T2 1244, T6 12192 µs); 25/24p chép row 12 | Timing không khớp slot |
| Timing 50/60p (`og_r8_hfr_slot0_cells`) | `0xE138D090…` | 50p T2 1060 → 1244 | Dừng đọc ở khoảng **dòng 3564**, nửa dưới hỏng [XÁC NHẬN theo comment] |
| Cửa sổ đọc 16:9 (`ogate_senwin_apply`) | `0xE10349D0/D4` | {5832, 3368} → {5832, 4000} | Cửa sổ bị cắt ở 3368 |
| Bảng kích thước quay (`ogate_table_apply`) | `0xE1F80BAC`, record 7..13 | 3840 × 2160 → 3840 × `ogate.th` | Mọi tầng sau vẫn nghĩ là 2160 |

**6K cần thêm:**
- [XÁC NHẬN] Readout đã đủ: slot 0 đọc full.
- [CHƯA BIẾT] Thanh ghi **cửa sổ dọc** để chỉ đọc khoảng 2600 dòng. Có nó thì đỡ RAM vùng 3 (xem ②).
- Bảng kích thước quay: thêm một record 5952 × 2496.

### ② RAW front-end (e00) → file `og_rawfe.c`

**Canon làm gì:** sau khi đọc sensor, các khối xử lý RAW (SAP, ObInteg, Shading…) **mỗi khối tự giữ một bảng kích thước**, ghi cứng 3496 hoặc 3388 dòng. Ogate phải nâng từng bảng lên 4120 hoặc 4020.

| Patch ogate | Địa chỉ | Sửa gì | Không patch thì |
|---|---|---|---|
| OutImageSize (`ogate_imgsize_apply`, nằm trong `og_sensor.c`) | `0xE1F64788`, `0xE1F647F8` | H 3496 → 4120 | Ảnh RAW ra vẫn 3496 dòng |
| AE grid (`og_r8_ae_cells`) | `0xE13AB650…`, `0xE13ABCD0…` | lưới đo sáng 3360 → 4000 | AE đo lệch vùng [SUY LUẬN] |
| SAP + DefMk (`og_r8_sapall_cells`, `og_r8_defmk_cells`) | `0xE1F61F2C…0xE1F64AB4`, `0xE1F61B0C…` | 10 bảng SAP 3496 → 4120 | Khử điểm chết sai vùng |
| HIVSHD (`og_r8_hivshd_tbl_cells`) | `0xE0615008…` | dùng bảng 3:2 có 264 knot | **Sọc tím ở y = 2227** [XÁC NHẬN theo comment] |
| Orbit RAM blob (`ogate_orbit_ram_*`) | RAM `0x0002269C…` | clip 3495 → 4119 dòng | SAP bị cắt ở 3496 |
| SapInOut (`ogate_sapinout_apply`) | bảng `0xE1F6C6C8`, `0xE1F6CAC4` (chép ra RAM) | 6048 × 3388 → 6048 × 4020 | Buffer RAW sai size |
| ObInteg (`ogate_obinteg_apply`) | `0xE222C83C` (chép ra RAM) | 15 entry 3388 → 4020 | Mức đen tính sai [SUY LUẬN] |
| ShadingItg (`ogate_shditg_apply`) | `0xE22AB9B0` | 3388 → 4020, sửa số tile dọc | Vignetting/shading sai |
| ColorCshd (`ogate_cshd_apply`) | `0xE1F7251C` | 3388 → `ogate.shd_h` | Shading màu sai |
| MvRawPro (`ogate_mvraw_apply`) | `0xE22434E0…` (chép ra RAM) | record 4K → 4120/4020 | — |

**RAM:** ring e00 nằm trong **vùng 3**. Ogate đặt nó 40 MiB × 2 (`og_memory.c`, mnav) [XÁC NHẬN].

**6K cần thêm:** nếu vẫn đọc full sensor thì **không phải đổi gì ở tầng này**, vì RAW vẫn là 6192 × 4120. Nếu cắt cửa sổ dọc để đỡ RAM thì phải sửa lại toàn bộ các bảng trên theo số dòng mới.

### ③ Develop / PostDevelop (e12) → file `og_develop.c`

**Canon làm gì:**
- Develop RAW → YUV và scale từ 6000 xuống 3840. Record scaler dạng `{3840, 6000, 2160, 3374, 1924, …}` ở `0xE22CAB9C`. Develop chạy thành **2 band dọc** [XÁC NHẬN].
- PostDevelop (lens correction…) tốn 3.8–4.35 ms khi tắt lens correction và 18.5 ms khi bật [XÁC NHẬN, log MVI_7554].

| Patch ogate | Địa chỉ | Sửa gì | Không patch thì |
|---|---|---|---|
| Scaler (`ogate_scaler_apply`, patch #7) | `PprchMvDevelop 0xE22C3E80`, `MvDevelopMultDirect 0xE22D9D50` (chép ra RAM, đổi literal `0xE021370C`, `0xE02138A8`) | Chiều cao vào/ra của develop → 2560 | Develop chỉ ra 2160 dòng |
| PostDevelop (`ogate_postdev_apply`) | 5 slot RAM `0x0003D1C4…` | tỉ lệ dọc, crop | Sai tỉ lệ hoặc vùng crop |
| LV window (`ogate_lv_win_apply`) | RAM `0x00022B84…` | khung LV hiển thị đủ chiều cao | LV bị cắt hoặc méo |
| Canvas AF/face (`ogate_canvas_apply`) | `0xE066BF48…` | canvas = W × (W − H/2 − 1) | Khung mặt vẽ lệch xuống [XÁC NHẬN theo comment] |
| DevPath (`ogate_devpath_apply`, patch #21) | `0xE1042D58`, `0xE104B228` (chép ra RAM, đổi 4 literal) | 6 record full-frame 4K | — |

**RAM:** e12 nằm ở **vùng 4**, ogate đặt 23.625 MiB × 3 [XÁC NHẬN].

**6K cần thêm:**
- **Không dùng được** record oversample 3840. Phải lấy mẫu từ **record 1:1 6000 → 6000** có sẵn ở `0xE22D4800…0xE22D52C8`, có band = 3008 [XÁC NHẬN có record], rồi sửa thành 5952 × 2496.
- [SUY LUẬN] PostDevelop ở 6K nặng hơn khoảng 1.4 lần. Nên tắt lens correction như hiện tại.

### ④ Orca: ra LV và ra encoder → file `og_orca.c`

**Canon làm gì:**
- `OrcaDS_Start` (`0xE018181A`) đọc **1 input** (e01 YUV) và ghi **mọi output trong cùng 1 lần chạy**: màn hình/EVF và khe encoder (`OutImgCvrm1/OutPrmCvrm1/OutCVrm2`) [XÁC NHẬN].
- Mỗi khung sau đó qua 3 bước **tuần tự**: `OrcaMain` → `1stOrcaCodec` → `2ndOrcaCodec`. Các khung gối đầu nhau kiểu pipeline [XÁC NHẬN thứ tự, SUY LUẬN phần gối đầu].
- Nếu CodecMgr không cấp được khe thì log `GetCvrm NULL`: LV vẫn chạy nhưng REC hỏng.

| Patch ogate | Địa chỉ | Sửa gì | Không patch thì |
|---|---|---|---|
| OrcaParam H (`ogate_orcaparam_apply`, patch #11) | `0xE017E888` | `mov r1, #2160` → `ogate.th` | **Develop chỉ lấp 2160/2560 dòng** của khung encoder [XÁC NHẬN theo comment] |
| OrcaCtrl + MovieRecorder H (`ogate_orcactrl_apply`, patch #12) | `0xE09D1C08…2C`, `0xE07BCDE0`, `0xE07BD134/38` | 2160 → `ogate.th` | Orca hoặc MovieRecorder giữ 2160 |
| Orca display (`og_orca_disp`) | `0xE09E7A88`, `0xE09E8154` | `cmp #2160` | Nhánh hiển thị sai |

**RAM:** e01 (YUV) ở **vùng 3**, ogate đặt 15 MiB × 2 [XÁC NHẬN].

**6K cần thêm:**
- `0xE017E8B4`: W 3840 → 5952 (`mov.w`, 5952 encode được).
- Nhánh resize 8K ở `OrcaCtrlResizeDSML 0xE09C0854`.
- **RAM vùng 3 là rủi ro số 1:** e01 6K = 22.5 MiB/khe. ×2 thì vừa sát nút, ×3 thì thiếu khoảng 20 MiB, trừ khi cắt cửa sổ đọc ở ① [SUY LUẬN, cần đo].

### ⑤ Encoder → file `og_encoder.c` (kích thước, level), `og_memory.c` (buffer)

**Canon làm gì:**
- `EncDrvWrapperH26X` map W → **size class**: 1920 → 1, 3840 → 3, 4096 → 4, **7680 → 5, 8192 → 6** [XÁC NHẬN]. Code 8K vẫn còn đầy đủ.
- CodecMgr cấp ring khe khung (M1) theo class. Class 5/6 dùng **8192 × 4320**.
- Record encoder `0xE2228000…` giữ level/bitrate/GOP, không giữ W/H.

| Patch ogate | Địa chỉ | Sửa gì | Không patch thì |
|---|---|---|---|
| Size class (`ogate_encsize_apply`) | `0xE05ADABC` | bne → nop: 3840 × chiều cao bất kỳ vẫn là class 3 | Encoder từ chối chiều cao 2560 |
| Size switch (`ogate_encsize2_apply`, patch #8) | `0xE05CF0AC…D0` | trả về 3840 × `ogate.th` | Encoder cấu hình 2160 |
| Level (`ogate_enclevel_apply`, patch #6) | record `0xE2229208…` | level 5.1/5.2 → 6.1 | 3840 × 2560 = 38400 MB/khung **vượt level 5.x** |
| Live RAM (`ogate_live_apply`, `ogate_encsize_live_apply`, patch #10) | RAM `0x00023604…` | 5 cặp {w, h} trong RAM | Giá trị cũ còn trong RAM |
| Ring CodecMgr (`og_r8_enc_ring_cells`, trong `og_memory.c`) | S8 `0xE0902D1C`, S9 `0xE0902D60`, S10 `0xE0902D64`, R1 `0xE0902D7C`, R2 `0xE053BBB4` | class 3 **đi slot 8K**, đổi W/H 8192 × 4320 → 3840 × 2560, ring 7 → 5 | Khe 2160 quá nhỏ cho 2560 |
| M2/M3/M4, CVrmCalc | `0xE0902C80/88`, `0xE09030D4/D8`, `0xE05E77F8` | size CME, ảnh thu nhỏ | M3 đi nhánh 8K, chiều cao giảm một nửa |
| Heap 5 kind 1 (10-bit 50p) | `0xE0770BCC` | heap 106.58 → **166.08 MiB** | Không đủ chỗ cho M1 + M2..M4 |

**6K cần thêm:**
- [XÁC NHẬN chỗ, SUY LUẬN kết quả] Cách làm **giống hệt ogate**: class đi slot 8K, chỉ đổi S9/S10 thành 5952/2496 (đều là Thumb immediate hợp lệ).
- Size class cần chấp nhận W = 5952 ở `0xE05ADA54…`.
- **Bắt buộc** dùng heap kind 1: M1 khoảng 112.5 MiB + M2/M3 ≈ 141 MiB.
- [CHƯA BIẾT] Encoder có bắt chiều rộng là bội số 128 không. Nếu có thì dùng 5888.

### ⑥ Bitstream (B1/B2) → file `og_memory.c`

| Patch ogate | Địa chỉ | Sửa gì |
|---|---|---|
| B1/B2 (`og_r8_enc_b12_cells`) | `0xE05AC300/304` | 25.0 / 20.0 MB (= 4096 × 2560 × 2.5 và × 2.0, 10-bit 4:2:2) |
| Pool 11 (`og_r8_enc_p11_cells`) | `0xE05AC4A0/C0` | bớt 8 MB để bù cho B1/B2 |
| Bitrate H.264/HEVC (`og_r8_enc_h264_cells`, `og_r8_enc_hevc_cells`) | `0xE222996C…`, `0xE222ACEC…` | ví dụ UHD 30p IPB 120 → 142 Mbps |

**6K cần thêm:** B1/B2 khoảng 37 / 30 MB (thêm khoảng 22 MB). Pool 11 còn rộng (482 MiB) [SUY LUẬN].

### ⑦ MovieRecorder → MP4 → thẻ SD

**Canon làm gì:** MovieRecorder ghi W/H vào header. `MovMp4Writer` và `MovMp4Sender` có **danh sách chiều rộng được phép**: 640/1280/1920/2048/3840/4096/7680/8192. Chiều rộng ngoài danh sách thì `return 3` [XÁC NHẬN].

| Patch ogate | Ghi chú |
|---|---|
| Chiều cao MovieRecorder | Nằm chung patch #12 ở ④ |
| Danh sách W của MP4 | Ogate **không cần**, vì W vẫn là 3840 |

**6K cần thêm (bắt buộc):**
- `0xE06CAC88` (Writer) và `0xE06B4846` (Sender): đổi một W trong danh sách (ví dụ 7680) thành 5952.
- MovieRecorder: thêm W ở `0xE07BCE14`/`0xE07BD16A`.

### ⑧ Playback trên máy → file `og_encoder.c` (`ogate_sizeindex_apply`)

| Patch ogate | Địa chỉ | Không patch thì |
|---|---|---|
| MVP_GetMovieSize | `0xE0B195DC` | File 3840 × 2560 không phát được |
| MVP_GetMovieSizeIndex | `0xE0B19EB6` | **ASSERT 5203 → CRASH73.LOG** [XÁC NHẬN] |
| CheckCompatiTable | `0xE0B15C98` | Chặn chiều cao lạ hoặc bitrate > 120 Mbps |

**6K:** phải cho W = 5952 đi qua các kiểm tra này. Nếu không, phát lại trên máy sẽ crash. Tuy vậy file trên thẻ vẫn ổn.

---

## 3. Thứ tự ogate bật patch (`ogate_enable_all` trong `og_presets.c`)

[XÁC NHẬN theo code]
1. Nếu chưa ở điểm an toàn (MENU/PLAY) thì tự vòng LV qua MENU và chờ.
2. `ogate_pre_reserve_mmu`: giữ trước các trang MMU cho patch ROM.
3. Thứ tự apply: playback size index → encoder class → scaler → encoder size switch → live RAM → OrcaParam → DevPath → OrcaCtrl/MovieRecorder → live encoder RAM → bảng kích thước quay → PostDevelop → encoder pool/heap → canvas → level encoder.
4. **Cuối cùng là `ogate_slot0_apply`**. Nó chạy `ogate_rawpipe_apply` (`og_rawfe.c`): OutImageSize → AE → timing → SAP/HIVSHD → MvRawPro → SapInOut → ObInteg → shading → mnav → nâng scaler. Nếu bước nào lỗi thì rollback. Xong mới remap slot 6 → 0 và đổi DAF.
5. **Revert** (`og_revert.c`): gỡ theo thứ tự cố định. Riêng mnav phải chờ điểm an toàn.

## 4. Bảng tổng cho 6K

| Tầng | File | Ogate hiện tại | 6K cần | Nhãn |
|---|---|---|---|---|
| ① Sensor | `og_sensor.c` | slot 0, timing, 4000/4120 | (tùy chọn) cửa sổ dọc khoảng 2600 dòng | CHƯA BIẾT thanh ghi |
| ② RAW | `og_rawfe.c` | 3496/3388 → 4120/4020 | Không đổi nếu đọc full | XÁC NHẬN |
| ③ Develop | `og_develop.c` | scaler 6000 → 3840 × 2560 | Record 1:1 5952 × 2496 (mẫu `0xE22D4800`) | XÁC NHẬN có mẫu |
| ④ Orca | `og_orca.c` | H 2160 → 2560 | W 3840 → 5952, nhánh resize 8K | XÁC NHẬN chỗ |
| RAM vùng 3 | `og_memory.c` (mnav) | e00 40 × 2 + e01 15 × 2 | e01 22.5 × 2 (sát) hoặc cắt dòng | **cần đo** |
| ⑤ Encoder | `og_encoder.c` + `og_memory.c` | class 3 → slot 8K 3840 × 2560 | slot 8K 5952 × 2496, heap kind 1 | XÁC NHẬN chỗ |
| ⑥ Bitstream | `og_memory.c` | B1/B2 25/20 MB | khoảng 37/30 MB | SUY LUẬN |
| ⑦ MP4 | (mới) | không cần | **2 chỗ danh sách W** | XÁC NHẬN |
| ⑧ Playback | `og_encoder.c` | 3 chỗ | thêm W | XÁC NHẬN chỗ |

## 5. Những gì phải đo trên máy trước khi viết code 6K

1. Map MemoryNavigator thật (e00/e01/e12) và size Heap 5 ở Open Gate 25p 10-bit. Probe chỉ đọc.
2. Stride của khe e01/M1 khi W = 5952: 5952 hay 6144.
3. Encoder có nhận W = 5952 không, hay phải dùng 5888.

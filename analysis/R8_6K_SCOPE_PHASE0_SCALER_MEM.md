# Phase 0 — Slice 3.4/3.5/3.6: Scaler·Develop / Memory·MNav / Readout·Senwin

**Ngày:** 2026-12-15. **Phạm vi:** chỉ đọc ROM + code, không sửa source, không build, không ghi thẻ.
**ROM:** `qemu_model/flash/gang100.bin`, base `0xE0000000` (offset = addr − base). **Code:** `ml_build_r8_150/modules/ogate/ogate.c` (số dòng theo working tree hiện tại).
**Quy ước:** `1 M = 1 MiB = 1.048.576 B`; `[XÁC NHẬN]` = đã đọc trực tiếp ROM/code/log; `[SUY LUẬN]` = suy ra từ dữ liệu đã kiểm; `[CHƯA BIẾT]` = chưa có bằng chứng.
**Đối chiếu plan:** `analysis/R8_6K_SCOPE_DEEPSEEK_PLAN.md` §3.4–3.6, L1–L4, L9.

---

## 0. TL;DR — go/no-go cho 3 mảng

| Hạng mục | Kết luận | Nhãn | Chặn / điều kiện chính |
|---|---|---|---|
| **Scaler/Develop** | **GO có điều kiện**: format bảng biểu diễn được 5952×2496 và 4096×1716; stock đã có mode 1:1 | [XÁC NHẬN] | 5952 > outW stock lớn nhất (5484); phải sửa W ở ≥5 chỗ hard-code 3840; YUV stride hiện 4096 |
| **Memory** | **GO có điều kiện**, không vừa nếu giữ nguyên `e00×2 + e01×3` | [SUY LUẬN] | `e01×3` làm r3 vượt ~16.4–18.5 M; `e01×2` vừa (dư 3.4–4.8 M) **hoặc** dời `e01` sang r4 + cắt sensor |
| **Readout** | **GO** cho 24/25/30p | [XÁC NHẬN] | Readout slot 0 = 15.21 ms < 33.35/39.99/41.70 ms; 30p dùng row11, 24/25p dùng row12 (không phải row11) |
| **Cắt sensor ~2600 dòng** | **Chưa sẵn sàng**, chỉ là tối ưu | [CHƯA BIẾT] | Chưa xác định field Y-offset/centering; W senwin 5832/5400 < 5952; kéo theo aegrid/shading/OutImageSize |

---

## 1. §3.4 — Scaler & Develop

### 1.1 Bốn "record scaler" thực chất là 4 khối 16 B nằm trong 2 bảng

Plan ghi `0xE22CAB9C, 0xE22CAC0C, 0xE22DA668, 0xE22DA738` là "record 6000×3375 → 3840×2160". Kiểm ROM: chúng **không phải record độc lập**, mà là khối 16 B `{outW, inW, outH, inH}` nằm trong `PprchMvDevelop` rec[19] và `PprchMvDevelopMultDirect` md[0] (mỗi bảng có **2 khối** cho 2 đường/path):

| Khối | Địa chỉ | Thuộc record / offset | 4 word | Nghĩa |
|---|---|---|---|---|
| K1 | `0xE22CAB9C` | `PprchMvDevelop` base `0xE22C3E80`, rec[19]=`0xE22CA6B4`, **+0x4E8** | `3840, 6000, 2160, 3374` | outW, inW, outH, inH |
| K2 | `0xE22CAC0C` | rec[19], **+0x558** | `3840, 6000, 2160, 3374` | outW, inW, outH, inH |
| K3 | `0xE22DA668` | `MultDirect` md[0]=`0xE22D9D60`, **+0x908** | `3840, 6000, 2160, 3374` | outW, inW, outH, inH |
| K4 | `0xE22DA738` | md[0], **+0x9D8** | `3840, 6000, 2160, 3374` | outW, inW, outH, inH |

- [XÁC NHẬN] `inH = 3374 = 3375 − 1`; "6000×3375" chỉ là tên gọi, word thật là **3374**. Giống comment `ogate.c:684-688` (`inH-1`).
- [XÁC NHẬN] **H**: `og_dev_apply_v` ghi `+0x4F0=outH`, `+0x4F4=inH`, `+0x560=outH`, `+0x564=inH`; `og_md_apply_v` ghi `+0x910=outH`, `+0x914=inH`, `+0x9E0=outH`, `+0x9E4=inH`; đối chiếu ROM khớp 100% (`rec19+0x4F0=2160, +0x4F4=3374`, `md0+0x910=2160, +0x914=3374`). `rec19 +0x4C/+0x50 = 1840/1534`, tổng = 3374. [XÁC NHẬN]
- [SUY LUẬN — rất mạnh] **W**: `+0/+4 = outW/inW` cùng thứ tự với outH/inH; 8 khối `inW=6000` stock (4 cho 4K + 4 cho FHD) có dạng `{outW, inW, outH, inH}` (xem 1.2), gồm cặp 1:1 `{3744, 3744, 2106, 2106}`. Không tìm thấy code đọc trực tiếp 4 word này để khẳng định tên field (xem 1.6).
- **Bản FHD đi kèm** (cùng vị trí, để đối chiếu): `0xE22CBC10`=rec[22]+0x4E8 (`rec[22]=0xE22CB728`), `0xE22CBC80`=rec[22]+0x558, `0xE22DB064`=md[1]+0x908 (`md[1]=0xE22DA75C`), `0xE22DB134`=md[1]+0x9D8 — đều `{1920, 6000, 1080, 3374}`. [XÁC NHẬN]

### 1.2 Toàn bộ khối kích thước stock (bằng chứng cho "1:1" và trần outW)

Quét 32 record `PprchMvDevelop` (`0xE22C3E80 + i*0x57C`) tại `+0x4E8` và `+0x558`; 2 record `MultDirect` (`0xE22D9D60 + i*0x9FC`) tại `+0x908/+0x9D8`:

| Record | Khối `{outW, inW, outH, inH}` | Ghi chú |
|---|---|---|
| dev rec[19] | `{3840, 6000, 2160, 3374}` | 4K movie — đường OG hiện tại |
| dev rec[20] | `{4264, 6000, 2400, 3374}` | Digital IS Standard (không dùng khi IS off) |
| dev rec[21] | `{5484, 6000, 3084, 3374}` | **outW stock lớn nhất = 5484** |
| dev rec[22] | `{1920, 6000, 1080, 3374}` | FHD |
| dev rec[13..18] | `{3000, 6000, 1687, 3374}` / `{3000, 6000, 1684, 3374}` | 6000→3000 (tỉ lệ 2.0) |
| dev rec[23..28] | `{3744, 3744, 2106, 2106}` | **1:1 thật** (cả W và H); khối 2 = `{1,1,1,1}` (không dùng) |
| dev rec[4] | `{1920, 3840, 1080, 2160}` | 3840→1920 |
| dev rec[29] | `{1920, 3744, 1280, 2496}` | **inH = 2496 đã có trong stock**; b0/b1=1376/1120 |
| md[0] / md[1] | `{3840, 6000, 2160, 3374}` / `{1920, 6000, 1080, 3374}` | trùng dev rec[19]/[22] |

- [XÁC NHẬN] **Stock có mode 1:1** (3744→3744, 2106→2106) → "scaler có hỗ trợ 1:1 không?" = **có, trong bảng này**.
- [XÁC NHẬN] `inW` stock lớn nhất = **6000**; `outW` stock lớn nhất = **5484**; 5952 vượt outW stock 468 px (+8.5%). Chưa có record 6000→4096 hay 6000→5952.
- `b0/b1` **không phải số band**: là 2 đoạn dọc, `b0+b1 = inH` (rec19: 1840+1534=3374; rec23 1:1: 1184+922=2106; rec29: 1376+1120=2496). `b0=0` vẫn hợp lệ (rec[0], [2], [8]).
- → Không có "band count" cố định chặn 6K; chỉ cần chọn cặp `(b0,b1)` mới cho `inH` 6K và kiểm 73/63 rule.

### 1.3 Literal pointer `0xE021370C` / `0xE02138A8`

| Literal | Word | Cách dùng trong ROM |
|---|---|---|
| `0xE021370C` | `0xE22C3E80` | `0xE0213588: ldr r0,[pc,#384]` (literal `0xE021370C`), rồi `0xE02135C8: add.w r4,r0,r4,lsl#2` với `r4 = index*351` (`movw r0,#0x15F` @`0xE0213582`) → base **`0xE22C3E80`**, stride **0x57C** (351×4). Đây là bảng `PprchMvDevelop`. [XÁC NHẬN] |
| `0xE02138A8` | `0xE22D9D50` | được load bởi nhiều hàm MultDirect (`0xE0213762`, `0xE021377A`, `0xE02137A2`, `0xE02137BC`, `0xE02137E8`, `0xE0213802`, `0xE0213824`, `0xE021384E`). `OG_MD_COPY_BASE=0xE22D9D30`, `md[0]=0xE22D9D60`. [XÁC NHẬN] |

Ghi chú: `0xE0213708 = 0xE22C3CE8` nằm trong cùng pool (code `0xE02135E8/0xE0213608/0xE0213648` trừ 4/8 byte rồi index); đó là họ bảng khác, không phải base `0xE22C3E80` mà `ogate` patch (base `0xE22C3E80` được nạp trực tiếp từ `0xE021370C` tại `0xE0213588`).

### 1.4 `ogate` hiện đang sửa gì (và không sửa gì)

| Nhóm | Fields bị ghi | W? | Bằng chứng |
|---|---|---|---|
| `ogate_scaler_apply` (`ogate.c:1119`) | copy 32×`0x57C` của dev + `0x1428` của md sang RAM; `rec19` b0/b1 `1840/1534` (hoặc `2176/1824` khi `th>=2160 && og_inh`); H tại `+0x4F0/+0x4F4, +0x560/+0x564`, md tại `+0x910/+0x914, +0x9E0/+0x9E4`; các field dẫn xuất (73/63 rule, `ogate.c:940-1100`) | **Không** | `og_dev_apply_v`/`og_md_apply_v` không có rule cho `+0x4E8/+0x4EC, +0x558/+0x55C, +0x908/+0x90C, +0x9D8/+0x9DC` |
| `ogate_scaler_upgrade_inh` (`ogate.c:1214`) | copy lại rec19/md0, đặt `b0=2176,b1=1824`, `inH=4000`, `outH=th` khi sensor 3:2 bật | **Không** | `ogate.c:1225-1235` |
| `ogate_devpath_apply` (`ogate.c:4547`) | 85 record ×`0x190`; 6 record khớp `W=3840,H=2160,raw=0x0138A980`; ghi H `+0x6C/+0x78`, `+0x10/+0x98`, raw `+0x130 = 6048*4020`, yuv `+0x170 = 6144*th_al` | **Không** (giữ W `+0x68/+0x74=3840`) | `ogate.c:4581-4595` |
| `ogate_postdev_apply` (`ogate.c:3164`) | 5 slot RAM; `+0x34/+0x3C=th/2`, `+0x58/+0x68=th/th−1`, `+0xC8/+0xD0=th:inH`, `+0xF4/+0x104 = ((th−1)<<16) \| 3839` | **Không** (`+0x14/+0x54=3840`, `+0x64=3839` giữ nguyên) | `ogate.c:3233-3249`; ROM `0xE22636C4 +0x14=3840, +0x54=3840, +0x64=3839, +0xF4=0x086F0EFF` |
| `ogate_imgsize_apply` (`ogate.c:473`) | OutImageSize col6/col13 H `3496→4120`; W giữ **6192** | Không | `0xE1F64788/0xE1F647F8`; ROM rec[6]/[13] = 6192×3496, rec[12] = 6192×4120 |
| `ogate_encsize2_apply` (`ogate.c:1408`) | S2 `0xE05CF0C4`: `movw r0,#3840`; S1 redirect TBB; H `movw` | **Có, nhưng cứng 3840** | `ogate.c:1439` |
| `ogate_encsize_live_apply` (`ogate.c:1571`) | quét `0x23200..0x24000` cặp `W=3840,H=2160`; chỉ ghi H (`a+4`) | **Không** | `ogate.c:1584-1598`; repatch `1640-1648` |
| `OG_SCALER_R0..R3` (`ogate.c:689-692`) | chỉ là `#define`, **không dùng** (không có code đọc W 4 khối) | — | grep `OG_SCALER` chỉ thấy định nghĩa |

- [XÁC NHẬN] **Đường scaler hiện tại chỉ đổi H** (và `b0/b1`, rule dẫn xuất); **W của 4 khối vẫn 3840/6000**.
- [XÁC NHẬN] `DevPathParam` 6 record (0,1,2,4,5,6) `3840×2160, raw=0x0138A980, yuv=0x00CC0000`; còn 3 record nữa (17,18,19) `3840×2160` nhưng `raw=0x0079EB00` (không thuộc nhóm OG). [XÁC NHẬN]

### 1.5 6000→5952 và 6000→4096 có biểu diễn được không?

| Mục tiêu | `{outW,inW,outH,inH}` đề xuất | So với stock | Kết luận |
|---|---|---|---|
| **5952×2496** (1:1 gần đúng, 0.992) | `{5952, 6000, 2496, 2516}` hoặc `inH=2600` | 1:1 có stock (`3744→3744`); outW 5952 > max stock 5484; 6000→5952 = 1.008 nằm giữa 6000→5484 (1.094) và 6000→3000 (2.0) | Format **biểu diễn được** [XÁC NHẬN]; phần cứng chấp nhận 5952 = [CHƯA BIẾT] |
| **4096×1716** (fallback 1.465) | `{4096, 6000, 1716, 2514}` (pixel vuông; 6000×1716/4096 ≈ 2513.7) | outW 4096 < 5484; tỉ lệ 1.465 nằm giữa stock; inH 2514 không có stock (gần 2496 của rec29) | Format **biểu diễn được** [SUY LUẬN]; rủi ro thấp hơn 5952 |

- [XÁC NHẬN] W/H đều là `u32` trong record; `2496` đã xuất hiện (rec29 `inH`), `3744→3744` 1:1 đã có.
- [SUY LUẬN] Với 5952×2496 cần `b0/b1` mới (không dùng 1840/1534 vì `inH` khác 3374). Có thể lấy mốc rec29 `b0=1376,b1=1120` cho `inH=2496`, hoặc suy theo tỉ lệ ~54.5/45.5 cho 2516/2600; **b0/b1 chính xác + kiểm 73/63 rule = làm ở Phase 1**.
- [SUY LUẬN] Fallback 4096×1716 nếu giữ `inH=3374` (16:9) thì tỉ lệ dọc bị nén 1.34× (anamorphic); muốn pixel vuông phải có `inH≈2514` → **cũng cần cắt sensor ~2514 dòng** (hoặc chấp nhận anamorphic). Đây là điểm cần chốt ở Phase 1.

### 1.6 Width gates: nếu đặt outW=5952 thì chỗ nào từ chối / bỏ qua?

| Vị trí | Điều kiện hiện tại | Hành vi khi W=5952 | Bằng chứng |
|---|---|---|---|
| `ogate_table_apply` | `*(rec+0) != 3840` (bảng `0xE1F80BAC`, stride 20, rec[7..13], `rec[0]=W,H,code,idx,idx`) | **Refuse cả batch**: "table: rec[…] is 5952 x 2160, expected 3840 x 2160 - refused", `NotifyBox`; không ghi H nào | `ogate.c:757-765`; ROM rec[7]=`0xE1F80C38` = `3840×2160`, rec[0]=`4096×2160` |
| `ogate_devpath_apply` | match `r[0x68]==3840 && r[0x6C]==2160 && r[0x74]==3840 && r[0x78]==2160 && r[0x130]==0x0138A980` | `hits != 6` → log "expected 6 hits, got 0", **không redirect 4 literal**, không patch gì | `ogate.c:4581-4602` |
| `ogate_postdev_apply` | ghi `+0xF4/+0x104` low16 = **3839** cứng; W `+0x14/+0x54/+0x64` không ghi | PostDev vẫn mô tả W=3840 (W−1=3839) trong khi scaler ra 5952 → **lệch W / crop sai** | `ogate.c:3241,3248-3249`; ROM `0xE22636C4` |
| `ogate_encsize2_apply` | S2 = `movw r0,#3840` | Encoder vẫn nhận W=3840 (H=th) | `ogate.c:1439`; `0xE05CF0C4` |
| `ogate_encsize_live_apply` / repatch | match cặp `W=3840 && H=2160`; chỉ ghi H | cặp `5952×2496` **không match**; nếu đã sửa W=5952 thì cũng không match (cần sửa cả match + ghi cả W) | `ogate.c:1584-1598, 1640-1648` |
| Playback `MVP_GetMovieSize` | `0xE0B195C8 cmp.w r1,#3840`; `0xE0B195CE cmp.w r1,#1920`; `0xE0B195DA cmp.w r1,#2160` | clip 5952 **không khớp 3840/1920** → không được nhận index UHD; ogate hiện chỉ patch nhánh H (2160) | `ogate.c:270-330`; ROM `0xE0B195C8` |
| Encoder class / playback index | `0xE05ADABC` (class 3840×any), `0xE0B19EB6` (size index 2160) | các gate này thuộc §3.2/3.3; 6K cần rà lại | `ogate.c:391-449` |
| ROM tổng quát | 44 chỗ `cmp #3840`, 162 chỗ `cmp #4096` (plan §3.2) | chưa audit trong slice này | plan §3.2 |

- [XÁC NHẬN] Guard đúng như plan nhắc (`rec+0 != 3840`) nằm ở **`ogate.c:757`**, nhưng nó là guard của **bảng kích thước ghi hình `0xE1F80BAC`**, không phải của 4 khối scaler. 4 khối scaler **không bị code nào kiểm W**; hiện cũng **không có code nào ghi W**.
- [XÁC NHẬN] Bảng `0xE1F80BAC` đã có sẵn record `4096×2160` (rec[0..6]); `ogate_table_apply` bỏ qua chúng (chỉ quét rec[7..13]). 5952 là giá trị mới hoàn toàn.
- [SUY LUẬN] Muốn thử 6K phải sửa tối thiểu: guard `ogate.c:757` (cho W đích), match `ogate.c:4581`, PostDev W (`+0x14/+0x54/+0x64/+0xF4/+0x104`), `ogate.c:1439`, và match/ghi W ở `1584-1598/1640-1648` — chưa kể `cmp #3840/#4096` ở §3.2/3.3.

### 1.7 Trần line-width / buffer

| Bằng chứng | Giá trị | Nhãn |
|---|---|---|
| YUV buffer `e01` = DevPathParam `yuv` = `6144 × H_al` cho W=3840 | stock `0x00CC0000 = 6144×2176`; OG `0x00F00000 = 6144×2560` | [XÁC NHẬN] |
| `e01` = `4096 × H × 1.5`; "1.6 B/px" chỉ vì 3840 được pad lên **4096** | 4096×2176×1.5 = 0xCC0000 | [XÁC NHẬN] |
| Raw buffer `e12` = `6048 × H_raw` | stock `6048×3388 = 0x0138A980`; case4 `6048×4096 = 0x017A0000`; DevPath raw `6048×4020 = 0x0172FC80` | [XÁC NHẬN] |
| Encoder frame `B1` = `25.00 MiB = 4096 × 2560 × 2.5` (10-bit 4:2:2) | `R8_OGATE_4K50P_DEBUG.md` §6.1 | [SUY LUẬN] (dẫn từ tài liệu trước) |
| `PprchMvDevelop` inW max 6000; outW max 5484; không có record 4096/5952 | quét 32+2 record (mục 1.2) | [XÁC NHẬN] |
| Có `cmp/limit` cứng nào trong đường scaler/develop không? | **Không tìm thấy** trong bảng/record; chưa quét hết code tiêu thụ | [CHƯA BIẾT] |

- [SUY LUẬN] Với 5952, YUV cần `stride ≥ 5952` (pixel vuông, 1.5 B/px): `S=5952 → 8928×2496 = 21.252 M/khung`; nếu pad theo quy ước 4096→4096 (1024/2048) thì `S=6144 → 9216×2496 = 21.938 M`; nếu pad kiểu 4096→8192 thì `29.25 M`. **Chưa biết stride thật** [CHƯA BIẾT].
- [SUY LUẬN] "Trần 4096" đáng ngờ nhất là **quy ước buffer YUV 4096-pad** (và B1 25 MiB của encoder), không phải một lệnh `cmp #4096` trong bảng scaler. Cần §3.3 + thí nghiệm để xác nhận.
- [XÁC NHẬN] OutImageSize là `6192×4120` (sensor→ISP), W=6192 > 5952; không phải gate W cho 6K (chỉ cần H nếu cắt sensor).
- [XÁC NHẬN] `b0/b1` không phải "số band"; không có giới hạn band count.

---

## 2. §3.5 — Memory (MemoryNavigator `*0x88BC`, map m7)

### 2.1 Layout và state hiện tại

- `*0x88BC` = con trỏ object MNav; sub-map `m7` ở **`m + 0x1388`** (hàm lookup `0xE0A2B48C`: `0xE0A2B4EE movw r1,#5000` = 0x1388; `OG_MNAV_M7_OFS=0x1388`, `ogate.c:4359`). Mỗi entry 16 B `{region, ofs, size, cnt}`: `e00=+0`, `e01=+0x10`, `e12=+0x120`. [XÁC NHẬN]
- Tổng vùng RAM (bảng `0xE0A2ABCC`, `OGPROBE_2026-12-09_round4_hw.log`: in R4=`0xE0A2ABDC`, R5=`0xE0A2ABE0`; m7 dùng reg 3/4): **reg 3 = `0x07F50000` = 127.3125 M**; **reg 4 = `0x04D55300` = 77.333 M**. [XÁC NHẬN]
- Stock m7 (`0x019703C0`): `e00 = r3,0,0x02A70000,×3` (vừa khít 0x07F50000); `e01 = r4,0,0x00CC0000,×3`; `e12 = r4,0x02640000,0x0138A980,×2` (kết thúc đúng 0x04D55300). [XÁC NHẬN — probe round4]
- Case 4 hiện tại (`ogate.c:4358-4377, 4408-4433`; log/plan L9): `e00=r3:0x02800000×2`; `e01=r3:0x05000000/0x00F00000×3`; `e12=r4:0/0x017A0000×3`. [XÁC NHẬN]

| Entry | Region | Offset | Size | Cnt | Vùng dùng | Ghi chú |
|---|---|---|---|---|---|---|
| `e00` stock | 3 | 0 | `0x02A70000` (42.4375 M) | 3 | 0 → `0x07F50000` | toàn bộ r3 |
| `e00` case4 | 3 | 0 | `0x02800000` (40.000 M) | 2 | 0 → `0x05000000` | 80 M |
| `e01` stock | 4 | 0 | `0x00CC0000` (12.750 M) | 3 | 0 → `0x02640000` | 38.25 M |
| `e01` case4 | 3 | `0x05000000` | `0x00F00000` (15.000 M) | 3 | 80 → 125 M | 45 M; kết thúc `0x07D00000` |
| `e12` stock | 4 | `0x02640000` | `0x0138A980` (19.54 M) | 2 | `0x02640000` → `0x04D55300` | 39.08 M |
| `e12` case4 | 4 | 0 | `0x017A0000` (23.625 M) | 3 | 0 → `0x046E0000` | 70.875 M |

- [XÁC NHẬN] `e12` nằm ở **r4 trong cả 10 sub-map**; `e01` nằm r3 ở 5/10 map, r4 ở 5/10 map — **stock m7 chính là `e01` ở r4** (cùng `e12` r4). Vì vậy "dời e01 sang r4" là trở về layout stock của m7, không phải điều mới. [XÁC NHẬN — probe round4]
- [XÁC NHẬN] `e12` bắt buộc r4 (cả 10 map); probe round4 chỉ in `e00` của m7 (r3); các map khác chưa kiểm `e00`.

### 2.2 Công thức e01/e12 — và có hàm nào tính từ W/H không?

| Buffer | Quan hệ đã kiểm | Bằng chứng |
|---|---|---|
| `e01` (YUV) | `e01.size = 4096 × H_yuv × 1.5 = 6144 × H_yuv` | stock `0xCC0000 = 6144×2176 = 4096×2176×1.5`; OG `0xF00000 = 6144×2560 = 4096×2560×1.5`; `e01` **bằng đúng** `DevPathParam.yuv` (`+0x170`: stock `0xCC0000`, OG `0xF00000`) [XÁC NHẬN] |
| `e12` (RAW) | `e12.size = 6048 × H_raw` | stock `6048×3388 = 0x0138A980` (H = 3368 + 20); case4 `6048×4096 = 0x017A0000`; `DevPathParam.raw` 4K-3:2 = `6048×4020 = 0x0172FC80` (4000+20) [XÁC NHẬN] |
| Tổng quát | `e01 = stride_YUV × H_out × 1.5` (stride 4096 ở 4K); `e12 = 6048 × H_raw` | [SUY LUẬN] cho 6K |

- **Nguồn kích thước trong ROM:** không thấy hàm `W×H` nào trong vùng MemoryNavigator (`0xE0A2A800..0xE0A2D200`) — không có hằng `u32` `6048`/`4096` hay phép nhân kích thước ở đó. Thay vào đó, hàm init MNav `0xE0A2B7BE..0xE0A2C4FC` (prologue đọc `*0x88BC` tại `0xE0A2B7C4/0xE0A2B7C8`) dùng **hằng số stock**:
  - `0x02A70000` = `e00.size` stock → literal **`0xE0A2C510`**, load tại `0xE0A2C15A`;
  - `0x0138A980` = `e12.size` stock → literal **`0xE0A2C514`**, load tại `0xE0A2C17C`;
  - `0x00CC0000` = `e01.size` stock → `movw` tại **`0xE0A2C15E`**;
  - `0x02640000` = `e12.ofs` stock → `movw` tại **`0xE0A2C174`**.
  [XÁC NHẬN: 4/4 hằng stock có mặt + đúng giá trị; SUY LUẬN: đây là nơi khởi tạo entry m7; chưa trace từng store tới offset +0x1388/+0x1398/+0x14A8]
- **Phía encoder (CVrm):** theo `R8_OGATE_4K50P_DEBUG.md` §6.2–6.3, `M2 = (h/2)×1024 = 1.25 M`/khung, `M3 = (h/4)×1024 = 0.625 M`/khung (chỉ phụ thuộc **H**), `M1 = 15.00 M = 4096×2560×1.5` (per-frame YUV, cùng quy ước 4096-pad). Không thấy W trong các công thức `M2/M3` → thêm một dấu hiệu "4096-pad" nằm ở phía encoder, không phải MNav. [SUY LUẬN từ tài liệu trước]
- **Kết luận:** kích thước mnav là **bảng/hằng số khởi tạo**, không tự tính lại theo W/H live. Vì vậy 6K **phải tự patch map RAM** (`*0x88BC` → m7) như `ogate` đang làm; không thể trông chờ Canon tự scale.
- **Sửa lại con số plan:** plan viết "`e01` = 1.6 B/px cho 3840×2560 → 5952×2496 = 23.8 MB". Thực tế `e01` là `4096×H×1.5`; 1.6 B/px chỉ do pad 3840→4096. Với 5952, per-frame = `stride × 2496 × 1.5`; nếu stride 5952 → **21.25 M**, 6144 → **21.94 M**, 8192 → **29.25 M**; 23.8 MB (22.67 M) tương ứng giả định 1.6 B/px (stride ~6342). Stride thật = [CHƯA BIẾT].

### 2.3 Ngân sách hiện tại (4K OG 3840×2560)

| Vùng | Dùng | Tổng | Dư |
|---|---:|---:|---:|
| **r3** | `e00` 80 + `e01` 45 = **125.00 M** | 127.3125 M | **2.31 M** (`0x250000`) |
| **r4** | `e12` 70.875 M | 77.333 M | **6.46 M** (`0x675300`) |

[XÁC NHẬN — code case4 + bảng vùng; plan L9 ghi ~125/127.3 M]

### 2.4 Ước lượng 6K (5952×2496)

**`e01` (YUV) mỗi khung** — `stride × 2496 × 1.5`:

| Stride giả định | /khung | ×2 | ×3 | Nhãn |
|---|---:|---:|---:|---|
| 5952 (khít W) | 21.252 M | 42.504 M | 63.756 M | [SUY LUẬN] |
| 6144 (pad 1024/2048) | 21.938 M | 43.875 M | 65.812 M | [SUY LUẬN] |
| 8192 (pad 4096) | 29.250 M | 58.500 M | 87.750 M | [SUY LUẬN] |
| 1.6 B/px (như plan) | 22.669 M | 45.337 M | 68.006 M | [SUY LUẬN] |

**`e12` (RAW)** — `6048 × H_raw`; giả định margin +20 dòng như stock 3368→3388:

| Cửa sổ sensor | `H_raw` | /khung | ×2 | ×3 | Nhãn |
|---|---:|---:|---:|---:|---|
| full 4000 (không cắt) | 4096 | 23.625 M | 47.250 M | 70.875 M | [XÁC NHẬN — case4] |
| cắt 2600 (plan) | 2620 | 15.112 M | 30.223 M | 45.335 M | [SUY LUẬN] |
| cắt 2516 | 2536 | 14.627 M | 29.254 M | 43.882 M | [SUY LUẬN] |

**`e00`** (chưa rõ consumer):
- giữ case4: `40 M × 2 = 80 M`; giảm `×1 = 40 M` (cần kiểm);
- nếu `e00` là buffer 4 B/px: case4 `0x02800000 = 4096×2560×4` (40 M) khớp; nhưng stock `0x02A70000 = 4096×2716×4` (42.4375 M; `2716` không khớp chiều cao chuẩn nào) — [SUY LUẬN, không chắc]; khi đó 6K cần `≈5952×2496×4 = 56.67 M`/buffer (×2 = 113.34 M) hoặc `6144`-stride = 58.5 M (×2 = 117.0 M) → **e00 phải tăng**, không giảm. [CHƯA BIẾT]

### 2.5 Bảng ngân sách các phương án (r3 / r4)

Giả định `e01` stride 5952 (ghi chú nếu 6144), `e12` full trừ khi ghi "cắt 2600"; `e00×2=80` trừ khi ghi khác. `e12` luôn r4; `e01` ở r3 trừ khi ghi "→r4". Đơn vị M (MiB).

| # | Phương án | r3 dùng (dư) | r4 dùng (dư) | Kết quả |
|---|---|---|---|---|
| 0 | Baseline 4K: e00 80 + e01 45; e12 full×3 | 125.00 (+2.31) | 70.88 (+6.46) | hiện tại |
| A | e00×2 80 + **e01×3** (63.76); e12 full×3 | 143.76 (**−16.44**) | 70.88 (+6.46) | **KHÔNG VỪA** |
| B | e00×2 80 + **e01×3** (6144: 65.81); e12 full×3 | 145.81 (**−18.50**) | 70.88 (+6.46) | **KHÔNG VỪA** |
| C | e00×2 80 + **e01×2** (42.50); e12 full×3 | 122.50 (+4.81) | 70.88 (+6.46) | **VỪA** (stride 5952) |
| D | e00×2 80 + **e01×2** (6144: 43.88); e12 full×3 | 123.88 (+3.44) | 70.88 (+6.46) | **VỪA** |
| E | e00×2 80 + **e01×2** (1.6 B/px: 45.34); e12 full×3 | 125.34 (+1.97) | 70.88 (+6.46) | VỪA sát |
| F | e00×2 80 + **e01×2** (8192: 58.50); e12 full×3 | 138.50 (**−11.19**) | 70.88 (+6.46) | **KHÔNG VỪA** |
| G | **e00×1** 40 + e01×3 (63.76); e12 full×3 | 103.76 (+23.56) | 70.88 (+6.46) | VỪA nếu e00×1 chạy |
| H | e00×2 80 + e01×2 (42.50); **e12 cắt×3** (45.34) | 122.50 (+4.81) | 45.34 (+32.00) | VỪA |
| I | e00×2 80; **e01→r4 ×1** (21.25); **e12 cắt×3** | 80.00 (+47.31) | 66.59 (+10.75) | VỪA (cần cắt, e01×1) |
| J | e00×2 80; **e01→r4 ×2** (42.50); **e12 cắt×2** (30.22) | 80.00 (+47.31) | 72.73 (+4.61) | VỪA (cần cắt + e12×2) |
| K | **e00 4B/px×2** (113.34/117.00); **e01→r4 ×2**; **e12 cắt×2** | 113.34 (+13.97) | 72.73 (+4.61) | VỪA nếu e00 tăng theo W |
| L | **e00 4B/px×2** (113.34) + e01 r3×2 (42.50); e12 full×3 | 155.85 (**−28.54**) | 70.88 (+6.46) | **KHÔNG VỪA** |
| M | Fallback 4096×1716: e00×2 80 + e01×3 (10.055×3=30.16); e12 full×3 | 110.16 (+17.15) | 70.88 (+6.46) | VỪA (nhưng cần `inH≈2514`/cắt sensor hoặc chấp nhận anamorphic) |

- [XÁC NHẬN] Các phép cộng/trừ trên dùng đúng tổng vùng `0x07F50000`/`0x04D55300` và các size trong code/ROM.
- [SUY LUẬN] Các phương án C/D (chỉ đổi `e01` 3→2) là **ít thay đổi nhất**, nhưng là tổ hợp **chưa có tiền lệ** (`e01×2` ở r3 + `e12×3`); tiền lệ cũ là case 1: `e01×2` ở r4 + `e12×2`. A/B bị chặn bởi r3; G cần chứng minh e00×1; I/J/K cần cắt sensor (và J/K cần giảm `e12` 3→2 — J gần với depth pattern của case 1 nhất).

### 2.6 Trả lời 3 câu hỏi của plan

**(a) `e01 ×2` có chạy được không?**
- [XÁC NHẬN] Tiền lệ trên máy: log `analysis/hardware_session_20261206_2035/OGATE.LOG` (case 1, 4K 30p) apply `e01=0x00F00000 ×2` **nhưng `e01` vẫn ở r4** (`ofs 0`) và **`e12×2`** (`ofs 0x1E00000`, `sz 0x017A0000`), tổng r4 = 30 + 47.25 = 77.25 M ≤ 77.33 M. Case 1 không đổi region e01 (`ogate.c:4435-4446`). Plan cũng ghi "x2 vẫn lên LV, x3 không làm mất lỗi 30p".
- [SUY LUẬN] **Chưa có tiền lệ cho `e01×2` ở r3 + `e12×3`** (các phương án C/D/H): đó là tổ hợp mới, chưa test; chỉ có tiền lệ `e01×2 (r4) + e12×2 (r4)`.
- [XÁC NHẬN] Cấu hình 4K50 10-bit đang chạy dùng `e01×3`, `e12×3` (case 4 hiện tại); chuyển về ×2 là **giảm độ sâu ring YUV** so với bản đang chạy → REC 6K 24/25p với ×2 chưa được chứng minh [CHƯA BIẾT].
- [XÁC NHẬN] Nếu ×2 ở r3 thì r3 vừa (dư 4.81 M với stride 5952; 3.44 M với 6144); ×3 thì không vừa với e00×2 (A/B). Cần test LV trước, rồi REC 10 s; ưu tiên phương án có tiền lệ gần nhất (J: e01×2 r4 + e12×2 r4, nhưng e12 phải cắt).

**(b) Có giảm `e00` được không?**
- [XÁC NHẬN] Case 4 đã giảm so với stock: `0x02A70000×3` (127.31 M) → `0x02800000×2` (80 M).
- [SUY LUẬN] Giảm tiếp ×1 (40 M) sẽ cho e01×3 vừa (G), nhưng chưa có bằng chứng consumer e00 chịu được 1 buffer; nếu e00 là buffer 4 B/px thì 6K phải **tăng** e00 chứ không giảm.
- [CHƯA BIẾT] consumer thực của `e00`; chưa thấy tài liệu/log nào gọi tên. Đề xuất: đo/đọc e00 khi đổi mode trước khi dựa vào e00×1.

**(c) Có dời `e01` sang r4 được không?**
- [XÁC NHẬN] Được về mặt region: stock m7 vốn có `e01=(r4,0,0xCC0000,×3)`, `e12=(r4,0x02640000,0x138A980,×2)`; 5/10 map có e01 ở r4. `e12` bắt buộc r4 (10/10 map).
- [XÁC NHẬN — số học] Với `e12` full×3 (70.875 M), r4 chỉ còn 6.46 M → **không chứa được e01** (kể cả ×1 21.25 M).
- [SUY LUẬN] Dời e01 sang r4 chỉ khả thi sau khi cắt sensor: `e12 cắt×3` = 45.34 M → chứa `e01×1` (21.25 M) → r4 66.59 M, dư 10.75 M; hoặc `e12 cắt×2` = 30.22 M → chứa `e01×2` (42.50 M) → 72.73 M, dư 4.61 M.
- [SUY LUẬN] Nếu e00 phải tăng theo W (K), dời e01 sang r4 là **bắt buộc**; r3 khi đó chỉ còn e00 (113.34–117.0 M, dư 10–14 M).

**(d) Cắt sensor (~2600 dòng) tiết kiệm gì?**
- [SUY LUẬN] `e12` ×3 giảm từ 70.875 M (H_raw 4096) → 45.335 M (H_raw 2620) ≈ **−25.54 M** trong r4 (~−36%); nếu ×2: 47.25 → 30.22 M. Đổi lại: phải sửa senwin + develop + aegrid/shading/OutImageSize và xác nhận centering (mục 3.2).

---

## 3. §3.6 — Readout & cửa sổ sensor

### 3.1 Đường 24/25/30p: row 13 → slot 0

| Mục | Giá trị ROM | Nhãn |
|---|---|---|
| Bảng row→slot | `0xE1393C9C`, stride 4: row 6=`6` @`0xE1393CB4`; row 11=`0` @`0xE1393CC8`; row 12=`0` @`0xE1393CCC`; **row 13=`6` @`0xE1393CD0`**; row 14=`7` @`0xE1393CD4` | [XÁC NHẬN] |
| Patch của ogate | `0xE1393CD0: 6→0` (row 13 → slot 0); `0xE1393CB4: 6→0` (row 6 → slot 0) | [XÁC NHẬN] `ogate.c:4653-4658`; ROM đọc đúng `6` |
| Slot 0 | `6192×4120`, DIGIC `D2413064 = 0x405 = 1029 HD` → `(1029+1)×4 = 4120` dòng | [XÁC NHẬN] `R8_SENSOR_BLOBS_DECODED.md`; `OGPROBE_HW_BLOB.LOG:312` |
| Readout slot 0 | `1029 × (798/54) µs = 15.206 ms` | [XÁC NHẬN] |

### 3.2 Bảng timing đã đọc lại từ ROM (stride 34 = 17×u16; `f2=30p, f3=25p, f4=24p`)

Base: `T0=0xE138CFC4`, `T1=0xE138D208`, `T2=0xE138D44C`, `T3=0xE138D690`, `T4=0xE138D8D4`, `T5=0xE138DB18`, `T6=0xE138DD5C`; `row r` tại `base + r*34`; `fps f` tại `+2*f`. [XÁC NHẬN]

| Row | Dùng cho | T0 (HD) | T2 (HD) | T3 | T4 | T6 (µs) | Địa chỉ tiêu biểu |
|---|---|---|---|---|---|---|---|
| **11** | **30p** | `2257` (`0xE138D13E`) | **`1244`** (`0xE138D5C6`) | `169` (`0xE138D80A`) | `798` (`0xE138DA4E`) | **`12192`** (`0xE138DED6`) | `T0 f2` |
| **12** | **25p** | `2706` (`0xE138D162`) | **`2068`** (`0xE138D5EA`) | `169` (`0xE138D82E`) | `798` (`0xE138DA72`) | **`18281`** (`0xE138DEFA`) | `T0 f3` |
| **12** | **24p** | `2822` (`0xE138D164`) | `2068` | `169` | `798` | `18281` | `T0 f4` |
| **13** (stock) | 4K 16:9 | `2255/2703/2818` (`0xE138D182`, `0xE138D184`, `0xE138D186`) | `1174` (`0xE138D60A` f2; `0xE138D60C/60E` f3/f4) | `202` (`0xE138D84E` f2) | `799` (`0xE138DA92` f2; `94/96` f3/f4) | `11686` (`0xE138DF1A` f2; `1C/1E` f3/f4) | bị ogate thay |

Ghi chú: các địa chỉ trong bảng là word của **fps đang dùng** (f2/f3/f4); ogate ghi word cách đó 2 B (gồm f1=0 + f2) hoặc 4 B (f3+f4) tại `0xE138D180/184`, `0xE138D608/60C`, `0xE138D84C/850`, `0xE138DA90/94`, `0xE138DF18/1C` (`ogate.c:3614-3631`). [XÁC NHẬN]

- [XÁC NHẬN] **Sửa lại plan §3.6:** "24/25/30p dùng timing row 11 (T2=1244, T6=12192)" chỉ đúng với **30p**. Code hiện tại (`ogate.c:3605-3631`) dùng **row 11 cho 30p (fps2)** và **row 12 cho 24/25p (fps3/4, T2=2068, T6=18281)**; cả hai đều trên **slot 0** (row 13→slot 0). P1 trong plan ghi "row 11/12" là đúng.
- [XÁC NHẬN] `T6` khớp công thức `3000 + T2 × (T4/54)/2`: row11 `12191.8→12192`; row12 `18280.2→18281`.

### 3.3 Readout vs chu kỳ khung

| fps | row | T0 (HD) | Chu kỳ khung | T2 (HD → ms) | T6 | V-blank `T0−T3−T2` | Readout slot 0 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 29.97 | 11 | 2257 | **33.35 ms** | 1244 → 18.38 ms | 12192 µs | 844 HD = 12.48 ms | 15.21 ms |
| 25 | 12 | 2706 | **39.99 ms** | 2068 → 30.56 ms | 18281 µs | 469 HD = 6.93 ms | 15.21 ms |
| 23.98 | 12 | 2822 | **41.70 ms** | 2068 → 30.56 ms | 18281 µs | 585 HD = 8.65 ms | 15.21 ms |

- [XÁC NHẬN] Readout phần cứng 15.21 ms < mọi chu kỳ khung; T2 khai báo (18.38/30.56 ms) cũng < T0; dư V-blank 12.48/6.93/8.65 ms. → **Readout không phải nút chặn 6K ở 24/25/30p**.
- [SUY LUẬN] 6K dùng cùng slot 0 (cùng 4120 dòng đọc) nên readout/T2/T6 giữ nguyên; pixel count 5952×2496 = 14.86 Mpx vs 3840×2560 = 9.83 Mpx (**×1.51**). PostDev 4K đo 4.35 ms khi tắt lens correction (L4) → ước ~6.6 ms ở 6K; 30p còn 12.48 ms V-blank (đủ nếu các khối khác không tăng quá), 25p còn 6.93 ms (chặt hơn). [SUY LUẬN]
- [CHƯA BIẾT] Thời gian PostDev/ISP thực ở 6K; plan chỉ nhắm 24/25p chính, 30p tuỳ chọn.

### 3.4 Cửa sổ sensor (`senwin`) — hiện trạng và nếu cắt ~2600 dòng

**Hiện tại `ogate` sửa:**
- ROM `0xE10349D0` (`block2 0xE10349A0 +0x30`): `0x0D2816C8` (W=5832, H=3368) → `0x0FA016C8` (H=4000);
- ROM `0xE10349D4` (`+0x34`): `0x0D281518` (W=5400, H=3368) → `0x0FA01518` (H=4000);
- RAM live `0x0033E000..0x0033F000`: tìm 2 pattern trên và thay tương tự (Canon đọc bản RAM).
- [XÁC NHẬN] `ogate.c:550-555` (hằng), `562-622` (apply ROM), `1498-1503` (live), `1650-1664` (repatch); ROM block0 `0xE1034920` +0x30/34 = `0x0FA016C8`/`0x0FA01518` (5832×4000, 5400×4000); block2 = `0xE10349A0` +0x30/34 = `0x0D2816C8`/`0x0D281518` (5832×3368, 5400×3368). [XÁC NHẬN]

**Nếu cắt xuống H_win ~2600 dòng:**
- Cần sửa high-u16 H của 2 word trên: `2600 = 0x0A28` → `w1=0x0A2816C8`, `w2=0x0A281518`; nếu H_win=2516 (`0x09D4`) → `0x09D416C8`, `0x09D41518` (và bản RAM tương ứng). [SUY LUẬN]
- Kéo theo: develop `inH`/`b0,b1` (mục 1.4), `e12` = `6048×(H_win+20)` (giảm ~25.5 M ở ×3 nếu H_win=2600), `OutImageSize` H (đang 4120), `aegrid` (`0xE13AB68C` 3376→4000; `ogate.c:2958-2965`), shading (`4020/4120`). Cần audit lại toàn bộ nếu cắt. [SUY LUẬN]
- **Hai điểm chưa biết quan trọng:**
  1. **Centering/Y-offset**: block0 (4000 dòng) vs block2 (3368 dòng) chỉ khác H ở `+0x30/+0x34`, cộng thêm 12 byte đầu (`+0x00..+0x08`: mode/timing); **không thấy field Y-start rõ ràng**. Không rõ hardware tự center hay cắt từ đầu; nếu cắt từ đầu thì H=2600 lệch khung. [CHƯA BIẾT]
  2. **Width**: senwin W1=5832, W2=5400; **5952 > 5832**. Có thể develop inW=6000 (record) bao gồm OB/margin, nhưng chưa chứng minh readout window 5832 đủ cho output 5952; có thể phải tăng W senwin (và kiểm active 6000). [CHƯA BIẾT]

- [SUY LUẬN] Khuyến nghị: **lần chạy 6K đầu tiên không cắt sensor** (dùng `e12` full 23.625 M×3, chọn phương án C/D cho r3); chỉ cắt sau khi 6K cơ bản chạy, để giảm r4 và rolling shutter.

---

## 4. Go/no-go tổng hợp

| Hạng mục | Câu hỏi plan | Kết luận | Nhãn |
|---|---|---|---|
| Scaler 1:1 | Có chạy 1:1 ở 5952 không? | Stock có 1:1 (3744→3744, 2106→2106); 6000→5952 (1.008) biểu diễn được trong record; phần cứng/line-buffer chấp nhận 5952 chưa chứng minh | [XÁC NHẬN] format / [CHƯA BIẾT] HW |
| Scaler 4096 | 6000→4096 (1.465) có biểu diễn được? | Có: 4096 < outW stock max 5484; cần `inH≈2514` cho pixel vuông (cắt sensor) hoặc chấp nhận anamorphic | [SUY LUẬN] |
| Scaler W gates | Có bao nhiêu chỗ phải patch? | Tối thiểu: `ogate.c:757` (guard `rec+0!=3840`), `4581` (DevPath match), `1439` (encsize2 S2), `1584-1598/1640-1648` (live pairs), PostDev `3233-3249` (`3839` + W fields); thêm playback `0xE0B195C8`; §3.2 còn 44 `cmp #3840` | [XÁC NHẬN] |
| Line buffer / trần | Có trần 4096/6000/b0-b1 không? | Không thấy `cmp`/record chặn trong bảng scaler; `inW` max 6000, `outW` max 5484; YUV buffer dùng stride 4096 (e01=4096×H×1.5); `b0/b1` là 2 đoạn dọc, không phải band count | [XÁC NHẬN] dữ liệu / [CHƯA BIẾT] trần cứng |
| Memory e01×3 | Có vừa r3 không? | **Không** với e00×2: vượt 16.44 M (stride 5952) / 18.50 M (6144) | [XÁC NHẬN số học] |
| Memory e01×2 | Có chạy không? | Vừa r3 (dư 4.81/3.44/1.97 M); tiền lệ cũ là `e01×2` **r4** + `e12×2` (case 1), chưa có tiền lệ `e01×2` r3 + `e12×3`; chưa chứng minh REC 6K | [XÁC NHẬN] tiền lệ / [CHƯA BIẾT] REC 6K |
| Memory e00 | Giảm được không? | Case4 đã 3→2; ×1 cho e01×3 vừa nhưng consumer chưa rõ; nếu e00 4 B/px thì 6K phải tăng e00 | [CHƯA BIẾT] |
| Memory dời e01→r4 | Được không? | Được về region (stock m7 vốn vậy); chỉ vừa nếu cắt sensor (e12×3 45.34 + e01×1 21.25; hoặc e12×2 30.22 + e01×2 42.50) | [XÁC NHẬN] region / [SUY LUẬN] fit |
| Readout | 24/25/30p có đủ không? | Đủ: readout 15.21 ms; 30p row11 T2 18.38 ms/T6 12192; 25p row12 T2 30.56 ms/T6 18281; 24p T0 2822; dư V-blank 12.48/6.93/8.65 ms | [XÁC NHẬN] |
| Sensor crop | Cần gì cho ~2600 dòng? | H=0x0A28 ở `0xE10349D0/D4` + RAM; kéo theo inH/b0-b1/e12/OutImageSize/aegrid/shading; centering & W 5832<5952 chưa rõ | [CHƯA BIẾT] |

### Việc cần đo/chốt tiếp (Phase 0 → Phase 1)
1. **Stride YUV thật cho 5952** (quyết định e01 21.25/21.94/29.25 M và `DevPathParam.yuv`). [CHƯA BIẾT]
2. **`e00` là gì / có co theo W không** (quyết định giảm ×1 hay phải tăng và dời e01). [CHƯA BIẾT]
3. **Phần cứng scaler/PostDev có nhận outW=5952** (và `b0/b1` nào cho inH=2516/2600). [CHƯA BIẾT]
4. **Sửa W-gates** ở 1.6; test LV 6K trước REC, đúng 1 biến/lần.
5. **Sensor crop**: xác định field Y-offset/centering + W senwin; chỉ làm sau khi 6K cơ bản chạy.

---

## 5. Nguồn chính

- ROM: `0xE22C3E80+19*0x57C` (dev rec[19]), `0xE22D9D60` (md[0]), `0xE021370C/0xE02138A8` (literal), `0xE1F80BAC` (OG_TBL), `0xE1042D58` (DevPathParam), `0xE22636C4` (PostDev), `0xE1F64724` (OutImageSize), `0xE1034920/0xE10349A0` (senwin), `0xE138CFC4+34*row` (timing), `0xE1393C9C` (row→slot), `0xE0A2ABCC` (region sizes), `0xE0A2B7BE..0xE0A2C4FC` + pool `0xE0A2C500..0xE0A2C51C` (MNav init).
- Code: `ml_build_r8_150/modules/ogate/ogate.c` — các dòng đã dẫn ở trên (689-692, 757, 940-1100, 1119-1239, 1408-1489, 1552-1611, 1640-1648, 3046-3282, 3605-3669, 4349-4507, 4531-4641, 4653-4658).
- Log/tài liệu: `analysis/OGPROBE_2026-12-09_round4_hw.log` (m7 + region), `analysis/OGPROBE_HW_BLOB.LOG:312` (`D2413064=0x405`), `analysis/R8_SENSOR_BLOBS_DECODED.md`, `analysis/R8_OGATE_TIMING_ROM_ANALYSIS.md`, `analysis/R8_OGATE_4K50P_DEBUG.md`, `analysis/R8_OGATE_4K50_10BIT_STATUS.md`, `analysis/hardware_session_20261206_2035/OGATE.LOG` (e01×2 case1), `analysis/R8_6K_SCOPE_DEEPSEEK_PLAN.md`.

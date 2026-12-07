/** Open Gate trên Canon EOS R8 1.5.0 — bản đồ địa chỉ đã xác nhận.
 *
 * Đây là bản R8 của analysis/r6_reference/og_r6_190.h.txt (R6 1.9.0).
 * Mỗi mục ghi rõ NGUỒN: "HW" = đọc được trên máy thật qua ogprobe,
 * "ROM" = disassembly gang100.bin, "??" = CHƯA xác nhận (đừng dùng để ghi).
 *
 * Quy ước: KHÔNG ghi vào bất cứ địa chỉ nào còn "??".
 */

#ifndef _og_r8_150_map_h_
#define _og_r8_150_map_h_

/* =====================================================================
 * 1. Trạng thái cảm biến / pipeline — đã xác nhận trên máy R8 (HW)
 * ===================================================================== */

/* Khối global SensorDriverState. ogprobe đọc trực tiếp ở địa chỉ này.
 * HW: +0x00 = 0x0197677C (con trỏ object registry), +0x24 = 0x0011C8F0,
 *     +0x38 = 6, +0x14/+0x18/+0x1C = 3 trace ring (0x0011C8F0/C878/C968).
 * Tương đương R6: OG_IMGCTRL 0x17658. */
#define R8_SENSOR_STATE_BLOCK   0x00016030u

/* Bảng API Prima::SensorDriver: 24 slot (handler, ctx).
 * HW: handler[i] = *(0x869C + 0x04 + 4*i), ctx[i] = *(0x869C + 0x6C + 4*i)
 *     object = *(0x869C) = 0x01522624
 *     fn[0..5] = 0xE0C67F31, 0xE0C67EFF, 0xE0C67D7F, 0xE0C67D4D, 0xE0C67D1B, 0xE0C67C99
 *     ctx[0..5] = 0x01521F10 (dùng chung) */
#define R8_SENSOR_DRIVER_TABLE  0x0000869Cu

/* ImgSche state. HW: *(0x17908) = 0 và *(0x17934) = 0 khi ở 4K 30p.
 * Tương đương R6: OG_FRAMEDATA 0x130A68 (+0x24 LvCapMode, +0x28 slot). */
#define R8_IMGSCHE_STATE_A      0x00017908u
#define R8_IMGSCHE_STATE_B      0x00017934u

/* ---------------------------------------------------------------------
 * 1b. Context object dùng chung cho mọi SensorDriver handler (HW)
 *     ctx[0] = 0x01521F10 — địa chỉ RUNTIME, phải đọc qua bảng 0x869C.
 *     Layout đã thấy trên máy (dump 40 word):
 *       +0x00 sub-object A -> "StageClass"       (+0x0C = 0x042200C6)
 *       +0x04 sub-object B -> "StateObject" / "ImageSchedulerState"
 *       +0x60 = 1
 *       +0x64..+0x80 = 7 con trỏ vùng DRAM 0x4152xxxx  <-- 7 buffer live
 *       +0x84 = 0x5D1, +0x88 = 5, +0x8C = 5, +0x90 = 0x89
 * ------------------------------------------------------------------- */
#define R8_CTX_BUF_FIRST        0x64u   /* 7 con trỏ liên tiếp tới buffer */
#define R8_CTX_BUF_COUNT        7

/* 7 buffer quan sát được ở 4K 30p (HW). Cách nhau ~0x3B0 byte => cùng kích
 * thước. Ý nghĩa từng buffer: CHƯA xác nhận (xem mục 4). */
#define R8_DRAM_BUF_0   0x41522F20u     /* ctx+0x64 */
#define R8_DRAM_BUF_1   0x41523680u     /* ctx+0x68 (chú ý: không tăng dần) */
#define R8_DRAM_BUF_2   0x415232E0u     /* ctx+0x70 */
#define R8_DRAM_BUF_3   0x41523A40u     /* ctx+0x74 */
#define R8_DRAM_BUF_4   0x41523DE0u     /* ctx+0x78 */
#define R8_DRAM_BUF_5   0x415241A0u     /* ctx+0x7C */
#define R8_DRAM_BUF_6   0x41524380u     /* ctx+0x80 */


/* =====================================================================
 * 1c. Candidate R8 state globals — tìm bằng LDR PC-relative (round 98)
 * =====================================================================
 * Cách tìm: quét 2 cửa sổ code cảm biến, giải mã mọi `LDR Rt, [pc, #imm]`
 * 16-bit, lấy literal; giữ giá trị nằm trong RAM thấp 0x1000..0x40000 và %4==0.
 * Phương pháp được VALIDATE vì 0x00016030 (đã biết) ra top với 104 tham chiếu.
 *
 * QEMU dump (read-only). Ý nghĩa là GIẢ THUYẾT cho tới khi có log máy thật.
 *
 *  0x000173C8  (50 ref, ShootVsizeSetting)  <-- ỨNG VIÊN SÁNG GIÁ
 *      QEMU: 00000000 00000000 E0C67551 014DA4A4 / 0000004F E0C67529 014DA4A4 00000004
 *      => dạng {code ptr, RAM ctx} giống bảng API SensorDriver ở 0x869C.
 *  0x0001761C / 0x00017628  (ShootVsizeSetting; gần R6 OG_IMGCTRL 0x17658)
 *      QEMU: 00000002 00000002 00000000 E0CA0249
 *            E0CA02C9 E0CA0BE5 E0CA063F E0CA02C9 ... (0x17628: E0CA0249 E0CA02C9 ...)
 *      => BẢNG CON TRỎ HÀM ROM nằm NGAY SAU vùng ShootVsizeSetting (0xE0CAxxxx).
 *         Ứng viên mạnh cho nhóm "setter kích thước" — đúng phạm vi Open Gate.
 *  0x00016068  (= 6)
 *      QEMU: 00000006 ...  ; ogprobe cũ đã ghi nhận *(0x16068)=6 và đây là word
 *      mà cả handler path3 lẫn path4 đọc. Ứng viên cho SLOT / capture-mode hiện tại.
 *  0x00016CF4  (13 ref, SensorDriver)
 *      QEMU: 00000000 00000000 036C0174 419573A0 / 0011C9E0 ...
 *      => 0x0011C9E0 nằm cạnh trace ring C (0x0011C968) => thuộc máy trạng thái.
 *  0x0001B470, 0x0002D048, 0x00017938, 0x00017A68, 0x00017398
 *      QEMU: phần lớn = 0 (chưa khởi tạo ở mode QEMU dựng) — cần log máy thật.
 */
#define R8_CAND_173C8   0x000173C8u
#define R8_CAND_1761C   0x0001761Cu
#define R8_CAND_17628   0x00017628u
#define R8_CAND_16068   0x00016068u   /* = 6; cả path3 và path4 đọc */
#define R8_CAND_16CF4   0x00016CF4u

/* =====================================================================
 * 2. ROM: bảng kích thước movie (HW đọc được, cùng nội dung với ROM)
 * ===================================================================== */

/* 41 entry x 20 byte. HW (4K 30p):
 *   [6]  4096x2160 code=197   [7]  3840x2160 code=97   [8] 3840x2160 code=96
 *   [9]  3840x2160 code=95    [10] 3840x2160 code=94
 * Đây là bảng Canon dùng để tra size movie; Open Gate cần thêm/ sửa entry
 * cho 3840x2560. */
#define R8_MOVIE_SIZE_TABLE     0xE1F80BACu
#define R8_MOVIE_SIZE_STRIDE    20u
#define R8_MOVIE_SIZE_COUNT     41

/* =====================================================================
 * 3. Code đã xác nhận (ROM)
 * ===================================================================== */

/* ShootVsizeSetting: tra (mode, subarg) -> hằng số chiều cao.
 * HW: m=2 s=6 -> 4096 (chỗ duy nhất sinh ra 4096); m=0 -> 1478; m=3/5 -> 6819;
 *     m=6/7 -> 3111/4070.
 * ogate.mo hiện patch đúng 1 lệnh tại 0xE0C9C110 (mov.w r4, #4096). */
#define R8_VSIZE_LOOKUP         0xE0C9C0EAu     /* int vsize(int mode, int subarg) */
#define R8_VSIZE_4096_INSN      0xE0C9C110u     /* mov.w r4, #4096 (4B: 4F F4 80 54) */
#define R8_VSIZE_CEIL_DIV       0xE0C9BD7Cu     /* ceil(a/b) */

/* Vùng code POSTDEV / ORCADS (chuỗi ở 0xE014A39C / 0xE014A400).
 * Hàm 0xE014A2F0 nhận object và gọi 0xE074DB94 để copy 12-word frame row
 * vào obj+0x3C — chính là bảng LiveView đã dùng cho xpan_mmu. */
#define R8_POSTDEV_FN           0xE014A2F0u
#define R8_ROW_COPY_FN          0xE074DB94u


/* =====================================================================
 * 5. ĐỘT PHÁ round 99: BẢNG SYMBOL CỦA CANON (4322 hàm có tên!)
 * =====================================================================
 * Canon để nguyên một bảng cặp {con trỏ chuỗi tên, địa chỉ hàm} trong ROM
 * (~0xE2328000..0xE232B800). Đây là bảng mà firmware dùng cho log/assert,
 * nên nó cho ta TÊN THẬT + ĐỊA CHỈ THẬT của hàng nghìn hàm nội bộ.
 *
 *   analysis/qemu_symbols.txt   4322 dòng "Tên<TAB>0xĐịaChỉ"
 *   tools/canon_sym.py          tra cứu: find / addr / list / groups
 *
 * Mỗi địa chỉ có bit Thumb (lẻ) => khi disassemble phải dùng  addr & ~1.
 *
 * --- TẦNG IMAGER: đúng chỗ Open Gate phải sửa ---
 * 146 hàm Imager*, mỗi "mode change" là một stub tail-call tới implementation:
 *   ImagerModeChangeToMovFULL_BASE_FPS      0xE036772D -> 0xE02FA54E  *** KEY ***
 *   ImagerModeChangeToMov4KFIT_BASE_FPS     0xE0367583 -> 0xE02FB218
 *   ImagerModeChangeToMov4KCROP_BASE_FPS    0xE0367567 -> (stub riêng)
 *   ImagerModeChangeToMovBASE_FPS           0xE036754B
 *   ImagerModeChangeToMov8KFIT_BASE_FPS     0xE03676AF
 *   ImagerGetHDTime                         0xE0367CF3   (lấy line time!)
 *   ImagerSetAccumH                         0xE03679D9
 *   ImagerSetCmosSkipPoint                  0xE03679FF   (OB rows!)
 *   ImagerSetObWindow / ImagerSetRawType / ImagerSetDafRawType
 *   ImagerChangeSequence / ImagerChangeSeqVram / ImagerChangeSeqDevelop
 *
 * --- XÁC NHẬN BẰNG CHUỖI LOG (không phải suy đoán) ---
 * Hàm 0xE02FA54E log ra:
 *     0xE02FA920 "IMAGER_ModeChangeToMovFULL_BASE_FPS"
 *     0xE02FA944 "MovFULL_BASE_FPS"
 *     0xE02FA798 "Imager::Imager.c"
 *   => đây CHÍNH LÀ hàm Canon dùng để chuyển sang chế độ đọc full-height
 *      (chế độ mà 4K 50/59.94p dùng) — tầng gốc của Open Gate.
 *
 * --- GLOBAL OBJECT của Imager (literal dùng trong chính hàm đó) ---
 *   0xE02FA794 = 0x00004FE4   => *(0x4FE4) là Imager object (kiểm null + assert)
 *   0xE02FA7D0 = 0x000F26AC
 */
#define R8_IMAGER_OBJ_PTR       0x00004FE4u   /* *(0x4FE4) = Imager object */
#define R8_IMAGER_GLOBAL2       0x000F26ACu
#define R8_FN_MOVFULL_BASE_FPS  0xE02FA54Eu   /* IMAGER_ModeChangeToMovFULL_BASE_FPS */
#define R8_FN_MOV4KFIT_BASE_FPS 0xE02FB218u
#define R8_FN_GET_HD_TIME       0xE0367CF2u
#define R8_FN_SET_CMOS_SKIP     0xE03679FEu
#define R8_FN_SET_ACCUM_H       0xE03679D8u


/* =====================================================================
 * 6. LVCAP MODE TABLE (round 100) — 102 mode, index = thứ tự Canon
 * =====================================================================
 * R8 dùng hệ tên LVCAP_* (giống R6 LvCapMode). Bảng đầy đủ:
 *   analysis/qemu_lvcap_modes.txt   (75 chuỗi LVCAP_* + địa chỉ)
 *   analysis/qemu_imager_modes.txt  (102 mode: index, stub, implementation, tên)
 *
 * Mỗi mode có:  stub  ImagerModeChangeTo<X>  ->  impl  IMAGER_ModeChangeTo<X>
 * Các impl nằm liền nhau trong 0xE02F90FA..0xE02FBC12 (Imager::Imager.c),
 * giảm dần theo index => index chính là thứ tự mode của Canon.
 *
 * CÁC MODE OPEN GATE:
 *   [54] ImagerModeChangeToMovHI_FPS             impl 0xE02FA5C2
 *   [55] ImagerModeChangeToMovFULL_LO_FPS        impl 0xE02FA588
 *   [56] ImagerModeChangeToMovFULL_BASE_FPS      impl 0xE02FA54E  *** GỐC ***
 *   [57] ImagerModeChangeToMovFULL_HI_FPS        impl 0xE02FA514
 *
 * Chuỗi log xác nhận (0xE03600F0 / 0xE036011C / 0xE036014C):
 *   "LVCAP_MOV_FULL_LO_FPS" / "LVCAP_MOV_FULL_BASE_FPS" / "LVCAP_MOV_FULL_HI_FPS"
 *
 * Kiểm tra "Mode Is Not Equipped": worker 0xE035FD7E so global[0] với 55 (0x37)
 * và global[1] với (*(0x8868))+0x28; trả 31 (0x1F) nếu khớp, 17 (0x11) nếu không.
 */
#define R8_IMPL_MOVFULL_BASE_FPS  0xE02FA54Eu
#define R8_IMPL_MOVFULL_HI_FPS    0xE02FA514u
#define R8_IMPL_MOVFULL_LO_FPS    0xE02FA588u
#define R8_GLOB_MODE_STATE        0x00107550u   /* (mode, sub) */
#define R8_GLOB_MODE_OBJ          0x00008868u   /* obj+0x28 so sánh */
#define R8_FN_MODE_EQUIPPED       0xE035FD7Eu


/* =====================================================================
 * 7. API CANON ĐÃ CÓ SẴN — DÙNG ĐƯỢC, KHÔNG CẦN PATCH (round 101)
 * =====================================================================
 * Tìm qua symbol table (mục 5) + disassembly. Đây là các hàm Canon để lộ
 * ra trong firmware (dùng cho test/factory), có thể gọi từ module.
 * Tất cả đều là hàm Thumb => con trỏ phải OR 1 trước khi gọi.
 *
 * --- (a) ĐẶT ASPECT RATIO: đúng thứ R5 mod phải patch tay ---
 * int lv_set_multi_aspect(int *aspect)           @ 0xE07231EC
 *     asm:  ldr r0,[r0]        ; value = *arg
 *           cmp r0, #16        ; chỉ nhận 0..15
 *           bcs  return 0
 *           r2 = 4
 *           r0 = *(0xE0723514) = 0x80040054   <-- PROP_IMAGE_ASPECT_RATIO
 *           r1 = &value
 *           bl property_write(prop, &value, 4)
 *           return 0
 *   => Canon có sẵn API đặt aspect bằng PROPERTY, không cần patch ROM.
 *      Slot 16:9 = 7 (theo R5), nhưng R8 cần xác nhận dải giá trị 0..15.
 *
 * --- (b) HELPER GHI PROPERTY ---
 * 0xE085AFDE(prop_id, value_buf, size)   (r0=prop, r1=buf, r2=size)
 *     push {r3,r4,r5,r6,r7,r8,r9,lr}; r5 = r2+12; r8 = prop; r9 = buf
 *     -> cấp buffer tạm, copy value, gọi tầng property
 *
 * --- (c) ĐỔI MOVIE MODE ---
 * lv_changemoviemode(...)                        @ 0xE04C22AA
 *     dùng các property id:
 *       0x80050037
 *       0x8003007C
 *       0x80070007
 *     và log "GetSensorDriveType: %d (%d %d)" (0xE04C2360),
 *     "PRON_LV_STATE" (0xE04C2380)
 *
 * --- (d) BẬT/TẮT LIVEWVIEW ---
 * lv_start   @ 0xE0508FEE      lv_stop  @ 0xE05092AE
 * lv_old_start @ 0xE05090CC    lv_old_stop @ 0xE0509354
 * lv_setcapturesettings @ 0xE030375C
 * lv_90fps_on  @ 0xE0723142     lv_90fps_off @ 0xE072319A
 * lv_manip     @ 0xE0723270
 *
 * --- (e) TEST/MULTI-ASPECT của Canon ---
 * lv_msht_aspect_test  @ 0xE04C3AAC  (đặt 720x480, aspect=2 rồi gọi 0xE066CB6C)
 * lv_print_mode        @ 0xE0723204
 * lv_visibleframe_log  @ 0xE072325C
 */
#define R8_LV_SET_MULTI_ASPECT   0xE07231ECu   /* int lv_set_multi_aspect(int*) */
#define R8_PROP_IMAGE_ASPECT     0x80040054u
#define R8_FN_PROPERTY_WRITE     0xE085AFDEu   /* (prop, buf, size) */
#define R8_LV_CHANGEMOVIEMODE    0xE04C22AAu
#define R8_PROP_MOVIE_A          0x80050037u
#define R8_PROP_MOVIE_B          0x8003007Cu
#define R8_PROP_MOVIE_C          0x80070007u
#define R8_LV_START              0xE0508FEEu
#define R8_LV_STOP               0xE05092AEu
#define R8_LV_SETCAPTURESETTINGS 0xE030375Cu


/* =====================================================================
 * 8. Trạng thái LVCAP đọc được trên máy (round 102)
 * =====================================================================
 * 0x00107550 là mode LVCAP HIỆN TẠI. Bằng chứng: chỉ có 6 literal trỏ tới nó
 * (0xE035EF30, 0xE035F364, 0xE035F9C4, 0xE035FF38, 0xE036068C, 0xE0360D8C) và
 * mọi chỗ dùng đều là **đọc** (ldr), nằm trong các hàm IN TÊN mode
 * (0xE035EF0C, 0xE035FF0E, 0xE0360668). Không có store trực tiếp => writer dùng
 * base khác (chưa tìm ra).
 *
 * ogprobe giờ dump sẵn (xem -- LVCAP / Imager state --):
 *   *(0x107550) mode    *(0x107554) sub
 *   *(0x4FE4)   Imager object (+0x00..+0x5F)
 *   *(0x8868)   mode object (+0x20..+0x2F, +0x28 là giá trị "equipped" so sánh)
 *
 * ĐÂY LÀ DỮ LIỆU CẦN CHO OPEN GATE: chạy ogprobe ở từng chế độ (4K 30p,
 * 4K 59.94p, Photo LV 3:2) sẽ cho biết Canon dùng mode id nào cho chế độ nào.
 */
#define R8_LVCAP_MODE     0x00107550u
#define R8_LVCAP_SUB      0x00107554u
#define R8_IMAGER_OBJECT  0x00004FE4u
#define R8_MODE_OBJECT    0x00008868u


/* =====================================================================
 * 9. MODE ID ĐÃ TRÍCH RA (round 104) — 19 giá trị xác nhận
 * =====================================================================
 * Cách tìm: quét vùng 0xE035E000..0xE0362000, tìm mọi `ldr rX,[pc]` có literal
 * = 0x00107550, rồi đọc `cmp r2, #N` ngay sau và địa chỉ chuỗi log
 * (`subw r2, pc, #imm`). Mọi hàm này đều log "Requested Mode Is Selected."
 * khi mode hiện tại khớp.
 *
 * Mode id tìm được: 4, 18, 20, 21, 22, 23, 24, 26, 27, 28, 34, 36, 37, 38,
 *                   39, 40, 41, 53, 63
 * (danh sách đầy đủ + địa chỉ check: analysis/qemu_lvcap_ids.txt)
 *
 * Nhóm quan trọng cho Open Gate:
 *   mode 53 (0x35)  check @0xE035FD1A   <- sát worker "equipped" 0xE035FD7E
 *   mode 63 (0x3F)  check @0xE035FF0E   <- chuỗi LVCAP_MOV_HDR_EFS ở 0xE035FF40
 *   worker 0xE035FD7E so mode với 55 (0x37) cho LVCAP_MOV_FULL_BASE_FPS
 *   => các mode FULL/HDR nằm trong dải 0x30-0x3F.
 */
#define R8_LVCAP_ID_MOVFULL_BASE 55u   /* 0x37, từ worker 0xE035FD7E */
#define R8_LVCAP_ID_53           53u   /* 0x35, check @0xE035FD1A */
#define R8_LVCAP_ID_63           63u   /* 0x3F, check @0xE035FF0E */


/* =====================================================================
 * 10. MODE ID -> TÊN LVCAP (round 105) — 12 cặp ĐÃ GHÉP
 * =====================================================================
 * Cách ghép: mỗi hàm check mode có 2 nhánh log — nhánh lỗi dùng chuỗi
 * "LVCAP_X Mode Is Not Equipped." (tham chiếu bằng ADR tới r1). Quét cửa sổ
 * 0xA0 byte sau `ldr rX,[pc]->0x107550`: lấy `cmp r2,#N` và chuỗi Not-Equipped.
 *
 *   mode  4 (0x04)  LVCAP_STL_EFS
 *   mode 18 (0x12)  LVCAP_STL_PMA
 *   mode 24 (0x18)  LVCAP_MOV_4KCROP_LO_FPS
 *   mode 27/28      LVCAP_MOV_2KCROP_LO_FPS   (ghép lệch 1 ở đây)
 *   mode 34 (0x22)  LVCAP_MOV_DZOOM
 *   mode 40/41      LVCAP_MOV_EFS_LO_FPS      (ghép lệch 1)
 *   mode 53 (0x35)  LVCAP_MOV_FULL_LO_FPS     *** họ FULL ***
 *   mode 64 (0x40)  LVCAP_MOV_EFS_4KFIT_HI_FPS
 *   mode 71 (0x47)  LVCAP_FA_MODE8
 *
 * SUY LUẬN (chưa chứng minh trực tiếp, nhưng khớp 2 nguồn độc lập):
 *   worker 0xE035FD7E so mode == 55 (0x37) cho LVCAP_MOV_FULL_BASE_FPS,
 *   và mode 53 = LVCAP_MOV_FULL_LO_FPS => họ FULL nằm ở 53..56:
 *       53 = MOV_FULL_LO_FPS   (đã ghép)
 *       55 = MOV_FULL_BASE_FPS (từ worker)
 *       56/57 = MOV_FULL_HI_FPS (theo thứ tự bảng 102 mode ở mục 6)
 *
 * Lưu ý: vài cặp bị lệch 1 (27/28, 40/41, 64/65) do cửa sổ quét chồng hàm kế
 * tiếp. Chỉ dùng các cặp không lệch (4, 18, 24, 34, 53, 71) cho tới khi có log
 * máy thật xác nhận.
 */
#define R8_LVCAP_ID_FULL_LO   53u
#define R8_LVCAP_ID_FULL_BASE 55u
#define R8_LVCAP_ID_FULL_HI   56u


/* =====================================================================
 * 11. ỨNG VIÊN "memmap record height" — CHƯA XÁC NHẬN (round 119)
 * =====================================================================
 * Trên R6, tầng encoder/ORCA được mở bằng **2 word data** (không phải code):
 *     OG memmap rec 3 height (4096)  0xE0FFA778  2160 -> 2736
 *     OG memmap rec 3 height (3840)  0xE0FFA784  2160 -> 2736
 * Hai word cách nhau 12 byte, cùng nằm trong page 0xE0FF0000.
 *
 * Trên R8, dò các cụm u32 == 2160 cách nhau 12 byte (bỏ page bảng size 0xE1F80000)
 * thấy nhiều bảng. Ứng viên có cấu trúc ĐÚNG dạng record {w,h,?} 12 byte:
 *
 *     0xE1042DB8: 0  1  45 | 3840(0xF00) 2160(0x870) 4 | 3840 2160 0 ...
 *                 0xE1042DC0 = {3840,2160,4}   0xE1042DCC = {3840,2160,0}
 *     0xE104B288: cấu trúc y hệt (bản sao thứ hai của cùng bảng)
 *     0xE1042F54/60, 0xE10430E4/F0, ... : nhiều bản khác cùng page
 *
 * ỨNG VIÊN KHÁC (page dữ liệu khác, chứa cả hằng số cảm biến R8):
 *     0xE22CAB9C: 3840 6000 2160 3374 1924 ...   (6000 = width cảm biến R8)
 *     0xE22DE228: 3168, 0, 2160, 1, 0, 4000, 0, 3168 ...  (4000 = height cảm biến R8;\n *                  word 2160 nằm ở 0xE22DE230)
 *
 * TRẠNG THÁI: **CHƯA XÁC NHẬN**. Cả 4 nhóm đều KHÔNG có literal trỏ tới
 * (0 ref) ⇒ dùng base+index, không phân biệt được bằng đọc tĩnh. TUYỆT ĐỐI không
 * ghi vào các địa chỉ này cho tới khi có bằng chứng từ máy.
 *
 * Cách xác nhận sau này: đọc các địa chỉ này trên máy ở 4K 30p và Photo LV 3:2;
 * nếu chúng khác nhau giữa hai chế độ thì đó là bảng theo mode, và bảng nào
 * thay đổi cùng lúc với kích thước movie chính là memmap cần patch.
 */
#define R8_CAND_MEMMAP_A   0xE1042DC0u   /* {3840,2160,4} */
#define R8_CAND_MEMMAP_A2  0xE1042DCCu   /* {3840,2160,0} */
#define R8_CAND_MEMMAP_B   0xE104B290u   /* bản sao thứ hai */
#define R8_CAND_MEMMAP_C   0xE22CAB9Cu   /* có 6000 */
#define R8_CAND_MEMMAP_D   0xE22DE230u   /* có 4000 ở +0x10 */


/* =====================================================================
 * 12. TẦNG 6 (PLAYER) — ĐÃ MAP SANG R8 (round 121)
 * =====================================================================
 * R6 sửa "playback size index" để clip 3840 x BẤT KỲ chiều cao nào được phân
 * loại là UHD (og_pb_words 0xE04EFB84 / 0xE04EFB98). R8 có đúng logic đó:
 *
 *   FA_MVP_GetMovieSize  0xE013F094
 *        push {r4,lr} ; log "[FAF] FA_MVP_GetMovieSize"
 *        b.w  0xE0B195BA          <-- MVP_GetMovieSize thật
 *
 *   MVP_GetMovieSize     0xE0B195BA
 *     e0b195c4  ldr.w r1,[r0,#0xA90]   ; width
 *     e0b195c8  cmp.w r1,#3840
 *     e0b195cc  beq   3840_case
 *     e0b195ce  cmp.w r1,#1920
 *     e0b195d2  beq   1920_case
 *   3840_case:
 *     e0b195d6  ldr.w r1,[r0,#0xA94]   ; height
 *     e0b195da  cmp.w r1,#2160         ; CHỈ nhận 2160
 *     e0b195de  bne   done             ; <-- patch điểm này
 *     e0b195e0  movs  r4,#1            ; UHD index 1
 *   1920_case:
 *     e0b195e4  ldr.w r1,[r0,#0xA94]
 *     e0b195e8  cmp.w r1,#1080
 *     e0b195ec  bne   done             ; offset 0 = no-op, vô hại
 *     e0b195ee  movs  r4,#0            ; FHD index 0
 *
 * PATCH ĐÃ VERIFY TRONG QEMU (apply + revert):
 *     0xE0B195DC: 0xD1076F07  ->  0xBF006F07
 *   (giữ nguyên nửa thấp của cmp.w, đổi `bne` 0xD1xx thành `nop` 0xBF00)
 *   => clip 3840 x any height (vd 3840x2560 của open gate) được coi là UHD.
 *
 * ĐÂY LÀ TẦNG ĐẦU TIÊN CỦA OPEN GATE ĐÃ ĐƯỢC MAP ĐẦY ĐỦ SANG R8.
 * Player object: con trỏ ở *(0xE0B1983C); width tại +0xA90, height tại +0xA94.
 */
#define R8_FN_FA_MVP_GETMOVIESIZE 0xE013F094u
#define R8_FN_MVP_GETMOVIESIZE    0xE0B195BAu
#define R8_PB_SIZEIDX_WORD        0xE0B195DCu
#define R8_PB_SIZEIDX_STOCK       0xD1076F07u
#define R8_PB_SIZEIDX_ANYHEIGHT   0xBF006F07u   /* nop thay bne: nhan 3840 x ANY */
#define R8_PB_PLAYER_OBJ_PTR      0xE0B1983Cu   /* literal -> player object */
#define R8_PB_OBJ_WIDTH           0xA90u
#define R8_PB_OBJ_HEIGHT          0xA94u


/* =====================================================================
 * 13. M1 — 5 GLOBAL RAM LÕI CỦA R8 (round 124) — có disassembly chứng minh
 * =====================================================================
 * Đối chiếu với OG_MEMNAV / OG_TIMING_INFO / OG_BLOB_PTRS / OG_LVCAP / OG_Y2V
 * của R6 (§15-23 og_r6_190.h.txt), tìm bằng: chuỗi tên module -> vùng code ->
 * literal pool -> global RAM thấp. Mọi mục dưới đây đều có địa chỉ lệnh cụ thể.
 *
 * --- 1) 0x00088BC: BASE OBJECT POINTER của MemoryNavigator  [CHẮC]
 *    Vùng code 0xE0A29000..0xE0A2C000 chứa các chuỗi:
 *      0xE0A2AB8C "Prima::MemoryNavigator.c"
 *      0xE0A2AB64 "[MNAV] MEMNAVI_RegisterEventProcedure"
 *      0xE0A2ABA8 "[MNAV] MEMNAVI_SetTopAddress (%#lx)"
 *      0xE0A2ABF0 "[MNAV]<IN>SetMulti[%d]:0x%08x_%08x"
 *    Global 0x00088BC được load ở **23 site** trong vùng này. Bằng chứng dùng:
 *      0xE0A2AC76  ldr  r3,[pc] -> &0x00088BC
 *      0xE0A2AC80  ldr  r2,[r3]        ; r2 = *(0x88BC) = BASE OBJECT
 *      0xE0A2AC82  add.w r1,r2,r1,lsl #5   ; record i = base + i*0x60
 *      0xE0A2AC86  add.w r0,r2,r0,lsl #3
 *      0xE0A2AC8A  add.w r0,r0,#0x1000     ; vùng base + i*8 + 0x1000
 *      0xE0A2AC9E  strd r4,r4,[r1,#0x98]   ; zero field cuối record
 *      0xE0A2ACAC  str  r0,[r3,#12]        ; *(0x88BC+0xC) = 5
 *    => 0x00088BC là CON TRỎ tới base object; +0xC là counter trạng thái.
 *    Tương đương OG_MEMNAV của R6 (R6: 0xA000). CHƯA xác nhận +8 = active sub-map.
 *
 * --- 2) 0x00107550: STRUCT nhiều trường (timing + LVCAP)  [CHẮC là struct base]
 *    Ba nơi cùng load literal 0x00107550:
 *      0xE035EDF0  ldr r0,[pc]->0x00107550 ; ldr r0,[r0,#0]  ; return +0x00
 *      0xE035EDF6  ldr r0,[pc]->0x00107550 ; ldr r0,[r0,#8]  ; return +0x08
 *      0xE035FD7E  ldr r0,[pc]->0x00107550 ; ldr r1,[r0,#0]  ; so với mode id
 *    và 0xE035FD84 `ldr r0,[r0,#4]` = trường sub.
 *    `ImagerGetHDTime` (0xE0367CF2) gọi 0xE035EDF0 rồi chia 1000 => +0x00 là một
 *    GIÁ TRỊ THỜI GIAN (line time), đồng thời các hàm check mode lại so +0x00 với
 *    mode id (55/63). Hai cách dùng này chỉ dung hoà được nếu 0x107550 là SCRATCH
 *    dùng chung theo ngữ cảnh, hoặc +0x00 vừa là mode-id vừa là timing tuỳ chế độ.
 *    **Cần máy để phân định**: ogprobe phải log +0x00/+0x04/+0x08 ở 4 chế độ.
 *
 * --- 3) 0x00128B8: OBJECT của iShotWorkMemory  [CHẮC]
 *    Vùng 0xE0735000 chứa "iShotWorkMemory.c", "GetMemNaviAddr[%05x]",
 *    "GetMemNaviSize[%05x]", "MultiShotMem_SetDevelopAddress".
 *      0xE0735016  ldr  r4,[pc] -> &0x00128B8
 *      0xE0735018  ldr  r2,[r4]          ; r2 = *(0x128B8) = OBJECT
 *      0xE073501A  ldr  r3,[r3,r2]       ; movw r3,#0x12C8 -> *(obj+0x12C8)
 *      0xE073501C  ldr.w r1,[r2,#0xDE0]  ; *(obj+0xDE0)
 *    => object ánh xạ memnav index -> địa chỉ; 8 site trong vùng này.
 *
 * --- 4) 0x0004DD0: SPRUCT ngữ cảnh MemoryNavigator, list head tại +0x2C  [CHẮC]
 *      0xE0A29488  ldr  r1,[pc] -> &0x0004DD0
 *      0xE0A2948A  ldr  r2,[r1,#0x2C]
 *      0xE0A2948E  ldr  r2,[r1,#0x2C]
 *      0xE0A29490  str  r0,[r2,#4]      ; chèn vào danh sách liên kết
 *      0xE0A29492  str  r0,[r1,#0x2C]   ; head = r0
 *      0xE0A29496  str  r1,[r0,#4]
 *    => 0x4DD0 + 0x2C là head của danh sách record MemoryNavigator (10 site).
 *
 * --- 5) 0x0004DC4: VÙNG BUFFER RAM THẤP  [CHẮC là địa chỉ vùng, không phải con trỏ]
 *      0xE0A298AC  ldr r0,[pc]->0x004DC4
 *      0xE0A298AE  str r0,[sp] ; subs r3,r0,#4 ; subs r2,r3,#4 ; subs r1,r2,#4
 *    => lấy địa chỉ 0x4DC4 rồi lùi 4/8/12 byte để truyền 4 con trỏ liên tiếp vào
 *       một hàm khởi tạo => 0x4DC4 là đầu một vùng descriptor trong RAM thấp.
 *
 * --- CHƯA TÌM ĐƯỢC (chuyển sang M2/M7) ---
 *   * OG_BLOB_PTRS (R6 0x375B4 +0x18/+0x1C = live CMOS/DIGIC blob): chưa thấy
 *     cặp con trỏ blob tĩnh nào. Các buffer 0x4152xxxx cấp phát runtime nên phải
 *     đọc qua object cảm biến trên máy (M7).
 *   * OG_Y2V (R6 0x12AA8 +0x64 path id): chưa có anchor; "Y2V" không có trong ROM.
 *   * OG_LVCAP +0x3C (map LvCapMode -> sensor slot): chưa thấy; sẽ tìm ở M2.
 */
#define R8_MEMNAV_OBJPTR    0x00088BCu   /* *(this) = MemoryNavigator base object */
#define R8_MEMNAV_CTX       0x0004DD0u   /* +0x2C = record list head */
#define R8_MEMNAV_BUFZONE   0x0004DC4u   /* low-RAM descriptor region start */
#define R8_IMAGER_TIMING    0x00107550u  /* struct: +0x00 timing/mode, +0x04 sub, +0x08 time */
#define R8_SHOTWORK_OBJPTR  0x00128B8u   /* *(this) = iShotWorkMemory object */


/* =====================================================================
 * 14. M2 — MemoryNavigator: CẤU TRÚC OBJECT CỦA R8 (round 125)
 * =====================================================================
 * Nguồn: disassembly vùng 0xE0A29000..0xE0A2C000 (chứa "Prima::MemoryNavigator.c",
 * "[MNAV] MEMNAVI_SetTopAddress", "[MNAV]<IN>SetMulti"), xuất bằng objdump sang
 * /tmp/mnavreg.asm rồi đọc trực tiếp.
 *
 * --- A) CÁC OFFSET KHỚP ĐÚNG R6 (bằng chứng từng lệnh) ---
 *   1) SUB-MAP A = object + 0x490   (R6: OG_MNAV_SUB_A 0x490)
 *        0xE0A2B8E2  add.w fp, r7, #1168   @ 0x490
 *        0xE0A2B8EE  stmia.w fp, {r1, r3, ip}      ; ghi 3 word đầu sub-map A
 *        0xE0A2B8F2  addw  fp, r7, #1180   @ 0x49C
 *        0xE0A2B8FA  str.w ip, [r7, #1192] @ 0x4A8
 *   2) ENTRY TYPE 0x12 (RAW ring của R6: OG_MNAV_RAW = 0x10*0x12 = 0x120)
 *        0xE0A2B898  strd  r2, r6, [r7, #288]  @ 0x120
 *        0xE0A2B89E  str.w r6, [r7, #296]      @ 0x128
 *        0xE0A2B8A4  str.w r6(=1), [r7, #300]  @ 0x12C
 *      => entry 16 byte tại +0x120, gồm {word0=r2, word1=r6*2, +0x128=literal, +0x12C=1}.
 *      Entry kế tiếp được ghi tại +0x140 => stride 16 byte, index = offset/0x10
 *      (0x120 = index 0x12, 0x140 = index 0x14) — đúng công thức R6.
 *   3) Các mảng 8-byte + 16-byte cùng object (cấu hình nhiều loại bộ nhớ):
 *        0xE0A2A722 loop: `add.w r3, r0, r1, lsl #3` (12 entry × 8 B, zero +8..+0xF)
 *        0xE0A2A734 loop: `add.w r1, r0, r5, lsl #4` (45 entry × 16 B)
 *              store tại +0x2A8, +0x2B0, +0x2B4, +0x578, +0x57C, +0x580
 *        => 45 slot × 16 B, mỗi slot có cờ/địa chỉ/kích thước.
 *
 * --- B) KÍCH THƯỚC SLOT ĐỌC ĐƯỢC TỪ LITERAL POOL (giá trị thật) ---
 *   0xE0A2BAD0 0x00A7ADC8 = 10,989,000
 *   0xE0A2BAD4 0x001825E0 =  1,582,560
 *   0xE0A2BAD8 0x00D04BC0 = 13,650,880
 *   0xE0A2BAE0 0x00D06BC0 = 13,659,072
 *   0xE0A2BAE4 0x00659FA0 =  6,660,000
 *   0xE0A2BAE8 0x02014AA0 = 33,639,072   <- cỡ YUV lớn (R6 YUV 0x1E00000 = 31,457,280)
 *   0xE0A2BAEC 0x003D95F0 =  4,036,080   -> ghi vào entry +0x128 (RAW)
 *   0xE0A2BAF0 0x010F95F0 = 17,798,640
 *   0xE0A2BAF4 0x01753590 = 24,458,640   <- cỡ RAW (R6 RAW 0x16D4DE0 = 23,940,064)
 *   Và hằng immediate `mov.w r6,#0x690000` (6,881,280) rồi `lsls #1` => 13,762,560
 *   được ghi làm word1 của entry +0x120.
 *
 * --- C) CHƯA XÁC NHẬN (cần máy) ---
 *   * Sub-map B (R6 0xED0): KHÔNG thấy trong vùng code này; có thể do hàm khác cấu
 *     hình, hoặc R8 chỉ dùng 1 sub-map. Phải kiểm bằng cách đọc object thật trên máy.
 *   * Nhãn "type 0x12 = RAW" và "type 0x00 = YUV" mới là SUY RA từ việc offset khớp
 *     công thức R6; chưa xác nhận nội dung thật của entry (region/slot/count).
 *   => ogprobe cần dump object memnav (*(0x00088BC)) 0x600 byte ở 4K30p và Photo LV,
 *      rồi so 2 lần để biết entry nào đổi theo chế độ movie.
 */
#define R8_MNAV_SUB_A_OFF   0x490u   /* khớp R6 OG_MNAV_SUB_A */
#define R8_MNAV_RAW_ENTRY   0x120u   /* entry 16B, index 0x12 (RAW theo R6) */
#define R8_MNAV_ENTRY_STRIDE 0x10u
#define R8_MNAV_SLOT_TBL    0x2A8u   /* 45 slot x 16B */
#define R8_MNAV_SLOT_N      45u
#define R8_MNAV_SLOT_ARRAYS { 0x2A8u, 0x578u }   /* cờ/địa chỉ/kích thước */
#define R8_MNAV_CFG_FN      0xE0A2B800u  /* hàm cấu hình toàn bộ slot (bằng chứng A) */


/* =====================================================================
 * 15. M3 (round 126, đã gộp vào §16) — SAP / MvRawPro / OBI / AE của R8
 * =====================================================================
 * --- A) ĐÃ XÁC NHẬN: R8 có đúng 5 tầng pipeline tên như R6  [CHẮC]
 *    Vùng 0xE0BF7DC0 là hàm CẢNH BÁO resource, kiểm bit trạng thái [r4,#8] rồi log:
 *      0xE0BF7DF0  adr r2, 0xE0BF80B8  "GetResource <<<<Sap>>>>"
 *      0xE0BF7E06  adr r2, 0xE0BF80D0  "GetResource <<<<RawPro>>>>"
 *      0xE0BF7E1C  adr r2, 0xE0BF80EC  "GetResource <<<<ObInteg>>>>"
 *      0xE0BF7E32  adr r2, 0xE0BF8108  "GetResource <<<<Intego>>>>"
 *      0xE0BF7E48  adr r2, 0xE0BF8124  "GetResource <<<<Ohyear>>>>"
 *    => thứ tự pipeline R8 = Sap -> RawPro -> ObInteg -> Intego -> Ohyear
 *    (khớp R6 SAP -> MvRawPro -> OB integration). Đây là LOG lỗi, không phải
 *    bảng cấu hình, nên chưa lấy được kích thước từ đây.
 *
 * --- B) ỨNG VIÊN BẢNG RECORD: 3 block stride 0xA90 có W = 6000  [CHƯA GIẢI MÃ]
 *    Tìm bằng: quét u32 == 6000 (width cảm biến R8) trong toàn ROM.
 *      0xE0EF18E4: {6000, 0, 0, 0, 0, 0, 1600, 0, 0x006F00A7, 56}
 *      0xE0EF2374: {6000, 0, 0, 0, 0, 0, 1120, 0, 0x006F00A7, 56}   (cách 0xA90)
 *      0xE0EF2E04: {6000, 0, 0, 0, 0, 0,  800, 0, 0x006F00A7, 56}   (cách 0xA90)
 *    Block thứ 4 (0xE0EF38B4) KHÔNG khớp => bảng chỉ có 3 entry dạng này, hoặc
 *    stride/offset khác. 1600/1120/800 có thể là các tỉ lệ subsample của khung
 *    6000x4000 (4000/2.5, /3.57, /5) — CHƯA xác nhận.
 *
 * --- C) HƯỚNG TÌM TIẾP (đầu round 127)
 *    1) Tìm code đọc 3 block trên: quét literal trỏ vào 0xE0EF18E4 / 0xE0EF2374 /
 *       0xE0EF2E04, hoặc code dùng stride 0xA90 (`movw #0xA90` / `lsl`+add).
 *    2) Đối chiếu field offset với R6 og_rec_edits[] (đọc-out heights tại +0x1C,
 *       +0x34, +0x4C, +0x60 ...) để tìm field tương ứng trên R8.
 *    3) AE grid: page 0xE1040000 không có cụm >=3 giá trị 3300..4050 => bảng AE R8
 *       nằm khác chỗ; sẽ tìm qua literal của code AE (aewbStartMainProcess…).
 *    KHÔNG được kết luận "đã tìm thấy MvRawPro" cho tới khi có code chứng minh.
 */
#define R8_PIPE_ORDER_STRINGS  { 0xE0BF80B8u, 0xE0BF80D0u, 0xE0BF80ECu, 0xE0BF8108u, 0xE0BF8124u }
#define R8_PIPE_RES_WARN_FN    0xE0BF7DC0u
#define R8_CAND_REC_A          0xE0EF18E4u   /* {6000,0,0,0,0,0,1600,...}  */
#define R8_CAND_REC_B          0xE0EF2374u   /* {...,1120,...} stride 0xA90 */
#define R8_CAND_REC_C          0xE0EF2E04u   /* {...,800,...}  stride 0xA90 */
#define R8_CAND_REC_STRIDE     0xA90u


/* =====================================================================
 * 16. M3 — BẢNG PIPELINE STAGE CỦA R8 (round 127) — TÌM ĐƯỢC
 * =====================================================================
 * --- A) BẢNG RECORD 48 BYTE (0x30) TẠI 0xE1F8E098 ---
 * Mỗi record mô tả một stage; quét liên tiếp từ pointer table 0xE233E404:
 *
 *   record base   W (in)   H (in)   d3 (out)   ghi chú
 *   0xE1F8E098     4000       -        -       (record đầu, H=1 => header)
 *   0xE1F8E0C8     5328     4000     6000      ** H = 4000 = FULL HEIGHT 4:3 **
 *   0xE1F8E0F8     6000     4000     5328      H=4000 (đầu vào full-height)
 *   0xE1F8E128     6000     3368     3984      ** 4K MOVIE 16:9 (readout hiện tại) **
 *   0xE1F8E158     3984     2656     2656
 *   0xE1F8E188     2656     2656     3552
 *   0xE1F8E1B8     3552     2664     3984
 *   0xE1F8E1E8     3984     2240     2976
 *   0xE1F8E218     2976     1984     1984
 *   0xE1F8E248     1984     1984     2656
 *   0xE1F8E278     2656     1992     2976
 *   0xE1F8E2A8     2976     1680     2400
 *   0xE1F8E2D8     2400       -      1600
 *   0xE1F8E308     1600       -      2112
 *   0xE1F8E338     2112       -      2400
 *
 * --- B) TÍNH CHẤT CHUỖI (đã kiểm 10 record liên tiếp) ---
 *   d3(record[k]) == W(record[k+1])  => đây là CHUỖI PIPELINE:
 *   mỗi stage nhận W/H và xuất chiều rộng d3 cho stage sau.
 *
 * --- C) BẢNG CON TRỎ STAGE TẠI 0xE233E404 (16 entry, cách 4 byte) ---
 *   0xE233E404 -> 0xE1F8E098 (4000)      0xE233E408 -> 0xE1F8E0C8 (5328)
 *   0xE233E40C -> 0xE1F8E0F8 (6000)      0xE233E410 -> 0xE1F8E128 (3984)
 *   0xE233E414 -> 0xE1F8E158 (2656)      0xE233E418 -> 0xE1F8E188 (3552)
 *   0xE233E41C -> 0xE1F8E1B8 (3984)
 *   0xE233E430 -> 0xE1F8E1E8 (2976)      0xE233E434 -> 0xE1F8E218 (1984)
 *   0xE233E438 -> 0xE1F8E248 (2656)      0xE233E43C -> 0xE1F8E278 (2976)
 *   0xE233E440 -> 0xE1F8E2A8 (2400)      0xE233E444 -> 0xE1F8E2D8 (1600)
 *   0xE233E448 -> 0xE1F8E308 (2112)      0xE233E44C -> 0xE1F8E338 (2400)
 *   0xE233E454 -> 0xE1F8E098 (bắt đầu block thứ hai)
 *
 * --- D) Ý NGHĨA CHO OPEN GATE ---
 *   * Đường 4K movie hiện tại: record 0xE1F8E128 = {6000, 3368, 3984}.
 *     Muốn Open Gate 3:2 => phải đưa H 3368 -> 4000 (hoặc 3984 = trừ OB).
 *   * Bảng ĐÃ CÓ record full-height: 0xE1F8E0C8 {5328, 4000, 6000} và
 *     0xE1F8E0F8 {6000, 4000, 5328} => phần cứng R8 CÓ đường đọc 4000 dòng
 *     (dùng cho 4:3 movie / photo LV), chỉ cần trỏ đường 4K sang nhánh này
 *     hoặc sửa record 4K thành H=4000.
 *   * Page 0xE1F80000 đã nằm trong tập MMU remap của xpan => patch được.
 *
 * --- E1) VALIDATION ĐỘC LẬP (round 128) — record 4K là ĐÚNG ---
 *   Công việc LiveView của chính project này (đã verify trên máy thật) xác định
 *   hàng LiveView 4K của R8 là **6000 x 3368** (16:9). Record 0xE1F8E128 =
 *   {6000, 3368, 3984} khớp CHÍNH XÁC => đây đúng là record SAP input của
 *   đường 4K movie, không phải suy đoán.
 *
 * --- E2) TRAP ĐÃ GẶP: quét literal thô trên ROM sinh FALSE POSITIVE ---
 *   Quét `u32` trong ROM tìm con trỏ tới vùng record cho ra các "hit" như
 *   0xE0182DA0 -> 0xE1F8E1AE. Disassembly cho thấy đó KHÔNG phải literal mà là
 *   hai lệnh nhánh liền nhau (`e1ae` = b.n 0xE0183100, `e1f8` = b.n ...) mà khi
 *   đọc thành u32 little-endian thì tình cờ rơi vào dải địa chỉ ROM.
 *   => Muốn tìm con trỏ thật PHẢI kiểm: (a) nằm trong literal pool (sau `ldr rX,[pc]`),
 *      (b) vùng đó là DATA chứ không phải code. Quét thô u32 là vô giá trị.
 *
 * --- E3) CÒN THIẾU (round sau) ---
 *   - Bảng con trỏ 0xE233E404 KHÔNG có literal nào trỏ tới => nhiều khả năng là
 *     TEMPLATE ROM được copy sang RAM lúc boot; consumer thật đọc bản RAM.
 *     Cần máy (M7) hoặc tìm bảng descriptor RAM trong 0xE23xxxxx.
 *   - Record nào là SAP input thật (R6 OG_SAP_TBL) vs MvRawPro vs develop.
 *   - Giá trị OB (offset 3984 vs 4000) và ảnh hưởng tới AE grid.
 */
#define R8_STAGE_REC_BASE   0xE1F8E098u
#define R8_STAGE_REC_STRIDE 0x30u
#define R8_STAGE_4K_REC     0xE1F8E128u   /* {6000, 3368, 3984} - readout 4K hiện tại */
#define R8_STAGE_FULLH_REC  0xE1F8E0C8u   /* {5328, 4000, 6000} - 4:3 full height */
#define R8_STAGE_FULLH2_REC 0xE1F8E0F8u   /* {6000, 4000, 5328} - full height vào */
#define R8_STAGE_PTRTBL     0xE233E404u


/* =====================================================================
 * 17. M4 — CON TRỎ .data CỦA PIPELINE LV DEVELOP / POSTDEVELOP (round 129)
 * =====================================================================
 * Cơ chế Canon: mỗi resource được "lazy init" một lần:
 *     ldr rX,[pc] -> &<global .data RAM>
 *     ldr rY,[rX] ; cmp rY,#0 ; bne done        ; đã init thì thôi
 *     adr r0, "<tên resource>" ; movs r2,#<len>
 *     bl  0xE085962A                            ; tra resource theo tên
 *     str rY,[rX]                               ; lưu con trỏ vào .data
 * Ví dụ đã disassembly đầy đủ tại 0xE01807F8 (postdevelop).
 *
 * --- BẢNG 18 CON TRỎ (module Prima::LvDevMvLpPostDevPath.c) ---
 *  .data global   size  tên resource                  call site
 *  0x023944        7    "EngRscPostDevelopMvCFil"      0xE0180662
 *  0x023984       18    "EngRscLpPostDevelopFlyingLv"  0xE0180814  (cùng singleton
 *                       với LvMagnify / CFilter / SimpleLv / base — 5 biến thể)
 *  0x0239F8        4    "EngRscDevelopOrca"            0xE0181F6E   << ORCA develop
 *  0x023A18        3    "EngRscSubPostDevelop"         0xE01821B2
 *  0x023A38        2    "EngRscColor"                  0xE0182472
 *  0x023A5C        2    "EngRscMvHist"                 0xE0182864
 *  0x023A88     10/13   "EngRscJpegEnc"                0xE0182D4E / 0xE0182D66
 *  0x023B58       22    "EngRscResize"                 0xE0183CBC   << RESIZE
 *  0x023C3C        6    "EngRscPostDist"               0xE0184154
 *  0x023C60       16    "EngRscPostComposite"          0xE0184410
 *  0x023CDC        4    "EngRscPostLucas"              0xE01846B8
 *  0x023CF8       24    "EngRscPostDevelopMe"          0xE0184A5A
 *  0x024004        3    "EngRscCFilter"                0xE0185082
 *  0x024568       11    "EngRscPostDevelopBe"          0xE018607E
 *  0x024588       19    "EngRscRotateResize"           0xE0186502
 *  0x0245F0        2    "EngRscPmaOrca"                0xE01867A6
 *  0x02460C        2    "EngRscHeifRBCopy"             0xE01869FA
 *
 * --- Ý NGHĨA CHO OPEN GATE ---
 *   * R6 dùng OG_DEV_PTR (0x3F0A0) và OG_POST_PTR (0x2DB5C) để tìm record develop/
 *     postdevelop. R8 tương đương = bảng trên; quan trọng nhất là
 *     **EngRscDevelopOrca (0x0239F8)** và **EngRscResize (0x023B58)**.
 *   * Các con trỏ này trỏ tới record **cấp phát lúc chạy** ⇒ địa chỉ record thật
 *     chỉ lấy được trên máy (M7). Đây chính là thứ `ogprobe` phải dump.
 *   * Hàm tra resource: 0xE085962A (name, descriptor_table, len)
 *     Descriptor table dùng cho postdevelop: 0xE1F6B690 (dãy cặp u16 {0x0005, idx}).
 *
 * --- CÒN THIẾU ---
 *   - Record ROM template (nếu có) và field offset W/H cần sửa: lấy từ RAM trên máy.
 *   - Mối liên hệ với bảng stage 0xE1F8E098 (M3) — nhiều khả năng DevelopOrca đọc
 *     chính bảng đó.
 */
#define R8_PTR_POSTDEV_MVCFIL     0x023944u
#define R8_PTR_POSTDEV_FLYINGLV   0x023984u
#define R8_PTR_DEVELOP_ORCA       0x0239F8u   /* << ORCA develop */
#define R8_PTR_SUB_POSTDEV        0x023A18u
#define R8_PTR_COLOR              0x023A38u
#define R8_PTR_MVHIST             0x023A5Cu
#define R8_PTR_JPEGENC            0x023A88u
#define R8_PTR_RESIZE             0x023B58u   /* << RESIZE (scale 6000->3840) */
#define R8_PTR_POSTDIST           0x023C3Cu
#define R8_PTR_POSTCOMPOSITE      0x023C60u
#define R8_PTR_POSTLUCAS          0x023CDCu
#define R8_PTR_POSTDEV_ME         0x023CF8u
#define R8_PTR_CFILTER            0x024004u
#define R8_PTR_POSTDEV_BE         0x024568u
#define R8_PTR_ROTATE_RESIZE      0x024588u
#define R8_PTR_PMA_ORCA           0x0245F0u
#define R8_PTR_HEIF_RBCOPY        0x02460Cu
#define R8_FN_RESOURCE_LOOKUP     0xE085962Au
#define R8_POSTDEV_DESC_TABLE     0xE1F6B690u


/* =====================================================================
 * 18. M5 — ENCODER SIZE CLASSIFIER CỦA R8 (round 130) — TÌM ĐƯỢC PATCH
 * =====================================================================
 * Hàm phân loại size của encoder tại 0xE05ADA50 (vùng VCodec/CME, có chuỗi
 * "VCodec", "CME", "Codec::VCodecResource.c") map **width -> height chuẩn**:
 *
 *   0xE05ADA54  cmp.w r9,#1280   ; 720p
 *   0xE05ADA5A  cmp.w r9,#1920 ; mov.w r1,#1080      ; 1080
 *   0xE05ADA64  cmp.w r9,#2048                       ; 1080
 *   0xE05ADA6A  lsls  r1,r1,#1                       ; 2160
 *   0xE05ADA6C  cmp.w r9,#3840   ; beq 0xE05ADABC     ; <== 4K UHD
 *   0xE05ADA72  cmp.w r9,#4096   ; beq 0xE05ADAC4     ; DCI 4K
 *   0xE05ADA78  lsls  r1,r1,#1                       ; 4320
 *   0xE05ADA7A  cmp.w r9,#7680 / #8192
 *
 * Nhánh 3840 (0xE05ADABC):
 *   0xE05ADABC  cmp   r6,r1        ; r6 = height, r1 = 2160
 *   0xE05ADABE  bne   0xE05ADADE   ; *** height != 2160 -> TỪ CHỐI ***
 *   0xE05ADAC0  movs  r0,#3        ; size index 3 = UHD
 *   0xE05ADAC2  b     0xE05ADADA
 * Nhánh 4096 (0xE05ADAC4): tương tự, index 4.
 *
 * --- PATCH CHO OPEN GATE (3840 x 2560) ---
 *   Word 4 byte tại 0xE05ADABC:  little-endian của {428e = cmp r6,r1 ; d10e = bne}
 *       stock 0xD10E428E  ->  new 0xBF00428E   (bne -> nop)
 *   => mọi chiều cao với width 3840 đều nhận size index 3 (UHD), giống hệt cách
 *      R6 sửa 0xE03B85AC (stock 0x2703D10D = {bne,movs r7,#3} -> 0x2703BF00 = {nop,movs r7,#3}).
 *
 * --- CÒN LẠI CỦA M5 ---
 *   * Bộ đệm ring encoder (R6 M1/M2/B1/B2 = 5 x 10240 x 2880 v.v.): KHÔNG tìm
 *     được hằng stride 10240/9600/12288 dạng movw trong R8 (đã thử; decoder movw
 *     tự viết không đáng tin nên bỏ hướng). => coi như R8 tính stride theo cách
 *     khác; phải đọc trên máy (M7) hoặc dùng objdump trên đúng hàm cấp phát.
 *   * Memmap record height (R6 0xE0FFA778/84 = 2160->2736): R8 KHÔNG có bảng
 *     tương ứng ở page 0xE0FF0000. Thay vào đó bảng size movie là một DESCRIPTOR:
 *
 * === M5-B) DESCRIPTOR CỦA BẢNG SIZE MOVIE (round 131) ===
 *   Header ngay trước bảng 0xE1F80BAC:
 *     0xE1F80B90 = 0x00000052 (82)
 *     0xE1F80B94 = 0xE1F80900   -> ROM pointer
 *     0xE1F80B98 = 0xE0449A0D   -> Thumb handler #1
 *     0xE1F80B9C = 0xE04494C9   -> Thumb handler #2
 *     0xE1F80BA0 = 0x000000CA (202), 0xE1F80BA4 = 16, 0xE1F80BA8 = 16
 *     0xE1F80BAC = entry[0] {4096, 2160, 102, 17, 17}
 *   Handler #1 0xE0449A0C: `cmp r1,#86` rồi `tbb [pc,r1]` => dispatcher 86 mode.
 *   Handler #2 0xE04494C8: `cmp r0,#8` / `#26` rồi `tbb [pc,r0]` => dispatcher ~26 mode.
 *   Hàm gần 0xE0209870 trả về 6000/5994/5000/2997/2500/2400/2398 (fps x100).
 *   => R8 dùng **bảng size + 2 handler TBB** thay cho memmap riêng của R6.
 *      Consumer thật của bảng size = 0xE02098A8 (ldr literal -> 0xE1F80BA0).
 *   * VẪN CHƯA nối được: handler nào đọc field height để cấp buffer encoder.
 */
#define R8_ENC_CLASSIFIER_FN  0xE05ADA50u
#define R8_ENC_CLASS_3840_WORD 0xE05ADABCu
#define R8_ENC_CLASS_3840_STOCK 0xD10E428Eu   /* cmp r6,r1 ; bne (từ chối) */
#define R8_ENC_CLASS_3840_ANY   0xBF00428Eu   /* cmp r6,r1 ; nop  (nhận mọi cao) */
#define R8_ENC_CLASS_4096_WORD  0xE05ADAC4u


/* =====================================================================
 * 19. M6 — PLAYER CỦA R8 (round 132-134) — ĐẠT HẠN TĨNH, neo đã xác định
 * =====================================================================
 * --- A) VỊ TRÍ MODULE (khác R6: R8 KHÔNG đặt player ở 0xE040xxxx) ---
 *   Vùng 0xE0400000 của R8 là **AutoExposure (AEWB)** — đã kiểm bằng chuỗi
 *   "AutoExposure::AEWBState_StillLapseProcess.c". Vì vậy KHÔNG dùng được vị trí
 *   og_pb_words của R6 làm neo.
 *
 *   Player R8 gồm 2 cụm:
 *   1) 0xE06F2000..0xE06F3000 — lớp MVP/transcode, chuỗi xác nhận:
 *        0xE06F28C8 "MVP_SetPlayParam %x"           (adr tại 0xE06F270E)
 *        0xE06F28F4 "MVP_OpenMoviePlay %x"          (adr tại 0xE06F273E)
 *        0xE06F2D2C "MVP_CheckTransCodeFile %x %x"  (adr tại 0xE06F2954)
 *        0xE06F2D2C.. "comRequestTranscodeStart", "comRequestTranscodeCancel",
 *                      "comNotifyTranscodeEvent", "comGetTranscodeApproxSize"
 *   2) 0xE0B17000..0xE0B1A000 — lõi decode/MVP:
 *        0xE0B195BA  MVP_GetMovieSize (đã patch ở M0)
 *        các hàm được lớp transcode gọi: 0xE0B17172, 0xE0B180F8, 0xE0B19B5E
 *
 * --- B) FIELD CHIỀU CAO FRAME TRONG PLAYER OBJECT ---
 *   Trong vùng 0xE0B17xxx-0xE0B18xxx, lệnh `ldr.w rX,[rY,#2736]` (0xAB0) xuất hiện
 *   nhiều lần (0xE0B17530, 0xE0B1753C, 0xE0B176E6, 0xE0B17DC2, 0xE0B1802E, 0xE0B18142).
 *   Cùng object với width +0xA90 / height +0xA94 (M0) => +0xAB0 là field liên quan
 *   chiều cao/chiều dài khung được player đọc lại nhiều lần.
 *   CHƯA xác định: +0xAB0 là height thật hay buffer size; cần đọc runtime.
 *
 * --- C) PHỦ ĐỊNH quan trọng (để không đi lại) ---
 *   * R8 KHÔNG có chuỗi "ChkFrameRate" (R6 có hàm này trong ghi chú).
 *   * Các chỗ `movs r0,#3` trong 0xE0B17xxx (0xE0B17DDA, 0xE0B18048, 0xE0B191AE,
 *     0xE0B192A0) là **MÃ LỖI trả về sau khi log**, KHÔNG phải số convert buffer
 *     (R6 có 3 buffer). Không được dùng chúng làm patch.
 *
 * --- D1) KẾT QUẢ TÌM BUFFER COUNT (round 133) ---
 *   (a) 0xE0B70DB2 — CHUỖI SO WIDTH -> COUNT (ứng viên tốt nhất):
 *          cmp.w r0,#4608 (0x1200) ; bge next ; movs r0,#2 ; bx lr
 *          cmp.w r0,#4864 (0x1300) ; bge next ; movs r0,#3 ; bx lr
 *          cmp.w r0,#5120 (0x1400) ; bge next ; movs r0,#4 ; bx lr
 *          cmp.w r0,#5376 (0x1500) ; bge next ; movs r0,#5 ; bx lr
 *       Với width 3840 (< 4608) hàm trả **2**. Ý nghĩa chưa xác nhận.
 *       KHÔNG có caller `bl` trực tiếp => được gọi qua FUNCTION POINTER.
 *   (b) Các "getter" nhỏ ở 0xE0B1FD80 và 0xE0B1AB40 KHÔNG phải buffer count:
 *       0xE0B1FD82..: trả 4819, 5762, 5763, 5764, 6, 1506 (bảng hằng số)
 *       0xE0B1AB48..: trả 262, 2, 4, 260, 32 (bảng hằng số)
 *       => đây là bảng giá trị/mã, KHÔNG dùng làm patch.
 *
 * --- D) VIỆC TIẾP (round sau) ---
 *   1) Tìm hàm cấp phát buffer decode/convert: quét lời gọi allocator trong
 *      0xE0B17xxx, xem hằng số nào là số frame (R6: 6 -> 4) và số buffer (3 -> 2).
 *   2) Xác định hàm "Compress & save" bị từ chối: bám vào MVP_CheckTransCodeFile
 *      (0xE06F2D2C) và comGetTranscodeApproxSize.
 *   3) Đối chiếu field +0xAB0 với clip 3840x2560 trên máy (M7).
 */
#define R8_PL_MVP_REGION_LO  0xE06F2000u
#define R8_PL_MVP_REGION_HI  0xE06F3000u
#define R8_PL_CORE_REGION_LO 0xE0B17000u
#define R8_PL_CORE_REGION_HI 0xE0B1A000u
#define R8_PL_OBJ_HEIGHT2    0xAB0u        /* field chiều cao phụ, đọc nhiều lần */
#define R8_PL_STR_SETPLAYPARAM 0xE06F28C8u
#define R8_PL_STR_OPENMOVIEPLAY 0xE06F28F4u
#define R8_PL_STR_CHECKTRANSCODE 0xE06F2D2Cu


/* =====================================================================
 * 20. R1 — BẢNG TIMING CẢM BIẾN CỦA R8 (round 138) — TÌM ĐƯỢC
 * =====================================================================
 * (V1 đã bỏ sót vì chỉ dừng ở ImagerGetHDTime mà không đi tiếp vào 0xE02F8C24)
 *
 * --- A) CHUỖI GỌI ĐẦY ĐỦ (objdump chứng minh) ---
 *   ImagerGetHDTime            0xE0367CF2
 *     bl 0xE035EDF0            ; r0 = *(0x00107550 + 0) = mode_id
 *     bl 0xE02F8C24            ; <-- điểm vào bị bỏ sót
 *     mov.w r1,#1000 ; blx 0xE0772630     ; kết quả / 1000
 *
 *   0xE02F8C24 (getter "HD time"):
 *     bl 0xE035EDF0            ; r0 = mode_id         = *(0x107550 + 0)
 *     bl 0xE035EDF6            ; r0 = fps_value       = *(0x107550 + 8)
 *     b.w 0xE035E516           ; (mode_id, fps_value)
 *
 *   0xE035E516 (tính toán):
 *     cmp r0,#101 ; bcc        ; ASSERT mode_id < 101
 *     cmp r4,#17  ; bcc        ; ASSERT fps_value < 17
 *     bl 0xE0B26EB8            ; col = COL_TABLE[mode_id]      (0..16)
 *     bl 0xE0B26DF0            ; v   = TIMING_TABLE[col][fps]  (u16)
 *     ldr r1,[pc]->0xE035E580 = 0x000F4240 (1,000,000)
 *     muls r0,r1               ; v * 1,000,000
 *     movw r1,#54000 (0xD2F0)
 *     blx 0xE0772638           ; / 54000
 *   => HD_time = TIMING_TABLE[col][fps] * 1e6 / 54000
 *      ImagerGetHDTime chia thêm 1000 => micro-giây.
 *
 * --- B) HAI HÀM TRUY CẬP BẢNG ---
 *   0xE0B26EB8  mode_id -> cột:
 *     cmp r0,#101 ; bcc
 *     ldr r0,[pc]->0xE138DF9E ; adds r0,#0x46  => 0xE138DFE4
 *     ldr.w r4,[r0, r4, lsl #2]          ; u32[mode_id]
 *     cmp r4,#17 ; bcc                   ; ASSERT cột < 17
 *
 *   0xE0B26DF0  (cột, fps) -> giá trị u16:
 *     cmp r0,#17 ; bcc ; cmp r5,#17 ; bcc
 *     ldr r1,[pc]->0xE138D8D4            ; BASE bảng
 *     add.w r0, r4, r4, lsl #4           ; cột * 17
 *     add.w r0, r1, r0, lsl #1           ; base + cột*34   (stride dòng 34 byte)
 *     ldrh.w r0, [r0, r5, lsl #1]        ; + fps*2
 *
 * --- C) ĐỊA CHỈ CHỐT ---
 *   TIMING_TABLE   = 0xE138D8D4   ; u16[17 cột][17 fps], row stride 34 B (578 B)
 *   TIMING_COL_TBL = 0xE138DFE4   ; u32[101] mode_id -> cột (giá trị thực 6..17)
 *   GLOBAL MODE/FPS= 0x00107550   ; +0x00 mode_id, +0x08 fps_value (CHỈ là chỉ số,
 *                                 ;   KHÔNG phải bảng timing như V1 tưởng)
 *
 * --- D) GIÁ TRỊ ĐỌC ĐƯỢC (đã dump) ---
 *   Bảng 17x17 chỉ chứa **798** hoặc **799** (0 = ô không dùng). Ví dụ:
 *     col 6  fps0/1 = 799 ; col 14 fps0..4 = 798 ; col 15 fps0,2,3,4,6,10 = 798
 *   Mode -> cột (101 entry), các mode quan trọng:
 *     mode 10 (4K30) -> cột 15 ; mode 54/56 -> 6 ; mode 55 -> 6 ; mode 63 -> 7
 *   HD = 798 * 1e6 / 54000 / 1000 ~= **14.78 us** cho mọi mode đang dùng
 *   => R8 dùng CHUNG một line time (~798) cho mọi mode 4K, khác R6 (524 vs 576).
 *
 * --- E) Ý NGHĨA CHO OPEN GATE ---
 *   * Muốn đọc 4000 dòng thay vì 3368 ở CÙNG fps thì phải GIẢM line time
 *     (tăng hiệu suất) hoặc tăng số đường đọc song song; bảng này là chỗ duy nhất
 *     khai báo line time, nên đây là điểm patch của tầng Timing.
 *   * Trước khi patch phải đọc 4 giá trị thật trên máy: *(0x107550+0),
 *     *(0x107550+8) ở 4K30p / 4K24p / 4K60p / Photo LV 3:2 để biết mode_id và fps
 *     index thực tế (ogprobe R5 sẽ log).
 */
#define R8_TIMING_TABLE      0xE138D8D4u
#define R8_TIMING_COL_TBL    0xE138DFE4u
#define R8_TIMING_LOOKUP_FN  0xE035E516u
#define R8_TIMING_COL_FN     0xE0B26EB8u
#define R8_TIMING_LKH_FN     0xE0B26DF0u
#define R8_TIMING_GETTER     0xE02F8C24u
#define R8_TIMING_MODE_GLOBAL 0x00107550u   /* +0x00 mode_id, +0x08 fps_value */
#define R8_TIMING_CONST_NUM  0x000F4240u    /* 1,000,000 */
#define R8_TIMING_CONST_DEN  54000u         /* 0xD2F0 */
 * --- F) ĐÍNH CHÍNH SAU REVIEW (round 138b): KHÔNG CHỈ 1 BẢNG MÀ CÓ **6 BẢNG SONG SONG**
 *   Cùng base, cách nhau đúng **580 byte** (0x244), mỗi bảng 17x17 u16 (578 B + 2 B pad):
 *     0xE138D44C (literal 0xE0B2707C)  T0: 57,238,346,350,446,466,582,1060,1174,1244,2068
 *     0xE138D690 (literal 0xE0B27080)  T1: 148,168,169,202,203
 *     0xE138D8D4 (literal 0xE0B27084)  T2: 798,799          <== HD (đã chứng minh bằng code)
 *     0xE138DB18 (literal 0xE0B27088)  T3: 14 (hằng số cho mọi ô)
 *     0xE138DD5C (literal 0xE0B2708C)  T4: 3422,4488,4557,4759,5557,5587,6296,6444,7301,
 *                                          10843,11686,12192,18281
 *     0xE138DF9E (literal 0xE0B27090)  base của bảng mode->col; +0x46 = 0xE138DFE4
 *     0xE138E17C (literal 0xE0B27094)  T5: 1..65535 (51 giá trị)
 *
 *   **6 bảng dùng CHUNG một pattern ô** (chứng minh chúng là 6 tham số của cùng tập mode):
 *     col 6 : fps 0,1        col 7 : fps 13,14     col 8 : fps 0,2,10
 *     col 9 : fps 2          col 10: fps 0,8,12    col 11: fps 2
 *     col 12: fps 2,3,4      col 13: fps 2,3,4     col 14: fps 0,1,2,3,4,10,11
 *     col 15: fps 0,2,3,4,6,10                      col 16: fps 2,3,4
 *
 *   **ĐƠN VỊ ĐÃ KIỂM CHỨNG BẰNG SỐ HỌC:** T2 = 798 tick, 798 / 54 MHz = 14.777 us
 *   => 0xE035E516 trả về **nanosecond** (798*1e6/54000 = 14,777 ns), và ImagerGetHDTime
 *      chia 1000 => **microsecond (14 us)**. Nhận định "HD ~14.78 us" ở mục D là ĐÚNG.
 *
 *   **CHƯA CHỨNG MINH (cấm dùng):** ý nghĩa vật lý của T0, T1, T3, T4, T5. Riêng T4 có
 *   các giá trị lớn (18281, 12192, 10843) trông như **tổng số dòng/VD** nhưng CHƯA có
 *   disassembly nào chứng minh hàm nào đọc T4. Phải tìm caller trước khi kết luận.
 */
#define R8_TIMING_T0 0xE138D44Cu
#define R8_TIMING_T1 0xE138D690u
#define R8_TIMING_T2 0xE138D8D4u   /* = R8_TIMING_TABLE, HD ticks (đã chứng minh) */
#define R8_TIMING_T3 0xE138DB18u
#define R8_TIMING_T4 0xE138DD5Cu   /* nghi chứa số dòng/VD - CHƯA chứng minh */
#define R8_TIMING_T5 0xE138E17Cu
#define R8_TIMING_TBL_SPACING 580u
#define R8_TIMING_TABLE_NCOL 17u
#define R8_TIMING_TABLE_NROW 17u
#define R8_TIMING_TABLE_ROWSTRIDE 34u


/* =====================================================================
 * 21. R1-MỞ RỘNG (round 139) — BẢNG CỬA SỔ ĐỌC CẢM BIẾN THEO MODE
 * =====================================================================
 * Đây là phát hiện QUAN TRỌNG HƠN bảng T4: nó cho biết **mode nào đọc bao nhiêu
 * dòng** — đúng thứ Open Gate cần thay đổi.
 *
 * --- A) ĐƯỜNG ĐI (objdump tại 0xE03900CC) ---
 *     ldr r0,[r4,#8]              ; r0 = mode_id
 *     bl  0xE0B26EB8              ; -> col = COL[mode_id]  (bảng 0xE138DFE4)
 *     ldr r7,[pc]->0xE1F64724     ; BASE bảng cửa sổ
 *     add.w r0,r7,r0,lsl #4       ; base + col*16   (record 16 byte)
 *     ldr r0,[r0,#0]              ; W   (gồm OB)
 *     str r0,[r5,#0]
 *     ldr r0,[r4,#8] ; bl 0xE0B26EB8
 *     add.w r0,r7,r0,lsl #4
 *     ldr r0,[r0,#4]              ; H   (gồm OB)
 *     strd r0,r6,[r5,#4]          ; H, 64
 *   => record = {u32 W, u32 H, u32 0, u32 0}
 *
 * --- B) 17 RECORD (đọc trực tiếp) ---
 *   col  0..5 : 6192 x 4120   <== FULL SENSOR HEIGHT (6000x4000 + OB)
 *   col   6   : 6192 x 3496   <== 16:9 VIDEO  (mode 55, 56 dùng cột này)
 *   col   7   : 2064 x 1168
 *   col   8   : 2064 x 1376
 *   col   9   : 2064 x  688
 *   col  10   : 2064 x  196
 *   col  11   : 6192 x 4120   <== full height
 *   col  12   : 6192 x 4120   <== full height (mode 58 dùng cột này)
 *   col  13   : 6192 x 3496   <== 16:9 VIDEO  (mode 54 dùng cột này)
 *   col  14   : 2064 x 1168
 *   col  15   : 2064 x 1376
 *   col  16   : 2064 x  688
 *
 * --- C) MODE QUAN TRỌNG ---
 *   mode 10 -> col 15 -> 2064 x 1376
 *   mode 53 -> col 14 -> 2064 x 1168
 *   mode 54 -> col 13 -> 6192 x 3496   (MOV_FULL_LO)
 *   mode 55 -> col  6 -> 6192 x 3496   (MOV_FULL_BASE)
 *   mode 56 -> col  6 -> 6192 x 3496   (MOV_FULL_HI)
 *   mode 57 -> col  8 -> 2064 x 1376
 *   mode 58 -> col 12 -> 6192 x **4120**  <== ĐÃ ĐỌC FULL HEIGHT!
 *   mode 63 -> col  7 -> 2064 x 1168
 *   (mode 15/16/17 -> col 17 = KHÔNG hợp lệ, sẽ assert)
 *
 * --- C2) XÁC NHẬN MẠNH HƠN (round 144) — bảng này là **OutImageSize** ---
 *   Chuỗi **"OutImageSize[%d:%d:%d]"** nằm ngay trong chính hàm đọc bảng,
 *   tại **0xE0390138** (cùng cụm với bảng ở 0xE0390134 = 0xE1F64724).
 *
 *   Hàm đọc là **0xE03900AC** (objdump):
 *      e03900ac  e92d41fc   push {r2,r3,r4,r5,r6,r7,r8,lr}
 *      e03900b0  4604       mov  r4,r0
 *      e03900b4  6800       ldr  r0,[r0]            ; r0 = mode/obj
 *      e03900b6  2640       movs r6,#64
 *      e03900b8  ...        ldr  r5,[pc]->0x00166A28   ; RAM đích
 *      e03900bc  ...        ldr  r2,[r4,#4]
 *      e03900be  f6410130   movw r1,#6192           ; *** DEFAULT W = 6192 ***
 *      e03900c2  f2410018   movw r0,#4120           ; *** DEFAULT H = 4120 ***
 *      e03900c6  2a05       cmp  r2,#5
 *      e03900cc  68a0       ldr  r0,[r4,#8]         ; mode_id
 *      e03900ce  bl 0xE0B26EB8                     ; col = COL[mode]
 *      e03900d4  add.w r0,r7,r0,lsl #4 ; ldr [r0]  ; W từ bảng
 *      e03900da  str r0,[r5,#0]
 *      e03900e6  ldr  r0,[r0,#4]                   ; H từ bảng
 *      e03900e8  strd r0,r6,[r5,#4]                ; lưu H, 64
 *      e03900fa  adr  r2,"OutImageSize[%d:%d:%d]"
 *
 *   => **0xE1F64724 = OutImageSize theo mode**; giá trị mặc định khi mode lạ là
 *      **6192 x 4120 = full sensor + OB**.
 *
 *   Hàm này KHÔNG có `bl` xref (đã quét 0xE0300000..0xE0400000 và 0xE0380000..0xE03A0000)
 *   vì nó được gọi **gián tiếp qua bảng con trỏ hàm**:
 *      0xE13897AC = 0xE03900A5
 *      0xE13897B0 = **0xE03900AD**   <== OutImageSize
 *      0xE13897B4 = 0xE0390123
 *
 * --- C3) KIỂM NHẤT QUÁN CHO PATCH 4120 (round 148) ---
 *   Bảng timing cho đúng các ô (col,fps) liên quan:
 *      col  6  fps 0,1 : T0(VD)=1060  T2(HD)=799  OutImgH=3496
 *      col 13  fps 2,3,4: T0(VD)=1174  T2(HD)=799  OutImgH=3496
 *      col 12  fps 2,3,4: T0(VD)=2068  T2(HD)=798  OutImgH=**4120** (stock!)
 *   => col 12 **đã chạy 4120 dòng với HD=798**, gần như y hệt 799 của col 6/13.
 *      Nghĩa là **cùng line time đủ sức đọc 4120 dòng**; cái mất đi chỉ là fps
 *      (nhiều dòng hơn mỗi khung) — đúng bản chất Open Gate.
 *   => Patch 3496 -> 4120 cho col 6/13 là **hợp lý về mặt timing**.
 *   Lưu ý: col 6 chỉ có fps 0,1 và col 13 chỉ có fps 2,3,4 — nên phải patch CẢ HAI
 *   để phủ hết các chế độ movie.
 *
 * --- D) Ý NGHĨA CHO OPEN GATE 3:2 ---
 *   * Họ FULL (54/55/56) hiện đọc **3496 dòng** (6000x3368 ảnh + OB).
 *   * Cột **12 (hoặc 0..5, 11)** đã là **4120 dòng** = full height + OB.
 *   * 4120 - 3496 = **624 dòng** chênh lệch; ảnh 4000 - 3368 = 632 dòng.
 *   => Hai đường patch khả thi:
 *       (A) Đổi COL[54]/[56] từ 6/13 sang **12**  (mode -> full-height window)
 *       (B) Sửa H của record col 6 và col 13 từ **3496 -> 4120**
 *   * Đường (B) ít rủi ro hơn: chỉ đổi 2 word dữ liệu, không đụng bảng mode->col.
 *   * NHƯNG phải kiểm: T0/T2/T4 của cột 6/13 có đủ timing cho 4120 dòng không
 *     (T4 col 6 = 10843 ; col 13 = 11686 ; col 12 = 18281 — cột 12 có VD count
 *     lớn hơn hẳn, tức frame dài hơn => fps thấp hơn).
 */
#define R8_SENSOR_WIN_TABLE  0xE1F64724u   /* 17 record x 16 byte: {W,H,0,0} */
#define R8_SENSOR_WIN_STRIDE 16u
#define R8_SENSOR_WIN_FN      0xE03900ACu  /* OutImageSize getter (func start) */
#define R8_SENSOR_WIN_STR     0xE0390138u  /* "OutImageSize[%d:%d:%d]" */
#define R8_SENSOR_WIN_PTRTBL  0xE13897B0u  /* entry con trỏ hàm 0xE03900AD */
#define R8_SENSOR_WIN_FULL4192_COL 12u     /* cột đọc full height, mode 58 dùng */
#define R8_SENSOR_WIN_169_COL6     6u      /* cột 16:9, mode 55/56 dùng */
#define R8_SENSOR_WIN_169_COL13    13u     /* cột 16:9, mode 54 dùng */
#define R8_SENSOR_WIN_W        6192u       /* 6000 + 192 OB */
#define R8_SENSOR_WIN_H_FULL   4120u       /* 4000 + 120 OB */
#define R8_SENSOR_WIN_H_169    3496u       /* 3368 + 128 OB */


/* =====================================================================
 * 22. R2 — BẢNG AE GRID CỦA R8 (round 140) — TÌM ĐƯỢC
 * =====================================================================
 * --- A) MODULE VÀ BẢNG (chắc) ---
 *   Chuỗi module: "AutoExposure::AEITGSmt.c" @ 0xE05AA6D8
 *   Assert index: "SensorMapType invalid"     @ 0xE05AA73C
 *                 "SensorMapTypeStill invalid"@ 0xE05AA754
 *   => bảng dữ liệu được chọn theo **SensorMapType**.
 *
 *   Literal pool của module AE tại **0xE05AA6F4** chứa **18 con trỏ** tới 18 block
 *   dữ liệu AE (objdump cho thấy các lệnh `ldr r0,[pc]->0xE05AA6F4..0xE05AA738`
 *   tại 0xE05AA4EA..0xE05AA5A2, 0xE05AA5B8, 0xE05AA5CC, 0xE05AA5FE, 0xE05AA634):
 *     0xE13AB290  0xE13AB5D0  0xE13AB910  0xE13ABC50  0xE13AC7D0
 *     0xE13ACAD0  0xE13ACDD0  0xE13AD0D0  0xE13AD3D0  0xE13B1C10
 *     0xE13B7610  0xE13BF990  0xE13BB190  0xE13B77D0  0xE13ABF90
 *     0xE13AC650  0xE13AC350  0xE13BFA90
 *   Các block đầu cách nhau đúng **0x340 = 13 record x 64 byte**.
 *
 * --- B) CẤU TRÚC RECORD AE = 64 byte (16 u32) ---
 *   Q 0xE13AB640:  168, 108, | 6000, 4000, | 192, 428, | 5952, 3360,
 *                  248, 248, 248, 23, 250, 250, 250, 15
 *       => img   = 6000 x 4000   (3:2 FULL - đúng thứ Open Gate cần)
 *          grid  = 5952 x 3360
 *          block = 248 x 250, và 16 x 250 = 4000 (không phải 3360)
 *   Q 0xE13AB680:  168, 420, | 6000, 3376, | 576, 108, | 5184, 4000,
 *                  216,216,216, 23, 250,250,250, 15
 *       => img   = 6000 x 3376   (16:9)
 *          grid  = 5184 x 4000
 *          block = 216 x 250 ; 16 x 250 = 4000
 *   Q 0xE13AB5D8:  grid 2112 x 2624, block 88 x 164 ; 16 x 164 = 2624  (khớp)
 *   => QUY LUẬT ĐÃ KIỂM: **16 x blockH == gridH** ở cả 3 record.
 *
 * --- B2) XÁC NHẬN BẰNG CODE (round 145) — record 64 B + dispatch theo SensorMapType ---
 *   objdump hàm chọn block AE (0xE05AA4C0..):
 *      e05aa4cc  2913        cmp  r1,#19
 *      e05aa4ce  d271        bcs  -> out of range
 *      e05aa4d0  e8dff001    tbb  [pc,r1]          ; *** DISPATCH theo SensorMapType < 19 ***
 *      e05aa4ea  4882        ldr  r0,[pc]->0xE05AA6F4   ; block của SMT tương ứng
 *      e05aa4ec  e069        b    -> dùng record[0]
 *      e05aa4ee  4881        ldr  r0,[pc]->0xE05AA6F4
 *      e05aa4f0  3040        adds r0,#64 @ 0x40     ; *** +64 = RECORD KẾ TIẾP ***
 *   => **record size = 64 byte được xác nhận bằng code** (`adds r0,#0x40`), không
 *      còn là suy đoán từ dump.
 *   => 2 record liền nhau là 2 biến thể, chọn bởi cờ r7. Khớp với 2 chuỗi assert
 *      "SensorMapType invalid" và "SensorMapTypeStill invalid"
 *      => nhiều khả năng record[0] = Movie, record[1] = Still (hoặc ngược lại).
 *      CHƯA xác định thứ tự — cần đọc cờ lúc chạy.
 *   => SensorMapType hợp lệ: **0..18** (cmp #19). Bảng literal pool có đúng 18 entry.
 *
 * --- C) Ý NGHĨA CHO OPEN GATE ---
 *   * Bảng AE **ĐÃ CÓ** entry cho khung 6000x4000 (0xE13AB640) => không phải
 *     "phát minh" lưới AE mới, chỉ cần trỏ mode movie sang entry full-height.
 *   * Field cần dùng: img W/H (6000x4000), grid W/H, block W/H.
 *   * CHƯA xác định: SensorMapType index nào ứng với mode 4K movie / FULL family.
 *     Cần đọc `SensorMapType` thật trên máy (ogprobe) hoặc tìm hàm map mode->SMT.
 *
 * --- D) PHẦN SAP (CHƯA CHỨNG MINH - chỉ là ứng viên) ---
 *   Quét hằng đóng gói (end<<16)|start trong vùng ISP 0xE0B00000..0xE0D00000:
 *     0xE0B47A2C = 0x0D0C0085 (end 3340, start 133)
 *     0xE0B47A50 = 0x0E2E0038 (end 3630, start  56)   <- cặp lặp lại tại
 *     0xE0B47E90 / 0xE0B47ED8 (bản sao) => cấu trúc đáng nghi
 *     0xE0B723DC/0xE0B72420/0xE0B72BCC/0xE0B72C10/0xE0B72C54: cùng end=3329,
 *        start = 132/148/228/340/452  (dãy cửa sổ cùng đáy - rất giống SAP stage)
 *   => CHƯA có disassembly nào chứng minh code đọc các hằng này. KHÔNG patch.
 */
#define R8_AE_MODULE_STR      0xE05AA6D8u   /* "AutoExposure::AEITGSmt.c" */
#define R8_AE_SMT_POOL        0xE05AA6F4u   /* literal pool: 18 con trỏ block AE */
#define R8_AE_BLOCK_STRIDE    0x340u        /* 13 record x 64 byte */
#define R8_AE_REC_SIZE        64u   /* xác nhận bằng code: adds r0,#0x40 */
#define R8_AE_SMT_MAX         19u   /* cmp r1,#19 -> tbb; SMT 0..18 */
#define R8_AE_SEL_FN          0xE05AA4C0u /* hàm chọn block + record */
#define R8_AE_REC_FULL_32     0xE13AB640u   /* img 6000x4000, grid 5952x3360, blk 248x250 */
#define R8_AE_REC_169         0xE13AB680u   /* img 6000x3376, grid 5184x4000, blk 216x250 */
#define R8_AE_ASSERT_SMT      0xE05AA73Cu
#define R8_AE_ASSERT_SMT_STILL 0xE05AA754u
#define R8_SAP_CAND_A         0xE0B47A2Cu   /* (3340,133) - chua chung minh */
#define R8_SAP_CAND_B         0xE0B47A50u   /* (3630,56)  - chua chung minh */
#define R8_SAP_CAND_SEQ       0xE0B723DCu   /* day cua so cung end=3329 - chua chung minh */


/* =====================================================================
 * 23. R3 — ENCODER LEVEL / BITRATE CỦA R8 (round 141)
 * =====================================================================
 * --- A) BẢNG NGƯỠNG BITRATE -> LEVEL (ứng viên, CHƯA có consumer) ---
 *   0xE1D13998 .. 0xE1D139F4 : cặp {u32 kbps, u32 level}
 *      (1500,21) (3000,30) (6000,31) (10000,40) (12000,41) (20000,50)
 *      (25000,51) (40000,52) (60000,60) (60000,61) (120000,62) (240000,10?)
 *   => R8 dùng các mã level 41/51/52/60/61/62 (R6 chỉ có 51/52).
 *
 * --- B) RECORD THAM SỐ ENCODER THEO MODE (ứng viên, CHƯA có consumer) ---
 *   Bắt đầu 0xE2229208, **37 record, stride 0x30 (48 byte)**, dạng:
 *      { 0xFFFFFFFF, 1, 1, 8, 100, LEVEL, 8, MAX_KBPS, 0, 3, KBPS2, N }
 *   Ví dụ đọc được:
 *      0xE2229208: level 61, max 470000, kbps2 200000
 *      0xE2229268: level 52, max 120000, kbps2 200000   <- 4K30 hiện tại
 *      0xE2229298: level 52, max 120000, kbps2 120000
 *      0xE2229388: level 62, max 940000, kbps2  50000
 *      0xE22296B8: level 51, max 120000, kbps2 200000
 *      0xE2229B08: level 41, max  30000, kbps2 200000
 *   Chữ ký rất mạnh: 37/37 record đều mở đầu bằng `0xFFFFFFFF,1,1,8,100`.
 *
 * --- C) CHƯA CHỨNG MINH (cấm patch) ---
 *   * KHÔNG có literal nào trỏ trực tiếp tới 2 bảng trên.
 *   * Các "literal vào vùng 0xE2229xxx" đã kiểm đều trỏ vào **chuỗi tên resource**
 *     (ví dụ 0xE2229154 = "GRAPHICS") hoặc **bảng con trỏ hàm**, KHÔNG phải bảng số.
 *   * Ring/Pool của encoder: chưa tìm được (chỉ có classifier 0xE05ADA50 đã verify
 *     ở M5a: 0xE05ADABC D10E428E -> BF00428E).
 *
 * --- D) PHÁT HIỆN PHỤ QUAN TRỌNG: 0xE085962A LÀ RESOURCE LOOKUP THEO TÊN ---
 *   objdump 0xE095220A:
 *      ldr r0,[pc] -> 0xE2229154      ; = "GRAPHICS" (con trỏ tới chuỗi)
 *      ldr r2,[r4,#0]
 *      ldr.w r1,[r4,#0x90]
 *      bl 0xE085962A
 *      str.w r0,[r4,#0xB0]
 *   => XÁC NHẬN ĐỘC LẬP kết luận ở V1: các con trỏ `EngRsc*` (0x023944..0x02460C)
 *      là **handle tài nguyên lấy theo TÊN**, KHÔNG phải record tham số W/H.
 */
#define R8_ENC_LEVEL_TBL   0xE1D13998u   /* ung vien {kbps,level} - chua co consumer */
#define R8_ENC_PARAM_TBL   0xE2229208u   /* ung vien 37 rec x 48B - chua co consumer */
#define R8_ENC_PARAM_STRIDE 0x30u
#define R8_ENC_PARAM_N      37u
#define R8_ENC_MAGIC_FFFF   0xFFFFFFFFu
#define R8_RESOURCE_LOOKUP  0xE085962Au  /* tra resource theo TEN (vd "GRAPHICS") */


/* =====================================================================
 * 24. R4 — RAM STRUCT CỦA PostDev & ORCA INSIZE (round 142) — TÌM ĐƯỢC
 * =====================================================================
 * --- A) TÊN FIELD (đọc từ hàm dump 0xE017FF30) ---
 *   Chuỗi field nằm ngay sau 0xE0180168:
 *     [PostDev_Init] CurryOutYuvType(%d)  <- [ctx+0x00]
 *     [PostDev_Init] ThY(%d)              <- [ctx+0x04]
 *     [PostDev_Init] ThC(%d)              <- [ctx+0x08]
 *     [PostDev_Init] QpC(%d)              <- [ctx+0x0C]
 *     [PostDev_Init] ChaseWrHsize(%d)     <- [ctx+0x10]  (ldrh -> u16)
 *     [PostDev_Init] Mode(%d)             <- [ctx+0x14]
 *     [PostDev_Init] ChaseEn / WrChaseEn / OptiEn / CumuloEn / GradyPosition
 *   => **ChaseWrHsize (+0x10)** chính là CHIỀU RỘNG ghi của PostDevelop.
 *
 * --- B) ĐỊA CHỈ STRUCT (RAM) ---
 *   objdump cho thấy mọi hàm PostDev đều nạp cùng một global:
 *     0xE0181D56  ldr r4,[pc] -> 0xE018206C   ; literal = 0x000239F8
 *     0xE0181D58  str r0,[r4,#16]             ; ghi ChaseWrHsize (+0x10)
 *     0xE0181D8E  ldr r0,[pc] -> 0xE018206C ; adds r0,#20   ; ctx+0x14
 *     0xE0181F3C  ldr r4,[pc] -> 0xE018206C ; ldr r0,[r4]   ; handle tại +0x00
 *   => R8_POSTDEV_CTX = **0x000239F8** (RAM), cấu trúc:
 *        +0x00 : resource handle (EngRscPostDevelopMvHdr / MvCFil / PostDevelop)
 *        +0x04 : ThY          +0x08 : ThC        +0x0C : QpC
 *        +0x10 : **ChaseWrHsize (u16)**          +0x14 : Mode
 *        +0x18 : ChaseEn ...
 *   *** ĐÍNH CHÍNH V1: 0x0239F8 KHÔNG phải "EngRscDevelopOrca" độc lập, mà là
 *       STRUCT PostDev, và field +0x00 của nó mới giữ handle tài nguyên. ***
 *
 * --- C) ORCA INSIZE (hệ số scale input) ---
 *   Hàm dump 0xE01806DE:
 *      ldr r3,[r4,#0] ; ldmia r4+4 -> 3 word   ; X(s,a,b,n)
 *      ldr.w r3,[r4,#0x10] ; ldmia r4+0x14 -> 3 word   ; Y(s,a,b,n)
 *   => struct OrcaInSize = 8 u32: {sX,aX,bX,nX, sY,aY,bY,nY}
 *   Các block trong RAM: global 0xE018208C -> literal = **0x00166E78**,
 *   dùng tại +0x10, +0x28, +0x40, +0x58 (4 block, mỗi block 0x18 = 24 byte).
 *
 * --- D) TEMPLATE ROM ---
 *   literal 0xE018204C = **0xE1F6B7F4** (ROM) — block tham số mặc định.
 *
 * --- E) Ý NGHĨA CHO OPEN GATE ---
 *   * Tầng 4 (Develop/PostDevelop) điều khiển bằng **ChaseWrHsize (+0x10)** và
 *     **OrcaInSize (s,a,b,n) cho X và Y** — đây là chỗ quyết định 6000 -> 3840 và
 *     4000 -> 2560.
 *   * CẢ HAI ĐỀU LÀ RAM: chỉ đọc/ghi được khi mở LiveView trên máy => ogprobe phải
 *     dump `0x000239F8` (>=0x40 byte) và `*(0x00166E78)` (>=0x70 byte).
 */
#define R8_POSTDEV_CTX       0x000239F8u   /* RAM struct PostDev (V1 goi nham EngRscDevelopOrca) */
#define R8_POSTDEV_OFS_HANDLE 0x00u
#define R8_POSTDEV_OFS_THY    0x04u
#define R8_POSTDEV_OFS_THC    0x08u
#define R8_POSTDEV_OFS_QPC    0x0Cu
#define R8_POSTDEV_OFS_CHASEWRH 0x10u      /* ChaseWrHsize (u16) */
#define R8_POSTDEV_OFS_MODE   0x14u
#define R8_POSTDEV_DUMP_FN   0xE017FF30u
#define R8_ORCA_INSIZE_DUMP  0xE01806DEu
#define R8_ORCA_INSIZE_BASE  0x00166E78u   /* RAM: 4 block tai +0x10/+0x28/+0x40/+0x58 */
#define R8_ORCA_INSIZE_BLK   0x18u
#define R8_POSTDEV_TEMPLATE  0xE1F6B7F4u   /* ROM default */


/* =====================================================================
 * 25. ỨNG VIÊN MẠNH: BẢNG CỬA SỔ ĐỌC CẢM BIẾN THEO MODE (round 149)
 * =====================================================================
 * Tìm bằng: quét cụm các word dạng `(rows<<16)|start` với rows ∈ {3368, 4000}.
 *
 * --- A) BẢNG ---
 *   Base vùng: **0xE1034920**, **stride block = 0x40 (64 byte)**.
 *   Các block liên tiếp: 0xE1034920, 0xE1034960, 0xE10349A0, 0xE10349E0,
 *   0xE1034A20, 0xE1034A60, ... (tổng còn nhiều block tới 0xE1034C00)
 *
 * --- B) NỘI DUNG 2 BLOCK ĐỌC ĐƯỢC ĐẦY ĐỦ ---
 *   B0 @0xE1034920 (biến thể FULL):
 *     +0x0C={432,432} +0x10={216,216} +0x14={108,108} +0x18={864,864}
 *     +0x1C={432,432} +0x20={144,146} +0x24={144,146} +0x28={130,131} +0x2C={130,131}
 *     **+0x30 = {5832, 4000}   +0x34 = {5400, 4000}   +0x38 = {4800, 3200}**
 *   B2 @0xE10349A0 (biến thể 16:9):
 *     +0x0C..+0x2C GIỐNG HỆT B0
 *     **+0x30 = {5832, 3368}   +0x34 = {5400, 3368}   +0x38 = {4800, 3200}**
 *   (đọc dạng 2 x u16: word 0x0FA016C8 -> u16[0]=5832, u16[1]=4000)
 *
 * --- C) VÌ SAO ĐÁNG NGHI (bằng chứng cấu trúc) ---
 *   * B0 và B2 **giống hệt nhau ở 11/14 word**, CHỈ khác đúng 2 word +0x30/+0x34.
 *   * Sự khác biệt đúng bằng chênh lệch chiều cao video: 4000 - 3368 = **632**
 *     (khớp ảnh 3:2 R8: 4000 - 3368 = 632).
 *   * u16[0] (5832 / 5400 / 4800) **giữ nguyên** giữa hai biến thể.
 *   => Rất nhiều khả năng u16[1] = số dòng đọc, và B2 là "mode movie 16:9",
 *      B0 là "mode full height".
 *
 * --- C2) GIẢI MÃ HOÀN TOÀN (round 150): {u16 WIDTH, u16 HEIGHT} THEO TỶ LỆ KHUNG ---
 *   Đọc 16 block liên tiếp, mỗi word tách thành 2 u16 = (W, H):
 *
 *    blk  base        w1(W,H)      w2(W,H)      w3(W,H)     tỷ lệ w1
 *     0   0xE1034920  (5832,4000)  (5400,4000)  (4800,3200)  1.458  <- 3:2 FULL
 *     1   0xE1034960  (5328,4000)  (5328,4000)  (4800,3200)  1.332  <- 4:3 FULL
 *     2   0xE10349A0  (5832,3368)  (5400,3368)  (4800,3200)  1.732  <- **16:9 MOVIE**
 *     3   0xE10349E0  (4000,4000)  (4000,4000)  (4000,3200)  1.000  <- 1:1
 *     4   0xE1034A20  (5664,3776)  (5400,3776)  (4800,3200)  1.500  <- 3:2 exact
 *     5   0xE1034A60  (5034,3776)  (5034,3776)  (4800,3200)  1.333  <- 4:3
 *     6   0xE1034AA0  (5664,3186)  (5400,3186)  (4800,3186)  1.778  <- 16:9 exact
 *     7   0xE1034AE0  (3776,3776)  (3776,3776)  (3776,3200)  1.000  <- 1:1
 *     8   0xE1034B20  (5832,3378)  (5400,3378)  (4800,3200)  1.726  <- video variant
 *     9   0xE1034B60  (5232,3036)  (4860,3036)  (4320,2858)  1.723  <- video variant
 *    10   0xE1034BA0  (4032,2364)  (3780,2364)  (3360,2186)  1.706  <- video variant
 *    11..15 lặp lại 8..10 (biến thể fps khác nhau)
 *
 *   --- C2b) 3 WORD = 3 ĐƯỜNG XUẤT (round 153) ---
 *   Đọc đủ 16 block cho thấy trong CÙNG một block, 3 word có **cùng chiều cao** nhưng
 *   **khác chiều rộng** — ví dụ:
 *      blk6 : w1=(5664,3186) w2=(5400,3186) w3=(4800,3186)
 *      blk9 : w1=(5232,3036) w2=(4860,3036) w3=(4320,2858)
 *   => nhiều khả năng w1/w2/w3 = 3 đường xuất khác nhau (LCD / EVF / HDMI).
 *   Ngoại lệ: blk2 có w3=(4800,**3200**) khác chiều cao 2 word kia (3368)
 *   => đường xuất thứ 3 của mode 16:9 dùng cửa sổ 3200 dòng.
 *   => Patch `senwin` chỉ đổi w1 và w2 (2 word) là ĐÚNG phạm vi.
 *
 *   Các block video (8..15) là biến thể line-skip cho fps khác nhau:
 *      blk8/11/14 = (5832,3378) (5400,3378) (4800,3200)
 *      blk9/12/15 = (5232,3036) (4860,3036) (4320,2858)
 *      blk10/13   = (4032,2364) (3780,2364) (3360,2186)
 *   blk2 (3368) khớp ĐÚNG chiều cao 4K đã verify trên máy (6000x3368)
 *   => blk2 là ứng viên số 1 cho mode movie 16:9.
 *
 *   => Giả thuyết **{u16 width, u16 height}** được 16/16 block ủng hộ: mọi block đều
 *      cho ra tỷ lệ khung hợp lý (1:1, 4:3, 3:2, 16:9). W luôn <= 6000, H <= 4000.
 *
 *   ***ĐIỀU QUAN TRỌNG NHẤT:***
 *      blk0 = **5832 x 4000**  (3:2 full)  và  blk2 = **5832 x 3368** (16:9)
 *      => **CÙNG CHIỀU RỘNG 5832, CHỈ KHÁC CHIỀU CAO** (4000 vs 3368 = 632).
 *      => Cửa sổ 3:2 full **ĐÃ TỒN TẠI SẴN** trong bảng (blk0).
 *      => Patch Open Gate chỉ cần đổi **2 word**: blk2 +0x30/+0x34 từ 0x0D28.. -> 0x0FA0..
 *         (giữ nguyên W=5832, đổi H 3368 -> 4000).
 *
 * --- C4) THỬ CHỨNG MINH CONSUMER — THẤT BẠI (round 154) ---
 *   1) Quét literal 4-byte-aligned vào 0xE1034900..0xE1034D40: **6 "hit"** tại
 *      0xE066883C, 0xE0668E58, 0xE0669430, 0xE0669948, 0xE066A288, 0xE066E4A8.
 *      => KIỂM LẠI: **cả 6 đều là FALSE POSITIVE**. Đó là các lệnh `ldr rX,[pc]`
 *         (ví dụ 0xE0669430 = `4918` = `ldr r1,[pc,#96]`) mà **byte mã hoá trùng**
 *         với 0xE10349xx. Pool thật chứa code: 0x9B1E4681, 0xF7FF3008, 0x2064696C...
 *   2) Tìm con trỏ tới chính base `0xE1034920` ở **mọi alignment**: **0 hit**.
 *      `0xE1034918` có 2 hit nhưng cũng là false positive như trên.
 *   3) Quét RAM (0x10000..0xA00000) tìm 2 word stock (đã thêm vào ogprobe R154):
 *        needle 0x0D2816C8 -> hits tại 0x00237644, 0x00329890
 *        needle 0x0FA016C8 -> hit  tại 0x00329894
 *      Nhưng dump vùng đó cho thấy **không có cấu trúc bảng** (2 word cách nhau 4 byte,
 *      không phải 0x80 như trong ROM) => nhiều khả năng là **trùng hợp giá trị**.
 *
 *   => **KẾT LUẬN: KHÔNG tìm được consumer cho bảng này.** Bảng có thể là template
 *      copy sang RAM bằng memcpy (không để lại con trỏ), hoặc là dữ liệu không dùng.
 *   => Patch `senwin` trong ogate.mo vì vậy là **THỬ NGHIỆM, có thể KHÔNG có tác dụng**.
 *      Vẫn giữ vì: kiểm stock + revert được + chỉ 2 word + không ghi flash => vô hại.
 *      Trên máy thật, `ogprobe` sẽ in lại 2 dòng `needle` với cấu trúc RAM thật
 *      (firmware đã chạy đầy đủ) — nếu hit có khoảng cách 0x80 thì đó là bản copy thật.
 *
 * --- D) CHƯA CHỨNG MINH (CẤM PATCH) ---
 *   * Ý nghĩa u16[0]: nay xác định là **CHIỀU RỘNG** (luôn <= 6000 và cho ra tỷ lệ
 *     khung hợp lý), KHÔNG phải start row. Đã hết nghi vấn này.
 *   * Block nào ứng với mode movie nào — KHÔNG có code chứng minh consumer.
 *   * Không có literal nào trỏ tới 0xE1034920 trong vùng code đã quét.
 *   => Ghi nhận là **ứng viên số 1 cho tầng cảm biến**, sẽ kiểm bằng ogprobe
 *      (đọc giá trị thật khi đổi chế độ) trước khi nghĩ tới patch.
 *
 * --- E) NẾU SAU NÀY PATCH ---
 *   Đổi B2 +0x30 từ 0x0D2816C8 -> 0x0FA016C8 và +0x34 từ 0x0D281518 -> 0x0FA01518
 *   (tức u16[1] 3368 -> 4000, giữ nguyên u16[0]).
 */
#define R8_SENWIN_TBL_BASE   0xE1034920u
#define R8_SENWIN_BLOCK      0x40u
#define R8_SENWIN_OFS_W1     0x30u
#define R8_SENWIN_OFS_W2     0x34u
#define R8_SENWIN_OFS_W3     0x38u
#define R8_SENWIN_B0_FULL    0xE1034920u
#define R8_SENWIN_B2_169     0xE10349A0u
#define R8_SENWIN_B2_W1_STOCK 0x0D2816C8u
#define R8_SENWIN_B2_W2_STOCK 0x0D281518u
#define R8_SENWIN_B2_W1_FULL  0x0FA016C8u
#define R8_SENWIN_B2_W2_FULL  0x0FA01518u


/* =====================================================================
 * 26. XÁC MINH PATCH #3 — PHỦ HẾT MỌI ENTRY 4K (round 156)
 * =====================================================================
 * Bảng size movie 0xE1F80BAC (41 entry x 20 byte). Patch #3 sửa H của
 * rec[7..13]. Kiểm lại toàn bảng: **đúng 7 entry có W=3840,H=2160**, và chúng
 * chính là rec 7..13. Mỗi entry có `code` riêng nên phủ đủ mọi chế độ 4K:
 *
 *   idx   W     H    code  idx1  idx2
 *     7  3840  2160    97    25    25
 *     8  3840  2160    96    26    26
 *     9  3840  2160    95    28    28
 *    10  3840  2160    94    29    29
 *    11  3840  2160   193    30    30
 *    12  3840  2160    93    31    31
 *    13  3840  2160   316    56    56
 *
 * => Không bỏ sót entry 4K nào. Patch CHỈ đổi H (2160 -> ogate.th), giữ nguyên
 *    W/code/idx1/idx2 => nếu Canon tra cứu theo `code` thì vẫn khớp.
 * => Lưu ý: idx1/idx2 = 25..31 và 56 — **không nằm trong không gian COL (<=17)**
 *    nên đây là index của một bảng khác (chưa xác định). Không đụng tới nên an toàn.
 *
 * Consumer của bảng: descriptor tại 0xE1F80BA0, được đọc bởi code tại 0xE02098A8
 * (literal -> 0xE1F80BA0). Descriptor: {0x52, 0xE1F80900, 0xE0449A0D, 0xE04494C9,
 * 0xCA, 16, 16} rồi mới tới entry[0] tại +0x0C.
 */
#define R8_SIZE_TBL_BASE    0xE1F80BACu
#define R8_SIZE_TBL_REC     20u
#define R8_SIZE_TBL_N       41u
#define R8_SIZE_TBL_4K_FIRST 7u
#define R8_SIZE_TBL_4K_N     7u
#define R8_SIZE_TBL_DESC    0xE1F80BA0u
#define R8_SIZE_TBL_READER  0xE02098A8u


/* =====================================================================
 * 27. TRÌNH ĐỌC BẢNG SIZE MOVIE — ĐÃ ĐỌC ĐƯỢC THUẬT TOÁN (round 157)
 * =====================================================================
 * Code tại **0xE0209610** (dùng literal 0xE02098A8 -> trỏ **0xE1F80BA0**):
 *
 *   e0209610  ldr  r2,[pc,#660]        ; r2 = 0xE1F80BA0 (bảng, 20 B/record)
 *   e0209614  ldr  r0,[r0,#0]          ; KEY = caller->field0
 *   e0209616  movs r1,#0               ; i = 0
 *   e0209618  add  r3, r1, r1, lsl #2  ; r3 = i*5
 *   e020961c  ldr  r3,[r2, r3, lsl #2] ; r3 = rec[i].W      <-- SO SÁNH THEO W!
 *   e0209620  cmp  r3, r0
 *   e0209622  bne  next                ; không khớp -> i++
 *   e020962c  ldr  r5,[r0,#4]          ; r5 = rec[i].H
 *   e0209630  ldmia r0,{r4,r6,r7}      ; idx1, idx2 (+1 word)
 *   e0209638  cmp  r1,#42              ; quét tối đa 42 record
 *
 * => HỆ QUẢ QUAN TRỌNG:
 *  1. Tra bảng theo **W** (word đầu), KHÔNG phải theo `code`.
 *  2. **KHÔNG có validate H** — code chỉ đọc H rồi trả về ⇒ patch #3 (H 2160 ->
 *     ogate.th) đi thẳng vào đường dùng, không bị chặn.
 *  3. Vì 7 record 4K đều có W=3840, **record 7 luôn là cái khớp đầu tiên**;
 *     patch cả 7 record là dư an toàn (vô hại), không phải bắt buộc.
 *  4. Bảng quét tối đa **42** record (không phải 41 như ghi chú cũ).
 *  5. Không có tham chiếu code nào khác tới bảng (chỉ 1 chỗ 0xE0209610).
 *
 * => Bộ 5 patch KHÔNG bị guard thứ ba nào chặn ở tầng bảng size.
 */
#define R8_SIZE_TBL_READER2  0xE0209610u
#define R8_SIZE_TBL_MAX      42u


/* =====================================================================
 * 28. ĐƯỜNG ĐI ĐẦY ĐỦ CỦA patch #4 (OutImageSize) — CHỨNG MINH END-TO-END
 * =====================================================================
 * Hàm **0xE03900AC** (reader) đọc xong và ghi ra RAM **0x00166A28**:
 *
 *   e03900b2  ldr  r0,[r0,#0]        ; arg0->field0
 *   e03900b4  movs r6,#0x40          ; 64
 *   e03900b6  ldr  r5,[pc,#120]      ; r5 = 0xE0390130 -> 0x00166A28 (RAM đích)
 *   e03900be  movw r1,#6192          ; DEFAULT W
 *   e03900c2  movw r0,#4120          ; DEFAULT H   <== chính Canon coi 4120 là full
 *   e03900c6  cmp  r2,#5             ; arg0->field1 == 5 ?
 *
 * Nhánh tra bảng (khi field0 != 0):
 *   e03900d2  ldr  r7,[pc,#96]       ; r7 = 0xE1F64724  (base bảng OutImageSize)
 *   e03900de  bl   0xE0B26EB8        ; r0 = COL[mode]     (hàm tra bảng cột)
 *   e03900e2  add.w r0, r7, r0, lsl #4   ; x16  => record 16 byte
 *   e03900d8  ldr  r0,[r0,#0]        ; W  (record+0)
 *   e03900da  str  r0,[r5,#0]        ; -> RAM[0x166A28+0] = W
 *   e03900e6  ldr  r0,[r0,#4]        ; H  (record+4)
 *   e03900e8  strd r0,r6,[r5,#4]     ; -> RAM[0x166A28+4] = H, +8 = 64
 *   e039010a  bl   0xE086A8D8        ; log "OutImageSize[%d:%d:%d]"
 *   e039010e  str.w r5,[r8]          ; trả con trỏ struct {W,H,64} cho caller
 *
 * Nhánh default (field0 == 0):
 *   e03900f6  strd r1,r0,[r5]        ; W=6192, H=4120
 *   e03900f4  str  r6,[r5,#8]        ; 64
 *
 * => KẾT LUẬN (patch #4):
 *   * Patch sửa H của col 6 và col 13 (3496 -> 4120) **trực tiếp** đổi giá trị
 *     `H` mà reader ghi vào RAM 0x00166A28 cho các mode movie 16:9.
 *   * 4120 **chính là default H của Canon** trong cùng hàm ⇒ 4120 là giá trị
 *     "full height" hợp lệ, không phải số bịa.
 *   * RAM 0x00166A28 là con trỏ struct mà caller dùng tiếp ⇒ hạ nguồn nhận
 *     đúng 4120. Đây là bằng chứng end-to-end cho patch #4.
 */
#define R8_OIS_OUT_RAM      0x00166A28u
#define R8_OIS_READER       0xE03900ACu
#define R8_OIS_COL_LOOKUP   0xE0B26EB8u
#define R8_OIS_REC_SIZE     16u


/* =====================================================================
 * 29. HAI GUARD PHÂN LOẠI — ĐỌC CHÍNH XÁC (round 160)
 * =====================================================================
 * --- A) patch #1: `MVP_GetMovieSize` @ 0xE0B195BA ---------------------
 *   e0b195ba  ldr  r0,[pc,#640]     ; r0 = *(0xE0B1983C)  (con trỏ settings)
 *   e0b195c2  ldr  r0,[r0,#0]
 *   e0b195c4  ldr.w r1,[r0,#0xA90]  ; r1 = W
 *   e0b195c8  cmp.w r1,#3840
 *   e0b195ce  cmp.w r1,#1920
 *   e0b195d6  ldr.w r1,[r0,#0xA94]  ; r1 = H
 *   e0b195da  cmp.w r1,#2160        ; <== GUARD
 *   e0b195de  bne.n 0xE0B195F0      ; H != 2160 -> r4 giữ -1
 *   e0b195e0  movs r4,#1            ; 3840x2160 -> r4 = 1
 *   ...
 *   e0b195fc  mov  r0,r4            ; <== GIÁ TRỊ TRẢ VỀ
 *   e0b195fe  pop  {r4,pc}
 *
 *   => Hàm này là **TRUY VẤN** trả về lớp kích thước:
 *        -1 = không nhận ra, 0 = 1920x1080, 1 = 3840x2160 (4K).
 *      Patch #1 đổi `bne` -> `nop` ⇒ mọi 3840xH (kể cả 2560) trả về **1**.
 *      KHÔNG set chiều cao; chỉ phân loại.
 *
 * --- B) patch #2: VCodecEnc classifier @ 0xE05ADAxx -------------------
 *   e05adaa4  cmp.w r6,#720
 *   e05adaae  cmp  r6,r1 ; beq ...   ; cặp 1
 *   e05adab4  cmp  r6,r1 ; bne default ; movs r0,#2   ; cặp 2
 *   e05adabc  cmp  r6,r1 ; bne default ; movs r0,#3   ; cặp 3  <== GUARD
 *   e05adabe  bne.n 0xE05ADADE
 *   e05adac0  movs r0,#3            ; class 3 (4K)
 *
 *   => Chuỗi so sánh cặp (W,H). Cặp tại 0xE05ADABC ứng với 3840x2160.
 *      Patch #2 đổi `bne` -> `nop`: khi các cặp trước không khớp (H != 2160),
 *      rơi vào đây vẫn ra **class 3** ⇒ 3840x2560 được phân loại như 4K.
 *
 * --- C) HỆ QUẢ: BỘ 5 PATCH NHẤT QUÁN ---------------------------------
 *   Hai guard trên **chỉ phân loại** (trả class), không ghi chiều cao.
 *   Chiều cao thực tế đến từ:
 *     * patch #3: bảng size movie (rec[7..13].H 2160 -> 2560)
 *     * patch #4: OutImageSize col6/13.H 3496 -> 4120 (-> RAM 0x166A28)
 *   ⇒ Phân loại (#1,#2) và nguồn chiều cao (#3,#4) đều được sửa nên nhất quán.
 *   ⇒ Nếu chỉ sửa #1/#2 mà không sửa #3/#4: máy nhận "đây là 4K" nhưng vẫn lấy
 *     2160/3496 từ bảng ⇒ không bao giờ ra 2560. Ngược lại nếu chỉ sửa #3/#4 mà
 *     không sửa #1/#2: bảng trả 2560 nhưng guard phân loại -1 ⇒ bị từ chối.
 *   ⇒ **Bắt buộc đủ 4 nhóm** (#5 senwin là dự phòng tầng cảm biến).
 */
#define R8_MVP_GETMOVIESIZE  0xE0B195BAu
#define R8_MVP_RET_4K        1
#define R8_MVP_RET_1080      0
#define R8_MVP_RET_UNKNOWN  (-1)
#define R8_VCENC_CLASS_SITE  0xE05ADABCu
#define R8_VCENC_CLASS_4K    3


/* =====================================================================
 * 30. CHUỖI GỌI CỦA patch #1 — CHỨNG MINH ĐƯỜNG SỐNG (round 161)
 * =====================================================================
 * Quét `bl` + `b.w` + con trỏ (round 161) tìm được đường đi đầy đủ:
 *
 *   Bảng con trỏ hàm **0xE1B13790** chứa giá trị **0xE013F095**
 *        (thumb bit) -> hàm wrapper tại **0xE013F094**
 *   Wrapper:
 *     e013f094  push {r4,lr}
 *     e013f096  movs r1,#3
 *     e013f098  movs r0,#0
 *     e013f09a  add  r2,pc,#888       ; chuỗi " [FAF] FA_MVP_GetMovieSize"
 *     e013f09c  bl   0xE086A8D8       ; log
 *     e013f0a0  ldmia.w sp!,{r4,lr}   ; tail-call: pop rồi nhảy
 *     e013f0a4  b.w  0xE0B195BA       ; ==> MVP_GetMovieSize (ĐIỂM PATCH #1)
 *
 *   Chuỗi log: **"[FAF] FA_MVP_GetMovieSize"** tại 0xE013F414.
 *   (Hàm cạnh đó 0xE013F07C log "[FAF] FA_MVP_GetPlayTime" và gọi 0xE0B1956C.)
 *
 * => KẾT LUẬN: patch #1 nằm trên đường sống, reachable qua bảng FAF,
 *    không phải dead code. `MVP_GetMovieSize` KHÔNG có `bl` caller nào vì nó
 *    được gọi bằng **tail call `b.w`** (dễ bị bỏ sót nếu chỉ quét `bl`).
 *
 * --- Với patch #4 (OutImageSize reader 0xE03900AC) ---
 *   `bl` = 0, nhưng có **1 con trỏ**: `0xE13897B0 = 0xE03900AD`
 *   => gọi gián tiếp qua bảng con trỏ hàm (đã ghi ở §21). Đường sống.
 */
#define R8_FAF_MOVIESIZE_WRAP 0xE013F094u
#define R8_FAF_MOVIESIZE_PTR  0xE1B13790u
#define R8_FAF_MOVIESIZE_STR  0xE013F414u
#define R8_OIS_FNPTR_TBL      0xE13897B0u


/* =====================================================================
 * 31. CHUỖI GỌI CỦA patch #2 (VCodecEnc classifier) — round 162
 * =====================================================================
 * Hàm chứa điểm patch #2 bắt đầu tại **0xE05AD9F2**:
 *     e05ad9f2  e92d 4ff0  stmdb sp!, {r4,r5,r6,r7,r8,r9,sl,fp,lr}   (prologue)
 * Được gọi bằng **tail call**:
 *     e05ae34e  e8bd 40f8  ldmia.w sp!, {r3,r4,r5,r6,r7,lr}
 *     e05ae352  f7ff bb4e  b.w   0xE05AD9F2
 *
 * => patch #2 cũng nằm trên ĐƯỜNG SỐNG (không phải dead code), gọi từ
 *    hàm tại 0xE05AE2xx (đã pop hết stack rồi nhảy vào classifier).
 *
 * --- BẢNG ĐƯỜNG SỐNG 5 PATCH (tính đến round 162) ---
 *   #1 pbidx  0xE0B195BA  <- bảng 0xE1B13790 -> wrapper 0xE013F094 -> b.w   ✅
 *   #2 enccls 0xE05ADABC  <- tail call từ 0xE05AE352                        ✅
 *   #3 table  0xE1F80BAC  <- reader 0xE0209610 (key theo W, 42 rec)          ✅
 *   #4 imgsize0xE1F64788  <- reader 0xE03900AC qua ptr 0xE13897B0 -> RAM     ✅
 *   #5 senwin 0xE10349D0  <- KHÔNG tìm được consumer                          ⚠️
 */
#define R8_VCENC_CLASS_FN    0xE05AD9F2u
#define R8_VCENC_CLASS_CALLER 0xE05AE352u


/* =====================================================================
 * 32. CHỨNG MINH SỐ HỌC CỦA patch #4 — CHUẨN XÁC 3840x2560 (round 163)
 * =====================================================================
 * Toàn bộ 17 entry của bảng OutImageSize (0xE1F64724), trừ OB ra thì:
 *
 *   col         W     H   | visible = (W-192, H-120) | tỷ lệ  | ghi chú
 *   0..5,11,12 6192  4120 |  6000 x 4000            | 1.5000 | **3:2 FULL**
 *   6, 13      6192  3496 |  6000 x 3376            | 1.7773 | 16:9 movie
 *   7..10,14..16 2064 H   |  1872 x (H-120)         |   -    | EFSC nhỏ
 *
 * => **OB = 192 ngang, 120 dọc** cho MỌI entry (nhất quán tuyệt đối):
 *      6192 - 192 = 6000       4120 - 120 = 4000
 *      3496 - 120 = 3376   (6000/3376 = 1.7773 ~= 16:9)
 *
 * => PHÉP TÍNH QUYẾT ĐỊNH:
 *      Lấy cửa sổ 6000x4000 (3:2) rồi scale về width 3840:
 *          output H = 3840 * 4000 / 6000 = **2560.00**   (CHÍNH XÁC)
 *      Với 16:9 stock:
 *          output H = 3840 * 3376 / 6000 = 2160.64 -> 2160  (đúng 4K hiện tại)
 *
 * => Patch #4 đổi col 6 và col 13: H 3496 -> 4120, tức visible 3376 -> 4000,
 *    tức output 2160 -> **2560 chính xác**, không lẻ. Đây là chứng minh số học
 *    độc lập với mọi suy đoán khác.
 *
 * GHI CHÚ cho lần test máy: nếu output KHÔNG phải 2560 mà là 3992/6000*3840=2554.88
 * thì giả thiết OB dọc = 120 sai; khi đó thử H = 4128 (4000+128).
 * Nhưng với dữ liệu ROM hiện tại, OB = 120 là nhất quán 100% trên 8 entry full.
 */
#define R8_OIS_OB_H   192u
#define R8_OIS_OB_V   120u
#define R8_SENSOR_W   6000u
#define R8_SENSOR_H   4000u
#define R8_OGATE_W    3840u
#define R8_OGATE_H    (3840u * R8_SENSOR_H / R8_SENSOR_W)   /* = 2560 */


/* =====================================================================
 * 33. SMELL TEST: áp 5 patch rồi REC — KHÔNG crash (round 164)
 * =====================================================================
 * Chạy QEMU với `OGATE_APPLY.RUN` (áp cả 5 nhóm và giữ), sau 14 s bấm REC
 * (`R8_AUTO_BTN=0x2D`), chạy 30 s:
 *   - OGATE.LOG: "apply-run: begin" -> "==== VERIFY: 5/5 groups PATCHED ===="
 *   - 0 dòng PANIC / ASSERT
 *   - 0 file CRASH*.LOG
 *
 * => Việc áp cả 5 patch rồi kích hoạt đường quay không làm sập firmware trong
 *    môi trường mô phỏng. Đây là kiểm tra an toàn tối thiểu trước khi thử máy thật
 *    (QEMU không mô phỏng đầy đủ encoder nên không thể chứng minh file 2560 —
 *    chỉ chứng minh không crash).
 *
 * --- GHI CHÚ FALSE POSITIVE (củng cố skill rule 21) ---
 * Quét `movw rX,#2560` / `#3840` báo "1 chỗ" tại 0xE0D11D28, nhưng disassemble
 * cho thấy đó là **byte giữa của lệnh `bl 0xE082C9AA`** (0xE0D11D26 = f71a f640).
 * => **Không có hằng số 2560 hay 3840 nào trong code Canon** (3840 chỉ có trong
 *    bảng size và trong vài so sánh dạng `cmp.w rX,#3840`).
 * => Mọi kết luận "tìm thấy hằng số" phải disassemble lại đúng địa chỉ.
 */
#define R8_OGATE_REC_SMOKE_PASS 1


/* =====================================================================
 * 34. RỦI RO H.264 LEVEL CHO 3840x2560 (round 165) — có thể cần patch #6
 * =====================================================================
 * Mức MB (macroblock 16x16) theo chuẩn H.264 Table A-1:
 *   Level 5.1 / 5.2 : MaxFS = 36864 MB/frame, MaxMBPS = 983040 / 2073600
 *   Level 6.0 / 6.1 : MaxFS = 139264 MB/frame, MaxMBPS = 4177920 / 8355840
 *
 * Kích thước MB của các chế độ:
 *   3840x2160 -> 240 x 135 = **32400** MB/frame  (MaxFS OK ở 5.1)
 *   3840x2560 -> 240 x 160 = **38400** MB/frame  (MaxFS 36864 -> **VƯỢT**)
 *
 * MB/giây:
 *   3840x2160@29.97 = 972000    (Level 5.1 OK: <= 983040)
 *   3840x2560@29.97 = 1152000   (Level 5.1 VƯỢT; 5.2 OK)
 *   3840x2560@23.98 =  921600   (Level 5.1 OK về MBPS)
 *   => NHƯNG MaxFS 38400 > 36864 khiến **mọi fps đều cần Level >= 6.0**
 *
 * Bảng bitrate -> level của R8 (0xE1D13998..0xE1D139F4, cặp {kbps, level_idc}):
 *   12000->41, 20000->50, 25000->51, 40000->52, 60000->60,
 *   120000->61, 240000->62, 6000->31, 10000->40, 6000->60, 12000->61
 *   (level_idc 51 = 5.1, 52 = 5.2, 60 = 6.0, 61 = 6.1, 62 = 6.2)
 *
 * Bảng tham số encoder 37 record x 48 B @0xE2229208:
 *   {f0, 1, 1, 8, 100(High profile), LEVEL, 8, MAX_KBPS, 0, f9(3|5), KBPS2, f11}
 *   LEVEL chỉ nhận 4 giá trị: 51, 52, 61, 62.
 *
 * => RỦI RO: nếu với 4K, Canon chọn record LEVEL=52 (hoặc 51), encoder sẽ thấy
 *    MaxFS 38400 > 36864 => từ chối / ra file không chuẩn / hỏng.
 *    Nếu nó chọn LEVEL=61 hoặc 62 (các record có MAX_KBPS 470000/940000) thì OK.
 *
 * => Đây là lý do KỸ THUẬT có thể khiến REC hỏng dù bảng size đã đúng.
 *    Chưa patch vì chưa biết record nào ứng với 4K30; ghi vào kế hoạch test:
 *    nếu file hỏng/không ghi được => thử nâng LEVEL 52 -> 61 ở các record 4K.
 *
 * GHI CHÚ: 3840x2560 là bội số 16 (240x160 MB) nên KHÔNG cần padding chiều cao —
 *          không có vấn đề alignment.
 */
#define R8_H264_MAXFS_L51  36864u
#define R8_H264_MAXFS_L60  139264u
#define R8_MB_4K2160       32400u
#define R8_MB_OGATE2560    38400u
#define R8_ENC_LEVEL_TBL   0xE1D13998u
#define R8_ENC_PARAM_TBL   0xE2229208u
#define R8_ENC_REC_SIZE    48u
#define R8_ENC_REC_COUNT   37u

/* =====================================================================
 * 4. CHƯA xác nhận — danh sách việc phải làm (đừng ghi vào đây)
 * =====================================================================
 *
 *  (a) Ý nghĩa 7 buffer 0x4152xxxx: buffer nào là CMOS ModeInit, buffer nào là
 *      DIGIC readout window, buffer nào là timing/SSG. R6 tương đương:
 *      OG_BLOB_CMOS 0x42B8116C / OG_BLOB_DIGIC 0x42B8AA48.
 *      => Cần dump nội dung 7 buffer trên máy (nâng ogprobe).
 *
 *  (b) Bảng timing (R6: OG_TIMING_INFO 0x11EA8, TIMING_TABLE 0x42BAA11C,
 *      cell = TABLE + off + 15*0x20 + 2*col). Trên R8 chưa tìm ra.
 *      Cách tìm: tìm code tính "row 15, stride 0x20" (lsl #5) rồi tra tiếp.
 *
 *  (c) Bảng map LvCapMode -> sensor slot (R6: OG_LVCAP 0x1200C,
 *      OG_MAP_TBL 0xE0FEEF00, map 0x1B -> slot 9). Trên R8 chưa tìm ra.
 *
 *  (d) MemoryNavigator + entry RAW ring (R6: OG_MEMNAV 0xA000, type 0x12).
 *      Trên R8 chưa tìm ra; cần dump object memnav trên máy.
 *
 *  (e) Chiều cao đọc thật của cảm biến 24 MP khi full-height: R8 là 6000x4000
 *      (3:2). Cần số dòng OB + số dòng readout từ buffer CMOS trên máy.
 *
 *  (f) Encoder VCodecEnc: giới hạn chiều cao 2160 và Level H.264/HEVC.
 *      Chưa tìm địa chỉ trên R8.
 */

#endif /* _og_r8_150_map_h_ */

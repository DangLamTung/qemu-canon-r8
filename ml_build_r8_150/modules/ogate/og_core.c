/* ogate: patch engine, RAM/cache helpers, logging. */

#include "ogate.h"

/* ceil(a/b) helper inside Prima::ShootVsizeSetting.c */
int ogate_ceil_div(int a, int b) {
  int (*fn)(int, int) = (int (*)(int, int))(0xE0C9BD7C | 1u);
  return fn(a, b);
}

/* Keep every log block self-labelled, like ogprobe does: without this the log
 * cannot say which shooting mode a measurement belongs to. */
void ogate_mode_line(void) {
  char b[160];
  snprintf(b, sizeof(b),
           "mode: movie=%d shooting=%d video res=%d fps=%d crop=%d lv=%d\n",
           is_movie_mode() ? 1 : 0, shooting_mode, video_mode_resolution,
           video_mode_fps, video_mode_crop, lv_dispsize);
  ogate_log(b);
}

int ogate_vsize(int mode, int subarg) {
  int (*fn)(int, int) = (int (*)(int, int))(OG_LOOKUP | 1u);
  return fn(mode, subarg);
}

void ogate_clean_ram_range(uint32_t addr, uint32_t size) {
  /* Uncached DRAM aliases (0x4xxxxxxx) bypass D-cache; clean cached RAM. */
  if ((addr & 0x40000000u) == 0 && size != 0u) {
    dcache_clean(addr, size);
    dcache_clean_multicore(addr, size);
  }
}

void ogate_clean_ram_u32(uint32_t addr) {
  ogate_clean_ram_range(addr, 4u);
}

/* Encode "movw Rd, #imm" -> little-endian u32. */
uint32_t ogate_encode_movw(uint32_t rd, uint32_t imm) {
  uint32_t imm4 = (imm >> 12) & 0xFu;
  uint32_t i = (imm >> 11) & 0x1u;
  uint32_t imm3 = (imm >> 8) & 0x7u;
  uint32_t imm8 = imm & 0xFFu;
  uint16_t hw1 = (uint16_t)(0xF240u | (i << 10) | imm4);
  uint16_t hw2 = (uint16_t)((imm3 << 12) | (rd << 8) | imm8);
  return ((uint32_t)hw2 << 16) | hw1;
}

static char ogate_buf[16384];
static int og_log_rotated;
volatile int og_log_dirty;

void ogate_log_ram(const char *s) {
  size_t slen = strlen(s);
  uint32_t fl = cli();
  size_t used = strlen(ogate_buf);
  if (used + slen + 1 >= sizeof(ogate_buf)) {
    /* Never silently drop the rest of the run (this hid the aspect lines in
     * round 114): roll the buffer over and leave a visible marker. */
    static const char mark[] = "log truncated, continuing\n";
    size_t m = sizeof(mark) - 1;
    memcpy(ogate_buf, mark, m);
    ogate_buf[m] = '\0';
    used = m;
  }
  if (used + slen + 1 < sizeof(ogate_buf))
    memcpy(ogate_buf + used, s, slen + 1);
  og_log_dirty = 1;
  sei(fl);
}

void ogate_log_flush(int allow_rec) {
  FILE *f;
  if (!og_log_dirty || (RECORDING && !allow_rec))
    return;
  if (!og_log_rotated) {
    uint32_t sz = 0;
    og_log_rotated = 1;
    if (FIO_GetFileSize("ML/LOGS/OGATE.LOG", &sz) == 0 && sz > 0) {
      FIO_RemoveFile("ML/LOGS/OGATE.PRV");
      FIO_RenameFile("ML/LOGS/OGATE.LOG", "ML/LOGS/OGATE.PRV");
    }
  }
  f = FIO_CreateFile("ML/LOGS/OGATE.LOG");
  if (!f)
    return;
  FIO_WriteFile(f, ogate_buf, (int)strlen(ogate_buf));
  FIO_CloseFile(f);
  og_log_dirty = 0;
}

void ogate_log(const char *s) {
  ogate_log_ram(s);
  if (!RECORDING)
    ogate_log_flush(0);
}

uint32_t ogate_gcd(uint32_t a, uint32_t b) {
  while (b != 0u) {
    uint32_t t = a % b;
    a = b;
    b = t;
  }
  return a ? a : 1u;
}

int og_cell32(uint8_t *base, uint32_t off, uint32_t val, int write) {
  uint32_t *p = (uint32_t *)(void *)(base + off);
  if (write) {
    *p = val;
    return 0;
  }
  return (*p == val) ? 0 : -1;
}

/* Canon rebuilds the live RAM values of patches #9/#10 whenever a movie mode is
 * reconfigured, so they are re-applied from the 1 Hz CBR, only while the value
 * is still stock (idempotent). */
void ogate_record_ram_write(uint32_t *addrs, uint32_t *olds, int *n,
                                   int max_n, uint32_t addr, uint32_t oldv) {
  int j;
  for (j = 0; j < *n; j++)
    if (addrs[j] == addr)
      return;
  if (*n < max_n) {
    addrs[*n] = addr;
    olds[*n] = oldv;
    (*n)++;
  }
}

/* "CvFull r=.. img=x/ring prm=y/cme" (CVFULL detector)       */

uint32_t ogate_rd32(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }

/* Encode `cmp.w r1, #imm` (Thumb-2 T2 modified immediate, rot in 8..31).
 * Note: rot = 0..7 selects unrotated 8-bit/broadcast forms, NOT ROR(0x80|m,
 * rot). Both 2160 (0x6F07F5B1) and 2560 (0x6F20F5B1) use rot=28, i=1
 * (hw1=0xF5B1). */
uint32_t ogate_encode_cmp_r1_imm(uint32_t v) {
  uint32_t rot, m;
  for (rot = 8u; rot < 32u; rot++) {
    for (m = 0; m < 128u; m++) {
      uint32_t imm8 = 0x80u | m; /* bit7 must be set */
      uint32_t r = (imm8 >> rot) | (imm8 << (32u - rot));
      if (r == v) {
        uint32_t hw1 = 0xF1B1u | (((rot >> 4) & 1u) << 10);
        uint32_t hw2 =
            (((rot >> 1) & 7u) << 12) | 0x0F00u | ((rot & 1u) << 7) | m;
        return hw1 | (hw2 << 16);
      }
    }
  }
  return 0u; /* not encodable */
}

/* Thumb-2 modified immediate: returns imm12 (i:imm3:imm8) for v, or 0xFFFFFFFF
 * if v has no rotated form. Only the rotated forms (rot 8..31) are searched;
 * every width/size ogate writes is one of them. */
uint32_t ogate_modimm12(uint32_t v) {
  uint32_t rot, m;
  for (rot = 8u; rot < 32u; rot++) {
    for (m = 0; m < 128u; m++) {
      uint32_t imm8 = 0x80u | m;
      if (((imm8 >> rot) | (imm8 << (32u - rot))) == v)
        return (rot << 7) | m;
    }
  }
  return 0xFFFFFFFFu;
}

int ogate_ram_ptr_ok(uint32_t v) {
  uint32_t p = v & ~0x40000000u;
  return p >= 0x00010000u && p < 0x20000000u;
}

/* Safe point: never hot-patch while H.264 recording is active.
 * Outside REC, allow immediate 1-click apply/revert from the ML menu. */
int ogate_safe_point(void) {
  /* Never apply 62 ROM/RAM patches + SGI CPU1 stops while Movie LiveView is
   * actively streaming (starves Prima::SensorDriverState INT-10h, miss=52).
   * Safe in Photo mode, PLAY mode, or Canon MENU (lv==0). */
  return !RECORDING && !(is_movie_mode() && lv);
}

int ogate_apply_cells(const struct og_ae_cell *cells, int count,
                             const char *desc, uint32_t *out_addrs, int *out_n,
                             int *rc_res_out, int is_insn) {
  int idx[24];
  struct patch p[24];
  uint8_t *bufs[24];
  int i, j, k, m, np = 0, nbuf = 0, err = 0, rc_res = 0;

  if (out_n)
    *out_n = 0;
  if (rc_res_out)
    *rc_res_out = 0;
  if (count <= 0 || count > 24)
    return -1;

  for (i = 0; i < count; i++)
    idx[i] = i;
  for (i = 0; i < count; i++)
    for (j = i + 1; j < count; j++)
      if (cells[idx[j]].addr < cells[idx[i]].addr) {
        int t = idx[i];
        idx[i] = idx[j];
        idx[j] = t;
      }

  memset(p, 0, sizeof(p));
  memset(bufs, 0, sizeof(bufs));
  for (i = 0; i < count && !err;) {
    uint32_t start = cells[idx[i]].addr;
    uint32_t end = start + 4u;
    uint32_t len;
    k = i + 1;
    while (k < count &&
           (cells[idx[k]].addr & 0xFFFF0000u) == (start & 0xFFFF0000u) &&
           cells[idx[k]].addr >= end &&
           (cells[idx[k]].addr - end) < OG_CELL_MERGE_GAP) {
      end = cells[idx[k]].addr + 4u;
      k++;
    }
    len = end - start;
    p[np].addr = (uint8_t *)(uintptr_t)start;
    p[np].size = len;
    p[np].is_instruction = (uint8_t)(is_insn ? 1 : 0);
    p[np].keep_rom_memtype = 1;
    p[np].description = desc;
    if (len == 4u) {
      uint32_t cur = *(volatile uint32_t *)(uintptr_t)start;
      if (cur != cells[idx[i]].stock) {
        err = E_PATCH_OLD_VALUE_MISMATCH;
        break;
      }
      p[np].old_value = cells[idx[i]].stock;
      p[np].new_value = cells[idx[i]].val;
    } else {
      uint8_t *buf = malloc(2u * len);
      uint8_t *oldb, *newb;
      if (!buf) {
        err = E_PATCH_CANNOT_MALLOC;
        break;
      }
      bufs[nbuf++] = buf;
      oldb = buf;
      newb = buf + len;
      memcpy(oldb, (const void *)(uintptr_t)start, len);
      memcpy(newb, (const void *)(uintptr_t)start, len);
      for (m = i; m < k; m++) {
        uint32_t off = cells[idx[m]].addr - start;
        uint32_t cur = 0;
        memcpy(&cur, oldb + off, 4u);
        if (cur != cells[idx[m]].stock) {
          err = E_PATCH_OLD_VALUE_MISMATCH;
          break;
        }
        memcpy(newb + off, &cells[idx[m]].val, 4u);
      }
      if (err)
        break;
      p[np].old_values = oldb;
      p[np].new_values = newb;
    }
    if (out_addrs)
      out_addrs[np] = start;
    np++;
    i = k;
  }

  if (!err) {
    rc_res = mmu_reserve_pages_for_patches(p, (unsigned)np);
    if (rc_res_out)
      *rc_res_out = rc_res;
    err = apply_patches(p, (unsigned)np);
  }
  for (i = 0; i < nbuf; i++)
    free(bufs[i]);
  if (err == E_PATCH_OK && out_n)
    *out_n = np;
  return err;
}

void ogate_unpatch_addrs(const uint32_t *addrs, int n) {
  int i;
  for (i = n - 1; i >= 0; i--)
    unpatch_memory((uintptr_t)addrs[i]);
}

void ogate_apply_lit_patch(uint32_t lit_addr, uint32_t stock,
                                  uint32_t new_val, const char *desc,
                                  const char *tag, int *flag) {
  struct patch p[1];
  char b[180];
  int rc, rc_res;
  uint32_t cur = *(volatile uint32_t *)(uintptr_t)lit_addr;

  if (*flag)
    return;
  if (cur != stock) {
    snprintf(b, sizeof(b), "%s: lit @0x%08X is 0x%08X not 0x%08X\n", tag,
             (unsigned)lit_addr, (unsigned)cur, (unsigned)stock);
    ogate_log(b);
    return;
  }
  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)lit_addr;
  p[0].old_value = stock;
  p[0].new_value = new_val;
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = desc;
  rc_res = mmu_reserve_pages_for_patches(p, 1u);
  rc = apply_patches(p, 1u);
  snprintf(b, sizeof(b), "%s apply lit=0x%08X rc_res=%d rc=%d dst=0x%08X\n",
           tag, (unsigned)lit_addr, rc_res, rc,
           (unsigned)*(volatile uint32_t *)(uintptr_t)lit_addr);
  ogate_log(b);
  if (rc == E_PATCH_OK)
    *flag = 1;
}

/* og_rec_idx the state above belongs to              */

int ogate_popcount32(uint32_t v) {
  int n = 0;
  while (v) {
    v &= v - 1u;
    n++;
  }
  return n;
}

/* Reserve every ROM page enable_all touches in ONE mmu_reserve call (4-page
 * blocks, ~2.2 MB). Twenty 1-page calls cost ~3.4 MB and failed with
 * System::Memory.c:278 AllocateMemory on 4K 50p. */
void ogate_pre_reserve_mmu(int want_og) {
  static const uint32_t base_pages[8] = {
      0xE0B195DCu, /* pbidx */
      0xE05ADABCu, /* encsize + encpool B1/B2/P11 */
      0xE05CF0ACu, /* encsize2 */
      0xE017E888u, /* orcaparam + devpath lit2/3 */
      0xE074D6D8u, /* devpath lit0/1 */
      0xE09D1C08u, /* orcactrl */
      0xE07BCDE0u, /* MovieRecorder H */
      0xE1F80BACu, /* 4K size table */
  };
  static const uint32_t og_pages[14] = {
      0xE0902C80u, /* encpool M1..M4/ring */
      0xE053BBB4u, /* encpool R2 */
      0xE222996Cu, /* encpool H264/HEVC/HFR */
      0xE05E77F8u, /* encpool CVrmCalc HeightCMEReduct */
      0xE066BF48u, /* AF/face canvas */
      0xE1F64788u, /* OutImageSize + sapall + DefMk2 */
      0xE13AB68Cu, /* AE 3:2 grid */
      0xE138D608u, /* timing T0..T6 + HFR */
      0xE0615010u, /* HIVSHD 3:2 lookup */
      0xE0C0BA50u, /* MvRawPro literal */
      0xE0BE26D0u, /* SapInOut literal */
      0xE0CB40C4u, /* ObInteg literal */
      0xE0CC3138u, /* ShadingItg literal */
      0xE1F7251Cu, /* ColorCshd */
  };
  static const uint32_t slot0_pages[3] = {
      0xE0731A14u, /* dafcap literals */
      0xE0C2277Cu, /* dafmode */
      0xE1393CB4u, /* slot row6/13 -> 0 */
  };
  struct patch p[32];
  char b[96];
  int i, n = 0, rc_res;

  memset(p, 0, sizeof(p));
  for (i = 0; i < 8; i++)
    p[n++].addr = (uint8_t *)(uintptr_t)base_pages[i];
  if (og_th >= 2160)
    p[n++].addr = (uint8_t *)(uintptr_t)0xE021370Cu; /* scaler literals */
  if (want_og) {
    for (i = 0; i < 14; i++)
      p[n++].addr = (uint8_t *)(uintptr_t)og_pages[i];
    for (i = 0; i < 3; i++)
      p[n++].addr = (uint8_t *)(uintptr_t)slot0_pages[i];
    if (og_orca_disp)
      p[n++].addr = (uint8_t *)(uintptr_t)0xE09E7A88u;
    if (og_6k_step >= 2) { /* 6K MP4 writer/sender width lists (og_6k.c) */
      p[n++].addr = (uint8_t *)(uintptr_t)OG6K_MP4W_W;
      p[n++].addr = (uint8_t *)(uintptr_t)OG6K_MP4S_W;
    }
  } else if (og_lvl >= 51) {
    p[n++].addr = (uint8_t *)(uintptr_t)0xE222996Cu;
  }
  for (i = 0; i < n; i++) {
    p[i].size = 4;
    p[i].keep_rom_memtype = 1;
  }
  rc_res = mmu_reserve_pages_for_patches(p, (uint32_t)n);
  snprintf(b, sizeof(b), "enable-all: mmu pre-reserve n=%d rc_res=%d\n", n,
           rc_res);
  ogate_log(b);
}

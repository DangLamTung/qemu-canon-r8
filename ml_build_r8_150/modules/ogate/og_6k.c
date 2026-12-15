/* ogate: 6K (5952 x 2496) experiment. Opt-in, one step at a time.
 *
 *   T0 (step 1): read-only probe. Logs every word the 6K steps would change,
 *                the develop records and the 1:1 table, the size table and the
 *                memory estimate. Changes nothing.
 *   T1 (step 2): ogate 4K 24-30p, plus the MP4 writer/sender width lists accept
 *                5952 (in place of 7680, which the R8 never records). The 4K
 *                output is unchanged; the test is that 4K still records.
 *   T2 (step 3): 5952 wide at Orca, MovieRecorder, encoder size class, encoder
 *                size switch, CodecMgr ring + pools, size table, live RAM, MP4
 *                and playback. Develop still outputs 3840 wide, so the picture
 *                is expected to be wrong. The test is whether REC starts and the
 *                file header says 5952 x 2496.
 *
 * Develop 1:1 (T3) is not here: which develop field crops vertically is still
 * unknown (analysis/R8_6K_PATCH_PLAN.md, section 4).
 *
 * The step is not saved in ogate.cfg: it is 0 after every boot, so a normal 4K
 * preset never picks up 6K patches by accident. */

#include "ogate.h"

int og_tw = 3840;
int og_6k_step = 0;
int og_6k_applied = 0;
static uint32_t og_6k_paddrs[8];
static int og_6k_np;

struct og6k_site {
  uint32_t addr;  /* aligned word that holds the second halfword */
  uint32_t stock; /* that word in ROM */
  int hi;         /* 1: second halfword is the upper half of the word */
  uint32_t from;  /* immediate the stock instruction carries */
  const char *name;
};

/* T1: harmless for 4K (3840 is matched earlier in both lists). */
static const struct og6k_site og6k_t1[2] = {
    {OG6K_MP4W_W, OG6K_MP4W_W_OLD, 1, 7680u, "MP4 writer W list"},
    {OG6K_MP4S_W, OG6K_MP4S_W_OLD, 0, 7680u, "MP4 sender W list"},
};

/* T2: these replace 3840, so 4K stops matching while they are applied. */
static const struct og6k_site og6k_t2[5] = {
    {OG6K_ORCAP_W, OG6K_ORCAP_W_OLD, 1, 3840u, "OrcaParam W"},
    {OG6K_MOVREC1_W, OG6K_MOVREC1_W_OLD, 1, 3840u, "MovieRecorder #1 W"},
    {OG6K_MOVREC2_W, OG6K_MOVREC2_W_OLD, 0, 3840u, "MovieRecorder #2 W"},
    {OG6K_ENCCLS_W, OG6K_ENCCLS_W_OLD, 1, 3840u, "enc size class W"},
    {OG6K_MVP_W, OG6K_MVP_W_OLD, 1, 3840u, "playback MVP W"},
};

static uint32_t og6k_hw2(const struct og6k_site *s, uint32_t word) {
  return s->hi ? (word >> 16) : (word & 0xFFFFu);
}

/* Immediate carried by a mov.w/cmp.w second halfword, assuming i=1. */
static uint32_t og6k_imm(uint32_t hw2) {
  uint32_t imm12 = 0x800u | (((hw2 >> 12) & 7u) << 8) | (hw2 & 0xFFu);
  uint32_t rot = imm12 >> 7;
  uint32_t imm8 = 0x80u | (imm12 & 0x7Fu);
  return (imm8 >> rot) | (imm8 << (32u - rot));
}

/* Builds the new word for a site; 0 if the stock word does not carry `from`
 * (wrong address or firmware) or `to` needs i=0. */
static uint32_t og6k_word(const struct og6k_site *s, uint32_t to) {
  uint32_t hw2 = og6k_hw2(s, s->stock);
  uint32_t imm12 = ogate_modimm12(to);
  uint32_t nhw2;
  if (og6k_imm(hw2) != s->from || imm12 == 0xFFFFFFFFu || !(imm12 & 0x800u))
    return 0u;
  nhw2 = (hw2 & 0x0F00u) | (((imm12 >> 8) & 7u) << 12) | (imm12 & 0xFFu);
  return s->hi ? ((s->stock & 0xFFFFu) | (nhw2 << 16))
               : ((s->stock & 0xFFFF0000u) | nhw2);
}

static void og6k_log_site(const struct og6k_site *s, uint32_t to) {
  char b[160];
  uint32_t cur = *(volatile uint32_t *)(uintptr_t)s->addr;
  snprintf(b, sizeof(b), "  %-20s @0x%08X cur=0x%08X (#%d) stock=0x%08X new=0x%08X %s\n",
           s->name, (unsigned)s->addr, (unsigned)cur, (int)og6k_imm(og6k_hw2(s, cur)),
           (unsigned)s->stock, (unsigned)og6k_word(s, to),
           cur == s->stock ? "stock" : "CHANGED");
  ogate_log_ram(b);
}

static void og6k_log_dev_rec(uint32_t base, int r) {
  char b[200];
  uint32_t rec = base + (uint32_t)r * OG_DEV_STRIDE;
  volatile uint32_t *s = (volatile uint32_t *)(uintptr_t)(rec + 0x4E8u);
  volatile uint32_t *y = (volatile uint32_t *)(uintptr_t)(rec + 0x558u);
  snprintf(b, sizeof(b),
           "  dev rec%d @0x%08X 4E8={%d,%d,%d,%d,%d,%d} 558={%d,%d,%d,%d} 574=%d 578=%d\n",
           r, (unsigned)rec, (int)s[0], (int)s[1], (int)s[2], (int)s[3], (int)s[4],
           (int)s[5], (int)y[0], (int)y[1], (int)y[2], (int)y[3],
           (int)*(volatile uint32_t *)(uintptr_t)(rec + 0x574u),
           (int)*(volatile uint32_t *)(uintptr_t)(rec + 0x578u));
  ogate_log_ram(b);
}

void ogate_6k_probe(void *priv, int delta) {
  char b[200];
  uint32_t base = *(volatile uint32_t *)(uintptr_t)OG_DEV_LIT;
  uint32_t ring_w = og_tw > 3840 ? (uint32_t)og_tw : OG_6K_W;
  uint32_t frame = ring_w * 2560u / 5u * 8u; /* x 1.6 B/px, as 3840x2560 = 15 MiB */
  int i;

  (void)priv;
  (void)delta;
  ogate_mode_line();
  snprintf(b, sizeof(b), "6k probe: step=%d tw=%d th=%d applied=%d enc=%d tbl=%d orcac=%d\n",
           og_6k_step, og_tw, og_th, og_6k_applied, og_encsz_applied, og_tbl_applied,
           og_orcactrl_applied);
  ogate_log_ram(b);

  ogate_log_ram("6k probe: ROM sites (T1, T2)\n");
  for (i = 0; i < 2; i++)
    og6k_log_site(&og6k_t1[i], OG_6K_W);
  for (i = 0; i < 5; i++)
    og6k_log_site(&og6k_t2[i], OG_6K_W);
  snprintf(b, sizeof(b), "  CodecMgr M2 hw1 @0x%08X=0x%08X  S9 @0xE0902D60=0x%08X  M1 @0xE09030D4=0x%08X\n",
           (unsigned)OG6K_M2_HW1, (unsigned)*(volatile uint32_t *)(uintptr_t)OG6K_M2_HW1,
           (unsigned)*(volatile uint32_t *)0xE0902D60u,
           (unsigned)*(volatile uint32_t *)0xE09030D4u);
  ogate_log_ram(b);

  /* Develop: the literal points at the ROM table, or at ogate's RAM copy. */
  snprintf(b, sizeof(b), "6k probe: develop table @0x%08X (%s)\n", (unsigned)base,
           base == OG_DEV_BASE ? "ROM" : "RAM copy");
  ogate_log_ram(b);
  if (base == OG_DEV_BASE || ogate_ram_ptr_ok(base)) {
    og6k_log_dev_rec(base, 13);
    og6k_log_dev_rec(base, 19);
  }
  for (i = 0; i < 2; i++) {
    uint32_t e = OG6K_DEV11_TBL + (uint32_t)(i * 6) * OG6K_DEV11_STRIDE;
    volatile uint32_t *w = (volatile uint32_t *)(uintptr_t)e;
    snprintf(b, sizeof(b), "  1:1 entry %d @0x%08X {%d,%d,%d,%d,%d,0x%08X}\n", i * 6,
             (unsigned)e, (int)w[0], (int)w[1], (int)w[2], (int)w[3], (int)w[4],
             (unsigned)w[5]);
    ogate_log_ram(b);
  }

  for (i = 0; i < OG_TBL_COUNT; i++) {
    uint32_t rec = OG_TBL_BASE + (uint32_t)(OG_TBL_FIRST + i) * OG_TBL_STRIDE;
    snprintf(b, sizeof(b), "  size tbl rec[%d] %d x %d\n", OG_TBL_FIRST + i,
             (int)*(volatile uint32_t *)(uintptr_t)rec,
             (int)*(volatile uint32_t *)(uintptr_t)(rec + 4u));
    ogate_log_ram(b);
  }

  /* Estimates only (5952/3840 scaling of the 4K layout); the HEAP lines of a
   * diag build during REC are the measurement. */
  snprintf(b, sizeof(b),
           "6k probe: estimate ring W=%d: frame %d KiB, M1 x5 = %d KiB (6K sets 122880), "
           "e01 slot %d KiB\n",
           (int)ring_w, (int)(frame / 1024u), (int)(5u * frame / 1024u),
           (int)(ring_w * 2496u * 3u / 2u / 1024u));
  ogate_log_ram(b);
#if OGATE_DIAG
  ogate_heap_snap_menu(0, 0);
#endif
  ogate_verify(0, 0);
  ogate_log("6k probe: done\n");
  NotifyBox(3000, "6K probe -> OGATE.LOG");
}

/* Applies the ROM words of the selected step on top of ogate 4K. Called from
 * ogate_enable_all() after every other group. T2 words only when og_tw is 6K. */
void ogate_6k_apply(void) {
  struct og_ae_cell cells[7];
  char b[160];
  int i, n = 0, rc, rc_res = 0;

  if (og_6k_applied || og_6k_step < 2)
    return;
  for (i = 0; i < 2; i++) {
    cells[n].addr = og6k_t1[i].addr;
    cells[n].stock = og6k_t1[i].stock;
    cells[n].val = og6k_word(&og6k_t1[i], OG_6K_W);
    n++;
  }
  if (og_tw == (int)OG_6K_W) {
    for (i = 0; i < 5; i++) {
      cells[n].addr = og6k_t2[i].addr;
      cells[n].stock = og6k_t2[i].stock;
      cells[n].val = og6k_word(&og6k_t2[i], OG_6K_W);
      n++;
    }
  }
  for (i = 0; i < n; i++) {
    if (cells[i].val == 0u) {
      snprintf(b, sizeof(b), "6k apply: word for @0x%08X not encodable - refused\n",
               (unsigned)cells[i].addr);
      ogate_log(b);
      NotifyBox(3500, "OG 6K: encoding check failed");
      return;
    }
  }
  rc = ogate_apply_cells(cells, n, "ogate 6K width", og_6k_paddrs, &og_6k_np,
                         &rc_res, 1);
  snprintf(b, sizeof(b), "6k apply step=%d tw=%d n=%d np=%d rc_res=%d rc=%d\n", og_6k_step,
           og_tw, n, og_6k_np, rc_res, rc);
  ogate_log(b);
  if (rc == E_PATCH_OK)
    og_6k_applied = 1;
  else
    NotifyBox(3500, "OG 6K patch failed rc=0x%x", (unsigned)rc);
}

/* Undo the 6K ROM words; returns 1 if anything was reverted. */
int ogate_6k_revert(void) {
  if (!og_6k_applied)
    return 0;
  ogate_unpatch_addrs(og_6k_paddrs, og_6k_np);
  og_6k_np = 0;
  og_6k_applied = 0;
  ogate_log("revert 6k done\n");
  return 1;
}

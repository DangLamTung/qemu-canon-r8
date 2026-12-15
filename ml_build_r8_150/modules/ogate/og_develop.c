/* ogate: develop path: scaler, PostDevelop, LV window, canvas, MvRaw, DevPath. */

#include "ogate.h"

static int og_dev_apply_v(uint8_t *rec, uint32_t b0, uint32_t b1, uint32_t outH,
                          int write);
static int og_md_apply_v(uint8_t *md, uint32_t inH, uint32_t outH, int write);
static void og_dev_edit_copies(uint8_t *rec19, uint8_t *md0, uint32_t th,
                               int full_32);
static void ogate_lv_win_apply(uint32_t th);
static void ogate_postdev_refresh_ratio(uint32_t th, uint32_t inH);

/* Set when ogate_scaler_apply() really patched the inH-1 word, so revert() does
 * not depend on the CURRENT value of ogate.inh. */
int og_scaler_inh_patched;

static uint8_t *og_dev_copy;

static uint8_t *og_md_copy;

/* Self-checking 73-field vertical develop rule for PprchMvDevelop rec[19]. */
static int og_dev_apply_v(uint8_t *rec, uint32_t b0, uint32_t b1, uint32_t outH,
                          int write) {
  uint32_t inH = b0 + b1;
  uint32_t p1_0 = b0 / 8u + 4u;
  uint32_t p1_1 = (b1 + 36u) / 8u;
  uint32_t p2_0 = (p1_0 + 4u) / 2u;
  uint32_t p2_1 = (p1_1 + 4u) / 2u;
  uint32_t l3 = inH / 256u;
  uint32_t v488 = (b0 / 128u) * 16u - 1u;
  uint32_t v4E0 = p2_0 - 8u;
  uint32_t v4D0 = v4E0 & ~15u;
  uint32_t ob0 = ((2u * b0 - 1u) * outH + inH) / (2u * inH);
  uint32_t ob1 = outH - ob0;
  uint32_t v52C = inH - outH;
  uint32_t v54C = inH / outH;
  uint32_t v550 = 2u * v52C;
  int32_t P =
      (int32_t)((2u * ob0 + 1u) * inH) - (int32_t)((2u * b0 + 1u) * outH);
  int32_t den = (int32_t)(2u * outH);
  int32_t q = (P >= 0) ? (P / den) : -(((-P) + den - 1) / den);
  int32_t r = P - q * den;
  uint32_t v534 = (uint32_t)(3 + q);
  uint32_t v538 = (uint32_t)r;
  uint32_t v554 = ((1u << 27) + outH / 2u) / outH;
  uint32_t lo4fc = *(const uint32_t *)(const void *)(rec + 0x4FCu) & 0xFFFFu;
  struct {
    uint32_t off;
    uint32_t val;
  } rules[73] = {
      {0x04Cu, b0},
      {0x050u, b1},
      {0x0BCu, (uint32_t)(-(int32_t)(1502u * p1_0 + 22u))},
      {0x0C4u, (uint32_t)(-(int32_t)(1502u * p1_1 + 22u))},
      {0x0D8u, p1_0},
      {0x0E0u, p1_1},
      {0x0F8u, (uint32_t)(-(int32_t)(752u * p2_0 + 20u))},
      {0x100u, (uint32_t)(-(int32_t)(752u * p2_1 + 20u))},
      {0x114u, p2_0},
      {0x11Cu, p2_1},
      {0x134u, (uint32_t)(-(int32_t)(48u * (l3 + 1u)))},
      {0x13Cu, (uint32_t)(-(int32_t)(48u * (l3 + 1u)))},
      {0x140u, (uint32_t)(-(int32_t)(48u * (l3 + 1u)))},
      {0x150u, l3},
      {0x158u, l3},
      {0x170u, b0 + 23u},
      {0x178u, b1 + 23u},
      {0x198u, b0 + 23u},
      {0x1A0u, b1 + 23u},
      {0x1C8u, b0 + 22u},
      {0x1D8u, b1 + 24u},
      {0x1E8u, b0 + 21u},
      {0x1F0u, b1 + 21u},
      {0x208u, b0 + 21u},
      {0x210u, b1 + 21u},
      {0x238u, b0 + 21u},
      {0x248u, b1 + 21u},
      {0x258u, p1_0},
      {0x260u, p1_1},
      {0x290u, p1_0},
      {0x298u, p1_1},
      {0x2B0u, p1_0},
      {0x2B8u, p1_1},
      {0x2D0u, p1_0 * 8u + 7u},
      {0x2D8u, p1_1 * 8u + 7u},
      {0x300u, b0 + 35u},
      {0x310u, b1 + 51u},
      {0x32Cu, p1_0},
      {0x334u, p1_1},
      {0x35Cu, p1_0},
      {0x36Cu, p1_1},
      {0x37Cu, p2_0},
      {0x384u, p2_1},
      {0x39Cu, p2_0},
      {0x3A4u, p2_1},
      {0x3BCu, p2_0 * 2u + 1u},
      {0x3C4u, p2_1 * 2u + 1u},
      {0x3ECu, p1_0 + 4u},
      {0x3FCu, p1_1 + 8u},
      {0x418u, p2_0},
      {0x420u, p2_1},
      {0x448u, p2_0},
      {0x458u, p2_1},
      {0x468u, l3},
      {0x470u, l3},
      {0x488u, v488},
      {0x490u, v488},
      {0x4B8u, p2_0 + 8u},
      {0x4C8u, p2_1 + 8u},
      {0x4D0u, v4D0},
      {0x4E0u, v4E0},
      {0x4F0u, outH},
      {0x4F4u, inH},
      {0x4FCu, (ob0 << 16) | lo4fc},
      {0x500u, ob1},
      {0x52Cu, v52C},
      {0x534u, v534},
      {0x538u, v538},
      {0x54Cu, v54C},
      {0x550u, v550},
      {0x554u, v554},
      {0x560u, outH},
      {0x564u, inH},
  };
  int i;
  for (i = 0; i < 73; i++)
    if (og_cell32(rec, rules[i].off, rules[i].val, write) != 0)
      return -1 - i;
  return 0;
}

/* Self-checking 63-field vertical develop rule for PprchMvDevelopMultDirect
 * md[0]. */
static int og_md_apply_v(uint8_t *md, uint32_t inH, uint32_t outH, int write) {
  uint32_t p1 = (inH + 7u) / 8u;
  uint32_t p2 = (inH + 15u) / 16u;
  uint32_t l3 = inH / 256u;
  uint32_t v52C = ((p2 + 15u) / 16u) * 16u - 1u;
  uint32_t v554 = ((1u << 27) + outH / 2u) / outH;
  struct {
    uint32_t off;
    uint32_t val;
  } rules[63] = {
      {0x03Cu, inH},        {0x0C8u, p1},
      {0x104u, p2},         {0x140u, l3},
      {0x17Cu, p1},         {0x1B8u, p2},
      {0x1F4u, l3},         {0x214u, inH + 5u},
      {0x23Cu, inH + 5u},   {0x274u, inH + 6u},
      {0x28Cu, inH + 5u},   {0x2ACu, inH + 5u},
      {0x2E4u, inH + 5u},   {0x2FCu, p1},
      {0x334u, p1},         {0x354u, p1},
      {0x374u, inH + 9u},   {0x3ACu, inH + 19u},
      {0x3D0u, p1},         {0x408u, p1},
      {0x420u, p2},         {0x440u, p2},
      {0x460u, p1 + 1u},    {0x498u, p1 + 4u},
      {0x4BCu, p2},         {0x4F4u, p2},
      {0x50Cu, l3},         {0x52Cu, v52C},
      {0x564u, p2 + 8u},    {0x598u, inH + 5u},
      {0x5C0u, inH + 5u},   {0x5F8u, inH + 6u},
      {0x610u, inH + 5u},   {0x630u, inH + 5u},
      {0x668u, inH + 5u},   {0x680u, p1},
      {0x6B8u, p1},         {0x6D8u, p1},
      {0x6F8u, inH + 9u},   {0x730u, inH + 19u},
      {0x754u, p1},         {0x78Cu, p1},
      {0x7A4u, p2},         {0x7C4u, p2},
      {0x7E4u, p1 + 1u},    {0x81Cu, p1 + 4u},
      {0x840u, p2},         {0x878u, p2},
      {0x890u, l3},         {0x8B0u, v52C},
      {0x8E8u, p2 + 12u},   {0x910u, outH},
      {0x914u, inH},        {0x920u, outH},
      {0x958u, inH - outH}, {0x970u, 2u * (inH - outH)},
      {0x974u, v554},       {0x980u, outH},
      {0x9B8u, inH - outH}, {0x9D0u, 2u * (inH - outH)},
      {0x9D4u, v554},       {0x9E0u, outH},
      {0x9E4u, inH},
  };
  int i;
  for (i = 0; i < 63; i++)
    if (og_cell32(md, rules[i].off, rules[i].val, write) != 0)
      return -1 - i;
  return 0;
}

static void og_dev_edit_copies(uint8_t *rec19, uint8_t *md0, uint32_t th,
                               int full_32) {
  if (full_32) {
    /* Also update rec[20] (Digital IS Standard: 4264x2400 -> 4264x2844, 0 ROM
     * slots). */
    uint8_t *rec20 = rec19 + OG_DEV_STRIDE;
    uint32_t dis_h = ((th * 10u + 4u) / 9u) & ~1u;
    og_dev_apply_v(rec19, 2176u, 1824u, th, 1);
    *(uint32_t *)(void *)(rec20 + 0x528u) = 0u;
    og_dev_apply_v(rec20, 2176u, 1824u, dis_h, 1);
    og_md_apply_v(md0, 4000u, th, 1);
  } else {
    og_dev_apply_v(rec19, 1840u, 1534u, th, 1);
    og_md_apply_v(md0, 3374u, th, 1);
  }
}

void ogate_scaler_apply(void *priv, int delta) {
  struct patch p[2];
  char b[220];
  int rc, rc_res, rc_dev, rc_md;
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  uint32_t target_inh = 3374u;
  int full_32 = 0, patch_inh = 0;
  uint8_t *rec19, *md0;
  uint32_t dev_dst, md_lit_dst;

  (void)priv;
  (void)delta;
  if (og_scaler_applied) {
    NotifyBox(2500, "OG: scaler already patched");
    return;
  }
  ogate_mode_line();
  if (th >= 2160u && og_inh != 0) {
    target_inh = 4000u;
    full_32 = 1;
    patch_inh = 1;
  }

  if (*(volatile uint32_t *)(uintptr_t)OG_DEV_LIT != OG_DEV_BASE ||
      *(volatile uint32_t *)(uintptr_t)OG_MD_LIT != OG_MD_LIT_STOCK) {
    ogate_log("scaler: literal @0xE021370C/38A8 not stock\n");
    NotifyBox(3000, "OG scaler: literal mismatch");
    return;
  }

  if (!og_dev_copy)
    og_dev_copy = malloc(OG_DEV_SIZE);
  if (!og_md_copy)
    og_md_copy = malloc(OG_MD_SIZE);
  if (!og_dev_copy || !og_md_copy) {
    ogate_log("scaler: malloc failed\n");
    NotifyBox(3000, "OG scaler: malloc failed");
    return;
  }
  memcpy(og_dev_copy, (const void *)(uintptr_t)OG_DEV_BASE, OG_DEV_SIZE);
  memcpy(og_md_copy, (const void *)(uintptr_t)OG_MD_COPY_BASE, OG_MD_SIZE);

  rec19 = og_dev_copy + OG_DEV_REC_IDX * OG_DEV_STRIDE;
  md0 = og_md_copy + OG_MD_REC0_OFF;
  rc_dev = og_dev_apply_v(rec19, 1840u, 1534u, 2160u, 0);
  rc_md = og_md_apply_v(md0, 3374u, 2160u, 0);
  if (rc_dev != 0 || rc_md != 0) {
    snprintf(b, sizeof(b), "scaler: stock rule mismatch dev=%d md=%d\n", rc_dev,
             rc_md);
    ogate_log(b);
    NotifyBox(3000, "OG scaler: rule mismatch");
    return;
  }

  og_dev_edit_copies(rec19, md0, th, full_32);
  dev_dst = (uint32_t)(uintptr_t)og_dev_copy;
  md_lit_dst = (uint32_t)(uintptr_t)(og_md_copy + OG_MD_LIT_OFF);
  ogate_clean_ram_range(dev_dst, OG_DEV_SIZE);
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_md_copy, OG_MD_SIZE);

  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)OG_DEV_LIT;
  p[0].old_value = OG_DEV_BASE;
  p[0].new_value = dev_dst;
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate PprchMvDevelop table";

  p[1].addr = (uint8_t *)(uintptr_t)OG_MD_LIT;
  p[1].old_value = OG_MD_LIT_STOCK;
  p[1].new_value = md_lit_dst;
  p[1].size = 4;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate PprchMvDevelopMultDirect table";

  rc_res = mmu_reserve_pages_for_patches(p, 2u);
  rc = apply_patches(p, 2u);
  snprintf(b, sizeof(b),
           "scaler apply dev=0x%08X md=0x%08X th=%d inh=%d full32=%d rc_res=%d "
           "rc=%d\n",
           (unsigned)dev_dst, (unsigned)md_lit_dst, (int)th, (int)target_inh,
           full_32, rc_res, rc);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_scaler_applied = 1;
    og_scaler_inh_patched = patch_inh;
    NotifyBox(3500, "OG MvDev: %d -> %d (2 slots)", (int)target_inh, (int)th);
  } else {
    NotifyBox(3500, "OG scaler failed rc=0x%x", (unsigned)rc);
  }
}

/* Upgrade MvDevelop + MultDirect RAM copies to full 3:2 (4000 rows, b0=2176,
 * b1=1824) when Sensor 3:2 activates after Open Gate stage 1 (uses 0 extra
 * patch slots). */
void ogate_scaler_upgrade_inh(void) {
  char b[160];
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  uint8_t *rec19, *md0;

  if (!og_scaler_applied || og_scaler_inh_patched || th < 2160u)
    return;
  if (!og_dev_copy || !og_md_copy)
    return;
  rec19 = og_dev_copy + OG_DEV_REC_IDX * OG_DEV_STRIDE;
  md0 = og_md_copy + OG_MD_REC0_OFF;
  memcpy(
      rec19,
      (const void *)(uintptr_t)(OG_DEV_BASE + OG_DEV_REC_IDX * OG_DEV_STRIDE),
      OG_DEV_STRIDE);
  memcpy(md0, (const void *)(uintptr_t)(OG_MD_COPY_BASE + OG_MD_REC0_OFF),
         0x9FCu);
  og_dev_edit_copies(rec19, md0, th, 1);
  ogate_clean_ram_range((uint32_t)(uintptr_t)rec19, OG_DEV_STRIDE);
  ogate_clean_ram_range((uint32_t)(uintptr_t)md0, 0x9FCu);
  og_scaler_inh_patched = 1;
  ogate_postdev_refresh_ratio(th, 4000u);
  snprintf(b, sizeof(b),
           "scaler upgrade 3:2 RAM b=(2176,1824) inH=4000 outH=%d\n", (int)th);
  ogate_log(b);
}

static uint8_t *og_post_copy;

static uint8_t *og_crop_copy;

static uint8_t *og_mvraw_copy;

static uint8_t *og_devpath_copy;

/* Patch #17 (V4.4, R6 og_canvas_words 1:1 port - 1 merged ROM slot):
 * R6 header: Canon puts AF area / AF frame / face+eye frames in FaceYuv
 * coordinates and maps them onto a canvas that is (3H/2, H) when 3H > 2W,
 * else a HARD-CODED 640x426 - so a 640x360 movie FaceYuv is squeezed into the
 * middle 360 of 426 and faces were drawn up to 15 px low. R6's else branch
 * makes the canvas (W, W - H/2 - 1): 640x360 -> 640x459.
 *
 * R8 stock else branch @ 0xE066BF4A (module = the E066Bxxx FaceYuv/DAF
 * cluster): e066bf4a  mov.w r1,#640       (0x7120F44F) e066bf4e  strh
 * r1,[r0,#0] e066bf50  mov.w r1,#426       (0x71D5F44F) e066bf54  strh
 * r1,[r0,#2] R8 patch (verified by objdump simulation, identical semantics to
 * R6): e066bf48  b.n + ; strh r2,[r0]        strh r2,[r0] e066bf4c  sub.w
 * r1,r2,r1,lsr #1       H = W - H/2 e066bf50  subs r1,#1 ; nop            ...
 * -
 * 1 */
static const struct og_ae_cell og_r8_canvas_cells[3] = {
    {0xE066BF48u, 0xF44FE004u,
     0x8002E004u}, /* strh r2,[r0]  (canvas W = frame W) */
    {0xE066BF4Cu, 0x80017120u,
     0x0151EBA2u}, /* sub.w r1,r2,r1,lsr #1 = W - H/2 */
    {0xE066BF50u, 0x71D5F44Fu, 0xBF003901u}, /* subs r1,#1 ; nop */
};

uint32_t og_canvas_paddrs[3];

int og_canvas_np;

void ogate_canvas_apply(void *priv, int delta) {
  char b[170];
  int rc, rc_res = 0;

  (void)priv;
  (void)delta;
  if (og_canvas_applied) {
    NotifyBox(2500, "OG: canvas already patched");
    return;
  }
  rc = ogate_apply_cells(og_r8_canvas_cells, 3, "ogate AF/face canvas",
                         og_canvas_paddrs, &og_canvas_np, &rc_res, 1);
  snprintf(b, sizeof(b),
           "canvas apply n=3 (%d slots) rc_res=%d rc=%d w0=0x%08X\n",
           og_canvas_np, rc_res, rc,
           (unsigned)*(volatile uint32_t *)(uintptr_t)0xE066BF48u);
  ogate_log(b);
  if (rc == E_PATCH_OK) {
    og_canvas_applied = 1;
    NotifyBox(3000, "OG canvas: W x (W-H/2-1)");
  }
}

const uint32_t og_post_slots[OG_POST_SLOTS_N] = {
    0x0003D1C4u, 0x0003D1C8u, 0x0003D1CCu, 0x0003D1D4u, 0x0003D1D8u};

const uint32_t og_post_stock[OG_POST_SLOTS_N] = {
    0xE22636C4u, 0xE22637D4u, 0xE22638E4u, 0xE22656A4u, 0xE22657B4u};

static const uint32_t og_crop_stock[2] = {0xE2262FE4u, 0xE2263444u};

/* 12-byte PostDev offset table ({zoom, (y_off<<16)|x_off, 0}) for centered
 * widescreen crop (th < 2160: XPan 1424, Scope 1608, Univisium 1920, DCI
 * 2024).
 */
static uint32_t og_post_ofs[3] __attribute__((aligned(32)));

static const struct og_lv_win_row og_lv_win_rows[3] = {
    {0x00022B84u, 900u, 600u, 0u, 506u, 47u},
    {0x00022D64u, 1024u, 682u, 0u, 576u, 53u},
    {0x00022F44u, 900u, 600u, 84u, 506u, 131u},
};

static int og_lv_win_applied;

static void ogate_lv_win_apply(uint32_t th) {
  int i;
  char b[160];
  if (!og_lvfull || og_lv_win_applied || th <= 2160u)
    return;
  for (i = 0; i < 3; i++) {
    uint32_t a = og_lv_win_rows[i].addr;
    if (*(volatile uint32_t *)(uintptr_t)(a + 0x14u) !=
            og_lv_win_rows[i].stk_h ||
        *(volatile uint32_t *)(uintptr_t)(a + 0x1Cu) !=
            og_lv_win_rows[i].stk_h ||
        *(volatile uint32_t *)(uintptr_t)(a + 0x2Cu) !=
            og_lv_win_rows[i].stk_y) {
      snprintf(b, sizeof(b), "lv_win: row[%d]@0x%08X not stock - skipped\n", i,
               (unsigned)a);
      ogate_log(b);
      return;
    }
  }
  for (i = 0; i < 3; i++) {
    uint32_t a = og_lv_win_rows[i].addr;
    uint32_t h =
        (((uint32_t)og_lv_win_rows[i].win_w * th + 1920u) / 3840u) & ~1u;
    uint32_t y;
    if (h > og_lv_win_rows[i].area_h)
      h = og_lv_win_rows[i].area_h;
    if (h < 120u)
      h = 120u;
    y = (uint32_t)og_lv_win_rows[i].y_pad +
        ((uint32_t)og_lv_win_rows[i].area_h - h) / 2u;
    *(volatile uint32_t *)(uintptr_t)(a + 0x14u) = h;
    *(volatile uint32_t *)(uintptr_t)(a + 0x1Cu) = h;
    *(volatile uint32_t *)(uintptr_t)(a + 0x2Cu) = y;
  }
  ogate_clean_ram_range(0x00022B80u, 0x420u);
  og_lv_win_applied = 1;
  snprintf(b, sizeof(b),
           "lv_win apply OK: th=%d LCD=%dx%d y=%d EVF1=%dx%d y=%d (0 ROM)\n",
           (int)th, 900, (int)*(volatile uint32_t *)(uintptr_t)0x00022B98u,
           (int)*(volatile uint32_t *)(uintptr_t)0x00022BB0u, 1024,
           (int)*(volatile uint32_t *)(uintptr_t)0x00022D78u,
           (int)*(volatile uint32_t *)(uintptr_t)0x00022D90u);
  ogate_log(b);
}

void ogate_lv_win_revert(void) {
  int i;
  if (!og_lv_win_applied)
    return;
  for (i = 0; i < 3; i++) {
    uint32_t a = og_lv_win_rows[i].addr;
    *(volatile uint32_t *)(uintptr_t)(a + 0x14u) = og_lv_win_rows[i].stk_h;
    *(volatile uint32_t *)(uintptr_t)(a + 0x1Cu) = og_lv_win_rows[i].stk_h;
    *(volatile uint32_t *)(uintptr_t)(a + 0x2Cu) = og_lv_win_rows[i].stk_y;
  }
  ogate_clean_ram_range(0x00022B80u, 0x420u);
  og_lv_win_applied = 0;
}

static void ogate_postdev_refresh_ratio(uint32_t th, uint32_t inH) {
  uint32_t g, dis_h = ((th * 10u + 4u) / 9u) & ~1u, g5;
  int i;
  if (!og_postdev_applied || !og_post_copy)
    return;
  g = ogate_gcd(th, inH);
  g5 = ogate_gcd(dis_h, inH);
  for (i = 0; i < OG_POST_SLOTS_N; i++) {
    uint8_t *post = og_post_copy + (uint32_t)i * OG_POST_REC_LEN;
    if (i == 4) {
      *(uint32_t *)(void *)(post + 0xC8u) = dis_h / g5;
      *(uint32_t *)(void *)(post + 0xD0u) = inH / g5;
    } else {
      *(uint32_t *)(void *)(post + 0xC8u) = th / g;
      *(uint32_t *)(void *)(post + 0xD0u) = inH / g;
    }
  }
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_post_copy,
                        (uint32_t)OG_POST_SLOTS_N * OG_POST_REC_LEN);
}

void ogate_postdev_apply(void *priv, int delta) {
  char b[200];
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  uint32_t dis_h = ((th * 10u + 4u) / 9u) & ~1u;
  uint32_t inH = 3374u;
  uint32_t g, g5;
  int i;

  (void)priv;
  (void)delta;
  if (og_postdev_applied)
    return;
  if (th >= 2160u && (og_inh != 0 || og_sblob_applied))
    inH = 4000u;

  for (i = 0; i < OG_POST_SLOTS_N; i++) {
    uint32_t cur = *(volatile uint32_t *)(uintptr_t)og_post_slots[i];
    const uint8_t *rom = (const uint8_t *)(uintptr_t)og_post_stock[i];
    int cidx = (i >= 3) ? 1 : 0;
    uint32_t exp_h = (i == 4) ? 2400u : 2160u;
    uint32_t exp_f4 = (i == 4) ? 0x095F10A7u : 0x086F0EFFu;
    uint32_t exp_104 = (i == 4) ? 0x00000000u : 0x086F0EFFu;
    if (cur != og_post_stock[i] ||
        *(const uint32_t *)(const void *)(rom + 0x34u) != 1080u ||
        *(const uint32_t *)(const void *)(rom + 0x3Cu) != 1080u ||
        *(const uint32_t *)(const void *)(rom + 0x58u) != exp_h ||
        *(const uint32_t *)(const void *)(rom + 0x68u) != (exp_h - 1u) ||
        *(const uint32_t *)(const void *)(rom + 0xB0u) != og_crop_stock[cidx] ||
        *(const uint32_t *)(const void *)(rom + 0xF4u) != exp_f4 ||
        *(const uint32_t *)(const void *)(rom + 0x104u) != exp_104) {
      snprintf(b, sizeof(b), "postdev: slot[%d]=0x%08X stock mismatch\n", i,
               (unsigned)cur);
      ogate_log(b);
      return;
    }
  }

  if (!og_post_copy)
    og_post_copy = malloc((uint32_t)OG_POST_SLOTS_N * OG_POST_REC_LEN);
  if (!og_crop_copy)
    og_crop_copy = malloc(2u * OG_CROP_LEN);
  if (!og_post_copy || !og_crop_copy) {
    ogate_log("postdev: malloc failed\n");
    return;
  }

  for (i = 0; i < 2; i++) {
    uint8_t *crop = og_crop_copy + (uint32_t)i * OG_CROP_LEN;
    memcpy(crop, (const void *)(uintptr_t)og_crop_stock[i], OG_CROP_LEN);
    if (th > 2160u)
      *(uint32_t *)(void *)(crop + 0x04u) = (th - 2160u) / 2u;
  }
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_crop_copy, 2u * OG_CROP_LEN);

  if (th < 2160u) {
    og_post_ofs[0] =
        0x00010000u; /* 1.0x zoom, pure 1:1 centered vertical crop */
    og_post_ofs[1] = (((2160u - th) / 2u) << 16);
    og_post_ofs[2] = 0u;
    ogate_clean_ram_range((uint32_t)(uintptr_t)og_post_ofs,
                          sizeof(og_post_ofs));
  }

  g = ogate_gcd(th, inH);
  g5 = ogate_gcd(dis_h, inH);
  for (i = 0; i < OG_POST_SLOTS_N; i++) {
    uint8_t *post = og_post_copy + (uint32_t)i * OG_POST_REC_LEN;
    int cidx = (i >= 3) ? 1 : 0;
    memcpy(post, (const void *)(uintptr_t)og_post_stock[i], OG_POST_REC_LEN);
    *(uint32_t *)(void *)(post + 0x34u) = th / 2u;
    *(uint32_t *)(void *)(post + 0x3Cu) = th / 2u;
    if (i == 4) {
      if (th > 2160u) {
        *(uint32_t *)(void *)(post + 0x58u) = dis_h;
        *(uint32_t *)(void *)(post + 0x68u) = dis_h - 1u;
        *(uint32_t *)(void *)(post + 0xC8u) = dis_h / g5;
        *(uint32_t *)(void *)(post + 0xD0u) = inH / g5;
        *(uint32_t *)(void *)(post + 0xF4u) = ((dis_h - 1u) << 16) | 4263u;
      }
    } else if (th > 2160u) {
      *(uint32_t *)(void *)(post + 0x58u) = th;
      *(uint32_t *)(void *)(post + 0x68u) = th - 1u;
      *(uint32_t *)(void *)(post + 0xC8u) = th / g;
      *(uint32_t *)(void *)(post + 0xD0u) = inH / g;
      *(uint32_t *)(void *)(post + 0xF4u) = ((th - 1u) << 16) | 3839u;
      *(uint32_t *)(void *)(post + 0x104u) = ((th - 1u) << 16) | 3839u;
    } else if (th < 2160u) {
      /* Disable direct passthrough (+0x10/+0xE4/+0x100 = 0, +0xF8 =
       * 0x08010001 matching Canon p5 Digital IS crop) so +0xB4/+0xB8
       * center-crops th rows.
       */
      *(uint32_t *)(void *)(post + 0x10u) = 0u;
      *(uint32_t *)(void *)(post + 0xE4u) = 0u;
      *(uint32_t *)(void *)(post + 0xF8u) = 0x08010001u;
      *(uint32_t *)(void *)(post + 0x100u) = 0u;
      *(uint32_t *)(void *)(post + 0xB4u) = (uint32_t)(uintptr_t)og_post_ofs;
      *(uint32_t *)(void *)(post + 0xB8u) = (uint32_t)(uintptr_t)og_post_ofs;
    }
    *(uint32_t *)(void *)(post + 0xB0u) =
        (uint32_t)(uintptr_t)(og_crop_copy + (uint32_t)cidx * OG_CROP_LEN);
  }
  ogate_clean_ram_range((uint32_t)(uintptr_t)og_post_copy,
                        (uint32_t)OG_POST_SLOTS_N * OG_POST_REC_LEN);

  for (i = 0; i < OG_POST_SLOTS_N; i++) {
    *(volatile uint32_t *)(uintptr_t)og_post_slots[i] =
        (uint32_t)(uintptr_t)(og_post_copy + (uint32_t)i * OG_POST_REC_LEN);
    ogate_clean_ram_u32(og_post_slots[i]);
  }
  og_postdev_applied = 1;
  ogate_lv_win_apply(th);
  snprintf(b, sizeof(b),
           "postdev apply OK: th=%d dis=%d inH=%d ratio=%d:%d crop_y=%d "
           "ofs_y=%d (5 slots, 0 ROM)\n",
           (int)th, (int)dis_h, (int)inH, (int)(th / g), (int)(inH / g),
           (int)*(uint32_t *)(void *)(og_crop_copy + 0x04u),
           (th < 2160u) ? (int)((2160u - th) / 2u) : 0);
  ogate_log(b);
}

void ogate_mvraw_apply(void *priv, int delta) {
  static const uint32_t recs[3] = {0xE2243C8Cu, 0xE2243F98u, 0xE224409Cu};
  static const uint32_t stg2_recs[2] = {0xE2243C8Cu, 0xE224409Cu};
  static const uint32_t side_recs[2] = {0xE22452E4u, 0xE22453F8u};
  static const struct og_cmos_cell edits[11] = {
      {0x20u, 3496u, 4120u}, {0x3Cu, 102u, 98u},    {0x44u, 3388u, 4020u},
      {0x4Cu, 1796u, 2108u}, {0x5Cu, 3496u, 4120u}, {0x68u, 102u, 98u},
      {0x70u, 3388u, 4020u}, {0x80u, 3388u, 4020u}, {0x88u, 1694u, 2010u},
      {0xA0u, 3387u, 4019u}, {0xB0u, 3388u, 4020u},
  };
  static const struct og_cmos_cell stg2_edits[11] = {
      {0xB8u, 1u, 0u},
      {0xC0u, 3384u, 4020u},
      {0xC8u, 2u, 1u},
      {0xD0u, 2u, 1u},
      {0xD8u, 0x00020003u, 0x00010003u},
      {0xDCu, 0x00030004u, 0x00030002u},
      {0xE0u, 1u, 3u},
      {0xE4u, 4016u, 2008u},
      {0xE8u, 2256u, 1340u},
      {0xF4u, 4016u, 2008u},
      {0xF8u, 2256u, 1340u},
  };
  static const struct og_cmos_cell sub2_edits[11] = {
      {0x1Cu, 4015u, 2007u},
      {0x20u, 2255u, 1339u},
      {0x28u, 0u, 2u},
      {0x2Cu, 4016u, 2008u},
      {0x30u, 2256u, 1336u},
      {0x44u, 2007u, 1003u},
      {0x48u, 1127u, 667u},
      {0x54u, 2008u, 1004u},
      {0x58u, 1128u, 668u},
      {0x5Cu, 0x020F0202u, 0x010F0101u},
      {0x60u, 0x0A010201u, 0x00010101u},
  };
  char b[180];
  uint32_t base_dst, o;
  int r, e;

  (void)priv;
  (void)delta;
  if (og_mvraw_applied)
    return;
  if (!og_mvraw_copy)
    og_mvraw_copy = malloc(OG_MVRAW_LEN);
  if (!og_mvraw_copy) {
    ogate_log("mvraw: malloc failed\n");
    return;
  }

  base_dst = (uint32_t)(uintptr_t)og_mvraw_copy;
  memcpy(og_mvraw_copy, (const void *)(uintptr_t)OG_MVRAW_LO, OG_MVRAW_LEN);
  for (o = 0; o < OG_MVRAW_LEN; o += 4u) {
    uint32_t *w = (uint32_t *)(void *)(og_mvraw_copy + o);
    if (*w >= OG_MVRAW_LO && *w < OG_MVRAW_HI)
      *w = (*w - OG_MVRAW_LO) + base_dst;
  }

  for (r = 0; r < 3; r++) {
    for (e = 0; e < 11; e++) {
      uint32_t *w =
          (uint32_t *)(void *)(og_mvraw_copy +
                               (recs[r] + edits[e].off - OG_MVRAW_LO));
      if (*w != edits[e].stock) {
        snprintf(b, sizeof(b), "mvraw: rec[%d]+0x%02X is %d not %d\n", r,
                 (unsigned)edits[e].off, (int)*w, (int)edits[e].stock);
        ogate_log(b);
        return;
      }
      *w = edits[e].val;
    }
  }
  for (r = 0; r < 2; r++) {
    for (e = 0; e < 11; e++) {
      uint32_t *w = (uint32_t *)(void *)(og_mvraw_copy +
                                         (stg2_recs[r] + stg2_edits[e].off -
                                          OG_MVRAW_LO));
      if (*w != stg2_edits[e].stock) {
        snprintf(b, sizeof(b), "mvraw: stg2[%d]+0x%02X is %d not %d\n", r,
                 (unsigned)stg2_edits[e].off, (int)*w,
                 (int)stg2_edits[e].stock);
        ogate_log(b);
        return;
      }
      *w = stg2_edits[e].val;
    }
  }
  for (e = 0; e < 11; e++) {
    uint32_t *w =
        (uint32_t *)(void *)(og_mvraw_copy +
                             (0xE2245A70u + sub2_edits[e].off - OG_MVRAW_LO));
    if (*w != sub2_edits[e].stock) {
      snprintf(b, sizeof(b), "mvraw: sub2+0x%02X is %d not %d\n",
               (unsigned)sub2_edits[e].off, (int)*w, (int)sub2_edits[e].stock);
      ogate_log(b);
      return;
    }
    *w = sub2_edits[e].val;
  }
  for (r = 0; r < 2; r++) {
    uint32_t *w =
        (uint32_t *)(void *)(og_mvraw_copy + (side_recs[r] - OG_MVRAW_LO));
    if (w[0x10u / 4u] != 7u || w[0x14u / 4u] != 6016u ||
        w[0x18u / 4u] != 3374u) {
      snprintf(b, sizeof(b), "mvraw: side[%d] mismatch y=%d %dx%d\n", r,
               (int)w[4], (int)w[5], (int)w[6]);
      ogate_log(b);
      return;
    }
    w[0x10u / 4u] = 323u;
  }

  ogate_clean_ram_range(base_dst, OG_MVRAW_LEN);
  ogate_apply_lit_patch(OG_MVRAW_LIT, OG_MVRAW_LO, base_dst,
                        "ogate MvRawPro 3:2 table", "mvraw", &og_mvraw_applied);
}

void ogate_devpath_apply(void *priv, int delta) {
  struct patch p[4];
  char b[200];
  uint32_t i, hits = 0, base_dst;
  uint32_t th = (uint32_t)(og_th >= 480 && og_th <= 4320 ? og_th : 2560);
  uint32_t th_al = (th + 63u) & ~63u;
  int rc, rc_res;

  (void)priv;
  (void)delta;
  if (og_devpath_applied)
    return;
  if (!og_devpath_copy)
    og_devpath_copy = malloc(OG_DEVPATH_LEN);
  if (!og_devpath_copy) {
    ogate_log("devpath: malloc failed\n");
    return;
  }

  if (*(volatile uint32_t *)(uintptr_t)OG_DEVPATH_LIT0 != OG_DEVPATH_BASE ||
      *(volatile uint32_t *)(uintptr_t)OG_DEVPATH_LIT1 != OG_DEVPATH_BASE ||
      *(volatile uint32_t *)(uintptr_t)OG_DEVPATH_LIT2 !=
          OG_DEVPATH_PROD_BASE ||
      *(volatile uint32_t *)(uintptr_t)OG_DEVPATH_LIT3 !=
          OG_DEVPATH_PROD_BASE) {
    ogate_log("devpath: ROM literals not stock\n");
    return;
  }

  base_dst = (uint32_t)(uintptr_t)og_devpath_copy;
  memcpy(og_devpath_copy, (const void *)(uintptr_t)OG_DEVPATH_BASE,
         OG_DEVPATH_LEN);
  for (i = 0; i < OG_DEVPATH_CNT; i++) {
    uint32_t *r = (uint32_t *)(void *)(og_devpath_copy + i * OG_DEVPATH_STRIDE);
    if (r[0x68u / 4u] == 3840u && r[0x6Cu / 4u] == 2160u &&
        r[0x74u / 4u] == 3840u && r[0x78u / 4u] == 2160u &&
        r[0x130u / 4u] == 0x0138A980u) {
      r[0x6Cu / 4u] = th;
      r[0x78u / 4u] = th;
      if (th > 2160u) {
        if (r[0x10u / 4u] < th_al)
          r[0x10u / 4u] = th_al;
        if (r[0x98u / 4u] == 2176u)
          r[0x98u / 4u] = th_al;
        r[0x130u / 4u] = 6048u * 4020u;
        if (r[0x170u / 4u] == 0x00CC0000u)
          r[0x170u / 4u] = 6144u * th_al;
      }
      hits++;
    }
  }
  if (hits != 6u) {
    snprintf(b, sizeof(b), "devpath: expected 6 hits, got %d\n", (int)hits);
    ogate_log(b);
    return;
  }
  ogate_clean_ram_range(base_dst, OG_DEVPATH_LEN);

  memset(p, 0, sizeof(p));
  p[0].addr = (uint8_t *)(uintptr_t)OG_DEVPATH_LIT0;
  p[0].old_value = OG_DEVPATH_BASE;
  p[0].new_value = base_dst;
  p[0].size = 4;
  p[0].keep_rom_memtype = 1;
  p[0].description = "ogate DevPathParam lit0";

  p[1].addr = (uint8_t *)(uintptr_t)OG_DEVPATH_LIT1;
  p[1].old_value = OG_DEVPATH_BASE;
  p[1].new_value = base_dst;
  p[1].size = 4;
  p[1].keep_rom_memtype = 1;
  p[1].description = "ogate DevPathParam lit1";

  p[2].addr = (uint8_t *)(uintptr_t)OG_DEVPATH_LIT2;
  p[2].old_value = OG_DEVPATH_PROD_BASE;
  p[2].new_value = base_dst;
  p[2].size = 4;
  p[2].keep_rom_memtype = 1;
  p[2].description = "ogate DevPathProductParam lit2";

  p[3].addr = (uint8_t *)(uintptr_t)OG_DEVPATH_LIT3;
  p[3].old_value = OG_DEVPATH_PROD_BASE;
  p[3].new_value = base_dst;
  p[3].size = 4;
  p[3].keep_rom_memtype = 1;
  p[3].description = "ogate DevPathProductParam lit3";

  rc_res = mmu_reserve_pages_for_patches(p, 4u);
  rc = apply_patches(p, 4u);
  snprintf(b, sizeof(b), "devpath apply n=4 th=%d dst=0x%08X rc_res=%d rc=%d\n",
           (int)th, (unsigned)base_dst, rc_res, rc);
  ogate_log(b);
  if (rc == E_PATCH_OK)
    og_devpath_applied = 1;
}

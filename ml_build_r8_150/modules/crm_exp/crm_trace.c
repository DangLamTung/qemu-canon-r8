/** Checkpoint logger for CRM recording on the EOS R8 1.5.0.
 *
 * Canon's DebugMsg (0xE086A8D8) stores a message only if its level reaches the threshold of
 * its class, 3 by default. The hand-overs between LiveView, recorder and encoder are logged at
 * level 1 and 2, so they never showed up. This logger lowers the threshold of the four classes
 * involved and copies the raw 80-byte entries, which also hold the argument values
 * (0xE011FEB4). Decode them with analysis/rom_emulation/crm_ring_decode.py.
 *
 * The camera can freeze for good after REC. Then the LCD is the only output that is left, so the
 * result is drawn at a few fixed times during the trace, see logger_task(). Nothing is written to
 * the card until the trace is over.
 */

#include <dryos.h>
#include <bmp.h>
#include <config.h>
#include <fio-ml.h>
#include <mem.h>
#include <menu.h>
#include <patch.h>
#include <property.h>
#include <propvalues.h>
#include <raw.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <timer.h>

#ifndef CONFIG_DIGIC_X
#define CONFIG_DIGIC_X      /* not passed to modules, needed by ibus.h */
#endif
#include "ibus.h"
#include "crm_trace.h"

extern int mmu_reserve_pages_for_patches(const struct patch *patches, uint32_t count);
extern const char *get_assert_msg(void);
extern void dcache_clean_multicore(uint32_t addr, uint32_t size);
extern void refresh_yuv_from_rgb(void);

static int boot_run;

#define RD32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define RD8(a)  (*(volatile uint8_t  *)(uintptr_t)(a))

static int ram_ok(uint32_t p)
{
    return p >= 0x1000 && p < 0x40000000 && !(p & 3);
}

/* 0 for a bad base pointer, so that chains of pointers are safe to follow */
static uint32_t field(uint32_t base, uint32_t offset)
{
    return ram_ok(base) ? RD32(base + offset) : 0;
}

/* ---- patches P1-P4 ------------------------------------------------------- */

#define RUN_BIT(r) (1 << (r))

static const struct
{
    uint32_t addr, stock, value;
    uint8_t runs, code;
    const char *name;
} run_patches[] = {
    { 0xE05E2B08, 0x462A2061, 0x462A20E3,
      RUN_BIT(CRM_RUN_ENCODER) | RUN_BIT(CRM_RUN_ALL) | RUN_BIT(CRM_RUN_ALONE), 1, "crm: P1 encoder memory 97 -> 227" },
    { 0xE05B0520, 0xF8D52012, 0xF8D52010,
      RUN_BIT(CRM_RUN_ENCODER) | RUN_BIT(CRM_RUN_ALL), 1, "crm: P2 codec 18 -> 16" },
    { 0xE05B05A8, 0xF44FBD70, 0xF240BD70,
      RUN_BIT(CRM_RUN_ENCODER) | RUN_BIT(CRM_RUN_ALL), 1, "crm: P3 900 -> 287 Mbps (1/2)" },
    { 0xE05B05AC, 0xE7FA7161, 0xE7FA111F,
      RUN_BIT(CRM_RUN_ENCODER) | RUN_BIT(CRM_RUN_ALL), 1, "crm: P3 900 -> 287 Mbps (2/2)" },
    { 0xE05B081C, 0x29032006, 0x2903200C,
      RUN_BIT(CRM_RUN_SLOTS) | RUN_BIT(CRM_RUN_ALL), 1, "crm: P4 6 -> 12 Bayer slots" },
    { 0xE05B0C38, 0x016D4DE0, 0x00B6A6F0,
      RUN_BIT(CRM_RUN_SLOTS) | RUN_BIT(CRM_RUN_ALL), 0, "crm: P4 Bayer slot size" },
};

static uint32_t patched[COUNT(run_patches)];
static int patch_count;
static char patch_note[48] = "none";

int crm_trace_boot_run(void)
{
    return boot_run;
}

int crm_trace_boot(void)
{
    struct patch ps[COUNT(run_patches)];
    int n = 0;

    boot_run = COERCE(crm_run, CRM_RUN_OFF, CRM_RUN_ALONE);
    memset(ps, 0, sizeof(ps));

    for (int i = 0; i < COUNT(run_patches); i++)
    {
        if (!(run_patches[i].runs & RUN_BIT(boot_run))) continue;
        if (RD32(run_patches[i].addr) != run_patches[i].stock)
        {
            snprintf(patch_note, sizeof(patch_note), "FAILED: %X is %X",
                     run_patches[i].addr, RD32(run_patches[i].addr));
            return -1;
        }
        ps[n].addr = (uint8_t *)(uintptr_t) run_patches[i].addr;
        ps[n].old_value = run_patches[i].stock;
        ps[n].new_value = run_patches[i].value;
        ps[n].size = 4;
        ps[n].is_instruction = run_patches[i].code;
        ps[n].keep_rom_memtype = 1;
        ps[n].description = run_patches[i].name;
        n++;
    }
    if (!n) return 0;

    int rc = mmu_reserve_pages_for_patches(ps, n);
    if (rc == 0) rc = apply_patches(ps, n);
    if (rc != 0)
    {
        snprintf(patch_note, sizeof(patch_note), "FAILED: rc=%d", rc);
        return rc;
    }

    for (int i = 0; i < n; i++)
        patched[i] = (uint32_t)(uintptr_t) ps[i].addr;
    patch_count = n;
    snprintf(patch_note, sizeof(patch_note), "%d words", n);
    return 0;
}

void crm_trace_unpatch(void)
{
    while (patch_count > 0)
        unpatch_memory(patched[--patch_count]);
}

/* ---- log ring ------------------------------------------------------------ */

#define DM_OBJ          0x4D80u         /* pointer to the DebugMsg manager */
#define DM_THRESHOLD    0x38u           /* + 3 * class */
#define RING_MAGIC      0x4157554Bu
#define ENTRY_SIZE      80
#define ENTRIES         6144
#define ENTRIES_LOW_MEM 2048
#define KEEP_BEFORE     100             /* entries from before the trigger */

static uint8_t *entries;
static int entry_count, entry_max, entries_lost;

/* The task ring has two parts, the interrupt ring one */
static struct { uint32_t ring_ofs; int part; uint32_t next, seen; } rings[] = {
    { 0x10, 0, 0, 0 }, { 0x10, 1, 0, 0 }, { 0x14, 0, 0, 0 },
};

static void set_log_levels(void)
{
    static const uint8_t trace_classes[] = {
        33,     /* recorder and encoder manager */
        34,     /* file writer */
        63,     /* AlgsMgr and encoder */
        156,    /* LiveView side */
    };
    uint32_t obj = RD32(DM_OBJ);
    if (!ram_ok(obj)) return;

    for (int c = 0; c < 256; c++)
        RD8(obj + DM_THRESHOLD + c * 3) = 6;
    RD8(obj + DM_THRESHOLD) = 15;
    RD8(obj + DM_THRESHOLD + 47 * 3) = 3;       /* memory */
    RD8(obj + DM_THRESHOLD + 149 * 3) = 3;      /* file and card */
    for (int i = 0; i < COUNT(trace_classes); i++)
        RD8(obj + DM_THRESHOLD + trace_classes[i] * 3) = 1;
    dcache_clean_multicore(obj + DM_THRESHOLD, 256 * 3);
}

/* Copies entries [from, to) of a ring; the oldest ones may already be overwritten */
static void copy_entries(uint32_t base, uint32_t cap, uint32_t start, uint32_t from, uint32_t to, uint32_t count)
{
    if (count > cap && from < count - cap)
    {
        entries_lost += count - cap - from;
        from = count - cap;
    }
    for (uint32_t i = from; i < to; i++)
    {
        if (entry_count >= entry_max)
        {
            entries_lost += to - i;
            return;
        }
        memcpy(entries + entry_count++ * ENTRY_SIZE,
               (const void *)(uintptr_t)(base + (start + i) % cap * ENTRY_SIZE), ENTRY_SIZE);
    }
}

/* Entries are copied one poll after they were counted, so that they are complete. */
static void poll_rings(int first, int last)
{
    uint32_t obj = RD32(DM_OBJ);

    for (int i = 0; i < COUNT(rings); i++)
    {
        uint32_t ring = field(obj, rings[i].ring_ofs);
        if (!ram_ok(ring) || RD32(ring) != RING_MAGIC) continue;

        uint32_t part = ring + 8 + rings[i].part * 60;
        uint32_t base = ring + RD32(part), cap = RD32(part + 8);
        uint32_t start = RD32(part + 12), count = RD32(part + 16);
        if (!cap || cap > 32768 || !ram_ok(base)) continue;

        if (first || count < rings[i].next)     /* start, or the ring was cleared */
        {
            uint32_t keep = first ? MIN(count, KEEP_BEFORE) : count;
            rings[i].next = count - keep;
            rings[i].seen = count;
        }
        uint32_t to = last ? count : rings[i].seen;
        if (to > rings[i].next)
        {
            copy_entries(base, cap, start, rings[i].next, to, count);
            rings[i].next = to;
        }
        rings[i].seen = count;
    }
}

/* ---- state of the recorder and the encoder ------------------------------- */

#define MVR_MANAGER     0x82FCu
#define LVENC           0x8E60u
#define LVENC_SLOTS     0x108C78u       /* 2 entries of 40 bytes: +0 frame, +8 address */
#define ALGSMGR         0x12938u
#define MAX_SLOTS       12

typedef int (*queue_count_t)(uint32_t queue, uint32_t *count);

static int state_of(uint32_t obj, uint32_t offset)
{
    uint32_t state = field(obj, offset);
    return ram_ok(state) ? (int) RD32(state + 0x1C) : -1;
}

static uint32_t recorder(int i)
{
    return field(RD32(MVR_MANAGER), 0x28 + i * 4);
}

static int queue_length(uint32_t inst)
{
    uint32_t queue = field(field(inst, 8), 0x10), n = 0;
    if (!queue || (queue & 1)) return -1;
    return ((queue_count_t) 0xE083F5EDu)(queue, &n) == 0 ? (int) n : -1;
}

struct sample
{
    uint16_t ms;
    int8_t rec[2], queue, algs, card_full, lvenc[2];
    uint8_t algs_hold, algs_full, algs_memory;
    char slots[MAX_SLOTS + 1];
    uint32_t jobs, jobs_done, first_frame, start_frame, lv_frame[2], lv_addr[2];
};

#define SAMPLE_MS   10
#define SAMPLES     400

static struct sample *samples;
static int sample_count;

/* Tasks that are ready to run, or running on the other core, at each sample. A task that keeps a
 * core busy shows up here in nearly every sample. */
#define TASK_TABLE      0x4448
#define TASK_COUNT      0x4488
#define TASK_SIZE       92
#define MAX_TASKS       256
#define LOWEST_PRIO     32          /* 33 = idle, 32 = power management */

static uint16_t ready_hits[MAX_TASKS];
static int longest_gap, longest_gap_ms;     /* time without a sample: the logger did not run */

static uint32_t task_ready(int i)
{
    uint32_t task = RD32(TASK_TABLE) + i * TASK_SIZE;
    return ram_ok(task) && RD8(task + 0x49) == 0 && RD32(task + 8) < LOWEST_PRIO ? task : 0;
}

static void sample_tasks(int ms)
{
    int gap = sample_count ? ms - samples[sample_count - 1].ms : 0;
    if (gap > longest_gap)
    {
        longest_gap = gap;
        longest_gap_ms = ms;
    }
    int count = MIN(RD32(TASK_COUNT), MAX_TASKS);
    uint32_t self = (uint32_t) current_task;
    for (int i = 0; i < count; i++)
    {
        uint32_t task = task_ready(i);
        if (task && task != self) ready_hits[i]++;
    }
}

/* "name/priority hits", the busiest first */
static int format_ready_tasks(char *buf, int size, int max)
{
    int len = snprintf(buf, size, "gap %d@%d ready of %d:", longest_gap, longest_gap_ms, sample_count);
    int below = 0x10000, index = -1;
    for (int k = 0; k < max && len < size - 1; k++)
    {
        int best = -1;
        for (int i = 0; i < MAX_TASKS; i++)     /* next in the order hits down, index up */
        {
            if (!ready_hits[i] || ready_hits[i] > below || (ready_hits[i] == below && i <= index)) continue;
            if (best < 0 || ready_hits[i] > ready_hits[best]) best = i;
        }
        if (best < 0) break;
        below = ready_hits[best];
        index = best;
        uint32_t task = RD32(TASK_TABLE) + best * TASK_SIZE;
        uint32_t name = RD32(task + 0x24);
        int ok = name >= 0xE0000000 || (name >= 0x1000 && name < 0x40000000);
        len += snprintf(buf + len, size - len, " %s/%d %d", ok ? (const char *) name : "?", RD32(task + 8), below);
    }
    return MIN(len, size - 1);
}

static void take_sample(int ms)
{
    if (sample_count >= SAMPLES) return;
    sample_tasks(ms);
    struct sample *s = &samples[sample_count++];
    memset(s, 0, sizeof(*s));

    uint32_t inst = recorder(0);
    uint32_t edw = field(inst, 0x267C);
    if (field(edw, 4) != 3) edw = 0;    /* MP4 has another encoder object */
    uint32_t work = field(edw, 0x2FF3C);
    uint32_t slots = field(work, 0x48);
    uint32_t algs = RD32(ALGSMGR);
    uint32_t ctrl = RD32(LVENC);

    s->ms = ms;
    s->rec[0] = state_of(inst, 0x0C);
    s->rec[1] = state_of(recorder(1), 0x0C);
    s->queue = queue_length(inst);
    s->card_full = field(inst, 0x2748);
    s->first_frame = field(inst, 0x2368);
    s->jobs = field(edw, 0x2FE30);
    s->jobs_done = field(edw, 0x2FE34);
    for (int i = 0; ram_ok(slots) && i < MIN((int) field(work, 0x2C), MAX_SLOTS); i++)
        s->slots[i] = '0' + (RD32(slots + i * 56) & 7);

    s->algs = state_of(algs, 0x0C);
    s->algs_hold = field(algs, 0x220) != 0;
    s->algs_full = field(algs, 0x2B8) != 0;
    s->algs_memory = field(algs, 0x2A4) != 0;

    s->lvenc[0] = field(ctrl, 8);
    s->lvenc[1] = field(ctrl, 0x18);
    s->start_frame = field(ctrl, 0x10);
    for (int i = 0; i < 2; i++)
    {
        s->lv_frame[i] = RD32(LVENC_SLOTS + i * 40);
        s->lv_addr[i] = RD32(LVENC_SLOTS + i * 40 + 8);
    }
}

/* ---- checkpoints --------------------------------------------------------- */

static const struct { char id[4]; const char *text; } checkpoints[] = {
    { "C1",  "First StartExposure ON" },
    { "C1",  "StartExposure Count" },
    { "C1x", "cannot StartExposure" },
    { "C2x", "MVR_GetInputBufferCRM Bayer" },
    { "C2",  "MVR_GetInputBufferCRM " },
    { "C2x", "bayer full" },
    { "C3",  "send StartRawEncode" },
    { "C3x", "error StartRawEncode" },
    { "C3x", "cannot StartRawEncode" },
    { "C3x", "RawEncode Waiting" },
    { "C4",  "StartEncCRM" },
    { "C5x", "FirstExposure Ignore" },
    { "C5",  "FirstExposure(" },
    { "C5x", "mvrFirstExposure(" },
    { "C5",  "mvrStartWriteStreamCBR" },
    { "C6",  "mvrCreateCvram (" },
    { "C6x", "mvrIgnoreWithEncode" },
    { "C6x", "SkipStartEncode" },
    { "C6x", "ForceStop(" },
    { "C7",  "edIdy P" },
    { "C7",  "Identify T" },
    { "C7x", "RAW Identify Input 0" },
    { "C8",  "mvrEncode %" },
    { "C9",  "StartEncode[" },
    { "C10", "StartQEncode" },
    { "Cx",  "Wait BuffFull" },
    { "Cx",  "WaitEncStart" },
    { "Cx",  "algsmgrStartDEncode Nothing" },
    { "C11", "algsmgrAddEncBuffer" },
    { "C12", "algsmgrEncInit" },
    { "C12", "EncStart Id" },
    { "C13", "EndEncode :" },
    { "C13", "AlgsEncCompCBR" },
    { "C14", "TransComp(" },
    { "C14", "BufferWriteCompleteCBR" },
};

static int checkpoint_hits[COUNT(checkpoints)];
static int checkpoint_ms[COUNT(checkpoints)];       /* time of the last hit */

static int find_checkpoint(const char *text)
{
    for (int k = 0; k < COUNT(checkpoints); k++)
        if (strncmp(text, checkpoints[k].text, strlen(checkpoints[k].text)) == 0) return k;
    return -1;
}

/* ---- decoding of an entry ------------------------------------------------- */

/* +0 u32 number, +4 u32 time in us, +8 0xFF, +9 class, +10 level, +11 text. The arguments are
 * stored from the end of the text area backwards, 4 bytes each or 8 for %ll. The ROM drops the
 * values that would touch the text (0xE011FEB4). Same rules as crm_ring_decode.py. */
#define TEXT_OFS    11
#define TEXT_SIZE   (ENTRY_SIZE - TEXT_OFS)

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static void decode_entry(const uint8_t *entry, char *out, int size)
{
    const char *text = (const char *) entry + TEXT_OFS;
    int end = TEXT_SIZE, len = 0, decode = 1;

    for (int i = 0; i < TEXT_SIZE && text[i] && len < size - 1; )
    {
        if (text[i] != '%' || !decode)
        {
            char c = text[i++];
            out[len++] = c >= 0x20 && c < 0x7F ? c : ' ';
            continue;
        }
        int j = i + 1, bytes = 4;
        if (text[j] == '#') j++;
        if (text[j] == '+') j++;
        if (text[j] == '0' || text[j] == ' ') j++;
        if (is_digit(text[j])) j++;
        if (is_digit(text[j])) j++;
        if (text[j] == 'l') { j++; if (text[j] == 'l') { j++; bytes = 8; } }

        char c = text[j];
        int letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!letter || j >= end - bytes - 1)
        {
            decode = 0;             /* no value stored: print the rest as it is */
            continue;
        }
        end -= bytes;
        uint32_t value;             /* the low word is enough for the screen */
        memcpy(&value, text + end, 4);
        len += snprintf(out + len, size - len, c == 'x' || c == 'X' || c == 'p' ? "%X" : "%d", value);
        if (len > size - 1) len = size - 1;
        i = j + 1;
    }
    out[len] = 0;
}

/* ---- live screen --------------------------------------------------------- */

#define COLS        74
#define EVENT_ROWS  4           /* recorder events: state/event@ms */
#define EVENT_CELL  10
#define EVENTS      (EVENT_ROWS * (COLS / EVENT_CELL))
#define KEY_ROWS    8           /* last checkpoint and error messages */
#define TAIL_ROWS   3           /* last messages of any kind */
#define TEST_DRAW_MS 250        /* R5 only */

static const uint16_t draw_times[] = { 100, 200, 300, 400, 600, 1000, 2000 };

static char key_rows[KEY_ROWS][COLS + 1], tail_rows[TAIL_ROWS][COLS + 1];
static struct { uint8_t state, event; uint16_t ms; } events[EVENTS];
static int event_count;
static int digested;            /* entries that were already looked at */
static uint32_t start_us;

static void push_row(char rows[][COLS + 1], int count, const char *line)
{
    memmove(rows[0], rows[1], (count - 1) * (COLS + 1));
    snprintf(rows[count - 1], COLS + 1, "%s", line);
}

static void reset_screen(void)
{
    memset(checkpoint_hits, 0, sizeof(checkpoint_hits));
    memset(key_rows, 0, sizeof(key_rows));
    memset(tail_rows, 0, sizeof(tail_rows));
    memset(ready_hits, 0, sizeof(ready_hits));
    longest_gap = 0;
    digested = 0;
    event_count = 0;
    start_us = 0;
}

static void digest_entries(void)
{
    for (; digested < entry_count; digested++)
    {
        const uint8_t *entry = entries + digested * ENTRY_SIZE;
        const char *text = (const char *) entry + TEXT_OFS;
        int cls = entry[9], level = entry[10];
        int k = find_checkpoint(text);
        uint32_t us;
        memcpy(&us, entry + 4, 4);
        int ms = (int)(us - start_us) / 1000;

        if (k >= 0)
        {
            checkpoint_hits[k]++;
            checkpoint_ms[k] = ms;
        }

        if (strncmp(text, "mvrEventDispatch", 16) == 0)
        {
            int i = event_count++ % EVENTS;
            events[i].state = entry[ENTRY_SIZE - 4];    /* the first two arguments */
            events[i].event = entry[ENTRY_SIZE - 8];
            events[i].ms = MAX(ms, 0);
            continue;
        }

        char line[COLS + 1];
        int len = snprintf(line, sizeof(line), "%d %s ", ms, k >= 0 ? checkpoints[k].id : "-");
        decode_entry(entry, line + len, sizeof(line) - len);
        if (k >= 0 || level >= 6) push_row(key_rows, KEY_ROWS, line);
        else if (cls == 33 || cls == 34 || cls == 63 || cls == 156) push_row(tail_rows, TAIL_ROWS, line);
    }
}

static const char *assert_text(void)
{
    const char *msg = get_assert_msg();
    return msg ? msg : "";
}

static char test_report[1024];      /* R5 */
static int  test_report_len;

static void draw_row(int row, int color, const char *text, int len)
{
    char line[COLS + 1];
    for (int i = 0; i < COLS; i++)
    {
        char c = i < len ? text[i] : ' ';
        line[i] = c >= 0x20 && c < 0x7F ? c : ' ';
    }
    line[COLS] = 0;
    bmp_printf(FONT(FONT_MONO_12, color, COLOR_BLACK), 28, 10 + row * 14, "%s", line);
}

/* Draws up to `rows` rows of a text with line breaks, and wraps long lines */
static void draw_text(int row, int rows, int color, const char *text)
{
    while (rows-- > 0)
    {
        int len = 0;
        while (text[len] && text[len] != '\n' && len < COLS) len++;
        draw_row(row++, color, text, len);
        text += len;
        if (*text == '\n') text++;
    }
}

static void draw_screen(const char *title, int ms)
{
    char line[128];
    int row = 0, len;
    static const struct sample none;
    const struct sample *s = sample_count ? &samples[sample_count - 1] : &none;

    len = snprintf(line, sizeof(line), "RUN%d t=%d REC=%d/%d q=%d slots=%s jobs=%d/%d algs=%d %d%d%d full=%d lost=%d",
                   boot_run, ms, s->rec[0], s->rec[1], s->queue, s->slots[0] ? s->slots : "-", s->jobs, s->jobs_done,
                   s->algs, s->algs_hold, s->algs_full, s->algs_memory, s->card_full, entries_lost);
    draw_row(row++, COLOR_WHITE, line, MIN(len, COLS));
    draw_text(row, 2, COLOR_RED, assert_text()[0] ? assert_text() : "no assert");
    row += assert_text()[0] ? 2 : 1;

    len = format_ready_tasks(line, sizeof(line), 6);
    draw_text(row, 2, COLOR_WHITE, line);
    row += 2;

    /* one cell per checkpoint: hits and time of the last one */
    memset(line, ' ', sizeof(line));
    int cell = 0;
    for (int k = 0; k < COUNT(checkpoints); k++)
    {
        int hits = 0, last = 0, seen = 0;
        for (int i = 0; i < COUNT(checkpoints); i++)
        {
            if (strcmp(checkpoints[i].id, checkpoints[k].id) != 0) continue;
            if (i < k) seen = 1;
            if (checkpoint_hits[i] && (!hits || checkpoint_ms[i] > last)) last = checkpoint_ms[i];
            hits += checkpoint_hits[i];
        }
        if (seen) continue;
        char text[24];
        len = hits ? snprintf(text, sizeof(text), "%s %d@%d", checkpoints[k].id, hits, last)
                   : snprintf(text, sizeof(text), "%s -", checkpoints[k].id);
        memcpy(line + cell * 12, text, MIN(len, 11));
        if (++cell == 6)
        {
            draw_row(row++, COLOR_CYAN, line, COLS);
            memset(line, ' ', sizeof(line));
            cell = 0;
        }
    }
    if (cell) draw_row(row++, COLOR_CYAN, line, COLS);

    for (int y = 0, i = MAX(event_count - EVENTS, 0); y < EVENT_ROWS; y++)
    {
        memset(line, ' ', sizeof(line));
        for (int x = 0; x < COLS / EVENT_CELL && i < event_count; x++, i++)
        {
            char text[16];
            len = snprintf(text, sizeof(text), "%d/%d@%d", events[i % EVENTS].state, events[i % EVENTS].event, events[i % EVENTS].ms);
            memcpy(line + x * EVENT_CELL, text, MIN(len, EVENT_CELL));
        }
        draw_row(row++, COLOR_GREEN1, line, COLS);
    }

    if (test_report_len) draw_text(row, KEY_ROWS, COLOR_YELLOW, test_report);
    else for (int i = 0; i < KEY_ROWS; i++) draw_row(row + i, COLOR_YELLOW, key_rows[i], strlen(key_rows[i]));
    row += KEY_ROWS;
    for (int i = 0; i < TAIL_ROWS; i++) draw_row(row + i, COLOR_WHITE, tail_rows[i], strlen(tail_rows[i]));
    row += TAIL_ROWS;

    bmp_printf(FONT(FONT_LARGE, COLOR_WHITE, COLOR_BLACK), 28, 14 + row * 14, "%s", title);
    refresh_yuv_from_rgb();
}

/* ---- result -------------------------------------------------------------- */

static void write_text(FILE *f, const char *trigger, int stopped_ms)
{
    char line[256];
    int len;

    crm_trace_words(line, sizeof(line));
    FIO_WriteFile(f, line, strlen(line));
    len = snprintf(line, sizeof(line), "\ntrigger: %s; stopped at %d ms\n"
                   "entries=%d lost=%d samples=%d\nassert: ",
                   trigger, stopped_ms, entry_count, entries_lost, sample_count);
    FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
    FIO_WriteFile(f, assert_text(), strlen(assert_text()));
    FIO_WriteFile(f, "\n", 1);
    len = format_ready_tasks(line, sizeof(line), 12);
    FIO_WriteFile(f, line, len);
    FIO_WriteFile(f, "\n\n", 2);
    FIO_WriteFile(f, test_report, test_report_len);

    for (int k = 0; k < COUNT(checkpoints); k++)
    {
        len = snprintf(line, sizeof(line), "%s %d %s\n",
                       checkpoints[k].id, checkpoint_hits[k], checkpoints[k].text);
        FIO_WriteFile(f, line, len);
    }

    static const char header[] = "\nms rec0 rec1 queue slots jobs done | algs hold full mem | cardfull first"
                                 " | lvenc8 lvenc18 start | frame:addr frame:addr\n";
    FIO_WriteFile(f, header, sizeof(header) - 1);
    for (int i = 0; i < sample_count; i++)
    {
        const struct sample *s = &samples[i];
        len = snprintf(line, sizeof(line), "%d %d %d %d %s %d %d | %d %d %d %d | %d %d | %d %d %d | %d:%X %d:%X\n",
                       s->ms, s->rec[0], s->rec[1], s->queue, s->slots[0] ? s->slots : "-", s->jobs, s->jobs_done,
                       s->algs, s->algs_hold, s->algs_full, s->algs_memory, s->card_full, s->first_frame,
                       s->lvenc[0], s->lvenc[1], s->start_frame,
                       s->lv_frame[0], s->lv_addr[0], s->lv_frame[1], s->lv_addr[1]);
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
    }
}

static void save(const char *trigger, int stopped_ms)
{
    char name[40];
    uint32_t size;
    int n = 1;

    for (; n < 99; n++)
    {
        snprintf(name, sizeof(name), "ML/LOGS/CRMR%d_%02d.TXT", boot_run, n);
        if (FIO_GetFileSize(name, &size) != 0) break;
    }
    int ok = 0;
    FILE *f = FIO_CreateFile(name);
    if (f)
    {
        write_text(f, trigger, stopped_ms);
        FIO_CloseFile(f);
        snprintf(name, sizeof(name), "ML/LOGS/CRMR%d_%02d.BIN", boot_run, n);
        f = FIO_CreateFile(name);
    }
    if (f)
    {
        ok = FIO_WriteFile(f, entries, entry_count * ENTRY_SIZE) == entry_count * ENTRY_SIZE;
        FIO_CloseFile(f);
    }
    msleep(1000);
    snprintf(name, sizeof(name), ok ? "CRM LOG SAVED %d_%02d " : "CRM LOG FAILED %d_%02d ", boot_run, n);
    for (int i = 0; i < 20; i++)        /* Canon redraws its own screen over ours */
    {
        draw_screen(name, stopped_ms);
        msleep(500);
    }
}

/* ---- logger task --------------------------------------------------------- */

#define TRACE_PRIO      0x0A
#define TRACE_MS        3500
#define AFTER_ASSERT_MS 300

static volatile int task_alive, task_stop;
static volatile const char *manual_trigger;     /* R5 */
static volatile int manual_done;
static const char *task_state = "not started";

static int idle_state[2];

static int rec_started(void)
{
    for (int i = 0; i < 2; i++)
    {
        int state = state_of(recorder(i), 0x0C);
        if (state > 0 && state != idle_state[i]) return 1;
    }
    return 0;
}

/* Returns the time at which it stopped */
static int trace(const char *trigger)
{
    int t0 = get_ms_clock(), ms = 0, assert_ms = -1;
    int old_assert = assert_text()[0] != 0;     /* from before the recording */

    int next_draw = 0, draw_ms = -TEST_DRAW_MS;

    entry_count = entries_lost = sample_count = 0;
    reset_screen();
    poll_rings(1, 0);
    while (!task_stop)
    {
        ms = get_ms_clock() - t0;
        take_sample(ms);
        poll_rings(0, 0);
        if (!start_us && entry_count) memcpy(&start_us, entries + (entry_count - 1) * ENTRY_SIZE + 4, 4);
        digest_entries();           /* a few each time keeps the drawing short */
        int new_assert = assert_ms < 0 && !old_assert && assert_text()[0];
        if (new_assert) assert_ms = ms;

        int due = boot_run == CRM_RUN_ALONE ? ms >= draw_ms + TEST_DRAW_MS
                                             : next_draw < COUNT(draw_times) && ms >= draw_times[next_draw];
        if (due || new_assert)
        {
            poll_rings(0, 0);       /* the newest entries as well */
            digest_entries();
            draw_screen("TRACING...            ", ms);
            draw_ms = ms;
            while (next_draw < COUNT(draw_times) && ms >= draw_times[next_draw]) next_draw++;
        }
        if (assert_ms >= 0 && ms >= assert_ms + AFTER_ASSERT_MS) break;
        if ((manual_trigger && manual_done) || (boot_run != CRM_RUN_ALONE && ms >= TRACE_MS)) break;
        msleep(SAMPLE_MS);
    }
    poll_rings(0, 1);
    digest_entries();
    return ms;
}

/* Canon runs nearly all of its tasks on CPU 0; CPU 1 is almost idle. The logger runs there: it is
 * not kept waiting by a busy task on CPU 0, and its drawing (about 30 ms) does not delay Canon's.
 * On CPU 0 one drawing at priority 0x0A made the next sensor frame late, which ended in the assert
 * SensorDriverState.c 2858 (R5, 2026-12-23). File access and menus stay on CPU 0. */
static volatile int logger_cpu = 1;
static volatile int logger_beat;            /* naps of SAMPLE_MS finished by the logger */
static volatile int logger_core = -1;       /* the CPU it really runs on, read from the CPU itself */
static volatile int ready_request;          /* the logger draws READY, so READY proves that it can draw */
static volatile const char *save_trigger;   /* set by the logger, cleared after saving */
static int save_ms;

static int current_core(void)
{
    uint32_t mpidr;
    asm volatile ("mrc p15, 0, %0, c0, c0, 5" : "=r" (mpidr));
    return mpidr & 3;
}

static void draw_ready_line(const char *format)
{
    bmp_printf(FONT(FONT_LARGE, COLOR_WHITE, COLOR_BLACK), 28, 340, format, boot_run);
    refresh_yuv_from_rgb();
}

static void logger_task(void *cpu)
{
    if (logger_cpu == (int) cpu) logger_core = current_core();
    while (!task_stop && logger_cpu == (int) cpu)
    {
        for (int i = 0; i < 2; i++) idle_state[i] = state_of(recorder(i), 0x0C);
        while (!task_stop && !manual_trigger && (boot_run == CRM_RUN_ALONE || !rec_started()))
        {
            msleep(SAMPLE_MS);
            if (logger_cpu != (int) cpu) return;
            logger_beat++;
            if (ready_request)
            {
                draw_ready_line("RUN%d READY, PRESS REC ");
                ready_request = 0;
            }
        }
        if (task_stop) break;

        const char *trigger = manual_trigger ? (const char *) manual_trigger : "REC";
        task_state = "tracing";
        save_ms = trace(trigger);
        draw_screen("SAVING...             ", save_ms);     /* stays there if the card does not answer */
        manual_trigger = 0;
        save_trigger = trigger;
        while (!task_stop && (save_trigger || rec_started())) msleep(100);
    }
}

/* From DryOS, as task_create_ex() (0xE086C198) calls it, but with our own stack */
#define CREATE_TASK_EX  0xE010ADC9u
#define FLAG_CPU        8
extern int start_task_internal(int task_id);

static int start_logger(int cpu)
{
    uint32_t options[2] = { 0, cpu };
    uint8_t *stack = malloc(0x2000 + 8);    /* never freed */
    if (!stack) return 0;
    stack = (uint8_t *)(((uint32_t) stack + 7) & ~7);

    logger_cpu = cpu;
    int id = ((int (*)(void *, void *, void *, uint32_t, uint32_t, uint32_t, const char *, uint32_t *))
              CREATE_TASK_EX)(logger_task, (void *) cpu, stack, 0x2000, TRACE_PRIO, FLAG_CPU, "crm_log", options);
    if (id == -1) return 0;
    start_task_internal(id);

    /* 20 finished naps: the task runs there and the timer wakes it there */
    int beat = logger_beat;
    for (int i = 0; i < 20 && logger_beat - beat < 20; i++) msleep(50);
    return logger_beat - beat >= 20 && logger_core == cpu;
}

static void trace_task(void)
{
    samples = malloc(SAMPLES * sizeof(struct sample));
    entry_max = ENTRIES;
    entries = fio_malloc(entry_max * ENTRY_SIZE);
    if (!entries)
    {
        entry_max = ENTRIES_LOW_MEM;
        entries = fio_malloc(entry_max * ENTRY_SIZE);
    }

    if (!samples || !entries) task_state = "NO MEMORY";
    else if (!start_logger(1) && !start_logger(0)) task_state = "NO LOGGER";
    else
    {
        set_log_levels();
        task_state = "ready";
#ifdef CRM_TRACE_SELFTEST       /* QEMU cannot record: run the logger once without a recording */
        if (boot_run == CRM_RUN_ALONE) crm_trace_encoder_test();
        else manual_trigger = "selftest";
#endif
        int menu = 0;
        while (!task_stop)
        {
            msleep(50);
            if (save_trigger)
            {
                save((const char *) save_trigger, save_ms);
                task_state = "saved";
                save_trigger = 0;
            }
            if (gui_menu_shown()) menu = 1;
            else if (menu && !manual_trigger && boot_run != CRM_RUN_ALONE && !rec_started())
            {
                /* drawn once: still there if the camera stops before the first drawing */
                menu = 0;
                msleep(500);
                ready_request = logger_core == 1;
                for (int i = 0; i < 20 && ready_request; i++) msleep(50);
                if (ready_request || logger_core != 1)
                {
                    ready_request = 0;
                    draw_ready_line("RUN%d: NO CPU1, DO NOT REC ");
                }
            }
        }
    }

    /* the buffers are not freed: the logger may still use them */
    task_alive = 0;
}

/* Kernel pool for task stacks. task_create() asserts (KerTask.c 209) when it is empty, and it is
 * small on the R8, so the tasks of this file get their stacks from the ML heap. */
#define STACK_POOL      0xEB7A8

/* in the R8 core; tasks.h declares it only when CONFIG_R8 is set, which modules do not have */
extern uint32_t task_create_own_stack(const char *name, uint32_t prio, uint32_t stack_size,
                                      void *entry, void *arg, void **stack_mem);

static void *trace_stack, *test_stack;      /* never freed: a stop may come from the task itself */

static void stack_pool_info(int *free_size, int *largest)
{
    *free_size = *largest = 0;
    uint32_t block = RD32(STACK_POOL + 0xC);
    for (int i = 0; ram_ok(block) && i < 200; i++, block = RD32(block + 4))
    {
        *free_size += RD32(block);
        *largest = MAX(*largest, (int) RD32(block));
    }
}

void crm_trace_tick(void)
{
    static int seconds;
    if (boot_run == CRM_RUN_OFF || task_alive || task_stop) return;
    if (++seconds < 3) return;          /* let LiveView start first */
    task_alive = 1;
    if (!task_create_own_stack("crm_trace", 0x1a, 0x2000, trace_task, 0, &trace_stack))
    {
        task_alive = 0;
        task_state = "NO TASK";
    }
}

void crm_trace_stop(void)
{
    task_stop = 1;
    for (int i = 0; i < 60 && task_alive; i++) msleep(50);
}

void crm_trace_status(char *buf, int size)
{
    int free_size, largest;
    stack_pool_info(&free_size, &largest);
    snprintf(buf, size, "%s, CPU%d, patches %s, stacks %d/%dK", task_state, logger_core, patch_note, largest / 1024, free_size / 1024);
}

/* The patched words as the CPU sees them now */
void crm_trace_words(char *buf, int size)
{
    int free_size, largest;
    stack_pool_info(&free_size, &largest);
    int len = snprintf(buf, size, "run=%d logger on CPU%d, stack pool: %d free, largest %d; patches: %s;",
                       boot_run, logger_core, free_size, largest, patch_note);
    for (int i = 0; i < COUNT(run_patches) && len < size; i++)
        len += snprintf(buf + len, size - len, " %X=%08X", run_patches[i].addr, RD32(run_patches[i].addr));
}

/* ---- R5: the encoder without the recorder -------------------------------- */

/* The calls and their order are those of Canon's recorder (0xE05B0B60, 0xE05AF624), and the
 * descriptor those of its unit test (0xE07C1E5E) plus the bit rate that the test leaves at 0. */
#define ALGS_REGIST     0xE0A2D02Fu
#define ALGS_PREPARE    0xE0A2D947u
#define ALGS_START      0xE0A2D0EDu
#define ALGS_HEADER     0xE0A2D657u
#define ALGS_RING       0xE0A2D59Du
#define ALGS_FREE       0xE0A2D6A3u

#define CODEC_CRM       0x10
#define TEST_FRAMES     25
#define TEST_TIMEOUT_MS 1000
#define STEP_MS         1500

static struct semaphore *encode_done;
static volatile uint32_t encode_handle;

static void add_report(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int room = sizeof(test_report) - test_report_len;
    int len = vsnprintf(test_report + test_report_len, room, fmt, ap);
    va_end(ap);
    test_report_len += COERCE(len, 0, room - 1);
}

/* Announces a step on the card before it runs: when the camera stops, the last line in CRM.LOG
 * names the step (2026-12-24: two asserts and no file from R5). Then waits, so that a late
 * assert still belongs to the step before. Returns 0 after an assert. */
static int next_step(const char *step)
{
    char line[128];
    msleep(STEP_MS);
    int stopped = assert_text()[0] != 0;
    snprintf(line, sizeof(line), "R5 %d ms: %s%s\n", get_ms_clock(), stopped ? "assert before " : "", step);
    crm_log_line(line);
    add_report("%s%s\n", stopped ? "assert before " : "", step);
    return !stopped;
}

static void usage_cb(void *ctx, uint32_t handle, uint32_t percent)
{
}

static void encode_cb(void *ctx, uint32_t *handles)
{
    encode_handle = handles ? handles[0] : 0;
    give_semaphore(encode_done);
}

/* Returns the encode time in ms, or -1 */
static int encode_frame(uint64_t src, int w, int h, int mbps, int report)
{
    uint32_t desc[22] = { 0 };
    uint32_t header = 0, header_size = 0, n = 0, total = 0;
    uint64_t *addrs = 0;
    uint32_t *sizes = 0;

    desc[0] = CODEC_CRM;
    desc[1] = w;
    desc[2] = h;
    desc[5] = 12;
    desc[6] = IBUS_LO(src);
    desc[7] = IBUS_DRAM_CH(src);
    desc[8] = raw_info.width;
    desc[10] = mbps;
    desc[11] = 2500;

    encode_handle = 0;
    int t0 = get_ms_clock();
    if (((uint32_t (*)(const void *, uint32_t, void *, void *)) ALGS_START)(desc, 1, encode_cb, 0) & 1)
    {
        add_report("%d Mbps: StartEncode refused\n", mbps);
        return -1;
    }
    if (take_semaphore(encode_done, TEST_TIMEOUT_MS) != 0 || !encode_handle)
    {
        add_report("%d Mbps: no answer in %d ms\n", mbps, TEST_TIMEOUT_MS);
        return -1;
    }
    int ms = get_ms_clock() - t0;

    ((uint32_t (*)(uint32_t, uint32_t *, uint32_t *)) ALGS_HEADER)(encode_handle, &header, &header_size);
    ((uint32_t (*)(uint32_t, uint32_t *, uint64_t **, uint32_t **)) ALGS_RING)(encode_handle, &n, &addrs, &sizes);
    for (uint32_t i = 0; sizes && i < MIN(n, 64); i++) total += sizes[i];

    if (report)
    {
        add_report("%d Mbps: %d ms, %d bytes in %d parts, header %d bytes:", mbps, ms, total, n, header_size);
        for (uint32_t i = 0; ram_ok(header) && i < MIN(header_size, 32); i++)
            add_report(" %02X", RD8(header + i));
        add_report("\n");
    }
    ((uint32_t (*)(uint32_t, void *, void *)) ALGS_FREE)(encode_handle, 0, 0);
    return ms;
}

static void encoder_test_task(void)
{
    int sum = 0, max = 0, frames = 0;

    while (gui_menu_shown()) msleep(100);
    msleep(1000);

    test_report_len = 0;
    if (!next_step("RAW stream on")) return;
    raw_lv_request();
    int raw_ok = 0;                 /* the first call after a change of size always fails */
    for (int i = 0; i < 40 && !raw_ok; i++)
    {
        msleep(50);
        raw_ok = raw_update_params();
    }
    if (!next_step("12 bit")) return;
    raw_lv_request_bpp(12);
    wait_lv_frames(3);
    int w = MIN(raw_info.width, 3728) & ~15, h = MIN(raw_info.height, 2100) & ~3;
    uint64_t src = cpu_to_ibus(raw_info.buffer);
    add_report("raw %d %dx%d pitch %d bpp %d, encode %dx%d from %X:%08X\n",
               raw_ok, raw_info.width, raw_info.height, raw_info.pitch, raw_info.bits_per_pixel,
               w, h, (uint32_t)(src >> 32), (uint32_t) src);

    if (!next_step("logger on")) return;
    manual_done = 0;
    manual_trigger = "encoder test";

    if (!encode_done) encode_done = create_named_semaphore("crm_enc", SEM_CREATE_LOCKED);
    if (!raw_info.buffer || w < 1024 || !IBUS_DRAM_CH(src) || !RD32(ALGSMGR) || patch_count == 0)
    {
        next_step("end, not started");
    }
    else if (next_step("PrepareEncode"))
    {
        ((void (*)(void *, void *)) ALGS_REGIST)(usage_cb, 0);
        ((void (*)(uint32_t)) ALGS_PREPARE)(CODEC_CRM);
        if (next_step("one frame, 900 Mbps") && encode_frame(src, w, h, 900, 1) >= 0 &&
            next_step("one frame, 287 Mbps") && encode_frame(src, w, h, 287, 1) >= 0 &&
            next_step("25 frames, 287 Mbps"))
        {
            for (; frames < TEST_FRAMES; frames++)
            {
                int ms = encode_frame(src, w, h, 287, 0);
                if (ms < 0) break;
                sum += ms;
                max = MAX(max, ms);
            }
            add_report("%d of %d frames at 287 Mbps, average %d ms, longest %d ms\n",
                       frames, TEST_FRAMES, sum / MAX(frames, 1), max);
        }
        next_step("end");
    }
    msleep(2 * TEST_DRAW_MS);
    manual_done = 1;
    /* The encoder stays in movie mode: the camera needs a restart before the next run. */
}

void crm_trace_encoder_test(void)
{
    static int started;
    if (boot_run != CRM_RUN_ALONE || !lv || !task_alive || started)
    {
        NotifyBox(4000, started ? "R5 already ran: restart first" : "Select Run R5, restart, LiveView");
        return;
    }
    if (!task_create_own_stack("crm_enc", 0x1a, 0x4000, encoder_test_task, 0, &test_stack)) return;
    started = 1;
    NotifyBox(2000, "Close the menu and wait");
}

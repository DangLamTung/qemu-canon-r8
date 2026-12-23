/** Checkpoint logger for CRM recording on the EOS R8 1.5.0.
 *
 * Canon's DebugMsg (0xE086A8D8) stores a message only if its level reaches the threshold of
 * its class, 3 by default. The hand-overs between LiveView, recorder and encoder are logged at
 * level 1 and 2, so they never showed up. This logger lowers the threshold of the four classes
 * involved and copies the raw 80-byte entries, which also hold the argument values
 * (0xE011FEB4). Decode them with analysis/rom_emulation/crm_ring_decode.py.
 *
 * Nothing is written to the card and nothing is drawn while the trace runs.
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

static void take_sample(int ms)
{
    if (sample_count >= SAMPLES) return;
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

static void count_checkpoints(void)
{
    memset(checkpoint_hits, 0, sizeof(checkpoint_hits));
    for (int i = 0; i < entry_count; i++)
    {
        const char *text = (const char *) entries + i * ENTRY_SIZE + 11;
        for (int k = 0; k < COUNT(checkpoints); k++)
        {
            if (strncmp(text, checkpoints[k].text, strlen(checkpoints[k].text)) == 0)
            {
                checkpoint_hits[k]++;
                break;
            }
        }
    }
}

/* ---- result -------------------------------------------------------------- */

static const char *assert_text(void)
{
    const char *msg = get_assert_msg();
    return msg ? msg : "";
}

static char test_report[1024];      /* R5 */
static int  test_report_len;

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

static void show_result(const char *title)
{
    int y = 20;
    bmp_printf(FONT(FONT_LARGE, COLOR_WHITE, COLOR_BLACK), 20, y, "%s", title);
    y += font_large.height;
    bmp_printf(FONT(FONT_MED, COLOR_YELLOW, COLOR_BLACK), 20, y, "%s ", assert_text()[0] ? "ASSERT, see log" : "no assert");
    y += font_med.height;

    /* the furthest checkpoint of the normal path, and every failure message */
    int last = -1;
    for (int k = 0; k < COUNT(checkpoints); k++)
        if (checkpoint_hits[k] && !strchr(checkpoints[k].id, 'x')) last = k;
    bmp_printf(FONT(FONT_MED, COLOR_CYAN, COLOR_BLACK), 20, y, "LAST %s: %s x%d ",
               last < 0 ? "-" : checkpoints[last].id, last < 0 ? "nothing" : checkpoints[last].text,
               last < 0 ? 0 : checkpoint_hits[last]);
    y += font_med.height;
    for (int k = 0; k < COUNT(checkpoints); k++)
    {
        if (!checkpoint_hits[k] || !strchr(checkpoints[k].id, 'x')) continue;
        bmp_printf(FONT(FONT_MED, COLOR_RED, COLOR_BLACK), 20, y, "%s x%d ", checkpoints[k].text, checkpoint_hits[k]);
        y += font_med.height;
    }
}

static void save(const char *trigger, int stopped_ms)
{
    char name[40];
    uint32_t size;
    int n = 1;

    count_checkpoints();
    show_result("SAVING...        ");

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
        show_result(name);
        msleep(500);
    }
}

/* ---- logger task --------------------------------------------------------- */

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

static void trace(const char *trigger)
{
    int t0 = get_ms_clock(), ms = 0, assert_ms = -1;
    int old_assert = assert_text()[0] != 0;     /* from before the recording */

    entry_count = entries_lost = sample_count = 0;
    poll_rings(1, 0);
    while (!task_stop)
    {
        ms = get_ms_clock() - t0;
        take_sample(ms);
        poll_rings(0, 0);
        if (assert_ms < 0 && !old_assert && assert_text()[0]) assert_ms = ms;
        if (assert_ms >= 0 && ms >= assert_ms + AFTER_ASSERT_MS) break;
        if ((manual_trigger && manual_done) || (boot_run != CRM_RUN_ALONE && ms >= TRACE_MS)) break;
        msleep(SAMPLE_MS);
    }
    poll_rings(0, 1);
    save(trigger, ms);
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

    if (samples && entries)
    {
        set_log_levels();
#ifdef CRM_TRACE_SELFTEST       /* QEMU cannot record: run the logger once without a recording */
        manual_trigger = "selftest";
        manual_done = boot_run == CRM_RUN_ALONE;
#endif
        while (!task_stop)
        {
            for (int i = 0; i < 2; i++) idle_state[i] = state_of(recorder(i), 0x0C);
            task_state = "ready";
            while (!task_stop && !manual_trigger && (boot_run == CRM_RUN_ALONE || !rec_started()))
                msleep(SAMPLE_MS);
            if (task_stop) break;

            task_state = "tracing";
            trace(manual_trigger ? (const char *) manual_trigger : "REC");
            manual_trigger = 0;
            task_state = "saved";
            while (!task_stop && rec_started()) msleep(100);
        }
    }
    else task_state = "NO MEMORY";

    if (entries) fio_free(entries);
    if (samples) free(samples);
    entries = 0;
    samples = 0;
    task_alive = 0;
}

void crm_trace_tick(void)
{
    static int seconds;
    if (boot_run == CRM_RUN_OFF || task_alive || task_stop) return;
    if (++seconds < 3) return;          /* let LiveView start first */
    task_alive = 1;
    if (!task_create("crm_trace", 0x15, 0x2000, trace_task, 0))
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
    snprintf(buf, size, "%s, patches %s", task_state, patch_note);
}

/* The patched words as the CPU sees them now */
void crm_trace_words(char *buf, int size)
{
    int len = snprintf(buf, size, "run=%d patches: %s;", boot_run, patch_note);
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

    raw_lv_request();
    raw_lv_request_bpp(12);
    wait_lv_frames(3);
    int raw_ok = raw_update_params();
    int w = MIN(raw_info.width, 3728) & ~15, h = MIN(raw_info.height, 2100) & ~3;
    uint64_t src = cpu_to_ibus(raw_info.buffer);

    test_report_len = 0;
    add_report("encoder test: raw %d %dx%d pitch %d bpp %d, encode %dx%d from %X:%08X\n",
               raw_ok, raw_info.width, raw_info.height, raw_info.pitch, raw_info.bits_per_pixel,
               w, h, (uint32_t)(src >> 32), (uint32_t) src);

    manual_done = 0;
    manual_trigger = "encoder test";
    msleep(100);

    if (!encode_done) encode_done = create_named_semaphore("crm_enc", SEM_CREATE_LOCKED);
    if (!raw_ok || w < 1024 || !IBUS_DRAM_CH(src) || !RD32(ALGSMGR) || patch_count == 0)
    {
        add_report("not started\n");
    }
    else
    {
        ((void (*)(void *, void *)) ALGS_REGIST)(usage_cb, 0);
        ((void (*)(uint32_t)) ALGS_PREPARE)(CODEC_CRM);
        if (encode_frame(src, w, h, 900, 1) >= 0 && encode_frame(src, w, h, 287, 1) >= 0)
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
    }
    msleep(300);
    manual_done = 1;
    /* The encoder stays in movie mode: the camera needs a restart before the next run. */
}

void crm_trace_encoder_test(void)
{
    static int started;
    if (boot_run != CRM_RUN_ALONE || !lv || !task_alive || started)
    {
        NotifyBox(4000, "Select Run: encoder alone, restart, LiveView");
        return;
    }
    started = 1;
    NotifyBox(2000, "Close the menu and wait");
    task_create("crm_enc", 0x1a, 0x2000, encoder_test_task, 0);
}

/** gyroprb — LSM6DSR gyro/accelerometer probe for Canon EOS R8 1.5.0
 *
 * Read-only sensor probe + optional trigger of Canon's hidden GyroRec CSV logger.
 *
 * Sensor data (shared IS block, 0xD9005000):
 *   accel  X/Y/Z : 0xD90050AE / B0 / B2   (int16, raw LSM6DSR)
 *   gyro   Pitch : 0xD9005044             (int32, clamped to int16 by Canon getter)
 *          Yaw   : 0xD9005048
 *          Roll  : 0xD900504C
 *   Getters: GetAccelDataX/Y/Z 0xE0475ADF/E7/EF
 *            GetGyroDataPitch/Yaw/Roll 0xE0475F43/57/6B -> 0xE04FB488/49A/4AC
 *   (0xE04C5216 clamps the int32 to [-32767,32767]; raw LSM6DSR is int16 anyway.)
 *
 * Canon's own logger (ISManager command table 0xE2319C00):
 *   StartGyroRec     0xE0476C0D  (RAM)
 *   StartGyroCardRec 0xE0476C41  (CSV to B:/GyroRec_<n>.csv)
 *   payload = { mode(1=Gyro,2=Accel), dumpnum, freqdiv(default 2), sh_flag }
 *   CSV headers: Num,Pitch,Yaw,Roll,SH1,SH2 | Num,X,Y,Z,SH1,SH2
 *   The call is EXPERIMENTAL and must be tested on the body; it auto-stops after
 *   dumpnum samples. Run from LiveView; file appears on the SD card as
 *   GyroRec_<n>.csv (canonical path B:/GyroRec_%ld.csv).
 *
 * The probe writes:
 *   ML/LOGS/GYRO_PROBE.CSV  us,gx,gy,gz,ax,ay,az,axr,ayr,azr  (raw counts)
 *       gx = Pitch (+0x44), gy = Yaw (+0x48), gz = Roll (+0x4C)
 *       ax/ay/az = +0xAE/B0/B2, axr/ayr/azr = AccelRaw +0xB4/B6/B8
 *       (hand this straight to scripts/gyro_to_mp4.py --format probe;
 *        raw counts need --gyro-scale / --accel-scale / axis mapping)
 *   ML/LOGS/GYRO_PROBE.LOG  summary + change-rate analysis
 *   ML/LOGS/ISBLK.BIN       0xD9005000..+0x600 raw snapshot
 *
 * Auto log on REC (gyro_probe.auto_rec=1, default): a "gyroauto" task arms the
 * capture whenever LiveView is up (rings, overwrite), freezes 1 s of pre-roll
 * when PROP_MVR_REC_START reaches 2, records REC state rows while recording,
 * and ~1.7 s after REC stops writes ML/LOGS/GYnnnn.CSV + SYnnnn.LOG (next
 * free nnnn).  No FIO/NotifyBox between arm and dump.  Buffer size:
 * gyro_probe.imu_kb (default 4096 KB = 262144 change samples); the summary
 * line in SYnnnn.LOG reports imu_dropped if a clip did not fit.
 *
 * Frame timestamps (gyro_probe.sync_fst=1, default): the IMU HPTimer ISR also
 * reads SensorDriverState->current_state (+0x1c) every tick and stores each
 * change as FST,<t>,<old>,<new> on the IMU clock.  Read-only (no pointer
 * swap, nothing added to INT-10h).  5->6 = LV readout done; the host derives
 * readout start = done - readout time (scripts/gyro_to_mp4.py --sync-mode fst).
 *
 * Sync mode (menu: Sync start/stop) — for Gyroflow ms-level alignment:
 *   - BEST source: minimal SensorDriverState spy (global *0x16030 -> state_object;
 *     events (5,9)=srdvLvCvobVD [readout start] and (5,10)=readout done, measured
 *     13.9 ms at 24/25/30p, 12.2 ms at 50/60p, 3.1 ms at 120p, 2.6 ms at 180p).
 *     Runs in INT-10h; only raw timer + ring, then calls the original transition;
 *     no cli/sti, no FIO, no vsync_func().  Logged as SENS,<t>,<old>,<input>,<new>.
 *     Disable with gyro_probe.sync_sensor=0 if the body asserts.
 *   - fallback: CBR_VSYNC (R8 software tick, needs ml_lv_tick_start; see below).
 *   - an HPTimer ISR at 125 us stores IMU change samples
 *     (absolute get_us_clock()-relative us + raw gyro/accel);
 *   - fallback CBR_VSYNC tick timestamps every LiveView frame tick (same clock).
 *     NOTE: on R8 CBR_VSYNC is a SOFTWARE tick (state-object.c ml_lv_tick_task:
 *     msleep(2) + fps accumulator), not hardware VSYNC; it only starts if
 *     ml_lv_tick_start() ran (raw LV or us).  Diagnostic only.
 *   - the real hardware frame events come from the SensorDriverState spy above;
 *     see analysis/SENSOR_STATE_SYNC.md and GYRO_VIDEO_SYNC.md.
 *   - the task also reads REC state every few ms via prop_read_int():
 *       PROP_MVR_REC_START 0x80030033 (0/1/2), PROP_REC_TIME 0x80030005,
 *       PROP_MVR_REC 0x80030002, PROP_SHOOTING_TYPE 0x80040004.
 *     (R8 ML's RECORDING is shooting_type==4 = Movie mode, NOT recording;
 *      see propvalues.c:338-345, so it cannot be used as a REC anchor.)
 *   - stop & dump writes ML/LOGS/GYRO_SYNC.CSV and ML/LOGS/SYNC.LOG.
 *   No FIO in CBR/task; all logging is RAM-only until the menu dump.
 *   SYNC.LOG format: VSYNC,<t_us> and REC,<t_us>,<ok33>,<v33>,<ok05>,<v05>,<ok02>,<v02>,<st>
 *   (t_us relative to sync start; same clock as GYRO_SYNC.CSV us).
 */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <config.h>
#include <stdio.h>
#include <string.h>
#include <timer.h>
#include <stdarg.h>
#include <fio-ml.h>
#include <propvalues.h>
#include <property.h>
#include <tasks.h>
#include <patch.h>

/* R8: CBR_VSYNC only ticks if ml_lv_tick_start() was called (raw_lv_enable or us).
 * Without raw LV (normal Canon MP4 recording) it does not run on its own. */
extern void ml_lv_tick_start(void);
extern int mmu_reserve_pages_for_patches(const struct patch *patches, uint32_t count);

#define IS_BLOCK        0xD9005000u
#define OFF_ACCEL_X     0xAE
#define OFF_ACCEL_Y     0xB0
#define OFF_ACCEL_Z     0xB2
#define OFF_ACCEL_X_RAW 0xB4
#define OFF_ACCEL_Y_RAW 0xB6
#define OFF_ACCEL_Z_RAW 0xB8
#define OFF_GYRO_PITCH  0x44
#define OFF_GYRO_YAW    0x48
#define OFF_GYRO_ROLL   0x4C

#define PROBE_CSV       "ML/LOGS/GYRO_PROBE.CSV"
#define PROBE_LOG       "ML/LOGS/GYRO_PROBE.LOG"
#define PROBE_ISBLK     "ML/LOGS/ISBLK.BIN"

static CONFIG_INT("gyro_probe.ms",   gp_ms,   500);   /* sample window, ms       */
static CONFIG_INT("gyro_probe.us",   gp_us,   50);    /* target sample period us */
static CONFIG_INT("gyro_probe.n",    gp_n,    200);   /* Canon GyroRec dumpnum   */
static CONFIG_INT("gyro_probe.div",  gp_div,  2);     /* Canon GyroRec freqdiv   */
static CONFIG_INT("gyro_probe.flag", gp_flag, 1);     /* Canon GyroRec SH flag   */
static CONFIG_INT("gyro_probe.sync_us", gp_sync_us, 125); /* HPTimer IMU sample period (us) */
static CONFIG_INT("gyro_probe.sync_sensor", gp_sync_sensor, 1); /* 1 = SensorDriverState spy (true HW readout events); 0 = skip */
static CONFIG_INT("gyro_probe.sync_eis", gp_sync_eis, 0);       /* 1 = capture EIS timer callbacks (EISSyncTimer0/1) */
static CONFIG_INT("gyro_probe.force_eis", gp_force_eis, 0);     /* 1 = force EIS timers on (gate=0 + EIS start) without Digital IS output; sync only */
static CONFIG_INT("gyro_probe.auto_rec", gp_auto_rec, 1);       /* 1 = arm in LiveView (1 s pre-roll ring), freeze on REC, dump GYnnnn.CSV/SYnnnn.LOG after REC stops */
static CONFIG_INT("gyro_probe.sync_fst", gp_sync_fst, 1);       /* 1 = poll SensorDriverState current_state in the IMU ISR (read-only, no hook) -> FST rows */
static CONFIG_INT("gyro_probe.imu_kb", gp_imu_kb, 4096);        /* IMU buffer in KB (16 B/sample, rounded down to 2^n; halves until malloc succeeds) */

static int logf_append(const char *path, const char *text)
{
    FILE *f = FIO_CreateFileOrAppend(path);
    if (!f) return -1;
    FIO_WriteFile(f, text, strlen(text));
    FIO_CloseFile(f);
    return 0;
}

static void gp_logf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logf_append(PROBE_LOG, buf);
}

static inline int16_t rd_i16(uint32_t addr)
{
    return *(volatile int16_t *)addr;
}

static inline int32_t rd_i32(uint32_t addr)
{
    return *(volatile int32_t *)addr;
}

static inline int16_t clamp16(int32_t v)
{
    if (v > 32767) return 32767;
    if (v < -32767) return -32767;
    return (int16_t)v;
}

struct imu_sample {
    int16_t ax, ay, az;
    int16_t axr, ayr, azr;   /* AccelRaw (+0xB4/B6/B8) */
    int16_t gp, gy, gr;
};

static void read_imu(struct imu_sample *s)
{
    s->ax = rd_i16(IS_BLOCK + OFF_ACCEL_X);
    s->ay = rd_i16(IS_BLOCK + OFF_ACCEL_Y);
    s->az = rd_i16(IS_BLOCK + OFF_ACCEL_Z);
    s->axr = rd_i16(IS_BLOCK + OFF_ACCEL_X_RAW);
    s->ayr = rd_i16(IS_BLOCK + OFF_ACCEL_Y_RAW);
    s->azr = rd_i16(IS_BLOCK + OFF_ACCEL_Z_RAW);
    s->gp = clamp16(rd_i32(IS_BLOCK + OFF_GYRO_PITCH));
    s->gy = clamp16(rd_i32(IS_BLOCK + OFF_GYRO_YAW));
    s->gr = clamp16(rd_i32(IS_BLOCK + OFF_GYRO_ROLL));
}

/* ---------------------------------------------------------------- snapshot */

static void gyro_snapshot(void *priv, int delta)
{
    (void)priv; (void)delta;
    uint8_t *buf = malloc(0x600);
    if (!buf) { NotifyBox(2500, "gyroprb: no memory"); return; }

    for (uint32_t i = 0; i < 0x600; i++)
        buf[i] = *(volatile uint8_t *)(IS_BLOCK + i);

    FILE *f = FIO_CreateFile(PROBE_ISBLK);
    if (f)
    {
        for (uint32_t off = 0; off < 0x600; off += 256)
            FIO_WriteFile(f, buf + off, 256);
        FIO_CloseFile(f);
    }
    free(buf);

    struct imu_sample s;
    read_imu(&s);
    gp_logf("SNAP accel=(%d,%d,%d) accel_raw=(%d,%d,%d) gyro_pitch=%d yaw=%d roll=%d raw[pitch]=%d raw[yaw]=%d raw[roll]=%d\n",
            s.ax, s.ay, s.az, s.axr, s.ayr, s.azr, s.gp, s.gy, s.gr,
            (int)rd_i32(IS_BLOCK + OFF_GYRO_PITCH),
            (int)rd_i32(IS_BLOCK + OFF_GYRO_YAW),
            (int)rd_i32(IS_BLOCK + OFF_GYRO_ROLL));

    char b[256];
    snprintf(b, sizeof(b), "A(%d,%d,%d) G(%d,%d,%d)\nISBLK.BIN written", s.ax, s.ay, s.az, s.gp, s.gy, s.gr);
    NotifyBox(3000, "%s", b);
}

/* ------------------------------------------------------------ timed sample */

struct stats {
    int n;
    int a_chg, g_chg, any_chg;
    int a_distinct, g_distinct;
    uint64_t last_any_us;
    uint64_t dsum_us;
    int dcount;
    uint64_t min_d_us, max_d_us;
};

/* Busy-poll the IS block for gp_ms and log ~1 sample per gp_us.  No FIO inside
 * the loop: everything is buffered in RAM and written once at the end, so the
 * timestamps are clean.  The change counts show how often the block updates
 * (sensor ODR / IS update rate) independent of the polling rate. */
static void gyro_sample(void *priv, int delta)
{
    (void)priv; (void)delta;
    if (!lv) { NotifyBox(2500, "Go to LiveView first"); return; }
    int ms = gp_ms;
    int us = gp_us;
    if (ms < 50) ms = 50;
    if (ms > 2000) ms = 2000;
    if (us < 20) us = 20;
    if (us > 1000) us = 1000;
    uint32_t dur = (uint32_t)ms * 1000u;
    uint32_t max_rows = dur / (uint32_t)us + 256u;
    if (max_rows > 16000u) max_rows = 16000u;
    if (us < (int)(dur / max_rows)) us = (int)(dur / max_rows) + 1;

    size_t cap = (size_t)max_rows * 64 + 4096;
    char *buf = malloc(cap);
    if (!buf) { NotifyBox(2500, "gyroprb: no memory"); return; }
    size_t len = 0;
    len += snprintf(buf + len, cap - len, "us,gx,gy,gz,ax,ay,az,axr,ayr,azr\n");

    struct imu_sample prev, cur;
    read_imu(&prev);
    struct stats st;
    memset(&st, 0, sizeof(st));
    st.min_d_us = ~(uint64_t)0;
    int a_min=prev.ax,a_max=prev.ax, g_min=prev.gp,g_max=prev.gp;

    uint64_t t0 = get_us_clock();
    uint64_t next = t0;
    while (len + 96 < cap)
    {
        uint64_t now = get_us_clock();
        if (now < next) continue;            /* busy wait for next slot */
        uint64_t rel = now - t0;
        if (rel >= dur) break;
        read_imu(&cur);
        len += snprintf(buf + len, cap - len, "%llu,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                        (unsigned long long)rel, cur.gp, cur.gy, cur.gr,
                        cur.ax, cur.ay, cur.az, cur.axr, cur.ayr, cur.azr);
        st.n++;

        if (cur.ax != prev.ax || cur.ay != prev.ay || cur.az != prev.az)
        {
            st.a_chg++;
            if (cur.ax < a_min) a_min = cur.ax;
            if (cur.ax > a_max) a_max = cur.ax;
        }
        int gchanged = (cur.gp != prev.gp || cur.gy != prev.gy || cur.gr != prev.gr);
        if (gchanged)
        {
            st.g_chg++;
            if (cur.gp < g_min) g_min = cur.gp;
            if (cur.gp > g_max) g_max = cur.gp;
        }
        if (cur.ax != prev.ax || cur.ay != prev.ay || cur.az != prev.az || gchanged)
        {
            st.any_chg++;
            if (st.last_any_us)
            {
                uint64_t d = rel - st.last_any_us;
                st.dsum_us += d;
                st.dcount++;
                if (d < st.min_d_us) st.min_d_us = d;
                if (d > st.max_d_us) st.max_d_us = d;
            }
            st.last_any_us = rel;
        }
        prev = cur;
        next += (uint64_t)us;
        if (next < now) next = now;          /* fell behind: resync */
    }

    /* consume remaining duration? no: loop stopped at dur; write file now */
    FILE *f = FIO_CreateFile(PROBE_CSV);
    if (f)
    {
        for (size_t off = 0; off < len; off += 4096)
        {
            size_t chunk = len - off;
            if (chunk > 4096) chunk = 4096;
            FIO_WriteFile(f, buf + off, chunk);
        }
        FIO_CloseFile(f);
    }
    free(buf);

    uint64_t avg_d = st.dcount ? st.dsum_us / (uint64_t)st.dcount : 0;
    gp_logf("SAMPLE ms=%d target_us=%d samples=%d accel_changes=%d gyro_changes=%d any_changes=%d "
            "avg_change_period_us=%llu min=%llu max=%llu ax_range=[%d,%d] gp_range=[%d,%d]\n",
            ms, us, st.n, st.a_chg, st.g_chg, st.any_chg,
            (unsigned long long)avg_d,
            (unsigned long long)(st.dcount ? st.min_d_us : 0),
            (unsigned long long)(st.dcount ? st.max_d_us : 0),
            a_min, a_max, g_min, g_max);

    NotifyBox(3000, "IMU %d smp, chg A=%d G=%d", st.n, st.a_chg, st.g_chg);
}

/* ---------------------------------------------- Canon hidden GyroRec logger */

/* EXPERIMENTAL: calls Canon's ISManager StartGyroCardRec handler with
 * {mode=1 Gyro | 2 Accel, dumpnum, freqdiv, sh_flag}.  Canon writes
 * B:/GyroRec_<n>.csv after dumpnum samples and auto-stops.
 * If the handler is not in the expected state, reboot restores everything. */
static void gyro_canon_start(int mode)
{
    if (!lv) { NotifyBox(2500, "Go to LiveView first"); return; }
    int n = gp_n;
    int div = gp_div;
    int sh = gp_flag;
    if (n < 1) n = 1;
    if (n > 20000) n = 20000;
    if (div < 0) div = 0;

    uint32_t args[4] = { (uint32_t)mode, (uint32_t)n, (uint32_t)div, (uint32_t)(sh ? 1 : 0) };
    uint32_t before_244 = *(volatile uint32_t *)(IS_BLOCK + 0x244);
    uint32_t before_2b8 = *(volatile uint32_t *)(IS_BLOCK + 0x2b8);
    int (*start)(uint32_t *) = (int (*)(uint32_t *))(0xE0476C40u | 1u);
    gp_logf("CANON start mode=%d n=%d div=%d sh=%d before[244]=%u [2b8]=%u\n",
            mode, n, div, sh, before_244, before_2b8);
    int rc = start(args);
    uint32_t after_244 = *(volatile uint32_t *)(IS_BLOCK + 0x244);
    uint32_t after_2b8 = *(volatile uint32_t *)(IS_BLOCK + 0x2b8);
    gp_logf("CANON start rc=%d after[244]=%u [2b8]=%u file_no=%u\n",
            rc, after_244, after_2b8, *(volatile uint32_t *)(0x000052C4u + 0x38));
    NotifyBox(5000, "GyroRec mode=%d n=%d div=%d rc=%d\ncheck GyroRec_*.csv", mode, n, div, rc);
}

static void gyro_canon_gyro(void *p, int d)  { (void)p; (void)d; gyro_canon_start(1); }
static void gyro_canon_accel(void *p, int d) { (void)p; (void)d; gyro_canon_start(2); }


/* =============================== sync mode =============================== */
#define SYNC_IMU_MIN     8192u     /* smallest IMU buffer we accept (samples) */
#define SYNC_FST_MAX     32768u    /* power of 2; ~3 state changes/frame -> ~7 min at 25p */
#define SYNC_PREROLL_US  1000000u  /* auto_rec: keep this much IMU/FST before REC start */
#define SYNC_VSYNC_MAX   6000u     /* 2 min at 50 fps */
#define SYNC_REC_MAX     4096u
#define SYNC_SENS_MAX    32768u

/* R8 SensorDriverState: global at 0x16030 -> struct state_object (see
 * platform/R8.150/include/platform/state-object.h).  Every sensor frame was
 * measured to pass (5,9)=srdvLvCvobVD -> (5,13) -> (5,14) -> (5,10)=readout
 * done -> (6,11); (5,10)-(5,9) is the real readout time.  ML's state-object
 * spy is disabled in core because its heavy vsync_func() ran inside INT-10h;
 * this spy is minimal: raw timer + ring only, then call the original transition. */
#define R8_SENSOR_DRIVER_STATE_GLOBAL 0x16030u
struct r8_state_object {
    const char *type;
    const char *name;
    uint32_t auto_sequence;
    void *state_transition;   /* +0x0c */
    void *state_matrix;       /* +0x10 */
    uint32_t max_inputs;      /* +0x14 */
    uint32_t max_states;      /* +0x18 */
    uint32_t current_state;   /* +0x1c */
};
typedef int (*r8_state_transition_fn)(void *self, void *x, uint32_t input, void *z, void *t);

struct sync_sens {
    uint32_t t_us;
    uint16_t old_state;
    uint16_t input;
    uint16_t new_state;
    int16_t  gx, gy, gz;      /* gyro snapshot at this readout event (Pitch/Yaw/Roll) */
};

static struct r8_state_object *sensor_obj;
static r8_state_transition_fn sensor_orig;
static volatile int sensor_installed;
static struct sync_sens *sync_sens;
static volatile uint32_t sync_sens_n;

/* EIS timer hook: EISSyncTimer0CBR 0xE0A0E2F6 / EISSyncTimer1CBR 0xE0A0E4B8.
 * Both prologues are 8 bytes: push.w {r1-r8,sb,lr}; mov r8,r1; mov r7,r0.
 * We replace them with ldr.w pc,[pc,#0] + &ARM trampoline (MMU page patch,
 * installed once at MODULE_INIT while LV is off), replay the prologue, log
 * {t_us, id, phase (0x502c+0x74), slice (0xD9005068), last_expiry, gyro}, then
 * resume the original body.  No cli/sti/FIO in the callback. */
#define EIS0_HOOK_ADDR 0xE0A0E2F6u
#define EIS1_HOOK_ADDR 0xE0A0E4B8u
#define EIS_HOOK_W0_OLD 0x43FEE92Du   /* push.w {r1-r8,sb,lr} */
#define EIS_HOOK_W1_OLD 0x46074688u   /* mov r8,r1 ; mov r7,r0 */
/* EIS0 (0xE0A0E2F6) is 2 mod 4: ldr.w pc,[pc,#0] would read the literal at
 * Align(PC,4) = EIS0+2, i.e. the middle of our own words.  [pc,#2] reads EIS0+4,
 * the second patched word (same +2 rule as patch_mmu.c for 2-mod-4 sites). */
#define EIS0_HOOK_W0_NEW 0xF002F8DFu  /* ldr.w pc,[pc,#2] */
#define EIS1_HOOK_W0_NEW 0xF000F8DFu  /* ldr.w pc,[pc,#0] (EIS1 is 0 mod 4) */
#define EIS0_RESUME_ADDR 0xE0A0E2FEu
#define EIS1_RESUME_ADDR 0xE0A0E4C0u
#define EIS_STATE_ADDR  0x0000502Cu
#define EIS_PHASE_OFF   0x74u
#define EIS_SLICE_ADDR  0xD9005068u
#define SYNC_EIS_MAX    32768u

struct sync_eis {
    uint32_t t_us;
    uint32_t last_expiry;
    uint8_t  id;
    uint8_t  phase;
    uint16_t slice;
    int16_t  gx, gy, gz;
};

static struct sync_eis *sync_eis;
static volatile uint32_t sync_eis_n;
static volatile uint32_t eis_last_timer, eis_us_acc;
static volatile int eis_hook_rc = -99;    /* 1 installed, <0 failure, -99 not tried */
static volatile uint32_t sensor_last_timer, sensor_us_acc;

struct sync_imu {
    uint32_t t_us;
    int16_t ax, ay, az;
    int16_t gp, gy, gr;
};

struct sync_rec {
    uint32_t t_us;
    uint8_t  ok33, ok05, ok02;
    int32_t  v33, v05, v02, st;
};

static struct sync_imu *sync_imu;
static struct sync_rec *sync_rec;
static volatile uint32_t *sync_vsync;
static volatile uint32_t sync_imu_n, sync_vsync_n, sync_rec_n, sync_imu_drop;
static volatile int sync_active, sync_stop, sync_done;
static volatile uint64_t sync_t0;
static volatile uint32_t sync_overruns;
static void *sync_task_id;
static struct imu_sample sync_prev;
static int sync_have_prev;
static volatile uint32_t sync_imu_last_timer; /* GET_DIGIC_TIMER() 20-bit */
static volatile uint64_t sync_imu_us_acc;     /* relative us, extended in ISR */

/* Frame-state (FST) capture: the IMU ISR reads SensorDriverState->current_state
 * (+0x1c) every tick and stores each change with the same timestamp clock as
 * the IMU rows.  Pure memory read: no pointer swap, nothing runs in INT-10h.
 * Per-frame cycle measured earlier with the spy (SENSOR_STATE_SYNC.md):
 * 7 -(8)-> 5 -(9,13,14)-> 5 -(10 = readout done)-> 6 -(11)-> 7, so the
 * 5->6 change marks LV readout done; readout start = done - readout time. */
struct sync_fst {
    uint32_t t_us;
    uint8_t  old_state, new_state;
    uint16_t pad;
};
static struct sync_fst *sync_fst;
static volatile uint32_t sync_fst_n, sync_fst_drop;
static volatile uint32_t *volatile fst_state_ptr;   /* NULL = FST off */
static volatile uint32_t fst_last;

/* Buffers are rings indexed with a power-of-2 mask.  sync_hold=0: overwrite
 * (pre-roll while armed); sync_hold=1: keep everything from *_floor, drop
 * new samples when full (manual mode starts with hold=1, floor=0). */
static uint32_t sync_imu_cap, sync_imu_mask;
static volatile int sync_hold;
static volatile uint32_t imu_floor, fst_floor;
static volatile int sync_quiet;               /* auto mode: no FIO/NotifyBox until dump */
static volatile int sync_task_running;

/* EIS timer capture: ARM C, minimal.  Called from the ARM trampolines with
 * original r0 (last_expiry) and r1 (arg) saved.  Runs in HPTimer ISR context:
 * raw timer extension + phase/slice/gyro reads + ring write only. */
static void __attribute__((used, noinline, target("arm")))
eis_timer_capture_c(int id, uint32_t last_expiry, uint32_t arg, uint32_t lr)
{
    (void)arg;
    uint32_t tv = GET_DIGIC_TIMER();
    uint32_t delta = (tv - eis_last_timer) & (DIGIC_TIMER_MAX - 1);
    eis_last_timer = tv;
    eis_us_acc += delta;
    if (!sync_active || !sync_eis || !gp_sync_eis) return;
    if (sync_eis_n >= SYNC_EIS_MAX) return;

    struct sync_eis *r = &sync_eis[sync_eis_n++];
    struct imu_sample s;
    read_imu(&s);
    r->t_us = eis_us_acc;
    r->last_expiry = last_expiry;
    r->id = (uint8_t)id;
    r->phase = (uint8_t)*(volatile uint32_t *)(uintptr_t)(EIS_STATE_ADDR + EIS_PHASE_OFF);
    r->slice = (uint16_t)*(volatile uint16_t *)(uintptr_t)EIS_SLICE_ADDR;
    r->gx = s.gp; r->gy = s.gy; r->gz = s.gr;
    (void)lr;
}

/* ARM trampolines: replay push {r1-r8,sb,lr}; save r0-r3; call C; restore
 * original r0/r1 into r7/r8; resume original body at +8 in Thumb state. */
static void __attribute__((naked, target("arm"))) eis_timer0_hook_arm(void)
{
    __asm__ volatile(
        "push {r1-r8, r9, lr}\n"
        "push {r0-r3}\n"
        "ldr r1, [sp]\n"              /* original last_expiry */
        "ldr r2, [sp, #4]\n"          /* original arg */
        "mov r3, lr\n"                /* caller return */
        "mov r0, #0\n"                /* id 0 */
        "bl eis_timer_capture_c\n"
        "pop {r0-r3}\n"
        "mov r8, r1\n"
        "mov r7, r0\n"
        "mov r12, #0xE0000000\n"
        "orr r12, r12, #0x00A00000\n"
        "orr r12, r12, #0x0000E200\n"
        "orr r12, r12, #0x000000FE\n"
        "orr r12, r12, #1\n"          /* 0xE0A0E2FE | Thumb */
        "bx r12\n"
    );
}

static void __attribute__((naked, target("arm"))) eis_timer1_hook_arm(void)
{
    __asm__ volatile(
        "push {r1-r8, r9, lr}\n"
        "push {r0-r3}\n"
        "ldr r1, [sp]\n"
        "ldr r2, [sp, #4]\n"
        "mov r3, lr\n"
        "mov r0, #1\n"
        "bl eis_timer_capture_c\n"
        "pop {r0-r3}\n"
        "mov r8, r1\n"
        "mov r7, r0\n"
        "mov r12, #0xE0000000\n"
        "orr r12, r12, #0x00A00000\n"
        "orr r12, r12, #0x0000E400\n"
        "orr r12, r12, #0x000000C0\n"
        "orr r12, r12, #1\n"          /* 0xE0A0E4C0 | Thumb */
        "bx r12\n"
    );
}

static int eis_hook_install(void)
{
    if (!gp_sync_eis) { eis_hook_rc = -1; return -1; }
    if (eis_hook_rc != -99) return eis_hook_rc;
    uint32_t a0 = *(volatile uint32_t *)(uintptr_t)EIS0_HOOK_ADDR;
    uint32_t a1 = *(volatile uint32_t *)(uintptr_t)(EIS0_HOOK_ADDR + 4);
    uint32_t b0 = *(volatile uint32_t *)(uintptr_t)EIS1_HOOK_ADDR;
    uint32_t b1 = *(volatile uint32_t *)(uintptr_t)(EIS1_HOOK_ADDR + 4);
    if (a0 != EIS_HOOK_W0_OLD || a1 != EIS_HOOK_W1_OLD ||
        b0 != EIS_HOOK_W0_OLD || b1 != EIS_HOOK_W1_OLD)
    {
        eis_hook_rc = -4;
        return -4;
    }
    struct patch ps[4];
    memset(ps, 0, sizeof(ps));
    ps[0].addr = (uint8_t *)(uintptr_t)EIS0_HOOK_ADDR;
    ps[0].old_value = EIS_HOOK_W0_OLD; ps[0].new_value = EIS0_HOOK_W0_NEW;
    ps[0].size = 4; ps[0].is_instruction = 1; ps[0].keep_rom_memtype = 1;
    ps[0].description = "gyroprb: EIS timer0 ldr.w pc";
    ps[1].addr = (uint8_t *)(uintptr_t)(EIS0_HOOK_ADDR + 4);
    ps[1].old_value = EIS_HOOK_W1_OLD; ps[1].new_value = (uint32_t)(uintptr_t)&eis_timer0_hook_arm;
    ps[1].size = 4; ps[1].is_instruction = 0; ps[1].keep_rom_memtype = 1;
    ps[1].description = "gyroprb: EIS timer0 target";
    ps[2].addr = (uint8_t *)(uintptr_t)EIS1_HOOK_ADDR;
    ps[2].old_value = EIS_HOOK_W0_OLD; ps[2].new_value = EIS1_HOOK_W0_NEW;
    ps[2].size = 4; ps[2].is_instruction = 1; ps[2].keep_rom_memtype = 1;
    ps[2].description = "gyroprb: EIS timer1 ldr.w pc";
    ps[3].addr = (uint8_t *)(uintptr_t)(EIS1_HOOK_ADDR + 4);
    ps[3].old_value = EIS_HOOK_W1_OLD; ps[3].new_value = (uint32_t)(uintptr_t)&eis_timer1_hook_arm;
    ps[3].size = 4; ps[3].is_instruction = 0; ps[3].keep_rom_memtype = 1;
    ps[3].description = "gyroprb: EIS timer1 target";

    int rsv = mmu_reserve_pages_for_patches(ps, 4);
    int rc = apply_patches(ps, 4);
    if (rc != 0 || rsv != 0)
    {
        eis_hook_rc = rc ? -10 - rc : -20;
        return eis_hook_rc;
    }
    if (*(volatile uint32_t *)(uintptr_t)EIS0_HOOK_ADDR != EIS0_HOOK_W0_NEW ||
        *(volatile uint32_t *)(uintptr_t)EIS1_HOOK_ADDR != EIS1_HOOK_W0_NEW)
    {
        eis_hook_rc = -5;
        return -5;
    }
    eis_hook_rc = 1;
    return 1;
}

/* Minimal read-only SensorDriverState spy: runs in Canon's INT-10h state
 * transition context.  ONLY reads the 20-bit timer + ring; no cli/sti, no FIO,
 * no logging, no vsync_func()/CBR calls.  old_state/readout events are
 * (5,9)=srdvLvCvobVD and (5,10)=LV readout done.  */
static int FAST sensor_spy(void *self, void *x, uint32_t input, void *z, void *t)
{
    uint32_t tv = GET_DIGIC_TIMER();
    uint32_t delta = (tv - sensor_last_timer) & (DIGIC_TIMER_MAX - 1);
    sensor_last_timer = tv;
    sensor_us_acc += delta;

    uint32_t old = sensor_obj ? (uint32_t)*(volatile uint32_t *)((uint8_t *)sensor_obj + 0x1c) : 0;
    int ret = sensor_orig ? sensor_orig(self, x, input, z, t) : 0;

    if (sync_active && sensor_installed && self == (void *)sensor_obj && old == 5 &&
        (input == 9 || input == 10 || input == 13 || input == 14))
    {
        if (sync_sens_n < SYNC_SENS_MAX)
        {
            struct sync_sens *r = &sync_sens[sync_sens_n++];
            struct imu_sample s;
            read_imu(&s);
            r->t_us = sensor_us_acc;
            r->old_state = (uint16_t)old;
            r->input = (uint16_t)input;
            r->new_state = (uint16_t)*(volatile uint32_t *)((uint8_t *)sensor_obj + 0x1c);
            r->gx = s.gp; r->gy = s.gy; r->gz = s.gr;
        }
    }
    return ret;
}

static int sensor_install(void)
{
    if (!gp_sync_sensor) return 0;
    if (sensor_installed) return 1;
    uint32_t p = *(volatile uint32_t *)(uintptr_t)R8_SENSOR_DRIVER_STATE_GLOBAL;
    if (p < 0x01000000u || p >= 0x80000000u) return 0;
    struct r8_state_object *o = (struct r8_state_object *)(uintptr_t)p;
    const char *type = *(const char **)(uintptr_t)o;
    if ((uint32_t)(uintptr_t)type < 0xE0000000u || strcmp(type, "StateObject") != 0) return 0;
    void *orig = *(void **)((uint8_t *)o + 0x0c);
    if (!orig || orig == (void *)sensor_spy) return 0;
    sensor_obj = o;
    sensor_orig = (r8_state_transition_fn)orig;
    *(void **)((uint8_t *)o + 0x0c) = (void *)sensor_spy;
    sensor_last_timer = GET_DIGIC_TIMER();
    sensor_us_acc = 0;
    sensor_installed = 1;
    if (!sync_quiet) gp_logf("SYNC sensor spy installed: obj=%08X orig=%08X state=%u inputs=%u states=%u\n",
            (unsigned)p, (unsigned)(uintptr_t)orig,
            (unsigned)*(volatile uint32_t *)((uint8_t *)o + 0x1c),
            (unsigned)*(volatile uint32_t *)((uint8_t *)o + 0x14),
            (unsigned)*(volatile uint32_t *)((uint8_t *)o + 0x18));
    return 1;
}

static void sensor_restore(void)
{
    if (!sensor_installed || !sensor_obj || !sensor_orig) return;
    *(void **)((uint8_t *)sensor_obj + 0x0c) = (void *)sensor_orig;
    sensor_installed = 0;
    if (!sync_quiet) gp_logf("SYNC sensor spy restored: obj=%08X orig=%08X\n",
            (unsigned)(uintptr_t)sensor_obj, (unsigned)(uintptr_t)sensor_orig);
}

/* CBR_VSYNC: timestamp each LiveView frame.  RAM only; no FIO/locks. */
static unsigned int gyro_sync_vsync_cbr(unsigned int ctx)
{
    (void)ctx;
    if (sync_active && !sync_quiet && sync_vsync && sync_vsync_n < SYNC_VSYNC_MAX)
    {
        uint32_t t = (uint32_t)(get_us_clock() - sync_t0);
        sync_vsync[sync_vsync_n++] = t;
    }
    return 0;
}

/* High-rate IMU sampler: HPTimer ISR at gyro_probe.sync_us (default 125 us = 8 kHz).
 * ISR context: only get_us_clock() + shmem reads + ring write; never FIO/prop.
 * Store a sample only when any gyro/accel value changes (so the CSV is the
 * change stream, timestamped by the poll where the new value was first seen;
 * timestamp error is within one sample period). */
static void FAST sync_imu_overrun(int last_expiry, void *unused);

static void FAST sync_imu_cbr(int last_expiry, void *unused)
{
    (void)unused;
    if (!sync_active) return;
    int period = gp_sync_us;
    if (period < 50) period = 50;
    if (period > 1000) period = 1000;
    SetHPTimerNextTick(last_expiry, period, sync_imu_cbr, sync_imu_overrun, 0);

    /* Do NOT call get_us_clock() here: it uses cli()/sti() (shoot.c:398-413)
     * and this is HPTimer interrupt context.  Extend the same 20-bit 1 us
     * DIGIC timer (0xC0242014) manually instead. */
    uint32_t tv = GET_DIGIC_TIMER();
    uint32_t delta = (tv - sync_imu_last_timer) & (DIGIC_TIMER_MAX - 1);
    sync_imu_last_timer = tv;
    sync_imu_us_acc += delta;
    uint64_t now = sync_imu_us_acc;

    volatile uint32_t *fsp = fst_state_ptr;
    if (fsp)
    {
        uint32_t st = *fsp;
        if (st != fst_last)
        {
            uint32_t fn = sync_fst_n;
            if (sync_hold && fn - fst_floor >= SYNC_FST_MAX)
                sync_fst_drop++;
            else
            {
                struct sync_fst *fr = &sync_fst[fn & (SYNC_FST_MAX - 1u)];
                fr->t_us = (uint32_t)now;
                fr->old_state = (uint8_t)fst_last;
                fr->new_state = (uint8_t)st;
                sync_fst_n = fn + 1;
            }
            fst_last = st;
        }
    }

    struct imu_sample cur;
    read_imu(&cur);
    if (!sync_have_prev ||
        cur.ax != sync_prev.ax || cur.ay != sync_prev.ay || cur.az != sync_prev.az ||
        cur.gp != sync_prev.gp || cur.gy != sync_prev.gy || cur.gr != sync_prev.gr)
    {
        uint32_t in = sync_imu_n;
        if (sync_hold && in - imu_floor >= sync_imu_cap)
        {
            sync_imu_drop++;
        }
        else
        {
            struct sync_imu *p = &sync_imu[in & sync_imu_mask];
            p->t_us = (uint32_t)now;
            p->ax = cur.ax; p->ay = cur.ay; p->az = cur.az;
            p->gp = cur.gp; p->gy = cur.gy; p->gr = cur.gr;
            sync_imu_n = in + 1;
        }
        sync_prev = cur;
        sync_have_prev = 1;
    }
}

static void FAST sync_imu_overrun(int last_expiry, void *unused)
{
    (void)unused;
    sync_overruns++;
    if (sync_active)
        SetHPTimerAfterNow((gp_sync_us < 50) ? 50 : (gp_sync_us > 1000 ? 1000 : gp_sync_us),
                           sync_imu_cbr, sync_imu_overrun, 0);
}

/* REC-state poller.  Runs in a normal task (prop_read_int is a synchronous
 * PropMgr message and may block for ms); it does NOT sample IMU, so its
 * blocking never creates IMU gaps.  Every row is timestamped before the reads. */
/* One REC-state poll (task context only).  Returns 2 = recording,
 * 1 = MVR_REC_START==1, 0 = idle, -1 = no property readable. */
static int rec_poll(struct sync_rec *r)
{
    int v33 = 0, v05 = 0, v02 = 0, st = 0;
    uint64_t t_start = get_us_clock();
    r->ok33 = (uint8_t)prop_read_int(PROP_MVR_REC_START, &v33);
    r->v33 = v33;
    r->ok05 = (uint8_t)prop_read_int(PROP_REC_TIME, &v05);
    r->v05 = v05;
    r->ok02 = (uint8_t)prop_read_int(PROP_MVR_REC, &v02);
    r->v02 = v02;
    prop_read_int(PROP_SHOOTING_TYPE, &st);
    r->st = st;
    r->t_us = (uint32_t)(t_start - sync_t0);

    if (r->ok33) return (v33 >= 2) ? 2 : (v33 == 1 ? 1 : 0);
    /* PROP_REC_TIME is "time remaining" (non-zero while idle too), so it is
     * logged but never used as a REC state. */
    if (r->ok02) return (v02 != 0) ? 2 : 0;
    return -1;
}

/* auto_rec poll: one PropMgr message (MVR_REC_START) per call instead of four. */
static int rec_poll_fast(struct sync_rec *r)
{
    int v33 = 0;
    uint64_t t_start = get_us_clock();
    memset(r, 0, sizeof(*r));
    r->ok33 = (uint8_t)prop_read_int(PROP_MVR_REC_START, &v33);
    r->v33 = v33;
    r->t_us = (uint32_t)(t_start - sync_t0);
    if (!r->ok33) return -1;
    return (v33 >= 2) ? 2 : (v33 == 1 ? 1 : 0);
}

static void sync_rec_task(void *arg)
{
    (void)arg;
    int last_state = -1;
    uint32_t last_rec_t = 0;

    while (!sync_stop)
    {
        struct sync_rec r;
        int state = rec_poll(&r);

        if (r.t_us - last_rec_t >= 100000u || state != last_state)
        {
            if (sync_rec_n < SYNC_REC_MAX) sync_rec[sync_rec_n++] = r;
            last_rec_t = r.t_us;
            last_state = state;
        }
        msleep(5);
    }
    sync_done = 1;
    sync_task_running = 0;
}

static int sync_alloc(void)
{
    if (!sync_imu)
    {
        uint32_t kb = (gp_imu_kb > 0) ? (uint32_t)gp_imu_kb : 4096u;
        uint32_t want = kb * 1024u / sizeof(struct sync_imu);
        uint32_t cap = SYNC_IMU_MIN;
        while (cap * 2u <= want && cap < (1u << 24)) cap *= 2u;
        while (cap >= SYNC_IMU_MIN)
        {
            sync_imu = malloc(cap * sizeof(struct sync_imu));
            if (sync_imu) break;
            cap /= 2u;
        }
        if (sync_imu) { sync_imu_cap = cap; sync_imu_mask = cap - 1u; }
    }
    if (!sync_rec) sync_rec = malloc(SYNC_REC_MAX * sizeof(struct sync_rec));
    if (!sync_vsync) sync_vsync = malloc(SYNC_VSYNC_MAX * sizeof(uint32_t));
    if (!sync_fst) sync_fst = malloc(SYNC_FST_MAX * sizeof(struct sync_fst));
    if (gp_sync_sensor && !sync_sens) sync_sens = malloc(SYNC_SENS_MAX * sizeof(struct sync_sens));
    if (gp_sync_eis && !sync_eis) sync_eis = malloc(SYNC_EIS_MAX * sizeof(struct sync_eis));
    return sync_imu && sync_rec && sync_vsync && sync_fst &&
           (!gp_sync_sensor || sync_sens) && (!gp_sync_eis || sync_eis);
}

/* &SensorDriverState->current_state, validated like sensor_install(); NULL if not found. */
static volatile uint32_t *fst_resolve(void)
{
    uint32_t p = *(volatile uint32_t *)(uintptr_t)R8_SENSOR_DRIVER_STATE_GLOBAL;
    if (p < 0x01000000u || p >= 0x80000000u || (p & 3u)) return 0;
    const char *type = *(const char **)(uintptr_t)p;
    if ((uint32_t)(uintptr_t)type < 0xE0000000u || strcmp(type, "StateObject") != 0) return 0;
    uint32_t max_states = *(volatile uint32_t *)(uintptr_t)(p + 0x18u);
    uint32_t cur = *(volatile uint32_t *)(uintptr_t)(p + 0x1cu);
    if (max_states == 0 || max_states > 255u || cur >= max_states) return 0;
    return (volatile uint32_t *)(uintptr_t)(p + 0x1cu);
}

/* quiet=1 (auto_rec): ring/pre-roll mode, no FIO, no NotifyBox, no REC task,
 * no CBR_VSYNC tick, no force_eis.  Returns 0 on success, <0 on failure. */
static int sync_start_impl(int quiet)
{
    if (!lv) return -1;
    if (sync_active) return -2;
    if (!sync_alloc()) return -3;

    sync_imu_n = sync_vsync_n = sync_rec_n = sync_imu_drop = sync_overruns = 0;
    sync_sens_n = 0;
    sync_eis_n = 0;
    sync_fst_n = sync_fst_drop = 0;
    imu_floor = fst_floor = 0;
    sync_hold = quiet ? 0 : 1;
    sync_quiet = quiet;
    fst_state_ptr = gp_sync_fst ? fst_resolve() : 0;
    fst_last = fst_state_ptr ? *fst_state_ptr : 0;
    eis_last_timer = GET_DIGIC_TIMER();
    eis_us_acc = 0;
    sync_have_prev = 0;
    sync_stop = 0;
    sync_done = 0;
    sync_t0 = get_us_clock();
    sync_active = 1;
    if (!quiet)
        gp_logf("SYNC start: EIS hook rc=%d, sensor=%d, eis=%d, fst=%d(%08X), sync_us=%d, force_eis=%d, imu_cap=%u\n",
                (int)eis_hook_rc, (int)gp_sync_sensor, (int)gp_sync_eis, (int)gp_sync_fst,
                (unsigned)(uintptr_t)fst_state_ptr, (int)gp_sync_us, (int)gp_force_eis,
                (unsigned)sync_imu_cap);
    if (!quiet && gp_force_eis && gp_sync_eis)
    {
        /* Sync from the Digital-IS timer without Digital-IS output: clear the EIS gate
         * then invoke the registered EIS start callback (0xE0A0E932, Thumb 0xE0A0E933).
         * Output/crop side effects are not yet proven neutral on body - test first. */
        *(volatile uint32_t *)(uintptr_t)0x51D8u = 0;
        ((void (*)(uint32_t, uint32_t))(uintptr_t)0xE0A0E933u)(0, 0);
        gp_logf("SYNC force EIS: gate 0x51D8=0; EIS start 0xE0A0E933(0,0) called\n");
    }
    int spi = sensor_install();     /* true hardware (5,9)/(5,10) events if possible */
    if (!spi && !quiet && !fst_state_ptr)
        ml_lv_tick_start();         /* fallback: R8 software CBR_VSYNC tick */
    sync_imu_last_timer = GET_DIGIC_TIMER();
    sync_imu_us_acc = 0;
    int tid = SetHPTimerAfterNow((gp_sync_us < 50) ? 50 : (gp_sync_us > 1000 ? 1000 : gp_sync_us),
                                 sync_imu_cbr, sync_imu_overrun, 0);
    if (tid & 1)
    {
        sync_active = 0;
        sensor_restore();
        return -4;
    }
    if (!quiet)
    {
        sync_task_running = 1;
        sync_task_id = (void *)(uintptr_t)task_create("gyrosync", 0x1e, 0x2000,
                                                       (void *)sync_rec_task, (void *)0);
        if (!sync_task_id)
        {
            sync_task_running = 0;
            sync_active = 0;
            sensor_restore();
            return -5;
        }
    }
    return 0;
}

static volatile int auto_owned;     /* the running capture belongs to auto_rec */

static void gyro_sync_start(void *priv, int delta)
{
    (void)priv; (void)delta;
    if (auto_owned) { NotifyBox(3000, "auto_rec owns the capture;\nturn Auto log on REC OFF first"); return; }
    int rc = sync_start_impl(0);
    if (rc == -1) { NotifyBox(2500, "Go to LiveView first"); return; }
    if (rc == -2) { NotifyBox(2500, "Sync already active"); return; }
    if (rc == -3) { NotifyBox(3000, "gyroprb: sync alloc failed"); return; }
    if (rc == -4) { NotifyBox(3000, "gyroprb: HPTimer failed"); return; }
    if (rc == -5) { NotifyBox(3000, "gyroprb: task_create failed"); return; }
    NotifyBox(5000, "Sync ON: close menu, press REC, record,\nthen Debug -> Sync: stop & dump");
}

static void sync_write_line(FILE *f, char *buf, size_t *used, size_t cap, const char *line)
{
    size_t n = strlen(line);
    if (*used + n > cap)
    {
        FIO_WriteFile(f, buf, *used);
        *used = 0;
    }
    if (n <= cap)
    {
        memcpy(buf + *used, line, n);
        *used += n;
    }
}

/* Index of the oldest kept row: hold -> floor, ring -> last cap rows. */
static uint32_t ring_first(uint32_t n, uint32_t cap, int hold, uint32_t floor)
{
    if (hold) return floor;
    return (n > cap) ? n - cap : 0;
}

/* Signed difference a-b on the wrapping 32-bit us clock. */
static inline int32_t tdiff(uint32_t a, uint32_t b) { return (int32_t)(a - b); }

static int sync_stop_impl(int quiet, const char *csv_path, const char *log_path)
{
    if (!sync_active) return -1;
    sync_active = 0;                 /* HPTimer callback stops rearming */
    fst_state_ptr = 0;
    sensor_restore();                /* put Canon's transition pointer back */
    sync_stop = 1;                   /* REC task exits */
    if (sync_task_running)
        for (int i = 0; i < 300 && !sync_done; i++) msleep(10);
    msleep(20);                      /* let a running ISR tick finish */

    char line[128];
    char *buf = malloc(4096);
    if (!buf) return -2;

    uint32_t in = sync_imu_n, fn = sync_fst_n;
    uint32_t i0 = ring_first(in, sync_imu_cap, sync_hold, imu_floor);
    uint32_t f0 = ring_first(fn, SYNC_FST_MAX, sync_hold, fst_floor);

    /* Common time base: earliest dumped IMU/FST/REC row -> t=0.  Output stays
     * on one clock (IMU ISR clock == FST clock; REC rows use get_us_clock()
     * relative to the same start). */
    uint32_t ref = (in > i0) ? sync_imu[i0 & sync_imu_mask].t_us : 0;
    int32_t mind = 0;
    if (fn > f0) { int32_t d = tdiff(sync_fst[f0 & (SYNC_FST_MAX - 1u)].t_us, ref); if (d < mind) mind = d; }
    if (sync_rec_n) { int32_t d = tdiff(sync_rec[0].t_us, ref); if (d < mind) mind = d; }
    uint32_t base = ref + (uint32_t)mind;

    /* IMU CSV (probe format: us,gx,gy,gz,ax,ay,az) */
    FILE *f = FIO_CreateFile(csv_path);
    if (f)
    {
        size_t used = 0;
        sync_write_line(f, buf, &used, 4096, "us,gx,gy,gz,ax,ay,az\n");
        for (uint32_t i = i0; i < in; i++)
        {
            struct sync_imu *p = &sync_imu[i & sync_imu_mask];
            snprintf(line, sizeof(line), "%u,%d,%d,%d,%d,%d,%d\n",
                     (unsigned)(p->t_us - base), p->gp, p->gy, p->gr, p->ax, p->ay, p->az);
            sync_write_line(f, buf, &used, 4096, line);
        }
        if (used) FIO_WriteFile(f, buf, used);
        FIO_CloseFile(f);
    }

    /* SYNC log: FST/SENS/EIS/VSYNC/REC rows, same clock and base as the CSV */
    FILE *s = FIO_CreateFile(log_path);
    if (s)
    {
        size_t used = 0;
        sync_write_line(s, buf, &used, 4096,
                        "# gyroprb sync log v2\n"
                        "# t_us: same clock and t=0 as the IMU CSV us column\n"
                        "# FST,<t_us>,<old>,<new>  SensorDriverState current_state change, polled in the IMU ISR\n"
                        "#     (5->6 = LV readout done; resolution = gyro_probe.sync_us)\n"
                        "# VSYNC,<t_us>  (software CBR tick fallback, manual mode only)\n"
                        "# SENS,<t_us>,<old>,<input>,<new>,gx,gy,gz  (spy; only if gyro_probe.sync_sensor=1)\n"
                        "# EIS,<t_us>,<timer>,<phase>,<slice>,<last_expiry>,gx,gy,gz  (EISSyncTimer0/1 hooks)\n"
                        "# REC,<t_us>,<ok33>,<v33>,<ok05>,<v05>,<ok02>,<v02>,<st>\n");
        snprintf(line, sizeof(line),
                 "# summary mode=%s imu=%u imu_dropped=%u imu_cap=%u overruns=%u fst=%u fst_dropped=%u sync_us=%d\n",
                 quiet ? "auto" : "manual", (unsigned)(in - i0), (unsigned)sync_imu_drop,
                 (unsigned)sync_imu_cap, (unsigned)sync_overruns, (unsigned)(fn - f0),
                 (unsigned)sync_fst_drop, (int)gp_sync_us);
        sync_write_line(s, buf, &used, 4096, line);
        for (uint32_t i = f0; i < fn; i++)
        {
            struct sync_fst *r = &sync_fst[i & (SYNC_FST_MAX - 1u)];
            snprintf(line, sizeof(line), "FST,%u,%u,%u\n",
                     (unsigned)(r->t_us - base), (unsigned)r->old_state, (unsigned)r->new_state);
            sync_write_line(s, buf, &used, 4096, line);
        }
        for (uint32_t i = 0; i < sync_vsync_n; i++)
        {
            snprintf(line, sizeof(line), "VSYNC,%u\n", (unsigned)(sync_vsync[i] - base));
            sync_write_line(s, buf, &used, 4096, line);
        }
        for (uint32_t i = 0; sync_eis && i < sync_eis_n; i++)
        {
            struct sync_eis *r = &sync_eis[i];
            snprintf(line, sizeof(line), "EIS,%u,%u,%u,%u,%u,%d,%d,%d\n",
                     (unsigned)(r->t_us - base), (unsigned)r->id, (unsigned)r->phase,
                     (unsigned)r->slice, (unsigned)r->last_expiry,
                     r->gx, r->gy, r->gz);
            sync_write_line(s, buf, &used, 4096, line);
        }
        for (uint32_t i = 0; sync_sens && i < sync_sens_n; i++)
        {
            struct sync_sens *r = &sync_sens[i];
            snprintf(line, sizeof(line), "SENS,%u,%u,%u,%u,%d,%d,%d\n",
                     (unsigned)(r->t_us - base), (unsigned)r->old_state,
                     (unsigned)r->input, (unsigned)r->new_state,
                     r->gx, r->gy, r->gz);
            sync_write_line(s, buf, &used, 4096, line);
        }
        for (uint32_t i = 0; i < sync_rec_n; i++)
        {
            struct sync_rec *r = &sync_rec[i];
            snprintf(line, sizeof(line), "REC,%u,%u,%d,%u,%d,%u,%d,%d\n",
                     (unsigned)(r->t_us - base), (unsigned)r->ok33, (int)r->v33,
                     (unsigned)r->ok05, (int)r->v05,
                     (unsigned)r->ok02, (int)r->v02, (int)r->st);
            sync_write_line(s, buf, &used, 4096, line);
        }
        if (used) FIO_WriteFile(s, buf, used);
        FIO_CloseFile(s);
    }
    free(buf);

    gp_logf("SYNC dump (%s): %s imu=%u dropped=%u cap=%u overruns=%u fst=%u fst_dropped=%u vsync=%u sens=%u eis=%u rec=%u sync_us=%d\n",
            quiet ? "auto" : "manual", log_path,
            (unsigned)(in - i0), (unsigned)sync_imu_drop, (unsigned)sync_imu_cap,
            (unsigned)sync_overruns, (unsigned)(fn - f0), (unsigned)sync_fst_drop,
            (unsigned)sync_vsync_n, (unsigned)sync_sens_n, (unsigned)sync_eis_n,
            (unsigned)sync_rec_n, (int)gp_sync_us);
    if (!quiet)
        NotifyBox(5000, "SYNC dumped: IMU=%u FST=%u SENS=%u REC=%u\nfiles: GYRO_SYNC.CSV / SYNC.LOG",
                  (unsigned)(in - i0), (unsigned)(fn - f0),
                  (unsigned)sync_sens_n, (unsigned)sync_rec_n);
    sync_task_id = 0;
    return 0;
}

static void gyro_sync_stop(void *priv, int delta)
{
    (void)priv; (void)delta;
    if (auto_owned) { NotifyBox(3000, "auto_rec owns the capture;\nit dumps GYnnnn.CSV after REC stops"); return; }
    if (!sync_active) { NotifyBox(2500, "Sync not active"); return; }
    if (sync_stop_impl(0, "ML/LOGS/GYRO_SYNC.CSV", "ML/LOGS/SYNC.LOG") == -2)
        NotifyBox(3000, "gyroprb: dump alloc failed");
}

/* ---------------------------------------------------------------- auto_rec */

static void *auto_task_id;
static uint32_t auto_clip_idx;      /* next GYnnnn number; 0 = scan on first dump */

static void auto_names(char *csv, char *log, size_t cap)
{
    uint32_t size = 0;
    if (auto_clip_idx == 0)
    {
        uint32_t i;
        for (i = 1; i < 10000u; i++)
        {
            snprintf(csv, cap, "ML/LOGS/GY%04u.CSV", (unsigned)i);
            if (FIO_GetFileSize(csv, &size) != 0) break;
        }
        auto_clip_idx = i;
    }
    snprintf(csv, cap, "ML/LOGS/GY%04u.CSV", (unsigned)auto_clip_idx);
    snprintf(log, cap, "ML/LOGS/SY%04u.LOG", (unsigned)auto_clip_idx);
    auto_clip_idx = (auto_clip_idx >= 9999u) ? 1u : auto_clip_idx + 1u;
}

/* Oldest index to keep: walk back from n-1 while rows are newer than
 * now - SYNC_PREROLL_US, bounded so the ISR cannot lap the floor. */
static uint32_t preroll_floor_imu(uint32_t n, uint32_t now)
{
    uint32_t lim = (sync_imu_cap > 4096u) ? sync_imu_cap - 4096u : sync_imu_cap / 2u;
    uint32_t k = n;
    while (k > 0 && n - k < lim)
    {
        if (tdiff(now, sync_imu[(k - 1) & sync_imu_mask].t_us) > (int32_t)SYNC_PREROLL_US) break;
        k--;
    }
    return k;
}

static uint32_t preroll_floor_fst(uint32_t n, uint32_t now)
{
    uint32_t lim = SYNC_FST_MAX - 256u;
    uint32_t k = n;
    while (k > 0 && n - k < lim)
    {
        if (tdiff(now, sync_fst[(k - 1) & (SYNC_FST_MAX - 1u)].t_us) > (int32_t)SYNC_PREROLL_US) break;
        k--;
    }
    return k;
}

static void sync_abort(void)
{
    sync_active = 0;
    fst_state_ptr = 0;
    sensor_restore();
    msleep(20);
}

/* auto_rec: arm while LiveView is up (ring mode), freeze 1 s pre-roll at the
 * REC start edge (MVR_REC_START>=2), dump after 10 idle polls + 1.5 s so the
 * MP4 is closed first.  No FIO/NotifyBox between arm and dump. */
static void auto_rec_task(void *arg)
{
    (void)arg;
    struct sync_rec idle_row;
    int have_idle = 0, in_rec = 0, idle = 0, last_state = -9, fail = 0;
    uint32_t last_t = 0;
    char csv[32], log[32];

    msleep(8000);                   /* stay away from the boot-time sensor driver race */
    while (1)
    {
        msleep(20);
        if (!gp_auto_rec || !lv)
        {
            if (auto_owned && !in_rec) { sync_abort(); auto_owned = 0; }
            if (!auto_owned) continue;
        }
        if (!auto_owned)
        {
            if (sync_active || fail > 0) { if (fail > 0) fail--; continue; }
            int rc = sync_start_impl(1);
            if (rc == 0) { auto_owned = 1; in_rec = 0; have_idle = 0; idle = 0; last_state = -9; }
            else fail = 250;        /* retry in ~5 s */
            continue;
        }

        struct sync_rec r;
        int st = rec_poll_fast(&r);
        if (!in_rec)
        {
            if (st == 2)
            {
                uint32_t n_imu = sync_imu_n, n_fst = sync_fst_n;
                /* "now" = newest IMU timestamp (ISR clock); avoids a torn 64-bit read */
                uint32_t now = n_imu ? sync_imu[(n_imu - 1u) & sync_imu_mask].t_us : 0;
                imu_floor = preroll_floor_imu(n_imu, now);
                fst_floor = preroll_floor_fst(n_fst, now);
                sync_hold = 1;
                sync_rec_n = 0;
                if (have_idle) sync_rec[sync_rec_n++] = idle_row;
                sync_rec[sync_rec_n++] = r;
                in_rec = 1; idle = 0; last_state = st; last_t = r.t_us;
            }
            else
            {
                idle_row = r; have_idle = 1;
            }
            continue;
        }

        if (sync_rec_n < SYNC_REC_MAX && (st != last_state || r.t_us - last_t >= 100000u))
        {
            sync_rec[sync_rec_n++] = r;
            last_state = st; last_t = r.t_us;
        }
        if (st != 0) { idle = 0; continue; }   /* 1/2 = recording, -1 = read failed: never stop on it */
        if (++idle < 10) continue;
        msleep(1500);               /* let Canon finish closing the MP4 */
        auto_names(csv, log, sizeof(csv));
        sync_stop_impl(1, csv, log);
        auto_owned = 0; in_rec = 0; have_idle = 0; idle = 0;
    }
}

static unsigned int gyro_seconds_cbr(unsigned int ctx)
{
    (void)ctx;
    if (gp_auto_rec && !auto_task_id)
        auto_task_id = (void *)(uintptr_t)task_create("gyroauto", 0x1e, 0x4000,
                                                      (void *)auto_rec_task, (void *)0);
    return 0;
}

/* ------------------------------------------------------------------- menu */

static struct menu_entry gyro_menu[] = {
    {
        .name = "Auto log on REC",
        .priv = &gp_auto_rec,
        .max = 1,
        .help = "Arms in LiveView (1 s pre-roll), dumps ML/LOGS/GYnnnn.CSV + SYnnnn.LOG after each clip.",
    },
    {
        .name = "Frame timestamps (FST)",
        .priv = &gp_sync_fst,
        .max = 1,
        .help = "Poll SensorDriverState state in the IMU timer (read-only): FST rows, 5->6 = readout done.",
    },
    {
        .name = "Sync: start (IMU+sensor+REC)",
        .select = gyro_sync_start,
        .help = "RAM capture: 125us HPTimer IMU + SensorDriverState readout events (5,9)/(5,10) + REC state. Close menu, press REC, then Stop & dump.",
    },
    {
        .name = "Sync: stop & dump",
        .select = gyro_sync_stop,
        .help = "Stop capture and write ML/LOGS/GYRO_SYNC.CSV + SYNC.LOG (then run scripts/gyro_to_mp4.py --sync).",
    },
    {
        .name = "IMU snapshot (IS block + regs)",
        .select = gyro_snapshot,
        .help = "Dump 0xD9005000..+0x600 to ISBLK.BIN and log accel/gyro latest values.",
    },
    {
        .name = "IMU sample now (busy poll)",
        .select = gyro_sample,
        .help = "Poll IS block for gyro_probe.ms at gyro_probe.us; CSV + change-rate analysis.",
    },
    {
        .name = "Canon GyroRec: gyro CSV (exp)",
        .select = gyro_canon_gyro,
        .help = "Call ISManager StartGyroCardRec(mode=1): writes B:/GyroRec_<n>.csv on SD (blocks ~n*10ms+0.5s).",
    },
    {
        .name = "Canon GyroRec: accel CSV (exp)",
        .select = gyro_canon_accel,
        .help = "Call ISManager StartGyroCardRec(mode=2): writes B:/GyroRec_<n>.csv on SD (blocks ~n*10ms+0.5s).",
    },
    /* NO top-level MENU_EOL: menu_add() strips the terminator only while the target
     * menu is empty (menu.c `if (!head) count--`); "Debug" is already populated, so
     * an EOL entry (name NULL) hits ASSERT(new_entry->name) at menu.c:1384. */
};

static unsigned int gyro_init(void)
{
    menu_add("Debug", gyro_menu, COUNT(gyro_menu));
    eis_hook_install();     /* LV is off at module load; patch EISSyncTimer0/1 once */
    /* No FIO in MODULE_INIT: the R8 sensor-driver boot race (SensorDriverState.c:2858)
     * is triggered even by a file-size probe.  Log files are written only from
     * explicit menu actions. */
    return 0;
}

static unsigned int gyro_deinit(void)
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(gyro_init)
    MODULE_DEINIT(gyro_deinit)
MODULE_INFO_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(gp_ms)
    MODULE_CONFIG(gp_us)
    MODULE_CONFIG(gp_n)
    MODULE_CONFIG(gp_div)
    MODULE_CONFIG(gp_flag)
    MODULE_CONFIG(gp_sync_us)
    MODULE_CONFIG(gp_sync_sensor)
    MODULE_CONFIG(gp_sync_eis)
    MODULE_CONFIG(gp_force_eis)
    MODULE_CONFIG(gp_auto_rec)
    MODULE_CONFIG(gp_sync_fst)
    MODULE_CONFIG(gp_imu_kb)
MODULE_CONFIGS_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_VSYNC, gyro_sync_vsync_cbr, 0)
    MODULE_CBR(CBR_SECONDS_CLOCK, gyro_seconds_cbr, 0)
MODULE_CBRS_END()

# Sync IMU → video at ms level (Gyroflow) — R8 deep dive

Status (2026-12-18): sync capture mode + host `--sync` implemented and tested on synthetic
data; **real-body calibration has NOT been run** (camera/card not attached).
Two corrections after digging into R8:
1. `CBR_VSYNC` on R8 is a **2 ms software tick**, not hardware VSYNC (§2.4).
2. **Best true-hardware source found: `Prima::SensorDriverState`** — `(5,9)=srdvLvCvobVD`
   (LV vertical drive / readout start) and `(5,10)=readout done`; measured Δ 13.9 ms at
   24/25/30p, 12.2 ms at 50/60p, 3.1 ms at 120p, 2.6 ms at 180p. It is **independent of
   Movie IS** (works with Digital IS Off, no crop/shift) and is now hooked by a **minimal
   spy** in `gyroprb`; host `--sync-mode auto` picks it. Deep dive:
   **[SENSOR_STATE_SYNC.md](SENSOR_STATE_SYNC.md)**. This supersedes EIS/LED as primary.

Related: [`SENSOR_STATE_SYNC.md`](SENSOR_STATE_SYNC.md) (SensorDriverState hook + Movie IS/EIS
RE), [`GYRO_ACCEL_HOOK.md`](GYRO_ACCEL_HOOK.md) (sensor path/timing),
[`GYRO_ACCEL_MP4.md`](GYRO_ACCEL_MP4.md) (probe/MP4 flow), [`GYRO_MP4_EMBED.md`](GYRO_MP4_EMBED.md)
(protobuf/track writer), [`GYRO_SYNC_HOST.md`](GYRO_SYNC_HOST.md) (`--sync` tool).

## 1. What Gyroflow actually needs (protobuf spec)

Per video frame `k`:
- `start_timestamp_us` — **readout instant of the first-read row** of the captured crop;
- `end_timestamp_us` — readout instant of the last-read row;
- `frame_readout_time_us` + `frame_readout_direction` in the clip header;
- `imu[].sample_timestamp_us` — **same camera monotonic clock** as the frame timestamps;
- `frame_number` 1..N, one metadata sample per video frame; IMU samples falling between
  frames are attached to that frame; Gyroflow per-row interpolates across the clip.

Gyroflow does not require the frame timestamps to equal MP4 PTS; it needs:
1. **correct first frame index** (one frame off = 20–40 ms);
2. **frame-to-frame timing** (PTS deltas are exact; VSYNC tick is not, see §2.4);
3. **VSYNC/readout phase** vs the camera clock (one constant, calibrated);
4. **readout time** correct to ≲ 0.5–1 ms;
5. IMU sample times within ≲ 1 ms and no clock drift vs the frame clock.

For ms-level sync the practical split is: **PTS for intervals**, **one calibrated camera-clock
anchor for frame 0**, **one calibrated phase for the readout start**, **T6/LED readout**,
**HPTimer IMU at 125 µs**.

## 2. R8 facts that drive the design

### 2.1 One 1 µs clock for IMU/HPTimer
`get_us_clock()` (`shoot.c:300-304`, `398-413`) reads the 20-bit **1 µs DIGIC timer**
`0xC0242014` (`GET_DIGIC_TIMER()`) and extends it. Canon HPTimer (`0xE0213C82`,
`0xE0A29AC8/0xE0A29B5A`) uses the same timer. Our HPTimer ISR must **not** call
`get_us_clock()` (it uses `cli()/sti()` in `seconds_clock_update()`); the module extends the
raw 20-bit timer itself in the ISR. Relative timestamps in `GYRO_SYNC.CSV` and `SYNC.LOG`
share the same `sync_t0` origin. Whether **MP4 PTS** uses the same timer/epoch is checked by
the residual test (§4, §6).

### 2.2 REC state on R8 — the trap
ML's `RECORDING` on R8 is `PROP_SHOOTING_TYPE == 4` = **Movie mode**, not "recording"
(`propvalues.c:338-345`). `PROP_MVR_REC_START` (0x80030033) is in the handler deny list
(`property_whitelist.h:32`; the port notes the MVR layer is unverified). The sync task calls
`prop_read_int()` (Canon's own `prop_get_value` at `0xE085B5FA`, bypassing handlers) for
`PROP_MVR_REC_START 0x80030033` (0/1/2), `PROP_REC_TIME 0x80030005`, `PROP_MVR_REC
0x80030002`, `PROP_SHOOTING_TYPE 0x80040004`. **Readability on R8 is unverified**; every row
stores `ok*/value`. `--sync` prefers `MVR_REC_START`, falls back to `REC_TIME`/`MVR_REC`;
`--sync-first-frame N` is the manual fallback.

REC poll latency (ms) is **not** used as the frame timestamp. It only defines the window;
the first frame index is chosen by **count matching** VSYNC ticks against the video's N
frames (§4), which tolerates a few-ms (even one-frame) detection latency at both ends.

### 2.3 Readout time (T6) — ROM estimate
T6 = sensor readout µs for the mode's T2 rows (`0xE138DExx` tables; see
`OGATE_4K60_DEEP_RE.md` / `ogate.c`). Use as `--readout-ms` pending LED verification:

| Mode | T2 (rows) | T6 / readout | Notes |
|---|---|---|---|
| stock 4K50/60 (row6) | 1060 | **10.843 ms** | stock 0x2A5B |
| stock 4K24/25/30 (3:2, col13) | 1174 | **11.686 ms** | stock 0x2DA6 |
| Open Gate 4K25 (3:2) | 2068 | **18.281 ms** | ogate 0x4769 (proven) |
| Open Gate 4K30 (3:2, fps2) | — | **12.192 ms** | ogate 0x2FA0 fps2 |
| Open Gate 4K50/60 (row6) | 1120/1240 | **13.000 ms** | ogate 0x32C8 (50/60p; 10-bit preset) |
| 1080p and other modes | — | **not tabulated** | read T6 table / measure with LED |

Caveats: T6 is the sensor readout of the captured window, not necessarily the post-dev/scaler
crop; `frame_readout_direction` assumed **top→bottom** until LED test. Without
`--readout-ms` the tool defaults to full frame interval and **warns** — not ms-accurate.

### 2.4 `CBR_VSYNC` on R8 is a SOFTWARE tick — not hardware VSYNC (not a QEMU artifact)
This is **R8 production code**, not a QEMU measurement:
- `platform/R8.150/internals.h:6` defines `CONFIG_DIGIC_X`; `CONFIG_QEMU` only adds a
  compile define in `Makefile.globals` — the `state-object.c` R8 branch is not QEMU-gated.
- `state-object.c:130-196` (`#ifdef CONFIG_DIGIC_X`): ML's full `SensorDriverState` spy is
  disabled on R8 (`platform/.../state-object.h:37`; EIS/LED paths are secondary, see §2.5/§2.6
  and `SENSOR_STATE_SYNC.md`), so `ml_lv_tick_task` runs every **`msleep(2)`**, accumulates `dt`
  and calls `vsync_func()` when `acc_us >= period_us` (`fps_get_current_x1000`).
- `ml_lv_tick_start()` is called from `raw.c:2548` (`raw_lv_enable`, under
  `CONFIG_RAW_LIVEVIEW`) — i.e. only when raw LV is requested (mlv_lite/debug), **not**
  during normal Canon MP4 recording. Our sync mode now calls `ml_lv_tick_start()` itself
  (exported; idempotent) so the tick exists without raw LV. (Before that fix the on-body
  VSYNC row list would have been empty.)
- Canon's own **Movie IS** does not use this ML tick — see §2.5.

So `CBR_VSYNC` timestamps:
- are **not** tied to the sensor readout/VSYNC interrupt;
- are quantised by the 2 ms task sleep ⇒ jitter up to ~2 ms, plus task scheduling;
- have an **arbitrary phase** within a frame period relative to actual readout/PTS.

Therefore `--sync-mode vsync` (use tick timestamps as frame starts) is **experimental only**.
Default is **`--sync-mode pts`**: frame starts = MP4 PTS (exact relative timing), and the
SYNC clock is used only for frame-0 anchoring + residual diagnostics. Count matching still
uses the tick count (one tick per frame) and works for choosing the first frame.

Do **not** use Digital IS/EIS for gyro+sync: keep **Movie digital IS = Off** (full FOV, no
EIS shift/crop); gyro/accel are in `0xD9005000` from the sensor bridge. If the body turns out
to stop the sensor bridge with Digital IS Off, enable **lens IS** (OIS, no geometry change) or
fall back to EIS-on + output-zero patch (crop remains; see `GYRO_ACCEL_MP4.md`). Confirm with
`IMU sample now` (Digital IS Off) — expect the same ~4 kHz-class change rate.

### 2.5 How Canon's Movie IS does frame sync (what to hook instead of CBR_VSYNC)
Canon's Movie IS is **EIS (Movie digital IS) + lens IS cooperation** (`ImageStabilize::EIS.c`,
`EisDriver.c`, `CoopIS.c`, `ISEventProc.c`, `ISLensComIF.c`, `GyroIdentify.c`, `ISCalc.c`) — it
has its **own high-precision, frame-synced timer chain**, independent of ML's 2 ms tick:

- **`EISSyncTimer0CBR` 0xE0A0E2F6 / `EISSyncTimer1CBR` 0xE0A0E4B8** — HPTimer callbacks
  (rearm via `0xE0A29B5A`). A phase counter (`state+0x74`) runs **0..3 → four sync points per
  frame**; the next delay is `phase_table[phase]` from **`0xE0A0DE04`** (phase 0..3 → small
  count pairs 5/1, 1/6, 5/7, 0/11) × timing factor from **`0xE07CC524`** (lens/fps timing),
  fed back into `0xE0A29B5A`. At the phases it posts
  `EV_EIS_PRE_TARGET_DRIVE{0,1}`, `EV_EIS_TARGET_DRIVE{0,1}`,
  `EV_EIS_COOP_REQ_ANG_COM{0,1}`, `EV_EIS_RS_COOP_REQ_ANG_COM{0,1}` (strings
  `0xE0A0E6D0..0xE0A0EC8C`) and triggers lens IS/coop communication.
- **Frame/exposure sync**: `SyncTime %d Current:%d Pre:%d` (`0xE0A0ECEC`), `CBRFrameNo=%d`
  (`0xE0A0ED0C`), `CenterOfAccumeHFirstCBR` (`0xE0A0ED24`), `ExpSyncTimerCBR`
  (`0xE0A0ED70`); these tie EIS phases to exposure/readout/frame count.
- **Gyro read at frame mid**: `FmidGyro Index:%d Pitch:%d Yaw:%d PPan:%d YPan:%d`
  (`0xE0A0E218`), plus `PPan/YPan`, `Table ...`; shmem `+0x44/48/4C` are the source.
- **Output**: EIS target drives → `EisDriver`; crop/window `ON_SetCropModeInformation:
  Crop:%d Eis:%d` (`0xE095BC7C`), `wkNormalEisShiftCmosFrame EIS(%d,%d)` (`0xE04CB9C8`),
  `_EisOutputCtrlRoll` (`0xE0A0EDB8/DD8/F8`); lens cooperation `3FD2/3FDC/3FDE Yaw/Pitch`
  (`0xE02A8B54/84/9C`), `3FD5 Coop_RequestEisAngFromLens` (`0xE045EE64`), `3FD9` (`0xE045EED8`).
- **Enable gate**: EIS timers call `0xE07CCEEE` (reads `[state+0x44]`) and exit without
  rescheduling if nonzero (`EISSyncTimer0CBR` @0xE0A0E302→0xE0A0E404). So EIS timers likely
  run **only when Movie digital IS is active**; `EISSyncTimer` entry is **not** a generic
  frame tick when Digital IS is Off.

**Implication for ms sync**: Canon's EIS phase loop is the right frame-synced source **if it
runs**. Options to test in this order:
1. **Hook `EISSyncTimer0/1CBR`** (MMU/trampoline at entry; ISR-safe: `get_us_clock` via raw
   timer + ring, no FIO) and log timestamp + phase counter (`state+0x74`) + `FmidGyro` values;
   if it runs with **Digital IS Off / lens IS On**, we get camera-clock frame-synced phase
   points with **no video change** → solves anchor/phase/readout (readout/T6 still measured).
2. If it only runs with EIS On: enable **Movie digital IS On**, hook phases, and **zero EIS
   output** (`wkNormalEisShiftCmosFrame` → 0; `_EisOutputCtrlRoll` → 0) — video not
   stabilized, **crop may remain** unless crop mode is also restored (RE needed).
3. Hook **`ExpSyncTimerCBR` / `CBRFrameNo` / `FmidGyro`** separately if they run without EIS
   (exposure sync may exist for lens IS); test.
4. Lens IS-only (`CoopIS`/`ISEventProc`, 3FD2/3FDC/3FDE) — no geometry change; may not have
   EIS timers.
This is the next RE/test step; it is what "Movie IS" uses instead of the ML `CBR_VSYNC` tick.

## 3. Capture mode in `gyroprb` (Debug menu)

Menu: **`Sync: start (IMU+VSYNC+REC)`**, **`Sync: stop & dump`**.

- **IMU**: HPTimer ISR at `gyro_probe.sync_us` (default **125 µs = 8 kHz**, 50..1000) reads
  `0xD9005000` (`+0x44/48/4C` gyro, `+0xAE/B0/B2` accel); stores a row only when a value
  changes → `GYRO_SYNC.CSV` (`us,gx,gy,gz,ax,ay,az`; raw counts; `us` relative to sync
  start; timestamp error ≤ one sample period; overruns counted). ISR only reads timer/shmem
  and writes RAM (no FIO/prop). A separate low-priority task polls REC properties every ~5 ms
  (blocking `prop_read_int()` therefore cannot create IMU gaps).
- **SENS (primary)**: minimal `SensorDriverState` spy (obj `*(0x16030)`, transition
  `(5,9)`→`(5,10)`); logs `SENS,<t_us>,<old>,<input>,<new>`; readout = `(5,10)-(5,9)`;
  no EIS/crop; installed only while sync is active, original transition restored on stop;
  config `gyro_probe.sync_sensor` (1 default; 0 = skip, fallback tick). See
  `SENSOR_STATE_SYNC.md` §2.
- **VSYNC (fallback/diagnostic)**: `CBR_VSYNC` callback stores `get_us_clock() - sync_t0` —
  **software tick** (§2.4); only when `ml_lv_tick_start` ran; used if sensor spy unavailable
  and for count/diagnostics; not trusted as frame start.
- **REC** rows: `REC,<t_us>,<ok33>,<v33>,<ok05>,<v05>,<ok02>,<v02>,<st>` on state change or
  every 100 ms.
- **Stop & dump** writes `ML/LOGS/GYRO_SYNC.CSV`, `ML/LOGS/SYNC.LOG` (VSYNC/REC rows) and a
  summary in `GYRO_PROBE.LOG`. No FIO in ISR/CBR/task; all RAM until dump. Config
  `ML/SETTINGS/gyroprb.cfg`: `gyro_probe.sync_us` (raise to 250 if overruns).

Workflow: LiveView (Digital IS Off) → `Debug ▸ Sync: start` → close menu → press **REC** →
record 5–10 s (with a known LED/flash/tap) → stop REC → `Debug ▸ Sync: stop & dump`.

## 4. Host `--sync` (`scripts/gyro_to_mp4.py`)

```bash
python3 scripts/gyro_to_mp4.py --video MVI_xxxx.MP4 --gyro GYRO_SYNC.CSV --format probe \
    --sync SYNC.LOG --readout-ms 13.0 --readout-direction top \
    --gyro-scale <dps/count> --accel-scale <m/s^2/count> --gyro-order <...> \
    --out MVI_xxxx_gyro.MP4 --sidecar
```
Default `--sync-mode auto`: uses **sensor** if `SENS` rows exist (hardware `(5,9)`/`(5,10)`),
else **pts**. With `sensor`:
- **Frame starts** = SENS input 9; **readout** = median(input10 − input9) unless
  `--readout-ms` given; first-frame count matching uses SENS ends vs video N; residual =
  starts − PTS. This is the ms-level path (pending body test).
With `pts`:
- **Frame starts** = MP4 PTS (exact frame intervals).
- **First frame**: `--sync-first-frame N`, else REC window inference + **count matching**
  (`#VSYNC` in `[vsync[i], rec_end)` vs video N; candidates within `--sync-search-ms` of
  REC start; choose min |count−N|; poll latency does not shift it).
- **Anchor**: frame-0 start actual = `VSYNC[first] + --sync-vsync-offset-ms`; IMU clip time =
  `raw_us − anchor`. `--sync-vsync-offset-ms` is the **phase calibration** knob (e.g., if the
  tick is at frame end or the optical marker shows a phase). `--t0-offset` adds on top.
- **Readout**: `end[k] = start[k] + --readout-ms` (clamped to next start); `--readout-ms`
  required for ms accuracy.
- **Residual**: prints mean/median/max/rms/jitter of starts/VSYNC_rel − PTS (relative;
  constant phase is not in it); `--sync-max-residual-ms` (default 2) warns; `--sync-strict`
  fails. In `sensor` mode this validates true hardware starts vs PTS; in `pts` mode it is
  the tick's ~2 ms jitter; `--sync-mode vsync` uses tick starts (experimental).
- Metadata track PTS/stts remain video PTS (1:1 frames); JSONL/GCSV use the actual readout
  timestamps. `--sync` requires `--format probe` (µs clock); GCSV/GyroRec are rejected.
- **Known unverified on body**: REC property readability, `CBR_VSYNC` tick count/jitter
  under REC, PTS↔camera-clock phase, T6 vs actual readout, readout direction.

See [`GYRO_SYNC_HOST.md`](GYRO_SYNC_HOST.md) for algorithm/tests.

## 5. Getting from ~2 ms to <1 ms: anchor/phase calibration options

**Done / primary: `--sync-mode sensor`.** `SensorDriverState` gives true hardware readout
start/end events and measured readout (13.9 ms 24/25/30p, 12.2 ms 50/60p, ...); no EIS/crop,
no LED needed for anchor. The minimal spy is described in
[`SENSOR_STATE_SYNC.md`](SENSOR_STATE_SYNC.md); on-body validation (including whether the
INT-10h spy is stable, `sensor=1` in log) is the remaining gate. If it asserts, set
`gyro_probe.sync_sensor=0` and use the fallbacks below.

`--sync-mode pts`/`vsync` remain for comparison; what remains there is **(a) camera-clock
anchor of frame 0** and **(b) readout start phase / readout time**. Fallbacks in order:

1. **EIS/movie-IS timer hook** (only if EIS is on): `EISSyncTimer0/1CBR` 4 phases/frame +
   `ExpSyncTimer`/`CBRFrameNo`/`FmidGyro`; EIS-gated (`0xE07CCEEE`), so Digital IS Off stops
   them; would need EIS-on + zero output + crop restore. Details in `SENSOR_STATE_SYNC.md` §4.
2. **AF-assist LED optical marker**
   R8 has a built-in **AF-assist LED** (front; docs: LED lamp, ~3.5 m). If ML can blip it at a
   known `get_us_clock()` time (`SetDOSIled` / `LED_AF` — ROM strings: `SetDOSIled` log
   `[DOS] SetDOSIled [0x%02X]=0x%02X` @`0xE04D7E24`, LED names @`0xE22E8128`; control path not
   yet RE'd/tested), the LED appears in video at a known camera-clock instant:
   - a short LED pulse (or two/three pulses) gives **frame + row readout time** directly;
   - from pulse edges you get **readout time, direction, and VSYNC/PTS phase**;
   - if the LED is blipped at REC start/stop in every clip, it also gives a **per-clip
     frame-0 anchor** (needs the LED visible in frame; calibration clip can point at a wall).
   This is the cleanest path to true <1 ms without touching EIS/video. Needs RE + a test.
3. **Motion (tap/rotation) cross-correlation** — gyro and video both see a sharp move; fit
   the frame-0 anchor/phase in post (Gyroflow sync tools; a calibration clip with a tap at
   start is a good practice regardless).
4. **`PROP_MVR_REC_START` handler** — currently deny-listed (MVR stubs unverified); direct
   `prop_read_int` polling is ms-latency; not a primary anchor.

## 5b. Open Gate / no Digital IS: `--sync-imu phase` (EIS-like 4 samples/frame)

Canon Digital IS samples gyro at **4 readout phases/frame** (EIS phase table b=1,6,7,11).
Without Digital IS, R8 `SensorDriverState` exposes **4 hardware readout events/frame**
`(5,9),(5,13),(5,14),(5,10)`; the minimal spy logs a gyro snapshot and timestamp at each.
`gyro_to_mp4.py --sync SYNC.LOG --sync-imu phase` builds the IMU from those 4 snapshots
(no `--gyro`, no EIS timer, no camera-clock anchor/LED): frame starts = `(5,9)`, readout =
median `(5,10)-(5,9)`, samples = 4/frame (100 Hz @25p, 200 Hz @50p), frame assignment and
sidecar derived. `SENS` ring is 32768 rows → 8192 frames (163 s @50p; Open Gate 4K50 10-bit
102.72 s = 5136 frames fits). `stream` mode (continuous 8 kHz HPTimer + `--gyro`) remains
available for higher-rate IMU, but its 120k ring is only ~30 s at 4 kHz change rate, so
**`phase` is the Open Gate / long-clip path**. Verified synthetic: OG 3:2 25p HEVC 10-bit
4:2:2 3840×2560 (readout 18.281 ms) and OG 50p 10-bit (13.000 ms), both 4 samples/frame and
ALL CHECKS PASSED. On body still verify: `(5,13)/(5,14)` fractions vs EIS b=1/6/7/11,
SensorDriverState readout Δ vs T6 per OG mode, 4/frame sample quality in Gyroflow.

## 5c. EIS timer sync (Digital-IS timer, no Digital-IS output)

For "take sync from Digital IS" the host now has **`--sync-mode eis`**: it reads
`EISSyncTimer0CBR` rows and derives frames from the **EIS phase table b=1,6,7,11**:
`readout = (t11-t1)*11/10`, `frame start = t1 - readout/11`. No SensorDriverState, no
SENS rows. `--sync-imu phase` then builds the IMU from the 4 timer0 gyro snapshots/frame.
- Module: `gyro_probe.sync_eis=1` (hook), `gyro_probe.force_eis=1` clears gate `0x51D8=0`
  and calls EIS start `0xE0A0E933(0,0)` at Sync start; `sync_sensor=0` disables the sensor
  spy. EIS ring is **32768 rows** (`SYNC_EIS_MAX`; ~102 s @50p with 5 rows/frame).
  `eislog` hook conflicts (one owner): disable `eislog` when using `gyro_probe` EIS hook.
- Verified synthetic: EIS 3:2 25p (readout 18.281 ms) and 50p (13.000 ms), 4 samples/frame,
  EIS-PTS residual 0, all checks passed; `EISLOG.CSV` (no REC, `--sync-first-frame 0`)
  also passed.
- **Not verified on body**: actual slice/phase row order from hooks; forced-EIS output/crop
  neutrality (frames unchanged); Open Gate EIS readout vs T6; EIS timer start args.

## 6. On-body calibration protocol

1. **Sensor bridge with Digital IS Off**: `Debug ▸ IMU sample now` (Digital IS Off; then
   lens IS On/Off) → `GYRO_PROBE.LOG` change rate (expected ~4 kHz if FreqDiv=2; see
   `GYRO_ACCEL_HOOK.md`). If zero → lens IS / EIS-on fallback.
2. **Sync capture without LED** (Digital IS Off, 4K50 or 4K25, 1/1000 s): Sync start → REC
   ~5 s → stop REC → Sync stop & dump. Run `--sync` (pts) with `--readout-ms <T6>`.
   Record: chosen first frame, count vs N, VSYNC-vs-PTS jitter, IMU gaps/overruns, REC
   property readability (`ok*`).
3. **LED calibration**:
   - **External LED/phone flash** at high shutter/dark: measure **readout** (LED bars at a
     known frequency, or band geometry) and **readout direction**; compare with T6 table.
   - **AF-assist LED marker** (if controllable): blip at known `get_us_clock()`; from the
     frame/row where it appears compute the **camera-clock ↔ video frame** mapping, hence
     `--sync-vsync-offset-ms` and readout; verify against T6/LED bars. Add an ML menu item
     "blip AF LED" for this.
   - Even without LED control, a sharp **tap/rotation** at REC start allows post-hoc
     gyro↔video phase fitting; target residual < 1 ms after fitting.
4. **Gyroflow validation**: load OUT.MP4; check IMU rate/timestamps; render with rolling
   shutter on; verify a sharp tap/rotation aligns; compare integrated gyro angle vs visual
   rotation. Target: frame offset < 1 frame, phase < 0.5 ms after calibration.
5. **Repeated REC start/stop** in one sync window: verify count matching picks each clip's
   correct first frame.

## 7. Error budget (target ms-level)

| Item | Current / bound | Target | Verification |
|---|---|---|---|
| IMU sample time | HPTimer 125 µs; change-detected ≤ 1 period; overruns logged | ≤ 0.25 ms | `SYNC.LOG` overruns; CSV intervals |
| Frame intervals | PTS exact (pts mode) | ~0 | vs video PTS |
| `CBR_VSYNC` tick | software 2 ms task; jitter ~2 ms, arbitrary phase | diagnostic only | residual jitter; count matching |
| SensorDriverState | `(5,9)`/`(5,10)` true HW events; Δ 13.9/12.2/3.1/2.6 ms; INT-10h spy stability TBD | ≤ 0.5 ms | `SENS` count == N; residual vs PTS; LED |
| First frame index | REC window + count matching; fallback `--sync-first-frame` | 0 frame error | count == N; LED/tap; repeated REC |
| Frame-0 anchor | sensor: `(5,9)` start; pts/vsync: tick phase needs calibration | ≤ 0.5 ms | `SENS` first vs REC/LED; `--sync-vsync-offset-ms` |
| Readout start phase | unknown until LED/tap | ≤ 0.5 ms | LED pulse/bar position |
| Readout time | sensor Δ **13.9 ms** (24/25/30p), **12.2 ms** (50/60p); ROM T6 10.84/11.69/13.00/18.28 | ≤ 0.5 ms | LED bars/flash vs sensor Δ; `--readout-ms` |
| Clock drift | IMU/HPTimer same 0xC0242014; PTS↔SYNC verify over 10 s | ≤ 0.5 ms/10 s | residual slope |
| Readout direction | assumed top→bottom | verify | LED bar direction |
| Gyroflow import | not run | — | load OUT.MP4 |

## 8. Open items / next experiments

- **On-body: SensorDriverState minimal spy** — does it survive INT-10h (the old heavy ML spy
  asserted at `SensorDriverState.c:2858`)? `sensor=1` in log, `SENS` count == N, Δ vs 13.9/12.2;
  fallback `gyro_probe.sync_sensor=0`. This is the primary path.
- **Movie IS/EIS hook** (only if sensor spy unusable): hook `EISSyncTimer0CBR`/`1CBR`, log
  phase + `FmidGyro`/`SyncTime`/`CBRFrameNo`; EIS-gated (`0xE07CCEEE), so needs
  EIS On + zero output/crop; details in `SENSOR_STATE_SYNC.md`.
- `ExpSyncTimerCBR`/`CBRFrameNo`/`FmidGyro` under lens-IS-only; AF-assist LED control
  (`SetDOSIled`/`LED_AF`) as optical marker fallback.
- RE/test AF-assist LED control (`SetDOSIled`/`LED_AF` @`0xE04D7E24`/`0xE22E8128`) for an
  optical marker; add "blip LED" + sync capture in `gyroprb`.
- Read REC properties on body; measure poll latency; add direct `PROP_MVR_REC_START` hook or
  un-deny if safe (MVR stubs warning).
- Measure PTS↔SYNC residual/jitter and T6 vs LED readout on R8; determine readout direction.
- Real Gyroflow/telemetry-parser import + real R8 MP4.
- Auto-start/stop sync capture at REC; auto LED anchor per clip (once LED control works).

## 9. Files

- `ml_build_r8_150/modules/gyro_probe/gyro_probe.c` — sync mode (SensorDriverState spy,
  HPTimer IMU ISR, CBR tick fallback, REC task, dump); staged
  `sd_card/ML/MODULES/gyroprb.mo` md5 `6d170505cf73d9c65e2fad1fd918807c`.
- `scripts/gyro_to_mp4.py` — `--sync` / `--sync-mode pts|vsync` / `--sync-first-frame` /
  `--sync-vsync-offset-ms` / `--sync-rec` / `--sync-strict`; `scripts/analyze_imu_probe.py`.
- `analysis/SENSOR_STATE_SYNC.md` (SensorDriverState + Movie IS/EIS/LED), `GYRO_ACCEL_HOOK.md`,
  `GYRO_ACCEL_MP4.md`, `GYRO_MP4_EMBED.md`, `GYRO_SYNC_HOST.md`.

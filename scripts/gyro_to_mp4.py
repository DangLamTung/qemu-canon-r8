#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""gyro_to_mp4.py - embed IMU (gyro + accel) telemetry into an MP4 for Gyroflow.

Host-side companion for the R8 IMU logging work: takes a video and an IMU log
(GCSV, Canon GyroRec CSV, or the ML probe CSV) and writes a new MP4 with an
extra ISO-BMFF metadata track (hdlr='meta', stsd='gyrf', 1 sample / video frame,
Gyroflow protobuf Main messages).  It can also emit .jsonl and .gcsv sidecars.

Only stdlib Python is required.  The video/audio tracks are preserved bit-for-bit
(their chunk offsets are never changed); the new metadata track's samples go in a
new mdat appended at the end of the file and the moov is rebuilt.

Formats
-------
gcsv     `t,gx,gy,gz[,ax,ay,az]`, t seconds, gyro deg/s, accel m/s^2.
         Also understands real .gcsv headers (`GYROFLOW IMU LOG`, tscale/gscale/
         ascale, orientation): in auto mode a present scale is applied
         (gscale: rad/s per LSB -> deg/s, ascale: g per LSB -> m/s^2,
         tscale: seconds per LSB); absent scale means the simplified physical
         units above.  Use --gcsv-mode gcsv to force the official defaults
         (tscale=0.001, gscale=1.0 rad/s, ascale=1.0 g) or physical to ignore
         the scale lines.
gyrorec  Canon R8 hidden logger `B:/GyroRec_<n>.csv`:
         gyro  `Num,Pitch,Yaw,Roll,SH1,SH2`  -> (gx,gy,gz) = (Pitch,Yaw,Roll)
         accel `Num,X,Y,Z,SH1,SH2`          -> (ax,ay,az) = (X,Y,Z)
         `--gyro G.csv [--accel A.csv]`, merged by `Num`, time = (Num-Num0)/rate.
         SN1/SH2 are parsed/range-checked but not used for timing (semantics
         unknown; see analysis/GYRO_MP4_EMBED.md).  Assumption: values are
         deg/s and m/s^2; use --gyro-scale/--accel-scale if they are raw counts.
probe    `ts_us,gx,gy,gz,ax,ay,az` (microsecond timestamps), or `ts_us` with
         gx..gz only.  Time in seconds = ts_us/1e6.  Physical units assumed.
         A header whose first column is `us` (the gyroprb sync CSV:
         `us,gx,gy,gz,ax,ay,az`, `us` relative to sync start) is auto-detected
         as probe too.  Raw sensor counts are written as-is: pass
         --gyro-scale/--accel-scale to convert them.
sync     `--sync SYNC.LOG` (only with a probe log; absolute microsecond clock
         shared with SYNC.LOG).  SYNC.LOG is text: `#` comments and rows
         `VSYNC,<t_us>` (one per LiveView frame, CBR_VSYNC) and
         `REC,<t_us>,<ok33>,<v33>,<ok05>,<v05>,<ok02>,<v02>,<st>` (state polls:
         MVR_REC_START, REC_TIME, MVR_REC, SHOOTING_TYPE).  The chosen first
         VSYNC becomes clip t=0; VSYNC timestamps replace the video PTS for
         frame starts, end timestamps and IMU assignment (the metadata track
         itself still uses the video PTS, 1:1 with frames).  REC state infers
         which VSYNC is the first recorded frame; --sync-first-frame overrides.
         --sync-vsync-offset-ms calibrates the VSYNC -> actual frame-start
         latency (it shifts the IMU anchor relative to frames, not the starts).
         See analysis/GYRO_SYNC_HOST.md.

Timing model
------------
The clip clock starts at the first presented video frame (t=0).  Frame PTS come
from the video sample table (stts + ctts + elst, presentation order).  By default
the first IMU sample is also placed at clip time 0 (`--t0-origin first`, same
effective convention as Gyroflow's .gcsv reader); `--t0-origin raw` keeps the raw
IMU clock.  `--t0-offset S` then shifts IMU time: clip_t = (raw_t - origin) + S.
Positive S = IMU log starts S seconds into the clip; negative = IMU started
before the clip (samples before 0 are dropped).

With --sync the anchor is the chosen first VSYNC instead of the first IMU
sample: clip t=0 = actual frame-0 start = VSYNC[first] + offset; starts[k] =
VSYNC[first+k] - VSYNC[first]; IMU clip time = raw_us - (VSYNC[first] + offset).
--t0-offset still adds on top.  A VSYNC-vs-PTS residual is printed (mean,
median, max, rms and jitter = max |residual - median|); because both frame
starts and PTS are normalised to frame 0, the residual measures relative
drift/jitter, not a global VSYNC-vs-PTS phase (that is what
--sync-vsync-offset-ms calibrates).

Each IMU sample is assigned to exactly one frame, to the half-open interval
[PTS_k, PTS_{k+1}) (last frame: [PTS_last, duration)).  FrameMetadata
start_timestamp_us = PTS_k; end_timestamp_us = PTS_k + readout.  The default
readout is the full frame interval (next PTS), a documented simplification: the
R8 sensor readout time is not measured yet.  Pass --readout-ms with a measured
value (or 0 to disable rolling-shutter correction).

Outputs
-------
OUT.mp4 with the metadata track, and with --sidecar also OUT.jsonl and OUT.gcsv.
The protobuf track, JSONL and expected model are built from the same dicts, so
the tool verifies `decoded protobuf sample == parsed JSONL line` exactly.

Usage
-----
  python3 scripts/gyro_to_mp4.py --video IN.mp4 --gyro G.csv --out OUT.mp4 --sidecar
  python3 scripts/gyro_to_mp4.py --inspect OUT.mp4 --dump-meta 2   # inspect only
"""
from __future__ import annotations

import argparse
import bisect
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Optional

VERSION = "1.1.0"
MAGIC_STRING = "GyroflowProtobuf"
PROTOCOL_VERSION = 1
G0 = 9.80665
DEG2RAD = math.pi / 180.0
MATRIX_IDENTITY = struct.pack(">9i", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000)

READOUT_NAMES = ["TopToBottom", "BottomToTop", "RightToLeft", "LeftToRight"]
READOUT_TO_INT = {n: i for i, n in enumerate(READOUT_NAMES)}
# proto enum -> numeric value used in the .gcsv header (docs: 2=left-to-right, 3=right-to-left)
GCsv_READOUT = {0: 0, 1: 1, 2: 3, 3: 2}
DIRECTION_ALIASES = {
    "top": 0, "top-to-bottom": 0, "top_to_bottom": 0, "toptobottom": 0, "0": 0,
    "bottom": 1, "bottom-to-top": 1, "bottom_to_top": 1, "bottomtotop": 1, "1": 1,
    "right": 2, "right-to-left": 2, "right_to_left": 2, "righttoleft": 2, "2": 2,
    "left": 3, "left-to-right": 3, "left_to_right": 3, "lefttoright": 3, "3": 3,
}


class ToolError(Exception):
    pass


def info(msg: str) -> None:
    print(msg, flush=True)


def warn(msg: str) -> None:
    print("WARNING: " + msg, file=sys.stderr, flush=True)


# --------------------------------------------------------------------------- #
# scalar helpers
# --------------------------------------------------------------------------- #
def f32(v: float) -> float:
    """Round a Python float to the nearest IEEE-754 float32 (protobuf `float`)."""
    return struct.unpack("<f", struct.pack("<f", float(v)))[0]


def _finite(v: float, what: str) -> float:
    v = float(v)
    if not math.isfinite(v):
        raise ToolError(f"non-finite value in {what}: {v!r}")
    return v


def _to_float(cell: str, what: str) -> float:
    try:
        return float(cell)
    except (TypeError, ValueError):
        raise ToolError(f"bad {what}: {cell!r}")


# --------------------------------------------------------------------------- #
# input model + parsers
# --------------------------------------------------------------------------- #
@dataclass
class RawImu:
    t: float                      # raw seconds
    gyro: tuple[float, float, float]      # deg/s
    accel: Optional[tuple[float, float, float]] = None  # m/s^2


@dataclass
class LoadedImu:
    samples: list[RawImu]
    fmt: str
    source: str
    orientation_from_file: Optional[str] = None
    notes: dict[str, Any] = field(default_factory=dict)


def _read_lines(path: str) -> list[str]:
    try:
        with open(path, "r", encoding="utf-8-sig", errors="replace") as f:
            return f.read().splitlines()
    except OSError as e:
        raise ToolError(f"cannot read {path}: {e}")


def _cells(line: str) -> list[str]:
    return [c.strip().strip('"') for c in line.split(",")]


def _is_number(s: str) -> bool:
    try:
        float(s)
        return True
    except (TypeError, ValueError):
        return False


def _header_block(lines: list[str]) -> tuple[dict[str, str], list[str], list[str]]:
    """Split a GCSV-like file into (key/value header, column names, raw data lines)."""
    header: dict[str, str] = {}
    cols: Optional[list[str]] = None
    data: list[str] = []
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cells = _cells(line)
        low0 = cells[0].lower()
        if low0 in ("gyroflow imu log", "camera imu log"):
            continue
        if cols is None and not data:
            if len(cells) >= 3 and low0 in ("t", "time", "timestamp"):
                cols = [c.lower() for c in cells]
                continue
            if len(cells) == 2 and not _is_number(cells[0]):
                header[cells[0].lower()] = cells[1]
                continue
        if cols is None and len(cells) >= 3 and cells[0].lower() in ("t", "time", "timestamp"):
            cols = [c.lower() for c in cells]
            continue
        data.append(line)
    if cols is None:
        cols = ["t", "gx", "gy", "gz"] if data and len(_cells(data[0])) < 7 else (
            ["t", "gx", "gy", "gz", "ax", "ay", "az"] if data else [])
    return header, cols, data


def _col_index(cols: list[str], names: tuple[str, ...], default: Optional[int] = None) -> Optional[int]:
    for n in names:
        if n in cols:
            return cols.index(n)
    return default


def parse_gcsv(path: str, gcsv_mode: str) -> LoadedImu:
    lines = _read_lines(path)
    header, cols, data = _header_block(lines)
    ti = _col_index(cols, ("t", "time", "timestamp"), 0)
    gx = _col_index(cols, ("gx", "gyro_x", "g_x"), 1)
    gy = _col_index(cols, ("gy", "gyro_y", "g_y"), 2)
    gz = _col_index(cols, ("gz", "gyro_z", "g_z"), 3)
    ax = _col_index(cols, ("ax", "accel_x", "a_x"), 4 if len(cols) >= 7 else None)
    ay = _col_index(cols, ("ay", "accel_y", "a_y"), 5 if len(cols) >= 7 else None)
    az = _col_index(cols, ("az", "accel_z", "a_z"), 6 if len(cols) >= 7 else None)
    if ti is None or gx is None or gy is None or gz is None:
        raise ToolError(f"{path}: cannot identify t,gx,gy,gz columns (got {cols})")

    def scale(key: str) -> Optional[float]:
        if key not in header:
            return None
        try:
            return float(header[key])
        except ValueError:
            raise ToolError(f"{path}: bad {key} value {header[key]!r}")

    tscale, gscale, ascale = scale("tscale"), scale("gscale"), scale("ascale")
    if gcsv_mode == "physical":
        tscale = gscale = ascale = None
    elif gcsv_mode == "gcsv":
        tscale = 0.001 if tscale is None else tscale
        gscale = 1.0 if gscale is None else gscale
        ascale = 1.0 if ascale is None else ascale

    # auto: use each scale when present; otherwise assume the simplified physical units.
    t_mul = 1.0 if tscale is None else tscale
    g_mul = 1.0 if gscale is None else gscale * 180.0 / math.pi   # rad/s -> deg/s
    a_mul = 1.0 if ascale is None else ascale * G0               # g -> m/s^2
    samples: list[RawImu] = []
    has_accel_cols = ax is not None and ay is not None and az is not None
    partial_accel = False
    for line in data:
        cells = _cells(line)
        if _is_number(cells[0]) is False or len(cells) <= max(ti, gx, gy, gz):
            continue
        try:
            t = float(cells[ti]) * t_mul
            g = (float(cells[gx]) * g_mul, float(cells[gy]) * g_mul, float(cells[gz]) * g_mul)
            acc: Optional[tuple[float, float, float]] = None
            if has_accel_cols and len(cells) > max(ax, ay, az):
                acc = (float(cells[ax]) * a_mul, float(cells[ay]) * a_mul, float(cells[az]) * a_mul)
            elif has_accel_cols:
                partial_accel = True
        except (ValueError, IndexError):
            continue
        samples.append(RawImu(t, g, acc))
    if partial_accel:
        warn(f"{path}: some rows lack accel columns; accel only present on complete rows")
    if not samples:
        raise ToolError(f"{path}: no IMU rows parsed")
    return LoadedImu(
        samples=samples, fmt="gcsv", source=os.path.basename(path),
        orientation_from_file=header.get("orientation") or None,
        notes={"tscale": tscale, "gscale": gscale, "ascale": ascale,
               "gcsv_mode": gcsv_mode, "header_keys": sorted(header.keys())},
    )


def parse_probe(path: str) -> LoadedImu:
    lines = _read_lines(path)
    cols: Optional[list[str]] = None
    data: list[str] = []
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cells = _cells(line)
        if cols is None:
            if not _is_number(cells[0]):
                cols = [c.lower() for c in cells]
                continue
            # headerless probe: assumed ts_us,gx,gy,gz[,ax,ay,az]
            cols = ["ts_us", "gx", "gy", "gz", "ax", "ay", "az"]
        data.append(line)
    if cols is None:
        cols = ["ts_us", "gx", "gy", "gz", "ax", "ay", "az"]
    tc = _col_index(cols, ("ts_us", "time_us", "timestamp_us", "us", "t_us", "ts_ms", "time_ms", "ts_ns", "ts", "t", "time", "timestamp"), 0)
    if tc is None:
        raise ToolError(f"{path}: cannot identify timestamp column (got {cols})")
    tname = cols[tc]
    if tname.endswith("_us") or tname in ("us", "ts_us"):
        tdiv = 1e6
    elif tname.endswith("_ms"):
        tdiv = 1e3
    elif tname.endswith("_ns"):
        tdiv = 1e9
    else:
        tdiv = 1.0
    gx = _col_index(cols, ("gx", "gyro_x"), 1)
    gy = _col_index(cols, ("gy", "gyro_y"), 2)
    gz = _col_index(cols, ("gz", "gyro_z"), 3)
    ax = _col_index(cols, ("ax", "accel_x"), 4 if len(cols) >= 7 else None)
    ay = _col_index(cols, ("ay", "accel_y"), 5 if len(cols) >= 7 else None)
    az = _col_index(cols, ("az", "accel_z"), 6 if len(cols) >= 7 else None)
    if None in (gx, gy, gz):
        raise ToolError(f"{path}: cannot identify gx,gy,gz columns (got {cols})")
    samples: list[RawImu] = []
    partial_accel = False
    for line in data:
        cells = _cells(line)
        if not cells or not _is_number(cells[0]):
            continue
        try:
            t = float(cells[tc]) / tdiv
            g = (float(cells[gx]), float(cells[gy]), float(cells[gz]))
            acc: Optional[tuple[float, float, float]] = None
            if ax is not None and ay is not None and az is not None and len(cells) > max(ax, ay, az):
                acc = (float(cells[ax]), float(cells[ay]), float(cells[az]))
            elif ax is not None and ay is not None and az is not None:
                partial_accel = True
        except (ValueError, IndexError):
            continue
        samples.append(RawImu(t, g, acc))
    if partial_accel:
        warn(f"{path}: some probe rows lack accel columns; accel only present on complete rows")
    if not samples:
        raise ToolError(f"{path}: no IMU rows parsed")
    return LoadedImu(samples=samples, fmt="probe", source=os.path.basename(path),
                     notes={"time_column": tname, "time_divisor": tdiv})


@dataclass
class GRRecRows:
    rows: list[tuple[int, tuple[float, float, float], Optional[int], Optional[int]]]
    header_cells: list[str]
    role: str
    sh1_range: Optional[tuple[int, int]] = None
    sh2_range: Optional[tuple[int, int]] = None


def sniff_gyrorec_role(path: str) -> Optional[str]:
    try:
        lines = _read_lines(path)
    except ToolError:
        return None
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cells = [c.lower() for c in _cells(line)]
        if "num" in cells:
            if any(c in cells for c in ("pitch", "yaw", "roll")):
                return "gyro"
            if {"x", "y", "z"} <= set(cells):
                return "accel"
            return None
    return None


def parse_gyrorec(path: str, role: str) -> GRRecRows:
    """role: 'gyro' (Pitch,Yaw,Roll) or 'accel' (X,Y,Z)."""
    lines = _read_lines(path)
    header: Optional[list[str]] = None
    data_lines: list[str] = []
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cells = [c.strip() for c in _cells(line)]
        low = [c.lower() for c in cells]
        if "num" in low and header is None:
            header = low
            continue
        if header is not None and "num" in low:
            continue  # repeated header
        if header is None:
            header = ["num", "pitch", "yaw", "roll", "sh1", "sh2"] if role == "gyro" else ["num", "x", "y", "z", "sh1", "sh2"]
        data_lines.append(line)
    if header is None:
        raise ToolError(f"{path}: empty file")
    ni = _col_index(header, ("num",), 0)
    if role == "gyro":
        vi = [_col_index(header, ("pitch",), 1), _col_index(header, ("yaw",), 2), _col_index(header, ("roll",), 3)]
    else:
        vi = [_col_index(header, ("x",), 1), _col_index(header, ("y",), 2), _col_index(header, ("z",), 3)]
    if ni is None or any(v is None for v in vi):
        raise ToolError(f"{path}: header {header} does not look like a GyroRec {role} CSV")
    si1 = _col_index(header, ("sh1",))
    si2 = _col_index(header, ("sh2",))
    rows: list[tuple[int, tuple[float, float, float], Optional[int], Optional[int]]] = []
    sh1s: list[int] = []
    sh2s: list[int] = []
    for line in data_lines:
        cells = _cells(line)
        if not cells or not _is_number(cells[0]):
            continue
        try:
            num = int(float(cells[ni]))
            vals = (float(cells[vi[0]]), float(cells[vi[1]]), float(cells[vi[2]]))
        except (ValueError, IndexError):
            continue
        s1 = s2 = None
        if si1 is not None and si1 < len(cells) and _is_number(cells[si1]):
            s1 = int(float(cells[si1]))
            sh1s.append(s1)
        if si2 is not None and si2 < len(cells) and _is_number(cells[si2]):
            s2 = int(float(cells[si2]))
            sh2s.append(s2)
        rows.append((num, vals, s1, s2))
    if not rows:
        raise ToolError(f"{path}: no rows parsed")
    return GRRecRows(rows=rows, header_cells=header, role=role,
                     sh1_range=(min(sh1s), max(sh1s)) if sh1s else None,
                     sh2_range=(min(sh2s), max(sh2s)) if sh2s else None)


def _median_dt(times: list[float]) -> float:
    ds = sorted(b - a for a, b in zip(times, times[1:]) if b > a)
    return ds[len(ds) // 2] if ds else 0.0


def parse_timed_accel(path: str) -> list[tuple[float, tuple[float, float, float]]]:
    """Generic timestamped accel sidecar: time in s (or ts_us/ms/ns), + ax,ay,az (m/s^2)."""
    lines = _read_lines(path)
    header_line = None
    for raw in lines:
        line = raw.strip()
        if line and not line.startswith("#"):
            header_line = line
            break
    if header_line is None:
        raise ToolError(f"{path}: empty")
    cells0 = [c.lower() for c in _cells(header_line)]
    # header or headerless (t,ax,ay,az)
    if _is_number(cells0[0]):
        cols = ["t", "ax", "ay", "az"]
        data = [l.strip() for l in lines if l.strip() and not l.strip().startswith("#")]
    else:
        cols = cells0
        data = [l.strip() for l in lines if l.strip() and not l.strip().startswith("#")][1:]
    tc = _col_index(cols, ("t", "time", "ts", "ts_us", "time_us", "timestamp_us", "ts_ms", "ts_ns"), 0)
    ax = _col_index(cols, ("ax", "accel_x"), 1)
    ay = _col_index(cols, ("ay", "accel_y"), 2)
    az = _col_index(cols, ("az", "accel_z"), 3)
    if tc is None or None in (ax, ay, az):
        raise ToolError(f"{path}: accel CSV needs a time column + ax,ay,az (got {cols})")
    tname = cols[tc]
    tdiv = 1e6 if tname.endswith("_us") or tname == "us" else 1e3 if tname.endswith("_ms") else 1e9 if tname.endswith("_ns") else 1.0
    out: list[tuple[float, tuple[float, float, float]]] = []
    for line in data:
        c = _cells(line)
        if not c or not _is_number(c[0]):
            continue
        try:
            out.append((float(c[tc]) / tdiv, (float(c[ax]), float(c[ay]), float(c[az]))))
        except (ValueError, IndexError):
            continue
    out.sort(key=lambda x: x[0])
    return out


def merge_timed_accel(samples: list[RawImu], acc: list[tuple[float, tuple[float, float, float]]]) -> None:
    if not acc:
        raise ToolError("accel file has no rows")
    ts = [a[0] for a in acc]
    gdt = _median_dt([s.t for s in samples])
    adt = _median_dt(ts)
    tol = 0.75 * max(gdt, adt, 1e-6)
    matched = 0
    for s in samples:
        if s.accel is not None:
            continue
        i = bisect.bisect_left(ts, s.t)
        best = None
        for j in (i - 1, i):
            if 0 <= j < len(ts):
                d = abs(ts[j] - s.t)
                if best is None or d < best[0]:
                    best = (d, j)
        if best is not None and best[0] <= tol:
            s.accel = acc[best[1]][1]
            matched += 1
    if matched == 0:
        raise ToolError("accel CSV timestamps do not overlap the gyro timestamps (same raw clock required)")
    if matched < len(samples):
        warn(f"accel matched {matched}/{len(samples)} gyro samples (tol {tol*1000:.2f} ms)")


def sniff_format(path: str) -> str:
    try:
        lines = _read_lines(path)
    except ToolError:
        return "gcsv"
    head = []
    for raw in lines:
        s = raw.strip()
        if s and not s.startswith("#"):
            head.append(s)
        if len(head) >= 5:
            break
    if not head:
        return "gcsv"
    first = head[0].strip().upper()
    if first.startswith("GYROFLOW IMU LOG") or first.startswith("CAMERA IMU LOG"):
        return "gcsv"
    for s in head:
        cells = [c.strip().lower() for c in _cells(s)]
        if "num" in cells:
            if any(c in cells for c in ("pitch", "yaw", "roll")):
                return "gyrorec"
            if {"x", "y", "z"} <= set(cells):
                return "gyrorec"
        if any(c in cells for c in ("ts_us", "time_us", "timestamp_us", "ts_ms", "ts_ns")):
            return "probe"
        # gyroprb sync CSV: `us,gx,gy,gz,ax,ay,az` (us relative to sync start)
        if cells and cells[0] in ("us", "t_us") and any(c in cells for c in ("gx", "gy", "gz")):
            return "probe"
        if cells and cells[0] in ("t", "time", "timestamp") and any(c in cells for c in ("gx", "gy", "gz")):
            return "gcsv"
    return "gcsv"


def load_imu(args: argparse.Namespace) -> LoadedImu:
    fmt = args.format if args.format != "auto" else sniff_format(args.gyro)
    if fmt == "gyrorec":
        gp, ap = args.gyro, args.accel
        grole = sniff_gyrorec_role(gp)
        arole = sniff_gyrorec_role(ap) if ap else None
        if grole == "accel" and ap and arole == "gyro":
            gp, ap = ap, gp
            grole, arole = arole, grole
            info("  (swapped --gyro/--accel: --gyro file is the accel log)")
        if grole == "accel":
            raise ToolError(f"{gp} looks like an accelerometer-only GyroRec CSV; give the gyro (Pitch/Yaw/Roll) file as --gyro")
        g = parse_gyrorec(gp, "gyro")
        a = parse_gyrorec(ap, "accel") if ap else None
        amap: dict[int, tuple[float, float, float]] = {}
        if a is not None:
            for num, vals, _, _ in a.rows:
                amap[num] = vals
        eff_rate = args.rate / args.freq_div
        if eff_rate <= 0:
            raise ToolError("--rate and --freq-div must be positive")
        gn = sorted(g.rows, key=lambda r: r[0])
        num0 = gn[0][0]
        samples: list[RawImu] = []
        missing_acc = 0
        for num, vals, _, _ in gn:
            acc = amap.get(num) if a is not None else None
            if a is not None and acc is None:
                missing_acc += 1
            samples.append(RawImu((num - num0) / eff_rate, vals, acc))
        if a is not None:
            extra = len(set(amap) - {r[0] for r in gn})
            info(f"  GyroRec: gyro {len(gn)} rows, accel {len(a.rows)} rows, merged by Num: "
                 f"{len(gn)-missing_acc} matched, {missing_acc} gyro rows without accel, {extra} unused accel rows")
            if missing_acc == len(gn):
                raise ToolError("GyroRec gyro and accel files share no Num values")
        note = {"rate": args.rate, "freq_div": args.freq_div, "effective_rate": eff_rate,
                "num0": num0, "accel_rows": len(a.rows) if a else 0,
                "sh1_range": g.sh1_range, "sh2_range": g.sh2_range,
                "accel_sh1_range": a.sh1_range if a else None, "accel_sh2_range": a.sh2_range if a else None}
        return LoadedImu(samples=samples, fmt="gyrorec",
                         source=os.path.basename(gp) + ("+" + os.path.basename(ap) if ap else ""),
                         notes=note)
    if fmt == "probe":
        loaded = parse_probe(args.gyro)
    elif fmt == "gcsv":
        loaded = parse_gcsv(args.gyro, args.gcsv_mode)
    else:
        raise ToolError(f"unknown format {fmt!r}")
    if args.accel:
        if any(s.accel is not None for s in loaded.samples):
            raise ToolError("gyro input already contains accelerometer columns; --accel not needed")
        if sniff_gyrorec_role(args.accel) is not None:
            raise ToolError("--accel with a non-gyrorec gyro file must be a timestamped CSV (t or ts_us + ax,ay,az), not a GyroRec file")
        acc = parse_timed_accel(args.accel)
        merge_timed_accel(loaded.samples, acc)
        loaded.source += "+" + os.path.basename(args.accel)
        loaded.notes["accel_merged_from"] = os.path.basename(args.accel)
    return loaded


# --------------------------------------------------------------------------- #
# axis remap
# --------------------------------------------------------------------------- #
def parse_axis_order(spec: str) -> tuple[list[int], list[int]]:
    """Return (perm, signs): out[i] = signs[i] * raw[perm[i]].
    Accepts Gyroflow style 'YxZ' or comma form 'x,-y,z' / '-x,y,z'."""
    s = spec.strip()
    if "," in s:
        parts = [p.strip() for p in s.split(",")]
        compact = False
    else:
        parts = list(s.replace(" ", ""))
        compact = True
    if len(parts) != 3:
        raise ToolError(f"bad axis order {spec!r}: need 3 axes, e.g. xyz, YxZ, -x,y,z")
    # Sign convention:
    #  - comma form: explicit '-' prefix negates (e.g. -x,y,z); case ignored.
    #  - compact form with any uppercase letter: Gyroflow imu_orientation style,
    #    uppercase = +, lowercase = - (e.g. YxZ -> (raw_y, -raw_x, raw_z)).
    #  - all-lowercase compact form: plain permutation, all positive (e.g. xyz,
    #    xzy), matching the CLI examples in the task.
    gyroflow_case_signs = compact and any(c.isupper() for c in s)
    perm: list[int] = []
    signs: list[int] = []
    for p in parts:
        sign = 1
        while p and p[0] in "+-":
            if p[0] == "-":
                sign = -sign
            p = p[1:]
        if gyroflow_case_signs and p.islower():
            sign = -sign
        p = p.upper()
        if p not in ("X", "Y", "Z"):
            raise ToolError(f"bad axis order {spec!r}: axis {p!r} is not x, y or z")
        perm.append("XYZ".index(p))
        signs.append(sign)
    if sorted(perm) != [0, 1, 2]:
        raise ToolError(f"bad axis order {spec!r}: each axis must appear exactly once")
    return perm, signs


def remap_vec(v: tuple[float, float, float], order: tuple[list[int], list[int]]) -> tuple[float, float, float]:
    perm, signs = order
    return (signs[0] * v[perm[0]], signs[1] * v[perm[1]], signs[2] * v[perm[2]])


def normalize_orientation(s: str) -> str:
    t = s.strip()
    if len(t) != 3 or any(c not in "XYZxyz" for c in t):
        raise ToolError(f"bad --imu-orientation {s!r}: need 3 chars from X,Y,Z,x,y,z (e.g. XYZ or YxZ)")
    return t


# --------------------------------------------------------------------------- #
# protobuf wire codec (only the messages/fields we use; see analysis/gyroflow.proto)
# --------------------------------------------------------------------------- #
def _varint(n: int) -> bytes:
    if n < 0:
        n &= (1 << 64) - 1
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def _key(field_no: int, wire: int) -> bytes:
    return _varint((field_no << 3) | wire)


def w_str(field_no: int, s: str) -> bytes:
    b = s.encode("utf-8")
    return _key(field_no, 2) + _varint(len(b)) + b


def w_bytes(field_no: int, b: bytes) -> bytes:
    return _key(field_no, 2) + _varint(len(b)) + b


def w_uint(field_no: int, n: int) -> bytes:
    return _key(field_no, 0) + _varint(n)


def w_int32(field_no: int, n: int) -> bytes:
    return _key(field_no, 0) + _varint(int(n))


def w_float(field_no: int, v: float) -> bytes:
    return _key(field_no, 5) + struct.pack("<f", float(v))


def w_double(field_no: int, v: float) -> bytes:
    return _key(field_no, 1) + struct.pack("<d", float(v))


# JSON (proto3 canonical, lowerCamelCase) key -> (field number, type)
CAMERA_FIELDS = [
    ("cameraBrand", 1, "string"), ("cameraModel", 2, "string"),
    ("cameraSerialNumber", 3, "string"), ("firmwareVersion", 4, "string"),
    ("lensBrand", 5, "string"), ("lensModel", 6, "string"),
    ("pixelPitchXNm", 7, "uint32"), ("pixelPitchYNm", 8, "uint32"),
    ("sensorPixelWidth", 9, "uint32"), ("sensorPixelHeight", 10, "uint32"),
    ("cropFactor", 11, "float"), ("lensProfile", 12, "string"),
    ("imuOrientation", 13, "string"), ("additionalData", 16, "string"),
]
CLIP_FIELDS = [
    ("frameWidth", 1, "uint32"), ("frameHeight", 2, "uint32"),
    ("durationUs", 3, "double"), ("recordFrameRate", 4, "float"),
    ("sensorFrameRate", 5, "float"), ("fileFrameRate", 6, "float"),
    ("rotationDegrees", 7, "int32"), ("imuSampleRate", 8, "uint32"),
    ("colorProfile", 9, "string"), ("pixelAspectRatio", 10, "float"),
    ("frameReadoutTimeUs", 11, "double"), ("frameReadoutDirection", 12, "enum"),
]
IMU_FIELDS = [
    ("sampleTimestampUs", 1, "double"), ("gyroscopeX", 2, "float"),
    ("gyroscopeY", 3, "float"), ("gyroscopeZ", 4, "float"),
    ("accelerometerX", 5, "float"), ("accelerometerY", 6, "float"),
    ("accelerometerZ", 7, "float"), ("magnetometerX", 8, "float"),
    ("magnetometerY", 9, "float"), ("magnetometerZ", 10, "float"),
]
FRAME_FIELDS = [
    ("startTimestampUs", 1, "double"), ("endTimestampUs", 2, "double"),
    ("frameNumber", 3, "uint32"),
]


def _encode_scalar(field_no: int, typ: str, val: Any) -> bytes:
    if typ == "string":
        return w_str(field_no, val)
    if typ == "uint32":
        return w_uint(field_no, int(val))
    if typ == "int32":
        return w_int32(field_no, int(val))
    if typ == "float":
        return w_float(field_no, val)
    if typ == "double":
        return w_double(field_no, val)
    if typ == "enum":
        if isinstance(val, str):
            if val not in READOUT_TO_INT:
                raise ToolError(f"unknown enum {val!r}")
            val = READOUT_TO_INT[val]
        return w_uint(field_no, int(val))
    raise ToolError(f"bad scalar type {typ}")


def encode_spec(d: dict, spec: list[tuple[str, int, str]]) -> bytes:
    out = bytearray()
    for key, field_no, typ in spec:
        if key not in d or d[key] is None:
            continue
        if typ == "string" and d[key] == "":
            continue
        out += _encode_scalar(field_no, typ, d[key])
    return bytes(out)


def encode_camera(d: dict) -> bytes:
    return encode_spec(d, CAMERA_FIELDS)


def encode_clip(d: dict) -> bytes:
    return encode_spec(d, CLIP_FIELDS)


def encode_header(d: dict) -> bytes:
    return w_bytes(1, encode_camera(d["camera"])) + w_bytes(2, encode_clip(d["clip"]))


def encode_imu(d: dict) -> bytes:
    return encode_spec(d, IMU_FIELDS)


def encode_frame(d: dict) -> bytes:
    out = bytearray(encode_spec(d, FRAME_FIELDS))
    for imu in d.get("imu", []):
        out += w_bytes(17, encode_imu(imu))
    return bytes(out)


def encode_main(header: Optional[dict], frame: dict, with_protocol: bool) -> bytes:
    out = bytearray(w_str(1, MAGIC_STRING))
    if with_protocol:
        out += w_uint(2, PROTOCOL_VERSION)
    if header is not None:
        out += w_bytes(3, encode_header(header))
    out += w_bytes(4, encode_frame(frame))
    return bytes(out)


# ------------------------------ decoder ------------------------------------ #
def _read_varint(data: bytes, pos: int) -> tuple[int, int]:
    shift = 0
    result = 0
    while True:
        if pos >= len(data):
            raise ToolError("truncated protobuf varint")
        b = data[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        if not (b & 0x80):
            return result, pos
        shift += 7
        if shift > 70:
            raise ToolError("protobuf varint too long")


def read_fields(data: bytes) -> list[tuple[int, int, Any]]:
    out: list[tuple[int, int, Any]] = []
    pos = 0
    while pos < len(data):
        key, pos = _read_varint(data, pos)
        field_no, wire = key >> 3, key & 7
        if field_no == 0:
            raise ToolError("protobuf field number 0")
        if wire == 0:
            val, pos = _read_varint(data, pos)
        elif wire == 1:
            if pos + 8 > len(data):
                raise ToolError("truncated protobuf fixed64")
            val = data[pos:pos + 8]; pos += 8
        elif wire == 2:
            ln, pos = _read_varint(data, pos)
            if pos + ln > len(data):
                raise ToolError("truncated protobuf length-delimited field")
            val = data[pos:pos + ln]; pos += ln
        elif wire == 5:
            if pos + 4 > len(data):
                raise ToolError("truncated protobuf fixed32")
            val = data[pos:pos + 4]; pos += 4
        else:
            raise ToolError(f"unsupported protobuf wire type {wire}")
        out.append((field_no, wire, val))
    return out


def _decode_scalar(typ: str, wire: int, val: Any) -> Any:
    if typ == "string":
        if wire != 2:
            raise ToolError("expected string wire type")
        return val.decode("utf-8")
    if typ in ("uint32", "enum"):
        if wire != 0:
            raise ToolError("expected varint")
        v = val
        if typ == "enum":
            if v >= len(READOUT_NAMES):
                raise ToolError(f"bad readout enum {v}")
            return READOUT_NAMES[v]
        return v
    if typ == "int32":
        if wire != 0:
            raise ToolError("expected varint")
        v = val
        if v >= (1 << 63):
            v -= (1 << 64)
        return v
    if typ == "float":
        if wire != 5:
            raise ToolError("expected fixed32")
        return struct.unpack("<f", val)[0]
    if typ == "double":
        if wire != 1:
            raise ToolError("expected fixed64")
        return struct.unpack("<d", val)[0]
    raise ToolError(f"bad scalar type {typ}")


def decode_spec(data: bytes, spec: list[tuple[str, int, str]]) -> dict:
    by_field = {field_no: (key, typ) for key, field_no, typ in spec}
    out: dict = {}
    for field_no, wire, raw in read_fields(data):
        if field_no not in by_field:
            continue
        key, typ = by_field[field_no]
        out[key] = _decode_scalar(typ, wire, raw)
    return out


def decode_main(data: bytes) -> dict:
    out: dict = {}
    for field_no, wire, raw in read_fields(data):
        if field_no == 1:
            out["magicString"] = _decode_scalar("string", wire, raw)
        elif field_no == 2:
            out["protocolVersion"] = _decode_scalar("uint32", wire, raw)
        elif field_no == 3:
            hdr = {}
            for f, w, r in read_fields(raw):
                if f == 1:
                    hdr["camera"] = decode_spec(r, CAMERA_FIELDS)
                elif f == 2:
                    hdr["clip"] = decode_spec(r, CLIP_FIELDS)
            out["header"] = hdr
        elif field_no == 4:
            frame = decode_spec(raw, FRAME_FIELDS)
            imus = []
            for f, w, r in read_fields(raw):
                if f == 17:
                    imus.append(decode_spec(r, IMU_FIELDS))
            frame["imu"] = imus
            out["frame"] = frame
    return out


# --------------------------------------------------------------------------- #
# preparation: units, axes, t0, frame assignment
# --------------------------------------------------------------------------- #
@dataclass
class ImuPoint:
    t_us: float
    gyro: tuple[float, float, float]
    accel: Optional[tuple[float, float, float]]


@dataclass
class PreparedImu:
    points: list[ImuPoint]
    orientation: str
    imu_rate: int
    fmt: str
    source: str
    notes: dict
    dropped_dupes: int


def prepare_imu(args: argparse.Namespace, loaded: LoadedImu) -> PreparedImu:
    g_order = parse_axis_order(args.gyro_order) if args.gyro_order else None
    a_order = parse_axis_order(args.accel_order) if args.accel_order else None
    if a_order is None and g_order is not None:
        a_order = g_order
    if args.imu_orientation:
        orient_out = normalize_orientation(args.imu_orientation)
    elif g_order is not None:
        orient_out = "XYZ"  # data was remapped into the declared camera frame
    elif loaded.orientation_from_file:
        orient_out = normalize_orientation(loaded.orientation_from_file)
    else:
        orient_out = "XYZ"
    if a_order is not None and g_order is None and not args.imu_orientation and orient_out != "XYZ":
        warn(f"accel remapped but gyro not; header imuOrientation={orient_out} applies to both in Gyroflow")

    gs, as_ = args.gyro_scale, args.accel_scale
    samples = loaded.samples
    origin = samples[0].t if args.t0_origin == "first" else 0.0
    points: list[ImuPoint] = []
    for s in samples:
        _finite(s.t, "IMU timestamp")
        g = s.gyro
        if g_order is not None:
            g = remap_vec(g, g_order)
        g = (g[0] * gs, g[1] * gs, g[2] * gs)
        a = s.accel
        if a is not None:
            if a_order is not None:
                a = remap_vec(a, a_order)
            a = (a[0] * as_, a[1] * as_, a[2] * as_)
        for v in g + (a or ()):
            _finite(v, "IMU sample")
        t_us = round((s.t - origin + args.t0_offset) * 1e6)
        points.append(ImuPoint(float(t_us),
                               (f32(g[0]), f32(g[1]), f32(g[2])),
                               (f32(a[0]), f32(a[1]), f32(a[2])) if a is not None else None))
    points.sort(key=lambda p: p.t_us)
    dedup: list[ImuPoint] = []
    dupes = 0
    for p in points:
        if dedup and abs(p.t_us - dedup[-1].t_us) < 0.5:
            dupes += 1
            continue
        dedup.append(p)
    points = dedup
    if dupes:
        warn(f"dropped {dupes} duplicate IMU timestamp(s)")

    if args.imu_rate is not None:
        rate = int(args.imu_rate)
    elif loaded.fmt == "gyrorec":
        rate = int(round(args.rate / args.freq_div))
    else:
        raw_t = [s.t for s in samples]
        raw_t.sort()
        med = _median_dt(raw_t)
        rate = int(round(1.0 / med)) if med > 0 else 0
        if rate and not (0.5 * rate <= 1.0 / med <= 2.0 * rate):
            rate = 0
    if rate <= 0 and loaded.fmt == "gyrorec":
        rate = int(round(args.rate / args.freq_div))
    return PreparedImu(points=points, orientation=orient_out, imu_rate=rate,
                       fmt=loaded.fmt, source=loaded.source, notes=loaded.notes,
                       dropped_dupes=dupes)


# --------------------------------------------------------------------------- #
# ISO-BMFF reader
# --------------------------------------------------------------------------- #
class MP4Error(ToolError):
    pass


@dataclass
class Box:
    type: bytes
    offset: int          # offset within the buffer/file
    size: int
    header_size: int

    @property
    def payload_offset(self) -> int:
        return self.offset + self.header_size

    @property
    def end(self) -> int:
        return self.offset + self.size


def iter_boxes(buf: bytes, start: int = 0, end: Optional[int] = None):
    end = len(buf) if end is None else end
    pos = start
    while pos + 8 <= end:
        size, typ = struct.unpack_from(">I4s", buf, pos)
        hdr = 8
        if size == 1:
            if pos + 16 > end:
                raise MP4Error(f"truncated 64-bit box at {pos}")
            size = struct.unpack_from(">Q", buf, pos + 8)[0]
            hdr = 16
        elif size == 0:
            size = end - pos
        if size < hdr or pos + size > end:
            raise MP4Error(f"bad box {typ!r} size {size} at {pos} (limit {end})")
        yield Box(typ, pos, size, hdr)
        pos += size


@dataclass
class TopBox:
    type: bytes
    offset: int
    size: int
    header_size: int

    @property
    def end(self) -> int:
        return self.offset + self.size


def scan_top_boxes(path: str) -> list[TopBox]:
    file_size = os.path.getsize(path)
    out: list[TopBox] = []
    pos = 0
    with open(path, "rb") as f:
        while pos < file_size:
            f.seek(pos)
            hdr = f.read(8)
            if len(hdr) < 8:
                raise MP4Error(f"{path}: truncated top-level box header at {pos}")
            size, typ = struct.unpack(">I4s", hdr)
            hs = 8
            if size == 1:
                ext = f.read(8)
                if len(ext) < 8:
                    raise MP4Error(f"{path}: truncated 64-bit box header at {pos}")
                size = struct.unpack(">Q", ext)[0]
                hs = 16
            elif size == 0:
                size = file_size - pos
            if size < hs or pos + size > file_size:
                raise MP4Error(f"{path}: bad top-level box {typ!r} size {size} at {pos} (file size {file_size})")
            out.append(TopBox(typ, pos, size, hs))
            pos += size
    return out


def _u32(b: bytes, o: int) -> int:
    return struct.unpack_from(">I", b, o)[0]


def _parse_tkhd(p: bytes) -> dict:
    ver = p[0]
    flags = int.from_bytes(p[1:4], "big")
    if ver == 0:
        track_id = _u32(p, 12); duration = _u32(p, 20)
        matrix = struct.unpack_from(">9i", p, 40)
        width = _u32(p, 76); height = _u32(p, 80)
    elif ver == 1:
        track_id = _u32(p, 20); duration = struct.unpack_from(">Q", p, 28)[0]
        matrix = struct.unpack_from(">9i", p, 52)
        width = _u32(p, 88); height = _u32(p, 92)
    else:
        raise MP4Error(f"unsupported tkhd version {ver}")
    rot = 0
    a, b, c, d = matrix[0] >> 16, matrix[1] >> 16, matrix[3] >> 16, matrix[4] >> 16
    if (a, b, c, d) == (0, 1, -1, 0):
        rot = 90
    elif (a, b, c, d) == (-1, 0, 0, -1):
        rot = 180
    elif (a, b, c, d) == (0, -1, 1, 0):
        rot = 270
    return {"track_id": track_id, "duration_movie": duration,
            "width": width >> 16, "height": height >> 16, "rotation": rot,
            "flags": flags, "matrix": matrix}


def _parse_mdhd(p: bytes) -> tuple[int, int]:
    ver = p[0]
    if ver == 0:
        return _u32(p, 12), _u32(p, 16)
    if ver == 1:
        return _u32(p, 20), struct.unpack_from(">Q", p, 24)[0]
    raise MP4Error(f"unsupported mdhd version {ver}")


def _parse_mvhd(p: bytes) -> dict:
    ver = p[0]
    if ver == 0:
        ts, dur, nxt = _u32(p, 12), _u32(p, 16), _u32(p, 96)
    elif ver == 1:
        ts, dur = _u32(p, 20), struct.unpack_from(">Q", p, 24)[0]
        nxt = _u32(p, 108)
    else:
        raise MP4Error(f"unsupported mvhd version {ver}")
    return {"version": ver, "timescale": ts, "duration": dur, "next_track_id": nxt}


def _parse_stts(p: bytes) -> list[tuple[int, int]]:
    n = _u32(p, 4)
    return [struct.unpack_from(">II", p, 8 + 8 * i) for i in range(n)]


def _parse_ctts(p: bytes) -> list[tuple[int, int]]:
    ver = p[0]
    n = _u32(p, 4)
    out = []
    for i in range(n):
        cnt, off = struct.unpack_from(">Ii" if ver == 1 else ">II", p, 8 + 8 * i)
        out.append((cnt, off))
    return out


def _parse_stsc(p: bytes) -> list[tuple[int, int, int]]:
    n = _u32(p, 4)
    return [struct.unpack_from(">III", p, 8 + 12 * i) for i in range(n)]


def _parse_stsz(p: bytes) -> tuple[int, int, list[int]]:
    uniform, count = struct.unpack_from(">II", p, 4)
    if uniform:
        sizes = [uniform] * count
    else:
        sizes = [struct.unpack_from(">I", p, 12 + 4 * i)[0] for i in range(count)]
    return uniform, count, sizes


def _parse_stco(p: bytes) -> list[int]:
    n = _u32(p, 4)
    return [struct.unpack_from(">I", p, 8 + 4 * i)[0] for i in range(n)]


def _parse_co64(p: bytes) -> list[int]:
    n = _u32(p, 4)
    return [struct.unpack_from(">Q", p, 8 + 8 * i)[0] for i in range(n)]


def _parse_elst(p: bytes) -> list[tuple[int, int, int, int]]:
    ver = p[0]
    n = _u32(p, 4)
    out = []
    for i in range(n):
        if ver == 0:
            seg, mt, ri, rf = struct.unpack_from(">Iihh", p, 8 + 12 * i)
        else:
            seg, mt, ri, rf = struct.unpack_from(">Qqhh", p, 8 + 20 * i)
        out.append((seg, mt, ri, rf))
    return out


def _parse_stsd(p: bytes) -> list[tuple[bytes, bytes]]:
    count = _u32(p, 4)
    out = []
    pos = 8
    for _ in range(count):
        if pos + 8 > len(p):
            break
        size, tag = struct.unpack_from(">I4s", p, pos)
        if size < 8 or pos + size > len(p):
            break
        out.append((tag, p[pos:pos + size]))
        pos += size
    return out


@dataclass
class Track:
    index: int
    track_id: int
    handler: bytes
    timescale: int
    duration: int
    width: int
    height: int
    rotation: int
    tkhd: dict
    sample_count: int
    stts: list[tuple[int, int]]
    ctts: Optional[list[tuple[int, int]]]
    elst: Optional[list[tuple[int, int, int, int]]]
    stsc: list[tuple[int, int, int]]
    stsz: tuple[int, list[int]]          # (uniform_sample_size, sizes; sizes empty when uniform)
    stco: list[int]
    stsd: list[tuple[bytes, bytes]]

    def sample_offsets(self) -> list[tuple[int, int]]:
        uniform, sizes = self.stsz
        out: list[tuple[int, int]] = []
        if not self.stsc or not self.stco:
            return out
        si = 0
        for ci, chunk_off in enumerate(self.stco, start=1):
            while si + 1 < len(self.stsc) and self.stsc[si + 1][0] <= ci:
                si += 1
            if self.stsc[si][0] > ci:
                break
            spc = self.stsc[si][1]
            pos = chunk_off
            for _ in range(spc):
                if len(out) >= self.sample_count:
                    break
                sz = uniform if uniform > 0 else sizes[len(out)]
                out.append((pos, sz))
                pos += sz
        return out


@dataclass
class MoovInfo:
    mvhd: dict
    mvhd_payload: bytes
    tracks: list[Track]
    raw_children: list[tuple[bytes, bytes]]
    has_mvex: bool


def _parse_track(buf: bytes, trak: Box, index: int) -> Track:
    kids = list(iter_boxes(buf, trak.payload_offset, trak.end))
    tkhd_box = next((b for b in kids if b.type == b"tkhd"), None)
    mdia = next((b for b in kids if b.type == b"mdia"), None)
    edts = next((b for b in kids if b.type == b"edts"), None)
    if tkhd_box is None or mdia is None:
        raise MP4Error(f"trak {index}: missing tkhd/mdia")
    tkhd = _parse_tkhd(buf[tkhd_box.payload_offset:tkhd_box.end])
    mkids = list(iter_boxes(buf, mdia.payload_offset, mdia.end))
    mdhd_box = next((b for b in mkids if b.type == b"mdhd"), None)
    hdlr_box = next((b for b in mkids if b.type == b"hdlr"), None)
    minf = next((b for b in mkids if b.type == b"minf"), None)
    if mdhd_box is None or hdlr_box is None or minf is None:
        raise MP4Error(f"trak {index}: missing mdhd/hdlr/minf")
    timescale, duration = _parse_mdhd(buf[mdhd_box.payload_offset:mdhd_box.end])
    hp = buf[hdlr_box.payload_offset:hdlr_box.end]
    handler = hp[8:12] if len(hp) >= 12 else b"????"
    elst = None
    if edts is not None:
        for b in iter_boxes(buf, edts.payload_offset, edts.end):
            if b.type == b"elst":
                elst = _parse_elst(buf[b.payload_offset:b.end])
    stbl = None
    for b in iter_boxes(buf, minf.payload_offset, minf.end):
        if b.type == b"stbl":
            stbl = b
            break
    stts: list[tuple[int, int]] = []
    ctts = None
    stsc: list[tuple[int, int, int]] = []
    stsz: tuple[int, list[int]] = (0, [])
    stco: list[int] = []
    stsd: list[tuple[bytes, bytes]] = []
    stsz_count = 0
    if stbl is not None:
        for b in iter_boxes(buf, stbl.payload_offset, stbl.end):
            p = buf[b.payload_offset:b.end]
            if b.type == b"stts":
                stts = _parse_stts(p)
            elif b.type == b"ctts":
                ctts = _parse_ctts(p)
            elif b.type == b"stsc":
                stsc = _parse_stsc(p)
            elif b.type == b"stsz":
                uniform, sz_count, sz_list = _parse_stsz(p)
                stsz = (uniform, [] if uniform else sz_list)
                stsz_count = sz_count
            elif b.type == b"stco":
                stco = _parse_stco(p)
            elif b.type == b"co64":
                stco = _parse_co64(p)
            elif b.type == b"stsd":
                stsd = _parse_stsd(p)
    stts_sum = sum(c for c, _ in stts)
    # stsz is authoritative for the sample count (matches telemetry-parser/mp4parse).
    count = stsz_count if stsz_count else stts_sum
    width, height = tkhd["width"], tkhd["height"]
    for tag, entry in stsd:
        if tag in (b"avc1", b"avc3", b"hvc1", b"hev1", b"mp4v", b"av01", b"vp09") and len(entry) >= 36:
            ew, eh = struct.unpack_from(">HH", entry, 32)
            if width == 0 or height == 0:
                width, height = ew, eh
            break
    return Track(index=index, track_id=tkhd["track_id"], handler=handler,
                 timescale=timescale, duration=duration, width=width, height=height,
                 rotation=tkhd["rotation"], tkhd=tkhd, sample_count=count,
                 stts=stts, ctts=ctts, elst=elst, stsc=stsc, stsz=stsz, stco=stco, stsd=stsd)


def parse_moov_bytes(moov_buf: bytes, moov_header_size: int) -> MoovInfo:
    kids = list(iter_boxes(moov_buf, moov_header_size, len(moov_buf)))
    mvhd_box = next((b for b in kids if b.type == b"mvhd"), None)
    if mvhd_box is None:
        raise MP4Error("moov has no mvhd")
    mvhd_payload = moov_buf[mvhd_box.payload_offset:mvhd_box.end]
    mvhd = _parse_mvhd(mvhd_payload)
    tracks: list[Track] = []
    raw_children: list[tuple[bytes, bytes]] = []
    has_mvex = False
    for b in kids:
        raw_children.append((b.type, moov_buf[b.offset:b.end]))
        if b.type == b"trak":
            tracks.append(_parse_track(moov_buf, b, len(tracks)))
        elif b.type == b"mvex":
            has_mvex = True
    return MoovInfo(mvhd=mvhd, mvhd_payload=mvhd_payload, tracks=tracks,
                    raw_children=raw_children, has_mvex=has_mvex)


def read_moov(path: str) -> tuple[list[TopBox], TopBox, MoovInfo]:
    tops = scan_top_boxes(path)
    moovs = [b for b in tops if b.type == b"moov"]
    if len(moovs) != 1:
        raise MP4Error(f"{path}: expected exactly one top-level moov, found {len(moovs)}")
    moov = moovs[0]
    with open(path, "rb") as f:
        f.seek(moov.offset)
        buf = f.read(moov.size)
    info = parse_moov_bytes(buf, moov.header_size)
    return tops, moov, info


# --------------------------------------------------------------------------- #
# video timing
# --------------------------------------------------------------------------- #
@dataclass
class VideoTiming:
    frame_count: int
    timescale: int
    pts_ticks: list[int]
    deltas_ticks: list[int]
    total_ticks: int
    duration_us: float
    fps: float
    width: int
    height: int
    rotation: int
    used_ctts: bool
    dropped_leading: int
    frame_deltas_us: list[float]


def compute_video_timing(track: Track) -> VideoTiming:
    if track.handler != b"vide":
        raise MP4Error("not a video track")
    if not track.stts:
        raise MP4Error("video track has no stts")
    deltas: list[int] = []
    for cnt, delta in track.stts:
        deltas.extend([delta] * cnt)
    n = len(deltas)
    stsz_count = track.sample_count
    if stsz_count != n:
        raise MP4Error(f"video stts has {n} samples but stsz has {stsz_count}; remux with ffmpeg (-c copy) first")
    offsets: list[int] = []
    if track.ctts:
        for cnt, off in track.ctts:
            offsets.extend([off] * cnt)
        offsets = offsets[:n] + [0] * max(0, n - len(offsets))
    else:
        offsets = [0] * n
    decode = 0
    comp: list[int] = []
    for k in range(n):
        comp.append(decode + offsets[k])
        decode += deltas[k]
    kept_all = list(range(n))
    media_time = None
    if track.elst:
        for seg, mt, ri, rf in track.elst:
            if mt == -1:
                continue
            media_time = mt
            break
    if media_time is not None and media_time >= 0:
        kept = [k for k in kept_all if comp[k] >= media_time]
        dropped = n - len(kept)
    else:
        kept, dropped = kept_all, 0
    if not kept:
        raise MP4Error("edit list drops every video frame")
    kept.sort(key=lambda k: (comp[k], k))
    c0 = comp[kept[0]]
    pts_ticks = [comp[k] - c0 for k in kept]
    m = len(kept)
    out_deltas: list[int] = []
    for i in range(m - 1):
        d = pts_ticks[i + 1] - pts_ticks[i]
        out_deltas.append(d)
    last_d = deltas[kept[-1]]
    if last_d <= 0:
        last_d = _median_int(out_deltas) or 1
    out_deltas.append(last_d)
    total_ticks = pts_ticks[-1] + out_deltas[-1]
    duration_us = total_ticks * 1e6 / track.timescale
    fps = m * 1e6 / duration_us if duration_us > 0 else 0.0
    return VideoTiming(frame_count=m, timescale=track.timescale, pts_ticks=pts_ticks,
                       deltas_ticks=out_deltas, total_ticks=total_ticks,
                       duration_us=duration_us, fps=fps, width=track.width,
                       height=track.height, rotation=track.rotation,
                       used_ctts=bool(track.ctts), dropped_leading=dropped,
                       frame_deltas_us=[d * 1e6 / track.timescale for d in out_deltas])


def _median_int(vals: list[int]) -> int:
    if not vals:
        return 0
    s = sorted(vals)
    return s[len(s) // 2]


# --------------------------------------------------------------------------- #
# plan: expected model (single source of truth for protobuf, JSONL, verification)
# --------------------------------------------------------------------------- #
@dataclass
class ClipPlan:
    header: dict
    frames: list[dict]
    timing: VideoTiming
    stts_entries: list[tuple[int, int]]
    readout_us: float
    readout_direction: int
    imu_rate: int
    imu_assigned: int
    imu_before: int
    imu_after: int
    frames_without_imu: list[int]
    imu_per_frame_min: int
    imu_per_frame_max: int
    started_with_orientation: str
    notes: dict


def _compress_stts(deltas: list[int]) -> list[tuple[int, int]]:
    out: list[list[int]] = []
    for d in deltas:
        if out and out[-1][1] == d:
            out[-1][0] += 1
        else:
            out.append([1, d])
    return [(a, b) for a, b in out]


def _additional_data(args, loaded: LoadedImu, prepared: PreparedImu, readout_us: float, readout_kind: str) -> str:
    d = {
        "tool": "gyro_to_mp4.py", "version": VERSION,
        "source": loaded.source, "sourceFormat": loaded.fmt,
        "imuRateHz": prepared.imu_rate,
        "t0Origin": args.t0_origin, "t0OffsetS": args.t0_offset,
        "gyroScale": args.gyro_scale, "accelScale": args.accel_scale,
        "readoutMs": round(readout_us / 1000.0, 6), "readoutMode": readout_kind,
    }
    if args.gyro_order:
        d["gyroOrder"] = args.gyro_order
    if args.accel_order:
        d["accelOrder"] = args.accel_order
    if loaded.orientation_from_file:
        d["fileOrientation"] = loaded.orientation_from_file
    sp = getattr(args, "_sync_plan", None)
    if sp is not None:
        d["sync"] = {
            "file": os.path.basename(args.sync or ""),
            "mode": sp.source,
            "firstFrame": sp.first_frame,
            "anchorUs": sp.anchor_us,
            "vsyncFirstUs": sp.vsync_rel_us[0] if sp.vsync_rel_us else 0.0,
            "recStartUs": sp.rec_start_us,
            "recEndUs": sp.rec_end_us,
            "recSource": sp.rec_source,
            "vsyncOffsetMs": sp.offset_ms,
            "readoutAutoUs": sp.readout_auto_us,
            "residualUs": {k: round(v, 3) if isinstance(v, float) else v for k, v in sp.residual_stats.items()},
        }
    return json.dumps(d, separators=(",", ":"), ensure_ascii=False)


def build_plan(args: argparse.Namespace, timing: VideoTiming, prepared: PreparedImu, loaded: LoadedImu) -> ClipPlan:
    n = timing.frame_count
    sync_starts = getattr(args, "_sync_starts_us", None)
    if sync_starts is not None:
        if len(sync_starts) != n:
            raise ToolError(f"internal error: sync starts {len(sync_starts)} != video frames {n}")
        starts_us = list(sync_starts)
    else:
        starts_us = [t * 1e6 / timing.timescale for t in timing.pts_ticks]
    duration_us = timing.duration_us
    if args.readout_ms is not None:
        readout_us = float(args.readout_ms) * 1000.0
        readout_kind = "explicit"
        if readout_us > (duration_us / n) * 1.01:
            warn(f"--readout-ms {args.readout_ms} exceeds the frame interval ({(duration_us / n) / 1000.0:.3f} ms); clamped per frame")
    else:
        readout_us = duration_us / n
        readout_kind = "full-frame-interval (unmeasured R8 readout; see doc)"
    ends_us: list[float] = []
    for k in range(n):
        if k + 1 < n:
            next_start = starts_us[k + 1]
        else:
            next_start = duration_us if duration_us > starts_us[k] else starts_us[k] + (duration_us / n if n else 0.0)
        if args.readout_ms is None:
            ends_us.append(next_start)
        else:
            ends_us.append(min(starts_us[k] + readout_us, next_start))
    if args.readout_ms is not None:
        readout_us = min(readout_us, duration_us / n) if n else readout_us

    # assign every IMU sample to exactly one frame: [PTS_k, PTS_{k+1}) (last: to duration)
    per_frame: list[list[ImuPoint]] = [[] for _ in range(n)]
    before = after = 0
    for p in prepared.points:
        t = p.t_us
        if t < 0.0:
            before += 1
            continue
        if t >= duration_us:
            after += 1
            continue
        k = bisect.bisect_right(starts_us, t) - 1
        if k < 0:
            before += 1
            continue
        if k >= n:
            after += 1
            continue
        per_frame[k].append(p)
    assigned = sum(len(x) for x in per_frame)
    if assigned == 0:
        raise ToolError(
            f"no IMU sample falls inside the clip: IMU clip time range is "
            f"[{prepared.points[0].t_us/1e6:.3f}, {prepared.points[-1].t_us/1e6:.3f}] s, clip is [0, {duration_us/1e6:.3f}] s. "
            f"Adjust --t0-offset/--t0-origin.")
    without = [k for k in range(n) if not per_frame[k]]
    if without:
        warn(f"{len(without)} of {n} frames have no IMU samples (first: {without[:5]})")
    counts = [len(x) for x in per_frame]

    rotation = args.rotation_degrees if args.rotation_degrees is not None else timing.rotation
    cam: dict = {
        "cameraBrand": args.camera_brand, "cameraModel": args.camera_model,
        "pixelPitchXNm": int(args.pixel_pitch_nm), "pixelPitchYNm": int(args.pixel_pitch_nm),
        "sensorPixelWidth": int(args.sensor_width), "sensorPixelHeight": int(args.sensor_height),
        "cropFactor": f32(args.crop_factor),
        "imuOrientation": prepared.orientation,
        "additionalData": _additional_data(args, loaded, prepared, readout_us, readout_kind),
    }
    if args.camera_serial:
        cam["cameraSerialNumber"] = args.camera_serial
    if args.firmware_version:
        cam["firmwareVersion"] = args.firmware_version
    if args.lens_brand:
        cam["lensBrand"] = args.lens_brand
    if args.lens_model:
        cam["lensModel"] = args.lens_model
    if args.lens_profile:
        cam["lensProfile"] = args.lens_profile

    file_fps = args.file_fps if args.file_fps is not None else timing.fps
    record_fps = args.record_fps if args.record_fps is not None else file_fps
    sensor_fps = args.sensor_fps if args.sensor_fps is not None else record_fps
    clip: dict = {
        "frameWidth": int(timing.width), "frameHeight": int(timing.height),
        "durationUs": float(duration_us),
        "recordFrameRate": f32(record_fps), "sensorFrameRate": f32(sensor_fps),
        "fileFrameRate": f32(file_fps), "rotationDegrees": int(rotation),
        "imuSampleRate": int(prepared.imu_rate),
        "pixelAspectRatio": f32(args.pixel_aspect_ratio),
        "frameReadoutTimeUs": float(readout_us),
        "frameReadoutDirection": READOUT_NAMES[args.readout_direction],
    }
    if args.color_profile:
        clip["colorProfile"] = args.color_profile
    header = {"camera": cam, "clip": clip}

    frames: list[dict] = []
    for k in range(n):
        imus = []
        for p in per_frame[k]:
            d = {
                "sampleTimestampUs": p.t_us,
                "gyroscopeX": p.gyro[0], "gyroscopeY": p.gyro[1], "gyroscopeZ": p.gyro[2],
            }
            if p.accel is not None:
                d["accelerometerX"] = p.accel[0]
                d["accelerometerY"] = p.accel[1]
                d["accelerometerZ"] = p.accel[2]
            imus.append(d)
        frames.append({
            "startTimestampUs": float(starts_us[k]),
            "endTimestampUs": float(ends_us[k]),
            "frameNumber": k + 1,
            "imu": imus,
        })
    return ClipPlan(header=header, frames=frames, timing=timing,
                    stts_entries=_compress_stts(timing.deltas_ticks),
                    readout_us=readout_us, readout_direction=args.readout_direction,
                    imu_rate=prepared.imu_rate, imu_assigned=assigned,
                    imu_before=before, imu_after=after, frames_without_imu=without,
                    imu_per_frame_min=min(counts), imu_per_frame_max=max(counts),
                    started_with_orientation=prepared.orientation,
                    notes=prepared.notes)


# --------------------------------------------------------------------------- #
# MP4 writer
# --------------------------------------------------------------------------- #
def make_box(typ: bytes, payload: bytes) -> bytes:
    size = len(payload) + 8
    if size > 0xFFFFFFFF:
        return struct.pack(">I4sQ", 1, typ, len(payload) + 16) + payload
    return struct.pack(">I4s", size, typ) + payload


def _fullbox(version: int, flags: int, body: bytes) -> bytes:
    return struct.pack(">I", (version << 24) | flags) + body


def build_meta_trak(track_id: int, timing: VideoTiming, sample_offsets: list[int],
                    sample_sizes: list[int], readout_dir: int, movie_timescale: int,
                    tkhd_duration_movie: int, mdhd_duration_ticks: int,
                    stts_entries: list[tuple[int, int]]) -> bytes:
    assert len(sample_offsets) == len(sample_sizes) == timing.frame_count
    # tkhd
    tkhd = struct.pack(">II", 0, 0) + struct.pack(">I", track_id) + \
        struct.pack(">I", 0) + struct.pack(">I", tkhd_duration_movie) + \
        struct.pack(">II", 0, 0) + struct.pack(">hhhh", 0, 0, 0, 0) + MATRIX_IDENTITY + \
        struct.pack(">II", 0, 0)
    tkhd_box = make_box(b"tkhd", _fullbox(0, 3, tkhd))
    # mdhd
    mdhd = _fullbox(0, 0, struct.pack(">IIII", 0, 0, timing.timescale, mdhd_duration_ticks) + struct.pack(">HH", 0x55C4, 0))
    mdhd_box = make_box(b"mdhd", mdhd)
    hdlr_box = make_box(b"hdlr", _fullbox(0, 0, struct.pack(">I", 0) + b"meta" + b"\x00" * 12 + b"Gyroflow\x00"))
    nmhd_box = make_box(b"nmhd", _fullbox(0, 0, b""))
    url_box = make_box(b"url ", _fullbox(0, 1, b""))
    dref_box = make_box(b"dref", _fullbox(0, 0, struct.pack(">I", 1) + url_box))
    dinf_box = make_box(b"dinf", dref_box)
    # stsd: one private 'gyrf' sample entry (DataEntry: 6 reserved + u16 dref index)
    entry = make_box(b"gyrf", b"\x00" * 6 + struct.pack(">H", 1))
    stsd_box = make_box(b"stsd", _fullbox(0, 0, struct.pack(">I", 1) + entry))
    stts_payload = _fullbox(0, 0, struct.pack(">I", len(stts_entries)) +
                            b"".join(struct.pack(">II", c, d) for c, d in stts_entries))
    stts_box = make_box(b"stts", stts_payload)
    stsc_box = make_box(b"stsc", _fullbox(0, 0, struct.pack(">I", 1) + struct.pack(">III", 1, 1, 1)))
    stsz_box = make_box(b"stsz", _fullbox(0, 0, struct.pack(">II", 0, len(sample_sizes)) +
                                         b"".join(struct.pack(">I", s) for s in sample_sizes)))
    if any(o > 0xFFFFFFFF for o in sample_offsets):
        stco_box = make_box(b"co64", _fullbox(0, 0, struct.pack(">I", len(sample_offsets)) +
                                              b"".join(struct.pack(">Q", o) for o in sample_offsets)))
    else:
        stco_box = make_box(b"stco", _fullbox(0, 0, struct.pack(">I", len(sample_offsets)) +
                                              b"".join(struct.pack(">I", o) for o in sample_offsets)))
    stbl_box = make_box(b"stbl", stsd_box + stts_box + stsc_box + stsz_box + stco_box)
    minf_box = make_box(b"minf", nmhd_box + dinf_box + stbl_box)
    mdia_box = make_box(b"mdia", mdhd_box + hdlr_box + minf_box)
    return make_box(b"trak", tkhd_box + mdia_box)


def patch_mvhd(payload: bytes, next_track_id: int, new_duration: int) -> bytes:
    b = bytearray(payload)
    ver = b[0]
    if ver == 0:
        cur = _u32(payload, 16)
        off_dur, off_next, limit = 16, 96, 0xFFFFFFFE
    elif ver == 1:
        cur = struct.unpack_from(">Q", payload, 24)[0]
        off_dur, off_next, limit = 24, 108, (1 << 64) - 2
    else:
        raise MP4Error(f"unsupported mvhd version {ver}")
    if cur != 0xFFFFFFFF and cur != (1 << 32) - 1:
        dur = max(cur, new_duration)
    else:
        dur = cur
    if dur > limit:
        raise MP4Error("movie duration does not fit mvhd version 0; not handled")
    if ver == 0:
        struct.pack_into(">I", b, off_dur, dur)
    else:
        struct.pack_into(">Q", b, off_dur, dur)
    struct.pack_into(">I", b, off_next, next_track_id)
    return bytes(b)


def _build_moov(orig: MoovInfo, new_trak: bytes, next_track_id: int, movie_duration: int) -> bytes:
    mvhd_box = make_box(b"mvhd", patch_mvhd(orig.mvhd_payload, next_track_id, movie_duration))
    rest = [(t, raw) for (t, raw) in orig.raw_children if t != b"mvhd"]
    last_trak = max((i for i, (t, _) in enumerate(rest) if t == b"trak"), default=-1)
    ins = last_trak + 1
    parts = [mvhd_box] + [raw for (_, raw) in rest[:ins]] + [new_trak] + [raw for (_, raw) in rest[ins:]]
    return make_box(b"moov", b"".join(parts))


def _copy_range(src, dst, start: int, length: int, bufsize: int = 1 << 20) -> None:
    src.seek(start)
    left = length
    while left > 0:
        chunk = src.read(min(bufsize, left))
        if not chunk:
            raise MP4Error("unexpected EOF while copying")
        dst.write(chunk)
        left -= len(chunk)


def _write_free_same_size(dst, size: int) -> None:
    if size < 8:
        raise MP4Error("cannot replace moov smaller than 8 bytes")
    dst.write(struct.pack(">I4s", size, b"free"))
    left = size - 8
    zeros = b"\x00" * 65536
    while left > 0:
        n = min(left, len(zeros))
        dst.write(zeros[:n])
        left -= n


@dataclass
class WriteResult:
    out_path: str
    total_samples: int
    mdat_offset: int
    meta_data_offset: int
    meta_sample_offsets: list[int]
    meta_sample_sizes: list[int]
    new_track_id: int
    next_track_id: int
    movie_duration: int
    moov_was_last: bool
    orig_moov_offset: int
    orig_moov_size: int
    orig_file_size: int
    new_moov_offset: int
    new_moov_size: int
    stts_entries: list[tuple[int, int]]


def write_mp4(video_path: str, out_path: str, plan: ClipPlan, orig_tops: list[TopBox],
              orig_moov: TopBox, orig: MoovInfo) -> WriteResult:
    video_tracks = [t for t in orig.tracks if t.handler == b"vide"]
    if not video_tracks:
        raise MP4Error("no video track found")
    vt = video_tracks[0]
    if orig.has_mvex or any(b.type == b"moof" for b in orig_tops):
        raise MP4Error("fragmented MP4 (moof/mvex) is not supported; remux non-fragmented first: "
                       "ffmpeg -i in.mp4 -c copy -movflags +faststart fixed.mp4")
    movie_timescale = orig.mvhd["timescale"]
    if movie_timescale <= 0:
        raise MP4Error("movie timescale is 0")
    max_id = max([t.track_id for t in orig.tracks] + [0])
    if orig.mvhd["next_track_id"] > max_id:
        new_id = orig.mvhd["next_track_id"]
    else:
        new_id = max_id + 1
    next_id = new_id + 1

    # ---- build metadata samples (first sample carries Header) ----
    header = plan.header
    samples: list[bytes] = []
    for k, frame in enumerate(plan.frames):
        if k == 0:
            samples.append(encode_main(header, frame, with_protocol=True))
        else:
            samples.append(encode_main(None, frame, with_protocol=False))
    sizes = [len(s) for s in samples]
    total = sum(sizes)

    file_size = os.path.getsize(video_path)
    moov_was_last = (orig_moov.end == file_size)
    if moov_was_last:
        prefix_len = orig_moov.offset
    else:
        prefix_len = file_size
    mdat_offset = prefix_len
    mdat_header = 16 if total + 8 > 0xFFFFFFFF else 8
    data_offset = mdat_offset + mdat_header
    offsets: list[int] = []
    p = data_offset
    for s in sizes:
        offsets.append(p)
        p += s

    total_ticks = plan.timing.total_ticks
    mdhd_duration = total_ticks
    tkhd_duration_movie = int(round(total_ticks * movie_timescale / plan.timing.timescale))
    meta_trak = build_meta_trak(new_id, plan.timing, offsets, sizes, plan.readout_direction,
                                movie_timescale, tkhd_duration_movie, mdhd_duration, plan.stts_entries)
    movie_duration = max(orig.mvhd["duration"] if orig.mvhd["duration"] not in (0xFFFFFFFF,) else 0,
                         tkhd_duration_movie)
    new_moov_bytes = _build_moov(orig, meta_trak, next_id, movie_duration)

    out_dir = os.path.dirname(os.path.abspath(out_path)) or "."
    fd, tmp_path = tempfile.mkstemp(prefix=os.path.basename(out_path) + ".", suffix=".tmp", dir=out_dir)
    os.close(fd)
    try:
        with open(video_path, "rb") as src, open(tmp_path, "wb") as dst:
            if moov_was_last:
                _copy_range(src, dst, 0, orig_moov.offset)
            else:
                _copy_range(src, dst, 0, orig_moov.offset)
                _write_free_same_size(dst, orig_moov.size)
                _copy_range(src, dst, orig_moov.end, file_size - orig_moov.end)
            assert dst.tell() == mdat_offset, (dst.tell(), mdat_offset)
            if mdat_header == 8:
                dst.write(struct.pack(">I4s", total + 8, b"mdat"))
            else:
                dst.write(struct.pack(">I4sQ", 1, b"mdat", total + 16))
            for s in samples:
                dst.write(s)
            new_moov_offset = dst.tell()
            new_moov_size = len(new_moov_bytes)
            dst.write(new_moov_bytes)
            dst.flush()
            os.fsync(dst.fileno())
        os.replace(tmp_path, out_path)
    except BaseException:
        try:
            os.unlink(tmp_path)
        except OSError:
            pass
        raise
    return WriteResult(out_path=out_path, total_samples=len(samples), mdat_offset=mdat_offset,
                       meta_data_offset=data_offset, meta_sample_offsets=offsets,
                       meta_sample_sizes=sizes, new_track_id=new_id, next_track_id=next_id,
                       movie_duration=movie_duration, moov_was_last=moov_was_last,
                       orig_moov_offset=orig_moov.offset, orig_moov_size=orig_moov.size,
                       orig_file_size=file_size, new_moov_offset=new_moov_offset,
                       new_moov_size=new_moov_size, stts_entries=plan.stts_entries)


# --------------------------------------------------------------------------- #
# verification / inspection
# --------------------------------------------------------------------------- #
def _read_at(path: str, offsets_sizes: list[tuple[int, int]], limit: Optional[int] = None) -> list[bytes]:
    out: list[bytes] = []
    with open(path, "rb") as f:
        for off, sz in offsets_sizes[:limit] if limit else offsets_sizes:
            f.seek(off)
            b = f.read(sz)
            if len(b) != sz:
                raise MP4Error(f"{path}: short read at {off} (wanted {sz})")
            out.append(b)
    return out


def find_meta_track(info: MoovInfo) -> Optional[Track]:
    for t in info.tracks:
        if t.handler == b"meta" and any(tag == b"gyrf" for tag, _ in t.stsd):
            return t
    return None


def verify_output(video_path: str, out_path: str, plan: ClipPlan, orig: MoovInfo,
                  orig_tops: list[TopBox], res: WriteResult, run_ffprobe: bool = True) -> bool:
    checks: list[tuple[str, bool, str]] = []

    def chk(name: str, cond: bool, detail: str = "") -> bool:
        checks.append((name, bool(cond), detail))
        return bool(cond)

    try:
        tops = scan_top_boxes(out_path)
        moovs = [b for b in tops if b.type == b"moov"]
        chk("output has exactly one top-level moov", len(moovs) == 1, f"{len(moovs)} found")
        moov = moovs[0]
        with open(out_path, "rb") as f:
            f.seek(moov.offset)
            buf = f.read(moov.size)
        out_info = parse_moov_bytes(buf, moov.header_size)
        out_tracks = out_info.tracks
        meta = find_meta_track(out_info)
        chk("metadata track present with hdlr='meta' + stsd tag 'gyrf'", meta is not None,
            f"tracks: {[(t.handler.decode('latin1'), [tag.decode('latin1') for tag, _ in t.stsd]) for t in out_tracks]}")
        chk("track count = original + 1", len(out_tracks) == len(orig.tracks) + 1,
            f"{len(orig.tracks)} -> {len(out_tracks)}")
        chk("new track id / mvhd.next_track_ID updated",
            out_info.mvhd["next_track_id"] == res.next_track_id and meta is not None and meta.track_id == res.new_track_id,
            f"meta track id {meta.track_id if meta else None}, next {out_info.mvhd['next_track_id']}")

        # ---- video/audio preservation: same track ids, sample counts, chunk offsets, sample bytes ----
        orig_by_id = {t.track_id: t for t in orig.tracks}
        out_by_id = {t.track_id: t for t in out_tracks}
        offsets_ok = True
        counts_ok = True
        for tid, ot in orig_by_id.items():
            nt = out_by_id.get(tid)
            if nt is None:
                offsets_ok = counts_ok = False
                continue
            if ot.sample_count != nt.sample_count:
                counts_ok = False
            if ot.sample_offsets() != nt.sample_offsets():
                offsets_ok = False
        chk("all original tracks preserved (ids, sample counts)", counts_ok)
        chk("all original sample offsets unchanged (video/audio bytes untouched)", offsets_ok)
        # compare first/last samples of each preserved track byte-for-byte
        byte_ok = True
        for tid, ot in orig_by_id.items():
            nt = out_by_id.get(tid)
            if nt is None:
                byte_ok = False
                continue
            oo, no = ot.sample_offsets(), nt.sample_offsets()
            if not oo or len(oo) != len(no):
                byte_ok = False
                continue
            idxs = sorted({0, len(oo) // 2, len(oo) - 1})
            a = _read_at(video_path, [oo[i] for i in idxs])
            b = _read_at(out_path, [no[i] for i in idxs])
            if a != b:
                byte_ok = False
        chk("first/middle/last sample bytes of original tracks identical", byte_ok)

        if meta is None:
            for name, ok, detail in checks:
                info(f"  [{'PASS' if ok else 'FAIL'}] {name}" + (f" ({detail})" if detail and not ok else ""))
            return False

        n = plan.timing.frame_count
        chk("metadata sample count == video frame count", meta.sample_count == n,
            f"meta {meta.sample_count}, video {n}")
        stts_sum = sum(c for c, _ in meta.stts)
        chk("metadata stts sample count == frame count", stts_sum == n, f"{stts_sum} vs {n}")
        chk("metadata timescale == video timescale", meta.timescale == plan.timing.timescale,
            f"{meta.timescale} vs {plan.timing.timescale}")
        chk("metadata stts deltas equal video-derived ticks", meta.stts == plan.stts_entries)
        chk("metadata has 1 sample per chunk (stsc 1x1x1, stco count == frames)",
            meta.stsc == [(1, 1, 1)] and len(meta.stco) == n, f"stsc={meta.stsc} stco={len(meta.stco)}")
        chk("metadata chunk offsets match appended mdat samples", meta.stco == res.meta_sample_offsets)
        chk("metadata mdhd duration", meta.duration == plan.timing.total_ticks,
            f"{meta.duration} vs {plan.timing.total_ticks}")
        chk("metadata tkhd duration (movie timescale)",
            meta.tkhd["duration_movie"] == int(round(plan.timing.total_ticks * out_info.mvhd["timescale"] / plan.timing.timescale)),
            f"{meta.tkhd['duration_movie']}")
        chk("metadata stsd has exactly one entry", len(meta.stsd) == 1 and meta.stsd[0][0] == b"gyrf")

        # ---- decode every metadata sample and compare with the expected model ----
        sample_pairs = meta.sample_offsets()
        chk("metadata sample table yields one offset/size per frame", len(sample_pairs) == n)
        sample_bytes = _read_at(out_path, sample_pairs)
        mismatch = None
        decoded_samples: list[dict] = []
        try:
            for k, raw in enumerate(sample_bytes):
                dec = decode_main(raw)
                decoded_samples.append(dec)
                if k == 0:
                    expected = {"magicString": MAGIC_STRING, "protocolVersion": PROTOCOL_VERSION,
                                "header": plan.header, "frame": plan.frames[0]}
                else:
                    expected = {"magicString": MAGIC_STRING, "frame": plan.frames[k]}
                if dec != expected:
                    mismatch = (k, dec, expected)
                    break
        except Exception as e:  # noqa: BLE001
            mismatch = (-1, repr(e), None)
        chk("every protobuf sample decodes to the expected Main (header first only, frame+imu, exact values)",
            mismatch is None, (f"sample {mismatch[0]}" if mismatch else ""))
        if mismatch is not None:
            warn(f"protobuf mismatch at sample {mismatch[0]}: got={str(mismatch[1])[:400]} expected={str(mismatch[2])[:400]}")
        if decoded_samples:
            d0 = decoded_samples[0]
            chk("first sample: magic + protocol_version + header + frame",
                d0.get("magicString") == MAGIC_STRING and d0.get("protocolVersion") == 1
                and "header" in d0 and "frame" in d0)
            chk("later samples: magic + frame, no header/protocol",
                all(("header" not in d and "protocolVersion" not in d and "frame" in d)
                    for d in decoded_samples[1:]))
            chk("sample 0 frame has 1-based frameNumber=1 and IMU samples",
                d0["frame"]["frameNumber"] == 1 and len(d0["frame"]["imu"]) == len(plan.frames[0]["imu"]))
            chk("all frames have 1-based monotonic frameNumber 1..N",
                [d["frame"]["frameNumber"] for d in decoded_samples] == list(range(1, n + 1)))
            c = d0["header"]["camera"]
            cl = d0["header"]["clip"]
            chk("camera metadata: Canon EOS R8, 6000x4000, pitch 5990 nm",
                c.get("cameraBrand") == "Canon" and c.get("cameraModel") == "EOS R8"
                and c.get("sensorPixelWidth") == 6000 and c.get("sensorPixelHeight") == 4000
                and c.get("pixelPitchXNm") == 5990 and c.get("pixelPitchYNm") == 5990)
            chk("clip metadata: dims / duration / frame rates / IMU rate / readout",
                cl.get("frameWidth") == plan.header["clip"]["frameWidth"]
                and cl.get("frameHeight") == plan.header["clip"]["frameHeight"]
                and cl.get("durationUs") == plan.header["clip"]["durationUs"]
                and cl.get("fileFrameRate") == plan.header["clip"]["fileFrameRate"]
                and cl.get("imuSampleRate") == plan.header["clip"]["imuSampleRate"]
                and cl.get("frameReadoutTimeUs") == plan.header["clip"]["frameReadoutTimeUs"]
                and cl.get("frameReadoutDirection") == plan.header["clip"]["frameReadoutDirection"])
            chk("IMU samples total == assigned samples",
                sum(len(d["frame"]["imu"]) for d in decoded_samples) == plan.imu_assigned,
                f"{sum(len(d['frame']['imu']) for d in decoded_samples)} vs {plan.imu_assigned}")

        # ---- file layout ----
        if not res.moov_was_last:
            with open(out_path, "rb") as f:
                f.seek(res.orig_moov_offset)
                hdr = f.read(8)
            chk("original moov location replaced by same-size 'free' box (offsets stay valid)",
                hdr == struct.pack(">I4s", res.orig_moov_size, b"free"), f"{hdr!r}")
        expected_size = (res.orig_moov_offset if res.moov_was_last else res.orig_file_size) \
            + (res.meta_data_offset - res.mdat_offset) + sum(res.meta_sample_sizes) + res.new_moov_size
        chk("output file size matches planned layout", os.path.getsize(out_path) == expected_size,
            f"{os.path.getsize(out_path)} vs {expected_size}")
        with open(out_path, "rb") as f:
            f.seek(res.new_moov_offset)
            chk("new moov is the last top-level box", res.new_moov_offset + res.new_moov_size == os.path.getsize(out_path))

        # ---- ffprobe best effort ----
        if run_ffprobe:
            ff = shutil.which("ffprobe")
            if ff:
                try:
                    p = subprocess.run([ff, "-v", "error", "-show_entries",
                                        "stream=index,codec_type,codec_name,codec_tag_string,width,height,nb_frames:format=nb_streams",
                                        "-of", "json", out_path], capture_output=True, text=True, timeout=60)
                    ok = p.returncode == 0 and '"nb_streams"' in p.stdout
                    chk("ffprobe parses the output file", ok, (p.stderr or "").strip()[:200])
                    if ok:
                        j = json.loads(p.stdout)
                        streams = j.get("streams", [])
                        types = [s.get("codec_type") for s in streams]
                        chk("ffprobe sees video + audio + data/meta streams", "video" in types and len(streams) == len(orig.tracks) + 1,
                            f"{[(s.get('index'), s.get('codec_type'), s.get('codec_tag_string')) for s in streams]}")
                        meta_stream = [s for s in streams if s.get("codec_type") not in ("video", "audio")]
                        chk("ffprobe reports the metadata track tag 'gyrf'", any(s.get("codec_tag_string") == "gyrf" for s in meta_stream),
                            f"{[(s.get('codec_type'), s.get('codec_tag_string')) for s in meta_stream]}")
                except Exception as e:  # noqa: BLE001
                    chk("ffprobe parses the output file", False, repr(e))
            else:
                info("  (ffprobe not found; skipping external check)")
    except Exception as e:  # noqa: BLE001
        chk("verification ran without exception", False, repr(e))

    ok_all = all(ok for _, ok, _ in checks)
    for name, ok, detail in checks:
        line = f"  [{'PASS' if ok else 'FAIL'}] {name}"
        if detail and not ok:
            line += f" -- {detail}"
        info(line)
    return ok_all


def inspect_file(path: str, dump_n: int = 1) -> int:
    tops, moov, mvinfo = read_moov(path)
    info(f"file: {path} ({os.path.getsize(path)} bytes)")
    info(f"movie: timescale={mvinfo.mvhd['timescale']} duration={mvinfo.mvhd['duration']} next_track_ID={mvinfo.mvhd['next_track_id']}")
    for t in mvinfo.tracks:
        tags = ",".join(tag.decode("latin1") for tag, _ in t.stsd)
        info(f"  track #{t.index} id={t.track_id} hdlr={t.handler.decode('latin1')!r} stsd=[{tags}] "
             f"samples={t.sample_count} timescale={t.timescale} duration={t.duration}"
             + (f" {t.width}x{t.height}" if t.handler == b"vide" else ""))
    meta = find_meta_track(mvinfo)
    if meta is None:
        info("no Gyroflow metadata track (hdlr='meta' + stsd 'gyrf') found")
        return 0
    pairs = meta.sample_offsets()
    blobs = _read_at(path, pairs)
    decoded = [decode_main(b) for b in blobs]
    d0 = decoded[0]
    hdr = d0.get("header", {})
    cam, cl = hdr.get("camera", {}), hdr.get("clip", {})
    info(f"Gyroflow metadata track: {len(decoded)} samples, 1 per video frame")
    info(f"  camera: {cam.get('cameraBrand')} {cam.get('cameraModel')} | sensor {cam.get('sensorPixelWidth')}x{cam.get('sensorPixelHeight')} "
         f"pitch {cam.get('pixelPitchXNm')} nm | orientation {cam.get('imuOrientation')}")
    info(f"  clip: {cl.get('frameWidth')}x{cl.get('frameHeight')} durationUs={cl.get('durationUs')} "
         f"fileFPS={cl.get('fileFrameRate')} recordFPS={cl.get('recordFrameRate')} sensorFPS={cl.get('sensorFrameRate')} "
         f"imuRate={cl.get('imuSampleRate')} readoutUs={cl.get('frameReadoutTimeUs')} dir={cl.get('frameReadoutDirection')}")
    info(f"  frames: 1..{len(decoded)}; IMU samples total={sum(len(d['frame']['imu']) for d in decoded)}")
    for k in range(min(dump_n, len(decoded))):
        info(f"--- decoded sample {k} ---")
        info(json.dumps(decoded[k], indent=2, ensure_ascii=False))
    return 0


# --------------------------------------------------------------------------- #
# sidecars
# --------------------------------------------------------------------------- #
def _slug(s: str) -> str:
    out = "".join(c.lower() if c.isalnum() else "_" for c in s.strip())
    return "_".join(x for x in out.split("_") if x) or "unknown"


def write_jsonl(path: str, plan: ClipPlan) -> None:
    lines: list[str] = []
    for k, frame in enumerate(plan.frames):
        if k == 0:
            obj = {"magicString": MAGIC_STRING, "protocolVersion": PROTOCOL_VERSION,
                   "header": plan.header, "frame": frame}
        else:
            obj = {"magicString": MAGIC_STRING, "frame": frame}
        lines.append(json.dumps(obj, separators=(",", ":"), ensure_ascii=False))
    text = "\n".join(lines) + "\n"
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(tmp, path)


def _fmt_num(v: float) -> str:
    return f"{v:.9g}"


def write_gcsv(path: str, plan: ClipPlan, out_basename: str, args: argparse.Namespace,
               loaded: LoadedImu) -> None:
    cam, cl = plan.header["camera"], plan.header["clip"]
    has_accel = any("accelerometerX" in imu for f in plan.frames for imu in f["imu"])
    orientation = cam.get("imuOrientation", "XYZ")
    vendor = cam.get("cameraBrand") or "gyro_to_mp4"
    ident = _slug(f"{cam.get('cameraBrand','')}_{cam.get('cameraModel','')}") + "_gyro_to_mp4"
    note = (f"gyro_to_mp4.py {VERSION}; {plan.timing.frame_count} frames; {plan.imu_assigned} IMU samples; "
            f"readout={plan.readout_us/1000:.3f}ms; t0={args.t0_origin}{args.t0_offset:+.6f}s")
    note = note.replace(",", ";")
    readout_ms = cl.get("frameReadoutTimeUs", 0.0) / 1000.0
    gcsv_dir = GCsv_READOUT[plan.readout_direction]
    lines = [
        "GYROFLOW IMU LOG",
        "version,1.3",
        f"id,{ident}",
        f"orientation,{orientation}",
        f"note,{note}",
        f"vendor,{vendor}",
        f"timestamp,{int(time.time())}",
        f"videofilename,{out_basename}",
    ]
    if cam.get("lensProfile"):
        lines.append(f"lensprofile,{cam['lensProfile']}".replace(",", ";"))
    lines += [
        f"frame_readout_time,{readout_ms:.6f}",
        f"frame_readout_direction,{gcsv_dir}",
        "tscale,1.0",
        # spec: raw * gscale = rad/s, raw * ascale = g; our data is deg/s and m/s^2
        f"gscale,{math.pi/180.0!r}",
    ]
    if has_accel:
        lines.append(f"ascale,{(1.0/G0)!r}")
    lines.append("t,gx,gy,gz" + (",ax,ay,az" if has_accel else ""))
    for frame in plan.frames:
        for imu in frame["imu"]:
            t = imu["sampleTimestampUs"] / 1e6
            vals = [f"{t:.6f}",
                    _fmt_num(imu["gyroscopeX"]), _fmt_num(imu["gyroscopeY"]), _fmt_num(imu["gyroscopeZ"])]
            if has_accel:
                if "accelerometerX" in imu:
                    vals += [_fmt_num(imu["accelerometerX"]), _fmt_num(imu["accelerometerY"]), _fmt_num(imu["accelerometerZ"])]
                else:
                    vals += ["0", "0", "0"]
            lines.append(",".join(vals))
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, path)


# --------------------------------------------------------------------------- #
# CLI
# --------------------------------------------------------------------------- #

# --------------------------------------------------------------------------- #
# SYNC.LOG (gyroprb sync capture) -> frame anchor / VSYNC vs PTS analysis
# --------------------------------------------------------------------------- #
@dataclass
class SyncLog:
    vsync_us: list[float]
    rec: list[dict]
    sens: list[dict]
    eis: list[dict]
    fst: list[dict] = field(default_factory=list)


@dataclass
class SyncPlan:
    first_frame: int
    source: str                 # "vsync" or "pts"
    starts_us: list[float]
    anchor_us: float            # camera-clock (SYNC clock) of frame-0 start
    vsync_rel_us: list[float]   # vsync[first+k]-vsync[first]
    residual_us: list[float]
    residual_stats: dict
    rec_start_us: Optional[float]
    rec_end_us: Optional[float]
    rec_source: str
    candidate_log: list[dict]
    offset_ms: float
    readout_auto_us: Optional[float] = None


def parse_sync_log(path: str) -> SyncLog:
    vs: list[float] = []
    rec: list[dict] = []
    sens: list[dict] = []
    eis: list[dict] = []
    fst: list[dict] = []
    eislog_mode = False
    for ln, raw in enumerate(_read_lines(path), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cells = _cells(line)
        kind = cells[0].upper()
        if cells[0].lower() == "us" and len(cells) > 2 and cells[1].lower() == "timer":
            eislog_mode = True       # eislog module CSV: us,timer,phase,slice,last_expiry,gx,gy,gz
            continue
        try:
            if eislog_mode:
                if len(cells) < 8:
                    raise ToolError(f"{path}:{ln}: EISLOG.CSV row needs 8 fields")
                eis.append({"t_us": float(cells[0]), "timer": int(float(cells[1])),
                            "phase": int(float(cells[2])), "slice": int(float(cells[3])),
                            "last_expiry": int(float(cells[4])),
                            "gx": int(float(cells[5])), "gy": int(float(cells[6])), "gz": int(float(cells[7]))})
                continue
            if kind == "VSYNC":
                if len(cells) < 2 or not _is_number(cells[1]):
                    raise ToolError(f"{path}:{ln}: bad VSYNC row")
                vs.append(float(cells[1]))
            elif kind == "SENS":
                # SENS,<t_us>,<old>,<input>,<new>  (old/input/new may be omitted -> 3 fields)
                if len(cells) < 4:
                    raise ToolError(f"{path}:{ln}: SENS needs SENS,t_us,old,input,new")
                t = float(cells[1])
                if len(cells) >= 5:
                    old, inp, new = int(float(cells[2])), int(float(cells[3])), int(float(cells[4]))
                elif len(cells) == 4:
                    old, inp, new = int(float(cells[2])), int(float(cells[3])), 0
                else:
                    old, inp, new = 5, int(float(cells[2])), 0
                gx = int(float(cells[5])) if len(cells) > 5 and _is_number(cells[5]) else None
                gy = int(float(cells[6])) if len(cells) > 6 and _is_number(cells[6]) else None
                gz = int(float(cells[7])) if len(cells) > 7 and _is_number(cells[7]) else None
                sens.append({"t_us": t, "old": old, "input": inp, "new": new,
                             "gx": gx, "gy": gy, "gz": gz})
            elif kind == "FST":
                # FST,<t_us>,<old>,<new>: SensorDriverState current_state change polled in
                # the gyroprb IMU timer (no hook); 5->6 = LV readout done.
                if len(cells) < 4:
                    raise ToolError(f"{path}:{ln}: FST needs FST,t_us,old,new")
                fst.append({"t_us": float(cells[1]), "old": int(float(cells[2])),
                            "new": int(float(cells[3]))})
            elif kind == "EIS":
                # EIS,<t_us>,<timer>,<phase>,<slice>,<last_expiry>,gx,gy,gz
                if len(cells) < 7:
                    raise ToolError(f"{path}:{ln}: EIS needs EIS,t_us,timer,phase,slice,last_expiry,gx,gy,gz")
                eis.append({"t_us": float(cells[1]), "timer": int(float(cells[2])),
                            "phase": int(float(cells[3])), "slice": int(float(cells[4])),
                            "last_expiry": int(float(cells[5])),
                            "gx": int(float(cells[6])) if len(cells) > 6 else 0,
                            "gy": int(float(cells[7])) if len(cells) > 7 else 0,
                            "gz": int(float(cells[8])) if len(cells) > 8 else 0})
            elif kind == "REC":
                if len(cells) < 9:
                    raise ToolError(f"{path}:{ln}: REC needs 9 fields (kind,t_us,ok33,v33,ok05,v05,ok02,v02,st)")
                vals = [int(float(c)) for c in cells[1:9]]
                rec.append({"t_us": float(vals[0]), "ok33": vals[1], "v33": vals[2],
                            "ok05": vals[3], "v05": vals[4], "ok02": vals[5],
                            "v02": vals[6], "st": vals[7]})
            else:
                raise ToolError(f"{path}:{ln}: unknown row kind {cells[0]!r} (want VSYNC/REC)")
        except ValueError:
            raise ToolError(f"{path}:{ln}: non-numeric SYNC.LOG value")
    if not vs and not sens and not eis and not fst:
        raise ToolError(f"{path}: no VSYNC/SENS/EIS/FST rows (is sync capture active?)")
    vs.sort()
    rec.sort(key=lambda r: r["t_us"])
    sens.sort(key=lambda r: r["t_us"])
    eis.sort(key=lambda r: r["t_us"])
    fst.sort(key=lambda r: r["t_us"])
    return SyncLog(vsync_us=vs, rec=rec, sens=sens, eis=eis, fst=fst)


# Readout time per frame period, measured on body with the SensorDriverState spy as
# (5,10)-(5,9) (analysis/SENSOR_STATE_SYNC.md).  Stock (non-crop) modes only: Open Gate /
# crop modes differ (e.g. ROM T6 18.281 ms for OG 25p) -> pass --readout-ms there.
def _default_readout_us(frame_us: float) -> float:
    if frame_us <= 6500.0:
        return 2600.0      # 180p
    if frame_us <= 10000.0:
        return 3100.0      # 120p
    if frame_us <= 21000.0:
        return 12200.0     # 50/60p
    return 13900.0         # 24/25/30p


def _sync_rec_states(rec: list[dict], mode: str) -> tuple[list[tuple[float, Optional[bool]]], str]:
    """Return [(t_us, True/False/None)] and which property was used."""
    use = None
    if mode == "auto":
        if any(r["ok33"] for r in rec):
            use = "mvr_rec_start"
        elif any(r["ok05"] for r in rec):
            use = "rec_time"
        elif any(r["ok02"] for r in rec):
            use = "mvr_rec"
        else:
            return [], "none"
    else:
        use = mode
    out: list[tuple[float, Optional[bool]]] = []
    for r in rec:
        if use == "mvr_rec_start":
            st = (r["v33"] >= 2) if r["ok33"] else None
        elif use == "rec_time":
            st = (r["v05"] > 0) if r["ok05"] else None
        else:
            st = (r["v02"] != 0) if r["ok02"] else None
        out.append((r["t_us"], st))
    return out, use


def _sync_rec_window(rec: list[dict], mode: str) -> tuple[Optional[float], Optional[float], str]:
    states, use = _sync_rec_states(rec, mode)
    if not states:
        return None, None, use
    # find false/unknown -> true and true -> false transitions
    start = end = None
    prev: Optional[bool] = None
    for t, st in states:
        if st is None:
            continue
        if st and prev is not True:
            start = t
        if not st and prev is True and start is not None:
            end = t
            break
        prev = st
    if start is None and states and states[0][1] is True:
        start = states[0][0]
    return start, end, use


def _median(vals: list[float]) -> float:
    if not vals:
        return 0.0
    v = sorted(vals)
    n = len(v)
    return v[n // 2] if n % 2 else 0.5 * (v[n // 2 - 1] + v[n // 2])


def _residual_stats(res: list[float]) -> dict:
    if not res:
        return {"n": 0, "mean": 0.0, "median": 0.0, "max": 0.0, "rms": 0.0, "jitter": 0.0}
    med = _median(res)
    mean = sum(res) / len(res)
    rms = (sum(x * x for x in res) / len(res)) ** 0.5
    jitter = max(abs(x - med) for x in res)
    return {"n": len(res), "mean": mean, "median": med,
            "max": max(res), "rms": rms, "jitter": jitter}


def _plan_eis_frames(eis: list[dict]) -> tuple[list[float], list[float], list[dict]]:
    """Derive frame starts + readout from EIS timer rows (Digital-IS sync, no SensorDriverState).

    EIS phase table b = 1,6,7,11 (x/11 of readout). Hook captures pre-increment phase and
    slice; timer0 rows carry (b=1,6,7,11). Frame = one group starting at b=1; the b=11 row
    is readout end. From the phase timestamps: readout = (t11-t1)*11/10; frame start =
    t1 - readout/11 (b=1 is at 1/11). timer1 rows are reset markers and are ignored here.
    """
    rows = [r for r in eis if r.get("timer") == 0 and r.get("slice") in (1, 6, 7, 11)]
    if not rows:
        rows = [r for r in eis if r.get("slice") in (1, 6, 7, 11)]
    if not rows:
        raise ToolError("EIS rows present but no timer0 rows with slice b in {1,6,7,11}; "
                        "need EISSyncTimer0/1 capture (phase table 0xE0A0DE04)")
    groups: list[list[dict]] = []
    cur: list[dict] = []
    for r in rows:
        if r["slice"] == 1 and cur:
            groups.append(cur); cur = []
        cur.append(r)
    if cur:
        groups.append(cur)
    starts: list[float] = []
    readouts: list[float] = []
    kept: list[dict] = []
    for g in groups:
        by_b = {r["slice"]: r for r in g}
        if 1 not in by_b or 11 not in by_b:
            continue
        t1, t11 = by_b[1]["t_us"], by_b[11]["t_us"]
        rd = (t11 - t1) * 11.0 / 10.0
        if rd <= 0:
            continue
        starts.append(t1 - rd / 11.0)
        readouts.append(rd)
        kept.append({"t1": t1, "t11": t11, "readout": rd, "rows": len(g), "slices": sorted(by_b)})
    if len(starts) < 2:
        raise ToolError(f"could not derive EIS frames: {len(groups)} groups, {len(starts)} complete "
                        "(need timer0 rows with slice 1 and 11 per frame)")
    return starts, readouts, kept


def plan_sync(args: argparse.Namespace, timing: "VideoTiming", path: str) -> SyncPlan:
    if args.format not in ("auto", "probe"):
        raise ToolError("--sync requires a probe/µs-clock IMU log (--format probe); GCSV/GyroRec have no absolute clock")
    sl = parse_sync_log(path)
    vs = sl.vsync_us
    n = timing.frame_count
    duration_us = timing.duration_us
    frame_us = duration_us / n if n else 0.0
    pts_us = [t * 1e6 / timing.timescale for t in timing.pts_ticks]

    # SensorDriverState true-hardware events: input 9 = LV vertical drive
    # (frame/readout start), input 10 = readout done.
    sens_starts = sorted(r["t_us"] for r in sl.sens if r["input"] == 9)
    sens_ends = sorted(r["t_us"] for r in sl.sens if r["input"] == 10)
    # FST: polled current_state changes; 5->6 = readout done (no readout-start event,
    # so start = done - readout).
    # Any exit from state 5 counts: if state 6 is shorter than one poll (125 us) the ISR
    # sees 5->7 instead of 5->6; the exit time is still readout done (+- one poll).
    fst_ends = sorted(r["t_us"] for r in sl.fst if r["old"] == 5 and r["new"] != 5)
    _fst_odd = sum(1 for r in sl.fst if r["old"] == 5 and r["new"] not in (5, 6))
    if _fst_odd:
        warn(f"SYNC.LOG: {_fst_odd} FST exits from state 5 went to a state other than 6 "
             "(state 6 shorter than the poll period?); counted as readout done")
    mode = args.sync_mode
    if mode == "auto":
        if sl.eis:
            mode = "eis"          # Digital-IS timer sync wins when EIS rows exist
        elif sens_starts and sens_ends:
            mode = "sensor"
        elif fst_ends:
            mode = "fst"
        elif vs:
            mode = "pts"
        else:
            mode = "pts"
    if mode == "eis":
        starts_eis, readouts_eis, kept_eis = _plan_eis_frames(sl.eis)
        measured = _median(readouts_eis)
        frame_times = starts_eis
        events = starts_eis
        # hard limit: use frame starts; count matching uses REC window + measured readout
        info(f"sync: EIS timer sync: {len(starts_eis)} frames; phase b=1/6/7/11; "
             f"readout derived from EIS timer = {measured/1000:.3f} ms median "
             f"({len(readouts_eis)} frames; no SensorDriverState)")
    elif mode == "sensor":
        if not sens_starts or not sens_ends:
            raise ToolError(f"SYNC.LOG has no SENS rows (input 9/10); got {len(sl.sens)} SENS rows — "
                            "use --sync-mode pts, or check the SensorDriverState spy")
        if len(sens_starts) < n or len(sens_ends) < n:
            raise ToolError(f"SENS events insufficient: starts={len(sens_starts)} ends={len(sens_ends)} for {n} frames "
                            "(did recording start before sync capture? check SYNC.LOG)")
        frame_times = sens_starts
        events = sens_ends
        readouts: list[float] = []
        ei = 0
        for st in sens_starts:
            while ei < len(sens_ends) and sens_ends[ei] <= st:
                ei += 1
            if ei < len(sens_ends):
                readouts.append(sens_ends[ei] - st)
        measured = _median(readouts) if readouts else None
    elif mode == "fst":
        if not fst_ends:
            raise ToolError(f"SYNC.LOG has no FST exits from state 5 (got {len(sl.fst)} FST rows); "
                            "check gyro_probe.sync_fst=1 or use --sync-mode pts")
        if args.readout_ms is None:
            args.readout_ms = _default_readout_us(frame_us) / 1000.0
            info(f"sync: FST mode: readout {args.readout_ms:.3f} ms from the measured table for "
                 f"{frame_us/1000:.3f} ms frames (stock modes; pass --readout-ms for Open Gate/crop)")
        rd_us = args.readout_ms * 1000.0
        sens_ends = fst_ends
        sens_starts = [t - rd_us for t in fst_ends]
        if len(sens_ends) < n:
            raise ToolError(f"FST frames insufficient: {len(sens_ends)} readout-done events for {n} frames")
        periods = [b - a for a, b in zip(fst_ends, fst_ends[1:])]
        if periods:
            info(f"sync: FST: {len(fst_ends)} frames, period median={_median(periods)/1000:.3f} ms "
                 f"(video {frame_us/1000:.3f} ms)")
        frame_times = sens_starts
        events = sens_ends
        measured = rd_us
    elif mode == "vsync":
        if not vs:
            raise ToolError("SYNC.LOG has no VSYNC rows for --sync-mode vsync (use sensor/pts)")
        frame_times = vs
        events = vs
        measured = None
    else:
        if not vs:
            raise ToolError("SYNC.LOG has no VSYNC rows for --sync-mode pts (use sensor if SENS rows exist)")
        frame_times = vs
        events = vs
        measured = None

    readout_auto = None
    if mode == "sensor" and args.readout_ms is None and measured:
        args.readout_ms = measured / 1000.0
        readout_auto = measured
        info(f"sync: SensorDriverState readout measured from (5,10)-(5,9): median={measured/1000:.3f} ms "
             f"({len(readouts)} frames); using it as --readout-ms")
    elif mode == "eis" and args.readout_ms is None and measured:
        args.readout_ms = measured / 1000.0
        readout_auto = measured
        info(f"sync: EIS phase readout (b=1/6/7/11) median={measured/1000:.3f} ms; using it as --readout-ms")

    rec_start, rec_end, rec_src = _sync_rec_window(sl.rec, args.sync_rec)
    candidates: list[dict] = []
    if args.sync_first_frame is not None:
        if not (0 <= args.sync_first_frame < len(frame_times)):
            raise ToolError(f"--sync-first-frame {args.sync_first_frame} out of range (0..{len(frame_times)-1})")
        first = args.sync_first_frame
        why = "explicit --sync-first-frame"
    else:
        if rec_start is None:
            raise ToolError(
                "SYNC.LOG: could not infer a REC start (properties unreadable/no transition). "
                "Pass --sync-first-frame N, or --sync-rec rec_time/mvr_rec; rows: "
                + ", ".join(f"ok33={r['ok33']},v33={r['v33']},ok05={r['ok05']},v05={r['v05']},ok02={r['ok02']},v02={r['v02']}" for r in sl.rec[:3]))
        search_us = max(frame_us * 1.5, args.sync_search_ms * 1000.0)
        lo, hi = rec_start - search_us, rec_start + search_us
        cand = [i for i, t in enumerate(frame_times) if lo <= t <= hi]
        if not cand:
            cand = [min(range(len(frame_times)), key=lambda i: abs(frame_times[i] - rec_start))]
        end_limit = ((rec_end if rec_end is not None else events[-1] + frame_us)
                     + max(20000.0, 0.5 * frame_us)
                     + ((measured if (mode in ("sensor", "eis", "fst") and measured) else 0.0)))
        for i in cand:
            cnt = sum(1 for t in events[i:] if t < end_limit)
            candidates.append({"index": i, "t_us": frame_times[i], "count": cnt,
                               "count_err": cnt - n,
                               "dt_rec_ms": (frame_times[i] - rec_start) / 1000.0})
        candidates.sort(key=lambda c: (abs(c["count_err"]), abs(c["dt_rec_ms"]), c["index"]))
        best = candidates[0]
        first = best["index"]
        why = "REC count matching"
        if abs(best["count_err"]) > 1:
            warn(f"SYNC: best candidate count={best['count']} vs video frames={n} "
                 f"(err {best['count_err']}); check REC window / --sync-first-frame")
        for c in candidates[:8]:
            info(f"  sync candidate: [{c['index']}] t={c['t_us']/1000:.1f}ms "
                 f"vs_rec={c['dt_rec_ms']:+.1f}ms count={c['count']} (err {c['count_err']:+d})")

    if mode == "eis":
        if first + n > len(starts_eis):
            raise ToolError(f"not enough EIS frames for {n} video frames from {first} "
                            f"(EIS frames={len(starts_eis)}); check EIS capture/force, REC window, --sync-first-frame")
        starts = [starts_eis[first + k] - starts_eis[first] for k in range(n)]
        vs_rel = starts
        anchor = starts_eis[first] + args.sync_vsync_offset_ms * 1000.0
        residual = [starts[k] - pts_us[k] for k in range(n)]
    elif mode in ("sensor", "fst"):
        if first + n > len(sens_starts) or first + n > len(sens_ends):
            raise ToolError(f"not enough SENS events for {n} frames from {first} "
                            f"(starts={len(sens_starts)} ends={len(sens_ends)})")
        starts = [sens_starts[first + k] - sens_starts[first] for k in range(n)]
        vs_rel = starts
        anchor = sens_starts[first] + args.sync_vsync_offset_ms * 1000.0
        residual = [starts[k] - pts_us[k] for k in range(n)]
    elif mode == "vsync":
        if first + n > len(vs):
            raise ToolError(f"not enough VSYNC rows for {n} frames from index {first} "
                            f"(have {len(vs)-first}); pass --sync-first-frame / check CBR_VSYNC")
        starts = [vs[first + k] - vs[first] for k in range(n)]
        vs_rel = starts
        anchor = vs[first] + args.sync_vsync_offset_ms * 1000.0
        residual = [starts[k] - pts_us[k] for k in range(n)]
    else:
        if first >= len(vs):
            raise ToolError(f"--sync-first-frame {first} out of VSYNC range ({len(vs)})")
        vs_rel = [vs[first + k] - vs[first] for k in range(min(n, len(vs) - first))]
        starts = [pts_us[k] for k in range(n)]
        anchor = vs[first] + args.sync_vsync_offset_ms * 1000.0
        residual = [vs_rel[k] - pts_us[k] for k in range(len(vs_rel))]
        if len(vs_rel) < n:
            warn(f"SYNC: only {len(vs_rel)} VSYNC rows after first for {n} frames; PTS starts are still complete")

    stats = _residual_stats(residual)
    first_t = frame_times[first]
    info(f"sync: {why}; first_frame={first} (t={first_t/1000:.3f}ms); "
         f"rec_start={('%.3fms' % (rec_start/1000)) if rec_start is not None else 'n/a'}"
         f"{'' if rec_end is None else (' end=%.3fms' % (rec_end/1000))} source={rec_src}")
    _rl = "EIS-PTS" if mode == "eis" else ("SENSOR-PTS" if mode in ("sensor", "fst") else "VSYNC-PTS")
    info(f"sync: mode={mode}; readout={args.readout_ms if args.readout_ms is not None else 'DEFAULT'}ms; "
         f"{_rl} residual: mean={stats['mean']/1000:+.3f}ms median={stats['median']/1000:+.3f}ms "
         f"max={stats['max']/1000:+.3f}ms rms={stats['rms']/1000:.3f}ms jitter={stats['jitter']/1000:.3f}ms")
    limit_us = args.sync_max_residual_ms * 1000.0
    if stats["jitter"] > limit_us:
        msg = (f"sync residual jitter {stats['jitter']/1000:.3f}ms exceeds {args.sync_max_residual_ms}ms "
               f"(mode={mode}; R8 CBR_VSYNC is a 2ms software tick -- see GYRO_VIDEO_SYNC.md; "
               f"use --sync-mode eis with EIS timer rows, --sync-mode sensor, or --sync-mode pts)")
        if args.sync_strict:
            raise ToolError(msg)
        warn(msg)
    return SyncPlan(first_frame=first, source=mode, starts_us=starts,
                    anchor_us=anchor, vsync_rel_us=vs_rel, residual_us=residual,
                    residual_stats=stats, rec_start_us=rec_start, rec_end_us=rec_end,
                    rec_source=rec_src, candidate_log=candidates[:8],
                    offset_ms=args.sync_vsync_offset_ms, readout_auto_us=readout_auto)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="gyro_to_mp4.py",
        description="Embed gyroscope/accelerometer telemetry into an MP4 for Gyroflow (host-side).",
        epilog="See analysis/GYRO_MP4_EMBED.md for formats, timing model, assumptions and test evidence.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    p.add_argument("--version", action="version", version=f"gyro_to_mp4.py {VERSION}")
    p.add_argument("--video", help="input MP4/MOV (non-fragmented); video/audio are preserved as-is")
    p.add_argument("--gyro", help="IMU log: GCSV, Canon GyroRec CSV, or ML probe CSV")
    p.add_argument("--accel", help="optional separate accel log: Canon GyroRec accel CSV (merged by Num), "
                                   "or timestamped CSV with t/ts_us + ax,ay,az")
    p.add_argument("--out", help="output MP4 (must differ from --video)")
    p.add_argument("--format", choices=["auto", "gcsv", "gyrorec", "probe"], default="auto", help="gyro input format (default auto)")
    p.add_argument("--gcsv-mode", choices=["auto", "gcsv", "physical"], default="auto",
                   help="GCSV scale handling: auto (use present tscale/gscale/ascale, else physical), "
                        "gcsv (official defaults tscale=0.001, gscale=1 rad/s, ascale=1 g), physical (ignore scales)")
    p.add_argument("--sidecar", action="store_true", help="also write OUT.jsonl and OUT.gcsv")
    p.add_argument("--inspect", metavar="FILE", help="inspect an existing MP4: list tracks + decode Gyroflow metadata track")
    p.add_argument("--dump-meta", type=int, default=0, metavar="N", help="after writing/inspecting, print first N decoded metadata samples as JSON")
    p.add_argument("--no-verify", action="store_true", help="skip post-write verification")
    p.add_argument("--no-ffprobe", action="store_true", help="skip the ffprobe check in verification")

    g = p.add_argument_group("IMU calibration / timing")
    g.add_argument("--gyro-scale", type=float, default=1.0, help="extra multiplier applied to gyro after unit conversion (default 1.0)")
    g.add_argument("--accel-scale", type=float, default=1.0, help="extra multiplier applied to accel after unit conversion (default 1.0)")
    g.add_argument("--gyro-order", help="axis remap for gyro: 'YxZ' or 'x,-y,z'; out[i]=sign*raw[axis] (default identity)")
    g.add_argument("--accel-order", help="axis remap for accel (default: same as --gyro-order; identity if neither)")
    g.add_argument("--imu-orientation", help="Header imuOrientation written to Gyroflow (3 chars, e.g. XYZ or YxZ). "
                                             "Default: XYZ if --gyro-order remapped, else GCSV header orientation, else XYZ")
    g.add_argument("--t0-origin", choices=["first", "raw"], default="first",
                   help="origin of the IMU clock: 'first' = first sample is clip time 0 (default; same as Gyroflow GCSV); "
                        "'raw' = keep raw timestamps")
    g.add_argument("--t0-offset", type=float, default=0.0, metavar="SEC",
                   help="clip_t = (raw_t - origin) + SEC; positive = IMU log starts SEC seconds into the clip")
    g.add_argument("--rate", type=float, default=100.0, help="Canon GyroRec nominal sample rate in Hz (default 100)")
    g.add_argument("--freq-div", type=float, default=1.0, help="Canon GyroRec sample-rate divider: effective rate = rate/freq_div (default 1)")
    g.add_argument("--imu-rate", type=int, help="override Header.imuSampleRate (default: estimated from timestamps; GyroRec: rate/freq_div)")
    g.add_argument("--readout-ms", type=float, help="per-frame readout time in ms (default: full frame interval; 0 disables rolling shutter)")
    g.add_argument("--readout-direction", default="top",
                   help="readout direction: top|bottom|left|right (default top; aliases top-to-bottom etc.; or proto 0..3)")

    sy = p.add_argument_group("video sync (gyroprb GYRO_SYNC.CSV + SYNC.LOG)")
    sy.add_argument("--sync", metavar="FILE", help="SYNC.LOG from gyroprb Sync mode; anchors IMU to frame 0 and replaces PTS frame starts (probe log only)")
    sy.add_argument("--sync-mode", choices=["auto", "eis", "sensor", "fst", "pts", "vsync"], default="auto",
                    help="auto (default): sensor if SYNC.LOG has SENS rows (hardware SensorDriverState 5/9+5/10), "
                         "else fst if it has FST rows (polled state 5->6 = readout done; start = done - readout), else pts; "
                         "sensor = true hardware readout start/end events; pts = video PTS for intervals + VSYNC anchor; "
                         "vsync = CBR_VSYNC software tick as frame starts (experimental)")
    sy.add_argument("--sync-rec", choices=["auto", "mvr_rec_start", "rec_time", "mvr_rec"], default="auto",
                    help="which REC property selects the recording window (default auto: MVR_REC_START -> REC_TIME -> MVR_REC)")
    sy.add_argument("--sync-imu", choices=["stream", "phase"], default="stream",
                    help="stream (default) = continuous IMU CSV (--gyro); phase = build IMU from the 4 readout events/frame "
                         "in SYNC.LOG (SENS 4-event spy, or timer0 EIS rows when --sync-mode eis/auto with EIS rows); "
                         "phase-locked gyro snapshots, --gyro not needed; EIS timer path = actual Digital-IS sync without Digital IS output")
    sy.add_argument("--sync-first-frame", type=int, default=None, metavar="N",
                    help="0-based VSYNC index for video frame 0 (overrides REC inference)")
    sy.add_argument("--sync-vsync-offset-ms", type=float, default=0.0, metavar="MS",
                    help="calibration: frame_start = VSYNC + MS; shifts the IMU anchor relative to frames (default 0)")
    sy.add_argument("--sync-search-ms", type=float, default=150.0, metavar="MS",
                    help="REC->VSYNC candidate search window (default 150 ms)")
    sy.add_argument("--sync-max-residual-ms", type=float, default=2.0, metavar="MS",
                    help="warn/fail when VSYNC-vs-PTS jitter exceeds this (default 2.0 ms)")
    sy.add_argument("--sync-strict", action="store_true", help="fail instead of warn when the sync residual jitter exceeds --sync-max-residual-ms")

    c = p.add_argument_group("camera / clip metadata")
    c.add_argument("--camera-brand", default="Canon")
    c.add_argument("--camera-model", default="EOS R8")
    c.add_argument("--camera-serial", default="")
    c.add_argument("--firmware-version", default="")
    c.add_argument("--lens-brand", default="")
    c.add_argument("--lens-model", default="")
    c.add_argument("--lens-profile", default="", help="Gyroflow lens profile id/path/JSON (embedded in Header.CameraMetadata.lensProfile)")
    c.add_argument("--pixel-pitch-nm", type=int, default=5990, help="sensor pixel pitch in nm (default 5990 = 5.99 um, R8)")
    c.add_argument("--sensor-width", type=int, default=6000, help="full sensor width in pixels (default 6000)")
    c.add_argument("--sensor-height", type=int, default=4000, help="full sensor height in pixels (default 4000)")
    c.add_argument("--crop-factor", type=float, default=1.0, help="crop factor vs full frame (default 1.0)")
    c.add_argument("--rotation-degrees", type=int, default=None, help="clip rotation (default: parsed from tkhd matrix, usually 0)")
    c.add_argument("--pixel-aspect-ratio", type=float, default=1.0)
    c.add_argument("--color-profile", default="", help="optional ClipMetadata.colorProfile, e.g. CLog2 / HLG")
    c.add_argument("--file-fps", type=float, default=None, help="ClipMetadata.fileFrameRate (default: video PTS rate)")
    c.add_argument("--record-fps", type=float, default=None, help="ClipMetadata.recordFrameRate (default: file fps)")
    c.add_argument("--sensor-fps", type=float, default=None, help="ClipMetadata.sensorFrameRate (default: record fps)")
    return p


def main(argv: Optional[list[str]] = None) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)
    try:
        if args.inspect:
            return inspect_file(args.inspect, args.dump_meta or 1)
        required = ["video", "out"]
        if args.sync_imu != "phase":
            required.append("gyro")
        for req in required:
            if not getattr(args, req):
                ap.error(f"--{req} is required (or use --inspect FILE)")
        if args.readout_direction not in DIRECTION_ALIASES:
            raise ToolError(f"bad --readout-direction {args.readout_direction!r}")
        args.readout_direction = DIRECTION_ALIASES[args.readout_direction]
        if args.camera_model == "" or args.camera_brand == "":
            raise ToolError("--camera-brand/--camera-model must not be empty")
        if args.pixel_pitch_nm <= 0 or args.sensor_width <= 0 or args.sensor_height <= 0:
            raise ToolError("pixel pitch / sensor dimensions must be positive")
        if args.crop_factor <= 0:
            raise ToolError("--crop-factor must be positive")
        if args.readout_ms is not None and args.readout_ms < 0:
            raise ToolError("--readout-ms must be >= 0")
        if args.freq_div <= 0 or args.rate <= 0:
            raise ToolError("--rate and --freq-div must be positive")
        for pth in (args.video,) + ((args.gyro,) if args.gyro else ()) + ((args.accel,) if args.accel else ()):
            if not os.path.isfile(pth):
                raise ToolError(f"input not found: {pth}")
        if args.sync_imu == "phase" and not args.sync:
            raise ToolError("--sync-imu phase requires --sync SYNC.LOG")
        if os.path.abspath(args.out) == os.path.abspath(args.video):
            raise ToolError("--out must differ from --video (refusing in-place overwrite)")

        info(f"gyro_to_mp4.py {VERSION}")
        # 1. video geometry/timing from the original MP4
        orig_tops, orig_moov, orig = read_moov(args.video)
        vids = [t for t in orig.tracks if t.handler == b"vide"]
        if not vids:
            raise ToolError(f"{args.video}: no video track")
        vt = vids[0]
        timing = compute_video_timing(vt)
        if timing.frame_count < 1:
            raise ToolError("video has no frames")
        info(f"video: {os.path.basename(args.video)}: {timing.frame_count} frames, {timing.width}x{timing.height}, "
             f"{timing.fps:.6f} fps, {timing.duration_us/1e6:.6f} s, video timescale {timing.timescale}"
             + (f", {timing.dropped_leading} leading frame(s) outside edit list" if timing.dropped_leading else "")
             + (", ctts reorder handled" if timing.used_ctts else ""))
        if timing.dropped_leading:
            warn(f"{timing.dropped_leading} video frames precede the edit-list media time and were not counted; "
                 f"if this is wrong, remux with ffmpeg -c copy first")
        # 2. IMU log
        if args.sync_imu == "phase":
            sl0 = parse_sync_log(args.sync)
            use_eis = bool(sl0.eis) and args.sync_mode in ("eis", "auto")
            if use_eis:
                prows = [r for r in sl0.eis if r.get("timer") == 0 and r.get("slice") in (1, 6, 7, 11)]
                if not prows:
                    prows = [r for r in sl0.eis if r.get("slice") in (1, 6, 7, 11)]
                src_name = "EIS timer0 phase gyro"
                tcol = "SYNC.LOG EIS us (EIS timer)"
            else:
                prows = [r for r in sl0.sens
                         if r.get("input") in (9, 13, 14, 10)
                         and r.get("gx") is not None and r.get("gy") is not None and r.get("gz") is not None]
                src_name = "SENS phase gyro"
                tcol = "SYNC.LOG SENS us"
            if not prows:
                raise ToolError("--sync-imu phase: no usable 4-event gyro rows in sync log "
                                "(need SENS with gyro columns or EIS timer rows; EISLOG.CSV also works); "
                                "use --sync-imu stream")
            samples = [RawImu(r["t_us"] / 1e6, (float(r["gx"]), float(r["gy"]), float(r["gz"])), None)
                       for r in prows]
            loaded = LoadedImu(samples=samples, fmt="probe",
                               source=f"{os.path.basename(args.sync)} {src_name} ({len(samples)} samples)",
                               notes={"time_column": tcol})
            if args.gyro:
                warn("--sync-imu phase ignores --gyro; using SENS phase gyro snapshots")
        else:
            loaded = load_imu(args)
        if loaded.fmt == "gcsv":
            info(f"gyro: {loaded.source} ({loaded.fmt}; gcsv-mode={args.gcsv_mode}; "
                 f"tscale={loaded.notes.get('tscale')}, gscale={loaded.notes.get('gscale')}, ascale={loaded.notes.get('ascale')})")
        elif loaded.fmt == "gyrorec":
            info(f"gyro: {loaded.source} ({loaded.fmt}; rate={args.rate} Hz freq_div={args.freq_div} -> "
                 f"{loaded.notes.get('effective_rate')} Hz; "
                 f"SH1 range={loaded.notes.get('sh1_range')}, SH2 range={loaded.notes.get('sh2_range')})")
        else:
            info(f"gyro: {loaded.source} ({loaded.fmt}; time column {loaded.notes.get('time_column')})")
        if args.sync_imu == "phase":
            if use_eis:
                info("gyro source: EIS timer0 phase snapshots (4 phases/frame, b=1/6/7/11; Digital-IS timer, no EIS output)")
            else:
                info("gyro source: SENS phase snapshots (4 hardware readout events/frame; no Digital IS/EIS timer)")
        sync_plan = None
        if args.sync:
            if loaded.fmt != "probe":
                raise ToolError("--sync requires a probe/µs-clock IMU log (GYRO_SYNC.CSV); GCSV/GyroRec have no absolute clock")
            sync_plan = plan_sync(args, timing, args.sync)
            args._sync_starts_us = sync_plan.starts_us
            args._sync_plan = sync_plan
            if args.t0_origin != "first":
                warn("--sync overrides --t0-origin to 'first' (frame-0 anchor)")
                args.t0_origin = "first"
            anchor_s = sync_plan.anchor_us / 1e6
            raw0 = loaded.samples[0].t
            args.t0_offset = (raw0 - anchor_s) + args.t0_offset
            info(f"sync: anchor frame0 = SYNC {sync_plan.anchor_us/1000:.3f} ms "
                 f"({sync_plan.source} first={sync_plan.first_frame} t={sync_plan.anchor_us/1000 - sync_plan.offset_ms:+.3f} ms + offset {sync_plan.offset_ms:+.3f} ms); "
                 f"IMU raw0={raw0*1000:.3f} ms -> t0_offset={args.t0_offset*1000:+.3f} ms")
        elif args.sync_first_frame is not None or args.sync_vsync_offset_ms != 0.0 or args.sync_rec != "auto" or args.sync_strict:
            raise ToolError("--sync-first-frame/--sync-vsync-offset-ms/--sync-rec/--sync-strict require --sync FILE")
        if args.sync_imu == "phase" and args.imu_rate is None:
            args.imu_rate = int(round(timing.fps * 4))   # 4 readout events/frame
        prepared = prepare_imu(args, loaded)
        if prepared.dropped_dupes:
            info(f"  dropped {prepared.dropped_dupes} duplicate IMU timestamps")
        # 3. plan + write
        plan = build_plan(args, timing, prepared, loaded)
        info(f"imu plan: {len(prepared.points)} samples @ ~{prepared.imu_rate} Hz; {plan.imu_assigned} assigned to frames "
             f"({plan.imu_per_frame_min}-{plan.imu_per_frame_max}/frame), {plan.imu_before} before clip, {plan.imu_after} after clip; "
             f"orientation={prepared.orientation}"
             + (f"; {len(plan.frames_without_imu)} frames without IMU" if plan.frames_without_imu else ""))
        if sync_plan is not None and getattr(sync_plan, "readout_auto_us", None):
            _ro_src = "EIS phase derived" if sync_plan.source == "eis" else "SensorDriverState measured"
            info(f"readout: {plan.readout_us/1000:.3f} ms/frame ({_ro_src}), {READOUT_NAMES[plan.readout_direction]}")
        elif args.readout_ms is not None:
            info(f"readout: {plan.readout_us/1000:.3f} ms/frame (explicit), {READOUT_NAMES[plan.readout_direction]}")
        elif sync_plan is not None:
            info(f"readout: {plan.readout_us/1000:.3f} ms/frame (DEFAULT full frame interval; NOT ms-accurate -- pass --readout-ms with measured T6)")
        else:
            info(f"readout: {plan.readout_us/1000:.3f} ms/frame (DEFAULT full frame interval, unmeasured R8 readout; "
                 f"{READOUT_NAMES[plan.readout_direction]}); pass --readout-ms when measured")
        res = write_mp4(args.video, args.out, plan, orig_tops, orig_moov, orig)
        info(f"wrote: {args.out} ({os.path.getsize(args.out)} bytes; metadata mdat at {res.mdat_offset}, "
             f"data at {res.meta_data_offset}, new track id {res.new_track_id}, new moov at {res.new_moov_offset})")

        # 4. sidecars (derived from the same plan/dicts)
        if args.sidecar:
            out_base = os.path.basename(args.out)
            jsonl_path = os.path.splitext(args.out)[0] + ".jsonl"
            gcsv_path = os.path.splitext(args.out)[0] + ".gcsv"
            write_jsonl(jsonl_path, plan)
            write_gcsv(gcsv_path, plan, out_base, args, loaded)
            info(f"sidecars: {jsonl_path} ({len(plan.frames)} lines), {gcsv_path}")
            # JSONL self-check against the exact expected model
            with open(jsonl_path, "r", encoding="utf-8") as f:
                got = [json.loads(line) for line in f if line.strip()]
            exp = []
            for k, fr in enumerate(plan.frames):
                exp.append({"magicString": MAGIC_STRING, "protocolVersion": PROTOCOL_VERSION,
                            "header": plan.header, "frame": fr} if k == 0
                           else {"magicString": MAGIC_STRING, "frame": fr})
            if got != exp:
                raise ToolError("internal error: JSONL sidecar does not match expected model")
            info("  JSONL: parsed lines == expected Main objects (exact, incl. float32-quantized IMU values)")

        # 5. verify
        if not args.no_verify:
            info("verification:")
            ok = verify_output(args.video, args.out, plan, orig, orig_tops, res,
                               run_ffprobe=not args.no_ffprobe)
            if not ok:
                raise ToolError("post-write verification FAILED (output left in place for inspection)")
            info("verification: ALL CHECKS PASSED")
        if args.dump_meta:
            dump_meta(args.out, args.dump_meta)
        return 0
    except ToolError as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 1


def dump_meta(path: str, count: int) -> None:
    tops, moov, info_ = read_moov(path)
    meta = find_meta_track(info_)
    if meta is None:
        warn(f"{path}: no Gyroflow metadata track to dump")
        return
    blobs = _read_at(path, meta.sample_offsets())
    for k in range(min(count, len(blobs))):
        info(f"--- decoded metadata sample {k} ---")
        info(json.dumps(decode_main(blobs[k]), indent=2, ensure_ascii=False))


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""
Canon EOS R8 (1.5.0) QEMU Interactive Web GUI — Zero Mouse Lock!

Runs qemu-system-arm headless (-display none) with a QEMU monitor socket,
streams the live 720x480 LCD over MJPEG, and provides a clickable Canon EOS R8
camera body UI at http://127.0.0.1:8787.

Usage:
  python3 scripts/r8_gui.py                 # default: ml-menu (LiveView + ML + XPan)
  python3 scripts/r8_gui.py --mode fsgui    # LiveView + ML + Film Shelf (/tmp/r8_fsgui_sd)
  python3 scripts/r8_gui.py --port 8787
"""

import argparse
import atexit
import collections
import io
import json
import os
import signal
import socket
import subprocess
import sys
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
QEMU_BIN = ROOT / "qemu-eos-master" / "build" / "qemu-system-arm"
FLASH_DIR = ROOT / "qemu_model" / "flash"
SD_DEFAULT = ROOT / "sd_card"
SD_FSGUI = Path("/tmp/r8_fsgui_sd")
ML_MENU_BIN = ROOT / "build_R8_150_menu" / "autoexec.bin"
ML_XCM_BIN = ROOT / "build_R8_150" / "autoexec.bin"

MON_SOCK = Path("/tmp/r8_gui_mon.sock")
FRAME_PPM = Path("/tmp/r8_gui_frame.ppm")
QEMU_LOG = Path("/tmp/r8_gui_qemu.log")

MODES = {
    "ml-menu": {
        "label": "ML + XPan (LiveView)",
        "env": {
            "R8_OPEN_MENU": "3",
            "R8_SENSOR": "1",
            "R8_ML_XCM": "1",
            "R8_SD_DIR": str(SD_DEFAULT),
            "R8_ML_BIN": str(ML_MENU_BIN),
        },
    },
    "fsgui": {
        "label": "ML + Film Shelf (fsgui)",
        "env": {
            "R8_OPEN_MENU": "3",
            "R8_SENSOR": "1",
            "R8_ML_XCM": "1",
            "R8_SD_DIR": str(SD_FSGUI),
            "R8_ML_BIN": str(ML_MENU_BIN),
        },
    },
    "lv": {
        "label": "Stock LiveView (No ML)",
        "env": {
            "R8_OPEN_MENU": "3",
            "R8_SENSOR": "1",
        },
    },
    "menu": {
        "label": "Stock Canon Menu",
        "env": {
            "R8_OPEN_MENU": "1",
        },
    },
    "olc": {
        "label": "Stock OLC Status",
        "env": {
            "R8_OPEN_MENU": "0",
        },
    },
}

ALLOWED_KEYS = {
    "t": "TRASH (ML Menu)",
    "ret": "SET",
    "esc": "MENU",
    "i": "INFO",
    "p": "PLAY",
    "r": "REC",
    "h": "HALF-SHUTTER",
    "z": "ZOOM IN",
    "up": "UP",
    "down": "DOWN",
    "left": "LEFT",
    "right": "RIGHT",
    "bracket_left": "TOP DIAL -",
    "bracket_right": "TOP DIAL +",
    "minus": "REAR DIAL -",
    "equal": "REAR DIAL +",
    "o": "OV / DISP",
    "m": "Canon MENU",
    "q": "Q / Quick",
    "l": "Canon LV",
}


class R8Controller:
    def __init__(self):
        self.lock = threading.Lock()
        self.mon_lock = threading.Lock()
        self.proc = None
        self.mode = "ml-menu"
        self.running = False
        self.phase = "Idle"
        self.last_action = "Ready"
        self.started_at = 0.0
        self.assert_count = 0
        self.fps = 0.0
        self.frame_seq = 0
        self.xcm_ready = False
        self.latest_jpeg = self._placeholder_jpeg("Starting Canon EOS R8...")
        self.logs = collections.deque(maxlen=120)
        self.stop_event = threading.Event()
        self.server_stop = threading.Event()
        self.mon_sock = None
        self.capture_thread = None
        self.log_thread = None

    def _placeholder_jpeg(self, text: str) -> bytes:
        img = Image.new("RGB", (720, 480), (14, 15, 20))
        buf = io.BytesIO()
        img.save(buf, format="JPEG", quality=85)
        return buf.getvalue()

    def _ensure_fsgui_sd(self):
        """Ensure /tmp/r8_fsgui_sd exists with fsgui.mo + sample .BIN films."""
        mo_src = ROOT / "ml_build_r8_150" / "modules" / "fsgui" / "build" / "fsgui.mo"
        if not SD_FSGUI.exists():
            subprocess.run(["cp", "-R", str(SD_DEFAULT), str(SD_FSGUI)], check=True)
        (SD_FSGUI / "ML" / "MODULES").mkdir(parents=True, exist_ok=True)
        (SD_FSGUI / "ML" / "SETTINGS").mkdir(parents=True, exist_ok=True)
        (SD_FSGUI / "ML" / "FILM").mkdir(parents=True, exist_ok=True)
        if mo_src.exists():
            subprocess.run(["cp", str(mo_src), str(SD_FSGUI / "ML" / "MODULES" / "fsgui.mo")], check=True)
        sym_src = SD_DEFAULT / "ML" / "MODULES" / "R8_150.sym"
        if sym_src.exists():
            subprocess.run(["cp", str(sym_src), str(SD_FSGUI / "ML" / "MODULES" / "R8_150.sym")], check=True)
        (SD_FSGUI / "ML" / "SETTINGS" / "fsgui.en").touch()
        (SD_FSGUI / "ML" / "SETTINGS" / "fsgui.auto").touch()
        for f in ("fsgui.auto.wb", "fsgui.auto.lens"):
            p = SD_FSGUI / "ML" / "SETTINGS" / f
            if p.exists():
                p.unlink()
        film_dir = SD_FSGUI / "ML" / "FILM"
        if not any(film_dir.glob("*.BIN")):
            for name, sz in [("PORTRA400.BIN", 2056), ("VELVIA50.BIN", 3072), ("TRIX400.BIN", 4096)]:
                (film_dir / name).write_bytes(b"\x41" * sz)

    def stop(self):
        self.stop_event.set()
        with self.mon_lock:
            if self.mon_sock is not None:
                try:
                    self.mon_sock.close()
                except Exception:
                    pass
                self.mon_sock = None
        with self.lock:
            if self.proc is not None:
                try:
                    self.proc.terminate()
                    self.proc.wait(timeout=3)
                except Exception:
                    try:
                        self.proc.kill()
                        self.proc.wait(timeout=2)
                    except Exception:
                        pass
                self.proc = None
            self.running = False
        for p in (MON_SOCK, FRAME_PPM):
            try:
                if p.exists():
                    p.unlink()
            except Exception:
                pass

    def start(self, mode: str):
        if mode not in MODES:
            raise ValueError(f"Unknown mode: {mode}")
        self.phase = f"Restarting -> {MODES[mode]['label']}..."
        self.last_action = f"Switch mode: {mode}"
        self.xcm_ready = False
        self.stop()
        self.stop_event.clear()
        self.mode = mode
        self.assert_count = 0
        self.fps = 0.0
        self.logs.clear()
        self.latest_jpeg = self._placeholder_jpeg(f"Booting {mode}...")
        self.frame_seq += 1

        if mode == "fsgui":
            self._ensure_fsgui_sd()

        env = os.environ.copy()
        env.update({
            "R8_NO_GRAB": "1",
            "R8_KB": "1",
            "R8_CCINIT_FEED": "1",
            "R8_BOOTREASON": "1",
            "R8_SKIP_AKASHI": "1",
            "R8_HPCOPY_EMU": "1",
            "R8_STUB_FONTS": "1",
            "R8_STUB_DBG": "1",
            "R8_HWTIMER": "1",
            "R8_INTC_TICK": "32",
            "R8_INTC_TICK_MS": "10",
            "R8_A000_ID": "27",
            "R8_MEMIF_MASK": "1",
            "R8_OLC_FORCE": "1",
            "R8_NO_ALERT": "1",
        })
        for k in ("R8_OPEN_MENU", "R8_SENSOR", "R8_ML_XCM", "R8_SD_DIR", "R8_ML_BIN",
                  "R8_AUTO_BTN", "R8_AUTO_BTN_MS", "R8_FINAL_DUMP", "R8_DUMP_AT"):
            env.pop(k, None)
        env.update(MODES[mode]["env"])

        cmd = [
            str(QEMU_BIN),
            "-M", "canon-r8",
            "-m", "1G",
            "-display", "none",
            "-monitor", f"unix:{MON_SOCK},server,nowait",
        ]

        log_fp = open(QEMU_LOG, "wb")
        with self.lock:
            self.proc = subprocess.Popen(
                cmd,
                cwd=str(FLASH_DIR),
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=log_fp,
                stderr=subprocess.STDOUT,
            )
            self.running = True
            self.started_at = time.time()
            self.phase = "Booting DryOS ROM (gang100.bin)..."

        self.logs.append(f"[gui] Started QEMU pid={self.proc.pid} mode={mode}")

        self.log_thread = threading.Thread(target=self._tail_log, daemon=True)
        self.log_thread.start()

        self.capture_thread = threading.Thread(target=self._capture_loop, daemon=True)
        self.capture_thread.start()

    def _connect_monitor(self) -> bool:
        if self.mon_sock is not None:
            return True
        if not MON_SOCK.exists():
            return False
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(1.5)
            s.connect(str(MON_SOCK))
            # Drain initial QEMU monitor banner
            time.sleep(0.05)
            try:
                s.recv(4096)
            except socket.timeout:
                pass
            self.mon_sock = s
            return True
        except Exception:
            return False

    def monitor_cmd(self, cmd: str) -> str:
        with self.mon_lock:
            if not self._connect_monitor():
                return ""
            try:
                self.mon_sock.sendall((cmd + "\n").encode("ascii"))
                out = b""
                deadline = time.time() + 1.2
                while time.time() < deadline:
                    chunk = self.mon_sock.recv(4096)
                    if not chunk:
                        break
                    out += chunk
                    if b"(qemu) " in out:
                        break
                return out.decode("utf-8", errors="replace")
            except Exception:
                try:
                    self.mon_sock.close()
                except Exception:
                    pass
                self.mon_sock = None
                return ""

    def send_key(self, key: str) -> bool:
        if key not in ALLOWED_KEYS:
            return False
        if not self.running:
            return False
        # Arrow keys emit a release scancode (BGMT_UNPRESS_UDLR 0x76) which
        # overwrites the single-slot mailbox if it arrives before wake_ml__
        # consumes the press (~100-200ms). Hold arrows 350ms so both land!
        hold_ms = 350 if key in ("up", "down", "left", "right") else 80
        self.monitor_cmd(f"sendkey {key} {hold_ms}")
        self.last_action = f"Key: {ALLOWED_KEYS[key]}"
        self.logs.append(f"[gui] click -> {ALLOWED_KEYS[key]} (sendkey {key} {hold_ms}ms)")
        return True

    def _tail_log(self):
        pos = 0
        while not self.stop_event.is_set():
            try:
                if QEMU_LOG.exists():
                    with open(QEMU_LOG, "rb") as f:
                        f.seek(pos)
                        data = f.read()
                        pos = f.tell()
                    if data:
                        for line in data.decode("utf-8", errors="replace").splitlines():
                            if "ASSERT" in line.upper():
                                self.assert_count += 1
                            if "seen XCM[2]" in line:
                                self.phase = "Loading Magic Lantern XCM[2]..."
                            if "composited XCM[2]" in line or "XIMR_VALIDATE: XCM[2] OK" in line:
                                self.xcm_ready = True
                                self.phase = f"Running: {MODES[self.mode]['label']} (ML Ready)"
                            if any(tag in line for tag in (
                                "ML_KB", "ML_XCM", "ASSERT", "XIMR", "AUTO_BTN", "KB:", "SD_DIR"
                            )):
                                self.logs.append(line)
                if self.running and not self.xcm_ready and (time.time() - self.started_at) > 7.5:
                    if self.mode in ("lv", "menu", "olc"):
                        self.phase = f"Running: {MODES[self.mode]['label']}"
                    elif self.phase.startswith("Booting"):
                        self.phase = "Initializing Magic Lantern & SD modules..."
            except Exception:
                pass
            time.sleep(0.25)

    def _capture_loop(self):
        # Wait for QEMU monitor socket
        for _ in range(50):
            if self.stop_event.is_set():
                return
            if MON_SOCK.exists():
                break
            time.sleep(0.1)

        fps_count = 0
        fps_t0 = time.time()
        while not self.stop_event.is_set():
            if self.proc is not None and self.proc.poll() is not None:
                self.running = False
                self.logs.append(f"[gui] QEMU exited (code={self.proc.returncode})")
                return

            t0 = time.time()
            self.monitor_cmd(f"screendump {FRAME_PPM}")
            try:
                if FRAME_PPM.exists() and FRAME_PPM.stat().st_size > 1000:
                    with Image.open(FRAME_PPM) as im:
                        im = im.convert("RGB")
                        buf = io.BytesIO()
                        im.save(buf, format="JPEG", quality=86)
                        self.latest_jpeg = buf.getvalue()
                        self.frame_seq += 1
                        fps_count += 1
            except Exception:
                pass

            now = time.time()
            if now - fps_t0 >= 1.0:
                self.fps = round(fps_count / (now - fps_t0), 1)
                fps_count = 0
                fps_t0 = now

            # Target ~16 fps so menu movement feels snappy while keeping QEMU fast
            dt = time.time() - t0
            if dt < 0.055:
                time.sleep(0.055 - dt)

    def save_screenshot(self) -> str:
        ts = time.strftime("%Y%m%d_%H%M%S")
        out = Path(f"/tmp/r8_gui_shot_{ts}.png")
        with Image.open(io.BytesIO(self.latest_jpeg)) as im:
            im.save(out, format="PNG")
        self.logs.append(f"[gui] Saved screenshot: {out}")
        return str(out)


CTRL = R8Controller()

HTML_PAGE = r"""<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Canon EOS R8 (1.5.0) QEMU Simulator</title>
<style>
  :root {
    --bg: #0c0d11;
    --body: #181a20;
    --body-hi: #23262f;
    --border: #2e323d;
    --btn: #252831;
    --btn-hover: #323642;
    --btn-active: #14161b;
    --text: #e6e8ee;
    --muted: #8c92a4;
    --accent: #e5484d;
    --blue: #3b82f6;
    --green: #22c55e;
  }
  * { box-sizing: border-box; user-select: none; }
  body {
    margin: 0; padding: 14px 18px 24px;
    background: radial-gradient(circle at top, #171923 0%, var(--bg) 60%);
    color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "Segoe UI", sans-serif;
    display: flex; flex-direction: column; align-items: center; gap: 12px;
  }
  .topbar {
    width: 100%; max-width: 1120px;
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 10px;
    background: var(--body); border: 1px solid var(--border); border-radius: 12px;
    padding: 10px 14px;
  }
  .brand { display: flex; align-items: center; gap: 10px; font-weight: 700; letter-spacing: .3px; }
  .dot { width: 9px; height: 9px; border-radius: 50%; background: var(--green); box-shadow: 0 0 8px var(--green); }
  .dot.off { background: var(--accent); box-shadow: none; }
  .modes { display: flex; flex-wrap: wrap; gap: 6px; }
  .pill {
    background: var(--btn); color: var(--text); border: 1px solid var(--border);
    border-radius: 8px; padding: 6px 11px; font-size: 12px; font-weight: 600;
    cursor: pointer; transition: .12s;
  }
  .pill:hover { background: var(--btn-hover); }
  .pill.active { background: var(--blue); border-color: #60a5fa; color: #fff; }
  .pill.danger { border-color: #5c282a; color: #fca5a5; }
  .stats { font-size: 12px; color: var(--muted); font-variant-numeric: tabular-nums; display: flex; gap: 12px; align-items: center; }

  /* ===== Canon EOS R8 body: EVF hump + grip ===== */
  .r8-wrap { width: 100%; max-width: 1120px; display: flex; flex-direction: column; align-items: center; }
  .evf-hump {
    width: 320px; height: 76px; margin-bottom: -16px; z-index: 3;
    background: linear-gradient(180deg, #262a33 0%, #171a20 100%);
    border: 2px solid #343945; border-bottom: none;
    border-radius: 28px 28px 4px 4px;
    box-shadow: 0 -8px 24px rgba(0,0,0,.55), inset 0 2px 0 rgba(255,255,255,.06);
    display: flex; flex-direction: column; align-items: center; justify-content: center;
    gap: 5px; cursor: pointer; transition: .18s;
  }
  .evf-hump:hover { background: linear-gradient(180deg, #303541 0%, #1c2027 100%); }
  .eyecup {
    width: 158px; height: 42px; border-radius: 9px;
    background: radial-gradient(ellipse at center, #0a0b0e 55%, #1a1d23 100%);
    border: 3px solid #2b2f3a; box-shadow: inset 0 0 14px #000;
    display: flex; align-items: center; justify-content: center;
  }
  .evf-glass { width: 112px; height: 26px; border-radius: 4px; background: #06070a;
    box-shadow: inset 0 0 10px rgba(59,130,246,.22); transition: .2s; }
  .evf-hump.live .evf-glass { background: #0b1220;
    box-shadow: inset 0 0 20px rgba(96,165,250,.95); }
  .hump-lbl { font-size: 9px; letter-spacing: 2px; color: #6b7382; font-weight: 700; }
  .r8-grip {
    position: absolute; right: 0; top: 0; bottom: 0; width: 96px;
    border-radius: 0 24px 24px 0; pointer-events: none;
    background:
      repeating-linear-gradient(135deg, rgba(255,255,255,.028) 0 3px, transparent 3px 8px),
      linear-gradient(180deg, #24272f 0%, #14161b 100%);
    border-left: 1px solid #2a2e38;
  }

  /* Canon EOS R8 Back-of-Camera Shell */
  .camera {
    width: 100%; max-width: 1120px; position: relative;
    background: linear-gradient(160deg, #21242c 0%, #15171c 65%, #111318 100%);
    border: 2px solid #303440; border-radius: 26px;
    box-shadow: 0 24px 60px rgba(0,0,0,.65), inset 0 1px 0 rgba(255,255,255,.07);
    padding: 16px 20px 20px;
    display: flex; flex-direction: column; gap: 14px;
  }
  .shoulder {
    display: flex; align-items: center; justify-content: space-between; gap: 10px;
    padding-bottom: 10px; border-bottom: 1px solid #262a34;
  }
  .shoulder-group { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
  .canon-logo {
    font-weight: 800; font-size: 15px; letter-spacing: 1.2px; color: #c7cbd6;
    display: flex; align-items: center; gap: 8px;
  }
  .canon-logo span { font-size: 11px; font-weight: 600; color: var(--muted); letter-spacing: .5px; }

  .main-row {
    display: grid; grid-template-columns: 740px 1fr; gap: 18px; align-items: center;
  }
  @media (max-width: 1060px) {
    .main-row { grid-template-columns: 1fr; justify-items: center; }
  }
  .lcd-bezel {
    background: #07080a; border: 3px solid #2d313c; border-radius: 14px;
    padding: 8px; box-shadow: inset 0 0 18px rgba(0,0,0,.9);
    position: relative; transition: all .22s ease;
  }
  .lcd-bezel.evf-mode {
    background: radial-gradient(ellipse at center, #111319 52%, #050507 100%);
    border: 14px solid #16181f;
    border-radius: 56px;
    padding: 26px 46px;
    box-shadow: inset 0 0 42px rgba(0,0,0,.98), 0 0 0 3px #2e3240, 0 18px 40px rgba(0,0,0,.8);
  }
  .evf-badge {
    display: none; position: absolute; top: 8px; left: 50%; transform: translateX(-50%);
    font-size: 10px; font-weight: 700; letter-spacing: 1.4px; color: #93c5fd;
    background: rgba(15,23,42,.85); border: 1px solid #334155; border-radius: 999px;
    padding: 2px 10px;
  }
  .lcd-bezel.evf-mode .evf-badge { display: block; }
  #lcd {
    display: block; width: 720px; height: 480px; max-width: 100%;
    border-radius: 6px; background: #050508; object-fit: contain;
    transition: all .22s ease;
  }
  .lcd-bezel.evf-mode #lcd {
    width: 630px; height: 420px;
    border-radius: 14px;
    filter: contrast(1.06) saturate(1.04);
    box-shadow: 0 0 0 2px #0f1117, 0 0 28px rgba(59,130,246,.14);
  }
  .statusbar {
    width: 100%; max-width: 1120px;
    background: #13161e; border: 1px solid #2b3140; border-radius: 10px;
    padding: 8px 14px; font-size: 12px;
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 10px;
  }
  .sb-left { display: flex; align-items: center; gap: 10px; font-weight: 600; color: #e2e8f0; }
  .sb-chip {
    background: #1e2433; border: 1px solid #334155; border-radius: 6px;
    padding: 2px 8px; font-size: 11px; color: #93c5fd; font-weight: 700;
  }
  .sb-right { display: flex; align-items: center; gap: 14px; color: var(--muted); font-size: 11.5px; font-variant-numeric: tabular-nums; }
  @keyframes pulse { 0%,100%{opacity:1} 50%{opacity:.35} }
  .dot.boot { background: #f59e0b; box-shadow: 0 0 8px #f59e0b; animation: pulse 1s infinite; }

  .controls {
    display: flex; flex-direction: column; align-items: center; gap: 14px;
    background: rgba(0,0,0,.22); border: 1px solid #252934; border-radius: 18px;
    padding: 16px 14px;
  }
  .ctrl-row { display: flex; gap: 8px; flex-wrap: wrap; justify-content: center; width: 100%; }

  /* Camera Hardware Buttons */
  .cbtn {
    background: linear-gradient(180deg, #2d313d 0%, #1d2028 100%);
    color: var(--text); border: 1px solid #3c4150; border-radius: 10px;
    padding: 8px 12px; font-size: 12px; font-weight: 700; cursor: pointer;
    box-shadow: 0 3px 0 #0d0e12, inset 0 1px 0 rgba(255,255,255,.08);
    transition: transform .05s, background .1s;
    display: inline-flex; align-items: center; justify-content: center; gap: 5px;
    min-width: 58px;
  }
  .cbtn:hover { background: linear-gradient(180deg, #383d4c 0%, #252933 100%); }
  .cbtn:active, .cbtn.pressed { transform: translateY(2px); box-shadow: 0 1px 0 #0d0e12; }
  .cbtn.round { border-radius: 999px; width: 52px; height: 52px; padding: 0; font-size: 13px; }
  .cbtn.rec { color: #ff5c62; border-color: #6b2529; }
  .cbtn.ml { border-color: #3b82f6; color: #93c5fd; }
  .cbtn.sub { font-size: 11px; color: #cbd5e1; padding: 6px 10px; }

  /* D-Pad + SET */
  .dpad {
    display: grid;
    grid-template-columns: 56px 64px 56px;
    grid-template-rows: 52px 64px 52px;
    gap: 6px; align-items: center; justify-items: center;
    background: #13151b; border: 1px solid #2b2f3b; border-radius: 999px;
    padding: 12px;
  }
  .dpad .cbtn { width: 100%; height: 100%; border-radius: 12px; min-width: 0; font-size: 16px; }
  .dpad .set-btn {
    border-radius: 50%; background: linear-gradient(180deg, #3a4052 0%, #232734 100%);
    border-color: #566078; font-size: 13px; letter-spacing: .5px;
  }
  .section-lbl { font-size: 10px; text-transform: uppercase; letter-spacing: 1px; color: var(--muted); }

  .logbox {
    width: 100%; max-width: 1120px;
    background: #101217; border: 1px solid var(--border); border-radius: 12px;
    padding: 10px 14px; font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    font-size: 11.5px; color: #a7b0c4; max-height: 145px; overflow-y: auto;
    white-space: pre-wrap; line-height: 1.45;
  }
  .hint { font-size: 11.5px; color: var(--muted); text-align: center; }
</style>
</head>
<body>

<div class="topbar">
  <div class="brand">
    <div id="statusDot" class="dot"></div>
    <span>Canon EOS R8 (1.5.0) — QEMU Live Simulator</span>
  </div>
  <div class="modes" id="modeBar"></div>
  <div class="stats">
    <button class="pill" id="evfBtn" onclick="toggleEvf()">👁 EVF / LCD</button>
    <button class="pill" onclick="takeShot()">📷 Screenshot</button>
    <button class="pill danger" id="restartBtn" onclick="restartMode()">↻ Restart</button>
  </div>
</div>

<div class="statusbar">
  <div class="sb-left">
    <span class="sb-chip" id="sbView">LCD 3.0" 720×480</span>
    <span id="sbPhase">Đang kết nối QEMU...</span>
  </div>
  <div class="sb-right">
    <span id="sbAction">Last: --</span>
    <span id="sbPid">PID --</span>
    <span id="statFps">-- fps</span>
    <span id="statUp">0s</span>
    <span id="statAssert">ASSERT=0</span>
  </div>
</div>

<div class="r8-wrap">
  <div class="evf-hump" id="evfHump" onclick="toggleEvf()"
       title="Click: đưa mắt vào EVF (mô phỏng hiển thị — xem mục 1.2 của audit)">
    <div class="eyecup"><div class="evf-glass"></div></div>
    <div class="hump-lbl">EVF · EYE SENSOR</div>
  </div>

  <div class="camera">
    <div class="r8-grip"></div>
    <div class="shoulder">
      <div class="shoulder-group">
        <button class="cbtn" data-key="esc" title="Esc">MENU</button>
        <button class="cbtn sub" data-key="o" title="O">OV / DISP</button>
        <button class="cbtn sub" data-key="m" title="M">Canon Menu</button>
        <button class="cbtn sub" data-key="l" title="L">Canon LV</button>
      </div>
      <div class="canon-logo">EOS R8 <span>NO MOUSE LOCK</span></div>
      <div class="shoulder-group">
        <button class="cbtn" data-key="bracket_left" title="[">DIAL ◄</button>
        <button class="cbtn" data-key="bracket_right" title="]">DIAL ►</button>
        <button class="cbtn" data-key="i" title="I">INFO</button>
        <button class="cbtn rec" data-key="r" title="R">● REC</button>
        <button class="cbtn" data-key="h" title="H">HALF</button>
      </div>
    </div>

  <div class="main-row">
    <div class="lcd-bezel" id="lcdBezel">
      <div class="evf-badge">EVF OLED 0.39" — EYE SENSOR ON</div>
      <img id="lcd" src="/stream.mjpg" alt="Canon EOS R8 LCD">
    </div>

    <div class="controls">
      <div class="section-lbl">Quick / Zoom</div>
      <div class="ctrl-row">
        <button class="cbtn" data-key="q" title="Q">Q</button>
        <button class="cbtn" data-key="z" title="Z">🔍 +</button>
        <button class="cbtn" data-key="minus" title="-">WHEEL ▼</button>
        <button class="cbtn" data-key="equal" title="=">WHEEL ▲</button>
      </div>

      <div class="dpad">
        <div></div>
        <button class="cbtn" data-key="up" title="Arrow Up">▲</button>
        <div></div>
        <button class="cbtn" data-key="left" title="Arrow Left">◄</button>
        <button class="cbtn set-btn" data-key="ret" title="Enter">SET</button>
        <button class="cbtn" data-key="right" title="Arrow Right">►</button>
        <div></div>
        <button class="cbtn" data-key="down" title="Arrow Down">▼</button>
        <div></div>
      </div>

      <div class="section-lbl">Magic Lantern & Playback</div>
      <div class="ctrl-row">
        <button class="cbtn" data-key="p" title="P">▶ PLAY</button>
        <button class="cbtn ml" data-key="t" title="T / Backspace">🗑 TRASH (ML)</button>
      </div>
      <div class="hint">
        Click nút trực tiếp bằng chuột (không lock chuột) hoặc dùng phím Mac.<br>
        Mở ML Menu: bấm <b>🗑 TRASH (ML)</b> → <b>SET</b>.
      </div>
    </div>
  </div>
  </div>
</div>

<div class="logbox" id="logbox">Connecting...</div>

<script>
let currentMode = "";

async function sendKey(key) {
  const el = document.querySelector(`.cbtn[data-key="${key}"]`);
  if (el) { el.classList.add('pressed'); setTimeout(() => el.classList.remove('pressed'), 120); }
  try {
    await fetch('/api/key', {
      method: 'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({key})
    });
  } catch (e) {}
}

document.querySelectorAll('.cbtn[data-key]').forEach(btn => {
  btn.addEventListener('click', () => sendKey(btn.dataset.key));
});

const KB_MAP = {
  't': 't', 'T': 't', 'Backspace': 't',
  'Enter': 'ret', 'Escape': 'esc',
  'i': 'i', 'I': 'i', 'p': 'p', 'P': 'p',
  'r': 'r', 'R': 'r', 'h': 'h', 'H': 'h',
  'z': 'z', 'Z': 'z', 'o': 'o', 'O': 'o',
  'm': 'm', 'M': 'm', 'q': 'q', 'Q': 'q', 'l': 'l', 'L': 'l',
  '[': 'bracket_left', ']': 'bracket_right',
  '-': 'minus', '=': 'equal',
  'ArrowUp': 'up', 'ArrowDown': 'down', 'ArrowLeft': 'left', 'ArrowRight': 'right'
};
window.addEventListener('keydown', e => {
  const k = KB_MAP[e.key];
  if (k) { e.preventDefault(); sendKey(k); }
});

let evfOn = false;

function toggleEvf() {
  evfOn = !evfOn;
  document.getElementById('lcdBezel').classList.toggle('evf-mode', evfOn);
  document.getElementById('evfHump').classList.toggle('live', evfOn);
  document.getElementById('evfBtn').classList.toggle('active', evfOn);
  // Honest label: this is a presentation-layer preview, NOT a firmware switch
  // (R8 1.5.0 has no property/event to flip LCD<->EVF; see R8_150_AUDIT.md Phần 1).
  document.getElementById('sbView').textContent = evfOn
    ? 'EVF 0.39" (preview — firmware không đổi)'
    : 'LCD 3.0" 720×480';
}

function reconnectStream() {
  const img = document.getElementById('lcd');
  img.src = '/stream.mjpg?t=' + Date.now();
}

async function switchMode(mode) {
  document.getElementById('sbPhase').textContent = '⏳ Restarting QEMU (' + mode + ')...';
  document.getElementById('statusDot').className = 'dot boot';
  await fetch('/api/mode', {
    method: 'POST',
    headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({mode})
  });
  setTimeout(reconnectStream, 450);
  pollStatus();
}

function restartMode() { switchMode(currentMode || 'ml-menu'); }

async function takeShot() {
  const r = await fetch('/api/screenshot', {method: 'POST'});
  const j = await r.json();
  pollStatus();
  if (j.path) console.log('Saved:', j.path);
}

async function pollStatus() {
  try {
    const r = await fetch('/api/status');
    const s = await r.json();
    currentMode = s.mode;
    const isBooting = s.running && (s.phase.includes('Booting') || s.phase.includes('Restarting') || s.phase.includes('Loading') || s.phase.includes('Initializing'));
    document.getElementById('statusDot').className = 'dot' + (!s.running ? ' off' : (isBooting ? ' boot' : ''));
    document.getElementById('sbPhase').textContent = s.phase;
    document.getElementById('sbAction').textContent = 'Last: ' + s.last_action;
    document.getElementById('sbPid').textContent = s.pid ? ('PID ' + s.pid) : 'PID --';
    document.getElementById('statFps').textContent = s.fps + ' fps';
    document.getElementById('statUp').textContent = s.uptime + 's';
    const asEl = document.getElementById('statAssert');
    asEl.textContent = 'ASSERT=' + s.assert_count;
    asEl.style.color = s.assert_count > 0 ? '#f87171' : '#4ade80';

    const bar = document.getElementById('modeBar');
    if (!bar.childElementCount) {
      for (const [id, lbl] of Object.entries(s.modes)) {
        const b = document.createElement('button');
        b.className = 'pill';
        b.dataset.mode = id;
        b.textContent = lbl;
        b.onclick = () => switchMode(id);
        bar.appendChild(b);
      }
    }
    bar.querySelectorAll('.pill').forEach(b => {
      b.classList.toggle('active', b.dataset.mode === s.mode);
    });

    const lb = document.getElementById('logbox');
    const atBottom = (lb.scrollHeight - lb.scrollTop - lb.clientHeight) < 30;
    lb.textContent = s.logs.join('\n') || 'Waiting for QEMU logs...';
    if (atBottom) lb.scrollTop = lb.scrollHeight;
  } catch (e) {}
}
setInterval(pollStatus, 700);
pollStatus();
</script>
</body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        return  # quiet HTTP logs

    def _send_json(self, obj, code=200):
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/?"):
            data = HTML_PAGE.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return

        if self.path == "/frame.jpg":
            jpg = CTRL.latest_jpeg
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(jpg)))
            self.end_headers()
            self.wfile.write(jpg)
            return

        if self.path.startswith("/stream.mjpg"):
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            last_seq = -1
            try:
                while not CTRL.server_stop.is_set():
                    if CTRL.frame_seq != last_seq:
                        last_seq = CTRL.frame_seq
                        jpg = CTRL.latest_jpeg
                        self.wfile.write(
                            b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                            + str(len(jpg)).encode("ascii")
                            + b"\r\n\r\n"
                            + jpg
                            + b"\r\n"
                        )
                        self.wfile.flush()
                    time.sleep(0.05)
            except Exception:
                pass
            return

        if self.path == "/api/status":
            uptime = int(time.time() - CTRL.started_at) if CTRL.running else 0
            pid = CTRL.proc.pid if (CTRL.proc is not None and CTRL.running) else 0
            self._send_json({
                "running": CTRL.running,
                "mode": CTRL.mode,
                "modes": {k: v["label"] for k, v in MODES.items()},
                "phase": CTRL.phase,
                "last_action": CTRL.last_action,
                "pid": pid,
                "fps": CTRL.fps,
                "uptime": uptime,
                "assert_count": CTRL.assert_count,
                "frame_seq": CTRL.frame_seq,
                "logs": list(CTRL.logs)[-40:],
            })
            return

        self.send_error(404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length) if length > 0 else b"{}"
        try:
            payload = json.loads(body.decode("utf-8"))
        except Exception:
            payload = {}

        if self.path == "/api/key":
            ok = CTRL.send_key(str(payload.get("key", "")))
            self._send_json({"ok": ok}, 200 if ok else 400)
            return

        if self.path == "/api/mode":
            mode = str(payload.get("mode", ""))
            if mode not in MODES:
                self._send_json({"ok": False, "error": "bad mode"}, 400)
                return
            threading.Thread(target=CTRL.start, args=(mode,), daemon=True).start()
            self._send_json({"ok": True, "mode": mode})
            return

        if self.path == "/api/screenshot":
            path = CTRL.save_screenshot()
            self._send_json({"ok": True, "path": path})
            return

        self.send_error(404)


def main():
    ap = argparse.ArgumentParser(description="Canon EOS R8 QEMU Interactive Web GUI")
    ap.add_argument("--mode", default="ml-menu", choices=list(MODES.keys()))
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()

    atexit.register(CTRL.stop)

    def handle_sig(sig, frame):
        CTRL.server_stop.set()
        CTRL.stop()
        sys.exit(0)

    signal.signal(signal.SIGINT, handle_sig)
    signal.signal(signal.SIGTERM, handle_sig)

    CTRL.start(args.mode)

    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://127.0.0.1:{args.port}"
    print(f"[r8-gui] Running at {url}  (mode={args.mode}, Ctrl-C to stop)", flush=True)
    if not args.no_browser:
        threading.Timer(0.6, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    finally:
        CTRL.stop()


if __name__ == "__main__":
    main()

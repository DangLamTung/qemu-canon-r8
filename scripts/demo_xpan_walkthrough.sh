#!/usr/bin/env bash
# Single continuous Canon EOS R8 (1.5.0) walkthrough demo:
#   Boot -> LiveView (XPan OFF) -> ML Menu -> Overlay/Cropmarks -> XPan ON
#   -> LiveView (XPan 2.71:1 ON) -> Reopen Menu -> XPan OFF -> LiveView (XPan OFF)
#
# Usage:
#   ./scripts/demo_xpan_walkthrough.sh          # Headless (-display none) + MP4 + PNG/GIF capture
#   ./scripts/demo_xpan_walkthrough.sh --live   # Live macOS Cocoa window + MP4 + PNG/GIF capture
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
ML_MENU_BIN="$HERE/build_R8_150_menu/autoexec.bin"
SRC_SD="$HERE/sd_card"
OUT_DIR="$HERE/analysis/demo_xpan"
MP4_OUT="$HERE/analysis/r8_boot_menu_xpan_demo.mp4"
DEMO_SD="/tmp/r8_demo_sd"
SNAP_TMP="/tmp/r8_demo_snaps"
RAW_VID="/tmp/r8_demo_raw.rgb24"
LOG_FILE="/tmp/r8_demo_walkthrough.log"

DISPLAY_MODE="none"
if [ "${1:-}" = "--live" ]; then
    DISPLAY_MODE="cocoa"
fi

for req in "$QEMU" "$FLASH/gang100.bin" "$ML_MENU_BIN" "$SRC_SD/ML/CROPMKS/XPAN271.BMP"; do
    if [ ! -f "$req" ]; then
        echo "[FAIL] Missing required file: $req" >&2
        exit 1
    fi
done

rm -rf "$DEMO_SD" "$SNAP_TMP" "$OUT_DIR" "$LOG_FILE"
rm -f "$RAW_VID" "$MP4_OUT"
mkdir -p "$DEMO_SD" "$SNAP_TMP" "$OUT_DIR"
cp -R "$SRC_SD/." "$DEMO_SD/"

# Start with Cropmarks OFF in temporary SD copy (repo sd_card stays untouched)
cat > "$DEMO_SD/ML/SETTINGS/MAGIC.CFG" <<'CFG'
menu.first = -16
global.draw = 3
crop.enable = 0
crop.index = 0
CFG

# Button sequence (550ms step starting at 8500ms, 28 steps; Menu #1 stays ~5.5s < ~7s Canon C053 timeout):
#   0:  8500 0x14 TRASH (open ML Welcome)
#   1:  9050 0xFF WAIT (snap #03 @ 9450: ML Welcome screen)
#   2:  9600 0x0A SET (dismiss Welcome -> enter ML Menu on Modules tab)
#  3..6: 10150..11800 4x 0x08 WHEEL_LEFT (Modules -> Prefs -> Focus -> Shoot -> Overlay)
#   7: 12350 0x42 PRESS_DOWN (move cursor to Cropmarks [OFF])
#   8: 12900 0x76 UNPRESS_UDLR (clear keyrepeat & trigger clean redraw)
#   9: 13450 0xFF WAIT (snap #04 @ 13900: Overlay / Cropmarks OFF highlighted)
#  10: 14000 0x0A SET (toggle Cropmarks -> ON XPAN271.BMP)
#  11: 14550 0xFF WAIT (snap #05 @ 15000: Overlay / Cropmarks XPAN271.BMP ON)
#  12: 15100 0x14 TRASH (close ML Menu -> LiveView XPan ON)
# 13..17: 15650..17850 5x 0xFF WAIT (snap #06 @ 18000: LiveView XPan 2.71:1 ON)
#  18: 18400 0x14 TRASH (reopen ML Menu on Overlay / Cropmarks [ON])
#  19: 18950 0xFF WAIT
#  20: 19500 0x0A SET (toggle Cropmarks -> OFF)
# 21..22: 20050..20600 2x 0xFF WAIT (snap #07 @ 20950: Overlay / Cropmarks OFF again)
#  23: 21150 0x14 TRASH (close ML Menu -> LiveView XPan OFF)
# 24..27: 21700..23350 4x 0xFF WAIT (snap #08 @ 23700: LiveView XPan OFF)
AUTO_BTNS="0x14,0xFF,0x0A,0x08,0x08,0x08,0x08,0x42,0x76,0xFF,0x0A,0xFF,0x14,0xFF,0xFF,0xFF,0xFF,0xFF,0x14,0xFF,0x0A,0xFF,0xFF,0x14,0xFF,0xFF,0xFF,0xFF"
SNAP_TIMES="3500,8000,9450,13900,15000,18000,20950,24500"

echo "=== Starting R8 XPan Full Walkthrough (display=$DISPLAY_MODE) ==="
python3 - "$QEMU" "$FLASH" "$DEMO_SD" "$ML_MENU_BIN" "$SNAP_TMP" "$LOG_FILE" \
    "$DISPLAY_MODE" "$AUTO_BTNS" "$SNAP_TIMES" "$OUT_DIR" "$RAW_VID" "$MP4_OUT" <<'PY'
import glob, os, re, shutil, subprocess, sys, time

(qemu_bin, flash_dir, sd_dir, ml_bin, snap_dir, log_path,
 disp_mode, auto_btns, snap_times, out_dir, raw_vid, mp4_out) = sys.argv[1:]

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
    "R8_OPEN_MENU": "3",
    "R8_OLC_FORCE": "1",
    "R8_NO_ALERT": "1",
    "R8_SENSOR": "1",
    "R8_ML_XCM": "1",
    "R8_SD_DIR": sd_dir,
    "R8_ML_BIN": ml_bin,
    "R8_AUTO_BTN": auto_btns,
    "R8_AUTO_BTN_MS": "8500",
    "R8_AUTO_BTN_STEP_MS": "550",
    "R8_SNAP_DIR": snap_dir,
    "R8_SNAP_AT": snap_times,
    "R8_VIDEO_RAW": raw_vid,
})

with open(log_path, "wb") as logf:
    p = subprocess.Popen(
        [qemu_bin, "-M", "canon-r8", "-m", "1G", "-display", disp_mode],
        cwd=flash_dir, env=env, stdout=logf, stderr=subprocess.STDOUT
    )
    t0 = time.time()
    expected = len(snap_times.split(","))
    done_at = None
    while time.time() - t0 < 45:
        files = sorted(glob.glob(os.path.join(snap_dir, "snap_*.ppm")))
        if len(files) >= expected and os.path.getsize(files[-1]) >= 1036800:
            if done_at is None:
                done_at = time.time()
            elif time.time() - done_at >= 0.8:
                break
        if p.poll() is not None:
            break
        time.sleep(0.25)
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()

elapsed = time.time() - t0
log_txt = open(log_path, "rb").read().decode("utf-8", errors="replace")
asserts = [l for l in log_txt.splitlines() if "assert" in l.lower()]
print(f"Elapsed: {elapsed:.1f}s | ASSERT lines: {len(asserts)}")
for l in asserts[:5]:
    print("  [ASSERT]", l)

for l in log_txt.splitlines():
    if any(k in l for k in (
        "MLFIRST", "ML_BTN", "ML_XCM: seen", "XIMR_VALIDATE", "ML_LV:",
        "AUTO_BTN", "ML_XCM_STATE", "SNAP #"
    )):
        print(" ", l)

labels = [
    "01_boot_canon_lv",
    "02_ml_ready_lv_xpan_off",
    "03_ml_menu_open",
    "04_overlay_cropmarks_off",
    "05_overlay_cropmarks_on",
    "06_liveview_xpan_on",
    "07_overlay_cropmarks_off_again",
    "08_liveview_xpan_off",
]
ppms = sorted(glob.glob(os.path.join(snap_dir, "snap_*.ppm")))
pngs = []
for idx, ppm in enumerate(ppms):
    name = labels[idx] if idx < len(labels) else f"{idx+1:02d}_snap"
    dst = os.path.join(out_dir, f"{name}.png")
    subprocess.run(["sips", "-s", "format", "png", ppm, "--out", dst],
                   check=True, stdout=subprocess.DEVNULL)
    pngs.append(dst)
print(f"Saved {len(pngs)} PNG frames to {out_dir}")

try:
    from PIL import Image
    imgs = [Image.open(p) for p in pngs]
    if imgs:
        gif_path = os.path.join(os.path.dirname(out_dir), "r8_boot_menu_xpan_demo.gif")
        imgs[0].save(gif_path, save_all=True, append_images=imgs[1:],
                     duration=1400, loop=0)
        print("Saved GIF:", gif_path)
except Exception as e:
    print("GIF skipped:", e)

frame_bytes = 720 * 480 * 3
mp4_ok = False
if os.path.isfile(raw_vid):
    raw_sz = os.path.getsize(raw_vid)
    n_frames = raw_sz // frame_bytes
    if n_frames >= 100:
        aligned_sz = n_frames * frame_bytes
        if aligned_sz != raw_sz:
            os.truncate(raw_vid, aligned_sz)
        ffmpeg_bin = shutil.which("ffmpeg") or "/opt/homebrew/bin/ffmpeg"
        if os.path.exists(ffmpeg_bin):
            subprocess.run([
                ffmpeg_bin, "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                "-s", "720x480", "-r", "25", "-i", raw_vid,
                "-c:v", "libx264", "-preset", "fast", "-crf", "18",
                "-pix_fmt", "yuv420p", "-movflags", "+faststart", mp4_out
            ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            mp4_ok = os.path.isfile(mp4_out) and os.path.getsize(mp4_out) > 0
            print(f"Saved MP4: {mp4_out} ({os.path.getsize(mp4_out)} bytes, {n_frames} frames / {n_frames / 25.0:.2f}s)")
        else:
            print("MP4 skipped: ffmpeg not found")
    else:
        print(f"MP4 failed: too few raw frames ({n_frames})")
    try:
        os.remove(raw_vid)
    except OSError:
        pass
else:
    print("MP4 failed: raw video file missing")

sys.exit(1 if (asserts or len(pngs) < expected or not mp4_ok) else 0)
PY

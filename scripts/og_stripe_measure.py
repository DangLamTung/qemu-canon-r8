#!/usr/bin/env python3
"""Measure horizontal seams every 64 rows (HEVC CTU height) per frame.

usage: og_stripe_measure.py CLIP.MP4 WIDTH HEIGHT NFRAMES
Prints, per frame: index + picture type, then
  r64 = mean |row step| at rows that are multiples of 64 / median row step
  r32 = same at rows 32 mod 64
  c64 = same for columns that are multiples of 64 (vertical seams)
A clean picture gives ~1.0-1.3 for all three. Needs ffmpeg/ffprobe and numpy.
"""
import subprocess
import sys

import numpy as np

f, W, H, N = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
pt = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
                     'frame=pict_type', '-read_intervals', '%+#' + str(N), '-of', 'csv=p=0', f],
                    capture_output=True, text=True).stdout.split()
p = subprocess.Popen(['ffmpeg', '-v', 'error', '-i', f, '-frames:v', str(N), '-pix_fmt',
                      'gray16le', '-f', 'rawvideo', '-'], stdout=subprocess.PIPE)
out = []
for i in range(N):
    b = p.stdout.read(W * H * 2)
    if len(b) < W * H * 2:
        break
    y = np.frombuffer(b, '<u2').reshape(H, W).astype(np.float32)
    e = np.abs(np.diff(y, axis=0)).mean(1)
    base = np.median(e)
    r64 = e[np.arange(64, H - 64, 64) - 1].mean() / base
    r32 = e[np.arange(96, H - 64, 64) - 1].mean() / base
    c = np.abs(np.diff(y, axis=1)).mean(0)
    c64 = c[np.arange(64, W - 64, 64) - 1].mean() / np.median(c)
    out.append(f'{i}{pt[i] if i < len(pt) else "?"}:{r64:.2f}/{r32:.2f}/c{c64:.2f}')
print(f, ' '.join(out))

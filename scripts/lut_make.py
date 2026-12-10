#!/usr/bin/env python3
"""lut_make.py - build a R8 Lucky-LUT cube (15625 x u32) for realtime LUT.

Strategy
--------
The develop path feeds `param+0x20` to the engine, which streams 15625 32-bit
words into a hardware FIFO (see analysis/CLOG3_LUT_APPLY.md).  Each word is

    bits 20-29 : Y   (10-bit, 0..1023)
    bits 10-19 : U   (10-bit, signed around 0)
    bits  0-9  : V   (10-bit, signed around 0)

Neutral input gives U = V = 0 (verified: white = 0x3FF00000, mid = 0x20000000).

We do NOT need to know what input space the cube operates in.  Instead we
COMPOSE our look on top of Canon's own cube:

    grid point  ->  Canon stock (Y,U,V)  ->  RGB  ->  user LUT  ->  (Y,U,V)

so the result is a drop-in replacement cube that keeps Canon's tone handling and
only applies the creative look.  An identity .cube therefore reproduces the
stock cube exactly - that is the built-in round-trip test.

Usage
-----
  lut_make.py --index 0 --out ML/LUT/look.lut                 # identity check
  lut_make.py --index 0 --cube mylook.cube --out ML/LUT/x.lut # compose a look
  lut_make.py --selftest                                      # round-trip verify
"""
import argparse
import os
import struct
import sys

ROM_DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "..", "qemu_model", "flash", "gang100.bin")
LUT_AREA_BASE = 0xE1477880          # *(0x1845C) + 0xE214 on R8 1.5.0
CUBE_BYTES = 15625 * 4
GRID = 25
ROM_BASE = 0xE0000000

# Rec.709 YCbCr <-> RGB (the cube carries luma + two colour-difference axes)
KR, KB = 0.2289, 0.0793   # closest to the stock cube (P3-ish); exact round-trip is matrix-independent
KG = 1.0 - KR - KB


def clamp01(x):
    return 0.0 if x < 0.0 else (1.0 if x > 1.0 else x)


def read_cube(rom, index):
    if not 0 <= index <= 2:
        raise ValueError("index must be 0..2 (the LUT area only holds 3 cubes)")
    off = LUT_AREA_BASE - ROM_BASE + index * CUBE_BYTES
    blob = rom[off:off + CUBE_BYTES]
    if len(blob) != CUBE_BYTES:
        raise ValueError("ROM too small / bad offset")
    return list(struct.unpack("<%dI" % (CUBE_BYTES // 4), blob))


def _signed(raw):
    """10-bit two's complement -> -512..511."""
    return raw - 1024 if raw >= 512 else raw


def unpack(word):
    """word -> (Y in 0..1, U in -0.5..0.5, V in -0.5..0.5).

    Y is unsigned 10-bit; U and V are SIGNED 10-bit two's complement scaled by
    1/1023 (verified: exact 100%% round-trip over all 46875 entries of the three
    stock cubes when the decode is not clamped)."""
    y = ((word >> 20) & 0x3FF) / 1023.0
    u = _signed((word >> 10) & 0x3FF) / 1023.0
    v = _signed(word & 0x3FF) / 1023.0
    return y, u, v


def pack(y, u, v):
    def uq(x):
        return int(round(x * 1023.0)) & 0x3FF            # wraps into two's cpl.
    def yq(x):
        return max(0, min(1023, int(round(x * 1023.0)))) & 0x3FF
    return (yq(y) << 20) | (uq(u) << 10) | uq(v)


def yuv_to_rgb(y, u, v):
    """U = Cb (blue-difference), V = Cr (red-difference), both centred at 0.

    NOT clamped on purpose: clamping here breaks the exact round-trip because
    the stock cubes contain out-of-gamut combinations."""
    r = y + 2.0 * (1.0 - KR) * v
    b = y + 2.0 * (1.0 - KB) * u
    g = (y - KR * r - KB * b) / KG
    return r, g, b


def rgb_to_yuv(r, g, b):
    y = KR * r + KG * g + KB * b
    u = (b - y) / (2.0 * (1.0 - KB))
    v = (r - y) / (2.0 * (1.0 - KR))
    return y, u, v


class CubeFile:
    """Minimal .cube (Adobe/Resolve) 1D or 3D LUT reader with trilinear lookup."""

    def __init__(self, path):
        self.size = None
        self.data = []
        self.is_1d = False
        with open(path, "r", errors="replace") as fh:
            for line in fh:
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                up = line.upper()
                if up.startswith("LUT_3D_SIZE"):
                    self.size = int(line.split()[1])
                elif up.startswith("LUT_1D_SIZE"):
                    self.size = int(line.split()[1])
                    self.is_1d = True
                elif up[0].isdigit() or up[0] in "+-.":
                    p = line.split()
                    if len(p) >= 3:
                        self.data.append((float(p[0]), float(p[1]), float(p[2])))
        if self.size is None:
            raise ValueError("%s: no LUT_3D_SIZE / LUT_1D_SIZE" % path)
        need = (self.size if self.is_1d else self.size ** 3)
        if len(self.data) < need:
            raise ValueError("%s: expected %d entries, got %d"
                             % (path, need, len(self.data)))

    def apply(self, r, g, b):
        n = self.size
        if self.is_1d:
            # Each OUTPUT component is a function of the corresponding INPUT
            # component (that is what a 1D LUT means), so return three scalars.
            # The old code appended the full (r,g,b) triple per channel and then
            # returned those triples, which blew up in rgb_to_yuv() - the 1D path
            # had never been exercised before Clog2 started using it.
            out = []
            for k, x in enumerate((r, g, b)):
                f = clamp01(x) * (n - 1)
                i0 = int(f)
                i1 = min(i0 + 1, n - 1)
                t = f - i0
                a, c = self.data[i0], self.data[i1]
                out.append(a[k] + (c[k] - a[k]) * t)
            return out[0], out[1], out[2]
        # 3D: blue is the slowest axis in .cube files
        def axis(x):
            f = clamp01(x) * (n - 1)
            i0 = int(f)
            i1 = min(i0 + 1, n - 1)
            return i0, i1, f - i0
        ri, rj, rt = axis(r)
        gi, gj, gt = axis(g)
        bi, bj, bt = axis(b)
        acc = [0.0, 0.0, 0.0]
        for di, dt in ((0, 1.0 - rt), (1, rt)):
            if di and rt == 0.0:
                continue
            rr = rj if di else ri
            for dj, gt2 in ((0, 1.0 - gt), (1, gt)):
                if dj and gt == 0.0:
                    continue
                gg = gj if dj else gi
                for dk, bt2 in ((0, 1.0 - bt), (1, bt)):
                    if dk and bt == 0.0:
                        continue
                    bb = bj if dk else bi
                    idx = rr + gg * n + bb * n * n
                    w = dt * gt2 * bt2
                    e = self.data[idx]
                    acc[0] += e[0] * w
                    acc[1] += e[1] * w
                    acc[2] += e[2] * w
        return clamp01(acc[0]), clamp01(acc[1]), clamp01(acc[2])


def build(rom, index, cube=None):
    """index -1 means "all three cubes", each composed on its own stock cube."""
    if index == -1:
        stock_all, out_all = [], []
        for i in range(3):
            st, o = build(rom, i, cube)
            stock_all += st
            out_all += o
        return stock_all, out_all
    stock = read_cube(rom, index)
    out = []
    for i, word in enumerate(stock):
        y, u, v = unpack(word)
        r, g, b = yuv_to_rgb(y, u, v)
        if cube is not None:
            r, g, b = cube.apply(clamp01(r), clamp01(g), clamp01(b))
        ny, nu, nv = rgb_to_yuv(r, g, b)
        out.append(pack(ny, nu, nv))
    return stock, out


def selftest(rom):
    ok = True
    for index in (0, 1, 2):
        stock, out = build(rom, index)
        same = sum(1 for a, b in zip(stock, out) if a == b)
        worst = max(abs(((a >> 20) & 0x3FF) - ((b >> 20) & 0x3FF))
                    for a, b in zip(stock, out))
        pct = 100.0 * same / len(stock)
        verdict = "PASS" if worst <= 2 else "FAIL"
        if verdict == "FAIL":
            ok = False
        print("cube %d: identical=%5d/%d (%5.1f%%)  max dY=%d  %s"
              % (index, same, len(stock), pct, worst, verdict))
    # grid identity: diagonal must be a straight ramp
    stock, _ = build(rom, 0)
    diag = [((stock[t * (1 + GRID + GRID * GRID)] >> 20) & 0x3FF)
            for t in range(GRID)]
    step = (diag[-1] - diag[0]) / float(GRID - 1)
    lin = all(abs(diag[t] - diag[0] - step * t) <= 2 for t in range(GRID))
    print("diagonal ramp linear: %s (step=%.2f)" % ("PASS" if lin else "FAIL", step))
    return ok and lin


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", default=ROM_DEFAULT)
    ap.add_argument("--index", default="0",
                    help="stock cube index 0..2, or 'all' for all three "
                         "(writes 3 x 62500 = 187500 bytes)")
    ap.add_argument("--cube", help="user .cube LUT to compose on top")
    ap.add_argument("--out", help="write 62500-byte .lut for the R8 module")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if not os.path.exists(args.rom):
        print("ROM not found: %s" % args.rom, file=sys.stderr)
        return 2
    rom = open(args.rom, "rb").read()

    if args.selftest:
        return 0 if selftest(rom) else 1

    look = CubeFile(args.cube) if args.cube else None
    if str(args.index).lower() == "all":
        index = -1
    else:
        index = int(args.index)
        if not 0 <= index <= 2:
            print("--index must be 0..2 or 'all'", file=sys.stderr)
            return 2
    _, out = build(rom, index, look)
    blob = struct.pack("<%dI" % len(out), *out)
    if args.out:
        d = os.path.dirname(args.out)
        if d:
            os.makedirs(d, exist_ok=True)
        with open(args.out, "wb") as fh:
            fh.write(blob)
        print("wrote %s (%d bytes, cube %s%s)"
              % (args.out, len(blob), args.index,
                 ", composed with " + args.cube if args.cube else ""))
    else:
        print("built %d words (cube %d)" % (len(out), args.index))
    return 0


if __name__ == "__main__":
    sys.exit(main())

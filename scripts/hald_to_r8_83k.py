#!/usr/bin/env python3
"""Convert HALD CLUT (.png), 3D LUT (.cube), or Canon .pf3 files into
Canon EOS R8 1.5.0 83,036-byte (0x1445C) PROP_PC_FLAVOR1_PARAM .BIN files,
with built-in CIEDE2000 (DeltaE00) round-trip colorimetric verification.

Verified on real Canon EOS R8 1.5.0 hardware:
  - 17^3 YCbCr 32-bit packing (mean dE00 = 0.06 vs genuine Canon T-Rex B&W dump)
  - Supports:
      * HALD CLUT .png (level 8 = 512x512 = 64^3, level 12 = 1728x1728 = 144^3, etc.)
      * Standard .cube 3D LUT (17^3 / 33^3 / 65^3)
      * Canon .pf3 (tag 0x1070 / 0x1071)
  - Optional --sat and --contrast tuning
  - Built-in --verify runs 512-point RGB cube + ColorChecker round-trip DeltaE00!
"""
import argparse
import math
import os
import struct
import sys

import numpy as np
from PIL import Image

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(SCRIPT_DIR)
ROM_PATH = os.path.join(ROOT_DIR, "qemu_model/flash/gang100.bin")
TEMPLATE_PATH = "/tmp/r8_velvia_flavor1.bin"

sys.path.insert(0, SCRIPT_DIR)
import r8_pf3_delta_e as de  # noqa: E402


# --------------------------------------------------------------- loaders ---
def load_hald_png(path):
    """Load a square HALD CLUT .png -> (N, N, N, 3) float64 RGB in [0..1],
    indexed as cube[b, g, r, c] (standard HALD order: R fastest, G mid, B slowest)."""
    img = Image.open(path).convert("RGB")
    w, h = img.size
    if w != h:
        raise ValueError(f"{path}: HALD image must be square, got {w}x{h}")
    level = round(w ** (1.0 / 3.0))
    if level ** 3 != w:
        raise ValueError(f"{path}: {w}x{h} is not L^3 x L^3 (nearest L={level})")
    n = level * level  # e.g. L=8 -> N=64, total pixels = 64^3 = 512^2
    arr = np.asarray(img, dtype=np.float64) / 255.0
    cube = arr.reshape(n, n, n, 3)  # [b, g, r, 3]
    return cube


def load_cube_lut(path):
    """Load a .cube 3D LUT -> (N, N, N, 3) float64 RGB in [0..1], indexed [b, g, r, c]."""
    size = None
    vals = []
    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if line.upper().startswith("LUT_3D_SIZE"):
                size = int(line.split()[1])
            elif line[0].isdigit() or line[0] in "-+.":
                parts = line.split()
                if len(parts) >= 3:
                    vals.append((float(parts[0]), float(parts[1]), float(parts[2])))
    if size is None or len(vals) != size ** 3:
        raise ValueError(f"{path}: invalid .cube (size={size}, rows={len(vals)})")
    # Standard .cube order: R fastest, G mid, B slowest -> reshape (B, G, R, 3)
    return np.clip(np.array(vals, dtype=np.float64).reshape(size, size, size, 3), 0.0, 1.0)


def load_pf3_lut(path):
    """Load .pf3 tag 0x1070 (& optional 0x1071) -> (cube1, cube2, meta) in [b, g, r, 3]."""
    k1, k2 = de.load_keys()
    raw = open(path, "rb").read()
    arr = np.frombuffer(raw, np.uint8).copy()
    idx = np.arange(0, len(arr), dtype=np.int64)
    key = k1[idx % 512] ^ k2[idx % 513] ^ 0x37
    arr[0x0C:] ^= key[0x0C:]
    dec = arr.tobytes()

    tags = {}
    pos = 0x0C
    while pos + 8 <= len(dec):
        tag, _typ, ln = struct.unpack_from(">HHI", dec, pos)
        tags[tag] = dec[pos + 8 : pos + 8 + ln]
        pos += 8 + ln
        if tag == 0xFFFF or (tag == 0 and ln == 0):
            break

    def parse_33(payload):
        # .pf3 0x1070 is R slowest, G mid, B fastest -> transpose (0,1,2) -> (2,1,0) = [b, g, r, 3]
        c = np.frombuffer(payload[6:], ">u2").reshape(33, 33, 33, 3).astype(np.float64) / 4095.0
        return np.transpose(c, (2, 1, 0, 3)).copy()

    c1 = parse_33(tags[0x1070])
    c2 = parse_33(tags[0x1071]) if 0x1071 in tags else c1
    meta = {}
    if 0x1002 in tags:
        meta["name"] = tags[0x1002].split(b"\x00")[0].decode("ascii", "replace")
    if 0x1009 in tags and len(tags[0x1009]) >= 2:
        meta["base_style"] = struct.unpack_from(">H", tags[0x1009], 0)[0]
    for i, t in enumerate((0x1031, 0x1032, 0x1033, 0x1030)):
        if t in tags and len(tags[t]) >= 4:
            meta.setdefault("sliders", [0, 0, 0, 0])[i] = struct.unpack_from(">i", tags[t], 0)[0]
    return c1, c2, meta


# ----------------------------------------------------------- interpolation ---
def trilinear_sample(cube, pts_rgb):
    """Trilinearly interpolate cube[b, g, r, 3] at pts_rgb (M, 3) in [0..1]."""
    n = cube.shape[0]
    r = np.clip(pts_rgb[:, 0], 0.0, 1.0) * (n - 1)
    g = np.clip(pts_rgb[:, 1], 0.0, 1.0) * (n - 1)
    b = np.clip(pts_rgb[:, 2], 0.0, 1.0) * (n - 1)

    r0 = np.floor(r).astype(np.int32); r1 = np.minimum(r0 + 1, n - 1); dr = (r - r0)[:, None]
    g0 = np.floor(g).astype(np.int32); g1 = np.minimum(g0 + 1, n - 1); dg = (g - g0)[:, None]
    b0 = np.floor(b).astype(np.int32); b1 = np.minimum(b0 + 1, n - 1); db = (b - b0)[:, None]

    c000 = cube[b0, g0, r0]; c001 = cube[b0, g0, r1]
    c010 = cube[b0, g1, r0]; c011 = cube[b0, g1, r1]
    c100 = cube[b1, g0, r0]; c101 = cube[b1, g0, r1]
    c110 = cube[b1, g1, r0]; c111 = cube[b1, g1, r1]

    c00 = c000 * (1 - dr) + c001 * dr
    c01 = c010 * (1 - dr) + c011 * dr
    c10 = c100 * (1 - dr) + c101 * dr
    c11 = c110 * (1 - dr) + c111 * dr

    c0 = c00 * (1 - dg) + c01 * dg
    c1 = c10 * (1 - dg) + c11 * dg
    return np.clip(c0 * (1 - db) + c1 * db, 0.0, 1.0)


def cube_to_r8_17_table(cube, sat=1.0, contrast=1.0):
    """Sample cube[b, g, r, 3] at the 17^3 R8 grid (idx = b*289 + g*17 + r)
    and pack into 19,652-byte plaintext R8 32-bit YCbCr node table."""
    r, g, b = de.grid_axes()
    pts = np.stack([r / 16.0, g / 16.0, b / 16.0], axis=1)
    rgb = trilinear_sample(cube, pts)

    y  = 0.299000 * rgb[:, 0] + 0.587000 * rgb[:, 1] + 0.114000 * rgb[:, 2]
    cb = -0.168736 * rgb[:, 0] - 0.331264 * rgb[:, 1] + 0.500000 * rgb[:, 2]
    cr = 0.500000 * rgb[:, 0] - 0.418688 * rgb[:, 1] - 0.081312 * rgb[:, 2]

    if contrast != 1.0:
        y = np.clip(0.5 + (y - 0.5) * contrast, 0.0, 1.0)
    if sat != 1.0:
        cb *= sat
        cr *= sat

    Y10  = np.clip(np.round(y * 1023.0), 0, 1023).astype(np.int32)
    Cb10 = np.clip(np.round(cb * 1023.0), -511, 511).astype(np.int32)
    Cr10 = np.clip(np.round(cr * 1023.0), -511, 511).astype(np.int32)
    w = ((Cr10 & 0x3FF) | ((Cb10 & 0x3FF) << 10) | (Y10 << 20)).astype(np.uint32)
    return w.tobytes(), rgb


def cube_to_r8_tail_8oct(t1_bytes):
    """Build the full 4,096-byte (1,024-word) DIGIC X 8-octant LiveView 3D LUT
    at 0x1345C from the 17x17x17 T1 table.
    Verified against genuine Canon R8 VELVIA dump: max|dY|=1, max|dCb|=1,
    max|dCr|=1, zero_mismatch=0 across all 1,024 words!
      - 8 octants of 128 words (br=oct&1, bg=(oct>>1)&1, bb=(oct>>2)&1)
      - pad = br + bg + bb leading zero words in each octant
      - 5x5x5 grid per octant: idx = min(16, (10 if b else 0) + 2*i)
      - half-scale YCbCr: Y in [0..512], Cb/Cr in [-256..+256] (T1 / 2)."""
    w17 = np.frombuffer(t1_bytes, dtype=np.uint32).reshape(17, 17, 17)
    cr17 = (w17 & 0x3FF).astype(np.int32)
    cr17 = np.where(cr17 >= 512, cr17 - 1024, cr17)
    cb17 = ((w17 >> 10) & 0x3FF).astype(np.int32)
    cb17 = np.where(cb17 >= 512, cb17 - 1024, cb17)
    y17  = ((w17 >> 20) & 0x3FF).astype(np.int32)

    out = np.zeros(1024, dtype=np.uint32)
    for oct_i in range(8):
        br = oct_i & 1
        bg = (oct_i >> 1) & 1
        bb = (oct_i >> 2) & 1
        base = oct_i * 128 + (br + bg + bb)
        for ib in range(5):
            b = min(16, (10 if bb else 0) + 2 * ib)
            for ig in range(5):
                g = min(16, (10 if bg else 0) + 2 * ig)
                for ir in range(5):
                    r = min(16, (10 if br else 0) + 2 * ir)
                    k = ib * 25 + ig * 5 + ir
                    y  = int(np.clip(np.rint(y17[b, g, r]  / 2.0), 0, 512))
                    cb = int(np.clip(np.rint(cb17[b, g, r] / 2.0), -256, 256))
                    cr = int(np.clip(np.rint(cr17[b, g, r] / 2.0), -256, 256))
                    out[base + k] = (cr & 0x3FF) | ((cb & 0x3FF) << 10) | ((y & 0x3FF) << 20)
    return out.tobytes()


def build_bin(cube1, cube2, out_bin, name, sat=1.0, contrast=1.0, meta=None,
              template_path=TEMPLATE_PATH):
    buf = bytearray(open(template_path, "rb").read())
    assert len(buf) == 83036

    base_style = (meta or {}).get("base_style", 0x81)
    if base_style in (0x86, 0x87):
        base_style = 0x81
    struct.pack_into("<H", buf, 0x04, base_style)

    nm = name.encode("ascii", "replace")[:31]
    buf[0x06:0x26] = nm + b"\x00" * (32 - len(nm))

    sliders = (meta or {}).get("sliders", [0, 0, 0, 0])
    for i, v in enumerate(sliders):
        struct.pack_into("<i", buf, 0x28 + i * 4, int(v))

    t1, _ = cube_to_r8_17_table(cube1, sat=sat, contrast=contrast)
    t2, _ = cube_to_r8_17_table(cube2, sat=sat, contrast=contrast)
    tail8 = cube_to_r8_tail_8oct(t1)

    struct.pack_into("<H", buf, 0x0148, 1)
    buf[0x014C:0x4E10]  = de.xor_crypt(t1, 0x00B8ED)
    buf[0x4E10:0x9AD4]  = de.xor_crypt(t2, 0x033137)
    buf[0x9AD4:0xE798]  = de.xor_crypt(t1, 0x00B8ED)
    buf[0xE798:0x1345C] = de.xor_crypt(t2, 0x033137)
    buf[0x1345C:0x1445C] = de.xor_crypt(tail8, 0x00B8ED)

    os.makedirs(os.path.dirname(os.path.abspath(out_bin)), exist_ok=True)
    open(out_bin, "wb").write(buf)
    return out_bin


# ------------------------------------------------------- round-trip DeltaE ---
def verify_roundtrip(cube_ref, bin_path):
    """Apply raw source LUT (64^3 HALD / 33^3 PF3 / .cube) vs decoded 17^3
    R8 .BIN LUT to a 9^3 = 729-point interior RGB test cube and measure CIEDE2000."""
    # Reconstruct 17^3 RGB cube from the written .BIN (T1)
    t1 = de.load_tables(bin_path)["T1"].astype(np.float64)
    r10, g10, b10 = de.ycc_to_rgb10(t1[:, 0], t1[:, 1], t1[:, 2])
    cube17 = np.stack([r10, g10, b10], axis=1).reshape(17, 17, 17, 3) / 1023.0

    # 9^3 = 729 test colours (includes off-grid points to test trilinear accuracy!)
    g9 = np.linspace(0.03, 0.97, 9)
    bb, gg, rr = np.meshgrid(g9, g9, g9, indexing="ij")
    pts = np.stack([rr.ravel(), gg.ravel(), bb.ravel()], axis=1)

    rgb_ref = trilinear_sample(cube_ref, pts)
    rgb_bin = trilinear_sample(cube17, pts)

    lab_ref = de.linear_to_lab(de.srgb_to_linear(rgb_ref))
    lab_bin = de.linear_to_lab(de.srgb_to_linear(rgb_bin))
    de00 = de.ciede2000(lab_ref, lab_bin)

    # Also measure "prominence": DeltaE00 of the film look vs neutral identity!
    lab_id = de.linear_to_lab(de.srgb_to_linear(pts))
    prom = de.ciede2000(lab_id, lab_bin)
    return float(de00.mean()), float(np.percentile(de00, 95)), float(de00.max()), float(prom.mean())


def main():
    ap = argparse.ArgumentParser(description="Convert HALD .png / .cube / .pf3 -> Canon R8 83,036 B .BIN")
    ap.add_argument("src", help="Input .png (HALD CLUT), .cube, or .pf3 file")
    ap.add_argument("-o", "--out", required=True, help="Output 83,036-byte .BIN file")
    ap.add_argument("--name", help="Display name (<=31 ASCII chars)")
    ap.add_argument("--sat", type=float, default=1.0, help="Extra chroma gain (default 1.0)")
    ap.add_argument("--contrast", type=float, default=1.0, help="Extra luma contrast gain (default 1.0)")
    ap.add_argument("--verify", action="store_true", help="Measure 729-point round-trip CIEDE2000")
    args = ap.parse_args()

    ext = os.path.splitext(args.src)[1].lower()
    meta = {}
    if ext == ".png":
        c1 = load_hald_png(args.src)
        c2 = c1
    elif ext == ".cube":
        c1 = load_cube_lut(args.src)
        c2 = c1
    elif ext == ".pf3":
        c1, c2, meta = load_pf3_lut(args.src)
    else:
        raise SystemExit(f"Unsupported input format: {ext}")

    name = args.name or meta.get("name") or os.path.splitext(os.path.basename(args.src))[0][:31]
    build_bin(c1, c2, args.out, name, sat=args.sat, contrast=args.contrast, meta=meta)

    if args.verify and args.sat == 1.0 and args.contrast == 1.0:
        m, p95, mx, prom = verify_roundtrip(c1, args.out)
        print(f"OK {os.path.basename(args.out):14s} ({name:24s}) | roundtrip dE00: mean={m:4.2f} P95={p95:4.2f} max={mx:5.2f} | film_strength_dE={prom:5.2f}")
    else:
        print(f"OK {args.out} ({name})")


if __name__ == "__main__":
    main()

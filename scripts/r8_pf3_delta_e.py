#!/usr/bin/env python3
"""CIEDE2000 (DeltaE00) benchmark for Canon EOS R8 1.5.0 83,036-byte
PROP_PC_FLAVOR1_PARAM (.BIN) film-simulation files.

Verified layout (measured on real Canon EOS R8 1.5.0 hardware):
  0x0000 u32  = 0x0001445C (83,036) total size
  0x0004 u16  = base picture-style id (0x81..0x85, 0x88; 0x86/0x87 need a LUT)
  0x0006      = 32-byte ASCII display name
  0x0028      = 4 x i32: sharpness, contrast, saturation, color tone
  0x0038      = 0xDEADBEEF 0xDEADBEEF sentinel
  0x0048 u16  = tone-curve offset (0x004C)
  0x004A u16  = LUT relative offset (0x00FC)  -> LUT header at 0x0148
  0x0148 u16  = has_3d_lut (1)
  0x014C      = 4 x 19,652-byte (4,913 x 32-bit) 17^3 YCC tables, each
                XOR-encrypted with Canon's 512/513-byte keystream:
                  T1 @0x014C seed 0x00B8ED
                  T2 @0x4E10 seed 0x033137
                  T3 @0x9AD4 seed 0x00B8ED
                  T4 @0xE798 seed 0x033137
  0x1345C     = 4,096-byte tail table, seed 0x00B8ED

Node bit-packing (verified against real VELVIA + T-Rex B&W dumps):
  bits [ 9: 0] = Cr  (10-bit signed, BT.601 style, 0 == neutral)
  bits [19:10] = Cb  (10-bit signed, 0 == neutral)
  bits [29:20] = Y   (10-bit unsigned, 0..1023)
  bits [31:30] = unused (always 0 in every measured Canon file)

Usage:
  r8_pf3_delta_e.py compare-bins <canon_ref.bin> <candidate.bin> [...]
  r8_pf3_delta_e.py info <file.bin>
"""
import argparse
import os
import struct
import sys

import numpy as np

ROM_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                        "qemu_model/flash/gang100.bin")

# ---------------------------------------------------------------- keystream ---
_K1 = _K2 = None


def load_keys(rom_path=ROM_PATH):
    global _K1, _K2
    if _K1 is None:
        with open(rom_path, "rb") as f:
            f.seek(0x013E184C)
            _K1 = np.frombuffer(f.read(512), np.uint8)
            f.seek(0x013E1A4C)
            _K2 = np.frombuffer(f.read(513), np.uint8)
    return _K1, _K2


def xor_crypt(buf, seed):
    """Canon's XOR keystream (same for encrypt and decrypt)."""
    k1, k2 = load_keys()
    n = len(buf)
    idx = np.arange(seed, seed + n, dtype=np.int64)
    key = k1[idx % 512] ^ k2[idx % 513] ^ 0x37
    return (np.frombuffer(buf, np.uint8) ^ key).tobytes()


# ------------------------------------------------------------------- decode ---
TABLE_SLOTS = (
    ("T1", 0x014C, 0x00B8ED),
    ("T2", 0x4E10, 0x033137),
    ("T3", 0x9AD4, 0x00B8ED),
    ("T4", 0xE798, 0x033137),
)
TABLE_LEN = 0x4CC4  # 19,652 bytes = 4,913 x 4 B
TAIL_OFF, TAIL_LEN, TAIL_SEED = 0x1345C, 0x1000, 0x00B8ED


def read_bin(path):
    data = open(path, "rb").read()
    if len(data) != 83036:
        raise SystemExit(f"{path}: expected 83,036 bytes, got {len(data)}")
    return data


def unpack_nodes(raw):
    """19,652-byte decrypted table -> (4913, 3) int32 array of (Y, Cb, Cr)."""
    w = np.frombuffer(raw, "<u4").astype(np.uint32)
    cr = (w & 0x3FF).astype(np.int32)
    cr = np.where(cr >= 512, cr - 1024, cr)
    cb = ((w >> 10) & 0x3FF).astype(np.int32)
    cb = np.where(cb >= 512, cb - 1024, cb)
    y = ((w >> 20) & 0x3FF).astype(np.int32)
    return np.stack([y, cb, cr], axis=1)


def load_tables(path):
    data = read_bin(path)
    out = {}
    for name, off, seed in TABLE_SLOTS:
        out[name] = unpack_nodes(xor_crypt(data[off:off + TABLE_LEN], seed))
    return out


def grid_axes():
    """R fastest, G middle, B slowest: idx = b*289 + g*17 + r."""
    r = np.tile(np.arange(17), 17 * 17)
    g = np.repeat(np.tile(np.arange(17), 17), 17)
    b = np.repeat(np.arange(17), 17 * 17)
    return r.astype(np.int32), g.astype(np.int32), b.astype(np.int32)


# ------------------------------------------------------------- color science ---
def ycc_to_rgb10(y, cb, cr):
    """BT.601 full-range inverse, 10-bit domain (Y 0..1023, Cb/Cr centred 0)."""
    r = y + 1.402 * cr
    g = y - 0.344136 * cb - 0.714136 * cr
    b = y + 1.772 * cb
    return np.clip(r, 0, 1023), np.clip(g, 0, 1023), np.clip(b, 0, 1023)


def srgb_to_linear(c):
    """c in 0..1 sRGB-encoded -> linear light."""
    c = np.asarray(c, dtype=np.float64)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def linear_to_lab(rgb_linear):
    """Linear sRGB -> CIE L*a*b* (D65, 2 deg)."""
    M = np.array([[0.4124564, 0.3575761, 0.1804375],
                  [0.2126729, 0.7151522, 0.0721750],
                  [0.0193339, 0.1191920, 0.9503041]])
    xyz = rgb_linear @ M.T
    wp = np.array([0.95047, 1.00000, 1.08883])

    def f(t):
        d = 6.0 / 29.0
        return np.where(t > d ** 3, np.cbrt(t), t / (3 * d * d) + 4.0 / 29.0)

    fx, fy, fz = f(xyz[:, 0] / wp[0]), f(xyz[:, 1] / wp[1]), f(xyz[:, 2] / wp[2])
    return np.stack([116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)], axis=1)


def ycc_to_lab(y, cb, cr):
    r, g, b = ycc_to_rgb10(y.astype(np.float64), cb.astype(np.float64),
                           cr.astype(np.float64))
    lin = srgb_to_linear(np.stack([r, g, b], axis=1) / 1023.0)
    return linear_to_lab(lin)


def ciede2000(lab1, lab2):
    """Vectorised CIEDE2000. Both inputs (N,3)."""
    L1, a1, b1 = lab1[:, 0], lab1[:, 1], lab1[:, 2]
    L2, a2, b2 = lab2[:, 0], lab2[:, 1], lab2[:, 2]

    C1 = np.hypot(a1, b1)
    C2 = np.hypot(a2, b2)
    Cbar = (C1 + C2) / 2.0
    Cbar7 = Cbar ** 7
    G = 0.5 * (1 - np.sqrt(Cbar7 / (Cbar7 + 25.0 ** 7)))
    a1p = (1 + G) * a1
    a2p = (1 + G) * a2
    C1p = np.hypot(a1p, b1)
    C2p = np.hypot(a2p, b2)
    h1p = np.degrees(np.arctan2(b1, a1p)) % 360.0
    h2p = np.degrees(np.arctan2(b2, a2p)) % 360.0

    dLp = L2 - L1
    dCp = C2p - C1p
    zero = (C1p * C2p) == 0
    dhp = h2p - h1p
    dhp = np.where(dhp > 180, dhp - 360, np.where(dhp < -180, dhp + 360, dhp))
    dhp = np.where(zero, 0.0, dhp)
    dHp = 2 * np.sqrt(C1p * C2p) * np.sin(np.radians(dhp) / 2.0)

    Lbp = (L1 + L2) / 2.0
    Cbp = (C1p + C2p) / 2.0
    hsum = h1p + h2p
    hbp = np.where(zero, hsum,
                   np.where(np.abs(h1p - h2p) > 180,
                            np.where(hsum < 360, (hsum + 360) / 2.0, (hsum - 360) / 2.0),
                            hsum / 2.0))

    T = (1 - 0.17 * np.cos(np.radians(hbp - 30))
         + 0.24 * np.cos(np.radians(2 * hbp))
         + 0.32 * np.cos(np.radians(3 * hbp + 6))
         - 0.20 * np.cos(np.radians(4 * hbp - 63)))
    dtheta = 30 * np.exp(-(((hbp - 275) / 25.0) ** 2))
    Cbp7 = Cbp ** 7
    RC = 2 * np.sqrt(Cbp7 / (Cbp7 + 25.0 ** 7))
    SL = 1 + (0.015 * (Lbp - 50) ** 2) / np.sqrt(20 + (Lbp - 50) ** 2)
    SC = 1 + 0.045 * Cbp
    SH = 1 + 0.015 * Cbp * T
    RT = -np.sin(np.radians(2 * dtheta)) * RC

    return np.sqrt((dLp / SL) ** 2 + (dCp / SC) ** 2 + (dHp / SH) ** 2
                   + RT * (dCp / SC) * (dHp / SH))


# ------------------------------------------------------------------- metrics ---
def summary(name, lab_a, lab_b, ycc_a, ycc_b):
    de = ciede2000(lab_a, lab_b)
    dL = np.abs(lab_b[:, 0] - lab_a[:, 0])
    C_a = np.hypot(lab_a[:, 1], lab_a[:, 2])
    C_b = np.hypot(lab_b[:, 1], lab_b[:, 2])
    dC = np.abs(C_b - C_a)
    print(f"  {name}: mean dE00={de.mean():6.2f}  P95={np.percentile(de,95):6.2f}"
          f"  max={de.max():6.2f}  |dL*|={dL.mean():5.2f}"
          f"  |dC*|={dC.mean():5.2f}"
          f"  chroma_ref={C_a.mean():5.1f} chroma_cand={C_b.mean():5.1f}")
    return de


def cmd_compare_bins(args):
    ref = args.ref
    ref_tables = load_tables(ref)
    print(f"reference : {ref}")
    for cand in args.candidates:
        cand_tables = load_tables(cand)
        print(f"candidate : {cand}")
        all_de = []
        for tname in ("T1", "T2", "T3", "T4"):
            a = ref_tables[tname]
            b = cand_tables[tname]
            la = ycc_to_lab(a[:, 0], a[:, 1], a[:, 2])
            lb = ycc_to_lab(b[:, 0], b[:, 1], b[:, 2])
            all_de.append(summary(tname, la, lb, a, b))
        de = np.concatenate(all_de)
        print(f"  ALL : mean dE00={de.mean():6.2f}  P95={np.percentile(de,95):6.2f}"
              f"  max={de.max():6.2f}")

        # raw byte-level diff per region
        da, db = read_bin(ref), read_bin(cand)
        regions = [("header 0x0000..0x004B", 0x0000, 0x004C),
                   ("tone/color 0x004C..0x0147", 0x004C, 0x0148),
                   ("lut header 0x0148..0x014B", 0x0148, 0x014C),
                   ("T1+T2 0x014C..0x9AD3", 0x014C, 0x9AD4),
                   ("T3+T4 0x9AD4..0x1345B", 0x9AD4, 0x1345C),
                   ("tail 0x1345C..", 0x1345C, 83036)]
        for label, s, e in regions:
            diff = sum(1 for x, y in zip(da[s:e], db[s:e]) if x != y)
            print(f"    {label:28s} differing bytes: {diff:6d} / {e - s}")


def cmd_info(args):
    data = read_bin(args.path)
    print(f"file        : {args.path}")
    print(f"size field  : 0x{struct.unpack_from('<I', data, 0)[0]:08X}")
    print(f"base style  : 0x{struct.unpack_from('<H', data, 4)[0]:04X}")
    print(f"name        : {data[6:38].split(b'\x00')[0]!r}")
    print(f"sliders     : {struct.unpack_from('<4i', data, 0x28)}")
    print(f"sentinel    : {data[0x38:0x40].hex()}")
    print(f"tc_off      : 0x{struct.unpack_from('<H', data, 0x48)[0]:04X}")
    print(f"lut_rel     : 0x{struct.unpack_from('<H', data, 0x4A)[0]:04X}")
    print(f"has_3d_lut  : {struct.unpack_from('<H', data, 0x148)[0]}")
    tables = load_tables(args.path)
    r, g, b = grid_axes()
    lum = 0.299 * r * 64 + 0.587 * g * 64 + 0.114 * b * 64
    for name in ("T1", "T2", "T3", "T4"):
        t = tables[name]
        print(f"  {name}: Y[{t[:,0].min()},{t[:,0].max()}] "
              f"mean|Y-lum|={np.abs(t[:,0]-lum).mean():6.1f} "
              f"Cb[{t[:,1].min()},{t[:,1].max()}] mean|Cb|={np.abs(t[:,1]).mean():6.1f} "
              f"Cr[{t[:,2].min()},{t[:,2].max()}] mean|Cr|={np.abs(t[:,2]).mean():6.1f}")


def main():
    ap = argparse.ArgumentParser(description="DeltaE00 benchmark for R8 83,036-byte .BIN files")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("compare-bins", help="compare candidate .BIN files against a reference")
    p.add_argument("ref")
    p.add_argument("candidates", nargs="+")
    p.set_defaults(func=cmd_compare_bins)

    p = sub.add_parser("info", help="dump decoded fields of one .BIN")
    p.add_argument("path")
    p.set_defaults(func=cmd_info)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()

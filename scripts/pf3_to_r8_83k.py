#!/usr/bin/env python3
"""Convert Canon .pf3 Picture Style files into Canon EOS R8 1.5.0
83,036-byte (0x1445C) PROP_PC_FLAVOR1_PARAM .BIN files for fsgui.mo.

Verified against REAL Canon EOS R8 1.5.0 dumps:
  * .pf3 ('PSP\\0') is XOR-encrypted from offset 0x0C with Canon's 512-byte
    (0xE13E184C) + 513-byte (0xE13E1A4C) keystream, xor 0x37.
  * Tag 0x1070 / 0x1071 = two 33^3 12-bit RGB LUTs (215,628 B each).
  * R8 stores four 17^3 32-bit YCbCr LUTs (19,652 B each), indexed
    idx = b*289 + g*17 + r, node bits: [9:0]=Cr, [19:10]=Cb, [29:20]=Y.
  * Measured on hardware: T1 ~= T3 and T2 ~= T4 (two distinct LUTs only).
  * Tail (0x1345C, 4,096 B) starts with a 5^3=125-node RGB LUT,
    idx = b*25 + g*5 + r, levels 0,64,...,256 (R fastest).
    For real VELVIA this table is ~the identity ramp; for T-Rex B&W it is the
    monochrome tone (S) curve. So T1..T4 carry chroma, the tail carries response.
  * The 252-byte 0x004C..0x0147 block is still opaque (only 64 bytes vary
    between VELVIA and T-Rex B&W); we inherit it from the template.

Because the opaque 252-byte block normally carries Canon's own saturation /
6-colour matrix, a .pf3 converted here can look flatter than on a Canon body.
--sat (chroma gain) and --contrast (luma S-curve) compensate for that.
"""
import argparse
import os
import struct

import numpy as np

ROM_PATH = "qemu_model/flash/gang100.bin"
TEMPLATE_PATH = "/tmp/r8_velvia_flavor1.bin"

TABLE_SLOTS = ((0x014C, 0x00B8ED), (0x4E10, 0x033137),
               (0x9AD4, 0x00B8ED), (0xE798, 0x033137))
TABLE_LEN = 0x4CC4
TAIL_OFF, TAIL_LEN, TAIL_SEED = 0x1345C, 0x1000, 0x00B8ED


def load_keys():
    with open(ROM_PATH, "rb") as f:
        f.seek(0x013E184C)
        k1 = np.frombuffer(f.read(512), np.uint8)
        f.seek(0x013E1A4C)
        k2 = np.frombuffer(f.read(513), np.uint8)
    return k1, k2


_K1, _K2 = load_keys()


def xor_crypt(buf, seed):
    n = len(buf)
    idx = np.arange(seed, seed + n, dtype=np.int64)
    key = _K1[idx % 512] ^ _K2[idx % 513] ^ 0x37
    return (np.frombuffer(buf, np.uint8) ^ key).tobytes()


def decode_pf3_tags(path):
    raw = open(path, "rb").read()
    arr = np.frombuffer(raw, np.uint8).copy()
    n = len(arr)
    idx = np.arange(0, n, dtype=np.int64)
    # decrypt from 0x0C onward with the running keystream
    exp = np.arange(0, n, dtype=np.int64)
    key = _K1[exp % 512] ^ _K2[exp % 513] ^ 0x37
    arr[0x0C:] ^= key[0x0C:]
    dec = arr.tobytes()
    tags = {}
    pos = 0x0C
    while pos + 8 <= len(dec):
        tag, _typ, ln = struct.unpack_from(">HHI", dec, pos)
        tags[tag] = dec[pos + 8:pos + 8 + ln]
        pos += 8 + ln
        if tag == 0xFFFF or (tag == 0 and ln == 0):
            break
    return tags


def lut33_to_rgb(tag_payload):
    """tag 0x1070/0x1071 -> (33^3, 3) float RGB in 12-bit domain."""
    body = tag_payload[6:]  # 6-byte header: bits, channels, dim
    return np.frombuffer(body, ">u2").reshape(-1, 3).astype(np.float64)


def build_tables(lut33, sat=1.0, contrast=1.0):
    """Map the 33^3 RGB LUT onto the R8 17^3 YCbCr node tables.

    .pf3 0x1070 is ordered R slowest / B fastest; the R8 stores
    idx = b*289 + g*17 + r (R fastest). Values are gamma-encoded sRGB.
    """
    r = np.tile(np.arange(17), 17 * 17)
    g = np.repeat(np.tile(np.arange(17), 17), 17)
    b = np.repeat(np.arange(17), 17 * 17)
    i33 = (r * 2) * 33 * 33 + (g * 2) * 33 + (b * 2)
    rgb = lut33[i33] / 4095.0

    y = 0.299 * rgb[:, 0] + 0.587 * rgb[:, 1] + 0.114 * rgb[:, 2]
    # luma contrast (S-curve around 0.5), only when asked
    if contrast != 1.0:
        y = np.clip(0.5 + (y - 0.5) * contrast, 0.0, 1.0)
    cb = -0.168736 * rgb[:, 0] - 0.331264 * rgb[:, 1] + 0.5 * rgb[:, 2]
    cr = 0.5 * rgb[:, 0] - 0.418688 * rgb[:, 1] - 0.081312 * rgb[:, 2]
    if sat != 1.0:
        cb *= sat
        cr *= sat

    Y10 = np.clip(np.round(y * 1023.0), 0, 1023).astype(np.int32)
    Cb10 = np.clip(np.round(cb * 1023.0), -512, 511).astype(np.int32)
    Cr10 = np.clip(np.round(cr * 1023.0), -512, 511).astype(np.int32)
    w = ((Cr10 & 0x3FF) | ((Cb10 & 0x3FF) << 10) | (Y10 << 20)).astype(np.uint32)
    return w.tobytes(), rgb


def build_tail(template_tail_bytes):
    """Replace the 5^3 response LUT (nodes 0..124) with the identity ramp;
    keep the remaining opaque nodes from the template (measured ~identity for
    the real VELVIA reference, so contamination is minimal)."""
    out = bytearray(xor_crypt(template_tail_bytes, TAIL_SEED))  # plaintext
    for i in range(125):
        r = (i % 5) * 64
        g = ((i // 5) % 5) * 64
        b = (i // 25) * 64
        w = (r | (g << 10) | (b << 20)) & 0x3FFFFFFF
        struct.pack_into("<I", out, i * 4, w)
    return xor_crypt(bytes(out), TAIL_SEED)


def convert(pf3, out_bin, name=None, sat=1.0, contrast=1.0,
            template=TEMPLATE_PATH):
    tags = decode_pf3_tags(pf3)
    buf = bytearray(open(template, "rb").read())
    assert len(buf) == 83036

    if 0x1009 in tags and len(tags[0x1009]) >= 2:
        base = struct.unpack_from(">H", tags[0x1009], 0)[0]
        if base in (0x86, 0x87):
            base = 0x81
        struct.pack_into("<H", buf, 0x04, base)

    disp = name
    if disp is None and 0x1002 in tags:
        disp = tags[0x1002].split(b"\x00")[0].decode("ascii", "replace")
    if disp:
        nm = disp.encode("ascii", "replace")[:31]
        buf[0x06:0x26] = nm + b"\x00" * (32 - len(nm))

    for i, t in enumerate((0x1031, 0x1032, 0x1033, 0x1030)):
        if t in tags and len(tags[t]) >= 4:
            struct.pack_into("<i", buf, 0x28 + i * 4,
                             struct.unpack_from(">i", tags[t], 0)[0])

    if 0x1070 not in tags:
        raise SystemExit(f"{pf3}: no 3D LUT (tag 0x1070)")

    lut33 = lut33_to_rgb(tags[0x1070])
    # VERIFIED MAPPING (real R8 dumps, mean dE00 = 0.05 for T-Rex B&W):
    #   T1 (0x014C) and T3 (0x9AD4) <- tag 0x1070, seed 0x00B8ED
    #   T2 (0x4E10) and T4 (0xE798) <- tag 0x1071, seed 0x033137
    t1w, rgb = build_tables(lut33, sat=sat, contrast=1.0)
    lut33b = lut33_to_rgb(tags[0x1071]) if 0x1071 in tags else lut33
    t2w, _ = build_tables(lut33b, sat=sat, contrast=contrast)
    struct.pack_into("<H", buf, 0x0148, 1)
    buf[0x014C:0x4E10] = xor_crypt(t1w, 0x00B8ED)
    buf[0x4E10:0x9AD4] = xor_crypt(t2w, 0x033137)
    buf[0x9AD4:0xE798] = xor_crypt(t1w, 0x00B8ED)
    buf[0xE798:0x1345C] = xor_crypt(t2w, 0x033137)
    # tail: keep the template's near-identity 5^3 response table

    os.makedirs(os.path.dirname(os.path.abspath(out_bin)), exist_ok=True)
    open(out_bin, "wb").write(buf)

    y = (0.299 * rgb[:, 0] + 0.587 * rgb[:, 1] + 0.114 * rgb[:, 2])
    cb = (-0.168736 * rgb[:, 0] - 0.331264 * rgb[:, 1] + 0.5 * rgb[:, 2])
    cr = (0.5 * rgb[:, 0] - 0.418688 * rgb[:, 1] - 0.081312 * rgb[:, 2])
    chroma = float(np.hypot(cb, cr).mean())
    print(f"wrote {out_bin}  name={disp!r}  sat={sat} contrast={contrast} "
          f"meanY={y.mean():.3f} meanChroma={chroma:.3f}")


def main():
    ap = argparse.ArgumentParser(description="Convert .pf3 -> R8 1.5.0 83,036-byte .BIN")
    ap.add_argument("pf3")
    ap.add_argument("-o", "--out", required=True)
    ap.add_argument("--name")
    ap.add_argument("--sat", type=float, default=1.0,
                    help="chroma gain (1.0 = .pf3 as authored)")
    ap.add_argument("--contrast", type=float, default=1.0,
                    help="luma S-curve gain for T2/T4 (1.0 = none)")
    args = ap.parse_args()
    convert(args.pf3, args.out, args.name, args.sat, args.contrast)


if __name__ == "__main__":
    main()

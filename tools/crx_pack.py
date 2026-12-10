#!/usr/bin/env python3
"""
crx_pack.py — pack per-frame CRX (Canon Cinema RAW Light / C-RAW) bitstreams into an
MLV container, and dump such files back.

This is the PC-side half of step 3 of analysis/R8_CRAW_VIDEO_PLAN.md: once the R8
CRaw encoder output for one frame is available (step 2), this tool writes it to a
standard Magic Lantern Video file so the existing MLV tooling (mlv_dump, mlvfs,
mlv_app) can at least enumerate the frames.

Format notes (from mlv.h, MLV v2.0):
  hdr      = blockType[4] + u32 blockSize + u64 timestamp      (16 bytes)
  file hdr = hdr + versionString[8] + u64 fileGuid + u16 fileNum + u16 fileCount
             + u32 fileFlags + u16 videoClass + u16 audioClass
             + u32 videoFrameCount + u32 audioFrameCount
             + u32 sourceFpsNom + u32 sourceFpsDenom
  VIDF     = hdr + u32 frameNumber + u16 cropPosX + u16 cropPosY
             + u16 panPosX + u16 panPosY + u32 frameSpace [+ data]

CRX extension (documented here, not in upstream MLV):
  videoClass = MLV_VIDEO_CLASS_RAW (1) | MLV_VIDEO_CLASS_FLAG_CRX (0x1000)
                  (the EOS R fork's crx2mlv.py uses 0x1000; older ML code used 0x10,
                   so 0x10 is still accepted when reading)
  Each VIDF frameData is one self-contained CRX unit:
      [0x80-byte MainHeader][0x600-byte SubHeader][tile payload...]
  i.e. exactly the two headers the ROM builders produce
  (analysis/R8_CRAW_RE_MAP.md sections 15 and 17), followed by the hardware
  bitstream. A CRX-aware consumer skips the two headers when decoding; a plain
  MLV consumer just sees opaque RAW class frames, which is the safe default.

Usage:
  crx_pack.py pack  OUT.MLV --width 3840 --height 2560 --fps 25 --bit-depth 10 \
                    [--class-raw] frame0.crx frame1.crx ...
  crx_pack.py dump  IN.MLV
  crx_pack.py selftest
"""

import argparse
import os
import struct
import sys

MLV_VIDEO_CLASS_RAW = 0x01
MLV_VIDEO_CLASS_YUV = 0x02
MLV_VIDEO_CLASS_JPEG = 0x03
MLV_VIDEO_CLASS_H264 = 0x04
# CRX extension flag (0x20/0x40/0x80 are already taken by LJ92/DELTA/LZMA)
MLV_VIDEO_CLASS_FLAG_CRX = 0x1000       # written by this tool / crx2mlv.py
MLV_VIDEO_CLASS_FLAG_CRX_LEGACY = 0x10  # accepted when reading old files
MLV_VIDEO_CLASS_FLAG_CRX_ANY = MLV_VIDEO_CLASS_FLAG_CRX | MLV_VIDEO_CLASS_FLAG_CRX_LEGACY

CRX_MAIN_HDR = 0x80
CRX_SUB_HDR = 0x600

VIDF_HDR_SIZE = 16 + 4 + 2 + 2 + 2 + 2 + 4  # 32 bytes


def _hdr(block_type, block_size, timestamp):
    assert len(block_type) == 4
    return struct.pack("<4sIQ", block_type.encode("ascii"), block_size, timestamp)


def write_mlv(path, frames, width, height, fps_num, fps_den, bit_depth,
              video_class=MLV_VIDEO_CLASS_RAW | MLV_VIDEO_CLASS_FLAG_CRX):
    """frames: list of bytes, one CRX unit per frame."""
    n = len(frames)
    file_hdr_size = 16 + 8 + 8 + 2 + 2 + 4 + 2 + 2 + 4 + 4 + 4 + 4
    with open(path, "wb") as f:
        # --- MLVI file header ---
        body = struct.pack("<8sQHHIHHIIII",
                           b"v2.0\0\0\0\0",          # versionString[8]
                           0x4352583030313031,       # fileGuid (arbitrary, marks CRX packers)
                           0, 1,                     # fileNum, fileCount
                           0,                        # fileFlags
                           video_class, 0,           # videoClass, audioClass
                           n, 0,                     # videoFrameCount, audioFrameCount
                           fps_num, fps_den)         # sourceFpsNom, sourceFpsDenom
        f.write(_hdr("MLVI", file_hdr_size, 0))
        f.write(body)

        # --- one VIDF block per CRX unit ---
        ts = 0
        for i, payload in enumerate(frames):
            space = 0
            block_size = VIDF_HDR_SIZE + space + len(payload)
            f.write(_hdr("VIDF", block_size, ts))
            f.write(struct.pack("<IHHHHI", i, 0, 0, 0, 0, space))
            f.write(payload)
            ts += max(1, (1000000 * fps_den) // max(1, fps_num))

    return {
        "path": path,
        "frames": n,
        "width": width,
        "height": height,
        "bit_depth": bit_depth,
        "video_class": video_class,
        "bytes": os.path.getsize(path),
    }


def dump_mlv(path):
    out = {"path": path, "frames": [], "header": None}
    with open(path, "rb") as f:
        data = f.read()
    off = 0
    while off + 16 <= len(data):
        btype = data[off:off + 4].decode("latin1")
        block_size, ts = struct.unpack_from("<IQ", data, off + 4)
        if block_size < 16 or off + block_size > len(data):
            out["trailing_bad_block"] = {"type": btype, "offset": off, "size": block_size}
            break
        if btype == "MLVI" and out["header"] is None:
            (version, guid, fnum, fcount, fflags, vclass, aclass,
             vframes, aframes, fnom, fden) = struct.unpack_from(
                "<8sQHHIHHIIII", data, off + 16)
            out["header"] = {
                "version": version.rstrip(b"\0").decode("latin1"),
                "file_guid": guid,
                "file_num": fnum, "file_count": fcount, "file_flags": fflags,
                "video_class": vclass, "audio_class": aclass,
                "is_crx": bool(vclass & MLV_VIDEO_CLASS_FLAG_CRX_ANY),
                "video_frame_count": vframes, "audio_frame_count": aframes,
                "fps": (fnom, fden),
            }
        elif btype == "VIDF":
            frame_number, crop_x, crop_y, pan_x, pan_y, space = struct.unpack_from(
                "<IHHHHI", data, off + 16)
            payload_off = off + VIDF_HDR_SIZE + space
            payload_len = block_size - VIDF_HDR_SIZE - space
            payload = data[payload_off:payload_off + payload_len]
            entry = {
                "frame": frame_number,
                "timestamp": ts,
                "block_size": block_size,
                "payload_bytes": payload_len,
            }
            if len(payload) >= 8:
                entry["crx_magic"] = payload[:8].hex()
                # CRX unit begins with the 0x80 main header; expose a couple of
                # plausible geometry words so a bad pack is obvious immediately.
                if len(payload) >= CRX_MAIN_HDR + CRX_SUB_HDR:
                    entry["has_two_headers"] = True
            out["frames"].append(entry)
        else:
            out.setdefault("other_blocks", []).append({"type": btype, "size": block_size})
        off += block_size
    return out


CARD_CLASSES = [
    ("UHS-I 45 MB/s", 45.0),
    ("UHS-II V60 60 MB/s", 60.0),
    ("UHS-II V90 90 MB/s", 90.0),
    ("UHS-II V90 250 MB/s", 250.0),
]


def mlv_stats(path, width, height, bit_depth):
    """Compression/bandwidth report for a packed CRX MLV.

    Answers the three questions of analysis/R8_CRAW_VIDEO_PLAN.md section 6.3:
    real per-frame compressed size, real compression ratio, and whether the
    resulting stream fits a given SD write speed at the file's fps.
    """
    d = dump_mlv(path)
    if not d["frames"]:
        raise SystemExit(f"{path}: no VIDF frames")
    raw_bytes = (width * height * bit_depth + 7) // 8
    sizes = [f["payload_bytes"] for f in d["frames"]]
    total = sum(sizes)
    fps = d["header"]["fps"][0] / max(1, d["header"]["fps"][1])
    mean = total / len(sizes)
    mb = 1024.0 * 1024.0
    stream_mb_s = mean * fps / mb
    rep = {
        "path": path,
        "frames": len(sizes),
        "geometry": f"{width}x{height} @{bit_depth} bit",
        "raw_frame_bytes": raw_bytes,
        "raw_frame_MB": round(raw_bytes / mb, 3),
        "payload_min": min(sizes),
        "payload_max": max(sizes),
        "payload_mean_bytes": round(mean, 1),
        "payload_mean_MB": round(mean / mb, 3),
        "compression_ratio": round(raw_bytes / mean, 2) if mean else 0,
        "fps": round(fps, 3),
        "stream_MB_s": round(stream_mb_s, 2),
        "fits": {name: (stream_mb_s <= limit) for name, limit in CARD_CLASSES},
        "crx_flag": bool(d["header"]["is_crx"]),
    }
    return rep


def _synthetic_crx_frame(idx, width, height, bit_depth):
    """A fake but structurally correct CRX unit: 0x80 main + 0x600 sub + payload.

    Field placement follows analysis/R8_CRAW_RE_MAP.md section 15:
      main header 0x80:  +0x00 W, +0x02 H, +0x04 TileW, +0x06 TileH,
                         +0x38 = 9, +0x3A = 0x10, +0x3C = 9, +0x3E = 0x80
      sub header 0x600:  +0x1C8 = 2, +0x1CC imageW, +0x1CE imageH
    """
    main = bytearray(CRX_MAIN_HDR)
    struct.pack_into("<HHHH", main, 0x00, width & 0xFFFF, height & 0xFFFF, 64, 64)
    struct.pack_into("<HHHH", main, 0x38, 9, 0x10, 9, 0x80)
    main[8] = bit_depth & 0xFF

    sub = bytearray(CRX_SUB_HDR)
    struct.pack_into("<H", sub, 0x1C8, 2)
    struct.pack_into("<I", sub, 0x1CC, width)
    struct.pack_into("<I", sub, 0x1CE & ~1, height)  # 0x1CE is odd; write the pair
    for i in range(0x20):
        sub[0x100 + i] = (idx + i) & 0xFF

    payload = bytes(((idx * 37 + i) & 0xFF) for i in range(4096))
    return bytes(main) + bytes(sub) + payload


def selftest():
    import tempfile
    ok = True

    # Struct sizes must match mlv.h exactly (packed, little endian).
    sizes = [
        ("mlv_hdr_t", len(_hdr("TEST", 0, 0)), 16),
        ("mlv_file_hdr_t body", 8 + 8 + 2 + 2 + 4 + 2 + 2 + 4 + 4 + 4 + 4, 44),
        ("file header total", 16 + 8 + 8 + 2 + 2 + 4 + 2 + 2 + 4 + 4 + 4 + 4, 60),
        ("mlv_vidf_hdr_t", VIDF_HDR_SIZE, 32),
    ]
    for name, got, want in sizes:
        cond = got == want
        print(f"  [{'PASS' if cond else 'FAIL'}] struct size {name} = {got} (want {want})")
        ok = ok and cond
    frames = [_synthetic_crx_frame(i, 3840, 2560, 10) for i in range(5)]
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "t.MLV")
        info = write_mlv(p, frames, 3840, 2560, 25, 1, 10)
        d = dump_mlv(p)
        h = d["header"]
        print("pack:", info)
        print("hdr :", h)
        exp_frame0 = len(frames[0])
        checks = [
            ("frame count", len(d["frames"]) == 5),
            ("video class RAW", h["video_class"] & 0xF == MLV_VIDEO_CLASS_RAW),
            ("CRX flag set", h["is_crx"]),
            ("fps 25/1", h["fps"] == (25, 1)),
            ("frame0 payload size", d["frames"][0]["payload_bytes"] == exp_frame0),
            ("frame0 has two headers", d["frames"][0].get("has_two_headers") is True),
            ("header frame count", h["video_frame_count"] == 5),
        ]
        for name, cond in checks:
            print(f"  [{'PASS' if cond else 'FAIL'}] {name}")
            ok = ok and cond

        st = mlv_stats(p, 3840, 2560, 14)
        stats_checks = [
            ("stats frames", st["frames"] == 5),
            ("stats raw frame", st["raw_frame_bytes"] == (3840 * 2560 * 14 + 7) // 8),
            ("stats crx flag", st["crx_flag"] is True),
            ("stats ratio > 1", st["compression_ratio"] > 1),
            ("stats fps", st["fps"] == 25.0),
        ]
        for name, cond in stats_checks:
            print(f"  [{'PASS' if cond else 'FAIL'}] {name}")
            ok = ok and cond
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("pack")
    p.add_argument("out")
    p.add_argument("frames", nargs="+")
    p.add_argument("--width", type=int, default=3840)
    p.add_argument("--height", type=int, default=2560)
    p.add_argument("--fps", type=int, default=25, help="fps numerator")
    p.add_argument("--fps-den", type=int, default=1)
    p.add_argument("--bit-depth", type=int, default=10)
    p.add_argument("--class-raw", action="store_true",
                   help="do NOT set the CRX flag (plain RAW class)")

    d = sub.add_parser("dump")
    d.add_argument("inp")

    s = sub.add_parser("stats", help="compression + bandwidth report for a CRX MLV")
    s.add_argument("inp")
    s.add_argument("--width", type=int, required=True)
    s.add_argument("--height", type=int, required=True)
    s.add_argument("--bit-depth", type=int, default=14)

    sub.add_parser("selftest")

    a = ap.parse_args(argv)
    if a.cmd == "selftest":
        return selftest()
    if a.cmd == "pack":
        vclass = MLV_VIDEO_CLASS_RAW
        if not a.class_raw:
            vclass |= MLV_VIDEO_CLASS_FLAG_CRX
        frames = []
        for fp in a.frames:
            with open(fp, "rb") as f:
                frames.append(f.read())
        info = write_mlv(a.out, frames, a.width, a.height, a.fps, a.fps_den,
                         a.bit_depth, vclass)
        print(info)
        return 0
    if a.cmd == "dump":
        import json
        print(json.dumps(dump_mlv(a.inp), indent=2))
        return 0
    if a.cmd == "stats":
        import json
        print(json.dumps(mlv_stats(a.inp, a.width, a.height, a.bit_depth), indent=2))
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

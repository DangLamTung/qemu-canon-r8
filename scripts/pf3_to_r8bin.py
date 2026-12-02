#!/usr/bin/env python3
"""Canon Picture Style (.pf3) -> R8 1.5.0 PROP_PC_FLAVOR1_PARAM (.BIN) tool.

Background (proven from gang100.bin, see analysis/R8_NATIVE_XPAN_RESEARCH.md and
analysis/PF3_FILM_PLAN.md):

  PTP_SetPictureStylePCFlavorParam @ 0xE048E41E builds a 20-byte message
  { 0x04010000 + 2*(slot-1), buf+4, slot, buf+8, len-8 } and posts it, i.e. the
  blob handed to PROP_PC_FLAVOR1_PARAM is the .pf3 payload WITHOUT its first 8
  bytes. The exact required `len` for R8 1.5.0 was never provable statically
  (the ROM tables carry no size field), so it must be measured on real hardware
  by dumping User Def 1 to ML/LOGS/FLAVOR1.BIN and comparing with the source
  .pf3.

This tool therefore does not guess: it *measures* the relationship for you.

Modes:
  inspect <file.pf3>              decode header/strings/sha256 of a .pf3
  diff    <file.pf3> <FLAVOR1.BIN>
                                  find how FLAVOR1.BIN relates to the .pf3
                                  (prefix bytes skipped, suffix, match %)
  convert <file.pf3> -o OUT.BIN [--strip N]
                                  write the payload to drop into ML/FILM/
  self-test                       offline tests, prints ALL PASS

Exit codes: 0 ok, 1 runtime error, 2 usage error, 3 verification failed.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import tempfile

MAGIC_CANDIDATES = (b"CANON", b"PF3", b"pf3", b"PST", b"ML")
MIN_STRING = 4


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def printable_strings(data: bytes, minlen: int = MIN_STRING, limit: int = 24):
    """Yield (offset, text) for printable ASCII runs."""
    out = []
    i = 0
    n = len(data)
    while i < n and len(out) < limit:
        if 32 <= data[i] < 127:
            j = i
            while j < n and 32 <= data[j] < 127:
                j += 1
            if j - i >= minlen:
                out.append((i, data[i:j].decode("ascii", "replace")))
            i = j
        else:
            i += 1
    return out


def hexdump(data: bytes, offset: int = 0, length: int = 64) -> str:
    chunk = data[offset:offset + length]
    lines = []
    for row in range(0, len(chunk), 16):
        piece = chunk[row:row + 16]
        hexpart = " ".join(f"{b:02x}" for b in piece)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in piece)
        lines.append(f"  {offset + row:08x}  {hexpart:<47}  {asc}")
    return "\n".join(lines)


def describe(name: str, data: bytes) -> dict:
    info = {
        "name": name,
        "size": len(data),
        "sha256": sha256(data),
        "head": data[:16].hex(),
        "strings": printable_strings(data),
    }
    magics = []
    for m in MAGIC_CANDIDATES:
        idx = data.find(m)
        if idx >= 0:
            magics.append((m.decode(), idx))
    info["magics"] = magics
    return info


def cmd_inspect(path: str) -> int:
    data = open(path, "rb").read()
    info = describe(os.path.basename(path), data)
    print(f"file      : {info['name']}")
    print(f"size      : {info['size']} bytes ({info['size']:#x})")
    print(f"sha256    : {info['sha256']}")
    print(f"first 16  : {info['head']}")
    if info["magics"]:
        print("magic     : " + ", ".join(f"{m}@{o:#x}" for m, o in info["magics"]))
    else:
        print("magic     : (none of CANON/PF3/PST/ML found)")
    print("hexdump (first 64 bytes):")
    print(hexdump(data, 0, 64))
    print(f"strings (>= {MIN_STRING} chars, first {len(info['strings'])}):")
    for off, text in info["strings"]:
        print(f"  {off:#06x}  {text!r}")
    return 0


def find_alignment(pf3: bytes, blob: bytes, probe: int = 64) -> dict:
    """Find where blob sits inside pf3 (or pf3 inside blob).

    Returns dict with best match: 'kind' in {exact, prefix, suffix, both, none},
    'offset' (bytes of pf3 skipped), 'blob_len', 'ratio'.
    """
    res = {"kind": "none", "offset": 0, "length": 0, "ratio": 0.0}

    if pf3 == blob:
        return {"kind": "exact", "offset": 0, "length": len(blob), "ratio": 1.0}

    probe = min(probe, len(pf3), len(blob))
    if probe <= 0:
        return res

    needle = pf3[:probe]
    idx = blob.find(needle)
    if idx >= 0:
        # pf3 starts at idx inside blob -> blob has idx bytes of prefix
        usable = min(len(pf3), len(blob) - idx)
        same = sum(1 for a, b in zip(pf3[:usable], blob[idx:idx + usable]) if a == b)
        return {
            "kind": "prefix" if idx else "exact",
            "offset": 0,
            "blob_prefix": idx,
            "length": usable,
            "ratio": same / usable if usable else 0.0,
        }

    # pf3 has extra bytes at the front: search blob head inside pf3
    probe2 = min(probe, len(blob))
    needle2 = blob[:probe2]
    idx2 = pf3.find(needle2)
    if idx2 >= 0:
        usable = min(len(blob), len(pf3) - idx2)
        same = sum(1 for a, b in zip(blob[:usable], pf3[idx2:idx2 + usable]) if a == b)
        return {
            "kind": "suffix" if idx2 else "exact",
            "offset": idx2,
            "blob_prefix": 0,
            "length": usable,
            "ratio": same / usable if usable else 0.0,
        }

    return res


def cmd_diff(pf3_path: str, blob_path: str) -> int:
    pf3 = open(pf3_path, "rb").read()
    blob = open(blob_path, "rb").read()
    print(f"pf3        : {pf3_path}  ({len(pf3)} bytes, sha256 {sha256(pf3)[:16]}...)")
    print(f"FLAVOR1.BIN: {blob_path}  ({len(blob)} bytes, sha256 {sha256(blob)[:16]}...)")

    al = find_alignment(pf3, blob)
    if al["kind"] == "none":
        print("result     : NO ALIGNMENT FOUND")
        print("             The dump does not contain the .pf3 bytes verbatim; the")
        print("             camera re-encodes the blob. Do not guess field offsets.")
        return 3

    print(f"result     : kind={al['kind']}")
    print(f"  pf3 bytes skipped   : {al.get('offset', 0)}")
    print(f"  blob prefix bytes   : {al.get('blob_prefix', 0)}")
    print(f"  compared length     : {al['length']}")
    print(f"  byte match ratio    : {al['ratio'] * 100:.2f}%")
    if al["length"] < len(pf3):
        print(f"  pf3 suffix not used : {len(pf3) - al['length']} bytes")
    if al["ratio"] >= 0.999:
        print("  => VERBATIM MATCH: payload = pf3[%d:] (len %d)"
              % (al.get("offset", 0), len(pf3) - al.get("offset", 0)))
    else:
        print("  => PARTIAL: camera modified bytes; needs field-level analysis.")
        return 3
    return 0


def cmd_convert(pf3_path: str, out_path: str, strip: int) -> int:
    pf3 = open(pf3_path, "rb").read()
    if strip < 0 or strip > len(pf3):
        print(f"error: --strip {strip} out of range (file has {len(pf3)} bytes)",
              file=sys.stderr)
        return 2
    payload = pf3[strip:]
    with open(out_path, "wb") as f:
        f.write(payload)
    print(f"wrote {out_path}: {len(payload)} bytes "
          f"(from {pf3_path}, stripped {strip})")
    print(f"  sha256: {sha256(payload)}")
    if strip == 0:
        print("  NOTE: strip=0 assumed. Run `diff` against a real FLAVOR1.BIN dump")
        print("        from the R8 to confirm the exact strip value before flashing.")
    return 0


def _fixture_pf3() -> bytes:
    """Synthetic .pf3-like blob: header + ascii name + payload."""
    head = b"CANON" + b"\x00\x00\x00\x03" + struct.pack("<I", 0)
    name = b"VISION3 250D" + b"\x00" * 20
    body = bytes((i * 7 + 3) & 0xFF for i in range(300))
    return head + name + body


def cmd_self_test() -> int:
    tmp = tempfile.mkdtemp(prefix="pf3test_")
    pf3 = _fixture_pf3()
    pf3_path = os.path.join(tmp, "fixture.pf3")

    with open(pf3_path, "wb") as f:
        f.write(pf3)

    checks = 0
    failed = 0

    def check(cond, label):
        nonlocal checks, failed
        checks += 1
        if cond:
            print(f"PASS {label}")
        else:
            failed += 1
            print(f"FAIL {label}")

    # inspect
    info = describe("fixture.pf3", pf3)
    check(info["size"] == len(pf3), "inspect size")
    check(any(t == "CANON" for _, t in info["strings"]), "inspect finds CANON magic")
    check(any(t == "VISION3 250D" for _, t in info["strings"]), "inspect finds style name")
    check(info["sha256"] == sha256(pf3), "inspect sha256 stable")

    # diff: blob = pf3[8:] + suffix
    blob1 = pf3[8:] + b"TAIL"
    r1 = find_alignment(pf3, blob1)
    check(r1["kind"] == "suffix" and r1["offset"] == 8, "diff detects 8-byte strip")
    check(r1["ratio"] >= 0.999, "diff verbatim ratio")

    # diff: blob = 4-byte prefix + pf3
    blob2 = b"PRFX" + pf3
    r2 = find_alignment(pf3, blob2)
    check(r2["kind"] == "prefix" and r2["blob_prefix"] == 4, "diff detects 4-byte blob prefix")

    # diff: unrelated
    r3 = find_alignment(pf3, bytes(range(256)) * 2)
    check(r3["kind"] == "none", "diff rejects unrelated data")

    # convert
    out = os.path.join(tmp, "out.BIN")
    rc = cmd_convert(pf3_path, out, 8)
    check(rc == 0, "convert returns 0")
    got = open(out, "rb").read()
    check(got == pf3[8:], "convert strips exactly 8 bytes")
    check(len(got) == len(pf3) - 8, "convert length matches")

    # convert strip out of range
    rc = cmd_convert(pf3_path, out, len(pf3) + 1)
    check(rc == 2, "convert rejects out-of-range strip")

    # inspect on real file path
    rc = cmd_inspect(pf3_path)
    check(rc == 0, "inspect CLI returns 0")

    print(f"\n{checks} checks, {failed} failed")
    if failed:
        print("FAILED")
        return 3
    print("ALL PASS")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description="Canon .pf3 <-> R8 1.5.0 PROP_PC_FLAVOR1_PARAM payload tool")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("inspect", help="decode a .pf3 file")
    p.add_argument("pf3")

    p = sub.add_parser("diff", help="compare .pf3 with a FLAVOR1.BIN dump")
    p.add_argument("pf3")
    p.add_argument("blob")

    p = sub.add_parser("convert", help="produce the .BIN payload")
    p.add_argument("pf3")
    p.add_argument("-o", "--out", required=True)
    p.add_argument("--strip", type=int, default=0,
                   help="bytes to drop from the front (default 0; confirm with diff)")

    sub.add_parser("self-test", help="offline tests")

    args = ap.parse_args(argv)

    if args.cmd == "inspect":
        return cmd_inspect(args.pf3)
    if args.cmd == "diff":
        return cmd_diff(args.pf3, args.blob)
    if args.cmd == "convert":
        return cmd_convert(args.pf3, args.out, args.strip)
    if args.cmd == "self-test":
        return cmd_self_test()
    return 2


if __name__ == "__main__":
    sys.exit(main())

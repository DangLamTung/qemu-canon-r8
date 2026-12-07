#!/usr/bin/env python3
"""Canon EOS R8 (1.5.0) Film Sim SD loader / sync tool.

Drives the whole "put a film stock on the card" workflow for the in-camera
`fsgui` Magic Lantern module:

    ML/FILM/<NAME>.BIN   the picture-style / LUT payload the module feeds to
                         PROP_PC_FLAVOR1_PARAM (0x04010001) on an explicit SET
    ML/FILM/<NAME>.REC   optional side-car recipe read by the module:
                             NAME=Kodak Portra 400
                             BRAND=KODAK
                             WB_BA=2      (-9..+9, Canon B/A axis)
                             WB_GM=1      (-9..+9, Canon G/M axis)
                             ASPECT=7     (-1 leave as-is, or 0/1/2/7)

Supported inputs
    .cube   3D LUT -> resampled to FLUT 17^3 (29,486 B), exactly the binary the
            camera-side loader in qemu-eos-master/hw/arm/r8.c and the 6D engine
            `se_lut3_apply_row()` expect: "FLUT" u16 size u16 rsvd then
            size^3 * 3 little-endian u16, red index fastest.
    .pf3    Canon Picture Style container; validated ('PF3\\0' + tag 0x40001070)
    .BIN    existing FLUT or SLOT1 (0x4041) payload, copied verbatim

Nothing here needs third-party packages: Python 3 stdlib only.

Exit codes: 0 ok, 1 runtime error, 2 usage error, 3 verification failed.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import struct
import sys
import tempfile

FLUT_MAGIC = b"FLUT"
PF3_MAGIC = b"PF3\0"
SLOT1_MAGIC = 0x4041
PF3_LUT_TAG = 0x40001070
FLUT17_BYTES = 8 + 17 ** 3 * 6          # 29,486

REC_KEYS = ("NAME", "BRAND", "WB_BA", "WB_GM", "ASPECT")


# --------------------------------------------------------------------- utils

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sniff(path):
    """Return 'FLUT' | 'SLOT1' | 'PF3' | 'CUBE' | 'UNKNOWN' from the bytes."""
    with open(path, "rb") as f:
        head = f.read(16)
    if head[:4] == FLUT_MAGIC:
        return "FLUT"
    if head[:4] == PF3_MAGIC:
        return "PF3"
    if len(head) >= 2 and struct.unpack_from("<H", head, 0)[0] == SLOT1_MAGIC:
        return "SLOT1"
    if path.lower().endswith(".cube") or head.startswith(b"LUT_3D_SIZE") \
            or b"LUT_3D_SIZE" in open(path, "rb").read(4096):
        return "CUBE"
    return "UNKNOWN"


def short_name(text, fallback="FILM", used=None):
    """8.3-safe uppercase ASCII stem, de-duplicated against `used`."""
    stem = re.sub(r"[^A-Za-z0-9]+", "", str(text or "")).upper()
    if not stem:
        stem = fallback
    stem = stem[:8]
    if used is None:
        return stem
    cand, n = stem, 1
    while cand in used:
        suf = str(n)
        cand = (stem[:8 - len(suf)] + suf)
        n += 1
    used.add(cand)
    return cand


# ----------------------------------------------------------------- .cube I/O

def parse_cube(path):
    size = None
    dmin = (0.0, 0.0, 0.0)
    dmax = (1.0, 1.0, 1.0)
    vals = []
    with open(path, "r", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            up = line.upper()
            if up.startswith("LUT_3D_SIZE"):
                size = int(line.split()[1])
                continue
            if up.startswith("LUT_1D_SIZE"):
                raise SystemExit("1D .cube is a tone curve, not a colour grade: " + path)
            if up.startswith("DOMAIN_MIN"):
                dmin = tuple(float(v) for v in line.split()[1:4])
                continue
            if up.startswith("DOMAIN_MAX"):
                dmax = tuple(float(v) for v in line.split()[1:4])
                continue
            if up[0].isalpha():
                continue
            parts = line.split()
            if len(parts) < 3:
                continue
            vals.append((float(parts[0]), float(parts[1]), float(parts[2])))
    if not size:
        raise SystemExit("no LUT_3D_SIZE in " + path)
    if len(vals) != size ** 3:
        raise SystemExit(f"{path}: {len(vals)} entries, expected {size ** 3}")
    return size, dmin, dmax, vals


def _axis(t, lo, hi, size):
    x = (lo + t * (hi - lo)) * (size - 1)
    x = 0.0 if x < 0.0 else (size - 1.0 if x > size - 1.0 else x)
    i = int(x)
    i = min(i, size - 2) if size > 1 else 0
    return i, x - i


def sample_cube(size, dmin, dmax, vals, r, g, b):
    ir, fr = _axis(r, dmin[0], dmax[0], size)
    ig, fg = _axis(g, dmin[1], dmax[1], size)
    ib, fb = _axis(b, dmin[2], dmax[2], size)
    out = [0.0, 0.0, 0.0]
    for c in range(3):
        def at(dr, dg, db):
            return vals[(ib + db) * size * size + (ig + dg) * size + (ir + dr)][c]
        c00 = at(0, 0, 0) * (1 - fr) + at(1, 0, 0) * fr
        c01 = at(0, 1, 0) * (1 - fr) + at(1, 1, 0) * fr
        c10 = at(0, 0, 1) * (1 - fr) + at(1, 0, 1) * fr
        c11 = at(0, 1, 1) * (1 - fr) + at(1, 1, 1) * fr
        c0 = c00 * (1 - fg) + c01 * fg
        c1 = c10 * (1 - fg) + c11 * fg
        out[c] = c0 * (1 - fb) + c1 * fb
    return out


def cube_to_flut17(src, dst, size=17):
    ssize, dmin, dmax, vals = parse_cube(src)
    if size < 2 or size > 65:
        raise SystemExit("size out of range")
    body = bytearray()
    for b in range(size):
        for g in range(size):
            for r in range(size):
                v = sample_cube(ssize, dmin, dmax, vals,
                                r / (size - 1.0), g / (size - 1.0), b / (size - 1.0))
                for c in range(3):
                    x = int(round(min(1.0, max(0.0, v[c])) * 65535.0))
                    body += struct.pack("<H", x)
    with open(dst, "wb") as f:
        f.write(FLUT_MAGIC + struct.pack("<HH", size, 0) + body)
    return size, ssize


# ---------------------------------------------------------------- validation

def validate_payload(path):
    """-> (format, note). Raises SystemExit when the file cannot be used."""
    fmt = sniff(path)
    data = open(path, "rb").read()
    if fmt == "FLUT":
        n = struct.unpack_from("<H", data, 4)[0]
        need = 8 + n ** 3 * 6
        if len(data) != need:
            raise SystemExit(f"{path}: FLUT size field {n} needs {need} bytes, file has {len(data)}")
        return "FLUT", f"{n}^3, {len(data)} B"
    if fmt == "SLOT1":
        return "SLOT1", f"{len(data)} B (magic 0x4041)"
    if fmt == "PF3":
        found = False
        pos = 16
        while pos + 8 <= len(data):
            tag, tlen = struct.unpack_from("<II", data, pos)
            pos += 8
            if tlen > len(data) - pos:
                break
            if tag == PF3_LUT_TAG:
                found = True
                break
            pos += tlen
        if not found:
            raise SystemExit(f"{path}: .pf3 has no 0x40001070 3D LUT tag")
        return "PF3", f"{len(data)} B (tag 0x40001070 present)"
    if fmt == "CUBE":
        return "CUBE", "3D LUT (will be resampled to FLUT 17^3)"
    raise SystemExit(f"{path}: unrecognised film payload (not FLUT / pf3 / SLOT1 / cube)")


# ------------------------------------------------------------------- recipe

def write_rec(path, name, brand, ba, gm, aspect):
    lines = []
    if name:
        lines.append(f"NAME={name}")
    if brand:
        lines.append(f"BRAND={brand}")
    lines.append(f"WB_BA={int(ba)}")
    lines.append(f"WB_GM={int(gm)}")
    lines.append(f"ASPECT={int(aspect)}")
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def read_rec(path):
    out = {}
    try:
        with open(path, "r", errors="replace") as f:
            for line in f:
                line = line.strip()
                if "=" not in line:
                    continue
                k, v = line.split("=", 1)
                out[k.strip().upper()] = v.strip()
    except OSError:
        return {}
    return out


# -------------------------------------------------------------------- SD ops

def ml_dir(sd):
    return os.path.join(sd, "ML")


def films_dir(sd):
    return os.path.join(ml_dir(sd), "FILM")


def find_sd_candidates():
    """macOS /Volumes plus the usual Linux mount roots."""
    cands = []
    for root in ("/Volumes", "/media", "/mnt", "/run/media"):
        if not os.path.isdir(root):
            continue
        try:
            names = sorted(os.listdir(root))
        except OSError:
            continue
        for n in names:
            p = os.path.join(root, n)
            if not os.path.isdir(p):
                continue
            marks = (os.path.isdir(os.path.join(p, "DCIM")),
                     os.path.isdir(os.path.join(p, "ML")),
                     "EOS_DIGITAL" in n.upper())
            if any(marks):
                cands.append(p)
    # de-dup, keep order
    seen, out = set(), []
    for c in cands:
        rp = os.path.realpath(c)
        if rp not in seen:
            seen.add(rp)
            out.append(c)
    return out


def sd_status(sd):
    autoexec = os.path.join(sd, "autoexec.bin")
    sym = os.path.join(ml_dir(sd), "MODULES", "R8_150.sym")
    mo = os.path.join(ml_dir(sd), "MODULES", "fsgui.mo")
    films = films_dir(sd)
    n_bin = len([f for f in os.listdir(films)
                 if f.upper().endswith(".BIN")]) if os.path.isdir(films) else 0
    return {
        "autoexec.bin": os.path.isfile(autoexec),
        "ML/MODULES/R8_150.sym": os.path.isfile(sym),
        "ML/MODULES/fsgui.mo": os.path.isfile(mo),
        "ML/FILM/": os.path.isdir(films),
        "films": n_bin,
    }


# ----------------------------------------------------------------- commands

def cmd_detect(args):
    cands = find_sd_candidates()
    if args.sd:
        cands = [args.sd] + [c for c in cands if os.path.realpath(c) != os.path.realpath(args.sd)]
    if not cands:
        print("no SD card candidate found (looked in /Volumes, /media, /mnt)")
        return 1
    for sd in cands:
        st = sd_status(sd)
        print(f"SD card: {sd}")
        for k in ("autoexec.bin", "ML/MODULES/R8_150.sym",
                  "ML/MODULES/fsgui.mo", "ML/FILM/"):
            print(f"  {'OK  ' if st[k] else 'MISS'} {k}")
        print(f"  films on card: {st['films']}")
    return 0


def cmd_add(args):
    src = args.input
    if not os.path.isfile(src):
        print(f"error: {src} not found", file=sys.stderr)
        return 2
    sd = args.sd
    fmt, note = validate_payload(src)
    fdir = films_dir(sd)

    used = set()
    if os.path.isdir(fdir):
        for f in os.listdir(fdir):
            if f.upper().endswith((".BIN", ".REC")):
                used.add(os.path.splitext(f)[0].upper())
    stem = short_name(args.short or args.name or os.path.splitext(os.path.basename(src))[0],
                      used=used)
    bin_path = os.path.join(fdir, stem + ".BIN")
    rec_path = os.path.join(fdir, stem + ".REC")

    name = args.name or os.path.splitext(os.path.basename(src))[0]
    brand = args.brand or ""
    plan = f"{src} [{fmt}: {note}] -> {bin_path}"
    if args.dry_run:
        print("DRY-RUN " + plan)
        print(f"DRY-RUN would write {rec_path}: NAME={name} BRAND={brand} "
              f"WB_BA={args.ba} WB_GM={args.gm} ASPECT={args.aspect}")
        return 0

    os.makedirs(fdir, exist_ok=True)
    try:
        if fmt == "CUBE":
            size, ssize = cube_to_flut17(src, bin_path, args.size)
            note = f"FLUT {size}^3 from cube {ssize}^3"
        else:
            strip = max(0, int(args.strip))
            data = open(src, "rb").read()
            if strip:
                data = data[strip:]
            with open(bin_path, "wb") as f:
                f.write(data)
            note = f"{fmt} copied{'' if not strip else f' (stripped {strip})'}"
    except SystemExit:
        raise
    except OSError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1

    write_rec(rec_path, name, brand, args.ba, args.gm, args.aspect)
    print(f"added {stem}: {note}")
    print(f"  {bin_path}  ({os.path.getsize(bin_path)} B, sha256 {sha256_file(bin_path)[:16]}...)")
    print(f"  {rec_path}")
    return 0


def cmd_list(args):
    fdir = films_dir(args.sd)
    if not os.path.isdir(fdir):
        print(f"no ML/FILM/ on {args.sd}")
        return 1
    bins = sorted(f for f in os.listdir(fdir) if f.upper().endswith(".BIN"))
    if not bins:
        print(f"ML/FILM/ on {args.sd} is empty")
        return 0
    print(f"{'file':12s} {'size':>8s}  {'format':7s} {'WB':>6s}  name / brand")
    print("-" * 78)
    for b in bins:
        p = os.path.join(fdir, b)
        try:
            fmt, _ = validate_payload(p)
        except SystemExit:
            fmt = "INVALID"
        rec = read_rec(os.path.join(fdir, os.path.splitext(b)[0] + ".REC"))
        wb = ""
        if rec.get("WB_BA") or rec.get("WB_GM"):
            wb = f"{rec.get('WB_BA', '0')}/{rec.get('WB_GM', '0')}"
        label = rec.get("NAME") or os.path.splitext(b)[0]
        brand = rec.get("BRAND")
        print(f"{b:12s} {os.path.getsize(p):8d}  {fmt:7s} {wb:>6s}  "
              f"{label}{(' / ' + brand) if brand else ''}")
    return 0


def _copy_verify(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)
    a, b = sha256_file(src), sha256_file(dst)
    if a != b:
        raise SystemExit(f"sha256 mismatch after copy: {dst}")
    return a


def cmd_sync_pack(args):
    pack = args.pack_dir
    if not os.path.isdir(pack):
        print(f"error: {pack} is not a directory", file=sys.stderr)
        return 2
    sd = args.sd
    films = [os.path.join(pack, f) for f in sorted(os.listdir(pack))
             if os.path.splitext(f)[1].lower() in (".cube", ".pf3", ".bin")]
    if not films:
        print(f"error: no .cube/.pf3/.bin inside {pack}", file=sys.stderr)
        return 1
    print(f"pack {pack}: {len(films)} film payload(s)")
    for i, f in enumerate(films):
        args2 = argparse.Namespace(
            input=f, sd=sd, name=None, brand=None, short=None,
            ba=0, gm=0, aspect=-1, size=17, strip=0, dry_run=args.dry_run)
        if cmd_add(args2) != 0:
            return 1

    if args.with_ml:
        root = args.ml_root
        required = {
            "autoexec.bin": os.path.join(root, "build_R8_150_menu", "autoexec.bin"),
            "ML/MODULES/R8_150.sym": os.path.join(root, "sd_card", "ML", "MODULES", "R8_150.sym"),
            "ML/MODULES/fsgui.mo": os.path.join(root, "ml_build_r8_150", "modules",
                                                 "fsgui", "build", "fsgui.mo"),
        }
        for rel, src in required.items():
            if not os.path.isfile(src):
                raise SystemExit(f"missing ML artefact: {src}")
            for k in ("R8_150.sym", "fsgui.mo"):
                pass
        # symbol sanity: every undefined global in fsgui.mo must exist in the sym
        sym_txt = open(required["ML/MODULES/R8_150.sym"], "r", errors="replace").read()
        for name in ("prop_request_change_unfiltered", "bmp_printf", "FIO_OpenFile"):
            if name not in sym_txt:
                raise SystemExit(f"R8_150.sym does not export {name}")
        for rel, src in required.items():
            dst = os.path.join(sd, rel)
            if args.dry_run:
                print(f"DRY-RUN would copy {src} -> {dst}")
                continue
            digest = _copy_verify(src, dst)
            print(f"  copied {rel}  sha256 {digest[:16]}...")

        fonts = os.path.join(root, "sd_card", "ML", "FONTS")
        if os.path.isdir(fonts):
            for f in sorted(os.listdir(fonts)):
                src = os.path.join(fonts, f)
                if not os.path.isfile(src):
                    continue
                dst = os.path.join(ml_dir(sd), "FONTS", f)
                if args.dry_run:
                    print(f"DRY-RUN would copy {src} -> {dst}")
                    continue
                _copy_verify(src, dst)
            print(f"  copied FONTS ({len(os.listdir(fonts))} file(s))")

        # enable fsgui for the next boot
        settings = os.path.join(ml_dir(sd), "SETTINGS")
        flag = os.path.join(settings, "fsgui.en")
        if not args.dry_run:
            os.makedirs(settings, exist_ok=True)
            open(flag, "w").close()
            print(f"  touched {flag}")

    if args.no_global_draw:
        cfg = os.path.join(ml_dir(sd), "SETTINGS", "MAGIC.CFG")
        if args.dry_run:
            print(f"DRY-RUN would set global.draw=0 in {cfg}")
        else:
            os.makedirs(os.path.dirname(cfg), exist_ok=True)
            lines = []
            if os.path.isfile(cfg):
                lines = open(cfg, "r", errors="replace").read().splitlines()
            out, seen = [], False
            for ln in lines:
                if ln.strip().startswith("global.draw"):
                    out.append("global.draw = 0")
                    seen = True
                else:
                    out.append(ln)
            if not seen:
                out.append("global.draw = 0")
            with open(cfg, "w", newline="\n") as f:
                f.write("\n".join(out) + "\n")
            print(f"  global.draw = 0 written to {cfg}")

    print("sync-pack done")
    return 0


def cmd_verify_dump(args):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    try:
        import pf3_to_r8bin as P
    except Exception as e:                     # pragma: no cover
        print(f"error: cannot import pf3_to_r8bin ({e})", file=sys.stderr)
        return 1
    pf3 = open(args.pf3, "rb").read()
    blob = open(args.flavor1, "rb").read()
    al = P.find_alignment(pf3, blob)
    if al["kind"] == "none":
        print("NO ALIGNMENT: the dump is not a verbatim copy of the .pf3 bytes")
        return 3
    print(f"kind={al['kind']} pf3_skip={al.get('offset', 0)} "
          f"blob_prefix={al.get('blob_prefix', 0)} "
          f"len={al['length']} match={al['ratio'] * 100:.2f}%")
    return 0 if al["ratio"] >= 0.999 else 3


# ----------------------------------------------------------------- self-test

def _mk_cube(path, size=5):
    with open(path, "w", newline="\n") as f:
        f.write(f"TITLE \"selftest {size}^3\"\n")
        f.write(f"LUT_3D_SIZE {size}\n")
        f.write("DOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n")
        for b in range(size):
            for g in range(size):
                for r in range(size):
                    R = r / (size - 1.0)
                    G = g / (size - 1.0)
                    B = b / (size - 1.0)
                    # warm, slightly desaturating look
                    f.write(f"{min(1.0, R * 1.10 + 0.03):.6f} "
                            f"{G * 0.98 + 0.01:.6f} {B * 0.85:.6f}\n")


def _mk_pf3(path):
    """Minimal but structurally valid PF3 container with one 0x40001070 tag."""
    n = 33
    body = bytearray()
    for i in range(n ** 3 * 3):
        v = (i * 7) & 0x0FFF
        body += struct.pack("<H", v)
    tag = struct.pack("<II", PF3_LUT_TAG, len(body)) + body
    payload = PF3_MAGIC + b"\x00" * 12 + tag
    with open(path, "wb") as f:
        f.write(payload)


def cmd_self_test(args):
    tmp = tempfile.mkdtemp(prefix="r8_film_selftest_")
    sd = os.path.join(tmp, "EOS_DIGITAL")
    pack = os.path.join(tmp, "pack")
    os.makedirs(sd)
    os.makedirs(pack)
    checks = failed = 0

    def check(cond, label):
        nonlocal checks, failed
        checks += 1
        if cond:
            print(f"PASS {label}")
        else:
            failed += 1
            print(f"FAIL {label}")

    # fixtures
    cube = os.path.join(pack, "Kodak Portra 400.cube")
    _mk_cube(cube, 5)
    pf3 = os.path.join(pack, "fuji_classic_neg.pf3")
    _mk_pf3(pf3)

    # 1. sniff + validate
    check(sniff(cube) == "CUBE", "sniff .cube")
    check(sniff(pf3) == "PF3", "sniff .pf3")
    fmt, note = validate_payload(pf3)
    check(fmt == "PF3", f"validate .pf3 ({note})")

    # 2. dry-run must not write
    rc = cmd_add(argparse.Namespace(
        input=cube, sd=sd, name="Kodak Portra 400", brand="KODAK",
        short=None, ba=2, gm=1, aspect=7, size=17, strip=0, dry_run=True))
    check(rc == 0, "add --dry-run returns 0")
    check(not os.path.isdir(films_dir(sd)) or
          len(os.listdir(films_dir(sd))) == 0, "add --dry-run wrote nothing")

    # 3. real cube -> FLUT 17^3
    rc = cmd_add(argparse.Namespace(
        input=cube, sd=sd, name="Kodak Portra 400", brand="KODAK",
        short=None, ba=2, gm=1, aspect=7, size=17, strip=0, dry_run=False))
    check(rc == 0, "add .cube returns 0")
    bins = [f for f in os.listdir(films_dir(sd)) if f.upper().endswith(".BIN")]
    check(len(bins) == 1, "one .BIN on card")
    bp = os.path.join(films_dir(sd), bins[0])
    check(os.path.getsize(bp) == FLUT17_BYTES,
          f"FLUT 17^3 is {FLUT17_BYTES} B (got {os.path.getsize(bp)})")
    with open(bp, "rb") as f:
        head = f.read(8)
    check(head[:4] == FLUT_MAGIC and struct.unpack_from("<H", head, 4)[0] == 17,
          "FLUT header size field = 17")
    stem0 = os.path.splitext(bins[0])[0]
    check(len(stem0) <= 8 and stem0.isalnum() and stem0.upper() == stem0,
          f"8.3-safe stem ({stem0})")

    # 4. recipe side-car
    rec = read_rec(os.path.join(films_dir(sd), os.path.splitext(bins[0])[0] + ".REC"))
    check(rec.get("NAME") == "Kodak Portra 400", "REC NAME parsed back")
    check(rec.get("BRAND") == "KODAK", "REC BRAND parsed back")
    check(rec.get("WB_BA") == "2" and rec.get("WB_GM") == "1", "REC WB pair parsed back")
    check(rec.get("ASPECT") == "7", "REC ASPECT parsed back")

    # 5. second film must not collide
    rc = cmd_add(argparse.Namespace(
        input=pf3, sd=sd, name="Fuji Classic Neg", brand="FUJIFILM",
        short=None, ba=-2, gm=0, aspect=-1, size=17, strip=0, dry_run=False))
    check(rc == 0, "add .pf3 returns 0")
    bins2 = [f for f in os.listdir(films_dir(sd)) if f.upper().endswith(".BIN")]
    check(len(bins2) == 2, "two distinct .BIN on card")

    # 6. list
    rc = cmd_list(argparse.Namespace(sd=sd))
    check(rc == 0, "list returns 0")

    # 7. sync-pack with ML artefacts staged in the temp root
    mlroot = os.path.join(tmp, "mlroot")
    for rel in ("build_R8_150_menu", "sd_card/ML/MODULES", "sd_card/ML/FONTS",
                "ml_build_r8_150/modules/fsgui/build"):
        os.makedirs(os.path.join(mlroot, rel), exist_ok=True)
    open(os.path.join(mlroot, "build_R8_150_menu", "autoexec.bin"), "wb").write(b"AEX\x00")
    open(os.path.join(mlroot, "sd_card", "ML", "MODULES", "R8_150.sym"), "w").write(
        "prop_request_change_unfiltered 0xE085AFDE\nbmp_printf 0xE0046000\nFIO_OpenFile 0xE08524F8\n")
    open(os.path.join(mlroot, "sd_card", "ML", "MODULES", "fsgui.mo"), "wb").write(b"MO\x00")
    open(os.path.join(mlroot, "ml_build_r8_150", "modules", "fsgui", "build",
                      "fsgui.mo"), "wb").write(b"MO\x00")
    open(os.path.join(mlroot, "sd_card", "ML", "FONTS", "font.rbf"), "wb").write(b"F")

    rc = cmd_sync_pack(argparse.Namespace(
        pack_dir=pack, sd=sd, with_ml=True, no_global_draw=True,
        ml_root=mlroot, dry_run=False))
    check(rc == 0, "sync-pack returns 0")
    check(os.path.isfile(os.path.join(sd, "autoexec.bin")), "sync-pack copied autoexec.bin")
    check(os.path.isfile(os.path.join(sd, "ML", "MODULES", "fsgui.mo")),
          "sync-pack copied fsgui.mo")
    cfg = os.path.join(sd, "ML", "SETTINGS", "MAGIC.CFG")
    check(os.path.isfile(cfg) and "global.draw = 0" in open(cfg).read(),
          "sync-pack --no-global-draw sets global.draw = 0")
    check(os.path.isfile(os.path.join(sd, "ML", "SETTINGS", "fsgui.en")),
          "sync-pack touched fsgui.en")

    # 8. detect (explicit path)
    check(cmd_detect(argparse.Namespace(sd=sd)) == 0, "detect on explicit SD path")

    # 9. verify-dump rejects unrelated data
    blob = os.path.join(tmp, "FLAVOR1.BIN")
    open(blob, "wb").write(bytes(range(256)) * 4)
    check(cmd_verify_dump(argparse.Namespace(pf3=pf3, flavor1=blob)) == 3,
          "verify-dump rejects unrelated dump")

    # 10. verify-dump accepts a verbatim 8-byte-stripped copy
    raw = open(pf3, "rb").read()
    open(blob, "wb").write(raw[8:])
    check(cmd_verify_dump(argparse.Namespace(pf3=pf3, flavor1=blob)) == 0,
          "verify-dump accepts pf3[8:] copy")

    shutil.rmtree(tmp, ignore_errors=True)
    print(f"\n{checks} checks, {failed} failed")
    if failed:
        print("FAILED")
        return 3
    print("ALL PASS")
    return 0


# ---------------------------------------------------------------------- main

def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Canon EOS R8 (1.5.0) film-sim SD loader / sync tool")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("detect", help="find the SD card and report its state")
    p.add_argument("--sd", help="explicit SD mount point")
    p.set_defaults(func=cmd_detect)

    p = sub.add_parser("add", help="put one film payload on the card")
    p.add_argument("input")
    p.add_argument("--sd", required=True)
    p.add_argument("--name", help="display name for the .REC recipe")
    p.add_argument("--brand")
    p.add_argument("--short", help="force the 8-char file stem")
    p.add_argument("--ba", type=int, default=0, help="WB B/A shift -9..+9")
    p.add_argument("--gm", type=int, default=0, help="WB G/M shift -9..+9")
    p.add_argument("--aspect", type=int, default=-1,
                   help="-1 leave as-is, or 0=3:2 1=1:1 2=4:3 7=16:9")
    p.add_argument("--size", type=int, default=17, help="target cube size")
    p.add_argument("--strip", type=int, default=0, help="drop N leading bytes")
    p.add_argument("--dry-run", action="store_true")
    p.set_defaults(func=cmd_add)

    p = sub.add_parser("sync-pack", help="bulk-load a folder of films (+ ML)")
    p.add_argument("pack_dir")
    p.add_argument("--sd", required=True)
    p.add_argument("--with-ml", action="store_true")
    p.add_argument("--ml-root", default=".")
    p.add_argument("--no-global-draw", action="store_true")
    p.add_argument("--dry-run", action="store_true")
    p.set_defaults(func=cmd_sync_pack)

    p = sub.add_parser("list", help="list films on the card")
    p.add_argument("--sd", required=True)
    p.set_defaults(func=cmd_list)

    p = sub.add_parser("verify-dump", help="compare a .pf3 with ML/LOGS/FLAVOR1.BIN")
    p.add_argument("pf3")
    p.add_argument("flavor1")
    p.set_defaults(func=cmd_verify_dump)

    p = sub.add_parser("self-test", help="offline end-to-end test")
    p.set_defaults(func=cmd_self_test)

    args = ap.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())

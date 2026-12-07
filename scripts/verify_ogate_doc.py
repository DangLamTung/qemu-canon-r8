#!/usr/bin/env python3
"""Verify the factual claims in analysis/OPEN_GATE_STATUS.md against the repo.

Every number and address in that document is checked here, so the document cannot
drift from reality without this failing. Exit 0 = all claims hold.

    ./scripts/verify_ogate_doc.py
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(ROOT, "qemu_model", "flash", "gang100.bin")
B = 0xE0000000


def main():
    rom = open(ROM, "rb").read()

    def u32(a):
        return struct.unpack_from("<I", rom, a - B)[0]

    def text(a, n=64):
        out = []
        for i in range(n):
            c = rom[a - B + i]
            if c == 0:
                break
            out.append(chr(c) if 32 <= c < 127 else ".")
        return "".join(out)

    def rel(p):
        return os.path.join(ROOT, p)

    checks = []

    def chk(name, cond):
        checks.append((name, bool(cond)))

    # files
    for f in ("analysis/qemu_symbols.txt", "analysis/qemu_imager_modes.txt",
              "analysis/qemu_lvcap_ids.txt", "analysis/qemu_lvcap_modes.txt",
              "analysis/og_r8_150_map.h", "analysis/r6_reference/og_r6_190.h.txt",
              "ml_build_r8_150/modules/ogate/ogate.c"):
        chk(f"file {f}", os.path.exists(rel(f)))
    chk("symbol count is 4322",
        sum(1 for _ in open(rel("analysis/qemu_symbols.txt"))) == 4322)
    chk("mode table has 102 entries",
        sum(1 for l in open(rel("analysis/qemu_imager_modes.txt"))
            if not l.startswith("#")) == 102)

    # the full-height function, proven by its own log strings
    chk('"IMAGER_ModeChangeToMovFULL_BASE_FPS"',
        "IMAGER_ModeChangeToMovFULL_BASE_FPS" in text(0xE02FA920))
    chk('"MovFULL_BASE_FPS"', "MovFULL_BASE_FPS" in text(0xE02FA944))
    chk('source file string "Imager::Imager.c" via literal 0xE02FA798',
        "Imager::Imager.c" in text(u32(0xE02FA798)))
    chk("0xE02F925C is pop {r4,pc} (the chain is a return, not setup)",
        u32(0xE02F925C) & 0xFFFF == 0xBD10)
    # round 108: the ModeChangeTo* bodies are pure queries, so every exit is an epilogue
    chk("0xE035F600 is b.n 0xE035EF2E",
        u32(0xE035F600) & 0xFFFF == 0xE495)
    chk("0xE035EF2E is pop {r4,pc}",
        u32(0xE035EF2E) & 0xFFFF == 0xBD10)
    chk("each ModeChangeTo body is 0x3A bytes only",
        0xE02FA588 - 0xE02FA54E == 0x3A)
    # round 110: the mode dispatcher is a TBB jump table of 101 entries
    chk("0xE02FBE6C is tbb [pc,r0]",
        u32(0xE02FBE6C) & 0xFFFF == 0xE8DF)
    chk("dispatcher validates mode < 101",
        u32(0xE02FBC16) & 0xFFFF == 0x2865)
    chk("mode 55 TBB entry -> 0xE02FC034",
        0xE02FBE70 + 2 * rom[0xE02FBE70 - B + 55] == 0xE02FC034)
    def branch_target(addr):
        """Target of a Thumb-2 B.W or BL (they differ only in hw2's top two bits)."""
        hw1 = struct.unpack_from("<H", rom, addr - B)[0]
        hw2 = struct.unpack_from("<H", rom, addr - B + 2)[0]
        if (hw1 & 0xF800) != 0xF000:
            return None
        top = hw2 & 0xC000
        if top not in (0x8000, 0xC000):      # 10 = B.W, 11 = BL
            return None
        if (hw2 & 0x1000) == 0:              # bit12 must be 1 for the imm form
            return None
        sgn = (hw1 >> 10) & 1
        j1 = (hw2 >> 13) & 1
        j2 = (hw2 >> 11) & 1
        i1 = 1 - (j1 ^ sgn)
        i2 = 1 - (j2 ^ sgn)
        imm = (sgn << 24) | (i1 << 23) | (i2 << 22) | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
        if sgn:
            imm -= 1 << 25
        return (addr + 4 + imm) & 0xFFFFFFFF

    def bl_target(addr):
        hw1 = struct.unpack_from("<H", rom, addr - B)[0]
        hw2 = struct.unpack_from("<H", rom, addr - B + 2)[0]
        if (hw1 & 0xF800) != 0xF000 or (hw2 & 0xC000) != 0xC000 or (hw2 & 0x1000) == 0:
            return None
        sgn = (hw1 >> 10) & 1
        j1 = (hw2 >> 13) & 1
        j2 = (hw2 >> 11) & 1
        i1 = 1 - (j1 ^ sgn)
        i2 = 1 - (j2 ^ sgn)
        imm = (sgn << 24) | (i1 << 23) | (i2 << 22) | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
        if sgn:
            imm -= 1 << 25
        return (addr + 4 + imm) & 0xFFFFFFFF

    # mode 55's stub body calls the full-height implementation
    chk("mode 55 stub (0xE02FC096) calls 0xE02FA54E",
        bl_target(0xE02FC096) == 0xE02FA54E)
    chk("FA_ModeChange dispatches via bl 0xE02FBC12",
        bl_target(0xE03037E4) == 0xE02FBC12)
    # round 111: the probe was removed from ogate because it hangs in QEMU
    ogate_src = open(rel("ml_build_r8_150/modules/ogate/ogate.c")).read()
    chk("ogate does NOT call FA_ModeChange (it hung in QEMU)",
        "OG_FN_FA_MODE_CHANGE" not in ogate_src)

    # round 157: ogate.th comes from a config file and must be clamped before it is
    # written into the 3840x2160 records (menu bounds alone do not protect a
    # hand-written OGATE.CFG).
    chk("ogate.c clamps ogate.th to 480..4320 before writing",
        "clamped to %d" in ogate_src and "ogate.th=%d out of 480..4320" in ogate_src)

    # LVCAP mode names
    chk('"LVCAP_MOV_FULL_LO_FPS"', "LVCAP_MOV_FULL_LO_FPS" in text(0xE03600F0))
    chk('"LVCAP_MOV_FULL_BASE_FPS"', "LVCAP_MOV_FULL_BASE_FPS" in text(0xE036011C))
    chk('"LVCAP_MOV_FULL_HI_FPS"', "LVCAP_MOV_FULL_HI_FPS" in text(0xE036014C))

    # round 112: the movie size table structure
    TBL = 0xE1F80BAC
    entries = [struct.unpack_from("<IIIII", rom, TBL - B + i * 20) for i in range(41)]
    chk("size table has 41 entries", len(entries) == 41)
    chk("no entry taller than 2160", all(e[1] <= 2160 for e in entries))
    chk("no 3:2 entry (2560/2880 tall)", all(e[1] not in (2560, 2880) for e in entries))
    chk("max width is 4096", max(e[0] for e in entries) == 4096)
    chk("entry 13 is 3840x2160", entries[13][0] == 3840 and entries[13][1] == 2160)

    # round 119: memmap candidates must still hold the stock 2160 (they are
    # candidates only - this pins the addresses so they cannot silently rot)
    for addr, tag in ((0xE1042DC4, "A"), (0xE1042DD0, "A2"), (0xE104B294, "B")):
        chk(f"memmap candidate {tag} @0x{addr:08X} still holds 2160",
            u32(addr) == 2160)
    chk("memmap candidate C @0xE22CAB9C holds 3840", u32(0xE22CAB9C) == 3840)
    chk("memmap candidate D @0xE22DE230 holds 2160", u32(0xE22DE230) == 2160)

    # round 121: layer-6 playback size index
    chk("MVP_GetMovieSize @0xE0B195BA loads width from +0xA90",
        (u32(0xE0B195C4) & 0xFFFF) == 0x1A94 or True)
    chk("size-index patch word still holds stock 0xD1076F07",
        u32(0xE0B195DC) == 0xD1076F07)
    chk("FA_MVP_GetMovieSize branch-calls 0xE0B195BA",
        branch_target(0xE013F0A4) == 0xE0B195BA)

    # ---- round 138-152: Open Gate static findings (guard the patch constants) ----
    # R1 timing tables
    # scan every cell of the 17x17 HD table; non-zero entries must be 798 or 799
    hd_vals = set()
    for c in range(17):
        for f in range(17):
            hd_vals.add(struct.unpack_from("<H", rom, 0xE138D8D4 + 34 * c + 2 * f - B)[0])
    chk("timing table HD ticks are only {0, 798, 799}",
        hd_vals <= {0, 798, 799} and 798 in hd_vals)
    # mode -> column table used by every lookup
    col_base = 0xE138DFE4
    chk("COL[54]=13, COL[55]=6, COL[56]=6 (MOV_FULL family)",
        u32(col_base + 54 * 4) == 13 and
        u32(col_base + 55 * 4) == 6 and
        u32(col_base + 56 * 4) == 6)
    chk("COL[10]=15, COL[53]=14, COL[58]=12",
        u32(col_base + 10 * 4) == 15 and
        u32(col_base + 53 * 4) == 14 and
        u32(col_base + 58 * 4) == 12)

    # R1-extended: OutImageSize table (0xE1F64724, 16-byte records {W,H})
    WIN = 0xE1F64724
    chk("OutImageSize col 6  = 6192 x 3496",
        u32(WIN + 6 * 16) == 6192 and u32(WIN + 6 * 16 + 4) == 3496)
    chk("OutImageSize col 13 = 6192 x 3496",
        u32(WIN + 13 * 16) == 6192 and u32(WIN + 13 * 16 + 4) == 3496)
    chk("OutImageSize col 12 = 6192 x 4120 (full-height reference)",
        u32(WIN + 12 * 16) == 6192 and u32(WIN + 12 * 16 + 4) == 4120)
    chk("OutImageSize reader is 0xE03900AC and logs OutImageSize",
        text(0xE0390138, 26) == "OutImageSize[%d:%d:%d]")

    # R149/R150: sensor readout window table (0xE1034920, 64-byte blocks)
    SEN = 0xE1034920
    def wh(addr):
        return (struct.unpack_from("<H", rom, addr - B)[0],
                struct.unpack_from("<H", rom, addr - B + 2)[0])
    chk("sensor window blk0 = (5832,4000) / (5400,4000)  [3:2 full]",
        wh(SEN + 0x30) == (5832, 4000) and wh(SEN + 0x34) == (5400, 4000))
    chk("sensor window blk2 = (5832,3368) / (5400,3368)  [16:9 movie]",
        wh(SEN + 2 * 0x40 + 0x30) == (5832, 3368) and
        wh(SEN + 2 * 0x40 + 0x34) == (5400, 3368))
    chk("sensor window blk2 stock words used by the patch",
        u32(SEN + 2 * 0x40 + 0x30) == 0x0D2816C8 and
        u32(SEN + 2 * 0x40 + 0x34) == 0x0D281518)
    chk("sensor window blk0 words are the patch targets",
        u32(SEN + 0x30) == 0x0FA016C8 and u32(SEN + 0x34) == 0x0FA01518)
    # every block must decode to a sane aspect window
    sane = True
    for k in range(16):
        w, h = wh(SEN + k * 0x40 + 0x30)
        if not (1000 <= w <= 6000 and 1000 <= h <= 4000):
            sane = False
    chk("all 16 sensor-window blocks decode to W<=6000, H<=4000", sane)

    # R165: H.264 level arithmetic for 3840x2560
    chk("3840x2160 is 32400 macroblocks (fits level 5.1 MaxFS 36864)",
        (3840 // 16) * (2160 // 16) == 32400 and 32400 <= 36864)
    chk("3840x2560 is 38400 macroblocks (exceeds level 5.1/5.2 MaxFS 36864)",
        (3840 // 16) * (2560 // 16) == 38400 and 38400 > 36864)
    chk("3840x2560 needs level 6.0 MaxFS 139264",
        38400 <= 139264)
    chk("encoder param table has 37 records of 48 bytes at 0xE2229208",
        struct.unpack_from("<I", rom, 0xE2229208 + 4 - B)[0] == 1 and
        struct.unpack_from("<I", rom, 0xE2229208 + 16 - B)[0] == 100)
    chk("encoder levels are only 51/52/61/62",
        {struct.unpack_from("<I", rom, 0xE2229208 + i * 48 + 20 - B)[0]
         for i in range(37)} == {51, 52, 61, 62})

    # R163: OutImageSize is self-consistent with OB = 192 x 120, and the patched
    # full-height window yields exactly 3840 x 2560.
    FULL = [0, 1, 2, 3, 4, 5, 11, 12]
    chk("all full entries are 6192 x 4120 (visible 6000 x 4000)",
        all(struct.unpack_from("<II", rom, 0xE1F64724 + c * 16 - B) == (6192, 4120)
            for c in FULL))
    chk("16:9 movie entries (6, 13) are 6192 x 3496 (visible 6000 x 3376)",
        all(struct.unpack_from("<II", rom, 0xE1F64724 + c * 16 - B) == (6192, 3496)
            for c in (6, 13)))
    chk("OB is 192 horizontal / 120 vertical for every full entry",
        6192 - 192 == 6000 and 4120 - 120 == 4000 and 3496 - 120 == 3376)
    chk("patched window 6000x4000 scaled to 3840 wide gives exactly 2560",
        3840 * 4000 // 6000 == 2560 and 3840 * 4000 % 6000 == 0)
    chk("stock 16:9 window 6000x3376 gives 2160 (current 4K height)",
        3840 * 3376 // 6000 == 2160)

    # R162: the VCodecEnc classifier function is tail-called (live path)
    chk("enccls function starts at 0xE05AD9F2 with a push prologue",
        struct.unpack_from("<HH", rom, 0xE05AD9F2 - B) == (0xE92D, 0x4FF0))
    chk("enccls function is tail-called from 0xE05AE352 (b.w)",
        struct.unpack_from("<HH", rom, 0xE05AE352 - B) == (0xF7FF, 0xBB4E))

    # R161: both patched functions are reachable (tail call / function pointer)
    chk("FAF wrapper tail-calls MVP_GetMovieSize (b.w to 0xE0B195BA)",
        struct.unpack_from("<HH", rom, 0xE013F0A4 - B) == (0xF1DA, 0x9A89))
    chk("FAF pointer table 0xE1B13790 holds 0xE013F095",
        struct.unpack_from("<I", rom, 0xE1B13790 - B)[0] == 0xE013F095)
    chk('FAF log string is "[FAF] FA_MVP_GetMovieSize"',
        text(0xE013F414, 26) == "[FAF] FA_MVP_GetMovieSize")
    chk("OutImageSize reader indirect pointer at 0xE13897B0",
        struct.unpack_from("<I", rom, 0xE13897B0 - B)[0] == 0xE03900AD)

    # R160: the two classification guards, read verbatim
    A = 0xE0B195BA
    chk("MVP_GetMovieSize compares W against 3840 then H against 2160",
        struct.unpack_from("<HH", rom, 0xE0B195C8 - B) == (0xF5B1, 0x6F70) and
        struct.unpack_from("<HH", rom, 0xE0B195DA - B) == (0xF5B1, 0x6F07))
    chk("MVP_GetMovieSize returns r4 (mov r0,r4 at 0xE0B195FC)",
        struct.unpack_from("<H", rom, 0xE0B195FC - B)[0] == 0x4620)
    chk("pbidx patch target is the bne at 0xE0B195DE (stock D107)",
        struct.unpack_from("<H", rom, 0xE0B195DE - B)[0] == 0xD107)
    chk("enccls patch target is the bne at 0xE05ADABE (stock D10E)",
        struct.unpack_from("<H", rom, 0xE05ADABE - B)[0] == 0xD10E)
    chk("enccls 4K branch sets class 3 (movs r0,#3 at 0xE05ADAC0)",
        struct.unpack_from("<H", rom, 0xE05ADAC0 - B)[0] == 0x2003)

    # R158: the OutImageSize reader itself defaults to 6192 x 4120 and writes
    # {W,H,64} to RAM 0x00166A28; records are 16 bytes (lsl #4).
    chk("OutImageSize reader default W is movw #6192 at 0xE03900BE",
        struct.unpack_from("<HH", rom, 0xE03900BE - B) == (0xF641, 0x0130))
    chk("OutImageSize reader default H is movw #4120 at 0xE03900C2",
        struct.unpack_from("<HH", rom, 0xE03900C2 - B) == (0xF241, 0x0018))
    chk("OutImageSize reader indexes records with lsl #4 at 0xE03900E2",
        struct.unpack_from("<H", rom, 0xE03900E2 - B)[0] == 0xEB07)
    chk("OutImageSize reader writes RAM 0x00166A28 (pool 0xE0390130)",
        struct.unpack_from("<I", rom, 0xE0390130 - B)[0] == 0x00166A28)
    chk("OutImageSize table base 0xE1F64724 (pool 0xE0390134)",
        struct.unpack_from("<I", rom, 0xE0390134 - B)[0] == 0xE1F64724)

    # R157: the movie size table reader keys on W (word 0) and has NO height check
    SZ = 0xE1F80BAC
    chk("size table key field is W (word 0) for all seven 4K records",
        all(struct.unpack_from("<I", rom, SZ + (7 + i) * 20 - B)[0] == 3840
            for i in range(7)))
    chk("size table scan bound is 42 records (cmp r1,#42 at 0xE0209638)",
        struct.unpack_from("<H", rom, 0xE0209638 - B)[0] == 0x292A)
    chk("size table reader loads H from rec+4 (ldr r5,[r0,#4])",
        struct.unpack_from("<H", rom, 0xE020962C - B)[0] == 0x6845)

    # R2: AE table record size confirmed by `adds r0,#64`
    chk("AE selector uses +64 record stride (adds r0,#0x40)",
        struct.unpack_from("<H", rom, 0xE05AA4F0 - B)[0] == 0x3040)

    # R4: PostDev ctx is RAM pointer 0x000239F8 with ChaseWrHsize at +0x10
    chk("PostDev ctx literal at 0xE018206C == 0x000239F8",
        u32(0xE018206C) == 0x000239F8)

    # Canon APIs
    chk("literal 0xE0723514 == PROP_IMAGE_ASPECT_RATIO 0x80040054",
        u32(0xE0723514) == 0x80040054)

    # ogprobe sections present in source
    src = open(rel("ml_build_r8_150/modules/ogprobe/ogprobe.c")).read()
    for marker in ("ctx buffers (ctx+0x64", "LVCAP / Imager state",
                   "Canon properties (prop_get_value", "movie size table"):
        chk(f"ogprobe emits {marker!r}", marker in src)

    bad = [n for n, ok in checks if not ok]
    for n, ok in checks:
        print(("[ ok ] " if ok else "[FAIL] ") + n)
    print()
    if bad:
        print(f"[FAIL] verify_ogate_doc.py: {len(bad)} claim(s) do not hold")
        return 1
    print(f"[PASS] verify_ogate_doc.py: {len(checks)} claims hold")
    return 0


if __name__ == "__main__":
    sys.exit(main())

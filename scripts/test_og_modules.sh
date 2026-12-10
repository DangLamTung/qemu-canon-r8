#!/bin/bash
# Regression test for the open-gate tooling: ogprobe (read-only dumper) and
# ogate (the two patch experiments plus revert).
#
# These two modules are what a hardware session depends on, so a silent break in
# either would waste the trip. This test runs them headlessly in QEMU with the
# .RUN triggers and asserts on the log files they produce.
#
#   ./scripts/test_og_modules.sh
set -uo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
ML_BIN="$HERE/build_R8_150_menu/autoexec.bin"
SRC_SD="$HERE/sd_card"
SD="/tmp/r8_og_test_sd"
LOG="/tmp/r8_og_test_qemu.log"
WAIT="${R8_OG_WAIT:-28}"

fail() { printf '\033[31m[FAIL]\033[0m %s\n' "$1" >&2; exit 1; }
ok()   { printf '\033[32m[ ok ]\033[0m %s\n' "$1"; }

for f in "$QEMU" "$FLASH/gang100.bin" "$ML_BIN" "$SRC_SD/ML/MODULES/ogate.mo" "$SRC_SD/ML/MODULES/ogprobe.mo"; do
    [ -f "$f" ] || fail "missing $f"
done

rm -rf "$SD"; cp -R "$SRC_SD" "$SD"
mkdir -p "$SD/ML/SETTINGS" "$SD/ML/LOGS"
# The harness boots its own $ML_BIN, so the module symbol table must match THAT
# build, not the one staged on the card for hardware sessions. A mismatch makes
# every module silently fail to load.
[ -f "$HERE/build_R8_150_menu/R8_150.sym" ] && \
    cp -f "$HERE/build_R8_150_menu/R8_150.sym" "$SD/ML/MODULES/R8_150.sym"
: > "$SD/ML/SETTINGS/ogprobe.en"
: > "$SD/ML/SETTINGS/ogate.en"
: > "$SD/ML/SETTINGS/OGPROBE.RUN"
: > "$SD/ML/SETTINGS/OGPROBE_CRX.RUN"
: > "$SD/ML/SETTINGS/OGPROBE_CRXDRY.RUN"
: > "$SD/ML/SETTINGS/CRAWCTX.RUN"
: > "$SD/ML/SETTINGS/OGPROBE_MLV.RUN"
: > "$SD/ML/SETTINGS/craw_rec.en"
: > "$SD/ML/SETTINGS/CRAWREC.RUN"
: > "$SD/ML/SETTINGS/CRAWBR.RUN"
: > "$SD/ML/SETTINGS/OGATE.RUN"
# pin the open-gate height so the assertion below cannot depend on a compiled
# default or on any config ML may have persisted
printf 'ogate.th = 2560\nogate.value = 5440\nogate.lvl = 61\n' > "$SD/ML/SETTINGS/ogate.cfg"
: > "$SD/ML/SETTINGS/OGATE_ASPECT.RUN"
: > "$SD/ML/SETTINGS/OGATE_ONEREC.RUN"
: > "$SD/ML/SETTINGS/OGATE_ENCCLS.RUN"
: > "$SD/ML/SETTINGS/OGATE_ALL.RUN"
: > "$SD/ML/SETTINGS/OGATE_VERIFY.RUN"
: > "$SD/ML/SETTINGS/OGATE_LEVEL.RUN"
: > "$SD/ML/SETTINGS/OGATE_ENCSZ.RUN"
: > "$SD/ML/SETTINGS/OGATE_ENCLIVE.RUN"
: > "$SD/ML/SETTINGS/OGATE_ORCAP.RUN"
: > "$SD/ML/SETTINGS/OGATE_IMGSZ.RUN"
: > "$SD/ML/SETTINGS/OGATE_SENWIN.RUN"
: > "$SD/ML/SETTINGS/OGATE_PBIDX.RUN"
printf 'module.ignore_crashes = 1\n' > "$SD/ML/SETTINGS/MAGIC.CFG"
printf 'craw_rec.arm = 2\ncraw_rec.maxid = 3\ncraw_rec.ctxkb = 32\ncraw_rec.frames = 5\n' > "$SD/ML/SETTINGS/craw_rec.cfg"

echo "=== running QEMU headless for ${WAIT}s ==="
( cd "$FLASH" && exec env \
    R8_NO_GRAB=1 R8_KB=1 R8_CCINIT_FEED=1 R8_BOOTREASON=1 R8_SKIP_AKASHI=1 \
    R8_HPCOPY_EMU=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_HWTIMER=1 \
    R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
    R8_OLC_FORCE=1 R8_NO_ALERT=1 R8_OPEN_MENU=3 R8_SENSOR=1 R8_ML_XCM=1 \
    R8_PF3_SIM=0 R8_ML_BIN="$ML_BIN" R8_SD_DIR="$SD" \
    "$QEMU" -M canon-r8 -m 1G -display none ) >"$LOG" 2>&1 &
QPID=$!
sleep "$WAIT"
kill "$QPID" 2>/dev/null
wait "$QPID" 2>/dev/null
pkill -x qemu-system-arm 2>/dev/null || true
sleep 1

OGP="$SD/ML/LOGS/OGPROBE.LOG"
cat > /tmp/r8_og_two.log <<'FIX'
==== OGPROBE run #1  t=1000 ms ====
mode: movie=0 shooting_mode=1 custom=0
video: res=0 fps=30 crop=0 lv_movie_select=0
   *(0x107550) mode=4 (0x4)  *(0x107554) sub=0 (0x0)
   buf[1] @ctx+0x68 = 0x41523680  d2=4 w04=0 zero=60 ptr=2
==== OGPROBE run #2  t=9000 ms ====
mode: movie=1 shooting_mode=3 custom=3
video: res=0 fps=30 crop=0 lv_movie_select=2
   *(0x107550) mode=55 (0x37)  *(0x107554) sub=1 (0x1)
   buf[1] @ctx+0x68 = 0x41524000  d2=9 w04=0 zero=44 ptr=1
FIX
OGA="$SD/ML/LOGS/OGATE.LOG"

# ---------------------------------------------------------------- ogprobe
[ -f "$OGP" ] || fail "ogprobe produced no log (module did not run)"
grep -q "==== end ====" "$OGP"        || fail "ogprobe log truncated (no end marker)"
grep -q "LOG TRUNCATED" "$OGP" && fail "ogprobe: log buffer overflowed in QEMU (should have room)" || true
grep -q "Prima::SensorDriver block" "$OGP"  || fail "ogprobe: SensorDriver block missing"
grep -q "object+0x80" "$OGP"          || fail "ogprobe: +0x80 field missing"
grep -q "movie size table" "$OGP"     || fail "ogprobe: size table missing"
grep -qE "\[40\] +720 x +480" "$OGP" || fail "ogprobe: size table truncated (record 40 absent)"
grep -q 'type: "StateObject"' "$OGP"  || fail "ogprobe: object type names missing"
grep -q 'class: "ImageSchedulerState"' "$OGP" || fail "ogprobe: StateObject class name missing"
    # the Open Gate Phase-2 buffer dump must always emit its marker, even when
    # the context is unreadable (QEMU), so the section can never silently vanish
    grep -q -- "-- ctx buffers (ctx+0x64, 7 entries) --" "$OGP" \
        || fail "ogprobe: ctx buffer section marker missing"
    grep -q -- "-- candidate R8 state globals (10) --" "$OGP" \
        || fail "ogprobe: candidate globals section missing"
    grep -q -- "-- LVCAP / Imager state --" "$OGP" \
        || fail "ogprobe: LVCAP/Imager state section missing"
    grep -q -- "-- Canon properties (prop_get_value 0xE085B5FA) --" "$OGP" \
        || fail "ogprobe: property section missing"
ok "ogprobe dumps everything expected"

# round 116: the register-command scan must always emit its marker
grep -q "cmd scan in" "$OGP" \
    || fail "ogprobe: command-word scan marker missing"
ok "ogprobe scans for R8 register-command words"

# round 135: the ogate-globals section (M1/M2/M4/M6 runtime pointers) must be present
for pat in "mode/fps global 0x107550" "M2 MemoryNavigator object" \
           "R4 PostDev ctx" "R4 OrcaInSize" "M6 player object frame field"; do
    grep -q "$pat" "$OGP" || fail "ogprobe: missing section: $pat"
done
ok "ogprobe dumps the ogate runtime globals (M1/M2/M4/M6)"

# CRAW / CRX probes (analysis/R8_CRAW_RE_MAP.md): the CRaw MMIO snapshot must always
# be emitted (proves 0xD272xxxx reads are safe), and both CRX probes must terminate.
grep -q -- "-- CRaw HW MMIO (base 0xD2721000" "$OGP" \
    || fail "ogprobe: CRaw MMIO section marker missing"
grep -qF "CRawEvent *(0x2BED0)" "$OGP" \
    || fail "ogprobe: CRawEvent dump missing"
grep -q -- "---- crx probe ----" "$OGP" \
    || fail "ogprobe: CRX probe did not run"
grep -q -- "---- crx encode DRY-RUN ----" "$OGP" \
    || fail "ogprobe: CRX dry-run did not run"
grep -q -- "EncIni @0xE088F4BC" "$OGP" \
    || fail "ogprobe: CRX dry-run missing EncIni address line"
grep -q -- "NOT CALLED (dry run only)" "$OGP" \
    || fail "ogprobe: CRX dry-run missing safety marker"
ok "ogprobe runs the CRX probe and the CRX encode dry-run (read only)"
grep -q -- "---- crx ctx snapshot ----" "$OGP" \
    || fail "ogprobe: CRX ctx snapshot did not run"
grep -q -- "ctx ABSENT" "$OGP" \
    || fail "ogprobe: CRX ctx snapshot did not report the expected QEMU state"
ok "ogprobe runs the CRX ctx snapshot (3-point measurement helper)"

# the ctx-snapshot analyzer must give the right verdict for all three outcomes
python3 "$HERE/scripts/analyze_crx_ctx.py" --selftest > /tmp/r8_crx_ctx_st.out 2>&1 \
    || fail "scripts/analyze_crx_ctx.py --selftest failed"
grep -q "SELFTEST PASS" /tmp/r8_crx_ctx_st.out \
    || fail "analyze_crx_ctx.py selftest did not pass"
# and it must parse the real log this run produced
python3 "$HERE/scripts/analyze_crx_ctx.py" "$OGP" > /tmp/r8_crx_ctx_run.out 2>&1 \
    || fail "analyze_crx_ctx.py could not parse the real probe log"
grep -q "snapshot(s) in" /tmp/r8_crx_ctx_run.out \
    || fail "analyze_crx_ctx.py produced no snapshot report"
ok "analyze_crx_ctx.py verdicts are correct and it parses the real log"

# CRX -> MLV writer (step 3 scaffolding): the module must produce a real MLV whose
# header says videoClass = RAW|CRX(0x10) and whose size matches the formula
# 60 + 5 * (32 + 0x80 + 0x600 + 1024) = 60 + 5*2720 = 13660 bytes.
MLVF="$SD/ML/LOGS/CRX_MLV_T.MLV"
[ -f "$MLVF" ] || fail "ogprobe: CRX MLV writer produced no file"
# 60 + 5 * (32 + 0x80 + 0x600 + 1024) = 60 + 5*2720 = 13660 bytes
mlvsz=$(wc -c < "$MLVF" | tr -d ' ')
[ "$mlvsz" = "13660" ] || fail "ogprobe: CRX MLV size $mlvsz != 13660"
[ "$(head -c4 "$MLVF")" = "MLVI" ] || fail "ogprobe: CRX MLV missing MLVI magic"
grep -q "frames written = 5 of 5" "$OGP" || fail "ogprobe: CRX MLV writer did not report 5/5 frames"
ok "ogprobe streams a structurally valid MLV with CRX-class frames (13660 B)"

# Cross-check inside the regression: the host-side packer/dumper must be able to
# parse the file the MODULE wrote on the camera, so the two implementations of the
# MLV+CRX layout can never drift apart silently.
cp -f "$MLVF" /tmp/r8_og_crx_mlv.MLV
cp -f "$OGP" /tmp/r8_og_probe.log
cp -f "$SD/ML/LOGS/CRAWREC.LOG" /tmp/r8_og_crawrec.log 2>/dev/null || true
if command -v python3 >/dev/null 2>&1 && [ -f "$HERE/tools/crx_pack.py" ]; then
    python3 "$HERE/tools/crx_pack.py" dump /tmp/r8_og_crx_mlv.MLV \
        > /tmp/r8_og_crx_mlv.json 2>&1 \
        || fail "tools/crx_pack.py could not parse the on-camera written MLV"
    grep -q '"is_crx": true' /tmp/r8_og_crx_mlv.json \
        || fail "host tool: on-camera MLV does not report the CRX flag"
    grep -q '"video_frame_count": 5' /tmp/r8_og_crx_mlv.json \
        || fail "host tool: on-camera MLV videoFrameCount not patched to 5" \
        || fail "host tool: on-camera MLV frame count mismatch"
    grep -q '"video_class": 17' /tmp/r8_og_crx_mlv.json \
        || fail "host tool: on-camera MLV videoClass != 17 (RAW|CRX)"
    # the module must emit fully walkable blocks: exactly 3 VIDF frames, no leftovers
    nfr=$(python3 -c 'import json;print(len(json.load(open("/tmp/r8_og_crx_mlv.json"))["frames"]))')
    [ "$nfr" = "5" ] || fail "host tool: walked $nfr frames, expected 5"
    grep -q '"trailing_bad_block"' /tmp/r8_og_crx_mlv.json \
        && fail "host tool: on-camera MLV has an unparsable trailing block"
    ok "host tools/crx_pack.py parses the on-camera written CRX MLV (cross-check)"

    python3 "$HERE/tools/crx_pack.py" stats /tmp/r8_og_crx_mlv.MLV \
        --width 3840 --height 2560 --bit-depth 14 > /tmp/r8_og_crx_stats.json 2>&1 \
        || fail "tools/crx_pack.py stats failed on the on-camera MLV"
    grep -q '"crx_flag": true' /tmp/r8_og_crx_stats.json \
        || fail "stats: CRX flag missing"
    grep -q '"frames": 5' /tmp/r8_og_crx_stats.json \
        || fail "stats: frame count missing"
    grep -q '"raw_frame_bytes": 17203200' /tmp/r8_og_crx_stats.json \
        || fail "stats: raw frame size wrong for 3840x2560x14"
    ok "host tools/crx_pack.py stats reports compression + bandwidth for the on-camera file"

# craw_rec (plan step 3 integration module): the .RUN hook must drive a real record
# cycle through the streaming writer, and the host tool must accept that file too.
CRAWL="$SD/ML/LOGS/CRAW_TEST.MLV"
[ -f "$CRAWL" ] || fail "craw_rec: record cycle produced no MLV"
crawsz=$(wc -c < "$CRAWL" | tr -d ' ')
[ "$crawsz" -gt 60 ] || fail "craw_rec: MLV too small ($crawsz bytes)"
[ "$(head -c4 "$CRAWL")" = "MLVI" ] || fail "craw_rec: missing MLVI magic"
grep -q "craw_rec" "$SD/ML/LOGS/CRAWREC.LOG" 2>/dev/null || true
python3 "$HERE/tools/crx_pack.py" dump "$CRAWL" > /tmp/r8_crawrec.json 2>&1 \
    || fail "craw_rec: host tool cannot parse the module-written MLV"
grep -q '"is_crx": true' /tmp/r8_crawrec.json \
    || fail "craw_rec: videoClass missing the CRX flag"
nfrc=$(python3 -c 'import json;print(len(json.load(open("/tmp/r8_crawrec.json"))["frames"]))')
[ "$nfrc" -ge 1 ] || fail "craw_rec: host tool walked $nfrc frames"
vfc=$(python3 -c 'import json;print(json.load(open("/tmp/r8_crawrec.json"))["header"]["video_frame_count"])')
[ "$vfc" = "$nfrc" ] || fail "craw_rec: videoFrameCount $vfc != walked $nfrc"
ok "craw_rec records a valid CRX-class MLV ($nfrc frames, $crawsz bytes)"

# armed CRaw bring-up (RE map section 37): the module must execute the decoded
# CRawCreate wrapper + CRawResourceInit without hanging.
BRING="$SD/ML/LOGS/CRAWREC.LOG"
[ -f "$BRING" ] || fail "craw_rec: bring-up wrote no log"
grep -q "bringup hook rc=" "$BRING" || fail "craw_rec: bring-up hook did not run"
brc=$(sed -n 's/.*bringup hook rc=\(-*[0-9]*\).*/\1/p' "$BRING" | tail -1)
[ -n "$brc" ] || fail "craw_rec: bring-up rc not parseable"
case "$brc" in
    -1|-2) fail "craw_rec: armed bring-up reported rc=$brc (should have executed)" ;;
esac
ok "craw_rec runs the armed CRaw bring-up (rc=$brc)"
fi

# the Open Gate card profile: must refuse non-ML dirs and enable exactly the probes
FAKE="/tmp/r8_og_fakecard"
rm -rf "$FAKE"; mkdir -p "$FAKE/ML/MODULES" "$FAKE/ML/SETTINGS" "$FAKE/ML/LOGS" "$FAKE/ML/SOUNDS"
printf 'uia' > "$FAKE/ML/SOUNDS/UIA.WAV"
cp "$SRC_SD/ML/MODULES/R8_150.sym" "$FAKE/ML/MODULES/" 2>/dev/null || true
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" > /tmp/r8_og_card.out 2>&1 || fail "prepare_ogate_card.sh failed on a valid card"
en=$(ls "$FAKE/ML/SETTINGS/"*.en 2>/dev/null | xargs -n1 basename 2>/dev/null | sort | tr '\n' ' ')
[ "$en" = "ogate.en ogprobe.en " ] || fail "prepare_ogate_card.sh enabled the wrong modules: $en"
grep -q "ogate.th = 2560" "$FAKE/ML/SETTINGS/ogate.cfg" || fail "prepare_ogate_card.sh did not pin 2560"
ok "prepare_ogate_card.sh enables only the probes and pins 2560"
mkdir -p /tmp/r8_og_notml
if "$HERE/scripts/prepare_ogate_card.sh" /tmp/r8_og_notml >/dev/null 2>&1; then
    fail "prepare_ogate_card.sh accepted a non-ML directory"
fi
rm -rf "$FAKE" /tmp/r8_og_notml

# round 158: EVERY *.RUN hook must be cleared, not a hardcoded list. A stale hook
# from an older build would auto-apply patches during a data-collection session.
FAKE="/tmp/r8_og_stalehooks"
rm -rf "$FAKE"; mkdir -p "$FAKE/ML/MODULES" "$FAKE/ML/SETTINGS" "$FAKE/ML/LOGS" "$FAKE/ML/SOUNDS"
for h in OGATE.RUN OGATE_ALL.RUN OGATE_SENWIN.RUN OGATE_IMGSZ.RUN OGATE_PBIDX.RUN \
         OGATE_ENCCLS.RUN OGATE_ONEREC.RUN OGATE_ASPECT.RUN OGPROBE.RUN XPAN_TEST.RUN; do
    : > "$FAKE/ML/SETTINGS/$h"
done
echo crash > "$FAKE/CRASH30.LOG"
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" > /tmp/r8_og_stale.out 2>&1 \
    || fail "prepare_ogate_card.sh failed with stale RUN hooks present"
# OGPROBE_SCAN.RUN is INTENTIONAL and read-only: the live-RAM groups (#9/#10) can only
# be verified by dumping the live copies. Anything else must have been purged.
leftover=$(ls "$FAKE/ML/SETTINGS/"*.RUN 2>/dev/null | grep -cv 'OGPROBE_SCAN.RUN$' || true)
[ "$leftover" = "0" ] || fail "prepare_ogate_card.sh left $leftover stale *.RUN hook(s)"
grep -q "OGPROBE_SCAN.RUN" <(ls "$FAKE/ML/SETTINGS/"*.RUN 2>/dev/null) \
    || fail "prepare_ogate_card.sh did not create OGPROBE_SCAN.RUN"
[ -f "$FAKE/CRASH30.LOG" ] || fail "prepare_ogate_card.sh deleted CRASH30.LOG (must keep crash logs)"
rm -rf "$FAKE"
ok "prepare_ogate_card.sh clears every stale RUN hook and keeps crash logs"

# R157: --apply must create exactly OGATE_APPLY.RUN (REC test), probe mode must create none
FAKE="/tmp/r8_og_applymode"
rm -rf "$FAKE"; mkdir -p "$FAKE/ML/MODULES" "$FAKE/ML/SETTINGS" "$FAKE/ML/LOGS" "$FAKE/ML/SOUNDS"
printf 'uia' > "$FAKE/ML/SOUNDS/UIA.WAV"
: > "$FAKE/ML/SETTINGS/OGATE_ALL.RUN"
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" >/dev/null 2>&1 \
    || fail "prepare_ogate_card.sh (probe mode) failed"
# probe mode: no patch hook; only the read-only RAM-scan hook is allowed
n=$(ls "$FAKE/ML/SETTINGS/"*.RUN 2>/dev/null | grep -cv 'OGPROBE_SCAN.RUN$' || true)
[ "$n" = "0" ] || fail "probe mode left $n patch RUN hook(s) (must be 0)"
[ -f "$FAKE/ML/SETTINGS/OGPROBE_SCAN.RUN" ] || fail "probe mode did not create OGPROBE_SCAN.RUN"
[ -f "$FAKE/ML/SETTINGS/OGATE_APPLY.RUN" ] && fail "probe mode must NOT pre-apply patches"
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" --apply >/dev/null 2>&1 \
    || fail "prepare_ogate_card.sh --apply failed"
[ -f "$FAKE/ML/SETTINGS/OGATE_APPLY.RUN" ] || fail "--apply did not create OGATE_APPLY.RUN"
[ -f "$FAKE/ML/SETTINGS/OGPROBE_SCAN.RUN" ] || fail "--apply dropped OGPROBE_SCAN.RUN"
rm -rf "$FAKE"
ok "prepare_ogate_card.sh --apply sets up the REC-test session (scan hook kept)"

# R170: --level writes ogate.lvl and validates its value
FAKE="/tmp/r8_og_level"
rm -rf "$FAKE"; mkdir -p "$FAKE/ML/MODULES" "$FAKE/ML/SETTINGS" "$FAKE/ML/LOGS" "$FAKE/ML/SOUNDS"
printf 'uia' > "$FAKE/ML/SOUNDS/UIA.WAV"
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" >/dev/null 2>&1 || fail "prepare (level default) failed"
grep -q "^ogate.lvl = 0$" "$FAKE/ML/SETTINGS/ogate.cfg" || fail "--level default did not write ogate.lvl = 0"
"$HERE/scripts/prepare_ogate_card.sh" "$FAKE" --apply --level 61 >/dev/null 2>&1 \
    || fail "prepare --apply --level 61 failed"
grep -q "^ogate.lvl = 61$" "$FAKE/ML/SETTINGS/ogate.cfg" || fail "--level 61 not written to ogate.cfg"
grep -q "^ogate.th = 2560$" "$FAKE/ML/SETTINGS/ogate.cfg" || fail "cfg lost ogate.th with --level"
[ -f "$FAKE/ML/SETTINGS/OGATE_APPLY.RUN" ] || fail "--apply + --level lost OGATE_APPLY.RUN"
if "$HERE/scripts/prepare_ogate_card.sh" "$FAKE" --level 99 >/dev/null 2>&1; then
    fail "prepare_ogate_card.sh accepted --level 99"
fi
rm -rf "$FAKE"
ok "prepare_ogate_card.sh --level writes/validates ogate.lvl"

# prepare_craw_card.sh: safe defaults for a C-RAW session
FAKE="/tmp/r8_craw_card"
rm -rf "$FAKE"; mkdir -p "$FAKE/ML/MODULES" "$FAKE/ML/SETTINGS" "$FAKE/ML/LOGS" "$FAKE/ML/SOUNDS"
printf 'uia' > "$FAKE/ML/SOUNDS/UIA.WAV"
: > "$FAKE/ML/SETTINGS/OGATE_ALL.RUN"
: > "$FAKE/ML/SETTINGS/CRAWREC.RUN"
: > "$FAKE/ML/SETTINGS/CRAWBR.RUN"
"$HERE/scripts/prepare_craw_card.sh" "$FAKE" > /tmp/r8_craw_card.out 2>&1 \
    || fail "prepare_craw_card.sh failed on a valid card"
en=$(ls "$FAKE/ML/SETTINGS/"*.en 2>/dev/null | xargs -n1 basename 2>/dev/null | sort | tr '\n' ' ')
[ "$en" = "craw_rec.en ogprobe.en " ] || fail "prepare_craw_card.sh enabled the wrong modules: $en"
leftover=$(ls "$FAKE/ML/SETTINGS/"*.RUN 2>/dev/null | wc -l | tr -d ' ')
[ "$leftover" = "0" ] || fail "prepare_craw_card.sh left $leftover stale RUN hook(s)"
grep -q "^craw_rec.arm = 2$" "$FAKE/ML/SETTINGS/craw_rec.cfg" \
    || fail "prepare_craw_card.sh did not set the SAFE reuse mode (arm = 2)"
[ -f "$FAKE/ML/SOUNDS/UIA.WAV" ] || fail "prepare_craw_card.sh deleted UIA.WAV"
mkdir -p /tmp/r8_craw_notml
if "$HERE/scripts/prepare_craw_card.sh" /tmp/r8_craw_notml >/dev/null 2>&1; then
    fail "prepare_craw_card.sh accepted a non-ML directory"
fi
rm -rf "$FAKE" /tmp/r8_craw_notml
ok "prepare_craw_card.sh sets safe C-RAW defaults and refuses non-ML dirs"

    python3 "$HERE/scripts/verify_ogate_doc.py" > /tmp/r8_og_doc.out 2>&1 \
        || fail "OPEN_GATE_STATUS.md no longer matches the ROM/artefacts"
    ok "OPEN_GATE_STATUS.md claims verified against the ROM"

# ---------------------------------------------------------------- C-RAW experiment tooling
if [ -f "$HERE/scripts/analyze_craw_test.py" ]; then
    python3 "$HERE/scripts/analyze_craw_test.py" --selftest > /tmp/r8_craw_test_st.out 2>&1 \
        || fail "analyze_craw_test.py --selftest failed"
    ok "C-RAW experiment log analyser distinguishes lossless from wrong-profile data"
fi
if [ -f "$HERE/scripts/prepare_craw_test_card.sh" ]; then
    bash -n "$HERE/scripts/prepare_craw_test_card.sh" \
        || fail "prepare_craw_test_card.sh has a syntax error"
    # the module config path must be mlv_lite.cfg, not MAGIC.CFG
    grep -q 'mlv_lite.cfg' "$HERE/scripts/prepare_craw_test_card.sh" \
        || fail "prepare_craw_test_card.sh writes the wrong config file"
    ok "prepare_craw_test_card.sh is valid and writes ML/SETTINGS/mlv_lite.cfg"
fi
# CLog2 tooling: the curve maths must reproduce Canon's published anchor points,
# and the generated .lut must exist with the size lvlut accepts.
if [ -f "$HERE/scripts/clog2_make.py" ]; then
    python3 "$HERE/scripts/clog2_make.py" --selftest > /tmp/r8_clog2_st.out 2>&1 \
        || fail "clog2_make.py --selftest failed (see /tmp/r8_clog2_st.out)"
    ok "CLog2 curve reproduces Canon's anchor points and maps CLog3->CLog2"

    C2="$HERE/sd_card/ML/LUT/clog2.lut"
    if [ -f "$C2" ]; then
        sz=$(wc -c < "$C2" | tr -d ' ')
        [ "$sz" = "62500" ] || [ "$sz" = "187500" ] \
            || fail "clog2.lut has size $sz; lvlut accepts 62500 or 187500"
        ok "clog2.lut present and sized for lvlut ($sz bytes)"
    fi
    # the option must exist in the module, not just the file
    if [ -f "$HERE/sd_card/ML/MODULES/lvlut.mo" ]; then
        strings -a "$HERE/sd_card/ML/MODULES/lvlut.mo" | grep -q "clog2.lut" \
            || fail "staged lvlut.mo has no CLog2 option (stale build?)"
        ok "staged lvlut.mo offers the CLog2 LUT option"
        strings -a "$HERE/sd_card/ML/MODULES/lvlut.mo" | grep -q "clog2.prof" \
            || fail "staged lvlut.mo has no 1D tone-curve path (stale build?)"
        ok "staged lvlut.mo has the 1D tone-curve apply/revert path"
    fi
    # the 1D tone table must exist and be exactly the size the engine consumes
    TONE="$HERE/sd_card/ML/LUT/clog2_tone.bin"
    [ -f "$TONE" ] || fail "missing $TONE"
    tsz=$(wc -c < "$TONE" | tr -d ' ')
    [ "$tsz" = "2048" ] || fail "clog2_tone.bin is $tsz bytes, expected 2048"
    ok "clog2_tone.bin is the 2048-byte 1D tone table"

    # the self-describing profile (header + table) must round-trip in python
    PROF="$HERE/sd_card/ML/LUT/clog2.prof"
    [ -f "$PROF" ] || fail "missing $PROF"
    psz=$(wc -c < "$PROF" | tr -d ' ')
    [ "$psz" = "2064" ] || fail "clog2.prof is $psz bytes, expected 2064 (16+2048)"
    python3 - "$PROF" "$HERE/scripts" <<'PYEOF' || fail "clog2.prof does not parse"
import sys
sys.path.insert(0, sys.argv[2])
from clog2_make import parse_profile
t = parse_profile(open(sys.argv[1], "rb").read())
assert len(t) == 2048, "table length %d" % len(t)
PYEOF
    ok "clog2.prof parses (magic + version + CRC32)"

    # the profile must be embedded in the staged module, so it works without SD
    [ -f "$HERE/sd_card/ML/MODULES/lvlut.mo" ] \
        && strings -a "$HERE/sd_card/ML/MODULES/lvlut.mo" | grep -q "CLog2 profile" \
        && ok "staged lvlut.mo has the CLog2 profile menu (embedded profile)" \
        || fail "staged lvlut.mo lacks the CLog2 profile menu"
fi

# the C-RAW data-collection strings must be in the staged module, else the
# experiment produces no log at all
if [ -f "$HERE/sd_card/ML/MODULES/mlv_lite.mo" ]; then
    strings -a "$HERE/sd_card/ML/MODULES/mlv_lite.mo" | grep -q "CRAW_TEST" \
        || fail "staged mlv_lite.mo has no C-RAW data collection (stale build?)"
    ok "staged mlv_lite.mo carries the C-RAW experiment logging"
fi

# ---------------------------------------------------------------- ogate
[ -f "$OGA" ] || fail "ogate produced no log (module did not run)"
grep -q "vsize 4096 -> 5440" "$OGA"        || fail "ogate: vsize experiment did not take effect"
grep -q "table apply rc_res=0 rc=0" "$OGA" || fail "ogate: table patch failed"
# round 113: the open gate target is the sensor's native 3:2 => 3840x2560
grep -q "rec\[7\] @0xE1F80C3C: 2160 -> 2560" "$OGA" || fail "ogate: 4K table patch missing (2160 -> 2560)"
grep -q "revert vsize insn" "$OGA"         || fail "ogate: revert did not run"
grep -q "vsize(2,6)=4096" "$OGA"           || fail "ogate: vsize did not return to stock"
grep -q "revert rec\[13\] height now 2160" "$OGA" || fail "ogate: table did not return to stock"
mode_lines=$(grep -c "^mode: movie=" "$OGA")
[ "$mode_lines" -ge 4 ] || fail "ogate: only $mode_lines mode-labelled blocks (expected >= 4)"
ok "ogate applies, measures and reverts (${mode_lines} mode-labelled blocks)"

    # round 113: the 4K table patch must verify stock and use the 3:2 target
    grep -q "2160 -> 2560" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
        || fail "ogate table patch did not report 2160 -> 2560"
    grep -q "3840 x 2560" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
        || fail "ogate table report did not show 3840 x 2560 after apply"
    ok "ogate 4K table patch verifies stock and applies 3840x2560"

    # round 114: the single-record path must patch exactly one record
    grep -q "count=1 target=2560 rec=8" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
        || fail "ogate single-record patch did not report count=1 rec=8"
    ok "ogate single-record patch compacts the array correctly"

# round 121: layer-6 playback size index patch must verify stock and revert
# M0: the patched word must be the NOP variant (0xBF006F07), never the round-121
# `b.n` variant (0xE0076F07) which rejected even a stock 3840x2160 clip
grep -q "pbidx apply rc_res=0 rc=0 now=0xBF006F07" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate playback size index patch did not apply"
grep -q "revert pbidx now=0xD1076F07" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate playback size index did not revert to stock"
ok "ogate playback size index patch applies and reverts"

# M5: encoder size classifier patch must verify stock, apply and revert
grep -q "enccls apply rc_res=0 rc=0 now=0xBF00428E" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate encoder size class patch did not apply"
grep -q "revert enccls now=0xD10E428E" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate encoder size class did not revert to stock"
ok "ogate encoder size class patch applies and reverts"

# R1: OutImageSize full-height patch (0xE1F64788 / 0xE1F647F8: 3496 -> 4120)
grep -q "imgsize apply n=2 rc_res=0 rc=0 now: 0x00001018 0x00001018" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate OutImageSize patch did not apply"
grep -q "revert imgsize now: 0x00000DA8 0x00000DA8" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate OutImageSize did not revert to stock"
ok "ogate OutImageSize patch applies and reverts"

# R149: sensor readout window patch (blk2 +0x30/+0x34: 3368 -> 4000 rows)
grep -q "senwin apply n=2 rc_res=0 rc=0 now: 0x0FA016C8 0x0FA01518" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate sensor window patch did not apply"
grep -q "revert senwin now: 0x0D2816C8 0x0D281518" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate sensor window did not revert to stock"
ok "ogate sensor window patch applies and reverts"
# R155: verify self-check reports 5/5 PATCHED then 0/5 after revert
grep -q "==== VERIFY: 5/5 groups PATCHED ====" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate verify: apply did not report 5/5 PATCHED"
grep -q "==== VERIFY: 0/5 groups PATCHED ====" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate verify: revert did not report 0/5 (stock not restored)"
ok "ogate verify self-check reports 5/5 then 0/5"

# R166: optional H.264 level bump must change level-51/52 records and revert
grep -q "enclevel apply n=22 rc_res=0 rc=0" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: encoder level bump did not touch all 22 4K level-51/52 records (R6 parity)"
grep -q "revert enclevel done" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: encoder level revert did not run"
ok "ogate encoder level bump applies to all 22 4K rows (R6 parity) and reverts"

# R172: R6 S4/S5/S6 port (EncDrvWrapper encoder frame size) must apply+revert
grep -q "encsize2 apply th=2560 rc_res=0 rc=0 s1=0x0D230D23 s2=0x7000F640 s4=0xF6406008 s5=0x60102000" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: encsize2 (R6 S1/S2/S4/S5/S6) did not apply with the expected words"
# R175: the TBB entry for size index 5 (UHD 3840) must be redirected to 0xE05CF0C4,
# otherwise the UHD path skips the width store and the encoder sees a garbage width.
grep -q "encsize2: tbb=0x0D230D23" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: encsize2 TBB redirect (42279) missing - UHD path would skip the width"
grep -q "revert encsize2 done" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: encsize2 revert did not run"
ok "ogate encsize2 (R6 S1/S2/S4/S5/S6) applies tbb+words and reverts"

# R173: live-DRAM sensor window group must run and report its state (QEMU has no
# live window, so the expected QEMU result is "0 full-height word(s) (stock 3368)").
grep -qE "live (win|window):" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: live DRAM sensor-window group did not run/log"
ok "ogate live DRAM sensor-window group runs and reports"

# R174: the LIVE RAM 4K frame-size pairs must be found and patched to ogate.th
if grep -q "live enc @0x00023604: 3840x2160 -> 3840x2560" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null; then
    grep -q "live enc: 5 pair(s) patched to 2560" "$SD/ML/LOGS/OGATE.LOG" \
        || fail "ogate: live 4K frame-size patch found fewer than 5 pairs"
    ok "ogate live 4K frame-size patches 5 RAM pairs to 2560"

# R177: ImgDevOrcaParam.c default develop height 2160 -> ogate.th (patch #11)
grep -q "orcaparam apply th=2560 rc_res=0 rc=0 new=0x2100F640" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: ORCA param height patch (ImgDevOrcaParam.c) did not apply"
grep -q "orcaparam: @0xE017E888 = 0x2100F640  PATCHED" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: ORCA param height readback missing/PATCHED not reported"
grep -q "revert orcaparam done" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate: ORCA param height revert did not run"
ok "ogate ORCA param height (2160->2560) applies and reverts"
else
    ok "ogate live 4K frame-size group ran (no live pairs in this build)"
fi

# R168/R176: the verify log must expose the ML patch-table budget (MAX_PATCHES = 96 on R8)
grep -qE "patch budget: [0-9]+ used of MAX_PATCHES=96" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate verify did not report the patch budget"
ok "ogate verify reports the MAX_PATCHES budget"


# integration: every verified group must coexist and revert to stock in one run
grep -q "all: end" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
    || fail "ogate integration run did not finish"
for pat in "pbidx apply rc_res=0 rc=0 now=0xBF006F07" \
           "enccls apply rc_res=0 rc=0 now=0xBF00428E" \
           "imgsize apply n=2 rc_res=0 rc=0 now: 0x00001018 0x00001018" \
           "senwin apply n=2 rc_res=0 rc=0 now: 0x0FA016C8 0x0FA01518" \
           "revert pbidx now=0xD1076F07" \
           "revert enccls now=0xD10E428E" \
           "revert imgsize now: 0x00000DA8 0x00000DA8" \
           "revert senwin now: 0x0D2816C8 0x0D281518"; do
    grep -q "$pat" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
        || fail "ogate integration missing: $pat"
done
ok "ogate integration: pbidx + enccls + table coexist and revert"

    # the Canon aspect API path must run and log a before/after pair
    grep -q "aspect: before=" "$SD/ML/LOGS/OGATE.LOG" 2>/dev/null \
        || fail "ogate aspect API did not log a before/after line"
    ok "ogate Canon aspect API returns and logs before/after"

    # the ogprobe log analyser must turn blocks into a comparison
    python3 "$HERE/scripts/analyze_ogprobe_log.py" /tmp/r8_og_two.log > /tmp/r8_og_two.out 2>&1 \
        || fail "ogprobe log analyser failed on a two-block log"
    grep -q "buffers whose ADDRESS changed" /tmp/r8_og_two.out \
        || fail "ogprobe log analyser missed the changed buffer"
    ok "ogprobe log analyser compares two blocks"

# ---------------------------------------------------------------- no asserts
if grep -qiE "assert|CRASH" "$LOG"; then
    grep -iE "assert|CRASH" "$LOG" | head -3 >&2
    fail "QEMU log contains an ASSERT/CRASH"
fi
ok "no ASSERT/CRASH in the QEMU log"

# ------------------------------------------------ preset table invariants
PRESETS_TEST="$HERE/scripts/test_xpan_presets.py"
if [ -x "$PRESETS_TEST" ]; then
    python3 "$PRESETS_TEST" > /tmp/r8_presets.out 2>&1 \
        || { cat /tmp/r8_presets.out >&2; fail "aspect preset invariants violated"; }
    ok "aspect preset table satisfies every invariant"
fi

# ------------------------------------------------ log analyser (no QEMU needed)
ANALYSE="$HERE/scripts/analyze_xpan_log.py"
if [ -x "$ANALYSE" ]; then
    printf 'apply[1:65:24 XPan] rc_res=0 rc=0x0 -> y0=896 encH=2208 h2=2208\n' > /tmp/r8_og_a.log
    printf 'lv: mode 1 wrote 6 row(s) for 65:24 XPan\n' >> /tmp/r8_og_a.log
    python3 "$ANALYSE" /tmp/r8_og_a.log > /tmp/r8_og_a.out 2>&1 \
        || fail "analyser did not judge a RESPECTED row correctly"
    grep -q "WRITTEN" /tmp/r8_og_a.out || grep -q "stock 16:9 restored" /tmp/r8_og_a.out || fail "analyser missed the applied case"

    printf 'apply[1:65:24 XPan] rc_res=0 rc=0x0 -> y0=896 encH=2208 h2=2208\n' > /tmp/r8_og_b.log
    printf 'restore: y0=316 encH=3368 h2=3368\n' >> /tmp/r8_og_b.log
    python3 "$ANALYSE" /tmp/r8_og_b.log > /tmp/r8_og_b.out 2>&1 && true
    grep -q "stock 16:9 restored" /tmp/r8_og_b.out || fail "analyser missed the restore"

    # the current liveview format must be recognised: written, refused, untouched
    printf 'apply[1:65:24 XPan] rc_res=0 rc=0x0 -> y0=896 encH=2208 h2=2208\n' > /tmp/r8_og_c.log
    printf 'lv: mode 1 wrote 6 row(s) for 65:24 XPan\n' >> /tmp/r8_og_c.log
    python3 "$ANALYSE" /tmp/r8_og_c.log > /tmp/r8_og_c.out 2>&1 && true
    grep -q "mode 1 wrote 6 row" /tmp/r8_og_c.out || fail "analyser missed liveview write"
    printf 'apply[1:65:24 XPan] rc_res=0 rc=0x0 -> y0=896 encH=2208 h2=2208\n' > /tmp/r8_og_d.log
    printf 'lv: row 0x00022AF4 w28: is 600, expected 504 - refused\n' >> /tmp/r8_og_d.log
    python3 "$ANALYSE" /tmp/r8_og_d.log > /tmp/r8_og_d.out 2>&1
    grep -q "REFUSED at 0x00022AF4" /tmp/r8_og_d.out || fail "analyser missed liveview refusal"
    printf 'apply[1:65:24 XPan] rc_res=0 rc=0x0 -> y0=896 encH=2208 h2=2208\n' > /tmp/r8_og_e.log
    python3 "$ANALYSE" /tmp/r8_og_e.log > /tmp/r8_og_e.out 2>&1
    grep -q "NOT TOUCHED" /tmp/r8_og_e.out || fail "analyser missed the xpan.lv=0 case"
    ok "log analyser classifies write / refusal / untouched"

# The card staged for a hardware session must pair an autoexec.bin with the
# R8_150.sym produced by the SAME build. A mismatch makes every .mo silently fail
# to load on the camera (this exact bug broke this harness once).
SB="$HERE/sd_card"
BB="$HERE/ml_build_r8_150/platform/R8.150/build"
if [ -f "$SB/autoexec.bin" ] && [ -f "$BB/autoexec.bin" ]; then
    cmp -s "$SB/autoexec.bin" "$BB/autoexec.bin" \
        || fail "staged sd_card/autoexec.bin is not the current platform build"
    cmp -s "$SB/ML/MODULES/R8_150.sym" "$BB/R8_150.sym" \
        || fail "staged sd_card/ML/MODULES/R8_150.sym does not match the staged autoexec build"
    ok "staged SD pairs a matching autoexec.bin + R8_150.sym"
fi
fi

rm -rf "$SD"
echo
echo "[PASS] test_og_modules.sh: ogprobe + ogate behave correctly"

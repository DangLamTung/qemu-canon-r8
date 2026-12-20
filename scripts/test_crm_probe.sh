#!/bin/bash
# QEMU smoke test for crm_exp v3:
#   case A (read-only): probe writes CRM.LOG with props + MVR state, no crash.
#   case B (autotest):  crm.enable=1, autotest=7 -> rawmovie table write (prop 0x17
#                       or RAM fallback), mechaless fallback, LvEncode rawflag;
#                       no crash/assert.
set -uo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
ML_BIN="$HERE/build_R8_150_menu/autoexec.bin"
SRC_SD="$HERE/sd_card"
WAIT="${R8_CRM_WAIT:-26}"
fail() { printf '\033[31m[FAIL]\033[0m %s\n' "$1" >&2; exit 1; }
ok()   { printf '\033[32m[ ok ]\033[0m %s\n' "$1"; }
for f in "$QEMU" "$FLASH/gang100.bin" "$ML_BIN" "$SRC_SD/ML/MODULES/crm_exp.mo"; do
    [ -f "$f" ] || fail "missing $f"
done

run_case() {
    local name="$1" cfg="$2"
    local sd="/tmp/r8_crm_test_${name}" log="/tmp/r8_crm_test_${name}.log"
    rm -rf "$sd"; cp -R "$SRC_SD" "$sd"
    mkdir -p "$sd/ML/SETTINGS" "$sd/ML/LOGS"
    cp -f "$HERE/build_R8_150_menu/R8_150.sym" "$sd/ML/MODULES/R8_150.sym"
    : > "$sd/ML/SETTINGS/crm_exp.en"
    : > "$sd/ML/SETTINGS/CRM.RUN"
    printf '%b' "$cfg" > "$sd/ML/SETTINGS/crm_exp.cfg"
    printf 'module.ignore_crashes = 1\nprop.extra = 1\n' > "$sd/ML/SETTINGS/MAGIC.CFG"
    for e in "$sd"/ML/SETTINGS/*.en; do
        case "$e" in *crm_exp.en) ;; *) rm -f "$e" ;; esac
    done
    echo "=== QEMU case $name (${WAIT}s) ==="
    ( cd "$FLASH" && exec env \
        R8_NO_GRAB=1 R8_KB=1 R8_CCINIT_FEED=1 R8_BOOTREASON=1 R8_SKIP_AKASHI=1 \
        R8_HPCOPY_EMU=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_HWTIMER=1 \
        R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
        R8_OLC_FORCE=1 R8_NO_ALERT=1 R8_OPEN_MENU=3 R8_SENSOR=1 R8_ML_XCM=1 \
        R8_PF3_SIM=0 R8_ML_BIN="$ML_BIN" R8_SD_DIR="$sd" \
        "$QEMU" -M canon-r8 -m 1G -display none ) >"$log" 2>&1 &
    local qpid=$!
    sleep "$WAIT"
    kill "$qpid" 2>/dev/null; wait "$qpid" 2>/dev/null
    pkill -x qemu-system-arm 2>/dev/null || true
    sleep 1
    [ -f "$sd/ML/LOGS/CRM.LOG" ] || { tail -20 "$log"; fail "$name: CRM.LOG not written"; }
    echo "--- CRM.LOG ($name) ---"
    cat "$sd/ML/LOGS/CRM.LOG"
    echo "-----------------------"
    if grep -qE "CRASH|ASSERT|Exception" "$log"; then fail "$name: crash/assert in QEMU log"; fi
}

# ---- case A: read-only ----
run_case ro 'crm.enable = 0\n'
L=/tmp/r8_crm_test_ro/ML/LOGS/CRM.LOG
grep -q "CRM probe v2:" "$L" || fail "ro: missing probe header"
grep -q "PROP_MOVIE_MODE_DX (800000C7)" "$L" || fail "ro: missing MOVIE_MODE_DX probe"
grep -q "PROP_MOVIE_CONTROL_PARAM (800000CC)" "$L" || fail "ro: missing MOVIE_CONTROL_PARAM probe"
grep -q "prop 0x17 rawmovie define: len=208" "$L" || fail "ro: missing prop 0x17"
grep -q "prop 0x12 mechaless define: len=288" "$L" || fail "ro: missing prop 0x12"
grep -q "rawmovie table manager+780" "$L" || fail "ro: missing rawmovie table dump"
grep -q "pool-remap word@E076EA80=0x4E2F2C29, word@E076EA88=0x413E3B38" "$L" || fail "ro: missing pool-remap word dump"
grep -q "evlog word@E0C686C0=0x21064603" "$L" || fail "ro: missing evlog word dump"
grep -q "== write MOVIE_CONTROL_PARAM" "$L" && fail "ro: unexpected property write"
grep -q "== AUTOTEST" "$L" && fail "ro: unexpected autotest"
ok "read-only CRM probe wrote CRM.LOG, no write, no crash"

# ---- case B: autotest all write paths ----
run_case auto 'crm.enable = 1\ncrm.autotest = 8063\ncrm.res_preset = 1\ncrm.outw = 3840\ncrm.outh = 2160\ncrm.rawidx = 4\ncrm.mechaless = 1\ncrm.pool_patch = 0\n'
L=/tmp/r8_crm_test_auto/ML/LOGS/CRM.LOG
grep -q "enable=1 autotest=8063" "$L" || fail "auto: missing autotest header"
grep -q "blk0: 3872 2176 16 8 3855 2167" "$L" || fail "auto: mgr+0x780 block0 not updated"
grep -q "tails: +C0=960 +C4=540" "$L" || fail "auto: tails not updated"
grep -q "idx(+338)=0x4" "$L" || fail "auto: rawmovie index not 4"
grep -q "m658(+658)=1" "$L" || fail "auto: mechaless fallback not set"
grep -q "rawflag(+6C)=0x01" "$L" || fail "auto: lvraw flag not set"
grep -q "st(+18)=1" "$L" || fail "auto: LvEncode arm (st+18) not set"
grep -q "kind(+37A)=03(CRM) bpp(+37E)=0C" "$L" || fail "auto: row kind/bpp not forced"
grep -q "GuiParam: 13F(mechaless)=" "$L" || fail "auto: missing GuiParam dump"
grep -q "applied: 0xF240B510 -> 0x47702001 (readback 0x47702001)" "$L" || fail "auto: mech patch not applied"
grep -q "reverted: word=0xF240B510 (stock OK)" "$L" || fail "auto: mech patch not reverted cleanly"
grep -q "mvr0 patch: applied: 0xF842F000 -> 0xBF002006 (readback 0xBF002006); reverted: word=0xF842F000 (stock OK)" "$L" || fail "auto: mvr0 patch apply/revert"
grep -q "arm-gate patch: applied: 0xF629F68F -> 0xBF002001 (readback 0xBF002001); reverted: word=0xF629F68F (stock OK)" "$L" || fail "auto: arm-gate patch apply/revert"
grep -q "pool-remap patch: applied: 0x4E2F2C29 -> 0x4E292C29 (readback 0x4E292C29), 0x413E3B38 -> 0x412C3B38 (readback 0x412C3B38); reverted: words=0x4E2F2C29/0x413E3B38 (stock OK)" "$L" || fail "auto: pool-remap patch apply/revert"
grep -q "evlog patch: applied: 0x21064603 -> 0x21034603 (readback 0x21034603); reverted: word=0x21064603 (stock OK)" "$L" || fail "auto: evlog patch apply/revert"
# FULL SETUP (bit 4096): single accumulated log write, no 0x800000CC write, no ROM patch
grep -q "== write rawmovie table: 3840x2160" "$L" || fail "auto: FULL SETUP missing table write"
if grep -q "== write MOVIE_CONTROL_PARAM" "$L"; then fail "auto: FULL SETUP must not write 0x800000CC"; fi
grep -q "kind(+37A)=03(CRM) bpp(+37E)=0C" "$L" || fail "auto: FULL SETUP row not forced"
grep -q "== autotest marker: after FULL SETUP ==" "$L" || fail "auto: post-FULL SETUP marker missing (multi-append failed?)"
[ "$(grep -c "CRM probe v2" "$L")" -ge 2 ] || fail "auto: expected FULL SETUP dump + final dump (2 probe blocks)"
grep -q "== pool-remap: NOT applied (crm.pool_patch=0 or boot apply failed)" "$L" || fail "auto: FULL SETUP warning line missing"
if grep -q "== pool-remap patch" "$L"; then fail "auto: FULL SETUP must not apply pool-remap (ROM patch) inside LV"; fi
ok "autotest: table, idx=4, movctl skip, mechaless, lvraw+arm(st+18=1), auto-arm write (bit256), row kind=3/bpp=12, mech+mvr0+arm-gate+pool-remap+evlog patches apply/revert, FULL SETUP(bit4096: table+row, no movctl, no ROM patch in LV, 1 log), no crash"

# ---- case C: boot-time pool-remap (MODULE_INIT) ----
run_case init 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.outw = 3840\ncrm.outh = 2160\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_init/ML/LOGS/CRM.LOG
grep -q "pool-remap patch: applied: 0x4E2F2C29 -> 0x4E292C29 (readback 0x4E292C29), 0x413E3B38 -> 0x412C3B38 (readback 0x412C3B38)" "$L" || fail "init: pool-remap not applied at MODULE_INIT"
grep -q "pool-remap word@E076EA80=0x4E292C29 \[patch on\], word@E076EA88=0x412C3B38 \[patch on\]" "$L" || fail "init: pool-remap words not patched"
ok "init: pool-remap applied at MODULE_INIT (boot, before LiveView)"

# ---- case D: hang watchdog task (pure bit-4096 autotest starts crm_hang) ----
run_case hang 'crm.enable = 1\ncrm.autotest = 4096\ncrm.res_preset = 1\ncrm.outw = 3840\ncrm.outh = 2160\ncrm.rawidx = 4\ncrm.pool_patch = 0\ncrm.pool20 = 0\n'
L=/tmp/r8_crm_test_hang/ML/LOGS/CRM.LOG
grep -q "hang-watch: task will be started after log write" "$L" || fail "hang: FULL SETUP did not announce watchdog"
grep -q "== hang-watch start (heartbeat ~2s" "$L" || fail "hang: watchdog start line missing"
grep -q "== hang-watch t=.* rec=.* act=.* p10=.*p11=" "$L" || fail "hang: heartbeat with pool usage missing"
grep -q "row=03/0C/idx=4" "$L" || fail "hang: heartbeat missing MVR row"
ok "hang: crm_hang task started from FULL SETUP, heartbeat + Pool10/11 usage logged, no crash"

# ---- case E: Crop-safe CRM config (rawpro_unlock=1, Pool 10, stock 22.8M slot) ----
run_case rawpro 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro/ML/LOGS/CRM.LOG
grep -q "pool-remap word@E076EA80=0x4E292C29 \[patch on\]" "$L" || fail "rawpro: pool-remap not applied"
grep -q "rawpath words: D714=0201F042 D9B8=4689E057 4078=2001BF00 4084=F6D0BF00" "$L" || fail "rawpro: rawpath not applied"
grep -q "small-p20 word@E05AF500=0x2C04B2E4 \[patch on\]" "$L" || fail "rawpro: small-p20 not applied"
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied m=1 np=33 md1b=2104E032 grd=BD70D107 k1=68E0E01D sl=016D4DE0 m17=5/1 m34=5/1 m0=0/0 m25=0/0)" "$L" || fail "rawpro: rawpro_unlock=1 Crop-safe check failed"
ok "rawpro: Crop-safe (Pool 10, 22.8M slot, 15 crop modes, FF untouched m0=0/0) applied cleanly, no crash"

# ---- case F: Crop+6K FF CRM config (rawpro_unlock=3, auto Pool 11, 30M slot) ----
run_case rawpro_ff 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 3\ncrm.res_preset = 2\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_ff/ML/LOGS/CRM.LOG
grep -q "pool-remap word@E076EA80=0x4E2C2C29 \[patch on\]" "$L" || fail "rawpro_ff: auto Pool 11 remap not applied"
grep -q "rawpath words: D714=0201F042 D9B8=4689E057 4078=2001BF00 4084=F6D0BF00" "$L" || fail "rawpro_ff: rawpath not applied"
grep -q "small-p20 word@E05AF500=0x2C04B2E4 \[patch on\]" "$L" || fail "rawpro_ff: small-p20 not applied"
grep -q "res_preset=2 (5992x3372) slot=01E00000(30720K) bpool=11 rawpro_unlock=3 (applied m=3 np=58 md1b=2104E032 grd=BD70D107 k1=68E0E01D sl=01E00000 m17=5/1 m34=5/1 m0=4/1 m25=4/1)" "$L" || fail "rawpro_ff: rawpro_unlock=3 Crop+6K FF check failed"
ok "rawpro_ff: Crop+6K FF (auto Pool 11, 30M slot, 15 crop + 12 FF modes = 57 patches) applied cleanly, no crash"

# ---- case G: Bisect A (desc[5] + r7[1] table-only, md1 stays 4) ----
run_case rawpro_bisect 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 1\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_bisect/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied m=1 np=30 md1b=2104D032 grd=F463D107 k1=68E0D01D sl=016D4DE0 m17=5/1 m34=5/1 m0=0/0 m25=0/0)" "$L" || fail "rawpro_bisect: table-only check failed"
ok "rawpro_bisect: Bisect A (np=30 table-only, md1b/grd/k1 stock, m17=5/1) applied cleanly, no crash"

# ---- case H: Bisect B (desc[5] only, r7[0] kept, md1 stays 4) ----
run_case rawpro_bisect2 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 2\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_bisect2/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied m=1 np=15 md1b=2104D032 grd=F463D107 k1=68E0D01D sl=016D4DE0 m17=5/0 m34=5/0 m0=0/0 m25=0/0)" "$L" || fail "rawpro_bisect2: desc-only check failed"
ok "rawpro_bisect2: Bisect B (np=15 desc-only, r7=0 kept, md1b/grd/k1 stock, m17=5/0) applied cleanly, no crash"

# ---- case I: Clean Crop md1=3 (desc[8]+4=3, ch1=1 stock, ch2=3) ----
run_case rawpro_md3_ch3 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 3\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_md3_ch3/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied bs=3 np=3 md1b=2104E032 grd=BD70D107 k1=68E0D01D d8m=3 r7c2=3)" "$L" || fail "rawpro_md3_ch3: clean md1=3 ch2=3 check failed"
ok "rawpro_md3_ch3: Clean Crop md1=3 (np=3, desc[8]+4=3, ch1=1 stock, ch2=3, k1 stock) applied cleanly, no crash"

# ---- case J: Clean Crop md1=3 fallback (Bayer ch2 -> DMA ch=2) ----
run_case rawpro_md3_ch2 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 4\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_md3_ch2/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied bs=4 np=4 md1b=2104E032 grd=BD70D107 k1=68E0D01D d8m=3 r7c2=2)" "$L" || fail "rawpro_md3_ch2: clean md1=3 ch2=2 check failed"
ok "rawpro_md3_ch2: Clean Crop md1=3 fallback (np=4, desc[8]+4=3, ch1=1 stock, ch2=2, k1 stock) applied cleanly, no crash"

# ---- case K: Clean Crop md1=3 with DMA bit21 (desc[5] + r7[1]=[55,2,1], Bayer ch2=1) ----
run_case rawpro_md3_ch1_b5 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 5\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_md3_ch1_b5/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied bs=5 m=1 np=33 md1b=2104E032 grd=BD70D107 k1=68E0D01D sl=016D4DE0 r71c1=2 m17=5/1 m34=5/1 m0=0/0 m25=0/0)" "$L" || fail "rawpro_md3_ch1_b5: bisect=5 check failed"
ok "rawpro_md3_ch1_b5: Clean Crop md1=3 w/ bit21 (np=33, desc[5], r7[1]=[55,2,1], Bayer ch=1, k1 stock) applied cleanly, no crash"

# ---- case L: Clean Crop md1=3 with stock ch2=3 + BoomerSelector:358 overwrite bypass ----
run_case rawpro_md3_ch3_b6 'crm.enable = 1\ncrm.pool_patch = 1\ncrm.pool_sel = 10\ncrm.pool20 = 1\ncrm.small_p20 = 1\ncrm.rawpath = 1\ncrm.p0a_mask = 6\ncrm.rawpro_unlock = 1\ncrm.rawpro_bisect = 6\ncrm.res_preset = 0\ncrm.rawidx = 4\n'
L=/tmp/r8_crm_test_rawpro_md3_ch3_b6/ML/LOGS/CRM.LOG
grep -q "res_preset=0 (3728x2100) slot=016D4DE0(23379K) bpool=10 rawpro_unlock=1 (applied bs=6 np=4 md1b=2104E032 grd=BD70D107 k1=68E0D01D d8m=3 r7c2=3 bsel=E00742A0)" "$L" || fail "rawpro_md3_ch3_b6: bisect=6 check failed"
ok "rawpro_md3_ch3_b6: Clean Crop md1=3 ch2=3 + BoomerSelector:358 bypass (np=4, bsel=E00742A0) applied cleanly, no crash"

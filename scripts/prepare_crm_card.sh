#!/usr/bin/env bash
# Prepare an SD card for the CRM Phase 2 experiment (read-only probe first,
# then opt-in MOVIE_CONTROL_PARAM write).
#
# Enables ONLY crm_exp and clears old RUN hooks/logs. All other modules stay on
# the card but disabled.
#
#   ./scripts/prepare_crm_card.sh                 # /Volumes/EOS_DIGITAL
#   ./scripts/prepare_crm_card.sh /path/to/card
#   ./scripts/prepare_crm_card.sh --eject
#   ./scripts/prepare_crm_card.sh --enable 1      # allow the property write menu
#   ./scripts/prepare_crm_card.sh --container 3   # 3 = CRM
#   ./scripts/prepare_crm_card.sh --bpp 12 --rawidx 4   # 4 = block0 (idx4 -> +0x00)
#   ./scripts/prepare_crm_card.sh --moviesize 5   # 5 = 4K UHD (else keep)
#   ./scripts/prepare_crm_card.sh --res-preset 0  # 0=4K Crop 3728x2100 (Safe P10)
#   ./scripts/prepare_crm_card.sh --outw 3840 --outh 2160   # rawmovie entry (block0)
#   ./scripts/prepare_crm_card.sh --rawpro-unlock 1 # 0=OFF, 1=Crop(P10), 2=FF(P11+30M), 3=Both(P11+30M)
#   ./scripts/prepare_crm_card.sh --tail6 2048 --tail7 1080  # rawmovie w6/w7 (default out/4)
#   ./scripts/prepare_crm_card.sh --mechaless 0   # write PROP_MECHALESS (-1 = keep)
#   WARNING (analysis §28): --mech-patch / --mvr0-patch / --force-mvrparam are RAW
#   Burst STILLS levers (Mop mechaless SW1/SW2 pre-shoot), NOT for CRM movie.
#   Do NOT enable them for CRM; they are never applied by FULL SETUP.
#
#   Test #2 (analysis sec. 49): --pool-patch 1 is DEFAULT = FULL SETUP remaps
#   IBusMem id 12 -> Pool 10 (155.17 MB) at 0xE076EA80 (stock 0x4E2F2C29 ->
#   0x4E292C29) so the 6 x 23.94 MB CRM Bayer buffers can be allocated.
#   Fallback: --pool-target 11 (Pool 11 = 482.38 MB; word -> 0x4E2C2C29).
#   TEST #6 (sec. 61): pool-remap (12->10 + 20->11) is applied at BOOT by
#   MODULE_INIT; FULL SETUP starts the crm_hang watchdog (heartbeat ~1/s +
#   auto DM dump if REC >=6 s) and only writes table+row.  --pool20 0 = control
#   (no Pool 20 remap -> back to MovRecResource:3342).  --hangwatch 0 = off.
#   --evlog default 0 (useless/risky); --rawflag default 0.
#   crm.arm / crm.lv_stop / crm.arm_gate_patch default 0 (old hypotheses, off).
#
# Test flow (camera):
#   1. boot, switch to Movie mode; pick a normal movie mode (e.g. FHD or 4K 25p)
#   2. Debug -> "CRM: log state (read-only)"   --> ML/LOGS/CRM.LOG baseline
#      (1-tap alternative for step 3: "CRM: FULL SETUP (...)" does table+movctl+row+mechaless+lvraw)
#      (shows PROP_MOVIE_MODE_DX / MOVIE_CONTROL_PARAM Container/BitDepth, row,
#       prop 0x17 rawmovie table, prop 0x12 mechaless define, LvEncode rawflag)
#   3. (enable=1) Debug -> "CRM: install rawmovie table"  (block0 = outw x outh)
#      then "CRM: write MOVIE_CONTROL_PARAM=CRM"  (Container=3, BitDepth=12, rawidx=4)
#      optional: "CRM: write PROP_MECHALESS" / "CRM: set LvEncode raw flag"
#   4. Debug -> "CRM: log state" again        --> readback + row/table after write
#   5. record a SHORT clip (2-3 s), stop early; log state again
#   6. Debug -> "CRM: dump Canon DM log" (only outside movie LV; do after leaving
#      movie mode or after reboot, or reboot and dump immediately)
#   7. power off, hand the card back.
#
# Safety: property write only (no ROM patches, no flash). If the camera hangs,
# pull the battery. module.ignore_crashes=1 keeps ML loading after an assert.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC_SD="$HERE/sd_card"
VOL="/Volumes/EOS_DIGITAL"
EJECT=0
ENABLE=0
CONTAINER=3
BPP=12
RAWIDX=4
MOVIESIZE=-1
GOP=-1
QUALITY=-1
OUTW=3728
OUTH=2100
OUT_SET=0
RESPRESET=0
MECH=-1
ARM=0
LVSTOP=0
ARMGATE=0
POOL=1
POOLSEL=10
POOLSEL_SET=0
LVRAW=0
EVLOG=0
POOL20=1
RAWPATH=0
BAYERDMA=0
SRBYPASS=0
SRPROBE=0
P0AMASK=6
RAWPROUNLOCK=0
RAWPROBISECT=0
SKIPALGS=0
SMALLP20=0
CRASHREC=0
HANGW=1
QUIET=0
MVRP0=6
FMVRP=0
MECHP=0
MVR0P=0
TAIL6=-1
TAIL7=-1
while [ $# -gt 0 ]; do
    case "$1" in
        --eject) EJECT=1; shift ;;
        --enable) ENABLE="$2"; shift 2 ;;
        --enable=*) ENABLE="${1#--enable=}"; shift ;;
        --container) CONTAINER="$2"; shift 2 ;;
        --container=*) CONTAINER="${1#--container=}"; shift ;;
        --bpp) BPP="$2"; shift 2 ;;
        --bpp=*) BPP="${1#--bpp=}"; shift ;;
        --rawidx) RAWIDX="$2"; shift 2 ;;
        --rawidx=*) RAWIDX="${1#--rawidx=}"; shift ;;
        --moviesize) MOVIESIZE="$2"; shift 2 ;;
        --moviesize=*) MOVIESIZE="${1#--moviesize=}"; shift ;;
        --gop) GOP="$2"; shift 2 ;;
        --gop=*) GOP="${1#--gop=}"; shift ;;
        --quality) QUALITY="$2"; shift 2 ;;
        --quality=*) QUALITY="${1#--quality=}"; shift ;;
        --res-preset) RESPRESET="$2"; shift 2 ;;
        --res-preset=*) RESPRESET="${1#--res-preset=}"; shift ;;
        --outw) OUTW="$2"; OUT_SET=1; shift 2 ;;
        --outw=*) OUTW="${1#--outw=}"; OUT_SET=1; shift ;;
        --outh) OUTH="$2"; OUT_SET=1; shift 2 ;;
        --outh=*) OUTH="${1#--outh=}"; OUT_SET=1; shift ;;
        --tail6) TAIL6="$2"; shift 2 ;;
        --tail6=*) TAIL6="${1#--tail6=}"; shift ;;
        --tail7) TAIL7="$2"; shift 2 ;;
        --tail7=*) TAIL7="${1#--tail7=}"; shift ;;
        --mechaless) MECH="$2"; shift 2 ;;
        --mechaless=*) MECH="${1#--mechaless=}"; shift ;;
        --arm) ARM="$2"; shift 2 ;;
        --arm=*) ARM="${1#--arm=}"; shift ;;
        --lv-stop) LVSTOP="$2"; shift 2 ;;
        --lv-stop=*) LVSTOP="${1#--lv-stop=}"; shift ;;
        --arm-gate-patch) ARMGATE="$2"; shift 2 ;;
        --arm-gate-patch=*) ARMGATE="${1#--arm-gate-patch=}"; shift ;;
        --pool-patch) POOL="$2"; shift 2 ;;
        --pool-patch=*) POOL="${1#--pool-patch=}"; shift ;;
        --pool-target) POOLSEL="$2"; POOLSEL_SET=1; shift 2 ;;
        --pool-target=*) POOLSEL="${1#--pool-target=}"; POOLSEL_SET=1; shift ;;
        --rawflag) LVRAW="$2"; shift 2 ;;
        --rawflag=*) LVRAW="${1#--rawflag=}"; shift ;;
        --evlog) EVLOG="$2"; shift 2 ;;
        --evlog=*) EVLOG="${1#--evlog=}"; shift ;;
        --pool20) POOL20="$2"; shift 2 ;;
        --pool20=*) POOL20="${1#--pool20=}"; shift ;;
        --rawpath) RAWPATH="$2"; shift 2 ;;
        --rawpath=*) RAWPATH="${1#--rawpath=}"; shift ;;
        --bayer-dma) BAYERDMA="$2"; shift 2 ;;
        --bayer-dma=*) BAYERDMA="${1#--bayer-dma=}"; shift ;;
        --sr-bypass) SRBYPASS="$2"; shift 2 ;;
        --sr-bypass=*) SRBYPASS="${1#--sr-bypass=}"; shift ;;
        --sr-probe) SRPROBE="$2"; shift 2 ;;
        --sr-probe=*) SRPROBE="${1#--sr-probe=}"; shift ;;
        --p0a-mask) P0AMASK="$2"; shift 2 ;;
        --p0a-mask=*) P0AMASK="${1#--p0a-mask=}"; shift ;;
        --rawpro-unlock) RAWPROUNLOCK="$2"; shift 2 ;;
        --rawpro-unlock=*) RAWPROUNLOCK="${1#--rawpro-unlock=}"; shift ;;
        --rawpro-bisect) RAWPROBISECT="$2"; shift 2 ;;
        --rawpro-bisect=*) RAWPROBISECT="${1#--rawpro-bisect=}"; shift ;;
        --skip-algs) SKIPALGS="$2"; shift 2 ;;
        --skip-algs=*) SKIPALGS="${1#--skip-algs=}"; shift ;;
        --small-p20) SMALLP20="$2"; shift 2 ;;
        --small-p20=*) SMALLP20="${1#--small-p20=}"; shift ;;
        --crash-rec) CRASHREC="$2"; shift 2 ;;
        --crash-rec=*) CRASHREC="${1#--crash-rec=}"; shift ;;
        --hangwatch) HANGW="$2"; shift 2 ;;
        --hangwatch=*) HANGW="${1#--hangwatch=}"; shift ;;
        --quiet) QUIET="$2"; shift 2 ;;
        --quiet=*) QUIET="${1#--quiet=}"; shift ;;
        --mvrparam0) MVRP0="$2"; shift 2 ;;
        --mvrparam0=*) MVRP0="${1#--mvrparam0=}"; shift ;;
        --force-mvrparam) FMVRP="$2"; shift 2 ;;
        --force-mvrparam=*) FMVRP="${1#--force-mvrparam=}"; shift ;;
        --mech-patch) MECHP="$2"; shift 2 ;;
        --mech-patch=*) MECHP="${1#--mech-patch=}"; shift ;;
        --mvr0-patch) MVR0P="$2"; shift 2 ;;
        --mvr0-patch=*) MVR0P="${1#--mvr0-patch=}"; shift ;;
        -*) echo "unknown option: $1" >&2; exit 2 ;;
        *) VOL="$1"; shift ;;
    esac
done
[ -d "$VOL/ML/MODULES" ] || { echo "not an ML card: $VOL" >&2; exit 1; }
[ -f "$SRC_SD/ML/MODULES/crm_exp.mo" ] || { echo "missing crm_exp.mo (run build_r8_ml.sh)" >&2; exit 1; }
[ -f "$HERE/build_R8_150_menu/autoexec.bin" ] || { echo "missing autoexec.bin" >&2; exit 1; }
# Sync outw/outh from --res-preset (0..3) unless explicitly overridden.
if [ "$OUT_SET" = "0" ]; then
    case "$RESPRESET" in
        0) OUTW=3728; OUTH=2100 ;;
        1) OUTW=3840; OUTH=2160 ;;
        2) OUTW=5992; OUTH=3372 ;;
        3) OUTW=6000; OUTH=3376 ;;
    esac
fi
# 6K FF (rawpro_unlock 2 or 3) requires 30 MiB/slot x 6 = 180 MiB > Pool 10.
if [ "$RAWPROUNLOCK" = "2" ] || [ "$RAWPROUNLOCK" = "3" ]; then
    if [ "$POOLSEL_SET" = "0" ]; then
        POOLSEL=11
    elif [ "$POOLSEL" != "11" ]; then
        echo "WARNING: rawpro_unlock=$RAWPROUNLOCK (6K FF) needs --pool-target 11 (got $POOLSEL) — crm_exp will auto-force Pool 11 at boot" >&2
    fi
fi
echo "== preparing $VOL for a CRM Phase 2 experiment =="
mkdir -p "$VOL/ML/OLD_BUILD"
if [ ! -f "$VOL/ML/OLD_BUILD/autoexec.bin" ]; then
    [ -f "$VOL/autoexec.bin" ] && cp -f "$VOL/autoexec.bin" "$VOL/ML/OLD_BUILD/autoexec.bin" || true
    [ -f "$VOL/ML/MODULES/R8_150.sym" ] && cp -f "$VOL/ML/MODULES/R8_150.sym" "$VOL/ML/OLD_BUILD/R8_150.sym" || true
fi
if [ -f "$VOL/CRASH99.LOG" ]; then
    mkdir -p "$VOL/ML/OLD_CRASH"
    mv -f "$VOL"/CRASH*.LOG "$VOL"/CRDM*.LOG "$VOL/ML/OLD_CRASH/" 2>/dev/null || true
    echo "archived full CRASH00..99/CRDM logs to $VOL/ML/OLD_CRASH"
fi
cp -f "$HERE/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin"
cp -f "$HERE/build_R8_150_menu/R8_150.sym" "$VOL/ML/MODULES/R8_150.sym"
cp -f "$SRC_SD/ML/MODULES/"*.mo "$VOL/ML/MODULES/"
mkdir -p "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
rm -f "$VOL/ML/SETTINGS/"*.en
: > "$VOL/ML/SETTINGS/crm_exp.en"
printf 'module.ignore_crashes = 1\nprop.extra = 1\n' > "$VOL/ML/SETTINGS/MAGIC.CFG"
printf 'crm.enable = %s\ncrm.container = %s\ncrm.bpp = %s\ncrm.rawidx = %s\ncrm.moviesize = %s\ncrm.gop = %s\ncrm.quality = %s\ncrm.res_preset = %s\ncrm.outw = %s\ncrm.outh = %s\ncrm.tableidx = 4\ncrm.tail6 = %s\ncrm.tail7 = %s\ncrm.mechaless = %s\ncrm.arm = %s\ncrm.lv_stop = %s\ncrm.arm_gate_patch = %s\ncrm.pool_patch = %s\ncrm.pool_sel = %s\ncrm.lvraw = %s\ncrm.evlog = %s\ncrm.pool20 = %s\ncrm.rawpath = %s\ncrm.bayer_dma = %s\ncrm.sr_bypass = %s\ncrm.sr_probe = %s\ncrm.p0a_mask = %s\ncrm.rawpro_unlock = %s\ncrm.rawpro_bisect = %s\ncrm.skip_algs = %s\ncrm.small_p20 = %s\ncrm.crash_rec = %s\ncrm.hangwatch = %s\ncrm.quiet = %s\ncrm.mvrparam0 = %s\ncrm.force_mvrparam = %s\ncrm.mech_patch = %s\ncrm.mvr0_patch = %s\n' \
    "$ENABLE" "$CONTAINER" "$BPP" "$RAWIDX" "$MOVIESIZE" "$GOP" "$QUALITY" "$RESPRESET" "$OUTW" "$OUTH" "$TAIL6" "$TAIL7" "$MECH" "$ARM" "$LVSTOP" "$ARMGATE" "$POOL" "$POOLSEL" "$LVRAW" "$EVLOG" "$POOL20" "$RAWPATH" "$BAYERDMA" "$SRBYPASS" "$SRPROBE" "$P0AMASK" "$RAWPROUNLOCK" "$RAWPROBISECT" "$SKIPALGS" "$SMALLP20" "$CRASHREC" "$HANGW" "$QUIET" "$MVRP0" "$FMVRP" "$MECHP" "$MVR0P" > "$VOL/ML/SETTINGS/crm_exp.cfg"
rm -f "$VOL/ML/SETTINGS/"*.RUN "$VOL/ML/MODULES/LOADING.LCK"
rm -f "$VOL/ML/LOGS/CRM.LOG" "$VOL/ML/LOGS/CRMDM2.LOG" "$VOL/ML/LOGS/OGATE.LOG" "$VOL/ML/LOGS/OGPROBE.LOG" \
      "$VOL/ML/LOGS/RP_HANG.LOG" "$VOL/ML/LOGS/RPDM.LOG" "$VOL/ML/LOGS/MMIO_CHK.LOG" \
      "$VOL/ML/LOGS/MODULES.LOG" "$VOL/ML/LOGS/R8DIAG.LOG" "$VOL"/LOG0000.LOG
echo "crm_exp.cfg:"; cat "$VOL/ML/SETTINGS/crm_exp.cfg"
echo "enabled modules: $(ls "$VOL/ML/SETTINGS/"*.en | xargs -n1 basename | tr '\n' ' ')"
echo "old card build saved in $VOL/ML/OLD_BUILD (restore: cp OLD_BUILD/autoexec.bin ..;"
echo "  cp OLD_BUILD/R8_150.sym ML/MODULES/; rm -f ML/SETTINGS/crm_exp.en)"
if [ "$EJECT" = "1" ]; then sync; diskutil eject "$VOL" >/dev/null && echo "ejected $VOL"; fi

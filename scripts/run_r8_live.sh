#!/usr/bin/env bash
# Mở máy ảo Canon EOS R8 trong cửa sổ macOS với bàn phím điều khiển.
#
#   ./scripts/run_r8_live.sh            # vào Menu
#   ./scripts/run_r8_live.sh olc        # vào màn hình chụp ảnh (Quick Control)
#   ./scripts/run_r8_live.sh lv         # vào màn hình LiveView (EVF HUD)
#   ./scripts/run_r8_live.sh ml-xcm     # LiveView + Bilal ML XCM (autoexec_new.bin)
#   ./scripts/run_r8_live.sh ml-menu    # LiveView + ML Menu đầy đủ (sd_card/ML/FONTS)
#
# Ảnh chụp màn hình: bấm F12 -> /tmp/r8_shot_*.ppm
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"

MODE="${1:-menu}"

if [ ! -x "$QEMU" ]; then
    echo "Chưa build QEMU. Chạy:"
    echo "  cd $HERE/qemu-eos-master/build && ninja qemu-system-arm"
    exit 1
fi

cat <<'EOF'
┌──────────────────────────────────────────────────────────────┐
│  Canon EOS R8 trong QEMU — điều khiển bằng bàn phím Mac      │
├──────────────────────────────────────────────────────────────┤
│  L            LiveView (màn hình EVF + HUD chụp ảnh)         │
│  Q            màn hình CHỤP ẢNH (Quick Control)              │
│  M            MENU                                           │
│  ↑ ↓          di chuyển thanh chọn trong Menu                │
│  ← →          đổi giá trị trong panel (vd 4K <-> FHD)        │
│  Enter        SET  (mở mục / panel cài đặt)                  │
│  Esc          BACK (đóng panel)                              │
│  [  ]         tab trước / tab kế (WHEEL_LEFT / WHEEL_RIGHT)  │
│  1 … 9, 0     nhảy thẳng tab 1..10                           │
│  I            INFO — đổi chế độ hiển thị HUD (O: đổi LV_OVERLAYS_MODE) │
│  T / Del / BS TRASH — bật/tắt ML Menu (chế độ ml-menu;       │
│               lần đầu bấm Enter để qua màn hình welcome ML)  │
│  P            PLAY (trong ml-menu)                           │
│  R            REC — bắt đầu/dừng quay (BGMT_REC)             │
│  H            nửa cò (BGMT_PRESS_HALFSHUTTER)                │
│  -  =         thumb wheel xuống / lên (BGMT_WHEEL_DOWN/UP)   │
│  Z            zoom in (BGMT_PRESS_ZOOM_IN)                   │
│  F12          chụp ảnh màn hình -> /tmp/r8_shot_*.ppm        │
│                                                              │
│  R8_GFX_CROP=0  -> hiện toàn bộ buffer (UI sẽ nằm 1 góc)     │
│  Thoát: đóng cửa sổ hoặc Ctrl+C                              │
└──────────────────────────────────────────────────────────────┘
EOF

COMMON=(
    R8_NO_GRAB=1
    R8_KB=1
    R8_CCINIT_FEED=1
    R8_BOOTREASON=1
    R8_SKIP_AKASHI=1
    R8_HPCOPY_EMU=1
    R8_STUB_FONTS=1
    R8_STUB_DBG=1
    R8_HWTIMER=1
    R8_INTC_TICK=32
    R8_INTC_TICK_MS=10
    R8_A000_ID=27
    R8_MEMIF_MASK=1
)

case "$MODE" in
ml-menu)
    ML_BIN="$HERE/build_R8_150_menu/autoexec.bin"
    if [ ! -f "$ML_BIN" ]; then
        echo "Khong thay ML binary: $ML_BIN" >&2
        exit 1
    fi
    EXTRA=(
        R8_OPEN_MENU=3 R8_OLC_FORCE=1 R8_NO_ALERT=1
        "R8_SENSOR=${R8_SENSOR:-1}"
        R8_ML_XCM=1 "R8_SD_DIR=$HERE/sd_card"
        "R8_ML_BIN=$ML_BIN"
    )
    echo "[run] chế độ: LiveView + ML Menu đầy đủ (build_R8_150_menu/autoexec.bin)"
    ;;
ml-xcm)
    ML_BIN="$HERE/build_R8_150_helloworld/autoexec_new.bin"
    if [ ! -f "$ML_BIN" ]; then
        echo "Khong thay ML binary: $ML_BIN" >&2
        exit 1
    fi
    EXTRA=(
        R8_OPEN_MENU=3 R8_OLC_FORCE=1 R8_NO_ALERT=1
        "R8_SENSOR=${R8_SENSOR:-1}"
        R8_ML_XCM=1 "R8_SD_DIR=$HERE/sd_card"
        "R8_ML_BIN=$ML_BIN"
    )
    echo "[run] chế độ: LiveView + Bilal ML XCM (autoexec_new.bin)"
    ;;
lv|liveview)
    EXTRA=(R8_OPEN_MENU=3 R8_OLC_FORCE=1 R8_NO_ALERT=1 "R8_SENSOR=${R8_SENSOR:-1}")
    echo "[run] chế độ: LiveView (StartLiveViewApp)"
    ;;
olc)
    EXTRA=(R8_OPEN_MENU=2 R8_OLC_FORCE=1 R8_NO_ALERT=1)
    echo "[run] chế độ: màn hình chụp ảnh (Quick Control)"
    ;;
menu)
    EXTRA=(R8_OPEN_MENU=1 R8_TABID=9 R8_OLC_FORCE=1 R8_NO_ALERT=1)
    echo "[run] chế độ: Menu"
    ;;
*)
    echo "Tham số không hợp lệ: $MODE (dùng 'menu', 'olc', 'lv', 'ml-xcm', hoặc 'ml-menu')" >&2
    exit 2
    ;;
esac

cd "$FLASH"
exec env "${COMMON[@]}" "${EXTRA[@]}" \
    "$QEMU" -M canon-r8 -m 1G -display cocoa

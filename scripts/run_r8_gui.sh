#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-ml-menu}"
PORT="${R8_GUI_PORT:-8787}"
exec python3 "$ROOT/scripts/r8_gui.py" --mode "$MODE" --port "$PORT"

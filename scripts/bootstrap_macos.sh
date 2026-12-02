#!/bin/bash
# Build qemu-system-arm (machine canon-r8) tren macOS arm64 tu repo nay.
# Idempotent: chay lai nhieu lan cung duoc.
#
#   ./scripts/bootstrap_macos.sh            # configure + build
#   ./scripts/bootstrap_macos.sh --clean    # xoa build/ roi build lai tu dau
#
# Ghi chu: fork qemu-eos (QEMU 6.1.93) khong kem submodule dtc va vai blob
# pc-bios, nen script nay:
#   - build libfdt cuc bo trong third_party/ (QEMU arm-softmmu bat buoc co fdt)
#   - tao file placeholder rong cho cac blob pc-bios khong dung tren ARM
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/qemu-eos-master"
BUILD="$SRC/build"
TP="$ROOT/third_party"
DTC_PREFIX="$TP/dtc-install"
MESON_VENV="$ROOT/.mesonvenv"

if [ "${1:-}" = "--clean" ]; then
    rm -rf "$BUILD"
fi

echo "== 1/5 kiem tra toolchain =="
for t in git ninja pkg-config python3 cc; do
    command -v "$t" >/dev/null || { echo "Thieu $t (brew install ...)" >&2; exit 1; }
done
pkg-config --exists glib-2.0 || { echo "Thieu glib (brew install glib)" >&2; exit 1; }
pkg-config --exists pixman-1 || { echo "Thieu pixman (brew install pixman)" >&2; exit 1; }

echo "== 2/5 meson 0.63.3 trong venv (QEMU 6.1 khong hop meson 1.x) =="
if [ ! -x "$MESON_VENV/bin/meson" ]; then
    python3 -m venv "$MESON_VENV"
    "$MESON_VENV/bin/pip" install -q "meson==0.63.3" setuptools
fi
export PATH="$MESON_VENV/bin:$PATH"
echo "   meson $("$MESON_VENV/bin/meson" --version)"

echo "== 3/5 libfdt cuc bo =="
if [ ! -f "$DTC_PREFIX/lib/libfdt.a" ]; then
    mkdir -p "$TP"
    if [ ! -d "$TP/dtc-v1.7.0" ]; then
        curl -sSL -o "$TP/dtc.tar.gz" \
            https://git.kernel.org/pub/scm/utils/dtc/dtc.git/snapshot/dtc-v1.7.0.tar.gz
        tar xzf "$TP/dtc.tar.gz" -C "$TP"
    fi
    NCPU="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"
    make -C "$TP/dtc-v1.7.0" -j"$NCPU" \
        NO_PYTHON=1 NO_YAML=1 NO_VALGRIND=1 libfdt/libfdt.a
    mkdir -p "$DTC_PREFIX/lib/pkgconfig" "$DTC_PREFIX/include"
    cp "$TP/dtc-v1.7.0/libfdt/libfdt.a" "$DTC_PREFIX/lib/"
    cp "$TP/dtc-v1.7.0/libfdt/fdt.h" "$TP/dtc-v1.7.0/libfdt/libfdt.h" \
       "$TP/dtc-v1.7.0/libfdt/libfdt_env.h" "$DTC_PREFIX/include/"
    cat > "$DTC_PREFIX/lib/pkgconfig/libfdt.pc" <<EOF
prefix=$DTC_PREFIX
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: libfdt
Description: Flat Device Tree manipulation
Version: 1.7.0
Libs: -L\${libdir} -lfdt
Cflags: -I\${includedir}
EOF
fi
export PKG_CONFIG_PATH="$DTC_PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export CFLAGS="-I$DTC_PREFIX/include${CFLAGS:+ $CFLAGS}"
export LDFLAGS="-L$DTC_PREFIX/lib${LDFLAGS:+ $LDFLAGS}"

echo "== 4/5 chuan bi source (quyen + placeholder pc-bios) =="
chmod +x "$SRC/configure" "$SRC/scripts/git-submodule.sh" \
    "$SRC/tests/tcg/configure.sh" "$SRC/scripts/entitlement.sh"
python3 - "$SRC" <<'PY'
import re, os, sys
src = sys.argv[1]
p = os.path.join(src, 'pc-bios', 'meson.build')
s = open(p).read()
m = re.search(r"blobs = files\((.*?)\n\)", s, re.S)
names = re.findall(r"'([^']+)'", m.group(1)) if m else []
made = []
for n in names:
    f = os.path.join(src, 'pc-bios', n)
    if not os.path.exists(f):
        open(f, 'w').close()
        made.append(n)
if made:
    print("   tao %d blob placeholder: %s" % (len(made), ", ".join(made)))
PY

echo "== 5/5 configure + build =="
mkdir -p "$BUILD"
cd "$BUILD"
if [ ! -f build.ninja ]; then
    ../configure --target-list=arm-softmmu --disable-werror --disable-docs \
        --disable-guest-agent --disable-tools --disable-blobs
fi
ninja qemu-system-arm

echo
echo "XONG: $BUILD/qemu-system-arm"
"$BUILD/qemu-system-arm" -M help 2>&1 | grep canon-r8 || true

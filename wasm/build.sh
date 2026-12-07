#!/usr/bin/env bash
# Builds wasm/dist/hamlib.{js,wasm} - Hamlib compiled to WebAssembly with all
# serial-capable rig/rotator/amp backends, an Asyncify'd Web Serial port shim
# (hamlib_wasm_port.c), and a small exported control API (hamlib_wasm_api.c,
# hamlib_wasm_caps.c). See wasm/test/index.html to try it in a browser.
#
# Self-contained: installs its own local copy of emsdk under wasm/.emsdk/ if
# emcc isn't already on PATH (nothing system-wide, nothing outside this repo).
# Still needs autoreconf/automake/libtool/pkg-config on PATH for ./bootstrap -
# those come from the OS package manager, so this script checks for them and
# tells you the install command rather than running one for you.
set -e

cd "$(dirname "$0")/.."
ROOT=$(pwd)
BUILD="$ROOT/wasm/build"
DIST="$ROOT/wasm/dist"
EMSDK_DIR="$ROOT/wasm/.emsdk"

missing=""
for tool in autoreconf automake libtoolize pkg-config git python3; do
    command -v "$tool" >/dev/null || missing="$missing $tool"
done

if [ -n "$missing" ]; then
    echo "Missing required tool(s):$missing" >&2

    if command -v apt-get >/dev/null; then
        echo "Install with: sudo apt-get install autoconf automake libtool pkg-config git python3" >&2
    elif command -v dnf >/dev/null; then
        echo "Install with: sudo dnf install autoconf automake libtool pkgconf-pkg-config git python3" >&2
    elif command -v brew >/dev/null; then
        echo "Install with: brew install autoconf automake libtool pkg-config git python3" >&2
    fi

    exit 1
fi

if ! command -v emconfigure >/dev/null; then
    if [ -f "$EMSDK_DIR/emsdk_env.sh" ]; then
        . "$EMSDK_DIR/emsdk_env.sh"
    else
        echo "emcc not found - installing a local copy of emsdk under wasm/.emsdk/ (one-time, ~1GB)"
        git clone --depth 1 https://github.com/emscripten-core/emsdk.git "$EMSDK_DIR"
        "$EMSDK_DIR/emsdk" install latest
        "$EMSDK_DIR/emsdk" activate latest
        . "$EMSDK_DIR/emsdk_env.sh"
    fi
fi

if [ ! -x ./configure ]; then
    ./bootstrap
fi

mkdir -p "$BUILD" "$DIST"
cd "$BUILD"

# --without-libusb drops the handful of raw-USB/libusb backends (funcube,
# si570avrusb, dds60, flexradio's dttsp/sdr1k, ...) that Web Serial could
# never reach anyway. --disable-winradio drops the proprietary WiNRADiO
# driver backend, which needs linux/types.h - not present in the Emscripten
# sysroot and not a CAT-serial radio regardless.
[ -f Makefile ] || emconfigure ../../configure \
    --without-libusb --without-indi --disable-shared --enable-static \
    --disable-winradio

# Build only src/ (and the backend libs it depends on) - tests/ builds
# native CLI tools (rigctl, rigctld, ...) that link libhamlib.a into their
# own executables and don't have the wasm_serial_* symbols our port shim
# needs; we only want libhamlib.a itself to feed into the emcc link below.
emmake make -C src -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"

# ASYNCIFY_STACK_SIZE: the default (4KB) is too small for Hamlib's real call
# depth (rig_open -> icom_rig_open -> icom_transaction -> icom_one_transaction
# -> write/poll, plus retries) and aborts with "unreachable ... try increasing
# it" partway through a real rig_open(). 128KB was verified sufficient against
# the Icom CI-V backend's open/retry/timeout path; bump further if a deeper
# backend hits the same abort.
emcc -I ../../include -I . \
    ../hamlib_wasm_port.c ../hamlib_wasm_api.c ../hamlib_wasm_caps.c \
    src/.libs/libhamlib.a \
    -o "$DIST/hamlib.js" \
    -sASYNCIFY -sASYNCIFY_STACK_SIZE=131072 -sALLOW_MEMORY_GROWTH=1 \
    -sEXPORTED_RUNTIME_METHODS=cwrap,ccall \
    -sEXPORTED_FUNCTIONS=_hamlib_open,_hamlib_close,_hamlib_get_freq,_hamlib_set_freq,_hamlib_get_mode,_hamlib_set_mode,_hamlib_get_ptt,_hamlib_set_ptt,_hamlib_set_debug_level,_hamlib_list_rigs,_malloc,_free \
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createHamlibModule

cp ../hamlib-serial-bridge.js "$DIST/"

# Package dist/ for the release that ka9q_ubersdr's build-js.sh fetches. That
# script unpacks straight into static/hamlib/, so the files have to sit at the
# archive root - hence zipping from inside $DIST rather than zipping the
# directory itself. Delete any previous archive first so a re-run can't wrap
# the last run's zip up inside the new one.
rm -f "$DIST/dist.zip"
(cd "$DIST" && zip -q -r dist.zip . -x dist.zip)

echo "Built $DIST/hamlib.js + hamlib.wasm"
echo "Packaged $DIST/dist.zip"

# Publish the test harnesses + built module under docs/ so GitHub Pages (repo
# settings: Pages -> Deploy from branch -> /docs) can serve them straight from
# this repo, no separate hosting needed. Mirrors wasm/{dist,test}'s layout
# exactly so the test pages' existing relative paths (../dist/hamlib.js,
# ../hamlib-serial-bridge.js) work unmodified.
DOCS="$ROOT/docs"
mkdir -p "$DOCS/dist" "$DOCS/test"
cp "$DIST/hamlib.js" "$DIST/hamlib.wasm" "$DIST/hamlib-serial-bridge.js" "$DOCS/dist/"
cp "$ROOT/wasm/hamlib-serial-bridge.js" "$DOCS/hamlib-serial-bridge.js"
cp "$ROOT/wasm/test/"*.html "$DOCS/test/"

cat > "$DOCS/index.html" <<'EOF'
<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>Hamlib WASM test pages</title>
<style>
  body { font-family: system-ui, sans-serif; max-width: 640px; margin: 3em auto; padding: 0 1em; }
  li { margin: 0.5em 0; }
</style>
</head>
<body>
<h1>Hamlib WASM test pages</h1>
<ul>
  <li><a href="test/index.html">Hamlib WASM + Web Serial test</a> - full rig connect/freq/mode/PTT harness</li>
  <li><a href="test/soak.html">Soak test</a> - long-running polling stress test</li>
  <li><a href="test/webserial-minimal.html">Minimal Web Serial probe</a> - raw Web Serial API, no hamlib/wasm</li>
</ul>
</body>
</html>
EOF

echo "Published test pages + hamlib.js/hamlib.wasm to $DOCS"

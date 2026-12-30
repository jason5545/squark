#!/bin/bash
# Run the same clip in a throwaway Wine prefix with the video handoff off/on.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
rt=${2:-"$HOME/Library/Application Support/squark/runners/wine-11.21-highball"}
rt=$(cd "$rt" && pwd)
movie=${1:?usage: run-mfrace.sh <moving 4K MP4 without magenta> [runtime]}
movie="$(cd "$(dirname "$movie")" && pwd)/$(basename "$movie")"
root=${MSFS_SRC:-"$HOME/GitHub/msfs-src"}
test ! -e "$root/game-launch.lock" || { echo "Simulator in use" >&2; exit 2; }
test -r "$movie" && test -x "$here/build/mfrace.exe" || exit 2
export HADRON_DLL_OVERLAY="$rt/lib/graphics/d3dmetal"
test -f "$HADRON_DLL_OVERLAY/aarch64-windows/sqvideo.dll" || exit 2
export SQUARK_D3DMETAL=1 SQUARK_VIDEO_DEBUG=1 D3DM_ENABLE_METALFX=1 HADRON_MAC_BACKGROUND=1 HB_FEX_MAPJIT=1
export D3DM_NVNGX_PATH="Z:${HADRON_DLL_OVERLAY//\//\\}\\aarch64-windows"
export WINEDLLOVERRIDES='mscoree,mshtml=;d3d10,d3d11,d3d12,d3d12core,dxgi,nvapi64,nvngx=b'
gst="$rt/lib/GStreamer.framework/Versions/1.0"
export GST_PLUGIN_PATH="$gst/lib/gstreamer-1.0" GST_PLUGIN_SYSTEM_PATH="$gst/lib/gstreamer-1.0"
export GST_PLUGIN_SCANNER="$gst/libexec/gstreamer-1.0/gst-plugin-scanner"
mkdir -p "$root/hadron-test"
work=$(mktemp -d "$root/hadron-test/mfrace.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
export GST_REGISTRY="$work/gst.bin" TMO=90
for sync in 0 1; do
    out="$work/test-$sync"
    export SQUARK_VIDEO_SYNC=$sync
    "$here/../hadron/run.sh" "$rt" "$work/pfx" "$out" "$here/build/mfrace.exe" "Z:${movie//\//\\}" 405 16
    echo "SQUARK_VIDEO_SYNC=$sync"
    tail -2 "$out/stdout.txt"
    if [ "$sync" = 0 ]; then
        if grep -q '^exit=0 ' "$out/run.txt"; then
            echo "Baseline did not reproduce. Inconclusive." >&2
            exit 3
        fi
        grep -q '^exit=4 ' "$out/run.txt"
        grep -q 'RESULT FLASH' "$out/stdout.txt"
        ! grep -q 'squark-video: queued' "$out/stderr.txt" || exit 1
    else
        grep -q '^exit=0 ' "$out/run.txt"
        grep -q 'RESULT PASS' "$out/stdout.txt"
        grep -q 'queued 360 frames hr=00000000' "$out/stderr.txt"
    fi
done

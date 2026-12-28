#!/bin/bash
# CPU-only Wine boundary test. Never put the mock Unix library in a real runner.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
id=wine-11.21-highball
base=${WINE_TREE:-$HOME/GitHub/squark-app/scratch/runtimes/$id}
runner=${RUNNER:-$HOME/Library/Application Support/squark/runners/$id}
tmp=$HOME/GitHub/msfs-src/hadron-test
mkdir -p "$tmp"
work=$(mktemp -d "$tmp/push-draw-XXXXXXXX")
cleanup() {
    if [ -d "$work/pfx/drive_c/users" ] && [ -n "$(find "$work/pfx/drive_c/users" -type f -print -quit)" ]; then
        echo "測試 prefix 有結果檔，保留 $work" >&2
    else
        rm -rf -- "$work"
    fi
}
trap cleanup EXIT
python3 -B "$here/test-gates.py" "${VKD3D_SRC:-$HOME/GitHub/vkd3d-proton-steamac}"
"$here/build.sh" "$base/wine" "$base/build" "$work/bench"
cp -cR "$runner" "$work/rt"
unix="$work/rt/lib/wine/aarch64-unix"
test ! -L "$work/rt" && test ! -L "$unix" || exit 1
mv "$work/bench/mock.so" "$unix/winevulkan.so"
export SQUARK_VK_TEST_ONLY=1 VK_DRIVER_FILES="$work/empty-icd.json"
export WINEDLLOVERRIDES='winemac.drv,mscoree,mshtml=' WINEDEBUG=-all
export WINELOADER="$unix/wine" WINESERVER="$work/rt/bin/wineserver"
export WINEDLLPATH="$work/rt/lib/wine/aarch64-windows:$unix" WINEPREFIX="$work/pfx"
export PATH="$work/rt/bin:$PATH"
cd "$work/bench"
timeout 90 "$WINELOADER" wineboot --init
"$WINESERVER" -w
for i in 1 2 3; do
    timeout 45 "$WINELOADER" "$work/bench/bench.exe" 1 | tee "$work/$i.txt"
    "$WINESERVER" -w
done
python3 -B "$here/compare.py" "$work"/{1,2,3}.txt

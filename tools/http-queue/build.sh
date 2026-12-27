#!/bin/bash
# 從已套 Wine 0079 的建置目錄產生單一 prefix 用的兩個檔案，以及 x64 測試程式。
# 不改已安裝的 Wine 或 prefix。第二個參數是空白的輸出資料夾。
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
build=$(cd "${1:?Wine build directory}" && pwd)
out=${2:?output directory}
mkdir -p "$out"
out=$(cd "$out" && pwd)
for file in httpapi.dll sqhttp.sys httpqueue.exe; do
    if [ -e "$out/$file" ]; then echo "已存在 $out/$file" >&2; exit 1; fi
done
work=$(mktemp -d "$build/.http-queue.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror \
    "$here/httpqueue.c" -o "$work/httpqueue.exe" -lhttpapi -lws2_32
cd "$build"
make -j"${JOBS:-4}" dlls/httpapi/aarch64-windows/httpapi.dll dlls/http.sys/aarch64-windows/http.sys
# 保留驅動程式的 Wine 內建標記。httpapi.dll 只在這個 prefix 採用 native,builtin，
# 另用原版連結規則移除 --wine-builtin，避免載入器改用共用 runner 裡的舊檔。
python3 - "${work##*/}" <<'PY'
from pathlib import Path
import sys
work = Path(sys.argv[1])
key = 'dlls/httpapi/aarch64-windows/httpapi.dll:'
makefile = Path('Makefile').read_text()
rule = []
for line in makefile[makefile.index(key):].splitlines():
    if rule and not line.startswith((' ', '\t')):
        break
    rule.append(line)
rule = '\n'.join(rule)
if rule.count('--wine-builtin') != 1 or rule.count('tools/winegcc/winegcc -o') != 1:
    raise SystemExit('Wine 連結規則已變更，請檢查 httpapi 目標。')
rule = rule.replace(key, f'{work}/httpapi.dll:').replace(' -Wl,--wine-builtin ', ' ')
(work / 'local.mk').write_text('include Makefile\n' + rule + '\n')
PY
make -f "$work/local.mk" "${work##*/}/httpapi.dll"
cp dlls/http.sys/aarch64-windows/http.sys "$work/sqhttp.sys"
llvm-strip --strip-debug "$work/httpapi.dll" "$work/sqhttp.sys"
cp "$work/httpapi.dll" "$work/sqhttp.sys" "$work/httpqueue.exe" "$out/"

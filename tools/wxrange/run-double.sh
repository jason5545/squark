#!/bin/bash
# Run a test exe under a runtime with DYLD_INSERT_LIBRARIES applied directly to the Wine loader.
# (Assigning DYLD_* to a /bin/bash entry script is stripped by SIP before the script runs.)
# usage: run-double.sh <runtime dir> <prefix dir> <out dir> <exe> <dylib or -> [args...]
set -u
RT=$(cd "$1" && pwd); PFX=$2; OUT=$3; EXE=$4; DY=$5; shift 5
wine_unix="$RT/lib/wine/aarch64-unix"; wine_pe="$RT/lib/wine/aarch64-windows"
if [ ! -d "$wine_unix" ]; then wine_unix="$RT/lib/wine/x86_64-unix"; wine_pe="$RT/lib/wine/x86_64-windows"; fi
export WINELOADER="$wine_unix/wine" WINESERVER="$RT/bin/wineserver"
export WINEDLLPATH="$wine_pe:$wine_unix" PATH="$RT/bin:$PATH"
export WINEPREFIX="$PFX" WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES=${WINEDLLOVERRIDES:-"mscoree,mshtml="}
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
cp -c "$EXE" "$OUT/" 2>/dev/null || cp "$EXE" "$OUT/"
cd "$OUT"
{ echo "runtime=$RT"; echo "prefix=$PFX"; echo "exe=$(basename "$EXE") $*"; echo "WINEDEBUG=$WINEDEBUG"
  echo "dylib=$DY"; date '+start %T'; } > run.txt
[ -f "$WINEPREFIX/system.reg" ] || { "$WINELOADER" wineboot --init > boot.txt 2>&1; "$WINESERVER" -w 2>/dev/null; }
start=$(perl -MTime::HiRes=time -e 'printf "%.3f", time')
if [ "$DY" = - ]; then
    timeout "${TMO:-60}" "$WINELOADER" "$OUT/$(basename "$EXE")" "$@" > stdout.txt 2> stderr.txt
else
    timeout "${TMO:-60}" /usr/bin/env DYLD_INSERT_LIBRARIES="$DY" "$WINELOADER" "$OUT/$(basename "$EXE")" "$@" > stdout.txt 2> stderr.txt
fi
rc=$?
end=$(perl -MTime::HiRes=time -e 'printf "%.3f", time')
echo "exit=$rc wall=$(echo "$end - $start" | bc)" >> run.txt
"$WINESERVER" -k 2>/dev/null; "$WINESERVER" -w 2>/dev/null
exit 0

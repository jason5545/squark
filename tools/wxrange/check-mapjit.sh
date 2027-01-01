#!/bin/bash
# Controlled-failure test for HB_FEX_MAPJIT remap ownership:
#   check-mapjit.sh <runtime dir> [<work dir>]
# ok: MAP_JIT at requested address; fallback: plain mapping recovers the address;
# both: both hints miss, foreign marker mapping must survive and allocation must fail.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
rt=${1:?usage: check-mapjit.sh <runtime dir> [<work dir>]}
work=${2:-$(mktemp -d "${TMPDIR:-/tmp}/mapjit.XXXXXX")}
repo=$(cd "$here/../.." && pwd)
dylib="$here/build/mapjit_double.dylib"
test -f "$dylib" && test -x "$here/build/mapjit_test.exe" || "$here/build.sh" >/dev/null
mkdir -p "$work"
work=$(cd "$work" && pwd)
cd "$repo"
fail=0
for mode in ok fallback both; do
    out="$work/$mode"
    mkdir "$out" "$work/pfx-$mode"
    (set -C; : > "$work/mmap-$mode.log")
    mode_env=ok; [ "$mode" = fallback ] && mode_env=wrong; [ "$mode" = both ] && mode_env=both
    HB_FEX_MAPJIT=1 SQ_TEST_MAPJIT_SIZE=0x30000 SQ_TEST_MAPJIT_MODE="$mode_env" \
        SQ_TEST_MMAP_LOG="$work/mmap-$mode.log" WINEDEBUG=err+all TMO=60 \
        bash "$here/run-double.sh" "$rt" "$work/pfx-$mode" "$out" "$here/build/mapjit_test.exe" "$dylib" "$mode"
    perl -pi -e 's/\r$//' "$out/stdout.txt" "$out/stderr.txt" "$out/run.txt"
    echo "== $mode"; cat "$out/stdout.txt"
    grep -q '^PASS$' "$out/stdout.txt" || fail=1
    grep -q '^exit=0 ' "$out/run.txt" || fail=1
    python3 - "$mode" "$work/mmap-$mode.log" "$out/stderr.txt" <<'PY' || fail=1
import re, sys
mode, logp, errp = sys.argv[1:4]
lines = open(logp, errors='replace').read().splitlines()
calls = []
for l in lines:
    m = re.match(r'mmap ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)$', l)
    if m: calls.append(tuple(int(x, 16) for x in m.groups()))
jit = [c for c in calls if c[2] & 0x800]
plain = [c for c in calls if not (c[2] & 0x800) and not (c[2] & 0x10)]  # exclude MAP_JIT and MAP_FIXED
err = open(errp, errors='replace').read()
bad = []
if mode == 'ok':
    if not any((hint == ret and ret) for hint, _, _, ret in jit): bad.append('MAP_JIT did not land at hint')
elif mode == 'fallback':
    if not any((hint == ret and ret) for hint, _, _, ret in plain): bad.append('plain fallback did not land at hint')
    if mode == 'fallback' and not any((hint != ret or ret == 0) for hint, _, _, ret in jit): bad.append('MAP_JIT did not miss')
elif mode == 'both':
    if not any((hint != ret or ret == 0) for hint, _, _, ret in jit): bad.append('MAP_JIT did not miss')
    if not any(x[0] == 0x18000000 and x[3] != 0x18000000 for x in plain):
        bad.append('plain fallback hint did not miss the occupied address')
    if 'address no longer owned' not in err: bad.append('missing lost-ownership error')
    if 'too many' in err: bad.append('unexpected JIT range error')
for b in bad: print('FAIL ' + b)
sys.exit(1 if bad else 0)
PY
done
exit $fail

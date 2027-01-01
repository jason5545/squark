#!/bin/bash
# Regression for the low-read probe default/diagnostic behaviour:
#   check.sh <runtime dir> [<work dir>]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
rt=${1:?usage: check.sh <runtime dir> [<work dir>]}
work=${2:-$(mktemp -d "${TMPDIR:-/tmp}/lowread.XXXXXX")}
repo=$(cd "$here/../.." && pwd)
test -x "$here/build/lowread.exe" || "$here/build.sh" >/dev/null
mkdir -p "$work"
work=$(cd "$work" && pwd)
cd "$repo"
fail=0
for mode in default diag read6; do
    out="$work/$mode"
    mkdir "$out" "$work/pfx-$mode"
    WINEDEBUG=err+all TMO=60 tools/hadron/run.sh "$rt" "$work/pfx-$mode" "$out" "$here/build/lowread.exe" "$mode"
    perl -pi -e 's/\r$//' "$out/stdout.txt" "$out/stderr.txt" "$out/run.txt"
    err="$out/stderr.txt"
    echo "== $mode: $(grep '^mode=' "$out/stdout.txt") lines=$(grep -c 'squark-first' "$err" || true)"
    grep -q '^exit=0 ' "$out/run.txt" || fail=1
    case "$mode" in default) expected=4 ;; diag) expected=30 ;; read6) expected=1 ;; esac
    grep -qx "mode=$mode handled=$expected" "$out/stdout.txt" || fail=1
    python3 - "$mode" "$err" <<'PY' || fail=1
import sys, re
mode, path = sys.argv[1], sys.argv[2]
lines = open(path, errors='replace').read().splitlines()
sf = [l for l in lines if 'squark-first:' in l]
reads = [l for l in sf if 'squark-first: read=' in l]
r10 = [l for l in reads if 'read=0000000000000010' in l]
r6 = [l for l in reads if 'read=6 ' in l]
bad = []
if mode == 'default':
    if len(r10) != 0: bad.append(f'0x10 printed {len(r10)} times with diagnostics off')
    if len(r6) != 1: bad.append(f'read=6 printed {len(r6)} times, expected 1')
    if not any('squark-first: status=' in l for l in sf): bad.append('read=6 audit summary missing')
    if not any('squark-first: events captured=' in l for l in sf): bad.append('read=6 event snapshot missing')
elif mode == 'diag':
    if len(r10) != 1: bad.append(f'0x10 printed {len(r10)} times after saturation, expected 1')
    if r10 and 'stack=inside' not in r10[0]: bad.append('0x10 stack summary missing')
    if r10 and 'zero=' not in r10[0]: bad.append('0x10 zero-register summary missing')
    if r10 and 'detail=audit' not in r10[0]: bad.append('0x10 audit tag missing')
    if not any('squark-first: status=' in l for l in sf): bad.append('0x10 audit summary missing')
    if any(re.search(r'squark-first: (rax|rbx|rcx|rdx|rsi|rdi|r8)=', l) for l in sf):
        bad.append('full GPR values dumped')
    other = [l for l in reads if 'read=0000000000000010' not in l]
    if len(other) != 16: bad.append(f'ordinary low-read summaries {len(other)}, expected 16')
    r20 = [l for l in reads if 'read=0000000000000020' in l]
    if len(r20) != 1: bad.append(f'duplicate 0x20 printed {len(r20)} times, expected 1')
elif mode == 'read6':
    if len(r6) != 1: bad.append(f'read=6 printed {len(r6)} times, expected 1')
    if not any('squark-first: status=' in l for l in sf): bad.append('read=6 audit summary missing')
for b in bad: print('FAIL ' + b)
sys.exit(1 if bad else 0)
PY
done
exit $fail

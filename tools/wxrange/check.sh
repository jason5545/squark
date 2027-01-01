#!/bin/bash
# Automated wxrange regression for a runtime:
#   check.sh <runtime dir> [<work dir>]
# Loads mapjit_double.dylib to record mprotect calls and enables Wine's +virtual trace.
# Fails unless the second commit maps the whole range, preserves the executed page's
# protection, and the tail is readable without a repair fault. Addresses come from stdout.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
rt=${1:?usage: check.sh <runtime dir> [<work dir>]}
work=${2:-$(mktemp -d "${TMPDIR:-/tmp}/wxrange.XXXXXX")}
repo=$(cd "$here/../.." && pwd)
dylib="$here/build/mapjit_double.dylib"
test -f "$dylib" || "$here/build.sh" >/dev/null
test -x "$here/build/wxrange.exe" || "$here/build.sh" >/dev/null
mkdir -p "$work"
work=$(cd "$work" && pwd)
mkdir "$work/out" "$work/pfx"
(set -C; : > "$work/mprotect.log")
cd "$repo"
SQ_TEST_MPROTECT_LOG="$work/mprotect.log" WINEDEBUG=+virtual TMO=60 \
    bash "$here/run-double.sh" "$rt" "$work/pfx" "$work/out" "$here/build/wxrange.exe" "$dylib"
perl -pi -e 's/\r$//' "$work/out/stdout.txt" "$work/out/stderr.txt" "$work/out/run.txt"
cat "$work/out/stdout.txt"
grep -q '^PASS$' "$work/out/stdout.txt"
grep -q '^exit=0 ' "$work/out/run.txt"
base=$(awk '/^reserve / { print "0x" $2; exit }' "$work/out/stdout.txt")
[ -n "$base" ] || { echo "FAIL no reserve address"; exit 1; }
python3 - "$base" "$work/mprotect.log" "$work/out/stderr.txt" <<'PY'
import re, sys
base = int(sys.argv[1], 16)
log = open(sys.argv[2], errors='replace').read().splitlines()
err = open(sys.argv[3], errors='replace').read()
half, whole = 0x10000, 0x20000
mp = []
for line in log:
    m = re.match(r'mprotect ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)$', line)
    if m: mp.append((int(m.group(1),16), int(m.group(2),16), int(m.group(3),16)))
fail = []
if not any(a == base + half and n == half and p == 3 for a,n,p in mp):
    fail.append('missing mprotect of uncovered tail (base+0x10000, 0x10000, RW)')
if any(a <= base and a + n > base and n >= whole and p == 3 for a,n,p in mp):
    fail.append('whole-range mprotect reset the already-covered first half to RW')
tag = f"{base:x}-0x{base+whole:x}"
if f"make_jit_range W^X range 0x{tag}" not in err:
    fail.append(f'missing W^X range 0x{tag} mapping before fault repair')
tail = f"treating read fault in a readable page as a write fault, addr 0x{base+half:x}" in err
if tail:
    fail.append('tail faulted and needed a per-page repair')
for f in fail: print('FAIL ' + f)
if fail: sys.exit(1)
print('PASS wxrange trace: full-range W^X mapping, tail-only mprotect, no reset, no repair fault')
PY

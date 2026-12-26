#!/bin/sh
# Builds the x86-64 PE tests (jitforward, jitstress, icaba, shortunit, coldreplay, coldreplay2) with llvm-mingw. Run them with tools/hadron/run.sh under a runtime.
set -eu
cd "$(dirname "$0")"
MINGW=${MINGW:-$HOME/GitHub/squark-app/scratch/downloads/llvm-mingw-20261006-ucrt-macos-universal}
mkdir -p build
for p in jitforward jitstress; do "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wno-format -o build/$p.exe $p.c; done
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Wno-format -o build/icaba.exe icaba.c
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Wno-format -o build/shortunit.exe shortunit.c
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Wno-format -o build/coldreplay.exe coldreplay.c
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Wno-format -o build/coldreplay2.exe coldreplay2.c
shasum -a 256 build/*.exe

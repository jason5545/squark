#!/bin/sh
# Builds wxrange.exe, mapjit_test.exe and the macOS mapjit_double.dylib.
set -eu
cd "$(dirname "$0")"
MINGW=${MINGW:-$HOME/GitHub/squark-app/scratch/downloads/llvm-mingw-20261006-ucrt-macos-universal}
mkdir -p build
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra -o build/wxrange.exe wxrange.c
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra -o build/mapjit_test.exe mapjit_test.c
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -dynamiclib -O2 -Wall -Wextra \
    -o build/mapjit_double.dylib mapjit_double.c
shasum -a 256 build/wxrange.exe build/mapjit_test.exe build/mapjit_double.dylib

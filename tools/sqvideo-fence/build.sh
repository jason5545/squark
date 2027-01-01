#!/bin/sh
# Builds fence_test.exe with llvm-mingw. Run with tools/hadron/run.sh under a runtime.
set -eu
cd "$(dirname "$0")"
MINGW=${MINGW:-$HOME/GitHub/squark-app/scratch/downloads/llvm-mingw-20261006-ucrt-macos-universal}
mkdir -p build
"$MINGW/bin/x86_64-w64-mingw32-clang++" -std=c++17 -O2 -Wall -Wextra -static -nostdlib++ \
    -fno-exceptions -fno-rtti -I "$HOME/GitHub/squark-app/runtime/d3dmetal-video" \
    -o build/fence_test.exe fence_test.cpp
shasum -a 256 build/fence_test.exe

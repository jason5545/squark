#!/bin/sh
# Builds wxrange.exe with llvm-mingw. Run with tools/hadron/run.sh under a runtime.
set -eu
cd "$(dirname "$0")"
MINGW=${MINGW:-$HOME/GitHub/squark-app/scratch/downloads/llvm-mingw-20261006-ucrt-macos-universal}
mkdir -p build
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra -o build/wxrange.exe wxrange.c
shasum -a 256 build/wxrange.exe

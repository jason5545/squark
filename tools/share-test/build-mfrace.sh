#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
x86_64-w64-mingw32-gcc -O3 -Wall -Wno-missing-braces -municode -o build/mfrace.exe mfrace.c \
    -lmfplat -lmfuuid -lole32 -loleaut32 -ld3d11 -ld3d12 -ldxgi -ldxguid

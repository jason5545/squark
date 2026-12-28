#!/bin/bash
# Build the CPU-only driver fixture into a test directory, never the runner.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=${1:?Wine source}
build=${2:?Wine build}
out=${3:?test directory}
headers=${VK_HEADERS:-${VKD3D_SRC:-$HOME/GitHub/vkd3d-proton-steamac}/khronos/Vulkan-Headers/include}
cc=${EC_CC:-$HOME/GitHub/msfs-src/dl/llvm-mingw/llvm-mingw-20261020-ucrt-macos-universal/bin/arm64ec-w64-mingw32-clang}
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 -B "$here/test-gates.py" "${VKD3D_SRC:-$HOME/GitHub/vkd3d-proton-steamac}" --emit "$out/commands.inc"
"$cc" -O2 -Wall -Werror -Wno-unused-function -Wno-unused-but-set-variable -I"$out" -I"$headers" "$here/bench.c" -o "$out/bench.exe"
cd "$build"
python3 -B - "$src/dlls/winevulkan/vulkan.c" "$out/mock.c" <<'PY'
from pathlib import Path
import sys
s=Path(sys.argv[1]).read_text()
old="vk_funcs = __wine_get_vulkan_driver(WINE_VULKAN_DRIVER_VERSION);"
assert s.count(old)==1 and s.count("NTSTATUS init_vulkan(void *arg)")==1
Path(sys.argv[2]).write_text(s.replace("NTSTATUS init_vulkan(void *arg)", '#include "mock.h"\nNTSTATUS init_vulkan(void *arg)').replace(old, "vk_funcs = &fake_funcs;"))
PY
flags=(-arch arm64 -std=gnu23 -O2 -I"$here" -I"$src/dlls/winevulkan" -Iinclude -I"$src/include"
       -D__WINESRC__ -DWINE_UNIX_LIB -fvisibility=hidden -fno-strict-aliasing -fno-stack-protector)
clang "${flags[@]}" -c "$out/mock.c" -o "$out/mock.o"
clang "${flags[@]}" -c "$src/dlls/winevulkan/vulkan_thunks.c" -o "$out/thunks.o"
clang -arch arm64 -dynamiclib -install_name @rpath/winevulkan.so -Wl,-rpath,@loader_path/ \
  "$out/mock.o" "$out/thunks.o" dlls/ntdll/ntdll.so dlls/win32u/win32u.so -o "$out/mock.so"

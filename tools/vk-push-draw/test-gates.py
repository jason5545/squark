#!/usr/bin/env python3
"""抽出 vkd3d 實際控制流程，以 CPU 假函式逐筆核對 VK 指令。"""
import argparse
from pathlib import Path
import subprocess
import tempfile


def section(source, start, end):
    pos = source.index(start)
    return source[pos:source.index(end, pos)]


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("src", type=Path, nargs="?", default=Path.home() / "GitHub/vkd3d-proton-steamac")
parser.add_argument("--emit", type=Path, help="只輸出供 ARM64EC 測試使用的原始碼")
args = parser.parse_args()
base = args.src / "libs/vkd3d"
c = (base / "command.c").read_text()
device = (base / "device.c").read_text()
code = [
    section(device, "static bool vkd3d_squark_graphics_option", "static HRESULT vkd3d_init_device_extensions"),
    section(c, "struct squark_indexed_draw\n{", "static void vk_write_descriptor_set_from_root_descriptor"),
    section(c, "static void d3d12_command_list_update_descriptors(", "static void d3d12_command_list_update_descriptors_post_indirect_buffer"),
    section(c, "static bool d3d12_command_list_begin_render_pass_draw(", "static void d3d12_command_list_check_index_buffer_strip_cut_value("),
    section(c, "static void STDMETHODCALLTYPE d3d12_command_list_DrawIndexedInstanced(", "static void d3d12_command_list_check_pre_compute_barrier("),
]
if args.emit:
    debug = (base.parent / "vkd3d-common/debug.c").read_text()
    args.emit.write_text(section(debug, "__attribute__((noinline)) void vkd3d_squark_native_fpcr", "void vkd3d_dbg_printf(")
                         + "\n".join(code))
    raise SystemExit(0)
with tempfile.TemporaryDirectory() as temp:
    w = Path(temp)
    (w / "commands.inc").write_text("\n".join(code))
    for flags in ([], ["-DVKD3D_ENABLE_PROFILING"]):
        subprocess.run(["cc", "-std=c11", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", temp, "-I", str(args.src / "khronos/Vulkan-Headers/include"), *flags,
                        str(Path(__file__).with_name("gates.c")), "-o", str(w / "check")], check=True)
        subprocess.run([w / "check"], check=True)

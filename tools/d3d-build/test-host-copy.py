#!/usr/bin/env python3
"""以 Meson 的 KK 編譯參數，直接在 CPU 比對 KK 和 vkd3d 的複製結果。"""
import argparse
import json
from pathlib import Path
import shlex
from statistics import median
import subprocess
import tempfile


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


def function(source, name):
    start = source.index(name + "(")
    return source[source.rindex("\n", 0, start):source.index("\n}", start) + 2]


def copy_indices(capture, out):
    # Only read D3D12 copy arguments after capture initialization. Replace heap
    # IDs with small tags. Do not read resource contents or create a GPU device.
    started = False
    heaps = {}
    with capture.open("rb") as stream:
        for line in stream:
            if line.startswith(b'{"state":'):
                started = b"EndMarker" in line
            if not started or b'"name":"CopyDescriptorsSimple"' not in line:
                continue
            args = json.loads(line)["method"]["args"]
            if args["DescriptorHeapsType"] != "D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV":
                continue
            src, dst = args["SrcDescriptorRangeStart"], args["DestDescriptorRangeStart"]
            if args["NumDescriptors"] != 1 or not all(0 <= a["index"] < 32768 for a in (src, dst)):
                raise ValueError("這項測試只接受單筆、索引小於 32768 的複製")
            tags = [heaps.setdefault(a["heap_id"], len(heaps)) for a in (src, dst)]
            print(tags[0], src["index"], tags[1], dst["index"], file=out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="套用 KK 0021 並編譯完成的 Mesa build 目錄")
    parser.add_argument("--vkd3d", type=Path, default=Path.home() / "GitHub/vkd3d-proton-steamac")
    parser.add_argument("--capture", type=Path, help="另以 GFXR JSONL 的單筆資源複製索引測試合成資料")
    parser.add_argument("--bench", action="store_true", help="驗證後另編最佳化版，量測 CPU 複製時間")
    args = parser.parse_args()
    if args.bench and not args.capture:
        parser.error("--bench 需要 --capture")
    commands = json.loads((args.build / "compile_commands.json").read_text())
    entry = next(row for row in commands if row["file"].endswith("/kk_descriptor_set.c"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    flags = [arg for arg in command if arg.startswith(("-I", "-D"))]
    src = args.vkd3d / "libs/vkd3d"
    header = (src / "vkd3d_private.h").read_text()
    state = (src / "state.c").read_text()
    resource = (src / "resource.c").read_text()
    body = Path(__file__).with_name("test-host-copy.c").read_text()
    types = section(header, "typedef void (*pfn_vkd3d_host_mapping_copy_template)", "struct d3d12_descriptor_heap\n")
    functions = [
        section(state, "#define VKD3D_DECL_DESCRIPTOR_COPY_SIZE", "static uint32_t vkd3d_get_descriptor_size_for_type"),
        function(state, "vkd3d_squark_init_host_copy"),
        function(resource, "d3d12_descriptor_heap_get_host_mapping"),
        function(resource, "d3d12_desc_copy_single"),
        function(resource, "d3d12_desc_copy_range"),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / "copy-types.h").write_text(types)
        (work / "copy-functions.h").write_text("\n".join(functions))
        (work / "main.c").write_text(body)

        def build(name, *opts):
            subprocess.run(["cc", "-Wall", "-Wno-unused-variable", *flags, "-std=c11", "-Wl,-dead_strip",
                            *opts, str(work / "main.c"), "src/util/libmesa_util.a", "-o", str(work / name)],
                           cwd=entry["directory"], check=True)

        build("check", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
        subprocess.run([str(work / "check")], cwd=work, check=True)
        if args.capture:
            with (work / "copies").open("w+") as out:
                copy_indices(args.capture, out)
                out.seek(0)
                subprocess.run([str(work / "check"), "indices"], cwd=work, stdin=out, check=True)
                if args.bench:
                    build("bench", "-O3")
                    out.seek(0)
                    result = subprocess.run([str(work / "bench"), "bench"], cwd=work, stdin=out,
                                            text=True, stdout=subprocess.PIPE, check=True)
                    print(result.stdout, end="")
                    rows = [line.split() for line in result.stdout.splitlines() if line.startswith("CPU ns/copy")]
                    update, direct = (median(float(row[i]) for row in rows) for i in (4, 6))
                    print(f"Median CPU ns/copy (no Wine) update {update:.3f} direct {direct:.3f}")


if __name__ == "__main__":
    main()

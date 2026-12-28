#!/usr/bin/env python3
"""CPU 比對 vkd3d 的 CBV 直接建立和 KK 的實際描述元寫入。"""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def function(source, name):
    start = source.index(name + "(")
    return source[source.rindex("\n", 0, start):source.index("\n}", start) + 2]


def extract_capture(capture, out):
    frame = 0
    total = 0
    with capture.open("rb") as stream:
        for line in stream:
            if line.startswith(b'{"state":') and b"EndMarker" in line:
                frame = 20874
            if line.startswith(b'{"frame":'):
                match = re.search(rb'EndMarker","frame_number":(\d+)', line)
                if match:
                    frame = int(match[1]) + 1
            if frame not in range(20874, 20878) or b'"name":"CreateConstantBufferView"' not in line:
                continue
            method = json.loads(line)["method"]
            desc = method["args"]["pDesc"]
            if not desc:
                raise ValueError("這份擷取有空的 CBV 描述元")
            address = int(desc["BufferLocation"], 16) if isinstance(desc["BufferLocation"], str) else desc["BufferLocation"]
            size = desc["SizeInBytes"]
            if isinstance(size, str):
                size = int(size, 16)
            if not address or size % 16 or size > 0xffffffff:
                raise ValueError("不接受的 CBV 引數")
            print(hex(address), size, file=out)
            total += 1
    if not total:
        raise ValueError("擷取中沒有 CBV 建立")
    return total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="已套用 KK 0021 的 Mesa build 目錄")
    parser.add_argument("--vkd3d", type=Path, default=Path.home() / "GitHub/vkd3d-proton-steamac")
    parser.add_argument("--capture", type=Path, help="GFXR JSONL；重播四幀的 CBV 建立索引")
    parser.add_argument("--bench", action="store_true", help="驗證後另跑 CPU 計時")
    args = parser.parse_args()
    if args.bench and not args.capture:
        parser.error("--bench 需要 --capture")
    commands = json.loads((args.build / "compile_commands.json").read_text())
    entry = next(row for row in commands if row["file"].endswith("/kk_descriptor_set.c"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    flags = [arg for arg in command if arg.startswith(("-I", "-D"))]
    resource = (args.vkd3d / "libs/vkd3d/resource.c").read_text()
    functions = (
        function(resource, "vkd3d_init_write_descriptor_set")
        + "\n"
        + function(resource, "d3d12_desc_create_cbv")
    )
    body = (HERE / "test-cbv-create.c").read_text()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / "cbv-functions.h").write_text(functions)
        (work / "main.c").write_text(body)

        def build(name, *opts):
            subprocess.run(["cc", "-Wall", "-Wno-unused-variable", "-Wno-unused-function", *flags,
                            "-std=c11", "-Wl,-dead_strip", *opts, str(work / "main.c"),
                            "src/util/libmesa_util.a", "-o", str(work / name)],
                           cwd=entry["directory"], check=True)

        build("check", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
        subprocess.run([str(work / "check")], cwd=work, check=True)
        if args.capture:
            with (work / "capture.txt").open("w+") as out:
                total = extract_capture(args.capture, out)
                out.seek(0)
                subprocess.run([str(work / "check"), "capture", str(total)], cwd=work,
                               stdin=out, check=True)
            if args.bench:
                build("bench", "-O3")
                with (work / "capture.txt").open() as stream:
                    result = subprocess.run([str(work / "bench"), "bench", str(total)],
                                            cwd=work, stdin=stream, text=True,
                                            stdout=subprocess.PIPE)
                print(result.stdout, end="")
                if result.returncode:
                    raise SystemExit(result.returncode)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""直接編譯 KK 的上傳程式碼，只在 CPU 比較根描述表的內容和耗時。"""
import argparse
import json
from pathlib import Path
import shlex
from statistics import median
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="已套用 0022 並建置完成的 Mesa build 目錄")
    args = parser.parse_args()
    db = json.loads((args.build / "compile_commands.json").read_text())
    row = next(r for r in db if r["file"].endswith("/kk_cmd_buffer.c"))
    command = row.get("arguments") or shlex.split(row["command"])
    flags = [x for x in command if x.startswith(("-I", "-D"))]
    header = (Path(row["directory"]) / row["file"]).with_name("kk_physical_device.h")
    if "bool vector_ubo;" in header.read_text():
        flags.append("-DTEST_VECTOR_UBO")
    source = Path(__file__).resolve().with_suffix(".c")
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "test"

        def build(*opts):
            subprocess.run(["cc", "-Wall", "-Wno-unused-variable", "-Wno-unused-function", *flags, "-std=c11",
                            "-Wl,-dead_strip", *opts, str(source), "src/util/libmesa_util.a",
                            "-o", str(exe)], cwd=row["directory"], check=True)

        build("-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
        subprocess.run([exe], check=True)
        build("-O3")
        result = subprocess.run([exe, "bench"], check=True, text=True, stdout=subprocess.PIPE)
        print(result.stdout, end="")
        pairs = [line.split() for line in result.stdout.splitlines() if line.startswith("pair ")]
        off, on = (median(float(r[i]) for r in pairs) for i in (3, 5))
        wins = sum(float(r[5]) < float(r[3]) for r in pairs)
        print(f"Median CPU ns/draw off {off:.3f} on {on:.3f}, wins {wins}/{len(pairs)}")
        if on >= off or wins <= len(pairs) // 2:
            raise SystemExit("開啟後沒有穩定快過關閉")


if __name__ == "__main__":
    main()

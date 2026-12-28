#!/usr/bin/env python3
"""在 CPU 上跑自寫 GLSL → KK → Metal 離線編譯，核對 IR 與逐筆輸出。"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def run(*args, cwd=None, env=None):
    return subprocess.run(args, cwd=cwd, text=True, stdout=subprocess.PIPE, env=env, check=True).stdout


def build_emitter(build, work):
    db = json.loads((build / "compile_commands.json").read_text())
    row = next(x for x in db if x["file"].endswith("/kk_shader.c"))
    command = row.get("arguments") or shlex.split(row["command"])
    flags = [s for s in command if s.startswith(("-I", "-D"))]
    header = (Path(row["directory"]) / row["file"]).with_name("kk_physical_device.h")
    vector = "bool vector_ubo;" in header.read_text()
    if vector:
        flags.append("-DVECTOR_PROBE")
    link = run("ninja", "-t", "commands", "src/kosmickrisp/kosmicomp", cwd=build)
    libs = [s for s in shlex.split(link.splitlines()[-1]) if s.endswith(".a")]
    obj = work / "emit.o"
    run("cc", *flags, "-std=c11", "-O2", "-c", HERE / "emit.c", "-o", obj, cwd=build)
    run("c++", obj, *libs, "-Wl,-dead_strip", "-framework", "Foundation", "-lz", "-lm",
        "-o", work / "emit", cwd=build)
    return vector


def kernel(work, mode, weak):
    env = dict(os.environ, SQUARK_KK_VECTOR_UBO=str(int(mode == "on")))
    env.pop("HB_KK_NO_UBO_ROBUST", None)
    env.pop("TEST_WEAK_ALIGN", None)
    if weak:
        env["TEST_WEAK_ALIGN"] = "1"
    msl = run(work / "emit", "bulk.spv", cwd=work, env=env)
    (work / "bulk.metal").write_text(msl)
    run("xcrun", "metal", "-O2", "-std=metal4.1", "-S", "-emit-llvm",
        "bulk.metal", "-o", "bulk.ll", cwd=work)
    ir = (work / "bulk.ll").read_text()
    if ir.count("define void @main_entrypoint(") != 1 or "call " in ir:
        raise RuntimeError("測試只接受單一入口且不呼叫其他函式的運算核心")
    # No IR optimization or load rewriting here. Give each mode a distinct
    # entry name and use Clang's host target to execute the pure arithmetic.
    (work / "host.ll").write_text(ir.replace("@main_entrypoint", f"@{mode}"))
    run("xcrun", "clang", "-Wno-override-module", "-O2", "-c", "-x", "ir",
        "host.ll", "-o", mode + ".o", cwd=work)
    loads = [line for line in ir.splitlines() if " = load " in line and "addrspace(2)" in line]
    vec = sum(bool(re.search(r"load <4 x (i32|float)>.*align 16", line)) for line in loads)
    return msl, (len(loads), vec)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="已建置 KK 的 Mesa build 目錄")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        vector = build_emitter(args.build.resolve(), work)
        layout = list(map(int, run(work / "emit").split()))
        names = ["SET_OFFSET", "ZERO_OFFSET", "SHORT_SIZE", "FULL_SIZE"]
        if len(layout) != len(names):
            raise RuntimeError("根描述表配置不完整")
        print("vector support", vector, dict(zip(names, layout)), flush=True)
        macros = [f"-D{k}={v}" for k, v in zip(names, layout)]
        for case in ("uint", "float", "partial", "weak"):
            defines = {"float": ["-DFLOAT=1"], "partial": ["-DPARTIAL=1"]}.get(case, [])
            run("glslangValidator", "-V", *defines, HERE / "bulk.comp", "-o", "bulk.spv", cwd=work)
            run("spirv-val", "bulk.spv", cwd=work)
            old, a = kernel(work, "off", case == "weak")
            new, b = kernel(work, "on", case == "weak")
            run("xcrun", "clang", "-O2", *macros, f"-DIS_FLOAT={int(case == 'float')}",
                f"-DCHANNELS={2 if case == 'partial' else 4}", HERE / "check.c",
                "off.o", "on.o", "-o", "check", cwd=work)
            result = run(work / "check").strip()
            print(case, result, "constant loads / aligned vec4", a, "->", b, flush=True)
            if vector and case in ("uint", "float"):
                if b[0] >= a[0] or b[1] != 8 or a[1] != 0:
                    raise RuntimeError("未證實八列完整讀取能減少離線中間碼的載入數")
            elif old != new or a != b:
                raise RuntimeError("不符合條件的著色器發生變化")


if __name__ == "__main__":
    main()

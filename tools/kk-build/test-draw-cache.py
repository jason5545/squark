#!/usr/bin/env python3
"""編入 KK 的實際配置和回收路徑。預設只用 CPU，--metal 另量 Metal 主機端，不送 GPU 命令。"""
import argparse
import json
from pathlib import Path
import shlex
import subprocess
import tempfile
from statistics import median

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("build", type=Path)
    ap.add_argument("requests", type=Path, nargs="?", help="每行一個命令緩衝區，依序列出每筆大型繪製要求的 byte 數")
    ap.add_argument("--bench-only", action="store_true")
    ap.add_argument("--metal", action="store_true")
    ap.add_argument("--sequence", type=Path, help="另測跨幀交錯，每行填命令編號與大小，0 表示歸還")
    args = ap.parse_args()
    db = json.loads((args.build / "compile_commands.json").read_text())
    row = next(r for r in db if r["file"].endswith("/kk_cmd_buffer.c"))
    flags = [x for x in row.get("arguments", []) or shlex.split(row["command"]) if x.startswith(("-I", "-D"))]
    vk = (Path(row["directory"]) / row["file"]).parent
    cb = (vk / "kk_cmd_buffer.c").read_text()
    dev = (vk / "kk_device.c").read_text()
    pool = (vk / "kk_cmd_pool.c").read_text()
    draw = (vk / "kk_cmd_draw.c").read_text()
    assert draw.count("kk_draw_alloc(cmd,") == 2
    assert cb.count("kk_draw_release(dev, cmd);") == 1
    assert pool.count("kk_draw_cache_trim(") == 2
    assert dev.count("kk_draw_cache_trim(dev);") == 2
    assert 'debug_get_bool_option("SQUARK_KK_DRAW_CACHE", simulator)' in dev
    def function(src, name):
        start = src.index("\n" + name + "(")
        return src[src.rindex("\n", 0, start)+1:src.index("\n}", start)+2] + "\n"
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d / "draw.inc").write_text(cb[cb.index("#define KK_DRAW_BLOCK_B"):cb.index("static void\nkk_cmd_release_resources")] +
                                  function(draw,"kk_draw_size_fits") + function(cb,"kk_cmd_buffer_alloc_bo") + function(cb,"kk_pool_alloc") +
                                  'static void release_all(struct kk_device *dev, struct kk_cmd_buffer *cmd) {\n' +
                                  cb[cb.index("   kk_draw_release(dev, cmd);"):cb.index("   util_dynarray_clear(&cmd->post_render_writes);")] + '}\n')
        (d / "residency.inc").write_text("".join(function(dev,"kk_device_"+name) for name in
             ("add_heap_to_residency_set","remove_heap_from_residency_set","remove_buffer_from_residency_set",
              "make_resources_resident")))
        if args.requests is None:
            args.requests = d / "synthetic.txt"
            args.requests.write_text(("442368 516116 143380 " * 48 + "\n") * 8 + "\n")
        exe = d / "check"
        def run(*opts):
            libs = ["src/util/libmesa_util.a", "src/c11/impl/libmesa_util_c11.a", "-lz", "-framework", "CoreFoundation"]
            if "-DREAL_METAL" in opts:
                libs += ["src/kosmickrisp/bridge/libmtl_bridge.a", "-framework", "Metal", "-framework", "Foundation",
                         "-framework", "QuartzCore", "-lc++"]
            subprocess.run(["cc", "-std=c11", "-Wl,-dead_strip", *flags, "-I"+tmp, *opts,
                            str(Path(__file__).resolve().with_suffix(".c")), *libs, "-o", str(exe)],
                           cwd=row["directory"], check=True)
            out = subprocess.check_output([exe, args.requests, *([args.sequence] if args.sequence else [])], timeout=120, text=True)
            print(out, end="", flush=True)
            return [list(map(float, s.split()[1:])) for s in out.splitlines() if s.startswith("run ")]
        for san in ([] if args.bench_only else ["address,undefined", "thread"]):
            print(san, flush=True)
            run("-O1","-g","-fsanitize="+san,"-fno-sanitize-recover=all")
        for opt in ([[],["-DREAL_METAL"]] if args.metal else [[]]):
            print("Metal host" if opt else "CPU",flush=True)
            rows = run("-O3","-DBENCH",*opt)
            for i,label in enumerate("record_cpu_us release_cpu_us release_wall_us commit_cpu_us remove_lock_us add remove".split(), 1):
                off, on = ([r[i] for r in rows if r[0] == bit] for bit in (0,1))
                wins = sum(a>b for a,b in zip(off,on))
                print(f"{label} off {median(off):.3f} on {median(on):.3f} wins {wins}/{len(off)}")
                if i in (1,2,3,6,7) and (len(off)!=len(on) or wins <= len(off)//2 or median(off)<=median(on)):
                    raise SystemExit(label+" 沒有穩定改善")

if __name__ == "__main__":
    main()

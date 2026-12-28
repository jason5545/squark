#!/usr/bin/env python3
"""用 steamac 的 tess_components 測試兩個批次上限、每筆參數、畫面與預設開關。"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def brew(name):
    return Path(subprocess.check_output(["brew", "--prefix", name], text=True).strip())


def replace(src, old, new):
    if src.count(old) != 1:
        raise RuntimeError(f"steamac 測試程式已改版，請核對 {old!r}")
    return src.replace(old, new)


def program(src):
    src = replace(src, ".apiVersion = VK_API_VERSION_1_3",
                  '.pApplicationName = getenv("TEST_APP"), .pEngineName = "vkd3d", .apiVersion = VK_API_VERSION_1_3')
    src = replace(src, "VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };", """
    VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float) };
    VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &range };
    VkDynamicState scissor = VK_DYNAMIC_STATE_SCISSOR;
    VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 1, .pDynamicStates = &scissor };""")
    src = replace(src, ".pViewportState = &vps,", ".pDynamicState = &dyn, .pViewportState = &vps,")
    src = replace(src, "vkCmdDraw(cmd, 3, 1, 0, 0);", """
    for (unsigned i = 0; i < W * 2; ++i) {
        VkRect2D rect = { { i % W, i / W * (H / 2) }, { 1, H / 2 } };
        vkCmdSetScissor(cmd, 0, 1, &rect);
        float red = (4.0f + i * 7.0f) / 255.0f;
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(red), &red);
        vkCmdDraw(cmd, strcmp(tesc, "tc.tesc.spv") ? 3 * 2304 : 3, 1, 0, i);
    }""")
    src = replace(src, "const int want[4] = { 64, 128, 128, 255 };", "")
    src = replace(src, "if (abs(px[i * 4 + c] - want[c]) > 1)",
                  """if (abs(px[i * 4 + c] - (c == 0 ? 4 + 8 * (int)(i % W + (i / W / (H / 2)) * W)
                                              : c == 3 ? 255 : 128)) > 1)""")
    return src.replace("(64, 128, 128, 255)", "per-draw RGBA")


def shader(path):
    src = path.read_text()
    if path.suffix == ".vert":
        src = replace(src, "void main()", "layout(push_constant) uniform Params { float red; };\nvoid main()")
        src = replace(src, "TEXCOORD = 0.25;", "TEXCOORD = red + float(gl_InstanceIndex) / 255.0;")
        return src.replace("gl_VertexIndex ==", "gl_VertexIndex % 3 ==")
    if path.suffix == ".tesc":
        if path.name == "tc_position.tesc":
            src = (path.parent / "tc.tesc").read_text()
        return src.replace("= 1.0;", "= gl_PrimitiveID == 0 ? 64.0 : 0.0;")
    return src


def test(icd, work):
    root = Path(os.environ.get("KK", Path.home() / "GitHub/msfs-src/kk"))
    repro = root / "steamac-1914/moltenvk/repro"
    (work / "test.c").write_text(program((repro / "tess_components.c").read_text()))
    for path in (repro / "shaders/tess_components").glob("tc*"):
        (work / path.name).write_text(shader(path))
        subprocess.run(["glslangValidator", "-V", "--quiet", path.name, "-o", path.name + ".spv"],
                       cwd=work, check=True)
    loader = brew("vulkan-loader") / "lib"
    subprocess.run(["xcrun", "clang", "-std=c11", "-Wall", "-Werror", "-O1", "test.c",
                    "-I" + str(brew("vulkan-headers") / "include"), "-L" + str(loader),
                    "-lvulkan", "-Wl,-rpath," + str(loader), "-o", "test"], cwd=work, check=True)
    for app, override, batched in [("other.exe", None, False), ("FlightSimulator2024.exe", "0", False),
                                   ("FlightSimulator2024.exe", None, True), ("other.exe", "1", True)]:
        env = dict(os.environ, VK_DRIVER_FILES=str(icd), MESA_KK_DEBUG="cbs", TEST_APP=app,
                   MTL_DEBUG_LAYER="1", MTL_DEBUG_LAYER_ERROR_MODE="assert")
        env.pop("SQUARK_KK_TESS_BATCH", None)
        if override is not None:
            env["SQUARK_KK_TESS_BATCH"] = override
        run = subprocess.run(["./test", "."], cwd=work, env=env, capture_output=True, text=True, timeout=90)
        passes = [int(m) for m in re.findall(r"(\d+) render passes?, \d+ compute encoders?, 32 draws ", run.stderr)]
        ok = run.returncode == 0 and len(passes) == 2 and run.stdout.count("256 pixels per-draw RGBA") == 2
        ok = ok and ("heap overflow" not in run.stderr)
        ok = ok and (2 <= passes[0] < passes[1] < 32 if batched else min(passes) >= 32)
        print("PASS" if ok else "FAIL", app, override or "default", "passes", passes, "exit", run.returncode)
        if not ok:
            print(run.stdout, run.stderr[-1700:])
            raise SystemExit(1)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="kk-tess-") as tmp:
        test(Path(sys.argv[1]).resolve(strict=True), Path(tmp))

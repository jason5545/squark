#!/usr/bin/env python3
"""在主機測試 vkd3d-proton 的實際綁定判斷，無須 Vulkan 或 Wine。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def function(source, name):
    pos = source.index(name + "(")
    return source[source.rindex("\nstatic ", 0, pos):source.index("\n}", pos) + 2]


src = Path(sys.argv[1]) if len(sys.argv) == 2 else Path.home() / "GitHub/vkd3d-proton-steamac"
command = (src / "libs/vkd3d/command.c").read_text()
device = (src / "libs/vkd3d/device.c").read_text()
header = (src / "include/vkd3d_shader.h").read_text()
meta = header[header.index("enum vkd3d_shader_meta_flags"):].split("};", 1)[0] + "};"
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#define ascii_strcasecmp strcasecmp
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define SQUARK_CENSUS(a, b) ((void)0)
#define VKD3D_PATH_MAX 256
static const char *option, *program;
static bool vkd3d_get_env_var(const char *key, char *out, size_t size) {
    assert(!strcmp(key, "VKD3D_SQUARK_OM_REUSE"));
    if (!option) return false;
    snprintf(out, size, "%s", option);
    return true;
}
static bool vkd3d_get_program_name(char *out) { strcpy(out, program); return true; }
typedef unsigned UINT, BOOL;
enum { VK_SHADER_STAGE_VERTEX_BIT=1, VK_SHADER_STAGE_FRAGMENT_BIT=16,
       VK_SAMPLE_COUNT_1_BIT=1, VKD3D_PIPELINE_TYPE_GRAPHICS=1,
       D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED=1024,
       VKD3D_RENDERING_ACTIVE=1, VKD3D_RENDERING_SUSPENDED=2 };
struct d3d12_rtv_desc {
    void *view, *resource, *format;
    unsigned width, height, layer_count, plane_write_enable, sample_count;
};
typedef struct d3d12_rtv_desc *D3D12_CPU_DESCRIPTOR_HANDLE;
#define d3d12_rtv_desc_from_cpu_handle(h) (h)
struct d3d12_graphics_pipeline_state {
    unsigned stage_flags, stage_count, xfb_buffer_count;
    struct { unsigned depthWriteEnable, stencilTestEnable; } ds_desc;
    struct { unsigned rasterizationSamples; } ms_desc;
    struct { struct { uint32_t flags; } meta; } code[2];
};
struct root { unsigned d3d12_flags; };
struct d3d12_pipeline_state {
    int pipeline_type;
    struct root *root_signature;
    struct d3d12_graphics_pipeline_state graphics;
};
struct d3d12_command_list {
    struct { unsigned state_flags, rtv_mask; struct { unsigned colorAttachmentCount; } info; } rendering_info;
    int is_inside_render_pass, is_valid, current_pipeline, command_buffer_pipeline;
    int active_queries_count, pending_queries_count, query_resolve_count, rtv_resolve_count;
    int xfb_buffer_count, vrs_image, debug_capture, squark_om_blocked;
    struct { unsigned batch_len; } wbi_batch, transfer_batch;
    struct { unsigned build_info_count; } rtas_batch;
    struct { unsigned va; } predication;
    struct d3d12_pipeline_state *state;
    struct d3d12_rtv_desc rtvs[8], dsv;
};
""" + meta + function(device, "vkd3d_squark_graphics_option") + function(device, "vkd3d_squark_om_enabled") + "\n".join(
    function(command, name) for name in ("squark_om_safe_pipeline", "squark_om_same_view", "squark_om_can_reuse")
) + r"""
static int total;
#define CHECK(v) do { ++total; assert(v); } while (0)
#define BLOCK(field, value) do { __typeof__(field) old = (field); (field) = (value); CHECK(!VALID); (field) = old; } while (0)
#define VALID squark_om_can_reuse(&l, 2, handles, 0, &depth)
int main(void) {
    program = "FlightSimulator2024.exe"; CHECK(vkd3d_squark_om_enabled());
    option = "0"; CHECK(!vkd3d_squark_om_enabled());
    program = "other.exe"; option = NULL; CHECK(!vkd3d_squark_om_enabled());
    option = "1"; CHECK(vkd3d_squark_om_enabled());
    option = "10"; CHECK(!vkd3d_squark_om_enabled());
    struct root root = {0};
    struct d3d12_pipeline_state ps = {.pipeline_type=1, .root_signature=&root,
        .graphics={.stage_flags=17, .stage_count=2, .ms_desc={1}}};
    ps.graphics.code[0].meta.flags = ps.graphics.code[1].meta.flags = VKD3D_SHADER_META_FLAG_SQUARK_NO_UAV;
    struct d3d12_rtv_desc a[3] = {0}, *handles[] = {a, a+1}, *depth = a+2;
    for (int i=0; i<3; i++) a[i]=(struct d3d12_rtv_desc){&a[i], &ps, &root, 512, 128, 1, 1, 1};
    struct d3d12_command_list l = {.state=&ps,.is_valid=1,.current_pipeline=1,.command_buffer_pipeline=1,
        .rendering_info={1,3,{2}},.rtvs={a[0],a[1]},.dsv=a[2]};
    CHECK(VALID);
    CHECK(squark_om_can_reuse(&l,2,handles,1,&depth));
    CHECK(!squark_om_can_reuse(&l,9,handles,1,&depth));
    CHECK(!squark_om_can_reuse(&l,2,NULL,0,&depth));
    CHECK(!squark_om_can_reuse(&l,2,handles,0,NULL));
    BLOCK(a[0].resource, &root); BLOCK(a[0].view, a[1].view); BLOCK(a[0].format, &ps);
    BLOCK(a[1].width, 64); BLOCK(a[1].height, 64); BLOCK(a[1].layer_count, 2);
    BLOCK(a[2].plane_write_enable, 0); BLOCK(a[2].sample_count, 4); BLOCK(a[2].view, NULL);
    BLOCK(handles[0], NULL); BLOCK(handles[1], a); BLOCK(depth, NULL);
    BLOCK(l.squark_om_blocked, 1); BLOCK(l.debug_capture, 1); BLOCK(l.current_pipeline, 2);
    BLOCK(l.rendering_info.state_flags, 3); BLOCK(l.rendering_info.rtv_mask, 1);
    BLOCK(l.rtvs[3].resource, &ps); BLOCK(l.wbi_batch.batch_len, 1);
    BLOCK(l.rtas_batch.build_info_count, 1); BLOCK(l.transfer_batch.batch_len, 1);
    BLOCK(l.active_queries_count, 1); BLOCK(l.pending_queries_count, 1); BLOCK(l.query_resolve_count, 1);
    BLOCK(l.rtv_resolve_count,1); BLOCK(l.is_inside_render_pass,1); BLOCK(l.predication.va,1);
    BLOCK(l.xfb_buffer_count,1); BLOCK(l.vrs_image,1); BLOCK(l.is_valid,0);
    BLOCK(l.state,NULL); BLOCK(root.d3d12_flags,1024); BLOCK(ps.graphics.stage_flags,19);
    BLOCK(ps.graphics.ms_desc.rasterizationSamples,4); BLOCK(ps.graphics.ds_desc.depthWriteEnable,1);
    BLOCK(ps.graphics.ds_desc.stencilTestEnable,1); BLOCK(ps.graphics.code[0].meta.flags,0);
    BLOCK(ps.graphics.code[1].meta.flags,0);
    BLOCK(ps.graphics.code[1].meta.flags,VKD3D_SHADER_META_FLAG_SQUARK_NO_UAV|VKD3D_SHADER_META_FLAG_REPLACED);
    BLOCK(ps.graphics.code[1].meta.flags,VKD3D_SHADER_META_FLAG_SQUARK_NO_UAV|VKD3D_SHADER_META_FLAG_FORCE_GRAPHICS_BARRIER_BEFORE_RENDER_PASS);
    CHECK(VALID);
    l.dsv=(struct d3d12_rtv_desc){0}; CHECK(squark_om_can_reuse(&l,2,handles,0,NULL));
    printf("PASS OM %d checks\n", total);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "om-check"
    subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Werror", "-x", "c",
                    "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)

/* Native ARM64EC program. Only run with the matching mock Unix library. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <vulkan/vulkan_core.h>
#include "probe.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static struct probe p;
#define BRIDGE_BENCH
#include "gates.c"
static PFN_vkCmdPushConstants push;
static PFN_vkCmdDrawIndexed draw;
static Pair pair;

static double run(int on, unsigned n, int verify)
{
    LARGE_INTEGER start, end, freq;
    uint32_t words[64];
    p.result = (struct result){0};
    p.verify = verify;
    for (unsigned i = 0; i < 64; ++i) words[i] = 0x10001000u + i;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (unsigned i = 0; i < n; ++i) {
        VkCommandBuffer cmd = p.cmd[i & 1];
        VkPipelineLayout layout = (VkPipelineLayout)(uintptr_t)(0x123400000000ull + (i & 3));
        VkDrawIndexedIndirectCommand args = {i + 3, 2, i * 11, -(int)i - 1, i + 17};
        uint32_t size = verify ? 4 * ((i % 64) + 1) : 12;
        uint32_t offset = size > 240 ? 0 : 16;
        words[0] = i;
        if (on) pair(cmd, layout, 17, offset, size, words, &args);
        else {
            push(cmd, layout, 17, offset, size, words);
            draw(cmd, args.indexCount, args.instanceCount, args.firstIndex, args.vertexOffset, args.firstInstance);
        }
    }
    QueryPerformanceCounter(&end);
    CHECK(p.result.pushes == n && p.result.draws == n && !p.result.pending && !p.result.errors);
    return (double)(end.QuadPart - start.QuadPart) * 1e9 / freq.QuadPart / n;
}
/* Compile the actual indexed draw / begin / update / push code from the
 * fork, with a fixed active pass and mock state. No Vulkan driver. */
static double route(int on, unsigned count, int dirty, int verify)
{
    struct d3d12_root_signature rs={.descriptor_table_count=3, .descriptor_table_offset=16,
        .descriptor_table_mask=7, .table={{0},{1},{2}}, .layout={(VkPipelineLayout)73,17,0}};
    struct state state={0};
    struct device dev={.vk_procs={NULL,push,draw,note}};
    struct d3d12_command_list l={.device=&dev,.state=&state};
    LARGE_INTEGER start, end, freq;
    option=on ? "1" : "0";
    if (vkd3d_squark_graphics_option("VKD3D_SQUARK_PUSH_DRAW"))
        dev.vk_procs.vkCmdPushDrawIndexedSQUARK1=pair;
    l.rendering_info.state_flags=VKD3D_RENDERING_ACTIVE;
    l.b.root_signature=&rs;
    p.result=(struct result){0};
    p.verify=verify;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (unsigned i=0; i<count; i++) {
        l.cmd.vk_command_buffer=p.cmd[i&1];
        l.b.dirty_flags=dirty ? VKD3D_PIPELINE_DIRTY_DESCRIPTOR_TABLE_OFFSETS : 0;
        l.b.descriptor_tables[0]=i+1;
        l.b.descriptor_tables[1]=i+37;
        l.b.descriptor_tables[2]=i*3;
        d3d12_command_list_DrawIndexedInstanced(&l,72,2,i,-7,i+1);
    }
    QueryPerformanceCounter(&end);
    CHECK(p.result.pushes==(dirty ? count : 0) && p.result.draws==count && !p.result.pending &&
          !p.result.errors && l.cmd.estimated_cost==count);
    return (double)(end.QuadPart-start.QuadPart)*1e9/freq.QuadPart/count;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2 && getenv("SQUARK_VK_TEST_ONLY"));
    HMODULE lib = LoadLibraryA("winevulkan.dll");
    CHECK(lib);
    PFN_vkEnumerateInstanceVersion init = (void *)GetProcAddress(lib, "vkEnumerateInstanceVersion");
    PFN_vkGetDeviceProcAddr get = (void *)GetProcAddress(lib, "vkGetDeviceProcAddr");
    CHECK(init && get && !init(&p.version) && p.magic == PROBE_MAGIC);
    push = (PFN_vkCmdPushConstants)get(p.device, "vkCmdPushConstants");
    draw = (PFN_vkCmdDrawIndexed)get(p.device, "vkCmdDrawIndexed");
    pair = (Pair)get(p.device, PAIR_NAME);
    printf("protocol=%d expected=%d\n", !!pair, atoi(argv[1]));
    CHECK(push && draw && !!pair == atoi(argv[1]));
    run(0, 4096, 1);
    uint64_t hash = p.result.hash;
    run(!!pair, 4096, 1);
    CHECK(hash == p.result.hash && hash);
    printf("PASS order, arguments, 4096 pairs, two buffers, hash=%llx\n", (unsigned long long)hash);
    route(0, 4096, 1, 1);
    CHECK(!verified_pairs);
    hash=p.result.hash;
    route(1, 4096, 1, 1);
    CHECK(hash==p.result.hash && hash);
    CHECK(verified_pairs == (pair ? 4096u : 0u));
    printf("PASS vkd3d indexed draw merged=%u hash=%llx\n",verified_pairs,(unsigned long long)hash);
    if (!pair) return 0;
    run(0, 100000, 0);
    run(1, 100000, 0);
    for (unsigned i = 0; i < 20; ++i) {
        double ns[2];
        for (unsigned j = 0; j < 2; ++j) {
            unsigned on = (i ^ j) & 1;
            ns[on] = run(on, 250000, 0);
        }
        printf("pair %u off %.3f on %.3f\n", i, ns[0], ns[1]);
        for (unsigned dirty=0;dirty<=1;dirty++) {
            for (unsigned j=0;j<2;j++) {
                unsigned on=(i ^ j)&1;
                ns[on]=route(on,250000,dirty,0);
            }
            printf("%s %u off %.3f on %.3f\n",dirty ? "route" : "clean",i,ns[0],ns[1]);
        }
    }
    return 0;
}

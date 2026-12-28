#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <vulkan/vulkan_core.h>
#define VKD3D_PATH_MAX 256
#define ascii_strcasecmp strcasecmp
static const char *app, *option;
static bool vkd3d_get_env_var(const char *name, char *out, size_t n) {
    if (!option) return false;
    snprintf(out, n, "%s", option);
    return true;
}
static bool vkd3d_get_program_name(char *out) { strcpy(out, app); return true; }
typedef unsigned UINT;
typedef int INT;
#ifndef STDMETHODCALLTYPE
#define STDMETHODCALLTYPE
#endif
#define TRACE(...)
#define WARN(...)
#define VKD3D_BREADCRUMB_AUX32(...)
#define VKD3D_BREADCRUMB_COMMAND(...)
#define D3D12_MAX_ROOT_COST 64
enum vkd3d_pipeline_type { VKD3D_PIPELINE_TYPE_GRAPHICS };
enum { VKD3D_RENDERING_ACTIVE=1, VKD3D_RENDERING_SUSPENDED=2, VKD3D_COMMAND_COST_HIGH=1,
    VKD3D_ROOT_SIGNATURE_USE_PUSH_CONSTANT_UNIFORM_BLOCK=1, VKD3D_PIPELINE_DIRTY_STATIC_SAMPLER_SET=2,
    VKD3D_PIPELINE_DIRTY_HOISTED_DESCRIPTORS=4, VKD3D_PIPELINE_DIRTY_DESCRIPTOR_TABLE_OFFSETS=8 };
struct d3d12_bind_point_layout { VkPipelineLayout vk_pipeline_layout; uint32_t vk_push_stages, flags; };
struct vkd3d_shader_descriptor_table { unsigned table_index; };
struct d3d12_root_signature {
    unsigned descriptor_table_count, descriptor_table_offset;
    uint64_t descriptor_table_mask;
    struct vkd3d_shader_descriptor_table table[4];
    struct d3d12_bind_point_layout layout;
};
struct vkd3d_pipeline_bindings {
    struct d3d12_root_signature *root_signature;
    unsigned descriptor_tables[4], descriptor_heap_dirty_mask, root_descriptor_dirty_mask, root_constant_dirty_mask, dirty_flags;
};
typedef void (*Pair)(VkCommandBuffer,VkPipelineLayout,VkShaderStageFlags,uint32_t,uint32_t,const void *,const VkDrawIndexedIndirectCommand *);
struct vkd3d_vk_device_procs {
    Pair vkCmdPushDrawIndexedSQUARK1;
    PFN_vkCmdPushConstants vkCmdPushConstants;
    PFN_vkCmdDrawIndexed vkCmdDrawIndexed;
    void (*event)(char);
};
struct device { struct vkd3d_vk_device_procs vk_procs; bool squark_om_reuse; };
struct d3d12_graphics_pipeline_state { unsigned xfb_buffer_count; };
struct state { struct d3d12_graphics_pipeline_state graphics; };
struct d3d12_command_list {
    struct device *device;
    struct state *state;
    unsigned active_queries_count, xfb_buffer_count;
    bool squark_om_blocked, squark_om_reused;
    struct { VkCommandBuffer vk_command_buffer; unsigned estimated_cost; } cmd;
    struct { unsigned dirty_flags; } dynamic_state;
    struct { unsigned state_flags; } rendering_info;
    struct { bool fallback_enabled; } predication;
    struct vkd3d_pipeline_bindings b;
};
typedef struct d3d12_command_list d3d12_command_list_iface;
union vkd3d_predicate_command_direct_args { VkDrawIndexedIndirectCommand draw_indexed; };
struct vkd3d_scratch_allocation { unsigned dummy; };
static char events[40];
static unsigned n;
#ifndef BRIDGE_BENCH
static unsigned pairs;
#endif
static bool split;
static void note(char c) { assert(n + 1 < sizeof(events)); events[n++] = c; events[n] = 0; }
#ifndef BRIDGE_BENCH
static void push(VkCommandBuffer cb,VkPipelineLayout layout,VkShaderStageFlags stages,uint32_t offset,
                 uint32_t size,const void *p) {
    const uint32_t *words=p;
    assert(cb==(VkCommandBuffer)42 && layout==(VkPipelineLayout)73 && stages==17 &&
           offset==16 && size==8 && words[0]==8 && words[1]==13);
    note('P');
}
static void draw(VkCommandBuffer cb,uint32_t count,uint32_t instances,uint32_t first,int32_t vertex,uint32_t base) {
    assert(cb==(VkCommandBuffer)42 && count==72 && instances==2 && first==17 && vertex==-7 && base==29);
    note('D');
}
static void pair(VkCommandBuffer cb,VkPipelineLayout layout,VkShaderStageFlags stages,uint32_t offset,
                 uint32_t size,const void *p,const VkDrawIndexedIndirectCommand *d) {
    ++pairs; push(cb,layout,stages,offset,size,p);
    draw(cb,d->indexCount,d->instanceCount,d->firstIndex,d->vertexOffset,d->firstInstance);
}
#endif
static unsigned vkd3d_bitmask_iter64(uint64_t *x) { unsigned i=__builtin_ctzll(*x); *x &= *x-1; return i; }
#ifdef BRIDGE_BENCH
static unsigned verified_pairs;
#define SQUARK_CENSUS(name, value) do { if (p.verify && !strcmp(#name, "PUSH_DRAW_PAIRS")) verified_pairs += value; } while (0)
#define VK_CALL(f) (vkd3d_squark_native_fpcr(), vk_procs->f)
#else
#define SQUARK_CENSUS(...)
#define VK_CALL(f) vk_procs->f
#endif
#define root_signature_get_descriptor_table(rs,i) (&(rs)->table[i])
#define d3d12_command_list_get_bindings(l,t) (&(l)->b)
#define d3d12_root_signature_get_layout(rs,t) (&(rs)->layout)
#define vk_bind_point_from_pipeline_type(t) 0
#define d3d12_command_list_update_descriptor_heaps(...) note('H')
#define d3d12_command_list_update_static_samplers(...) note('S')
#define d3d12_command_list_update_hoisted_descriptors(...) note('O')
#define d3d12_command_list_update_root_descriptors(...) note('U')
#define d3d12_command_list_update_root_constants(...) note('C')
#define d3d12_command_list_end_transfer_batch(...)
#define d3d12_command_list_flush_rtas_batch(...)
#define d3d12_command_list_promote_dsv_layout(...)
#define d3d12_command_list_update_graphics_pipeline(l,t) (split ? ((l)->rendering_info.state_flags=0, true) : true)
#define d3d12_command_list_update_rendering_info(l) true
#define d3d12_command_list_update_dynamic_state(...)
#define d3d12_command_list_handle_active_queries(l,end) do { if ((l)->active_queries_count) note('Q'); } while (0)
#define vkd3d_timestamp_profiler_mark_pre_command(...) note('T')
#define d3d12_command_list_check_render_pass_barrier(...) note('B')
#define d3d12_command_list_emit_render_pass_transition(...)
#define d3d12_command_list_debug_mark_begin_region(...)
#define vkCmdBeginRendering(...) event('R')
#define squark_om_safe_pipeline(x) true
#define d3d12_command_list_fixup_null_xfb_buffers(...) true
#define vkCmdBindTransformFeedbackBuffersEXT(...) event('X')
#define vkCmdBeginTransformFeedbackEXT(...) event('F')
#define impl_from_ID3D12GraphicsCommandList(x) (x)
#define d3d12_command_list_update_index_buffer(l) true
#define d3d12_command_list_emit_predicated_command(l,k,b,a,s) ((void)(s),(void)(a),true)
#define d3d12_command_list_check_index_buffer_strip_cut_value(...)
#define vkCmdDrawIndexedIndirect(...) event('I')
#include "commands.inc"

#ifndef BRIDGE_BENCH
int main(void) {
    struct d3d12_root_signature rs={.descriptor_table_count=2, .descriptor_table_offset=16, .descriptor_table_mask=5,
        .table={{1},{0},{0}}, .layout={.vk_pipeline_layout=(VkPipelineLayout)73}};
    struct state state={0};
    char ref[sizeof(events)];
    app="other.exe"; assert(!vkd3d_squark_graphics_option("VKD3D_SQUARK_PUSH_DRAW"));
    option="1"; assert(vkd3d_squark_graphics_option("VKD3D_SQUARK_PUSH_DRAW"));
    app="FlightSimulator2024.exe"; option=NULL; assert(vkd3d_squark_graphics_option("VKD3D_SQUARK_PUSH_DRAW"));
    option="0"; assert(!vkd3d_squark_graphics_option("VKD3D_SQUARK_PUSH_DRAW"));
    unsigned hits=0;
    for (unsigned m=0; m<2048; ++m) for (unsigned on=0; on<2; ++on) {
        struct device dev={.vk_procs={on ? pair : NULL,push,draw,note}};
        struct d3d12_command_list l={.device=&dev,.state=&state};
        n=pairs=0; events[0]=0;
        l.cmd.vk_command_buffer=(VkCommandBuffer)42;
        l.rendering_info.state_flags=m&1 ? VKD3D_RENDERING_ACTIVE : (m&2 ? VKD3D_RENDERING_SUSPENDED : 0);
        split=!!(m&4); l.active_queries_count=!!(m&8); l.predication.fallback_enabled=!!(m&16);
        rs.layout.flags=!!(m&32); rs.layout.vk_push_stages=m&64 ? 0 : 17;
        l.b.root_signature=m&128 ? NULL : &rs;
        l.b.dirty_flags=m&256 ? 0 : VKD3D_PIPELINE_DIRTY_DESCRIPTOR_TABLE_OFFSETS;
        l.b.root_constant_dirty_mask=!!(m&512); l.b.root_descriptor_dirty_mask=!!(m&1024);
        l.b.descriptor_tables[0]=13; l.b.descriptor_tables[2]=8;
        d3d12_command_list_DrawIndexedInstanced(&l,72,2,17,-7,29);
        assert(l.cmd.estimated_cost==1 && n && events[n-1]==(m&16?'I':'D'));
        assert(!memchr(events,'D',n-1) && !memchr(events,'I',n-1));
        if (!on) strcpy(ref,events); else assert(!strcmp(events,ref));
#ifdef VKD3D_ENABLE_PROFILING
        assert(!pairs);
#else
        assert(pairs==(on && (m&1) && !(m & (4 | 8 | 16 | 32 | 64 | 128 | 256))));
#endif
        hits+=pairs;
    }
    printf("PASS 2048 dispatch decisions, %u pairs\n",hits);
}
#endif

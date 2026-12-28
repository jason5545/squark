/* CPU-only. Compile the driver's uploader directly. Replace Metal memory,
 * the BO free list and the argument table with ordinary host storage. */
#include "kk_physical_device.h"
#include "kk_cmd_buffer.c"
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); abort(); } } while (0)
enum { BO_COUNT = 256, DRAWS = 10087 };
typedef struct kk_root_descriptor_table Root;
static struct kk_cmd_buffer cmd;
static struct kk_device dev;
static struct kk_physical_device pdev;
static struct kk_cmd_bo blocks[BO_COUNT];
static struct kk_bo buffers[BO_COUNT];
static unsigned used, limit, binds;
static uint64_t bound;
static uint8_t *arena;

VkResult kk_cmd_pool_alloc_bo(struct kk_cmd_pool *pool, struct kk_cmd_bo **out) {
    if (used == limit)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out = &blocks[used++];
    return VK_SUCCESS;
}
VkResult kk_alloc_bo(struct kk_device *d, struct vk_object_base *o, uint64_t n,
                     uint64_t a, struct kk_bo **b) {
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
VkResult __vk_errorf(const void *o, VkResult error, const char *file, int line,
                    const char *format, ...) {
    return error;
}
void mtl_set_address(mtl_argument_table *table, uint64_t addr, uint32_t slot) {
    CHECK(slot == 0);
    bound = addr;
    binds++;
}
static void begin(bool enabled) {
    memset(&cmd.state, 0, sizeof(cmd.state));
    memset(&cmd.uploader, 0, sizeof(cmd.uploader));
    list_inithead(&cmd.uploader.bos);
    cmd.vk.base.device = &dev.vk;
    dev.vk.physical = &pdev.vk;
    cmd.vk.record_result = VK_SUCCESS;
    dev.compact_roots = enabled;
    used = binds = bound = 0;
    limit = BO_COUNT;
}
static uint8_t *address(uint64_t addr, size_t size) {
    CHECK(addr >= (uintptr_t)arena && addr <= (uintptr_t)arena + BO_COUNT * KK_CMD_BO_SIZE - size);
    CHECK(!(addr % 8));
    return (uint8_t *)(uintptr_t)addr;
}
static void dynamic_binding(struct kk_descriptor_state *desc) {
    struct kk_descriptor_set_layout layout = {0};
    struct vk_pipeline_layout pipeline = {0};
    layout.vk.dynamic_descriptor_count = 1;
    pipeline.set_layouts[0] = &layout.vk;
    struct kk_descriptor_set *s = calloc(1, sizeof(*s) + sizeof(*s->dynamic_buffers));
    CHECK(s);
    s->layout = &layout;
    s->dynamic_buffers[0] = (struct kk_buffer_address){0x10000, 128, 0};
    VkDescriptorSet set = kk_descriptor_set_to_handle(s);
    uint32_t offset = 256;
    VkBindDescriptorSetsInfoKHR info = {
        .layout = vk_pipeline_layout_to_handle(&pipeline),
        .descriptorSetCount = 1, .pDescriptorSets = &set,
        .dynamicOffsetCount = 1, .pDynamicOffsets = &offset,
    };
    kk_bind_descriptor_sets(desc, &info);
    CHECK(desc->has_dynamic_buffers && desc->root.dynamic_buffers[0].base_addr == 0x10100);
    free(s);
    desc->sets[0] = NULL;
}
static unsigned seed = 73;
static unsigned random_word(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}
static void verify(void) {
    enum { COUNT = 240 };
    static Root saved[COUNT], reference[COUNT];
    size_t sizes[COUNT];
    CHECK(offsetof(Root, zero) + sizeof(saved[0].zero) <= KK_STATIC_ROOT_SIZE);
    CHECK(offsetof(Root, dynamic_buffers[0].zero) + sizeof(uint32_t) <= KK_STATIC_ROOT_SIZE);
    CHECK(KK_STATIC_ROOT_SIZE < sizeof(Root));
    unsigned short_count = 0;
    for (unsigned round = 0; round < 100; ++round)
    for (unsigned on = 0; on < 2; on++) {
        bool dynamic[2] = {false, false};
        seed = 73 + round;
        begin(on);
#ifdef TEST_VECTOR_UBO
        pdev.settings.vector_ubo = round & 1;
#endif
        for (unsigned i = 0; i < COUNT; ++i) {
            bool compute = (random_word() % 6) == 0;
            VkPipelineBindPoint point = compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
            struct kk_descriptor_state *desc = kk_get_descriptors_state(&cmd, point);
            if ((round % 3 == 1 && i == 31) || (round % 3 == 2 && (i == 0 || i == 103))) {
                dynamic_binding(desc);
                dynamic[compute] = true;
            }
            CHECK(dynamic[compute] == desc->has_dynamic_buffers);
            unsigned tag = random_word();
            if (desc->has_dynamic_buffers)
                desc->root.dynamic_buffers[KK_MAX_DYNAMIC_BUFFERS - 1].base_addr = tag;
            memcpy(desc->root.push + KK_MAX_PUSH_SIZE - sizeof(tag), &tag, sizeof(tag));
            desc->root.sets[KK_MAX_SETS - 1] = tag;
            if (!compute) desc->root.draw.attrib_base[KK_MAX_ATTRIBS - 1] = tag;
            desc->root_dirty = true;
            uint64_t addr = kk_upload_descriptor_root(&cmd, point);
            CHECK(addr && addr == desc->root.addr && !desc->root_dirty);
#ifdef TEST_VECTOR_UBO
            if (pdev.settings.vector_ubo) CHECK(!(addr % 16));
#endif
            kk_cmd_bind_root_to_argument_table(&cmd, addr);
            kk_cmd_bind_root_to_argument_table(&cmd, addr);
            CHECK(bound == addr && cmd.state.root_addr == addr);
            memcpy(&saved[i], &desc->root, sizeof(Root));
            sizes[i] = on && !dynamic[compute] ? KK_STATIC_ROOT_SIZE : sizeof(Root);
            /* Exclude the self-pointer. Reconstruct the omitted, unbound
             * dynamic slots as zero and compare the entire logical table. */
            Root actual = {0};
            memcpy(&actual, address(addr, sizes[i]), sizes[i]);
            actual.addr = 0;
            if (!on)
                memcpy(&reference[i], &actual, sizeof(actual));
            else
                CHECK(!memcmp(&actual, &reference[i], sizeof(actual)));
            CHECK(actual.dynamic_buffers[0].zero == 0);
            for (unsigned z = 0; z < 4; ++z) CHECK(actual.zero[z] == 0);
            CHECK(!memcmp(address(addr, sizes[i]), &saved[i], sizes[i]));
            for (size_t n = sizes[i]; n < sizeof(Root); n++)
                CHECK(((uint8_t *)&saved[i])[n] == 0);
            unsigned size = 1 + random_word() % 320;
            if (i % 43 == 8) size = KK_CMD_BO_SIZE - 8;
            unsigned align_B = 1u << (random_word() % 13);
            struct kk_ptr p = kk_pool_alloc(&cmd, size, align_B);
            CHECK(p.cpu && p.offset % align_B == 0 && p.offset + size <= KK_CMD_BO_SIZE);
            memset(p.cpu, 0x7d, size);
        }
        for (unsigned i = 0; i < COUNT; ++i)
            CHECK(!memcmp(address(saved[i].addr, sizes[i]), &saved[i], sizes[i]));
        CHECK(binds == COUNT * (dev.compact_roots ? 1 : 2));
        CHECK(cmd.state.root_uploads == COUNT);
        CHECK(cmd.state.root_binds_skipped == (on ? COUNT : 0));
        if (!dev.compact_roots) CHECK(!cmd.state.short_roots);
        short_count += cmd.state.short_roots;
    }
    CHECK(short_count > 0);
    for (unsigned on = 0; on < 2; ++on) {
        begin(on);
        limit = 0;
        cmd.state.gfx.descriptors.root_dirty = true;
        CHECK(!kk_upload_descriptor_root(&cmd, VK_PIPELINE_BIND_POINT_GRAPHICS));
        CHECK(cmd.vk.record_result == VK_ERROR_OUT_OF_DEVICE_MEMORY && cmd.state.gfx.descriptors.root_dirty);
    }
    printf("PASS %u paired snapshots, %u compact roots, mixed allocations, dynamic bindings, OOM\n", 100 * COUNT, short_count);
}

static uint64_t run(bool enabled, unsigned draws) {
    begin(enabled);
    struct kk_descriptor_state *d = &cmd.state.gfx.descriptors;
    uint64_t start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    for (unsigned i = 0; i < draws; i++) {
        /* Table offsets change on every draw, not a single repeated root. */
        uint32_t offsets[] = {i * 5, i * 9, i + 7};
        VkPushConstantsInfoKHR info = {.pValues = offsets, .size = sizeof(offsets)};
        kk_push_constants(&cmd, d, &info);
        if (i % 2 == 0) d->root.draw.attrib_base[0] = i * 256ull;
        uint64_t addr = kk_upload_descriptor_root(&cmd, VK_PIPELINE_BIND_POINT_GRAPHICS);
        kk_cmd_bind_root_to_argument_table(&cmd, addr);
        struct kk_ptr extra = kk_pool_alloc(&cmd, 64, 16);
        memset(extra.cpu, (int)i, 64);
    }
    uint64_t end = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    CHECK(end > start && cmd.vk.record_result == VK_SUCCESS && binds == draws);
    size_t size = enabled ? KK_STATIC_ROOT_SIZE : sizeof(Root);
    CHECK(!memcmp(address(bound, size), &d->root, size));
    return end - start;
}

int main(int argc, char **argv) {
    CHECK(!posix_memalign((void **)&arena, 16384, BO_COUNT * KK_CMD_BO_SIZE));
    memset(arena, 0xad, BO_COUNT * KK_CMD_BO_SIZE);
    for (unsigned i = 0; i < BO_COUNT; ++i) {
        buffers[i].cpu = arena + i * KK_CMD_BO_SIZE;
        buffers[i].gpu = (uintptr_t)buffers[i].cpu;
        blocks[i].bo = &buffers[i];
    }
    if (argc == 1) {
        verify();
    } else {
        printf("root=%zu compact=%zu draws=%u\n", sizeof(Root), KK_STATIC_ROOT_SIZE, DRAWS);
        for (unsigned trial = 0; trial < 16; trial++) {
            double ns[2];
            for (unsigned i = 0; i < 2; i++) {
                unsigned on = i ^ (trial & 1);
                run(on, DRAWS);
                uint64_t elapsed = 0;
                for (unsigned j = 0; j < 8; j++)
                    elapsed += run(on, DRAWS);
                ns[on] = (double)elapsed / (8 * DRAWS);
                CHECK(cmd.state.short_roots == (on ? DRAWS : 0));
                if (!trial) printf("enabled=%u blocks=%u compact=%u\n", on, used, cmd.state.short_roots);
            }
            printf("pair %u off %.3f on %.3f\n", trial, ns[0], ns[1]);
        }
    }
    free(arena);
    return 0;
}

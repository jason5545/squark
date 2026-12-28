/* CPU differential test. Compile real KK code and the vkd3d copy functions
 * extracted by test-host-copy.py. Only the device, heap and handles are mocked.
 * No loader, Metal device, Wine prefix or simulator required. */
#include "kk_descriptor_set_layout.c"
#include "kk_descriptor_set.c"
#include "copy-types.h"
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); abort(); } } while (0)
#define VKD3D_MAX_BINDLESS_DESCRIPTOR_SETS 2
#define VK_CALL(f) vk_procs->f
static bool census = true;
#define SQUARK_CENSUS(k, n) do { if (__builtin_expect(census, 0)) k += (n); } while (0)
static unsigned HOST_COPY_SETS, HOST_COPY_SLOTS, COPY_UPDATE_CALLS;

enum { VKD3D_DESCRIPTOR_FLAG_SINGLE_DESCRIPTOR = 1, VKD3D_DESCRIPTOR_FLAG_RAW_VA_AUX_BUFFER = 2,
       VKD3D_DESCRIPTOR_FLAG_BUFFER_OFFSET = 4, VKD3D_TYPED_OFFSET_BUFFER = 8, VKD3D_SSBO_OFFSET_BUFFER = 16 };
typedef enum { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER } D3D12_DESCRIPTOR_HEAP_TYPE;
struct vkd3d_vk_device_procs {
    PFN_vkGetDescriptorSetHostMappingVALVE vkGetDescriptorSetHostMappingVALVE;
    PFN_vkGetDescriptorSetLayoutHostMappingInfoVALVE vkGetDescriptorSetLayoutHostMappingInfoVALVE;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets;
};
struct vkd3d_bindless_set_info {
    D3D12_DESCRIPTOR_HEAP_TYPE heap_type;
    VkDescriptorSetLayout vk_set_layout, vk_host_set_layout;
    uint32_t binding_index, set_index;
    size_t host_mapping_offset, host_mapping_descriptor_size;
    pfn_vkd3d_host_mapping_copy_template host_copy_template;
    pfn_vkd3d_host_mapping_copy_template_single host_copy_template_single;
};
struct bindings { struct vkd3d_bindless_set_info set_info[2]; unsigned flags; };
struct d3d12_device {
    VkDevice vk_device;
    struct vkd3d_vk_device_procs vk_procs;
    struct { bool VALVE_descriptor_set_host_mapping; } vk_info;
    struct {
        VkPhysicalDeviceVulkan12Properties vulkan_1_2_properties;
        VkPhysicalDeviceDescriptorSetHostMappingFeaturesVALVE descriptor_set_host_mapping_features;
    } device_info;
    struct bindings bindless_state;
};
struct d3d12_descriptor_heap {
    struct d3d12_device *device;
    struct d3d12_descriptor_heap_set sets[2];
    struct { uint8_t *host_allocation; size_t offsets[2]; } descriptor_buffer;
    struct { void *host_ptr; } raw_va_aux_buffer, buffer_ranges;
};
struct vkd3d_descriptor_binding { unsigned set, binding; };
struct vkd3d_bound_buffer_range { unsigned offset, length; };
struct types { uint32_t set_info_mask; struct vkd3d_descriptor_binding single_binding; };
struct view { struct { uint32_t flags, tag; } info; };
struct d3d12_desc_split {
    struct d3d12_descriptor_heap *heap;
    uint32_t offset;
    struct types *types;
    struct view *view;
};
typedef struct d3d12_desc_split vkd3d_cpu_descriptor_va_t;
#define d3d12_desc_decode_va(x) (x)
#define d3d12_device_uses_descriptor_buffers(x) false
static unsigned vkd3d_bitmask_iter32(uint32_t *mask) {
    unsigned index = __builtin_ctz(*mask);
    *mask &= *mask - 1;
    return index;
}
static struct vkd3d_descriptor_binding vkd3d_bindless_state_binding_from_info_index(struct bindings *b, unsigned i) {
    return (struct vkd3d_descriptor_binding){b->set_info[i].set_index, b->set_info[i].binding_index};
}
#include "copy-functions.h"

enum { N = 16, PREFIX = 64 };
struct data {
    uint8_t bytes[2][PREFIX + 64 * N];
    struct types types[N];
    struct view views[N];
    VkDeviceAddress va[N];
    struct vkd3d_bound_buffer_range ranges[N];
};
struct fixture {
    struct data data;
    struct kk_descriptor_set sets[2];
    struct d3d12_descriptor_heap heap;
};
static struct d3d12_device device;
static struct kk_descriptor_set_layout *layouts[2][2];
static VkDescriptorSet fail_map;
static unsigned updates;

static void map_set(VkDevice dev, VkDescriptorSet set, void **ptr) {
    kk_GetDescriptorSetHostMappingVALVE(dev, set, ptr);
    if (set == fail_map) *ptr = NULL;
}
static void update(VkDevice dev, uint32_t w, const VkWriteDescriptorSet *writes,
                   uint32_t c, const VkCopyDescriptorSet *copies) {
    updates++;
    kk_UpdateDescriptorSets(dev, w, writes, c, copies);
}
static void init_heap(struct fixture *f, bool dst, unsigned missing) {
    memset(f, 0, sizeof(*f));
    f->heap.device = &device;
    f->heap.raw_va_aux_buffer.host_ptr = f->data.va;
    f->heap.buffer_ranges.host_ptr = f->data.ranges;
    for (unsigned i = 0; i < 2; i++) {
        struct kk_descriptor_set *s = &f->sets[i];
        s->layout = layouts[dst][i];
        s->mapped_ptr = f->data.bytes[i];
        s->size = sizeof(f->data.bytes[i]);
        f->heap.sets[i].vk_descriptor_set = kk_descriptor_set_to_handle(s);
        fail_map = missing & (1u << i) ? kk_descriptor_set_to_handle(s) : VK_NULL_HANDLE;
        d3d12_descriptor_heap_get_host_mapping(&f->heap, &device.bindless_state.set_info[i], i);
    }
}
static struct d3d12_desc_split at(struct fixture *f, unsigned i) {
    return (struct d3d12_desc_split){&f->heap, i, &f->data.types[i], &f->data.views[i]};
}
static void setup(bool enabled) {
    device.vk_info.VALVE_descriptor_set_host_mapping = enabled;
    for (unsigned i = 0; i < 2; i++) {
        struct vkd3d_bindless_set_info *b = &device.bindless_state.set_info[i];
        *b = (struct vkd3d_bindless_set_info){
            .set_index = i, .binding_index = 1,
            .vk_host_set_layout = kk_descriptor_set_layout_to_handle(layouts[0][i]),
            .vk_set_layout = kk_descriptor_set_layout_to_handle(layouts[1][i]),
        };
        vkd3d_squark_init_host_copy(&device, b);
    }
}
static void guards(void) {
    VkDescriptorType types[] = { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
    VkMutableDescriptorTypeListEXT list = {2, types};
    CHECK(kk_host_copy_binding(VK_DESCRIPTOR_TYPE_MUTABLE_EXT, &list));
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_MUTABLE_EXT, NULL));
    types[1] = VK_DESCRIPTOR_TYPE_SAMPLER;
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_MUTABLE_EXT, &list));
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NULL));
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, NULL));
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NULL));
    CHECK(!kk_host_copy_binding(VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK, NULL));
    setup(true);
    struct vkd3d_bindless_set_info original = device.bindless_state.set_info[0];
    CHECK(original.host_copy_template && original.host_copy_template_single);
    original.host_copy_template = NULL;
    original.host_copy_template_single = NULL;
    struct vkd3d_bindless_set_info b;
#define REJECT(field, value) do { b = original; __typeof__(field) old = field; field = value; \
    vkd3d_squark_init_host_copy(&device, &b); CHECK(!b.host_copy_template && !b.host_copy_template_single); field = old; } while (0)
    REJECT(device.vk_info.VALVE_descriptor_set_host_mapping, false);
    REJECT(device.device_info.descriptor_set_host_mapping_features.descriptorSetHostMapping, false);
    REJECT(device.device_info.vulkan_1_2_properties.driverName[0], 'X');
    REJECT(device.vk_procs.vkGetDescriptorSetHostMappingVALVE, NULL);
    REJECT(device.vk_procs.vkGetDescriptorSetLayoutHostMappingInfoVALVE, NULL);
    REJECT(b.heap_type, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    REJECT(b.vk_host_set_layout, VK_NULL_HANDLE);
    REJECT(b.vk_set_layout, VK_NULL_HANDLE);
    REJECT(b.binding_index, 2);
    REJECT(layouts[0][0]->host_copyable, false);
    REJECT(layouts[1][0]->host_copyable, false);
    REJECT(layouts[1][0]->binding[1].stride, 32);
    REJECT(layouts[1][0]->binding[1].offset, 0);
#undef REJECT
}

static void copy(struct fixture *src, struct fixture *dst, unsigned mask, unsigned count) {
    for (unsigned i = 0; i < N; i++) {
        src->data.types[i].set_info_mask = mask;
        src->data.types[i].single_binding = (struct vkd3d_descriptor_binding){mask == 2, 1};
        src->data.views[i].info.flags = VKD3D_DESCRIPTOR_FLAG_RAW_VA_AUX_BUFFER |
                VKD3D_DESCRIPTOR_FLAG_BUFFER_OFFSET | (mask == 3 ? 0 : VKD3D_DESCRIPTOR_FLAG_SINGLE_DESCRIPTOR);
    }
    if (count == 1)
        d3d12_desc_copy_single(at(dst, N - count), at(src, 1), &device);
    else
        d3d12_desc_copy_range(at(dst, N - count), at(src, 1), count, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, &device);
}
struct pair { uint16_t src, dst; };

/* Only compare the CPU copy bodies. One source and one destination per
 * path, no Wine transition or simulated cost for it. No census in timing. */
static void benchmark(struct fixture *src, struct fixture *ref, struct fixture *dst,
                      const struct pair *pairs, unsigned count) {
    census = false;
    device.vk_procs.vkUpdateDescriptorSets = kk_UpdateDescriptorSets;
    for (unsigned round = 0; round < 13; round++) {
        double ns[2];
        for (unsigned j = 0; j < 2; j++) {
            unsigned fast = j ^ (round & 1);
            struct d3d12_desc_split s = at(src, 0), d = at(fast ? dst : ref, 0);
            uint64_t start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            for (unsigned i = 0; i < count; i++) {
                s.offset = pairs[i].src;
                d.offset = pairs[i].dst;
                d3d12_desc_copy_single(d, s, &device);
            }
            uint64_t end = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            CHECK(end > start);
            ns[fast] = (double)(end - start) / count;
        }
        CHECK(!memcmp(ref->sets[0].mapped_ptr, dst->sets[0].mapped_ptr, dst->sets[0].size));
        if (round)
            printf("CPU ns/copy %u update %.3f direct %.3f\n", round, ns[0], ns[1]);
    }
}

/* Keep the captured slot numbers, but use synthetic payloads and one
 * scratch destination per path. Compare every write before reusing a slot. */
static void indices(bool bench) {
    enum { slots = 32768, stride = 64 };
    struct fixture src, ref, dst;
    unsigned sh, si, dh, di, calls = 0;
    struct pair *pairs = NULL;
    size_t capacity = 0;
    layouts[0][0]->binding[1].stride = layouts[1][0]->binding[1].stride = stride;
    setup(true);
    init_heap(&src, false, 0);
    init_heap(&ref, true, 1);
    init_heap(&dst, true, 0);
    struct fixture *heaps[] = { &src, &ref, &dst };
    for (unsigned i = 0; i < 3; i++) {
        struct fixture *f = heaps[i];
        f->sets[0].size = PREFIX + stride * slots;
        f->sets[0].mapped_ptr = calloc(1, f->sets[0].size);
        CHECK(f->sets[0].mapped_ptr);
        fail_map = i == 1 ? f->heap.sets[0].vk_descriptor_set : VK_NULL_HANDLE;
        d3d12_descriptor_heap_get_host_mapping(&f->heap, &device.bindless_state.set_info[0], 0);
    }
    src.data.types[0].set_info_mask = 1;
    src.data.types[0].single_binding = (struct vkd3d_descriptor_binding){0, 1};
    src.data.views[0].info.flags = VKD3D_DESCRIPTOR_FLAG_SINGLE_DESCRIPTOR;
    HOST_COPY_SLOTS = COPY_UPDATE_CALLS = updates = 0;
    while (scanf("%u %u %u %u", &sh, &si, &dh, &di) == 4) {
        CHECK(si < slots && di < slots);
        if (bench) {
            if (capacity == calls) {
                capacity = capacity ? 2 * capacity : 32768;
                pairs = realloc(pairs, capacity * sizeof(*pairs));
                CHECK(pairs);
            }
            pairs[calls] = (struct pair){si, di};
        }
        uint32_t payload[stride / sizeof(uint32_t)] = {sh, si, dh, di, ++calls};
        memcpy((uint8_t *)src.sets[0].mapped_ptr + PREFIX + stride * si, payload, stride);
        /* Metadata stays in slot 0. Only payload addressing uses the trace. */
        struct d3d12_desc_split s = at(&src, 0), a = at(&ref, 0), b = at(&dst, 0);
        s.offset = si;
        a.offset = b.offset = di;
        d3d12_desc_copy_single(a, s, &device);
        CHECK(updates == calls);
        d3d12_desc_copy_single(b, s, &device);
        CHECK(updates == calls && HOST_COPY_SLOTS == calls && COPY_UPDATE_CALLS == calls);
        size_t pos = PREFIX + stride * di;
        CHECK(!memcmp((uint8_t *)ref.sets[0].mapped_ptr + pos, payload, stride));
        CHECK(!memcmp((uint8_t *)dst.sets[0].mapped_ptr + pos, payload, stride));
    }
    CHECK(calls && feof(stdin));
    CHECK(!memcmp(ref.sets[0].mapped_ptr, dst.sets[0].mapped_ptr, dst.sets[0].size));
    if (bench)
        benchmark(&src, &ref, &dst, pairs, calls);
    free(pairs);
    for (unsigned i = 0; i < 3; i++)
        free(heaps[i]->sets[0].mapped_ptr);
    printf("PASS %u index pairs with synthetic 64-byte descriptors, %u reference updates, %u direct copies\n",
            calls, updates, HOST_COPY_SLOTS);
}

static void differential(void) {
    unsigned cases = 0;
    guards();
    for (unsigned stride = 16; stride <= 64; stride *= 2)
    for (unsigned mask = 1; mask <= 3; mask++)
    for (unsigned count = 1; count < N; count++)
    for (unsigned missing = 0; missing < 16; missing++) {
        struct fixture src, dst;
        struct data reference;
        layouts[0][0]->binding[1].stride = layouts[1][0]->binding[1].stride = stride;
        for (unsigned fast = 0; fast < 2; fast++) {
            setup(fast);
            HOST_COPY_SETS = HOST_COPY_SLOTS = COPY_UPDATE_CALLS = updates = 0;
            init_heap(&src, false, missing & 3);
            init_heap(&dst, true, missing >> 2);
            for (size_t n = 0; n < sizeof(src.data); n++)
                ((uint8_t *)&src.data)[n] = (uint8_t)(n * 71 + n / 127 + cases);
            memset(&dst.data, 0xa5, sizeof(dst.data));
            copy(&src, &dst, mask, count);
            unsigned mapped = fast ? mask & ~(missing | missing >> 2) : 0;
            CHECK(HOST_COPY_SETS == (fast ? 4 - __builtin_popcount(missing) : 0));
            CHECK(HOST_COPY_SLOTS == count * __builtin_popcount(mapped));
            CHECK(updates == (mapped != mask) && COPY_UPDATE_CALLS == updates);
            if (!fast)
                memcpy(&reference, &dst.data, sizeof(reference));
            else
                CHECK(!memcmp(&reference, &dst.data, sizeof(reference)));
        }
        cases++;
    }
    printf("PASS guards and %u differential cases (KK update vs direct/mixed copy)\n", cases);
}

int main(int argc, char **argv) {
    device.vk_procs = (struct vkd3d_vk_device_procs){map_set, kk_GetDescriptorSetLayoutHostMappingInfoVALVE, update};
    device.device_info.descriptor_set_host_mapping_features.descriptorSetHostMapping = true;
    strcpy(device.device_info.vulkan_1_2_properties.driverName, "KosmicKrisp");
    device.bindless_state.flags = VKD3D_TYPED_OFFSET_BUFFER;
    for (unsigned side = 0; side < 2; side++) {
        for (unsigned i = 0; i < 2; i++) {
            struct kk_descriptor_set_layout *l = calloc(1, sizeof(*l) + 2 * sizeof(l->binding[0]));
            CHECK(l);
            layouts[side][i] = l;
            l->binding_count = 2;
            l->binding[1].offset = PREFIX;
            l->binding[1].stride = i ? 16 : 64;
            l->binding[1].type = i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            l->host_copyable = kk_host_copy_binding(l->binding[1].type, NULL);
        }
    }
    if (argc == 1)
        differential();
    else {
        CHECK(argc == 2 && (!strcmp(argv[1], "indices") || !strcmp(argv[1], "bench")));
        indices(!strcmp(argv[1], "bench"));
    }
    for (unsigned side = 0; side < 2; side++)
        for (unsigned i = 0; i < 2; i++)
            free(layouts[side][i]);
    return 0;
}

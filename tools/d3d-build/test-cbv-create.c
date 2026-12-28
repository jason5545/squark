/* CPU differential and timing test. Compile real KK descriptor code and the
 * vkd3d CBV creation function extracted by test-cbv-create.py. Only the
 * device, heaps, resources and Vulkan dispatch entry are mocked. No loader,
 * Metal device, Wine prefix or simulator is used. */
#include "kk_descriptor_set_layout.c"
#include "kk_descriptor_set.c"
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); abort(); } } while (0)
#define VKD3D_MAX_BINDLESS_DESCRIPTOR_SETS 7
#define VKD3D_THREAD_LOCAL __thread
#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#define D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT 256
#define DXGI_FORMAT_UNKNOWN 0
typedef uint64_t D3D12_GPU_VIRTUAL_ADDRESS;
typedef struct { D3D12_GPU_VIRTUAL_ADDRESS BufferLocation; uint32_t SizeInBytes; } D3D12_CONSTANT_BUFFER_VIEW_DESC;

enum {
    VKD3D_BINDLESS_CBV_AS_SSBO = 1u << 0,
    VKD3D_BINDLESS_RAW_SSBO = 1u << 1,
    VKD3D_BINDLESS_MUTABLE_TYPE = 1u << 6,
    VKD3D_BINDLESS_MUTABLE_TYPE_SPLIT_RAW_TYPED = 1u << 12,
    VKD3D_BINDLESS_SET_CBV = 1u << 1,
};
enum vkd3d_bindless_state_info_indices {
    VKD3D_BINDLESS_STATE_INFO_INDEX_SAMPLER = 0,
    VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SPLIT_TYPED = 1,
    VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SPLIT_RAW = 2,
    VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SINGLE = 1,
};
enum {
    VKD3D_DESCRIPTOR_FLAG_RAW_VA_AUX_BUFFER = 1u << 1,
    VKD3D_DESCRIPTOR_FLAG_BUFFER_OFFSET = 1u << 2,
    VKD3D_DESCRIPTOR_FLAG_BUFFER_VA_RANGE = 1u << 3,
    VKD3D_DESCRIPTOR_FLAG_NON_NULL = 1u << 4,
    VKD3D_DESCRIPTOR_FLAG_SINGLE_DESCRIPTOR = 1u << 5,
};

struct vkd3d_descriptor_binding { uint8_t set; uint8_t binding; };
struct vkd3d_bindless_set_info { uint32_t set_index, binding_index; };
struct vkd3d_bindless_state {
    uint32_t flags;
    struct vkd3d_bindless_set_info set_info[VKD3D_MAX_BINDLESS_DESCRIPTOR_SETS];
};
struct vkd3d_descriptor_metadata_types {
    uint8_t set_info_mask;
    struct vkd3d_descriptor_binding single_binding;
};
struct vkd3d_descriptor_metadata_view {
    union {
        struct {
            uint8_t flags;
            uint8_t dxgi_format;
            uint16_t padding;
            uint32_t range;
            VkDeviceAddress va;
        } buffer;
    } info;
};
struct vkd3d_unique_resource {
    VkBuffer vk_buffer;
    struct { uint32_t index, va_map_timestamp; } cookie;
    VkDeviceAddress va;
    VkDeviceSize size;
    void *view_map;
};
struct vkd3d_va_map { int unused; };
struct vkd3d_memory_allocator { struct vkd3d_va_map va_map; };
union vkd3d_descriptor_info {
    VkBufferView buffer_view;
    VkDescriptorBufferInfo buffer;
    VkDescriptorImageInfo image;
    VkDeviceAddress va;
};
struct vkd3d_vk_device_procs {
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets;
    PFN_vkGetDescriptorEXT vkGetDescriptorEXT;
};
struct d3d12_device {
    VkDevice vk_device;
    struct vkd3d_vk_device_procs vk_procs;
    struct vkd3d_bindless_state bindless_state;
    struct vkd3d_memory_allocator memory_allocator;
    struct {
        struct {
            uint32_t robustUniformBufferDescriptorSize;
            uint32_t robustUniformTexelBufferDescriptorSize;
        } descriptor_buffer_properties;
    } device_info;
    bool squark_create_cbv;
};
struct d3d12_descriptor_heap_set {
    VkDescriptorSet vk_descriptor_set;
    size_t stride;
    void *mapped_set;
};
struct d3d12_descriptor_heap {
    struct d3d12_device *device;
    struct d3d12_descriptor_heap_set sets[VKD3D_MAX_BINDLESS_DESCRIPTOR_SETS];
};
struct d3d12_desc_split {
    struct d3d12_descriptor_heap *heap;
    uint32_t offset;
    struct vkd3d_descriptor_metadata_types *types;
    struct vkd3d_descriptor_metadata_view *view;
};
typedef struct d3d12_desc_split vkd3d_cpu_descriptor_va_t;

#define d3d12_desc_decode_va(x) (x)
#define d3d12_device_uses_descriptor_buffers(x) false
#define VK_CALL(f) vk_procs->f
#define WARN(...) ((void)0)
#define vkd3d_descriptor_metadata_view_set_qa_cookie(view, cookie) ((void)0)
#define vkd3d_descriptor_debug_write_descriptor(heap, heap_cookie, offset, type_flags, cookie) ((void)0)
static unsigned CREATE_CBV, CBV_DIRECT;
static bool census = true;
#define SQUARK_CENSUS(k, n) do { if (__builtin_expect(census, 0)) k += (n); } while (0)

static void *d3d12_descriptor_heap_get_mapped_payload(struct d3d12_descriptor_heap *heap,
        unsigned set_index, unsigned desc_index)
{
    return (uint8_t *)heap->sets[set_index].mapped_set + (size_t)desc_index * heap->sets[set_index].stride;
}
static struct vkd3d_descriptor_binding vkd3d_bindless_state_binding_from_info_index(
        const struct vkd3d_bindless_state *bindless_state, uint32_t index)
{
    return (struct vkd3d_descriptor_binding){
        bindless_state->set_info[index].set_index, bindless_state->set_info[index].binding_index};
}
static VkDescriptorType vkd3d_bindless_state_get_cbv_descriptor_type(
        const struct vkd3d_bindless_state *bindless_state)
{
    return bindless_state->flags & VKD3D_BINDLESS_CBV_AS_SSBO ?
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}
static uint32_t vkd3d_bindless_state_find_set_info_index_fast(struct d3d12_device *device,
        enum vkd3d_bindless_state_info_indices split_type, uint32_t fallback)
{
    (void)fallback;
    if (device->bindless_state.flags & VKD3D_BINDLESS_MUTABLE_TYPE_SPLIT_RAW_TYPED)
        return split_type;
    if (device->bindless_state.flags & VKD3D_BINDLESS_MUTABLE_TYPE)
        return VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SINGLE;
    return 0;
}

#define MAX_OVERRIDE 32
static struct {
    struct vkd3d_unique_resource res;
    struct kk_buffer buf;
} overrides[MAX_OVERRIDE];
static unsigned override_count;
static VKD3D_THREAD_LOCAL struct {
    struct vkd3d_unique_resource res;
    struct kk_buffer buf;
} fallback_resource;

static const struct vkd3d_unique_resource *vkd3d_va_map_deref(struct vkd3d_va_map *va_map,
        VkDeviceAddress va)
{
    unsigned i;
    (void)va_map;
    for (i = 0; i < override_count; i++)
    {
        if (va >= overrides[i].res.va && va < overrides[i].res.va + overrides[i].res.size)
            return &overrides[i].res;
    }
    fallback_resource.res.va = va;
    fallback_resource.res.size = 1ull << 32;
    fallback_resource.res.vk_buffer = kk_buffer_to_handle(&fallback_resource.buf);
    fallback_resource.buf.vk.size = 1ull << 32;
    fallback_resource.buf.vk.device_address = va;
    return &fallback_resource.res;
}

static unsigned null_writes;
static void d3d12_descriptor_heap_write_null_descriptor_template(vkd3d_cpu_descriptor_va_t desc_va,
        VkDescriptorType vk_descriptor_type)
{
    (void)desc_va; (void)vk_descriptor_type;
    null_writes++;
}

struct vkd3d_squark_buffer_descriptor {
    uint64_t base_addr;
    uint32_t size;
    uint32_t zero;
};
#include "cbv-functions.h"

static struct d3d12_device device;
static unsigned long long updates;
static unsigned last_writes;
static bool count_updates = true;

static void update_sets(VkDevice dev, uint32_t write_count, const VkWriteDescriptorSet *writes,
        uint32_t copy_count, const VkCopyDescriptorSet *copies)
{
    if (count_updates)
        updates++;
    last_writes = write_count;
    kk_UpdateDescriptorSets(dev, write_count, writes, copy_count, copies);
}

static void add_override(VkDeviceAddress base, uint64_t size)
{
    CHECK(override_count < MAX_OVERRIDE);
    memset(&overrides[override_count], 0, sizeof(overrides[override_count]));
    overrides[override_count].res.va = base;
    overrides[override_count].res.size = size;
    overrides[override_count].buf.vk.size = size;
    overrides[override_count].buf.vk.device_address = base;
    overrides[override_count].res.vk_buffer = kk_buffer_to_handle(&overrides[override_count].buf);
    override_count++;
}
static void clear_overrides(void) { override_count = 0; }

enum { PREFIX = 64, SLOTS = 512 };
static struct kk_descriptor_set_layout *layouts[2];

static struct kk_descriptor_set_layout *make_layout(uint8_t stride)
{
    struct kk_descriptor_set_layout *layout = calloc(1, sizeof(*layout) + 3 * sizeof(layout->binding[0]));
    CHECK(layout);
    layout->binding_count = 3;
    layout->binding[2].offset = PREFIX;
    layout->binding[2].stride = stride;
    layout->binding[2].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    layout->host_copyable = true;
    return layout;
}

struct fixture {
    uint8_t *bytes[2];
    struct vkd3d_descriptor_metadata_types types[SLOTS];
    struct vkd3d_descriptor_metadata_view views[SLOTS];
    struct kk_descriptor_set sets[2];
    struct d3d12_descriptor_heap heap;
};

static void fixture_init(struct fixture *f, bool split, uint8_t fill)
{
    const unsigned sizes[2] = {PREFIX + 64 * SLOTS, PREFIX + 16 * SLOTS};
    unsigned i;
    memset(f, 0, sizeof(*f));
    f->heap.device = &device;
    for (i = 0; i < 2; i++)
    {
        if (!split && i == 1)
            continue;
        f->bytes[i] = malloc(sizes[i]);
        CHECK(f->bytes[i]);
        memset(f->bytes[i], fill, sizes[i]);
        f->sets[i].layout = layouts[i];
        f->sets[i].mapped_ptr = f->bytes[i];
        f->sets[i].size = sizes[i];
        f->heap.sets[i].vk_descriptor_set = kk_descriptor_set_to_handle(&f->sets[i]);
        f->heap.sets[i].stride = layouts[i]->binding[2].stride;
        f->heap.sets[i].mapped_set = f->bytes[i] + layouts[i]->binding[2].offset;
    }
}
static void fixture_fini(struct fixture *f)
{
    free(f->bytes[0]);
    free(f->bytes[1]);
}
static struct d3d12_desc_split at(struct fixture *f, unsigned slot)
{
    return (struct d3d12_desc_split){&f->heap, slot, &f->types[slot], &f->views[slot]};
}
static void create_cbv(struct fixture *f, unsigned slot, VkDeviceAddress address, uint32_t size)
{
    D3D12_CONSTANT_BUFFER_VIEW_DESC desc = {address, size};
    struct d3d12_desc_split va = at(f, slot);
    d3d12_desc_create_cbv(va, &device, &desc);
}
static void reset_counters(void)
{
    CREATE_CBV = CBV_DIRECT = 0;
    updates = 0;
    last_writes = null_writes = 0;
    census = true;
    count_updates = true;
}

static void setup_device(bool split)
{
    memset(&device, 0, sizeof(device));
    device.vk_procs.vkUpdateDescriptorSets = update_sets;
    device.bindless_state.flags = VKD3D_BINDLESS_MUTABLE_TYPE | VKD3D_BINDLESS_RAW_SSBO;
    if (split)
    {
        device.bindless_state.flags |= VKD3D_BINDLESS_MUTABLE_TYPE_SPLIT_RAW_TYPED;
        device.bindless_state.set_info[VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SPLIT_TYPED] =
                (struct vkd3d_bindless_set_info){.set_index = 0, .binding_index = 2};
        device.bindless_state.set_info[VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SPLIT_RAW] =
                (struct vkd3d_bindless_set_info){.set_index = 1, .binding_index = 2};
    }
    else
        device.bindless_state.set_info[VKD3D_BINDLESS_STATE_INFO_INDEX_MUTABLE_SINGLE] =
                (struct vkd3d_bindless_set_info){.set_index = 0, .binding_index = 2};
}

static void check_same_payload(const struct fixture *ref, const struct fixture *fast,
        bool split, const char *where)
{
    unsigned slot;
    for (slot = 0; slot < SLOTS; slot++)
    {
        if (split)
        {
            const uint8_t *a = ref->bytes[1] + PREFIX + slot * 16;
            const uint8_t *b = fast->bytes[1] + PREFIX + slot * 16;
            if (memcmp(a, b, 16))
            {
                fprintf(stderr, "%s raw slot %u\n", where, slot);
                abort();
            }
            /* The typed sibling is a null UNIFORM_TEXEL_BUFFER (32 bytes); the
             * upper half of its 64-byte slot is padding. */
            if (memcmp(ref->bytes[0] + PREFIX + slot * 64, fast->bytes[0] + PREFIX + slot * 64, 32))
            {
                fprintf(stderr, "%s typed slot %u\n", where, slot);
                abort();
            }
        }
        else if (memcmp(ref->bytes[0] + PREFIX + slot * 64, fast->bytes[0] + PREFIX + slot * 64, 16))
        {
            fprintf(stderr, "%s single slot %u\n", where, slot);
            abort();
        }
    }
    CHECK(!memcmp(ref->types, fast->types, sizeof(ref->types)));
    CHECK(!memcmp(ref->views, fast->views, sizeof(ref->views)));
}

static void basic_paths(void)
{
    struct fixture ref, fast;
    struct vkd3d_descriptor_metadata_types types;
    struct vkd3d_descriptor_metadata_view view;
    setup_device(true);
    fixture_init(&ref, true, 0x5a);
    fixture_init(&fast, true, 0x5a);
    reset_counters();
    clear_overrides();
    device.squark_create_cbv = false;
    create_cbv(&ref, 1, 0x100000, 256);
    create_cbv(&ref, 2, 0x100000, 256);
    create_cbv(&ref, 3, 0x100000, 256);
    CHECK(updates == 3 && last_writes == 2 && CBV_DIRECT == 0);
    types = ref.types[1];
    view = ref.views[1];
    CHECK(types.set_info_mask == ((1u << 2) | (1u << 1)));
    CHECK(types.single_binding.set == 1 && types.single_binding.binding == 2);
    CHECK(view.info.buffer.va == 0x100000 && view.info.buffer.range == 256);
    CHECK(view.info.buffer.flags == (VKD3D_DESCRIPTOR_FLAG_BUFFER_VA_RANGE | VKD3D_DESCRIPTOR_FLAG_NON_NULL));
    {
        const uint8_t *raw = ref.bytes[1] + PREFIX + 16;
        uint64_t addr; uint32_t size, zero;
        memcpy(&addr, raw, 8); memcpy(&size, raw + 8, 4); memcpy(&zero, raw + 12, 4);
        CHECK(addr == 0x100000 && size == 256 && zero == 0);
    }
    {
        const uint8_t *typed = ref.bytes[0] + PREFIX + 64;
        unsigned i;
        for (i = 0; i < 32; i++) CHECK(typed[i] == 0);
    }

    device.squark_create_cbv = true;
    reset_counters();
    create_cbv(&fast, 1, 0x100000, 256);
    create_cbv(&fast, 2, 0x100000, 256);
    create_cbv(&fast, 3, 0x100000, 256);
    CHECK(updates == 0 && CBV_DIRECT == 3 && CREATE_CBV == 3);
    CHECK(!memcmp(&types, &fast.types[1], sizeof(types)));
    CHECK(!memcmp(&view, &fast.views[1], sizeof(view)));
    check_same_payload(&ref, &fast, true, "basic");

    /* Null pointers, zero addresses and misaligned sizes keep the old paths. */
    reset_counters();
    d3d12_desc_create_cbv(at(&fast, 4), &device, NULL);
    CHECK(CREATE_CBV == 1 && updates == 0 && null_writes == 0 && CBV_DIRECT == 0);
    {
        D3D12_CONSTANT_BUFFER_VIEW_DESC bad = {0x100000, 255};
        d3d12_desc_create_cbv(at(&fast, 4), &device, &bad);
        CHECK(updates == 0 && null_writes == 0 && CBV_DIRECT == 0);
        bad.BufferLocation = 0;
        bad.SizeInBytes = 256;
        d3d12_desc_create_cbv(at(&fast, 4), &device, &bad);
        CHECK(updates == 0 && null_writes == 1 && CBV_DIRECT == 0);
    }

    /* Independent heaps receive the same bytes. */
    {
        struct fixture other;
        fixture_init(&other, true, 0x33);
        reset_counters();
        create_cbv(&other, 5, 0x100000, 256);
        CHECK(updates == 0 && CBV_DIRECT == 1);
        CHECK(!memcmp(other.bytes[1] + PREFIX + 5 * 16, ref.bytes[1] + PREFIX + 16, 16));
        CHECK(!memcmp(other.bytes[0] + PREFIX + 5 * 64, ref.bytes[0] + PREFIX + 64, 32));
        fixture_fini(&other);
    }

    /* Missing host mapping on either set falls back to vkUpdateDescriptorSets. */
    {
        unsigned missing;
        for (missing = 0; missing < 2; missing++)
        {
            struct fixture r, f;
            fixture_init(&r, true, 0x77);
            fixture_init(&f, true, 0x77);
            reset_counters();
            device.squark_create_cbv = false;
            create_cbv(&r, 0, 0x200000, 512);
            create_cbv(&r, 1, 0x200000, 512);
            create_cbv(&r, 2, 0x200000, 512);
            reset_counters();
            device.squark_create_cbv = true;
            f.heap.sets[missing].mapped_set = NULL;
            create_cbv(&f, 0, 0x200000, 512);
            CHECK(updates == 1 && CBV_DIRECT == 0 && last_writes == 2);
            f.heap.sets[missing].mapped_set = f.bytes[missing] + PREFIX;
            create_cbv(&f, 1, 0x200000, 512);
            create_cbv(&f, 2, 0x200000, 512);
            CHECK(updates == 1 && CBV_DIRECT == 2);
            check_same_payload(&r, &f, true, "missing map");
            fixture_fini(&r); fixture_fini(&f);
        }
    }
    fixture_fini(&ref); fixture_fini(&fast);
}

static void reuse_and_clamp(void)
{
    struct fixture f;
    uint8_t *raw;
    uint64_t addr; uint32_t size, zero;
    setup_device(true);
    fixture_init(&f, true, 0x44);
    reset_counters(); clear_overrides();
    device.squark_create_cbv = true;
    add_override(0x100000, 0x400);
    create_cbv(&f, 0, 0x100100, 0x400);
    CHECK(updates == 0 && CBV_DIRECT == 1);
    raw = f.bytes[1] + PREFIX;
    memcpy(&addr, raw, 8); memcpy(&size, raw + 8, 4); memcpy(&zero, raw + 12, 4);
    CHECK(addr == 0x100100 && size == 0x300 && zero == 0);
    CHECK(f.views[0].info.buffer.range == 0x400);
    /* Same address and requested size with a new resource: clamped size changes. */
    clear_overrides();
    add_override(0x100000, 0x1000);
    create_cbv(&f, 1, 0x100100, 0x400);
    CHECK(updates == 0 && CBV_DIRECT == 2);
    raw = f.bytes[1] + PREFIX + 16;
    memcpy(&addr, raw, 8); memcpy(&size, raw + 8, 4); memcpy(&zero, raw + 12, 4);
    CHECK(addr == 0x100100 && size == 0x400 && zero == 0);
    /* Same content again with another resource object. */
    clear_overrides();
    add_override(0x100000, 0x1000);
    create_cbv(&f, 2, 0x100100, 0x400);
    CHECK(updates == 0 && CBV_DIRECT == 3);
    CHECK(!memcmp(f.bytes[1] + PREFIX + 16, f.bytes[1] + PREFIX + 32, 16));
    clear_overrides();
    fixture_fini(&f);
}

static void single_set_mode(void)
{
    struct fixture ref, fast;
    setup_device(false);
    fixture_init(&ref, false, 0x66);
    fixture_init(&fast, false, 0x66);
    reset_counters(); clear_overrides();
    device.squark_create_cbv = false;
    create_cbv(&ref, 1, 0x400000, 256);
    create_cbv(&ref, 2, 0x400000, 256);
    CHECK(updates == 2 && last_writes == 1 && CBV_DIRECT == 0);
    device.squark_create_cbv = true;
    reset_counters();
    create_cbv(&fast, 1, 0x400000, 256);
    create_cbv(&fast, 2, 0x400000, 256);
    CHECK(updates == 0 && CBV_DIRECT == 2);
    CHECK(fast.views[1].info.buffer.flags ==
            (VKD3D_DESCRIPTOR_FLAG_BUFFER_VA_RANGE | VKD3D_DESCRIPTOR_FLAG_NON_NULL |
             VKD3D_DESCRIPTOR_FLAG_SINGLE_DESCRIPTOR));
    check_same_payload(&ref, &fast, false, "single");
    fixture_fini(&ref); fixture_fini(&fast);
}

/* Captured CBV calls. */
struct call { uint32_t addr, size; };
static struct call *capture_calls;
static size_t capture_count, capture_capacity;

static size_t read_calls(void)
{
    char line[256];
    capture_count = 0;
    while (fgets(line, sizeof(line), stdin))
    {
        unsigned long long address;
        unsigned size;
        if (sscanf(line, "%llx %u", &address, &size) != 2)
            continue;
        if (capture_count == capture_capacity)
        {
            capture_capacity = capture_capacity ? capture_capacity * 2 : 32768;
            capture_calls = realloc(capture_calls, capture_capacity * sizeof(*capture_calls));
            CHECK(capture_calls);
        }
        capture_calls[capture_count++] = (struct call){(uint32_t)address, size};
    }
    return capture_count;
}

static void capture_check(unsigned expected_total)
{
    struct fixture ref, fast;
    size_t i, total = read_calls();
    CHECK(total == expected_total);
    setup_device(true);
    fixture_init(&ref, true, 0xcc);
    fixture_init(&fast, true, 0xcc);
    reset_counters(); clear_overrides();
    device.squark_create_cbv = false;
    for (i = 0; i < total; i++)
        create_cbv(&ref, (unsigned)(i % SLOTS), capture_calls[i].addr, capture_calls[i].size);
    CHECK(updates == total && CBV_DIRECT == 0);
    reset_counters();
    device.squark_create_cbv = true;
    for (i = 0; i < total; i++)
        create_cbv(&fast, (unsigned)(i % SLOTS), capture_calls[i].addr, capture_calls[i].size);
    CHECK(updates == 0 && CBV_DIRECT == total);
    check_same_payload(&ref, &fast, true, "capture");
    printf("PASS capture %zu calls, %zu direct writes, %llu updates\n",
            total, (size_t)CBV_DIRECT, updates);
    fixture_fini(&ref); fixture_fini(&fast);
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void capture_bench(unsigned expected_total)
{
    struct fixture f;
    size_t i, total = read_calls();
    unsigned round;
    enum { ROUNDS = 25 };
    double ns[2][ROUNDS];
    unsigned wins = 0;
    CHECK(total == expected_total);
    setup_device(true);
    fixture_init(&f, true, 0);
    reset_counters(); clear_overrides();
    census = false;
    count_updates = false;
    for (i = 0; i < total; i++)
    {
        create_cbv(&f, (unsigned)(i % SLOTS), capture_calls[i].addr, capture_calls[i].size);
    }
    for (round = 0; round < ROUNDS; round++)
    {
        unsigned j;
        for (j = 0; j < 2; j++)
        {
            unsigned mode = j ^ (round & 1);
            uint64_t start, end;
            device.squark_create_cbv = mode == 1;
            start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            for (i = 0; i < total; i++)
                create_cbv(&f, (unsigned)(i % SLOTS), capture_calls[i].addr, capture_calls[i].size);
            end = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            ns[mode][round] = (double)(end - start) / total;
        }
        printf("CPU ns/call %u off %.3f on %.3f\n", round, ns[0][round], ns[1][round]);
    }
    for (round = 0; round < ROUNDS; round++)
        if (ns[1][round] < ns[0][round])
            wins++;
    qsort(ns[0], ROUNDS, sizeof(double), cmp_double);
    qsort(ns[1], ROUNDS, sizeof(double), cmp_double);
    printf("Median CPU ns/call off %.3f on %.3f, wins %u/%u\n",
            ns[0][ROUNDS / 2], ns[1][ROUNDS / 2], wins, ROUNDS);
    if (ns[1][ROUNDS / 2] >= ns[0][ROUNDS / 2] || wins <= ROUNDS / 2)
        exit(1);
    fixture_fini(&f);
}

int main(int argc, char **argv)
{
    layouts[0] = make_layout(64);
    layouts[1] = make_layout(16);
    if (argc == 1)
    {
        basic_paths();
        reuse_and_clamp();
        single_set_mode();
        printf("PASS guards, reuse/clamp, missing mapping and single-set paths\n");
    }
    else if (argc == 3 && !strcmp(argv[1], "capture"))
        capture_check((unsigned)strtoul(argv[2], NULL, 10));
    else if (argc == 3 && !strcmp(argv[1], "bench"))
        capture_bench((unsigned)strtoul(argv[2], NULL, 10));
    else
        return 2;
    free(capture_calls);
    free(layouts[0]); free(layouts[1]);
    return 0;
}

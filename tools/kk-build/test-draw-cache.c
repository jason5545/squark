/* Compile the driver's actual draw allocator and release path. The normal
 * test substitutes host storage, the optional benchmark uses the real Metal
 * bridge and residency set without submitting any GPU commands. */
#include "kk_cmd_buffer.h"
#include "kk_buffer.h"
#include "kk_cmd_pool.h"
#include "kk_physical_device.h"
#include "kosmickrisp/bridge/mtl_bridge.h"
#include "util/u_memory.h"
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%d: %s\n", __LINE__, #x);                                             \
            abort();                                                                               \
        }                                                                                          \
    } while (0)
static struct kk_device dev;
static atomic_int adds, removes, live;
static _Thread_local int fails;
static _Thread_local uint64_t wait_ns;
static uint64_t wall(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW); }
static uint64_t cpu(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
VkResult __vk_errorf(const void *o, VkResult error, const char *file, int line, const char *format,
                     ...) {
    return error;
}
VkResult kk_cmd_pool_alloc_bo(struct kk_cmd_pool *pool, struct kk_cmd_bo **out) {
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
#ifdef REAL_METAL
static int fail_heap, fail_map, tries;
static mtl_heap *test_heap(mtl_device *d, uint64_t n, enum mtl_resource_options opts, bool sparse) {
    ++tries;
    if (fail_heap) {
        --fail_heap;
        return NULL;
    }
    return mtl_new_heap(d, n, opts, sparse);
}
static mtl_buffer *test_map(mtl_heap *heap, uint64_t n, uint64_t offset) {
    if (fail_map) {
        --fail_map;
        return NULL;
    }
    return mtl_new_buffer_with_length(heap, n, offset);
}
#define mtl_new_heap test_heap
#define mtl_new_buffer_with_length test_map
#include "kk_bo.c"
#undef mtl_new_heap
#undef mtl_new_buffer_with_length
static void measured_lock(simple_mtx_t *m) {
    uint64_t begin = wall();
    simple_mtx_lock(m);
    wait_ns += wall() - begin;
}
#define simple_mtx_lock measured_lock
#include "residency.inc"
#undef simple_mtx_lock
#else
void kk_device_make_resources_resident(struct kk_device *d) {
    simple_mtx_lock(&d->residency_set.mutex);
    simple_mtx_unlock(&d->residency_set.mutex);
}
#endif
static VkResult new_bo(struct kk_device *d, struct vk_object_base *o, uint64_t n, uint64_t a,
                       struct kk_bo **out) {
    if (fails) {
        --fails;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
#ifdef REAL_METAL
    VkResult result = kk_alloc_bo(d, o, n, a, out);
    if (result != VK_SUCCESS)
        return result;
#else
    struct kk_bo *bo = calloc(1, sizeof(*bo));
    CHECK(bo);
    bo->size_B = align64(n, 256);
#ifdef BENCH
    /* Only metadata is touched in timing runs. */
    bo->gpu = (uintptr_t)bo;
#else
    CHECK(!posix_memalign(&bo->cpu, 256, bo->size_B));
    bo->gpu = (uintptr_t)bo->cpu;
#endif
    simple_mtx_lock(&d->residency_set.mutex);
    simple_mtx_unlock(&d->residency_set.mutex);
    *out = bo;
#endif
    ++adds;
    ++live;
    return VK_SUCCESS;
}
static void drop_bo(struct kk_device *d, struct kk_bo *bo) {
    ++removes;
    CHECK(--live >= 0);
#ifdef REAL_METAL
    kk_destroy_bo(d, bo);
#else
    uint64_t start = wall();
    simple_mtx_lock(&d->residency_set.mutex);
    wait_ns += wall() - start;
    simple_mtx_unlock(&d->residency_set.mutex);
    free(bo->cpu);
    free(bo);
#endif
}
#define kk_alloc_bo new_bo
#define kk_destroy_bo drop_bo
#include "draw.inc"
#undef kk_alloc_bo
#undef kk_destroy_bo

enum { MAX_CMDS = 64, MAX_REQUESTS = 4096, MAX_FRAMES = 128 };
struct requests {
    unsigned n;
    uint32_t *bytes;
};
struct frame {
    unsigned n;
    struct requests list[MAX_CMDS];
};
static struct frame frames[MAX_FRAMES];
static unsigned nframes;
static void load(FILE *fp) {
    char *s = NULL;
    size_t cap = 0;
    while (getline(&s, &cap, fp) >= 0) {
        CHECK(nframes < MAX_FRAMES);
        struct frame *f = frames + nframes;
        if (s[0] == '\n') {
            if (f->n)
                ++nframes;
            continue;
        }
        CHECK(f->n < MAX_CMDS);
        struct requests *r = &f->list[f->n++];
        r->bytes = calloc(MAX_REQUESTS, sizeof(uint32_t));
        CHECK(r->bytes);
        for (char *p = s, *end;; p = end) {
            unsigned long n = strtoul(p, &end, 10);
            if (end == p)
                break;
            CHECK(n > KK_CMD_BO_SIZE && n <= UINT32_MAX && r->n < MAX_REQUESTS);
            r->bytes[r->n++] = n;
        }
        CHECK(r->n);
    }
    if (nframes < MAX_FRAMES && frames[nframes].n)
        ++nframes;
    CHECK(nframes > 0);
    free(s);
    fclose(fp);
}
static void begin(struct kk_cmd_buffer *cmd) {
    cmd->vk.base.device = &dev.vk;
    cmd->vk.record_result = VK_SUCCESS;
    cmd->large_bos = UTIL_DYNARRAY_INIT;
}
static void end(struct kk_cmd_buffer *cmd) {
    release_all(&dev, cmd);
    CHECK(!cmd->draw_blocks && !cmd->draw_count && !cmd->draw_offset && !cmd->large_bos.size);
    util_dynarray_fini(&cmd->large_bos);
}
#ifndef BENCH
static uint64_t exercise(struct kk_cmd_buffer *cmd, struct requests *r, uint32_t seed) {
    uint64_t addr[MAX_REQUESTS], hash = 0;
    for (unsigned i = 0; i < r->n; i++) {
        unsigned n = r->bytes[i];
        addr[i] = kk_draw_alloc(cmd, n);
        CHECK(addr[i] && !(addr[i] & 255));
        uint8_t *p = (uint8_t *)(uintptr_t)addr[i];
        memset(p, (uint8_t)(seed + i), n);
    }
    /* Check all outputs after the last write, not just the newest slice. */
    for (unsigned i = 0; i < r->n; i++) {
        const uint8_t *p = (uint8_t *)(uintptr_t)addr[i];
        for (unsigned j = 0; j < r->bytes[i]; ++j) {
            CHECK(p[j] == (uint8_t)(seed + i));
            hash += p[j];
        }
    }
    return hash;
}
static void *worker(void *arg) {
    struct kk_cmd_buffer cmd = {0};
    uint32_t sizes[] = {131073, 200012, 516116, 442368, 516116, 400000, 1048576};
    struct requests r = {ARRAY_SIZE(sizes), sizes};
    for (unsigned i = 0; i < 60; i++) {
        begin(&cmd);
        exercise(&cmd, &r, (uintptr_t)arg + i);
        end(&cmd);
        if (i % 7 == 0)
            kk_draw_cache_trim(&dev);
        simple_mtx_lock(&dev.draw_cache.mutex);
        CHECK(dev.draw_cache.free_B <= dev.draw_cache.limit_B);
        simple_mtx_unlock(&dev.draw_cache.mutex);
    }
    return NULL;
}
static void edge(void) {
    struct kk_cmd_buffer a = {0}, b = {0};
    begin(&a);
    begin(&b);
    dev.draw_cache.limit_B = KK_DRAW_BLOCK_B;
    CHECK(!kk_draw_alloc(&a, KK_CMD_BO_SIZE)); /* small-pool stub */
    CHECK(a.vk.record_result == VK_ERROR_OUT_OF_DEVICE_MEMORY);
    a.vk.record_result = VK_SUCCESS;
    fails = 1;
    CHECK(kk_draw_alloc(&a, 200000) && !a.draw_blocks && !fails);
    CHECK(kk_draw_alloc(&a, KK_DRAW_BLOCK_B / 2 + 1) && !a.draw_blocks);
    fails = 2;
    CHECK(!kk_draw_alloc(&a, 200000) && !a.draw_blocks && !fails);
    CHECK(a.vk.record_result == VK_ERROR_OUT_OF_DEVICE_MEMORY);
    end(&a);
    begin(&a);
    uint64_t first = kk_draw_alloc(&a, KK_DRAW_BLOCK_B / 2);
    CHECK(kk_draw_alloc(&a, KK_DRAW_BLOCK_B / 2) == first + KK_DRAW_BLOCK_B / 2);
    CHECK(kk_draw_alloc(&a, 131073) != first);
    uint64_t held = kk_draw_alloc(&b, 200000);
    CHECK(held && held != first);
    memset((void *)(uintptr_t)held, 0x73, 200000);
    end(&a);
    CHECK(dev.draw_cache.free_B == KK_DRAW_BLOCK_B && live == 2);
    begin(&a);
    int before = adds;
    CHECK(kk_draw_alloc(&a, 300000) != held && adds == before);
    end(&a);
    kk_draw_cache_trim(&dev);
    CHECK(live == 1);
    for (unsigned i = 0; i < 200000; i++)
        CHECK(((uint8_t *)(uintptr_t)held)[i] == 0x73);
    end(&b);
    kk_draw_cache_trim(&dev);
    CHECK(!dev.draw_cache.active_blocks);
    begin(&a);
    for (int i = 0; i < 7; i++)
        CHECK(kk_draw_alloc(&a, KK_DRAW_BLOCK_B / 2));
    CHECK(a.draw_count == 3 && util_dynarray_num_elements(&a.large_bos, struct kk_bo *) == 1);
    end(&a);
    kk_draw_cache_trim(&dev);
    CHECK(!dev.draw_cache.active_blocks);
    CHECK(live == 0);
}
#endif
static atomic_bool done;
static void *queue(void *arg) {
    uint64_t t = cpu();
    while (!atomic_load(&done)) {
        kk_device_make_resources_resident(&dev);
        usleep(150);
    }
    return (void *)(uintptr_t)(cpu() - t);
}
static void test(int enabled) {
    struct kk_cmd_buffer *cmd = calloc(MAX_CMDS, sizeof(*cmd));
    CHECK(cmd);
    dev.draw_cache.limit_B = enabled ? (1024ull << 20) : 0;
    uint64_t record = 0, release = 0, elapsed = 0, locks = 0, commit = 0, hash = 0;
    unsigned n = 0;
#ifdef BENCH
    const int rounds = 3;
#else
    const int rounds = 1;
#endif
    for (int cycle = 0; cycle < rounds; ++cycle) {
        for (int j = 0; j < nframes; j++) {
            const struct frame *f = frames + j;
            if (cycle == 1 && !j)
                adds = removes = 0;
            uint64_t start = cpu();
            for (unsigned k = 0; k < f->n; k++) {
                begin(cmd + k);
                struct requests r = f->list[k];
#ifdef BENCH
                for (unsigned i = 0; i < r.n; i++)
                    CHECK(kk_draw_alloc(cmd + k, r.bytes[i]));
#else
                hash += exercise(cmd + k, &r, 3 * k + j);
#endif
                CHECK(cmd[k].vk.record_result == VK_SUCCESS);
            }
            uint64_t cost = cpu() - start;
            start = cpu();
            kk_device_make_resources_resident(&dev);
            uint64_t submit = cpu() - start;
            pthread_t q;
            done = false;
            CHECK(!pthread_create(&q, NULL, queue, NULL));
            wait_ns = 0;
            uint64_t t = wall();
            start = cpu();
            for (unsigned k = 0; k < f->n; k++)
                end(cmd + k);
            uint64_t freed = cpu() - start;
            t = wall() - t;
            uint64_t remove_lock_ns = wait_ns;
            done = true;
            void *qt;
            CHECK(!pthread_join(q, &qt));
            start = cpu();
            kk_device_make_resources_resident(&dev);
            submit += cpu() - start + (uintptr_t)qt;
            if (cycle) {
                record += cost;
                release += freed;
                elapsed += t;
                locks += remove_lock_ns;
                commit += submit;
                ++n;
            }
        }
    }
#ifdef BENCH
    double d = 1000.0 * n;
    printf("run %d %.3f %.3f %.3f %.3f %.3f %.2f %.2f\n", enabled, record / d, release / d,
           elapsed / d, commit / d, locks / d, (double)adds / n, (double)removes / n);
#else
    static uint64_t expected;
    if (!enabled)
        expected = hash;
    CHECK(expected && hash == expected);
    printf("check %d frames %u sum %llu\n", enabled, nframes, (unsigned long long)hash);
#endif
    kk_draw_cache_trim(&dev);
    kk_device_make_resources_resident(&dev);
    CHECK(!live && !dev.draw_cache.active_blocks);
#ifdef REAL_METAL
    uint64_t bytes, count;
    mtl_residency_set_get_usage(dev.residency_set.handle, &bytes, &count);
    CHECK(!count);
#endif
    free(cmd);
}
#ifdef REAL_METAL
/* Interleaved allocation trace. Zero size returns an entire recording.
 * Reflect the initial reconstruction and outstanding buffers at exit too. */
static void pressure(void) {
    for (int mode = 0; mode < 4; mode++) {
        dev.draw_cache.limit_B = KK_DRAW_BLOCK_B;
        struct kk_cmd_buffer a = {0};
        begin(&a);
        CHECK(kk_draw_alloc(&a, 200000));
        kk_device_make_resources_resident(&dev);
        end(&a);
        CHECK(dev.draw_cache.free_B == KK_DRAW_BLOCK_B);
        fail_heap = mode == 0 ? 1 : mode == 2 ? 2 : 0;
        fail_map = mode == 1 ? 1 : mode == 3 ? 2 : 0;
        tries = 0;
        struct kk_bo *other = NULL;
        VkResult res = new_bo(&dev, &dev.vk.base, 8192, 256, &other);
        CHECK(tries == 2 && !dev.draw_cache.free_B);
        CHECK(res == (mode < 2 ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY));
        if (other)
            drop_bo(&dev, other);
        kk_device_make_resources_resident(&dev);
        CHECK(!live);
    }
    puts("PASS Metal heap/map pressure, one retry and persistent failure");
}
static void replay(const char *path, uint64_t cap) {
    enum { COUNT = 512 };
    struct kk_cmd_buffer *cmd = calloc(COUNT, sizeof(*cmd));
    bool busy[COUNT] = {0};
    unsigned id, n, index = 0;
    int mode = -1;
    uint64_t peak = 0, idle = 0;
    dev.draw_cache.limit_B = cap;
    adds = removes = 0;
    FILE *fp = fopen(path, "r");
    CHECK(fp && cmd);
    for (;;) {
        bool last = fscanf(fp, "%u %u", &id, &n) != 2;
        if (last || mode != (n != 0)) {
            if (mode != -1) {
                kk_device_make_resources_resident(&dev);
                uint64_t bytes, count;
                mtl_residency_set_get_usage(dev.residency_set.handle, &bytes, &count);
                CHECK(count == live);
                peak = MAX2(peak, bytes);
                idle = MAX2(idle, dev.draw_cache.free_B);
                printf("sequence %llu phase %u new %d remove %d resident %llu idle %llu\n",
                       (unsigned long long)(cap >> 20), index++, adds, removes,
                       (unsigned long long)bytes, (unsigned long long)dev.draw_cache.free_B);
                adds = removes = 0;
            }
            if (last)
                break;
            mode = n != 0;
        }
        CHECK(id < COUNT);
        if (n) {
            if (!busy[id]) {
                begin(cmd + id);
                busy[id] = true;
            }
            CHECK(kk_draw_alloc(cmd + id, n));
        } else {
            CHECK(busy[id]);
            end(cmd + id);
            busy[id] = false;
        }
    }
    for (id = 0; id < COUNT; id++)
        if (busy[id])
            end(cmd + id);
    kk_draw_cache_trim(&dev);
    kk_device_make_resources_resident(&dev);
    CHECK(live == 0);
    printf("cap %llu MiB, peak %.3f MiB, idle high %.3f MiB\n", (unsigned long long)(cap >> 20),
           peak / 1048576., idle / 1048576.);
    free(cmd);
    fclose(fp);
}
#endif
int main(int argc, char **argv) {
    CHECK(argc == 2 || argc == 3);
    FILE *fp = fopen(argv[1], "r");
    CHECK(fp);
    load(fp);
    simple_mtx_init(&dev.residency_set.mutex, mtx_plain);
    simple_mtx_init(&dev.draw_cache.mutex, mtx_plain);
#ifdef REAL_METAL
    dev.mtl_handle = mtl_device_create();
    CHECK(dev.mtl_handle);
    dev.residency_set.handle = mtl_new_residency_set(dev.mtl_handle);
    CHECK(dev.residency_set.handle);
    pressure();
    if (argc == 3) {
        replay(argv[2], 0);
        replay(argv[2], 768ull << 20);
        replay(argv[2], 1024ull << 20);
    }
#endif
#ifdef BENCH
    for (int i = 0; i < 6; i++) {
        test(i & 1);
        test(!(i & 1));
    }
#else
    CHECK(kk_draw_size_fits(UINT32_MAX, 1, 1, 0));
    CHECK(kk_draw_size_fits(UINT32_MAX, UINT32_MAX, 0, 0));
    CHECK(!kk_draw_size_fits(1u << 28, 1, 16, 0));
    CHECK(!kk_draw_size_fits(UINT32_MAX, UINT32_MAX, UINT32_MAX, 20));
    CHECK(!kk_draw_size_fits(UINT32_MAX - 19, 1, 1, 20));
    test(0);
    test(1);
    edge();
    pthread_t th[10];
    done = false;
    dev.draw_cache.limit_B = 4 * KK_DRAW_BLOCK_B;
    for (int i = 0; i < 10; i++)
        CHECK(!pthread_create(th + i, NULL, i < 8 ? worker : queue, (void *)(uintptr_t)(i * 23)));
    for (int i = 0; i < 8; i++)
        CHECK(!pthread_join(th[i], NULL));
    done = true;
    for (int i = 8; i < 10; i++)
        CHECK(!pthread_join(th[i], NULL));
    kk_draw_cache_trim(&dev);
    CHECK(live == 0 && adds == removes && !dev.draw_cache.free_B);
    puts("PASS fallback, OOM, bounds, trim, 8 recorders + 2 committers, all freed");
#endif
#ifdef REAL_METAL
    mtl_release(dev.residency_set.handle);
    mtl_release(dev.mtl_handle);
#endif
    simple_mtx_destroy(&dev.draw_cache.mutex);
    simple_mtx_destroy(&dev.residency_set.mutex);
    for (unsigned j = 0; j < nframes; j++)
        for (unsigned k = 0; k < frames[j].n; k++)
            free(frames[j].list[k].bytes);
}

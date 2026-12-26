/* icaba: JavaScriptCore-like inline caches in a 1 GB JIT pool under FEX.
 * Each site checks a type, calls miss(i) on a mismatch, then loads a field at a
 * displacement and stores it to out[]. miss(i) rewrites the type, the load
 * displacement and the branch target, then returns to the rewritten fast path.
 * T1 writes new small functions into holes of the same 4 KB pages; with
 * ICABA_T1CALL=1 it also executes a new function from a separate scratch area.
 *
 * Steps per cycle: firstA (256 misses), secondA (0), firstB on a new object
 * without rewriting code (256), secondB (0), backA (256), secondA2 (0), rewrite
 * A->B->A without executing then run A (0), write the same bytes again then run
 * A (0), stop rewriting and settle (0052) then run twice; then switch A/B/A
 * once more after settling. Every site and field has a distinct expected value
 * and the miss count is checked exactly.
 *
 * Env: ICABA_CYCLES (1), ICABA_WAIT_MS (1150), ICABA_SPIN (0), ICABA_T1 (1),
 * ICABA_T1CALL (0), HOLD_END (ms to sleep before exit, for FEX_PROFILESTATS).
 * RESULT PASS/FAIL. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_SIZE 4096
#define PAGES 32
#define SITES 256
#define PER_PAGE (SITES / PAGES)
#define SLOT_STRIDE 16
#define HOLE_OFF 0x800
#define TRAMP_OFF 0x400
#define JMP_AT 0x3FB
#define SLOT_COUNT_PER_PAGE ((PAGE_SIZE - HOLE_OFF - 16) / SLOT_STRIDE)
#define SLOT_COUNT (PAGES * SLOT_COUNT_PER_PAGE)

#define TYPE_A 0x1111A001u
#define TYPE_B 0x2222B002u
#define INIT_TYPE 0x5A5A0000u
#define INIT_DISP 0

typedef void (*fn_t)(const void *, uint64_t *);
typedef int (*small_t)(void);

typedef struct { uint32_t type; uint32_t pad; uint64_t vals[SITES]; } Obj;

static uint8_t *pool, *main_base, *scratch_base;
static uint8_t *sites[SITES];
static uint32_t dispA[SITES], dispB[SITES];
static Obj objA, objB;
static uint64_t expectedA[SITES], expectedB[SITES], out[SITES];
static volatile long misses;
static volatile int g_shape;
static volatile uint32_t g_spin;
static uint32_t rng_state = 123456789u;
static volatile LONG64 g_pub;
static volatile LONG g_t1_stop, g_t1_seq, g_t1_count;
static int t1_enabled;
static int g_wait_ms = 1150;
static int g_t1call;

static inline void put32(void *p, uint32_t v) { *(volatile uint32_t *)p = v; }
static inline void put8(void *p, uint8_t v) { *(volatile uint8_t *)p = v; }
static inline void put64(void *p, uint64_t v) { *(volatile uint64_t *)p = v; }

static uint8_t *page_of(int i) { return main_base + (size_t)(i / PER_PAGE) * PAGE_SIZE; }
static uint8_t *fast_of(int i) { return sites[i] + 29; }
static uint8_t *tramp_of(int i) { return page_of(i) + TRAMP_OFF + (size_t)(i % PER_PAGE) * 16; }
static uint8_t *slot_ptr(uint32_t idx) { return main_base + (size_t)(idx / SLOT_COUNT_PER_PAGE) * PAGE_SIZE + HOLE_OFF + (idx % SLOT_COUNT_PER_PAGE) * SLOT_STRIDE; }

static void miss_c(int i)
{
    InterlockedIncrement64((volatile LONG64 *)&misses);
    uint32_t spin = g_spin;
    if (spin) {
        rng_state = rng_state * 1664525u + 1013904223u;
        spin = (rng_state >> 8) % spin;
        for (volatile uint32_t k = 0; k < spin; k++) { }
    }
    const int sh = g_shape;
    uint8_t *s = sites[i];
    put32(s + 2, sh ? TYPE_B : TYPE_A);                         /* type immediate */
    put32(s + 32, sh ? dispB[i] : dispA[i]);                    /* load displacement */
    put32(s + 8, (uint32_t)((int32_t)(tramp_of(i) - (s + 12)))); /* je target */
}

static void reset_unlinked(int i)
{
    put32(sites[i] + 2, INIT_TYPE);
    put32(sites[i] + 32, INIT_DISP);
    put32(sites[i] + 8, 17); /* je fast_of(i) = site + 29, rel from site + 12 */
}

static void set_state(int i, int shape)
{
    uint8_t *s = sites[i];
    put32(s + 2, shape ? TYPE_B : TYPE_A);
    put32(s + 32, shape ? dispB[i] : dispA[i]);
    put32(s + 8, (uint32_t)((int32_t)(tramp_of(i) - (s + 12))));
}

static int failures;
static void check_t1(const char *where)
{
    uint64_t p = (uint64_t)InterlockedCompareExchange64(&g_pub, 0, 0);
    static uint64_t last;
    if (!p || p == last) return;
    last = p;
    int got = ((small_t)p)();
    uint32_t want = *(volatile uint32_t *)(p + 8);
    if ((uint32_t)got != want) {
        if (failures < 12) printf("  FAIL t1 %s got=0x%x want=0x%x\n", where, (unsigned)got, want);
        failures++;
    }
}

static void check_run(const char *label, const Obj *obj, int shape, long expect_misses)
{
    long m0 = misses;
    memset(out, 0xCC, sizeof(out));
    ((fn_t)main_base)(obj, out);
    long dm = misses - m0;
    int local = 0;
    for (int i = 0; i < SITES; i++) {
        uint64_t want = shape ? expectedB[i] : expectedA[i];
        if (out[i] != want) {
            if (local < 4) printf("  FAIL %s out[%d]=%016llx want=%016llx\n", label, i, (unsigned long long)out[i], (unsigned long long)want);
            local++;
            failures++;
        }
    }
    if (dm != expect_misses) {
        printf("  FAIL %s misses=%ld want=%ld\n", label, dm, expect_misses);
        failures++;
    }
    printf("STEP %-14s shape=%c out[0]=%016llx misses=%ld want=%ld errors=%d t1=%ld\n",
           label, shape ? 'B' : 'A', (unsigned long long)out[0], dm, expect_misses, local, (long)g_t1_count);
    check_t1(label);
    for (int k = 0; k < 3; k++) check_t1("after");
}

static void compile_small(int n)
{
    for (int k = 0; k < n; k++) {
        static int idx;
        uint8_t *p = scratch_base + (size_t)(idx % 50000) * 64;
        idx++;
        uint32_t v = 0x30000000u + (uint32_t)idx;
        put8(p, 0xB8);
        put32(p + 1, v);
        put8(p + 5, 0xC3);
        MemoryBarrier();
        int got = ((small_t)p)();
        if (got != (int)v) {
            printf("  FAIL small got=0x%x want=0x%x\n", (unsigned)got, v);
            failures++;
        }
        check_t1("small");
    }
}

static DWORD WINAPI t1_thread(void *arg)
{
    (void)arg;
    while (!g_t1_stop) {
        LONG idx = InterlockedIncrement(&g_t1_seq) - 1;
        if (idx >= SLOT_COUNT) break;
        uint8_t *p = slot_ptr((uint32_t)idx);
        uint32_t val = 0x10000000u + (uint32_t)idx;
        put8(p, 0xB8);
        put32(p + 1, val);
        put8(p + 5, 0xC3);
        put32(p + 8, val);
        MemoryBarrier();
        InterlockedExchange64(&g_pub, (LONG64)p);
        InterlockedIncrement(&g_t1_count);
        if (g_t1call && idx < 50000) {
            uint8_t *q = scratch_base + (size_t)(50000 + idx) * 64;
            uint32_t v = 0x40000000u + (uint32_t)idx;
            put8(q, 0xB8);
            put32(q + 1, v);
            put8(q + 5, 0xC3);
            MemoryBarrier();
            int got = ((small_t)q)();
            if (got != (int)v) {
                if (failures < 12) printf("  FAIL t1call got=0x%x want=0x%x\n", (unsigned)got, v);
                failures++;
            }
        }
        Sleep(1);
    }
    return 0;
}

static void settle_wait(int ms)
{
    uint64_t until = GetTickCount64() + (uint64_t)ms;
    while (GetTickCount64() < until) {
        compile_small(4);
        check_t1("settle");
        Sleep(20);
        if (failures > 20) break;
    }
}

static void cycle(int c)
{
    printf("CYCLE %d\n", c);
    g_shape = 0;
    for (int i = 0; i < SITES; i++) reset_unlinked(i);
    check_run("firstA", &objA, 0, SITES);
    check_run("secondA", &objA, 0, 0);

    /* switch shape by only passing another object: each site misses itself and rewrites the page
     * whose return continuation was translated for A */
    g_shape = 1;
    check_run("firstB", &objB, 1, SITES);
    check_run("secondB", &objB, 1, 0);

    g_shape = 0;
    check_run("backA", &objA, 0, SITES);
    check_run("secondA2", &objA, 0, 0);

    /* rewrite A -> B -> A without executing, then run A */
    for (int i = 0; i < SITES; i++) set_state(i, 1);
    for (int i = 0; i < SITES; i++) set_state(i, 0);
    check_run("ABA_noexec", &objA, 0, 0);

    /* write the same bytes again, then run A */
    for (int i = 0; i < SITES; i++) set_state(i, 0);
    check_run("sameA", &objA, 0, 0);

    settle_wait(g_wait_ms);
    check_run("settledA", &objA, 0, 0);
    check_run("settledA2", &objA, 0, 0);
    g_shape = 1;
    check_run("settledB", &objB, 1, SITES);
    check_run("settledB2", &objB, 1, 0);
    g_shape = 0;
    check_run("settledA3", &objA, 0, SITES);
    check_run("settledA4", &objA, 0, 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *e = getenv("ICABA_SPIN");
    if (e) g_spin = (uint32_t)strtoul(e, NULL, 0);
    const char *t1 = getenv("ICABA_T1");
    t1_enabled = !t1 || t1[0] != '0';
    int cycles = 1;
    if ((e = getenv("ICABA_CYCLES"))) cycles = atoi(e);
    if (cycles < 1) cycles = 1;
    if ((e = getenv("ICABA_WAIT_MS"))) g_wait_ms = atoi(e);
    if ((e = getenv("ICABA_T1CALL"))) g_t1call = atoi(e);

    pool = VirtualAlloc(NULL, 1ULL << 30, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!pool) { printf("no pool\nRESULT FAIL\n"); return 1; }
    main_base = pool + 0x10000;
    scratch_base = main_base + PAGES * PAGE_SIZE;
    const size_t commit = (size_t)(scratch_base - main_base) + 100000 * 64 + 4096;
    if (!VirtualAlloc(main_base, commit, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) { printf("no commit %lu\n", GetLastError()); printf("RESULT FAIL\n"); return 1; }

    for (int i = 0; i < SITES; i++) {
        int sh = (i + 37) % SITES;
        dispA[i] = 8u + 8u * (uint32_t)i;
        dispB[i] = 8u + 8u * (uint32_t)sh;
        expectedA[i] = 0xA100000000000000ULL | (uint64_t)i;
        expectedB[i] = 0xB200000000000000ULL | (uint64_t)i;
        objA.vals[i] = expectedA[i];
    }
    for (int i = 0; i < SITES; i++) objB.vals[(i + 37) % SITES] = expectedB[i];
    objA.type = TYPE_A; objB.type = TYPE_B;

    uint8_t *cur = main_base;
    *cur++ = 0x57; *cur++ = 0x56;
    *cur++ = 0x48; *cur++ = 0x83; *cur++ = 0xEC; *cur++ = 0x28;
    *cur++ = 0x48; *cur++ = 0x89; *cur++ = 0xCF;
    *cur++ = 0x48; *cur++ = 0x89; *cur++ = 0xD6;
    while ((size_t)(cur - main_base) < 16) *cur++ = 0x90;
    int placed = 0;
    for (int pg = 0; pg < PAGES; pg++) {
        uint8_t *page = main_base + (size_t)pg * PAGE_SIZE;
        if (pg > 0) cur = page;
        for (int k = 0; k < PER_PAGE; k++, placed++) {
            int i = placed;
            uint8_t *s = cur;
            sites[i] = s;
            if ((size_t)(cur - page) + 43 > JMP_AT) { printf("layout overflow\n"); return 1; }
            s[0] = 0x81; s[1] = 0x3F; put32(s + 2, INIT_TYPE);
            s[6] = 0x0F; s[7] = 0x84; put32(s + 8, 17);                 /* je fast_of(i) */
            s[12] = 0xB9; put32(s + 13, (uint32_t)i);                    /* mov ecx, i */
            s[17] = 0x48; s[18] = 0xB8; put64(s + 19, (uint64_t)(uintptr_t)&miss_c);
            s[27] = 0xFF; s[28] = 0xD0;                                  /* call rax */
            s[29] = 0x48; s[30] = 0x8B; s[31] = 0x87; put32(s + 32, INIT_DISP);
            s[36] = 0x48; s[37] = 0x89; s[38] = 0x86; put32(s + 39, 8u * (uint32_t)i);
            cur += 43;
        }
        size_t off = (size_t)(cur - page);
        if (pg < PAGES - 1) {
            while (off < JMP_AT) {
                if (off + 9 <= JMP_AT) {
                    static const uint8_t nop9[9] = {0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00};
                    memcpy(page + off, nop9, 9);
                    off += 9;
                } else {
                    page[off++] = 0x90;
                }
            }
            page[off] = 0xE9;
            int32_t rel = (int32_t)((main_base + (size_t)(pg + 1) * PAGE_SIZE) - (page + off + 5));
            memcpy(page + off + 1, &rel, 4);
            cur = page + PAGE_SIZE;
        } else {
            uint8_t ep[8] = {0x48, 0x83, 0xC4, 0x28, 0x5E, 0x5F, 0xC3, 0x90};
            memcpy(page + off, ep, sizeof(ep));
            cur = page + off + sizeof(ep);
        }
    }
    if (placed != SITES) { printf("placed %d\n", placed); return 1; }

    for (int i = 0; i < SITES; i++) {
        uint8_t *t = tramp_of(i);
        t[0] = 0xE9;
        int32_t rel = (int32_t)(fast_of(i) - (t + 5));
        put32(t + 1, (uint32_t)rel);
        for (int k = 5; k < 16; k++) t[k] = 0xCC;
    }
    for (int pg = 0; pg < PAGES; pg++) memset(main_base + (size_t)pg * PAGE_SIZE + HOLE_OFF, 0xCC, PAGE_SIZE - HOLE_OFF);
    FlushInstructionCache(GetCurrentProcess(), main_base, (SIZE_T)(scratch_base - main_base));

    HANDLE th = NULL;
    if (t1_enabled) {
        th = CreateThread(NULL, 0, t1_thread, NULL, 0, NULL);
        if (!th) { printf("t1 thread failed\n"); return 1; }
    }
    printf("pool=%p main=%p slots=%d t1=%d spin=%u cycles=%d\n", pool, main_base, SLOT_COUNT, t1_enabled, (unsigned)g_spin, cycles);
    for (int c = 0; c < cycles; c++) cycle(c + 1);
    g_t1_stop = 1;
    if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); }
    for (int k = 0; k < 10; k++) { check_t1("end"); Sleep(1); }
    printf("SUMMARY failures=%d t1_written=%ld misses=%lld\n", failures, (long)g_t1_count, (long long)misses);
    printf("RESULT %s\n", failures ? "FAIL" : "PASS");
    if ((e = getenv("HOLD_END"))) {
        printf("HOLD\n");
        Sleep((DWORD)atoi(e));
    }
    return failures ? 1 : 0;
}

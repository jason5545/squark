/* coldreplay.exe: time-limited replay of the 12/26 13:25 crash motif for FEX 0052/0053/0047.
 *
 * Each cycle uses a fresh outer and inner page of a 1 GB RWX pool (a JIT pool for FEX) and plays the
 * order of the 13:25 event log:
 *   - inner: I (filler NOPs, then call helper) is cold-compiled as a short unit; its call return Ri
 *     is already a live entry (Ri was called once before), so the unit ends at the call and joins Ri
 *     (0047). I runs once with a parameter; helper and Ri are cold-compiled on the inner page.
 *   - outer: O has a mutable immediate, calls I, and its return point Ro is a live entry (prime_Ro
 *     jumps to Ro, compiling Ro into its unit). O joins Ro. S and C are separately compiled entries
 *     on the same page.
 *   - the driver writes O's immediate and C's immediate: write fault, the outer page is retired.
 *   - re-entry mixes reinstatement and cold compiles: S reinstated, C cold-compiled, prime_Ro/Ro
 *     reinstated, O cold-compiled (joins live Ro again), N (new entry) cold-compiled. O calls I
 *     again with a different parameter on the same I/Ri/helper translation.
 * Expected values depend on both the parameter and the patched immediates. A cycle stops the run at
 * the first wrong result.
 *
 * Env: REPLAY_SECONDS (30), REPLAY_MAX_CYCLES (0 = until the time or pages limit), REPLAY_ONLY_CYCLES,
 * REPLAY_VERBOSE=1, REPLAY_READ6=1 (after the summary read address 6 so Wine 0078 prints FEX's
 * recent events), HOLD_END=<ms> (sleep before exiting, to copy FEX's live stats file). The default sequence of inner NOP counts sweeps the 128-instruction short-unit
 * boundary and the call return that joins a live entry.
 * Prints SUMMARY and RESULT PASS/FAIL. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 4096
#define POOL_SIZE (1ULL << 30)
#define MAX_PAGES 131072
#define HELPER_OFF 0x800

typedef uint64_t (*fn_t)(uint64_t);

struct replay {
    uint8_t *outer, *inner;
    uint8_t *ri, *ro, *prime;
    uint8_t *patch1, *patch2;
};

static uint8_t *pool, *main_base;
static int next_page;
static long long checks, failures;
static int g_cycle, g_fill;

static uint8_t *new_page(void)
{
    if (next_page >= MAX_PAGES) return NULL;
    uint8_t *p = main_base + (size_t)next_page * PAGE;
    next_page++;
    memset(p, 0xCC, PAGE);
    return p;
}

static uint32_t put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); return v; }

static void emit_rel32(uint8_t *p, uint8_t *target, uint8_t opcode)
{
    p[0] = opcode;
    int64_t rel = (int64_t)(target - (p + 5));
    int32_t r = (int32_t)rel;
    memcpy(p + 1, &r, 4);
}

static void gen_cycle(struct replay *r, int fill)
{
    uint8_t *outer = new_page(), *inner = new_page();
    if (!outer || !inner) { printf("out of pages\n"); exit(2); }
    r->outer = outer;
    r->inner = inner;

    /* O at +0: mov rdx,rcx; mov r8d,imm32; add rcx,r8; call I; Ro: add rax,rdx; add rax,r8; ret */
    int o = 0;
    outer[o++] = 0x48; outer[o++] = 0x89; outer[o++] = 0xCA;       /* mov rdx, rcx */
    outer[o++] = 0x41; outer[o++] = 0xB8;                            /* mov r8d, imm32 */
    r->patch1 = outer + o;
    put32(outer + o, 1); o += 4;
    outer[o++] = 0x4C; outer[o++] = 0x01; outer[o++] = 0xC1;       /* add rcx, r8 */
    emit_rel32(outer + o, inner, 0xE8); o += 5;                     /* call I */
    r->ro = outer + o;
    outer[o++] = 0x48; outer[o++] = 0x01; outer[o++] = 0xD0;       /* add rax, rdx */
    outer[o++] = 0x4C; outer[o++] = 0x01; outer[o++] = 0xC0;       /* add rax, r8 */
    outer[o++] = 0xC3;                                               /* ret */

    /* S at +0x100: mov rax,rcx; add rax,0x1234; ret */
    static const uint8_t s[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x34, 0x12, 0x00, 0x00, 0xC3};
    memcpy(outer + 0x100, s, sizeof(s));
    /* C at +0x180: mov rax,rcx; add rax,0x2000 (patched to 0x2001); ret */
    static const uint8_t c[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x00, 0x20, 0x00, 0x00, 0xC3};
    memcpy(outer + 0x180, c, sizeof(c));
    r->patch2 = outer + 0x180 + 5;
    /* N at +0x200: mov rax,rcx; add rax,0x3000; ret */
    static const uint8_t n[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x00, 0x30, 0x00, 0x00, 0xC3};
    memcpy(outer + 0x200, n, sizeof(n));
    /* prime_Ro at +0x280: mov rdx,rcx; jmp Ro */
    {
        uint8_t *p = outer + 0x280;
        p[0] = 0x48; p[1] = 0x89; p[2] = 0xCA;                      /* mov rdx, rcx */
        emit_rel32(p + 3, r->ro, 0xE9);                             /* jmp Ro */
        r->prime = p;
    }

    /* inner I at +0: fill NOPs; add rcx,0x50; call helper; Ri: add rax,7; ret.
     * helper at +0x800: mov rax,rcx; add rax,0x1000; ret. prime_Ri at +0x600: mov eax,0x20; jmp Ri. */
    memset(inner, 0x90, (size_t)fill);
    int io = fill;
    inner[io++] = 0x48; inner[io++] = 0x83; inner[io++] = 0xC1; inner[io++] = 0x50; /* add rcx, 0x50 */
    emit_rel32(inner + io, inner + HELPER_OFF, 0xE8);                    /* call helper */
    io += 5;
    r->ri = inner + io;
    static const uint8_t ri[] = {0x48, 0x83, 0xC0, 0x07, 0xC3};           /* add rax, 7; ret */
    memcpy(r->ri, ri, sizeof(ri));
    static const uint8_t h[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x00, 0x10, 0x00, 0x00, 0xC3}; /* mov rax,rcx; add rax,0x1000; ret */
    memcpy(inner + HELPER_OFF, h, sizeof(h));
    {
        uint8_t *p = inner + 0x600;
        p[0] = 0xB8; uint32_t v = 0x20; memcpy(p + 1, &v, 4);            /* mov eax, 0x20 */
        emit_rel32(p + 5, r->ri, 0xE9);                                  /* jmp Ri */
    }

    FlushInstructionCache(GetCurrentProcess(), outer, PAGE);
    FlushInstructionCache(GetCurrentProcess(), inner, PAGE);
}

static void check(const char *step, uint64_t got, uint64_t want)
{
    checks++;
    if (got != want) {
        if (failures < 12 || failures % 1000 == 0)
            printf("FAIL cycle=%d fill=%d step=%s got=%016llx want=%016llx\n", g_cycle, g_fill,
                   step, (unsigned long long)got, (unsigned long long)want);
        failures++;
    }
}

static void run_cycle(int cycle, int fill, uint64_t p)
{
    struct replay r;
    gen_cycle(&r, fill);
    g_cycle = cycle;
    g_fill = fill;

    fn_t O = (fn_t)r.outer, S = (fn_t)(r.outer + 0x100), C = (fn_t)(r.outer + 0x180);
    fn_t N = (fn_t)(r.outer + 0x200), prime = (fn_t)r.prime;
    fn_t I = (fn_t)r.inner, primeRi = (fn_t)(r.inner + 0x600);

    /* prime Ro and Ri as live entries; then I (cold short unit) joins Ri */
    (void)prime(0x11);
    (void)primeRi(0);
    check("i_pre", I(p ^ 0x77), (p ^ 0x77) + 0x1057);
    /* unchanged and changed entries on the outer page, before the write */
    check("s_pre", S(p + 1), p + 1 + 0x1234);
    check("c_pre", C(p + 2), p + 2 + 0x2000);
    /* O: cold-compiled, call I return Ro is live so O joins Ro; runs I with p */
    check("o_pre", O(p), 2 * p + 0x1059);

    /* rewrite O's immediate and C's immediate: write fault, retire the outer page */
    *(volatile uint32_t *)r.patch1 = 2;
    MemoryBarrier();
    *(volatile uint32_t *)r.patch2 = 0x2001;
    MemoryBarrier();

    /* mixed reinstatement and cold compiles after the page was retired */
    check("s_reinst", S(p + 3), p + 3 + 0x1234);
    check("c_recold", C(p + 4), p + 4 + 0x2001);
    (void)prime(0x22);                                  /* reinstates prime/Ro */
    check("o_post", O(p + 5), 2 * (p + 5) + 0x105B);    /* cold-compiled O joins Ro; I again, new p */
    check("n_cold", N(p + 6), p + 6 + 0x3000);
    check("i_post", I(p + 7), p + 7 + 0x1057);          /* same I translation, another parameter */
    check("o_post2", O(p + 8), 2 * (p + 8) + 0x105B);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    double seconds = 30.0;
    const char *e;
    if ((e = getenv("REPLAY_SECONDS")) && e[0]) seconds = atof(e);
    int max_cycles = 0;
    if ((e = getenv("REPLAY_MAX_CYCLES")) && e[0]) max_cycles = atoi(e);
    if ((e = getenv("REPLAY_ONLY_CYCLES")) && e[0]) max_cycles = atoi(e);
    int verbose = getenv("REPLAY_VERBOSE") && getenv("REPLAY_VERBOSE")[0] == '1';

    static const int fills[] = {0, 8, 24, 64, 96, 118, 120, 122, 123, 124, 125, 126, 127, 128,
                                129, 130, 131, 132, 136, 160, 255};
    const int nfills = (int)(sizeof(fills) / sizeof(fills[0]));

    pool = VirtualAlloc(NULL, POOL_SIZE, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!pool) { printf("no pool\nRESULT FAIL\n"); return 1; }
    main_base = pool + 0x10000;
    if (!VirtualAlloc(main_base, (size_t)MAX_PAGES * PAGE, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
        printf("no commit %lu\nRESULT FAIL\n", GetLastError());
        return 1;
    }

    uint64_t start = GetTickCount64();
    uint64_t until = start + (uint64_t)(seconds * 1000.0);
    int cycle = 0;
    while (GetTickCount64() < until) {
        if (max_cycles && cycle >= max_cycles) break;
        if (next_page + 2 > MAX_PAGES) break;
        int fill = fills[cycle % nfills];
        uint64_t p = 0x100000ULL + (uint64_t)(cycle % 4096) * 0x20ULL;
        run_cycle(cycle, fill, p);
        cycle++;
        if (verbose || (cycle % 2000) == 0)
            printf("cycle=%d fill=%d pages=%d checks=%lld failures=%lld elapsed_ms=%llu\n", cycle, fill,
                   next_page, checks, failures, (unsigned long long)(GetTickCount64() - start));
        if (failures) break;
    }
    uint64_t elapsed = GetTickCount64() - start;
    printf("fills=%d seconds=%.1f\n", nfills, seconds);
    printf("SUMMARY cycles=%d checks=%lld failures=%lld pages=%d elapsed_ms=%llu\n", cycle, checks,
           failures, next_page, (unsigned long long)elapsed);
    printf("RESULT %s\n", failures ? "FAIL" : "PASS");
    if (getenv("REPLAY_READ6") && getenv("REPLAY_READ6")[0] == '1') {
        printf("FAULTING\n");
        *(volatile unsigned char *)6;
    }
    if ((e = getenv("HOLD_END")) && e[0]) {
        printf("HOLD\n");
        Sleep((DWORD)atoi(e));
    }
    return failures ? 1 : 0;
}

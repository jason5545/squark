/* coldreplay2.exe: v2 of coldreplay (FEX 0052/0053/0047), adding the five shapes the adviser asked for on 12/26:
 *
 *  - while helper (inside O -> I -> helper) executes, rewrite the outer page: mode 1 writes O's
 *    pre-call immediate, mode 2 writes Ro's post-return immediate, so live call frames are on the
 *    stack when ihe page is retired (HB_FEX_SMC_DEFER_CALLRET=1 active);
 *  - Ri is a live entry (prime_Ri called first; I joins Ri) or not (Ri is decoded inside I's unit);
 *  - a separate outer-page chain F sets callee-saved registers, a stack slot and flags (cmp rcx,rdx),
 *    falls through to live entry L (primed via prime_L) a few instructions after the short-unit cut,
 *    where L consumes the flags and checks registers/stack;
 *  - a function P on the inner page has its slow path on the neighbouring page; only the neighbour
 *    page is written (mode 0: a data byte; mode 1: the slow path's immediate), then P runs again
 *    with the other parameter;
 *  - the last 64 cycles' pages are retained; after the quiet period and settle passes, all their
 *    entries are re-run and checked again.
 *
 * Cycle variant (252 = 21 fills x 2 Ri modes x 3 helper writes x 2 neighbour writes) is
 * (cycle % 252): fill = fills[idx % 21]; ri_live = (idx / 21) % 2; helper_mode = (idx / 42) % 3;
 * slow_mode = (idx / 126) % 2. Checks use the expected values below and stop at the first failure.
 *
 * Env: REPLAY_SECONDS (30), REPLAY_MAX_CYCLES (0 = until time or pages), REPLAY_VERBOSE=1,
 * REPLAY_READ6=1 (read address 6 after the summary), HOLD_END=<ms> (sleep before exit for FEX
 * stats), REPLAY_CHURN_MS (settle churn time, 1500). Quiet time comes from
 * SQUARK_FEX_JITPOOL_QUIET_MS (default 1000); with SQUARK_FEX_JITPOOL_COLD=0 the settle pass is
 * re-run immediately without waiting. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 4096
#define POOL_SIZE (1ULL << 30)
#define MAX_PAGES 131072
#define MAIN_PAGES (MAX_PAGES - 4096)
#define RETAIN 64
#define HELPER_OFF 0x800

typedef uint64_t (*fn1)(uint64_t);
typedef uint64_t (*fn2)(uint64_t, uint64_t);

struct replay {
    uint8_t *outer, *inner, *neighbor;
    uint8_t *ro, *ri, *helper, *prime_ro, *prime_ri;
    uint8_t *patch1, *patch2, *patchc;
    uint8_t *F, *L, *prime_L;
    uint8_t *P, *Pslow, *PslowImm;
};

struct cyc {
    struct replay r;
    int cycle, fill, ri_live, helper_mode, slow_mode;
};

static uint8_t *pool, *main_base;
static int next_page;
static long long checks, failures;
static int g_cycle, g_fill, g_mode;
static struct cyc retain[RETAIN];

static uint8_t *new_page(void)
{
    if (next_page >= MAX_PAGES) return NULL;
    uint8_t *p = main_base + (size_t)next_page * PAGE;
    next_page++;
    memset(p, 0xCC, PAGE);
    return p;
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void store32(uint8_t *p, uint32_t v) { *(volatile uint32_t *)p = v; MemoryBarrier(); }

static void emit_rel32(uint8_t *p, uint8_t *target, uint8_t opcode)
{
    p[0] = opcode;
    int32_t rel = (int32_t)(int64_t)(target - (p + 5));
    memcpy(p + 1, &rel, 4);
}

static int do_store(uint8_t *p, uint64_t addr, uint32_t val)
{
    /* 49 B9 imm64 (mov r9, imm64); 41 C7 01 imm32 (mov dword [r9], imm32) */
    p[0] = 0x49; p[1] = 0xB9; memcpy(p + 2, &addr, 8);
    p[10] = 0x41; p[11] = 0xC7; p[12] = 0x01; memcpy(p + 13, &val, 4);
    return 17;
}

static void gen_cycle(struct cyc *c, int cycle, int fill, int ri_live, int helper_mode, int slow_mode)
{
    memset(c, 0, sizeof(*c));
    c->cycle = cycle; c->fill = fill; c->ri_live = ri_live;
    c->helper_mode = helper_mode; c->slow_mode = slow_mode;
    struct replay *r = &c->r;
    uint8_t *outer = new_page(), *inner = new_page(), *neighbor = new_page();
    if (!outer || !inner || !neighbor) { printf("out of pages\n"); exit(2); }
    r->outer = outer; r->inner = inner; r->neighbor = neighbor;

    /* ---- outer page ---- */
    /* O at +0: mov rdx,rcx; mov r8d,imm1; add rcx,r8; call I; Ro: add rax,rdx; add rax,r8;
     * add rax,imm2; ret */
    int o = 0;
    outer[o++] = 0x48; outer[o++] = 0x89; outer[o++] = 0xCA;
    outer[o++] = 0x41; outer[o++] = 0xB8;
    r->patch1 = outer + o; put32(outer + o, 1); o += 4;
    outer[o++] = 0x4C; outer[o++] = 0x01; outer[o++] = 0xC1;
    emit_rel32(outer + o, inner, 0xE8); o += 5;
    r->ro = outer + o;
    static const uint8_t ro[] = {0x48, 0x01, 0xD0, 0x4C, 0x01, 0xC0, 0x48, 0x05, 0x00, 0x02, 0x00, 0x00, 0xC3};
    memcpy(r->ro, ro, sizeof(ro));
    r->patch2 = r->ro + 8;
    o += (int)sizeof(ro);

    /* N +0x100, S +0x180, C +0x200 (C's imm32 patched later), prime_Ro +0x280 */
    static const uint8_t n[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x00, 0x30, 0x00, 0x00, 0xC3};
    static const uint8_t s[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x34, 0x12, 0x00, 0x00, 0xC3};
    static const uint8_t cc[] = {0x48, 0x89, 0xC8, 0x48, 0x05, 0x00, 0x20, 0x00, 0x00, 0xC3};
    memcpy(outer + 0x100, n, sizeof(n));
    memcpy(outer + 0x180, s, sizeof(s));
    memcpy(outer + 0x200, cc, sizeof(cc));
    r->patchc = outer + 0x200 + 5;
    {
        uint8_t *p = outer + 0x280;
        p[0] = 0x48; p[1] = 0x89; p[2] = 0xCA;
        emit_rel32(p + 3, r->ro, 0xE9);
        r->prime_ro = p;
    }

    /* F +0x300: 17-instruction preamble then L; prime_L +0x500: copy of preamble + jmp L */
    uint8_t pre[96];
    int pl = 0;
    pre[pl++] = 0x53;                                     /* push rbx */
    pre[pl++] = 0x56;                                     /* push rsi */
    pre[pl++] = 0x57;                                     /* push rdi */
    pre[pl++] = 0x41; pre[pl++] = 0x54;                   /* push r12 */
    pre[pl++] = 0x41; pre[pl++] = 0x55;                   /* push r13 */
    pre[pl++] = 0x48; pre[pl++] = 0x83; pre[pl++] = 0xEC; pre[pl++] = 0x20; /* sub rsp,32 */
    pre[pl++] = 0x48; pre[pl++] = 0x89; pre[pl++] = 0x4C; pre[pl++] = 0x24; pre[pl++] = 0x08; /* mov [rsp+8],rcx */
    static const uint64_t cv[5] = {0x1111111111111111ULL, 0x2222222222222222ULL, 0x3333333333333333ULL,
                                   0x4444444444444444ULL, 0x5555555555555555ULL};
    static const uint8_t rex_mov[5][2] = {{0x48, 0xBB}, {0x48, 0xBE}, {0x48, 0xBF}, {0x49, 0xBC}, {0x49, 0xBD}};
    for (int i = 0; i < 5; i++) { pre[pl++] = rex_mov[i][0]; pre[pl++] = rex_mov[i][1]; memcpy(pre + pl, &cv[i], 8); pl += 8; }
    pre[pl++] = 0x48; pre[pl++] = 0x39; pre[pl++] = 0xD1; /* cmp rcx,rdx */
    for (int i = 0; i < 4; i++) pre[pl++] = 0x90;         /* 4 NOPs */
    if (pl != 73) { printf("preamble size %d\n", pl); exit(2); }
    uint8_t *F = outer + 0x300;
    memcpy(F, pre, (size_t)pl);
    uint8_t *L = F + pl;
    static const uint8_t lcode[] = {
        0x0F, 0x9C, 0xC0,                   /* setl al */
        0x0F, 0xB6, 0xC0,                   /* movzx eax,al */
        0x48, 0x01, 0xD8,                   /* add rax,rbx */
        0x48, 0x01, 0xF0,                   /* add rax,rsi */
        0x48, 0x01, 0xF8,                   /* add rax,rdi */
        0x4C, 0x01, 0xE0,                   /* add rax,r12 */
        0x4C, 0x01, 0xE8,                   /* add rax,r13 */
        0x48, 0x03, 0x44, 0x24, 0x08,       /* add rax,[rsp+8] */
        0x48, 0x83, 0xC4, 0x20,             /* add rsp,32 */
        0x41, 0x5D,                         /* pop r13 */
        0x41, 0x5C,                         /* pop r12 */
        0x5F,                               /* pop rdi */
        0x5E,                               /* pop rsi */
        0x5B,                               /* pop rbx */
        0xC3                                /* ret */
    };
    memcpy(L, lcode, sizeof(lcode));
    r->F = F; r->L = L;
    {
        uint8_t *p = outer + 0x500;
        memcpy(p, pre, (size_t)pl);
        emit_rel32(p + pl, L, 0xE9);
        r->prime_L = p;
    }

    /* ---- inner page ---- */
    memset(inner, 0x90, (size_t)fill);
    int io = fill;
    inner[io++] = 0x48; inner[io++] = 0x83; inner[io++] = 0xC1; inner[io++] = 0x50; /* add rcx,0x50 */
    emit_rel32(inner + io, inner + HELPER_OFF, 0xE8); io += 5;
    r->ri = inner + io;
    static const uint8_t ri[] = {0x48, 0x83, 0xC0, 0x07, 0xC3}; /* add rax,7; ret */
    memcpy(r->ri, ri, sizeof(ri));
    {
        uint8_t *p = inner + 0x600;
        p[0] = 0xB8; put32(p + 1, 0x20);                        /* mov eax,0x20 */
        emit_rel32(p + 5, r->ri, 0xE9);                         /* jmp Ri */
        r->prime_ri = p;
    }
    {
        uint8_t *h = inner + HELPER_OFF;
        int ho = 0;
        h[ho++] = 0x48; h[ho++] = 0x89; h[ho++] = 0xC8;         /* mov rax,rcx */
        h[ho++] = 0x48; h[ho++] = 0x05; put32(h + ho, 0x1000); ho += 4; /* add rax,0x1000 */
        if (helper_mode == 1) ho += do_store(h + ho, (uint64_t)(uintptr_t)r->patch1, 2);
        else if (helper_mode == 2) ho += do_store(h + ho, (uint64_t)(uintptr_t)r->patch2, 0x300);
        h[ho++] = 0xC3;
        r->helper = h;
    }

    /* P at inner+0x300: test ecx,1; jnz slow; mov rax,rcx; add rax,0x1111; ret
     * slow at neighbor+0x100: mov rax,rcx; add rax,0x2222; ret */
    {
        uint8_t *p = inner + 0x300;
        p[0] = 0xF7; p[1] = 0xC1; put32(p + 2, 1);              /* test ecx,1 */
        p[6] = 0x0F; p[7] = 0x85;
        int32_t rel = (int32_t)(int64_t)((neighbor + 0x100) - (p + 12));
        memcpy(p + 8, &rel, 4);                                  /* jnz slow */
        p[12] = 0x48; p[13] = 0x89; p[14] = 0xC8;
        p[15] = 0x48; p[16] = 0x05; put32(p + 17, 0x1111);
        p[21] = 0xC3;
        r->P = p;
    }
    {
        uint8_t *q = neighbor + 0x100;
        q[0] = 0x48; q[1] = 0x89; q[2] = 0xC8;
        q[3] = 0x48; q[4] = 0x05; put32(q + 5, 0x2222);
        q[9] = 0xC3;
        r->Pslow = q; r->PslowImm = q + 5;
    }

    FlushInstructionCache(GetCurrentProcess(), outer, PAGE);
    FlushInstructionCache(GetCurrentProcess(), inner, PAGE);
    FlushInstructionCache(GetCurrentProcess(), neighbor, PAGE);
}

static uint64_t exp_i(uint64_t x) { return x + 0x1057; }
static uint64_t exp_o(uint64_t p, uint64_t imm1, uint64_t imm2)
{
    return 2 * p + 2 * imm1 + 0x1057 + imm2;
}
static uint64_t exp_f(uint64_t p, uint64_t q)
{
    uint64_t s = 0;
    static const uint64_t cv[5] = {0x1111111111111111ULL, 0x2222222222222222ULL, 0x3333333333333333ULL,
                                   0x4444444444444444ULL, 0x5555555555555555ULL};
    for (int i = 0; i < 5; i++) s += cv[i];
    s += p;
    if ((int64_t)p < (int64_t)q) s++;
    return s;
}

static void check(const char *step, uint64_t got, uint64_t want)
{
    checks++;
    if (got != want) {
        if (failures < 20)
            printf("FAIL cycle=%d fill=%d modes=%d%d%d step=%s got=%016llx want=%016llx\n", g_cycle, g_fill,
                   g_mode >> 4, (g_mode >> 2) & 3, g_mode & 3, step, (unsigned long long)got, (unsigned long long)want);
        failures++;
    }
}

static void run_cycle(struct cyc *c, uint64_t p)
{
    struct replay *r = &c->r;
    int hm = c->helper_mode;
    g_cycle = c->cycle; g_fill = c->fill;
    g_mode = (c->ri_live << 4) | (hm << 2) | c->slow_mode;

    fn1 O = (fn1)r->outer, S = (fn1)(r->outer + 0x180), C = (fn1)(r->outer + 0x200), N = (fn1)(r->outer + 0x100);
    fn1 prime_ro = (fn1)r->prime_ro, prime_ri = (fn1)r->prime_ri;
    fn1 I = (fn1)r->inner, P = (fn1)r->P;
    fn2 F = (fn2)r->F, prime_L = (fn2)r->prime_L;

    (void)prime_ro(0x11);
    if (c->ri_live) (void)prime_ri(0);

    check("l_prime", prime_L(p + 0x11, p + 0x30), exp_f(p + 0x11, p + 0x30));
    check("f_pre", F(p + 0x22, p + 0x10), exp_f(p + 0x22, p + 0x10));
    check("s_pre", S(p + 1), p + 1 + 0x1234);
    check("c_pre", C(p + 2), p + 2 + 0x2000);
    if (hm == 0) check("i_pre", I(p ^ 0x77), exp_i(p ^ 0x77));

    /* first O call: for hm 1/2 helper writes the outer page while O and I frames are alive */
    uint64_t o0 = O(p);
    check("o_pre", o0, hm == 2 ? exp_o(p, 1, 0x300) : exp_o(p, 1, 0x200));

    if (hm != 1) store32(r->patch1, 2);
    store32(r->patchc, 0x2001);
    if (hm == 2) { /* patch2 was already written by helper; nothing else */ }

    check("s_reinst", S(p + 3), p + 3 + 0x1234);
    check("c_recold", C(p + 4), p + 4 + 0x2001);
    (void)prime_ro(0x22);
    uint64_t imm2f = hm == 2 ? 0x300 : 0x200;
    check("o_post", O(p + 5), exp_o(p + 5, 2, imm2f));
    check("n_cold", N(p + 6), p + 6 + 0x3000);
    check("i_post", I(p + 7), exp_i(p + 7));
    check("o_post2", O(p + 8), exp_o(p + 8, 2, imm2f));
    check("f_post", F(p + 0x33, p + 0x50), exp_f(p + 0x33, p + 0x50));

    /* P: slow path on the neighbouring page; only the neighbour page is written */
    check("p_fast_pre", P(p + 0x10), p + 0x10 + 0x1111);
    check("p_slow_pre", P(p + 0x11), p + 0x11 + 0x2222);
    if (c->slow_mode == 1) store32(r->PslowImm, 0x2223);
    else { *(volatile uint8_t *)(r->neighbor + 0x800) = 0x5A; MemoryBarrier(); }
    check("p_fast_post", P(p + 0x20), p + 0x20 + 0x1111);
    uint32_t slowv = c->slow_mode == 1 ? 0x2223 : 0x2222;
    check("p_slow_post", P(p + 0x21), p + 0x21 + slowv);
    check("i_last", I(p + 0x77), exp_i(p + 0x77));
}

static void revisit_cycle(const struct cyc *c, int ridx)
{
    const struct replay *r = &c->r;
    g_cycle = c->cycle; g_fill = c->fill;
    g_mode = 8 | (c->ri_live << 4) | (c->helper_mode << 2) | c->slow_mode;
    uint64_t p = 0x200000ULL + (uint64_t)(ridx + 1) * 0x40ULL;
    fn1 O = (fn1)r->outer, S = (fn1)(r->outer + 0x180), C = (fn1)(r->outer + 0x200), N = (fn1)(r->outer + 0x100);
    fn1 I = (fn1)r->inner, P = (fn1)r->P;
    fn2 F = (fn2)r->F;
    uint32_t imm2f = c->helper_mode == 2 ? 0x300 : 0x200;
    uint32_t slowv = c->slow_mode == 1 ? 0x2223 : 0x2222;

    check("rv_s", S(p), p + 0x1234);
    check("rv_c", C(p + 1), p + 1 + 0x2001);
    check("rv_i", I(p + 2), exp_i(p + 2));
    check("rv_n", N(p + 3), p + 3 + 0x3000);
    check("rv_o", O(p + 4), exp_o(p + 4, 2, imm2f));
    check("rv_f", F(p + 5, p + 0x10), exp_f(p + 5, p + 0x10));
    check("rv_pfast", P(p + 0x10), p + 0x10 + 0x1111);
    check("rv_pslow", P(p + 0x11), p + 0x11 + slowv);
}

static void compile_quiet(int ms)
{
    /* fresh tiny entries make CompileBlock call PreCompile, which scans the settle queue */
    uint64_t until = GetTickCount64() + (uint64_t)ms;
    while (GetTickCount64() < until) {
        if (next_page >= MAX_PAGES) break;
        uint8_t *p = new_page();
        p[0] = 0xB8; put32(p + 1, (uint32_t)next_page); p[5] = 0xC3;
        FlushInstructionCache(GetCurrentProcess(), p, 6);
        volatile uint32_t r = ((fn1)p)(0);
        (void)r;
        Sleep(5);
    }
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
    int churn_ms = 1500;
    if ((e = getenv("REPLAY_CHURN_MS")) && e[0]) churn_ms = atoi(e) < 0 ? 0 : atoi(e);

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
        if (next_page + 3 > MAIN_PAGES) break;
        int idx = cycle % (nfills * 2 * 3 * 2);
        int fill = fills[idx % nfills];
        int ri_live = (idx / nfills) % 2;
        int helper_mode = (idx / (nfills * 2)) % 3;
        int slow_mode = (idx / (nfills * 2 * 3)) % 2;
        struct cyc c;
        gen_cycle(&c, cycle, fill, ri_live, helper_mode, slow_mode);
        uint64_t p = 0x100000ULL + (uint64_t)(cycle % 4096) * 0x20ULL;
        run_cycle(&c, p);
        retain[cycle % RETAIN] = c;
        cycle++;
        if (verbose || (cycle % 500) == 0)
            printf("cycle=%d fill=%d pages=%d checks=%lld failures=%lld elapsed_ms=%llu\n", cycle, fill,
                   next_page, checks, failures, (unsigned long long)(GetTickCount64() - start));
        if (failures) break;
    }

    /* retain the last 64 cycles, let their pages settle, re-run them */
    int retained = cycle < RETAIN ? cycle : RETAIN;
    int cold_off = (e = getenv("SQUARK_FEX_JITPOOL_COLD")) && e[0] == '0';
    if (retained > 0 && !failures) {
        if (!cold_off) {
            int quiet = 1000;
            if ((e = getenv("SQUARK_FEX_JITPOOL_QUIET_MS")) && e[0]) quiet = atoi(e);
            if (quiet < 0) quiet = 0;
            Sleep((DWORD)(quiet + 100));
            compile_quiet(churn_ms);
        }
        int base = cycle - retained;
        for (int i = 0; i < retained; i++) {
            const struct cyc *c = &retain[(base + i) % RETAIN];
            revisit_cycle(c, i);
            if (failures) break;
        }
        if (verbose || cycle % 500 == 0)
            printf("revisited=%d checks=%lld failures=%lld elapsed_ms=%llu\n", retained, checks, failures,
                   (unsigned long long)(GetTickCount64() - start));
    }

    uint64_t elapsed = GetTickCount64() - start;
    printf("SUMMARY cycles=%d checks=%lld failures=%lld pages=%d elapsed_ms=%llu retained=%d\n", cycle, checks,
           failures, next_page, (unsigned long long)elapsed, retained);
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

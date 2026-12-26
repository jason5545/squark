/* shortunit.exe: boundary tests for FEX 0052's short units on cold JIT pool pages.
 *
 * Every test function lives at the start of its own page of a 1 GB RWX reservation, so the first
 * translation from its entry runs on a cold JIT pool page under SQUARK_FEX_JITPOOL_COLD.  The
 * program reads SQUARK_FEX_JITPOOL_COLD_INST (default 128) and prepends NOPs so that the unit
 * limit falls just before, inside, or just after a flag-setting instruction, its consumer
 * (setcc/cmov/jcc/adc/sbb), a ucomisd, or a direct/indirect call.
 *
 * It also has a test spanning a branch to a slow path three pages ahead: a data write on the
 * far page retires the whole unit; executing it again reinstates the old translation; then its
 * code bytes are rewritten and restored.
 *
 * Prints RESULT PASS/FAIL.  Run with SQUARK_FEX_JITPOOL_COLD=0 as the reference. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 4096
#define NPAGES 1024
#define CALLEE_PAGE (NPAGES - 1)
#define MAX_CASES 1500

typedef uint64_t (*fn3)(uint64_t, uint64_t, uint64_t);
typedef uint64_t (*fn0)(void);

static uint8_t *pool, *main_base;
static int cap = 128;
static int next_page_index;
static int failures, ran;

struct case3 {
    char name[48];
    int before;
    uint8_t *fn;
    uint64_t a, b, c, expect;
};
static struct case3 cases[MAX_CASES];
static int ncases;

struct flags { unsigned cf, zf, sf, of, pf; };

static unsigned parity8(uint32_t v)
{
    return __builtin_parity((unsigned)(v & 0xFF)) == 0;
}

static struct flags f_add(uint64_t a, uint64_t b)
{
    __uint128_t s = (__uint128_t)a + b;
    uint64_t r = (uint64_t)s;
    struct flags f = { (unsigned)(s >> 64), r == 0, r >> 63,
                       (unsigned)(((~(a ^ b)) & (a ^ r)) >> 63), parity8((uint32_t)r) };
    return f;
}

static struct flags f_sub(uint64_t a, uint64_t b)
{
    uint64_t r = a - b;
    struct flags f = { a < b, r == 0, r >> 63,
                       (unsigned)((((a ^ b) & (a ^ r)) >> 63)), parity8((uint32_t)r) };
    return f;
}

static struct flags f_test(uint64_t a, uint64_t b)
{
    uint64_t r = a & b;
    struct flags f = { 0, r == 0, r >> 63, 0, parity8((uint32_t)r) };
    return f;
}

static struct flags f_ucomisd(uint64_t abits, uint64_t bbits)
{
    double a, b;
    struct flags f = { 0, 0, 0, 0, 0 };
    memcpy(&a, &abits, sizeof(a));
    memcpy(&b, &bbits, sizeof(b));
    if (a != a || b != b) { f.cf = f.zf = f.pf = 1; return f; }
    if (a < b) f.cf = 1;
    else if (a == b) f.zf = 1;
    return f;
}

static int cc_eval(struct flags f, int cc)
{
    switch (cc) {
    case 0x0: return f.of;
    case 0x1: return !f.of;
    case 0x2: return f.cf;
    case 0x3: return !f.cf;
    case 0x4: return f.zf;
    case 0x5: return !f.zf;
    case 0x6: return f.cf || f.zf;
    case 0x7: return !f.cf && !f.zf;
    case 0x8: return f.sf;
    case 0x9: return !f.sf;
    case 0xA: return f.pf;
    case 0xB: return !f.pf;
    case 0xC: return f.sf != f.of;
    case 0xD: return f.sf == f.of;
    case 0xE: return f.zf || (f.sf != f.of);
    default:  return !f.zf && (f.sf == f.of);
    }
}

static const char *cc_name(int cc)
{
    static const char *names[16] = { "o", "no", "b", "ae", "e", "ne", "be", "a",
                                     "s", "ns", "p", "np", "l", "ge", "le", "g" };
    return names[cc & 15];
}

static struct { uint64_t a, b; } ops[] = {
    { 1, 2 }, { 2, 1 }, { 0, 0 }, { ~0ULL, 1 }, { 0x8000000000000000ULL, 1 }, { 5, 5 },
};

static struct { uint64_t a, b; } fops[] = {
    { 0x3ff0000000000000ULL, 0x4000000000000000ULL }, /* 1.0, 2.0 */
    { 0x4000000000000000ULL, 0x3ff0000000000000ULL }, /* 2.0, 1.0 */
    { 0x3ff0000000000000ULL, 0x3ff0000000000000ULL }, /* 1.0, 1.0 */
    { 0x7ff8000000000000ULL, 0x3ff0000000000000ULL }, /* qNaN, 1.0 */
    { 0x8000000000000000ULL, 0x0000000000000000ULL }, /* -0.0, +0.0 */
};

static uint8_t *new_page(void)
{
    if (next_page_index >= CALLEE_PAGE - 16) {
        printf("out of pages\n");
        exit(2);
    }
    return main_base + (size_t)next_page_index++ * PAGE;
}

static uint8_t *new_pages(int n)
{
    if (next_page_index + n > CALLEE_PAGE - 1) {
        printf("out of pages\n");
        exit(2);
    }
    uint8_t *p = main_base + (size_t)next_page_index * PAGE;
    next_page_index += n;
    return p;
}

static void add_case(const char *name, int before, uint8_t *page, int prefix,
                     const uint8_t *body, int blen, uint64_t a, uint64_t b, uint64_t c, uint64_t expect)
{
    if (ncases >= MAX_CASES) { printf("too many cases\n"); exit(2); }
    if (prefix < 0 || prefix + blen > PAGE) { printf("bad layout\n"); exit(2); }
    memset(page, 0x90, (size_t)prefix);
    if (blen) memcpy(page + prefix, body, (size_t)blen);
    cases[ncases].before = before;
    cases[ncases].fn = page;
    cases[ncases].a = a; cases[ncases].b = b; cases[ncases].c = c; cases[ncases].expect = expect;
    snprintf(cases[ncases].name, sizeof(cases[ncases].name), "%s", name ? name : "?");
    ncases++;
}

static void gen_setcc(const char *kind, int k, int cc)
{
    for (int before = 0; before <= 4; before++) {
        if (cap - before < 0) continue;
        uint8_t body[64];
        int o = 0;
        if (k == 0) { body[o++] = 0x48; body[o++] = 0x39; body[o++] = 0xD1; }      /* cmp rcx,rdx */
        else if (k == 1) { body[o++] = 0x48; body[o++] = 0x85; body[o++] = 0xD1; } /* test rcx,rdx */
        else if (k == 2) { body[o++] = 0x48; body[o++] = 0x01; body[o++] = 0xD1; } /* add rcx,rdx */
        else { body[o++] = 0x48; body[o++] = 0x29; body[o++] = 0xD1; }             /* sub rcx,rdx */
        body[o++] = 0x0F; body[o++] = (uint8_t)(0x90 + cc); body[o++] = 0xC0;      /* setcc al */
        body[o++] = 0x0F; body[o++] = 0xB6; body[o++] = 0xC0;                      /* movzx eax,al */
        body[o++] = 0xC3;
        uint64_t a = ops[before % 6].a, b = ops[before % 6].b;
        struct flags f = k == 0 ? f_sub(a, b) : k == 1 ? f_test(a, b) : k == 2 ? f_add(a, b) : f_sub(a, b);
        uint64_t exp = (uint64_t)cc_eval(f, cc);
        char nm[48];
        snprintf(nm, sizeof(nm), "%s_set%s", kind, cc_name(cc));
        add_case(nm, before, new_page(), cap - before, body, o, a, b, 0, exp);
    }
}

static void gen_cmp_branch(void)
{
    for (int cc = 0; cc < 16; cc++) {
        for (int before = 0; before <= 6; before++) {
            if (cap - before < 0) continue;
            uint8_t q[80];
            int o = 0;
            q[o++] = 0x48; q[o++] = 0x39; q[o++] = 0xD1;         /* cmp rcx,rdx */
            int jcc = o; q[o++] = (uint8_t)(0x70 + cc); q[o++] = 0;
            q[o++] = 0xB8; uint32_t one = 1; memcpy(q + o, &one, 4); o += 4; /* mov eax,1 */
            int jmp = o; q[o++] = 0xEB; q[o++] = 0;
            int mov2 = o; q[o++] = 0xB8; uint32_t two = 2; memcpy(q + o, &two, 4); o += 4;
            int ret = o; q[o++] = 0xC3;
            q[jcc + 1] = (uint8_t)(mov2 - (jcc + 2));
            q[jmp + 1] = (uint8_t)(ret - (jmp + 2));
            uint64_t a = ops[before % 6].a, b = ops[before % 6].b;
            uint64_t exp = cc_eval(f_sub(a, b), cc) ? 2 : 1;
            char nm[48]; snprintf(nm, sizeof(nm), "cmp_branch_%s", cc_name(cc));
            add_case(nm, before, new_page(), cap - before, q, o, a, b, 0, exp);
        }
    }
}

static void gen_cmp_cmov(void)
{
    for (int cc = 0; cc < 16; cc++) {
        for (int before = 0; before <= 5; before++) {
            if (cap - before < 0) continue;
            uint8_t q[80]; int o = 0;
            q[o++] = 0x41; q[o++] = 0xBA; uint32_t v2 = 0x22222222u; memcpy(q + o, &v2, 4); o += 4; /* mov r10d,22222222 */
            q[o++] = 0xB8; uint32_t v1 = 0x11111111u; memcpy(q + o, &v1, 4); o += 4;               /* mov eax,11111111 */
            q[o++] = 0x48; q[o++] = 0x39; q[o++] = 0xD1;                                            /* cmp rcx,rdx */
            q[o++] = 0x49; q[o++] = 0x0F; q[o++] = (uint8_t)(0x40 + cc); q[o++] = 0xC2;             /* cmovcc rax,r10 */
            q[o++] = 0xC3;
            uint64_t a = ops[before % 6].a, b = ops[before % 6].b;
            uint64_t exp = cc_eval(f_sub(a, b), cc) ? v2 : v1;
            char nm[48]; snprintf(nm, sizeof(nm), "cmp_cmov_%s", cc_name(cc));
            add_case(nm, before, new_page(), cap - before, q, o, a, b, 0, exp);
        }
    }
}

static void gen_adc_sbb(void)
{
    for (int kind = 0; kind < 4; kind++) {
        for (int before = 0; before <= 4; before++) {
            if (cap - before < 0) continue;
            uint8_t q[64]; int o = 0;
            if (kind == 0) { q[o++] = 0xF9; } /* stc */
            q[o++] = 0x4C; q[o++] = 0x89; q[o++] = 0xC0; /* mov rax,r8 */
            if (kind == 0 || kind == 1) {
                if (kind == 0) { q[o++] = 0x48; q[o++] = 0x11; q[o++] = 0xC8; } /* adc rax,rcx */
                else { q[o++] = 0x48; q[o++] = 0x19; q[o++] = 0xC8; }           /* sbb rax,rcx */
            } else {
                q[o++] = 0x48; q[o++] = 0x39; q[o++] = 0xD1; /* cmp rcx,rdx */
                if (kind == 2) { q[o++] = 0x48; q[o++] = 0x11; q[o++] = 0xC8; }
                else { q[o++] = 0x48; q[o++] = 0x19; q[o++] = 0xC8; }
            }
            q[o++] = 0xC3;
            uint64_t a = ops[before % 6].a, b = ops[before % 6].b;
            uint64_t c = 0x1000000000000000ULL + (uint64_t)before * 0x11110000ULL;
            uint64_t exp;
            if (kind == 0) exp = c + a + 1;
            else if (kind == 1) exp = c - a - 1;
            else if (kind == 2) exp = c + a + (a < b ? 1 : 0);
            else exp = c - a - (a < b ? 1 : 0);
            const char *nm = kind == 0 ? "stc_adc" : kind == 1 ? "stc_sbb" : kind == 2 ? "cmp_adc" : "cmp_sbb";
            add_case(nm, before, new_page(), cap - before, q, o, a, b, c, exp);
        }
    }
}

static void gen_ucomisd(void)
{
    for (int cc = 0; cc < 16; cc++) {
        for (int before = 0; before <= 6; before++) {
            if (cap - before < 0) continue;
            uint8_t q[48]; int o = 0;
            q[o++] = 0x66; q[o++] = 0x48; q[o++] = 0x0F; q[o++] = 0x6E; q[o++] = 0xC1; /* movq xmm0,rcx */
            q[o++] = 0x66; q[o++] = 0x48; q[o++] = 0x0F; q[o++] = 0x6E; q[o++] = 0xCA; /* movq xmm1,rdx */
            q[o++] = 0x66; q[o++] = 0x0F; q[o++] = 0x2E; q[o++] = 0xC1;               /* ucomisd xmm0,xmm1 */
            q[o++] = 0x0F; q[o++] = (uint8_t)(0x90 + cc); q[o++] = 0xC0;               /* setcc al */
            q[o++] = 0x0F; q[o++] = 0xB6; q[o++] = 0xC0;                               /* movzx eax,al */
            q[o++] = 0xC3;
            uint64_t a = fops[before % 5].a, b = fops[before % 5].b;
            uint64_t exp = (uint64_t)cc_eval(f_ucomisd(a, b), cc);
            char nm[48]; snprintf(nm, sizeof(nm), "ucomisd_set%s", cc_name(cc));
            add_case(nm, before, new_page(), cap - before, q, o, a, b, 0, exp);
        }
    }
    static const int bcc[] = { 0x2, 0x3, 0x4, 0x5, 0x6, 0x7, 0xA, 0xB };
    for (unsigned bi = 0; bi < sizeof(bcc) / sizeof(bcc[0]); bi++) {
        int cc = bcc[bi];
        for (int before = 0; before <= 8; before++) {
            if (cap - before < 0) continue;
            uint8_t q[64]; int o = 0;
            q[o++] = 0x66; q[o++] = 0x48; q[o++] = 0x0F; q[o++] = 0x6E; q[o++] = 0xC1;
            q[o++] = 0x66; q[o++] = 0x48; q[o++] = 0x0F; q[o++] = 0x6E; q[o++] = 0xCA;
            q[o++] = 0x66; q[o++] = 0x0F; q[o++] = 0x2E; q[o++] = 0xC1;
            int jcc = o; q[o++] = (uint8_t)(0x70 + cc); q[o++] = 0;
            q[o++] = 0xB8; uint32_t one = 1; memcpy(q + o, &one, 4); o += 4;
            int jmp = o; q[o++] = 0xEB; q[o++] = 0;
            int mov2 = o; q[o++] = 0xB8; uint32_t two = 2; memcpy(q + o, &two, 4); o += 4;
            int ret = o; q[o++] = 0xC3;
            q[jcc + 1] = (uint8_t)(mov2 - (jcc + 2));
            q[jmp + 1] = (uint8_t)(ret - (jmp + 2));
            uint64_t a = fops[before % 5].a, b = fops[before % 5].b;
            uint64_t exp = cc_eval(f_ucomisd(a, b), cc) ? 2 : 1;
            char nm[48]; snprintf(nm, sizeof(nm), "ucomisd_branch_%s", cc_name(cc));
            add_case(nm, before, new_page(), cap - before, q, o, a, b, 0, exp);
        }
    }
}

static void gen_calls(void)
{
    uint8_t *callee = main_base + (size_t)CALLEE_PAGE * PAGE;
    /* mov rax, 0x1122334455667788; ret */
    callee[0] = 0x48; callee[1] = 0xB8;
    uint64_t val = 0x1122334455667788ULL;
    memcpy(callee + 2, &val, 8);
    callee[10] = 0xC3;

    for (int before = 0; before <= 4; before++) {
        if (cap - before < 0) continue;
        uint8_t *pg = new_page();
        int prefix = cap - before;
        uint8_t *p = pg + prefix;
        uint8_t *q = p;
        q[0] = 0x48; q[1] = 0x83; q[2] = 0xEC; q[3] = 0x28; q += 4; /* sub rsp,0x28 */
        int32_t rel = (int32_t)(callee - (q + 5));
        q[0] = 0xE8; memcpy(q + 1, &rel, 4); q += 5;                 /* call rel32 */
        q[0] = 0x48; q[1] = 0x83; q[2] = 0xC4; q[3] = 0x28; q += 4; /* add rsp,0x28 */
        q[0] = 0xC3; q++;
        add_case("call_direct", before, pg, prefix, NULL, 0, 0, 0, 0, val); /* body already emitted */
    }
    for (int before = 0; before <= 5; before++) {
        if (cap - before < 0) continue;
        uint8_t *pg = new_page();
        int prefix = cap - before;
        uint8_t *q = pg + prefix;
        q[0] = 0x48; q[1] = 0x83; q[2] = 0xEC; q[3] = 0x28; q += 4;      /* sub rsp,0x28 */
        q[0] = 0x48; q[1] = 0xB8; memcpy(q + 2, &callee, 8); q += 10;    /* mov rax, callee */
        q[0] = 0xFF; q[1] = 0xD0; q += 2;                                /* call rax */
        q[0] = 0x48; q[1] = 0x83; q[2] = 0xC4; q[3] = 0x28; q += 4;      /* add rsp,0x28 */
        q[0] = 0xC3; q++;
        add_case("call_indirect", before, pg, prefix, NULL, 0, 0, 0, 0, val);
    }
}


/* --- all-register/XMM state across the boundary ---
 * A function loads XMM0-15 from in[0..31], GPRs from in[32..45], stores them all to out[]
 * through a pointer kept on the stack, restores callee-saved registers and returns.  The
 * boundary is swept across every instruction of prologue, loads, stores and epilogue. */
static uint64_t rs_in[64] __attribute__((aligned(16)));
static uint64_t rs_out[64] __attribute__((aligned(16)));
struct regcase { char name[32]; int before; uint8_t *fn; };
static struct regcase regcases[160];
static int nregcases;

static void put_d32(uint8_t *q, int *o, int32_t v) { memcpy(q + *o, &v, 4); *o += 4; }
static void emit_sub_rsp(uint8_t *q, int *o, uint32_t imm) {
    q[(*o)++] = 0x48; q[(*o)++] = 0x81; q[(*o)++] = 0xEC; put_d32(q, o, (int32_t)imm);
}
static void emit_add_rsp(uint8_t *q, int *o, uint32_t imm) {
    q[(*o)++] = 0x48; q[(*o)++] = 0x81; q[(*o)++] = 0xC4; put_d32(q, o, (int32_t)imm);
}
static void emit_mov_rsp_store(uint8_t *q, int *o, int reg, int32_t disp) {
    q[(*o)++] = (uint8_t)(0x48 | (reg >= 8 ? 4 : 0)); q[(*o)++] = 0x89;
    q[(*o)++] = (uint8_t)(0x84 | ((reg & 7) << 3)); q[(*o)++] = 0x24; put_d32(q, o, disp);
}
static void emit_mov_rsp_load(uint8_t *q, int *o, int reg, int32_t disp) {
    q[(*o)++] = (uint8_t)(0x48 | (reg >= 8 ? 4 : 0)); q[(*o)++] = 0x8B;
    q[(*o)++] = (uint8_t)(0x84 | ((reg & 7) << 3)); q[(*o)++] = 0x24; put_d32(q, o, disp);
}
static void emit_mov_rcx_load(uint8_t *q, int *o, int reg, int32_t disp) {
    q[(*o)++] = (uint8_t)(0x48 | (reg >= 8 ? 4 : 0)); q[(*o)++] = 0x8B;
    q[(*o)++] = (uint8_t)(0x81 | ((reg & 7) << 3)); put_d32(q, o, disp);
}
static void emit_mov_r11_store(uint8_t *q, int *o, int reg, int32_t disp) {
    q[(*o)++] = (uint8_t)(0x49 | (reg >= 8 ? 4 : 0)); q[(*o)++] = 0x89;
    q[(*o)++] = (uint8_t)(0x83 | ((reg & 7) << 3)); put_d32(q, o, disp);
}
static void emit_load_r11_rsp(uint8_t *q, int *o, int32_t disp) {
    q[(*o)++] = 0x4C; q[(*o)++] = 0x8B; q[(*o)++] = 0x9C; q[(*o)++] = 0x24; put_d32(q, o, disp);
}
static void emit_dqu_load_rsp(uint8_t *q, int *o, int xmm, int32_t disp) {
    q[(*o)++] = 0xF3; if (xmm >= 8) q[(*o)++] = 0x44;
    q[(*o)++] = 0x0F; q[(*o)++] = 0x6F;
    q[(*o)++] = (uint8_t)(0x84 | ((xmm & 7) << 3)); q[(*o)++] = 0x24; put_d32(q, o, disp);
}
static void emit_dqu_store_rsp(uint8_t *q, int *o, int xmm, int32_t disp) {
    q[(*o)++] = 0xF3; if (xmm >= 8) q[(*o)++] = 0x44;
    q[(*o)++] = 0x0F; q[(*o)++] = 0x7F;
    q[(*o)++] = (uint8_t)(0x84 | ((xmm & 7) << 3)); q[(*o)++] = 0x24; put_d32(q, o, disp);
}
static void emit_dqu_load_rcx(uint8_t *q, int *o, int xmm, int32_t disp) {
    q[(*o)++] = 0xF3; if (xmm >= 8) q[(*o)++] = 0x44;
    q[(*o)++] = 0x0F; q[(*o)++] = 0x6F;
    q[(*o)++] = (uint8_t)(0x81 | ((xmm & 7) << 3)); put_d32(q, o, disp);
}
static void emit_dqu_store_r11(uint8_t *q, int *o, int xmm, int32_t disp) {
    q[(*o)++] = 0xF3; q[(*o)++] = (uint8_t)(0x41 | (xmm >= 8 ? 4 : 0));
    q[(*o)++] = 0x0F; q[(*o)++] = 0x7F;
    q[(*o)++] = (uint8_t)(0x83 | ((xmm & 7) << 3)); put_d32(q, o, disp);
}

static void gen_regstate(void)
{
    static const int gprs[14] = { 0, 3, 1, 2, 6, 7, 5, 8, 9, 10, 12, 13, 14, 15 };
    static const int callee[8] = { 3, 5, 7, 6, 12, 13, 14, 15 };
    for (int i = 0; i < 46; i++)
        rs_in[i] = 0x9E3779B97F4A7C15ULL * (uint64_t)(i + 1) ^ 0xA5A5A5A5A5A5A5A5ULL;
    uint8_t body[1200];
    int o = 0;
    int ninst = 0;
    emit_sub_rsp(body, &o, 0x200); ninst++;
    emit_mov_rsp_store(body, &o, 2, 0x1F0); ninst++; /* save out pointer (rdx) */
    for (int i = 0; i < 8; i++) { emit_mov_rsp_store(body, &o, callee[i], i * 8); ninst++; }
    for (int i = 0; i < 10; i++) { emit_dqu_store_rsp(body, &o, 6 + i, 0x40 + i * 16); ninst++; }
    for (int i = 0; i < 16; i++) { emit_dqu_load_rcx(body, &o, i, i * 16); ninst++; }
    for (int i = 0; i < 14; i++) {
        if (gprs[i] == 1) continue; /* rcx is the pointer until the last load */
        emit_mov_rcx_load(body, &o, gprs[i], 0x100 + i * 8); ninst++;
    }
    emit_mov_rcx_load(body, &o, 1, 0x100 + 2 * 8); ninst++;
    emit_load_r11_rsp(body, &o, 0x1F0); ninst++;
    for (int i = 0; i < 14; i++) { emit_mov_r11_store(body, &o, gprs[i], 0x100 + i * 8); ninst++; }
    for (int i = 0; i < 16; i++) { emit_dqu_store_r11(body, &o, i, i * 16); ninst++; }
    for (int i = 0; i < 10; i++) { emit_dqu_load_rsp(body, &o, 6 + i, 0x40 + i * 16); ninst++; }
    for (int i = 0; i < 8; i++) { emit_mov_rsp_load(body, &o, callee[i], i * 8); ninst++; }
    emit_add_rsp(body, &o, 0x200); ninst++;
    body[o++] = 0xC3; ninst++;
    if (o > 1200) { printf("regstate body overflow\n"); exit(2); }
    for (int before = 0; before <= ninst; before++) {
        if (cap - before < 0) continue;
        if (nregcases >= (int)(sizeof(regcases) / sizeof(regcases[0]))) { printf("too many regcases\n"); exit(2); }
        uint8_t *pg = new_page();
        int prefix = cap - before;
        if (prefix + o > PAGE) { printf("regstate layout overflow\n"); exit(2); }
        memset(pg, 0x90, (size_t)prefix);
        memcpy(pg + prefix, body, (size_t)o);
        regcases[nregcases].before = before;
        regcases[nregcases].fn = pg;
        snprintf(regcases[nregcases].name, sizeof(regcases[nregcases].name), "regstate_%d", nregcases);
        nregcases++;
    }
}

static void run_regstate(void)
{
    for (int i = 0; i < nregcases; i++) {
        memset(rs_out, 0xCC, sizeof(rs_out));
        ((fn3)(void *)regcases[i].fn)((uint64_t)(uintptr_t)rs_in, (uint64_t)(uintptr_t)rs_out, 0);
        for (int k = 0; k < 46; k++) {
            ran++;
            if (rs_out[k] != rs_in[k]) {
                failures++;
                if (failures <= 30)
                    printf("FAIL %s before=%d slot=%d got=%016llx want=%016llx\n", regcases[i].name,
                           regcases[i].before, k, (unsigned long long)rs_out[k], (unsigned long long)rs_in[k]);
            }
        }
    }
}

static uint8_t *neighbor_grp[3];

static void gen_neighbors(void)
{
    for (int v = 0; v < 3; v++) {
        uint8_t *g = new_pages(4);
        neighbor_grp[v] = g;
        uint8_t *p = g;
        uint8_t *p3 = g + 3 * PAGE;
        p[0] = 0x85; p[1] = 0xC9;                    /* test ecx,ecx */
        int32_t rel = (int32_t)(p3 - (p + 8));
        p[2] = 0x0F; p[3] = 0x85; memcpy(p + 4, &rel, 4); /* jnz p3 */
        p[8] = 0xB8; uint32_t one = 1; memcpy(p + 9, &one, 4);
        p[13] = 0xC3;
        p3[0] = 0xB8; uint32_t two = 2; memcpy(p3 + 1, &two, 4);
        p3[5] = 0xC3;
    }
}

static void check(const char *name, int before, uint64_t got, uint64_t want)
{
    ran++;
    if (got != want) {
        failures++;
        if (failures <= 30)
            printf("FAIL %s before=%d got=%016llx want=%016llx\n", name, before,
                   (unsigned long long)got, (unsigned long long)want);
    }
}

static int parse_cap(void)
{
    const char *e = getenv("SQUARK_FEX_JITPOOL_COLD_INST");
    if (e && e[0]) {
        int v = atoi(e);
        if (v > 0) return v;
    }
    if (getenv("SQUARK_FEX_JITPOOL_COLD") && !strcmp(getenv("SQUARK_FEX_JITPOOL_COLD"), "0")) return 128;
    return 128;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    cap = parse_cap();
    pool = VirtualAlloc(NULL, 1ULL << 30, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!pool) { printf("no pool\nFAIL\n"); return 1; }
    main_base = pool + 0x10000;
    if (!VirtualAlloc(main_base, (size_t)NPAGES * PAGE, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
        printf("no commit %lu\nFAIL\n", GetLastError());
        return 1;
    }
    memset(main_base, 0xCC, (size_t)NPAGES * PAGE);
    printf("shortunit cap=%d\n", cap);

    for (int cc = 0; cc < 16; cc++) gen_setcc("cmp", 0, cc);
    for (int cc = 0; cc < 16; cc++) gen_setcc("test", 1, cc);
    for (int cc = 0; cc < 16; cc++) gen_setcc("add", 2, cc);
    for (int cc = 0; cc < 16; cc++) gen_setcc("sub", 3, cc);
    gen_cmp_branch();
    gen_cmp_cmov();
    gen_adc_sbb();
    gen_ucomisd();
    gen_calls();
    gen_regstate();
    gen_neighbors();
    FlushInstructionCache(GetCurrentProcess(), main_base, (size_t)NPAGES * PAGE);

    for (int i = 0; i < ncases; i++) {
        struct case3 *c = &cases[i];
        uint64_t got = ((fn3)(void *)c->fn)(c->a, c->b, c->c);
        check(c->name, c->before, got, c->expect);
    }

    run_regstate();

    /* neighbor page: retire via a data write on the far page, reinstate, then rewrite/restore code */
    for (int v = 0; v < 3; v++) {
        uint8_t *g = neighbor_grp[v];
        uint8_t *p3 = g + 3 * PAGE;
        fn3 f = (fn3)(void *)g;
        check("neighbor_initial", v, f(0, 0, 0), 1);
        check("neighbor_initial", v, f(1, 0, 0), 2);
        *(volatile uint8_t *)(p3 + 0x800) = 1;
        MemoryBarrier();
        check("neighbor_datawrite", v, f(0, 0, 0), 1);
        check("neighbor_datawrite", v, f(1, 0, 0), 2);
        *(volatile uint32_t *)(p3 + 1) = 3;
        MemoryBarrier();
        check("neighbor_codewrite", v, f(1, 0, 0), 3);
        check("neighbor_codewrite", v, f(0, 0, 0), 1);
        *(volatile uint32_t *)(p3 + 1) = 2;
        MemoryBarrier();
        check("neighbor_restore", v, f(1, 0, 0), 2);
        check("neighbor_restore", v, f(0, 0, 0), 1);
    }

    printf("SUMMARY failures=%d cases=%d ran=%d pages=%d\n", failures, ncases, ran, next_page_index);
    printf("RESULT %s\n", failures ? "FAIL" : "PASS");
    if (getenv("SHORTUNIT_READ6")) {
        printf("FAULTING\n");
        *(volatile unsigned char *)6;
    }
    return failures ? 1 : 0;
}

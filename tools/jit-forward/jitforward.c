/* jitforward.exe [sites=1300] [bytes=260] [rounds=3] [steady=4000] [stubs=1]
 *
 * What a JavaScript engine without an interpreter does the first time it runs a large function it just compiled, on an
 * emulator that translates code ahead (records 25.92): straight-line code in a 1 GB read-write-execute pool, with an
 * inline cache every few hundred bytes. The first time a site runs, its slow path rewrites a displacement in the site.
 * The write throws away the translations of the page, so the code after the site is translated again, up to the unit
 * limit (5,000 instructions in FEX), and the next site throws that away too.
 *
 * stubs=1: every 32 bytes or so also a conditional branch, never taken, to a stub behind the function, where a JavaScript
 * engine puts its slow cases.
 *
 * Each round compiles the function at a new address and prints: the first run (every site patches itself), the second,
 * and the fastest and median of the steady runs 2.4 s later. The sum the function computes is checked in every run, so a
 * translation that outlives the bytes it came from fails the test. RESULT PASS/FAIL. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t (*fn)(uint64_t, uint64_t *);
static uint8_t *pool, *cur; static LARGE_INTEGER fr;
static double now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * 1e3 / fr.QuadPart; }
static void u8(int v) { *cur++ = v; }
static void u32(uint32_t v) { memcpy(cur, &v, 4); cur += 4; }
static void bytes(const void *p, int n) { memcpy(cur, p, n); cur += n; }
static volatile long patches;
/* the slow path: called with the site's address in rcx; makes the site's jump skip the call from now on and stores the
 * value the fast path adds */
static void slow(uint8_t *site, uint32_t *imm) { patches++; imm[0] ^= 0x5a5a5a5a; site[0] = 0xeb; /* jnz rel8 -> jmp rel8 */ }
static int cmp(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return (x > y) - (x < y); }
int main(int c, char **v)
{
    int stubs = c > 5 ? atoi(v[5]) : 1, nfar = 0; uint8_t **fars = malloc(sizeof(*fars) * 200000); int sites = c > 1 ? atoi(v[1]) : 1300, size = c > 2 ? atoi(v[2]) : 260, rounds = c > 3 ? atoi(v[3]) : 3, steady = c > 4 ? atoi(v[4]) : 4000, bad = 0, r, i, k;
    double *t = calloc(steady + 1, sizeof(*t)), sum1 = 0, sum2 = 0, best = 0, med = 0; uint64_t mem[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    QueryPerformanceFrequency(&fr);
    pool = VirtualAlloc(NULL, 1 << 30, MEM_RESERVE, PAGE_EXECUTE_READWRITE); if (!pool) { printf("no pool\nRESULT FAIL\n"); return 1; }
    printf("pool %p, %d sites of about %d bytes\n", pool, sites, size);
    for (r = 0; r < rounds; r++)
    {
        size_t need = (size_t)sites * (size + 64) * 2 + 4096; uint8_t *base = pool + (size_t)(r + 1) * ((need + 0x1fffff) & ~0x1fffffull); uint64_t want, got; double a, b;
        if (!VirtualAlloc(base, need, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) { printf("no memory\nRESULT FAIL\n"); return 1; }
        cur = base; patches = 0; want = 0; nfar = 0;
        bytes("\x53\x56\x57\x48\x83\xec\x20", 7);         /* push rbx; push rsi; push rdi; sub rsp, 32 */
        bytes("\x48\x89\xd6\x31\xdb", 5);                 /* mov rsi, rdx; xor ebx, ebx */
        for (i = 0; i < sites; i++)
        {
            uint8_t *start = cur, *jcc, *immp; uint32_t val = 0x01000193u * (i + 1);
            bytes("\x81\xc3", 2); immp = cur; u32(val ^ 0x5a5a5a5a);        /* add ebx, imm32 : wrong until the slow path has run */
            bytes("\x48\x85\xf6", 3);                                          /* test rsi, rsi : never zero */
            jcc = cur; bytes("\x74\x00", 2);                                  /* jz fast : not taken until patched to jmp */
            bytes("\x81\xeb", 2); u32(val ^ 0x5a5a5a5a);                       /* sub ebx, the wrong value */
            bytes("\x81\xc3", 2); u32(val);                                    /* add ebx, the right one */
            bytes("\x48\xb9", 2); { uint64_t q = (uintptr_t)jcc; bytes(&q, 8); }    /* mov rcx, site */
            bytes("\x48\xba", 2); { uint64_t q = (uintptr_t)immp; bytes(&q, 8); }   /* mov rdx, imm */
            bytes("\x48\xb8", 2); { uint64_t q = (uintptr_t)slow; bytes(&q, 8); }   /* mov rax, slow */
            bytes("\xff\xd0", 2);                                              /* call rax */
            jcc[1] = (uint8_t)(cur - jcc - 2);
            want += val; want &= 0xffffffffu;
            while (cur - start < size - 32)                                    /* the function's own work: loads, compares, short branches */
            {
                k = (int)((cur - start) / 8) & 7;
                u8(0x48); u8(0x8b); u8(0x46); u8(k * 8);                       /* mov rax, [rsi + 8k] */
                bytes("\x48\x85\xc0\x74\x03\x48\xff\xc0", 8);                 /* test rax, rax; jz +3; inc rax */
                bytes("\x48\x89\x46\x38", 4);                                  /* mov [rsi + 56], rax */
                if (stubs && nfar < 200000) { bytes("\x48\x85\xf6\x0f\x84", 5); fars[nfar++] = cur; u32(0); }   /* test rsi, rsi; jz stub */
            }
        }
        bytes("\x89\xd8\x48\x83\xc4\x20\x5f\x5e\x5b\xc3", 10);             /* mov eax, ebx; add rsp, 32; pops; ret */
        for (i = 0; i < nfar; i++) { int32_t d = (int32_t)(cur - (fars[i] + 4)); memcpy(fars[i], &d, 4); bytes("\x31\xdb\xe9", 3); d = (int32_t)(fars[i] + 4 - (cur + 4)); u32(d); }   /* stub: xor ebx, ebx; jmp back */
        FlushInstructionCache(GetCurrentProcess(), base, cur - base);
        a = now(); got = ((fn)base)(0, mem); a = now() - a; if (got != want || patches != sites) { bad++; printf("round %d first run: %llx, want %llx, %ld patches\n", r, got, want, patches); }
        b = now(); got = ((fn)base)(0, mem); b = now() - b; if (got != want) { bad++; printf("round %d second run: %llx, want %llx\n", r, got, want); }
        /* The function is left alone for a while, with a small new one compiled now and then: an emulator that translated the
         * freshly written code in short units has the time and the occasion to translate it again in full. */
        for (i = 0; i < 80; i++) { uint8_t *p = pool + (1 << 29) + r * 0x100000 + i * 64; if (!(i & 63)) VirtualAlloc(p, 65536, MEM_COMMIT, PAGE_EXECUTE_READWRITE); memcpy(p, "\xb8", 1); memcpy(p + 1, &i, 4); p[5] = 0xc3; if (((int (*)(void))p)() != i) bad++; Sleep(30); }
        for (i = 0; i < steady; i++) { double s = now(); got = ((fn)base)(0, mem); t[i] = now() - s; if (got != want) { if (bad++ < 5) printf("round %d steady %d: %llx, want %llx\n", r, i, got, want); } }
        qsort(t, steady, sizeof(*t), cmp); sum1 += a; sum2 += b;
        printf("round %d: %llu KB, first run %.1f ms, second %.2f ms, steady min %.1f us, median %.1f us\n", r, (unsigned long long)(cur - base) >> 10, a, b, steady ? t[0] * 1e3 : 0.0, steady ? t[steady / 2] * 1e3 : 0.0); if (steady) best += t[0] * 1e3, med += t[steady / 2] * 1e3;
    }
    printf("BENCH first run %.1f ms, second %.2f ms (means), steady min %.1f us, median %.1f us\nRESULT %s\n", sum1 / rounds, sum2 / rounds, best / rounds, med / rounds, bad ? "FAIL" : "PASS");
    return bad != 0;
}

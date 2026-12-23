/* jitstress.exe [seconds=20] [threads=6] [sites=600]
 *
 * Self-modifying code in a 1 GB JIT pool under load, for the emulator's short and full translations of it (jitforward.c,
 * records 25.93). One function adds a constant per site. Reader threads run it without a pause; the writer adds 1 to the
 * constant of a random site, first alone for a while (bursts, so that pages turn hot), then pauses (so that they settle),
 * and runs small new functions now and then. A run that started after a write returned must see it, and none may see a
 * write that has not begun: every result has to lie between the writes finished before the run and those begun by its end.
 * The writer also runs the function itself right after some writes, where the result has to be exact. RESULT PASS/FAIL. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t (*fn)(void);
static uint8_t *pool, *cur; static fn func; static uint64_t base0; static volatile LONG64 begun, done, runs, stale, early; static volatile LONG stop;
static void bytes(const void *p, int n) { memcpy(cur, p, n); cur += n; }
static DWORD WINAPI reader(void *arg)
{
    (void)arg;
    while (!stop)
    {
        LONG64 a = InterlockedCompareExchange64(&done, 0, 0), b; uint64_t got = func() - base0; b = InterlockedCompareExchange64(&begun, 0, 0);
        InterlockedIncrement64(&runs);
        if ((LONG64)got < a && InterlockedIncrement64(&stale) <= 5) printf("stale: saw %llu writes, %llu were finished before the run\n", (unsigned long long)got, (unsigned long long)a);
        if ((LONG64)got > b && InterlockedIncrement64(&early) <= 5) printf("impossible: saw %llu writes, %llu begun\n", (unsigned long long)got, (unsigned long long)b);
    }
    return 0;
}
int main(int c, char **v)
{
    int secs = c > 1 ? atoi(v[1]) : 20, threads = c > 2 ? atoi(v[2]) : 6, sites = c > 3 ? atoi(v[3]) : 600, i, k, bad = 0; HANDLE t[64]; uint32_t **imm = malloc(sizeof(*imm) * sites), seed = 12345; DWORD end; unsigned fresh = 0, own = 0; uint8_t *extra;
    pool = VirtualAlloc(NULL, 1 << 30, MEM_RESERVE, PAGE_EXECUTE_READWRITE); cur = pool + 0x10000; if (!pool || !VirtualAlloc(cur, (size_t)sites * 512 + 4096, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) { printf("no pool\nRESULT FAIL\n"); return 1; }
    extra = pool + (1 << 29); VirtualAlloc(extra, 1 << 22, MEM_COMMIT, PAGE_EXECUTE_READWRITE); func = (fn)cur; if (threads > 64) threads = 64;
    bytes("\x31\xc0\x31\xc9", 4);                                         /* xor eax, eax; xor ecx, ecx */
    for (i = 0; i < sites; i++)
    {
        while (((uintptr_t)cur + 2) & 3) *cur++ = 0x90;                      /* the constant aligned, so that a write to it is one access */
        bytes("\x48\x05", 2); imm[i] = (uint32_t *)cur; { uint32_t x = i * 7 + 1; base0 += x; bytes(&x, 4); }   /* add rax, imm32 */
        for (k = 0; k < 12; k++) bytes("\x48\x8d\x49\x01\x48\x85\xc9\x74\x04\x48\x83\xe9\x01", 13);              /* lea rcx, [rcx+1]; test; jz +4; sub rcx, 1 */
    }
    *cur++ = 0xc3; FlushInstructionCache(GetCurrentProcess(), func, cur - (uint8_t *)func);
    if (func() != base0) { printf("wrong before any write\nRESULT FAIL\n"); return 1; }
    for (i = 0; i < threads; i++) t[i] = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    end = GetTickCount() + secs * 1000;
    for (k = 0; (LONG)(end - GetTickCount()) > 0; k++)
    {
        int burst = 1 + (k * 37) % 200, region = (seed >> 8) % sites, span = k & 1 ? 20 : sites;
        for (i = 0; i < burst; i++)
        {
            uint32_t *p = imm[(region + (seed >> 12) % span) % sites]; seed = seed * 1664525 + 1013904223;
            InterlockedIncrement64(&begun); InterlockedIncrement((volatile LONG *)p); InterlockedIncrement64(&done);
            if (!(i & 7)) { uint64_t got = func() - base0; own++; if (got != (uint64_t)begun && bad++ < 5) printf("writer: saw %llu writes of %llu\n", (unsigned long long)got, (unsigned long long)begun); }
        }
        for (i = 0; i < 5; i++) { uint8_t *p = extra + (fresh++ % 65536) * 64; int x = (int)fresh; *p = 0xb8; memcpy(p + 1, &x, 4); p[5] = 0xc3; if (((int (*)(void))p)() != x && bad++ < 5) printf("new function wrong\n"); Sleep(20); }
    }
    stop = 1; WaitForMultipleObjects(threads, t, TRUE, 10000);
    printf("%lld writes, %lld runs by %d threads, %u by the writer; %lld stale, %lld impossible, %d wrong in the writer\nRESULT %s\n", (long long)done, (long long)runs, threads, own, (long long)stale, (long long)early, bad, bad || stale || early || (threads && !runs) ? "FAIL" : "PASS");
    return bad || stale || early;
}

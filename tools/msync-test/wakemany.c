/* wakemany.exe [secs=6]: lost wake-ups when a ReleaseSemaphore(n) wakes n sleepers and none when nobody sleeps
 * (Wine 0075, records 25.89). Every part ends with "PASS|FAIL <part> ...", RESULT at the end.
 *
 *  many     17 threads wait INFINITE on one semaphore, 2 wait for all of {semaphore, an open gate}, 2 with a 0-2 ms
 *           timeout, 1 alertable (all three kinds take units too); two threads release random counts of 1-24 with
 *           random pauses. After every burst all units have to be taken within 2 s without another release.
 *  pingpong the narrowest race of the sleeper count: one releaser, one waiter, the release aimed at the moment the
 *           waiter goes to sleep; each of the units has to arrive (2 s).
 *  events   the same for an auto-reset event, a manual-reset event with 8 waiters (all have to pass), a mutex handed
 *           around by 6 threads (a counter under it has to add up).
 *  reuse    semaphores closed while 4 threads sleep on them (with a timeout), the handle's slot used again at once by
 *           a new semaphore with 4 other sleepers: its units have to arrive although the old sleepers leave later.
 *  kill     8 threads terminated in their sleep on a semaphore, then 8 others have to get their units. */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static int fails; static volatile LONG stop; static HANDLE sem, gate; static volatile LONG64 rel, got;
static void res(int ok, const char *w, const char *f, ...) { va_list a; printf("%s %s ", ok ? "PASS" : "FAIL", w); va_start(a, f); vprintf(f, a); va_end(a); printf("\n"); fflush(stdout); if (!ok) fails++; }
static unsigned rnd(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static void spin(int n) { volatile int x = 0; while (n--) x++; }
static DWORD WINAPI w_many(void *p)
{
    int kind = (int)(INT_PTR)p; unsigned s = 77 + GetCurrentThreadId(); HANDLE h[2] = { sem, gate };
    for (;;)
    {
        DWORD r;
        if (kind == 1) r = WaitForMultipleObjects(2, h, TRUE, INFINITE);
        else if (kind == 2) r = WaitForSingleObject(sem, rnd(&s) % 3);
        else if (kind == 3) r = WaitForSingleObjectEx(sem, 20, TRUE);
        else r = WaitForSingleObject(sem, INFINITE);
        if (stop) return 0;
        if (r == WAIT_OBJECT_0) { InterlockedIncrement64(&got); spin(rnd(&s) % 2000); }
    }
}
static DWORD WINAPI r_many(void *p)
{
    unsigned s = 5 + GetCurrentThreadId(); int i, n = (int)(INT_PTR)p;
    for (i = 0; i < n; i++) { int c = 1 + rnd(&s) % (rnd(&s) % 3 ? 3 : 24); InterlockedAdd64(&rel, c); ReleaseSemaphore(sem, c, NULL); spin(rnd(&s) % 20000); }
    return 0;
}
static int wait_eq(volatile LONG64 *a, volatile LONG64 *b, int ms) { DWORD t = GetTickCount(); while (*a != *b) { if (GetTickCount() - t > ms) return 0; Sleep(0); } return 1; }
static void part_many(int secs)
{
    HANDLE t[22], r[2]; int i, rounds = 0, stuck = 0; DWORD t0 = GetTickCount();
    sem = CreateSemaphoreW(NULL, 0, 0x7fffffff, NULL); gate = CreateEventW(NULL, TRUE, TRUE, NULL); stop = 0; rel = got = 0;
    for (i = 0; i < 22; i++) t[i] = CreateThread(NULL, 0, w_many, (void *)(INT_PTR)(i < 17 ? 0 : i < 19 ? 1 : i < 21 ? 2 : 3), 0, NULL);
    while (GetTickCount() - t0 < secs * 1000)
    {
        for (i = 0; i < 2; i++) r[i] = CreateThread(NULL, 0, r_many, (void *)(INT_PTR)(1 + rounds % 40), 0, NULL);
        WaitForMultipleObjects(2, r, TRUE, INFINITE); CloseHandle(r[0]); CloseHandle(r[1]);
        if (!wait_eq(&got, &rel, 2000)) { stuck++; ReleaseSemaphore(sem, 40, NULL); InterlockedAdd64(&rel, 40); wait_eq(&got, &rel, 2000); if (stuck > 5) break; }
        rounds++;
    }
    res(!stuck && rel == got, "many", "%d bursts, %lld units released, %lld taken, %d bursts with units left", rounds, (long long)rel, (long long)got, stuck);
    stop = 1; ReleaseSemaphore(sem, 1000, NULL); i = WaitForMultipleObjects(22, t, TRUE, 5000) != WAIT_TIMEOUT; res(i, "many-exit", "threads left");
}
static DWORD WINAPI w_one(void *p) { HANDLE h = p; for (;;) { WaitForSingleObject(h, INFINITE); if (stop) return 0; InterlockedIncrement64(&got); } }
static void part_pp(const char *name, int ev, int secs)
{
    HANDLE h = ev ? CreateEventW(NULL, FALSE, FALSE, NULL) : CreateSemaphoreW(NULL, 0, 9999, NULL), t; unsigned s = 3; int n = 0, lost = 0; DWORD t0 = GetTickCount();
    stop = 0; rel = got = 0; t = CreateThread(NULL, 0, w_one, h, 0, NULL);
    while (GetTickCount() - t0 < secs * 1000 && lost < 5)
    {
        InterlockedIncrement64(&rel); if (ev) SetEvent(h); else ReleaseSemaphore(h, 1, NULL);
        { int k = 0; DWORD x = GetTickCount(); while (got != rel) if (!(++k & 0xfffff) && GetTickCount() - x > 2000) { lost++; got = rel; break; } }
        spin(rnd(&s) % 1500); n++;
    }
    res(!lost, name, "%d round trips, %d lost", n, lost); stop = 1; if (ev) SetEvent(h); else ReleaseSemaphore(h, 1, NULL); WaitForSingleObject(t, 5000);
}
static HANDLE mtx; static LONG64 plain;
static DWORD WINAPI w_mtx(void *p) { int i, n = (int)(INT_PTR)p; for (i = 0; i < n; i++) { if (WaitForSingleObject(mtx, 5000)) return 1; plain++; spin(i % 50); ReleaseMutex(mtx); spin(i % 90); } return 0; }
static DWORD WINAPI w_man(void *p) { DWORD r = WaitForSingleObject(p, 3000); if (!r) InterlockedIncrement64(&got); return r; }
static void part_ev(void)
{
    HANDLE t[8], e; int i, k, bad = 0; mtx = CreateMutexW(NULL, FALSE, NULL); plain = 0;
    for (i = 0; i < 6; i++) t[i] = CreateThread(NULL, 0, w_mtx, (void *)(INT_PTR)20000, 0, NULL);
    k = WaitForMultipleObjects(6, t, TRUE, 40000); res(k != WAIT_TIMEOUT && plain == 120000, "mutex", "counter %lld of 120000", (long long)plain);
    for (k = 0; k < 200; k++)
    {
        e = CreateEventW(NULL, TRUE, FALSE, NULL); got = 0; for (i = 0; i < 8; i++) t[i] = CreateThread(NULL, 0, w_man, e, 0, NULL);
        spin(k * 3000); SetEvent(e); WaitForMultipleObjects(8, t, TRUE, 5000); if (got != 8) bad++; for (i = 0; i < 8; i++) CloseHandle(t[i]); CloseHandle(e);
    }
    res(!bad, "manual", "200 rounds of 8 waiters, %d with one left behind", bad);
}
static DWORD WINAPI w_old(void *p) { WaitForSingleObject(p, 30); return 0; }
static DWORD WINAPI w_new(void *p) { DWORD r = WaitForSingleObject(p, 2000); if (!r) InterlockedIncrement64(&got); return r; }
static void part_reuse(void)
{
    int k, i, bad = 0;
    for (k = 0; k < 60; k++)
    {
        HANDLE a = CreateSemaphoreW(NULL, 0, 99, NULL), b, t[8]; got = 0;
        for (i = 0; i < 4; i++) t[i] = CreateThread(NULL, 0, w_old, a, 0, NULL);
        Sleep(5); CloseHandle(a); b = CreateSemaphoreW(NULL, 0, 99, NULL); for (i = 4; i < 8; i++) t[i] = CreateThread(NULL, 0, w_new, b, 0, NULL);
        Sleep(k % 2 ? 2 : 45); ReleaseSemaphore(b, 1, NULL); Sleep(1); ReleaseSemaphore(b, 3, NULL);
        WaitForMultipleObjects(8, t, TRUE, 5000); if (got != 4) bad++; for (i = 0; i < 8; i++) CloseHandle(t[i]); CloseHandle(b);
    }
    res(!bad, "reuse", "60 rounds, %d with units not taken", bad);
}
static void part_kill(void)
{
    int k, i, bad = 0;
    for (k = 0; k < 15; k++)
    {
        HANDLE a = CreateSemaphoreW(NULL, 0, 99, NULL), t[8]; got = 0;
        for (i = 0; i < 8; i++) t[i] = CreateThread(NULL, 0, w_new, a, 0, NULL);
        Sleep(5); for (i = 0; i < 8; i++) TerminateThread(t[i], 0); WaitForMultipleObjects(8, t, TRUE, 5000);
        for (i = 0; i < 8; i++) { CloseHandle(t[i]); t[i] = CreateThread(NULL, 0, w_new, a, 0, NULL); }
        Sleep(5); ReleaseSemaphore(a, 2, NULL); ReleaseSemaphore(a, 6, NULL); WaitForMultipleObjects(8, t, TRUE, 5000); if (got != 8) bad++;
        for (i = 0; i < 8; i++) CloseHandle(t[i]); CloseHandle(a);
    }
    res(!bad, "kill", "15 rounds, %d with units not taken", bad);
}
int main(int c, char **v) { int s = c > 1 ? atoi(v[1]) : 6; part_many(s); part_pp("pingpong-sem", 0, s / 2); part_pp("pingpong-event", 1, s / 2); part_ev(); part_reuse(); part_kill(); printf("RESULT %s\n", fails ? "FAIL" : "PASS"); return !!fails; }

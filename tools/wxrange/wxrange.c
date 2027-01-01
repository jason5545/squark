/* RWX range regression: commit a PAGE_EXECUTE_READWRITE reservation in two steps.
 * Wine's arm64 W^X bookkeeping must cover the tail committed by the second call.
 * Before the fix the second call starts inside the already-tracked range and
 * returns without mapping the tail (host PROT_NONE), so the tail read faults. */
#include <windows.h>
#include <stdio.h>

int main(void)
{
    const SIZE_T half = 0x10000, whole = 0x20000;
    volatile unsigned char *base;
    void *p;

    base = VirtualAlloc(NULL, whole, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!base) { printf("FAIL reserve err=%lu\n", GetLastError()); return 1; }
    printf("reserve %p\n", (void *)base);

    p = VirtualAlloc((void *)base, half, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    printf("commit first half: %p err=%lu\n", p, GetLastError());
    if (p != (void *)base) return 2;
    base[0] = 0xAA;
    base[half - 1] = 0xBB;

    p = VirtualAlloc((void *)base, whole, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    printf("commit whole: %p err=%lu\n", p, GetLastError());
    if (p != (void *)base) return 3;

    fflush(stdout);
    printf("read tail: %u\n", (unsigned)base[half]);
    base[whole - 1] = 0x5A;
    printf("write tail: ok\n");
    if (base[0] != 0xAA || base[half - 1] != 0xBB || base[whole - 1] != 0x5A) return 4;

    /* Control: a fresh reservation committed whole at once. */
    p = VirtualAlloc(NULL, whole, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!p) { printf("FAIL reserve2 err=%lu\n", GetLastError()); return 5; }
    if (VirtualAlloc(p, whole, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != p) return 6;
    ((volatile unsigned char *)p)[whole - 1] = 0x33;
    VirtualFree(p, 0, MEM_RELEASE);
    VirtualFree((void *)base, 0, MEM_RELEASE);
    printf("PASS\n");
    return 0;
}

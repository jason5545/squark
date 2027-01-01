/* RWX range regression: commit a PAGE_EXECUTE_READWRITE reservation in two steps.
 * Wine's arm64 W^X bookkeeping must map the tail committed by the second call and
 * must not reset the already-executed first page back to read-write. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    const SIZE_T half = 0x10000, whole = 0x20000;
    static const unsigned char code[] = { 0xB8, 0x07, 0x00, 0x00, 0x00, 0xC3 }; /* mov eax,7; ret */
    volatile unsigned char *base;
    int (*fn)(void);
    void *p;

    base = VirtualAlloc(NULL, whole, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!base) { printf("FAIL reserve err=%lu\n", GetLastError()); return 1; }
    printf("reserve %p\n", (void *)base);

    p = VirtualAlloc((void *)base, half, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    printf("commit first half: %p err=%lu\n", p, GetLastError());
    if (p != (void *)base) return 2;
    memcpy((void *)base, code, sizeof(code));
    base[half - 1] = 0xBB;
    fn = (int (*)(void))(void *)base;
    if (fn() != 7) { printf("FAIL first call\n"); return 3; }
    printf("first call: 7\n");

    p = VirtualAlloc((void *)base, whole, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    printf("commit whole: %p err=%lu\n", p, GetLastError());
    if (p != (void *)base) return 4;

    if (fn() != 7) { printf("FAIL second call\n"); return 5; }
    printf("second call: 7\n");
    fflush(stdout);
    printf("read tail: %u\n", (unsigned)base[half]);
    base[whole - 1] = 0x5A;
    printf("write tail: ok\n");
    if (base[half - 1] != 0xBB || base[whole - 1] != 0x5A) return 6;

    /* Control: a fresh reservation committed whole at once. */
    p = VirtualAlloc(NULL, whole, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!p) { printf("FAIL reserve2 err=%lu\n", GetLastError()); return 7; }
    if (VirtualAlloc(p, whole, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != p) return 8;
    ((volatile unsigned char *)p)[whole - 1] = 0x33;
    VirtualFree(p, 0, MEM_RELEASE);
    VirtualFree((void *)base, 0, MEM_RELEASE);
    printf("PASS\n");
    return 0;
}

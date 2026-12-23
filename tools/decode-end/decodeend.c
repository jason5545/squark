/* decodeend.exe: a function whose last instruction is a conditional jump that is always taken, right at the end of the
 * committed part of a reserved read-write-execute region (JavaScriptCore's JIT pool looks like this: 1 GB reserved
 * PAGE_EXECUTE_READWRITE, committed as it grows). The page after it is reserved only. On a processor nothing ever
 * looks there. FEX's multiblock decoder does, at the fall-through: before squark's FEX patch 0050 a reserve alone made
 * the range executable for it, the read faulted inside the compile, and the fault handler waited for the lock the
 * compile held, for good, with every other thread behind it (records 25.90).
 * Cases: 1 reserve + partial commit; 2 the same, the next page committed afterwards and called; 3 the last page
 * decommitted again; 4 reserved PAGE_NOACCESS, committed RWX. Each has 5 s. RESULT PASS / FAIL. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
typedef int (*fn_t)(int);
static unsigned char *base; static int which, value; static HANDLE done;
/* ret; f: xor eax, eax; add eax, v; test eax, eax; jnz to the ret in front of f. The jnz ends exactly at `end`. */
static fn_t put(unsigned char *end, int v)
{
    unsigned char *f = end - 9;
    unsigned char code[9] = { 0x31, 0xc0, 0x83, 0xc0, (unsigned char)v, 0x85, 0xc0, 0x75, 0xf6 };
    f[-1] = 0xc3; memcpy(f, code, 9); /* 0xf6: end - 10 = f - 1 */
    return (fn_t)f;
}
static DWORD WINAPI run(void *p)
{
    unsigned char *end = base + 0x10000; int r;
    if (which == 3) { VirtualAlloc(end, 0x1000, MEM_COMMIT, PAGE_EXECUTE_READWRITE); put(end + 0x1000, 9)(0); VirtualFree(end, 0x1000, MEM_DECOMMIT); }
    r = put(end, 7)(0);
    if (which == 2) { VirtualAlloc(end, 0x1000, MEM_COMMIT, PAGE_EXECUTE_READWRITE); r += put(end + 0x1000, 5)(0) - 5; }
    value = r; SetEvent(done); return 0;
}
int main(void)
{
    int bad = 0; setvbuf(stdout, NULL, _IONBF, 0);
    for (which = 1; which <= 4; which++)
    {
        base = VirtualAlloc(NULL, 0x1000000, MEM_RESERVE, which == 4 ? PAGE_NOACCESS : PAGE_EXECUTE_READWRITE);
        VirtualAlloc(base, 0x10000, MEM_COMMIT, PAGE_EXECUTE_READWRITE); value = 0; done = CreateEventW(NULL, TRUE, FALSE, NULL);
        CreateThread(NULL, 0, run, NULL, 0, NULL);
        if (WaitForSingleObject(done, 5000)) { printf("FAIL case %d: stuck\nRESULT FAIL\n", which); TerminateProcess(GetCurrentProcess(), 1); }
        printf("%s case %d: %d\n", value == 7 ? "PASS" : "FAIL", which, value); bad += value != 7;
    }
    printf("RESULT %s\n", bad ? "FAIL" : "PASS"); return !!bad;
}

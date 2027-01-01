/* Controlled-failure test for HB_FEX_MAPJIT remap ownership.
 * usage: mapjit_test.exe ok|fallback|both
 *   ok       MAP_JIT succeeds at the requested address.
 *   fallback MAP_JIT lands elsewhere, plain mapping takes the original address.
 *   both     a foreign marker mapping takes the address; both Wine hints miss.
 * With mapjit_double.dylib and HB_FEX_MAPJIT=1. On "both" Wine must fail the
 * allocation and leave the foreign marker bytes untouched. */
#include <windows.h>
#include <stdio.h>

#define MEM_EXTENDED_PARAMETER_EC_CODE 0x40
#define TEST_SIZE 0x30000
typedef LONG NTSTATUS;
typedef NTSTATUS (NTAPI *NtAllocateVirtualMemoryEx_fn)(HANDLE, PVOID *, SIZE_T *, ULONG, ULONG,
                                                       MEM_EXTENDED_PARAMETER *, ULONG);
typedef NTSTATUS (NTAPI *NtFreeVirtualMemory_fn)(HANDLE, PVOID *, SIZE_T *, ULONG);

int main(int argc, char **argv)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    NtAllocateVirtualMemoryEx_fn alloc = (void *)GetProcAddress(ntdll, "NtAllocateVirtualMemoryEx");
    NtFreeVirtualMemory_fn free_mem = (void *)GetProcAddress(ntdll, "NtFreeVirtualMemory");
    MEM_EXTENDED_PARAMETER param;
    const char *mode = argc > 1 ? argv[1] : "ok";
    PVOID base = NULL;
    SIZE_T size = TEST_SIZE;
    NTSTATUS status;
    int is_both = mode[0] == 'b', is_fallback = mode[0] == 'f';
    int fails = 0;

    if (!alloc || !free_mem) { printf("FAIL ntdll exports\n"); return 1; }
    memset(&param, 0, sizeof(param));
    param.Type = MemExtendedParameterAttributeFlags;
    param.ULong64 = MEM_EXTENDED_PARAMETER_EC_CODE;
    if (is_both) base = (PVOID)0x18000000;
    /* SQ_TEST_MAPJIT_MODE is supplied in the host environment so the inserted
     * macOS test double sees it; Windows SetEnvironmentVariableW is not visible to it. */

    status = alloc(GetCurrentProcess(), &base, &size, MEM_RESERVE | MEM_COMMIT,
                   PAGE_EXECUTE_READWRITE, &param, 1);
    printf("mode=%s status=%08lx base=%p size=%zx\n", mode, (unsigned long)status, base, (size_t)size);

    if (!is_both)
    {
        if (status != 0 || !base) { printf("FAIL allocation\n"); return 2; }
        if (is_fallback)
        {
            ((volatile unsigned char *)base)[0] = 0x11;
            ((volatile unsigned char *)base)[TEST_SIZE - 1] = 0x22;
            if (((unsigned char *)base)[0] != 0x11 || ((unsigned char *)base)[TEST_SIZE - 1] != 0x22)
            {
                printf("FAIL read/write\n"); fails++;
            }
        }
        status = free_mem(GetCurrentProcess(), &base, &size, MEM_RELEASE);
        printf("free status=%08lx\n", (unsigned long)status);
        if (status != 0) fails++;
    }
    else
    {
        volatile unsigned char *marker = (volatile unsigned char *)0x18000000;
        NTSTATUS fs;
        if (status == 0) { printf("FAIL allocation must fail when ownership is lost\n"); fails++; }
        if (IsBadReadPtr((const void *)marker, TEST_SIZE))
        {
            printf("FAIL foreign marker unreadable\n"); fails++;
        }
        else if (marker[0] != 0x5A || marker[TEST_SIZE - 1] != 0xA5)
        {
            printf("FAIL foreign marker changed: first=%02x last=%02x\n", marker[0], marker[TEST_SIZE - 1]);
            fails++;
        }
        else printf("marker intact\n");
        base = (PVOID)0x18000000; size = TEST_SIZE;
        fs = free_mem(GetCurrentProcess(), &base, &size, MEM_RELEASE);
        printf("free status=%08lx\n", (unsigned long)fs);
        if (fs == 0) { printf("FAIL foreign marker freed by Wine\n"); fails++; }
        if (IsBadReadPtr((const void *)marker, TEST_SIZE))
        {
            printf("FAIL foreign marker unreadable after free attempt\n"); fails++;
        }
        else if (marker[0] != 0x5A || marker[TEST_SIZE - 1] != 0xA5)
        {
            printf("FAIL foreign marker changed after free attempt\n");
            fails++;
        }
        else printf("marker still intact\n");
    }
    printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}

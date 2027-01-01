/* Handled-exception test for the low-read probe.
 * usage: lowread.exe default|diag|read6
 *   default: read 0x10 three times (handled) and 6 once; 0x10 must stay silent by default.
 *   diag:    SQUARK_LOW_READ_DIAG=1; duplicate 0x20, 24 other low addresses to fill the
 *            ordinary quota, then 0x10 three times; 0x10 must still be reported once.
 *   read6:   read 6 once; original 0077/0078 probe must run. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

extern int read_slot(void *p);
__asm__(".text\n"
        ".globl read_slot\n"
        "read_slot:\n"
        "  movl (%rcx), %eax\n"
        "  ret\n");

static volatile int handled;

static LONG CALLBACK on_exception(EXCEPTION_POINTERS *info)
{
    EXCEPTION_RECORD *rec = info->ExceptionRecord;
    CONTEXT *ctx = info->ContextRecord;
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2 &&
        rec->ExceptionInformation[0] == 0 && (void *)ctx->Rip == (void *)&read_slot)
    {
        handled++;
        ctx->Rax = 0;
        ctx->Rip += 2; /* movl (%rcx), %eax */
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "default";
    AddVectoredExceptionHandler(1, on_exception);
    if (!strcmp(mode, "diag")) SetEnvironmentVariableW(L"SQUARK_LOW_READ_DIAG", L"1");
    else SetEnvironmentVariableW(L"SQUARK_LOW_READ_DIAG", NULL);

    if (!strcmp(mode, "default"))
    {
        read_slot((void *)0x10);
        read_slot((void *)0x10);
        read_slot((void *)0x10);
        read_slot((void *)6);
    }
    else if (!strcmp(mode, "diag"))
    {
        int i;
        for (i = 0; i < 3; i++) read_slot((void *)0x20);
        for (i = 0; i < 24; i++) read_slot((void *)(ULONG_PTR)(0x30 + i * 0x10));
        for (i = 0; i < 3; i++) read_slot((void *)0x10);
    }
    else if (!strcmp(mode, "read6"))
    {
        read_slot((void *)6);
    }
    printf("mode=%s handled=%d\n", mode, handled);
    return 0;
}

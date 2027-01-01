/* Triggers one x64 read fault at 0x10 and exits from a vectored handler.
 * With Wine 0077/0088 the log must contain squark-first with read=0x10. */
#include <windows.h>
#include <stdio.h>

static LONG CALLBACK on_exception(EXCEPTION_POINTERS *info)
{
    EXCEPTION_RECORD *rec = info->ExceptionRecord;
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
    {
        printf("caught code=%08lx read=%p rip=%p\n", (unsigned long)rec->ExceptionCode,
               (void *)rec->ExceptionInformation[1], rec->ExceptionAddress);
        fflush(stdout);
        ExitProcess(0);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int main(void)
{
    volatile int *p = (volatile int *)0x10;
    AddVectoredExceptionHandler(1, on_exception);
    printf("reading 0x10\n");
    fflush(stdout);
    return *p;
}

#define COBJMACROS
#include <windows.h>

static FARPROC required(HMODULE module,const char *name)
{
    FARPROC proc=module ? GetProcAddress(module,name) : NULL;
    if (!proc) ExitProcess(1);
    return proc;
}

#include "mfplat-probe.h"

void start(void)
{
    check_media_timing();
    check_media_buffers();
    ExitProcess(42);
}

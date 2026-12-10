#include <windows.h>

static const UINT throw_type[4];
static int thrown_object;
static ULONG_PTR throw_image;

static LONG WINAPI inspect_throw(EXCEPTION_POINTERS *pointers)
{
    const EXCEPTION_RECORD *record = pointers->ExceptionRecord;
    if (record->ExceptionCode != 0xe06d7363 || record->ExceptionFlags != EXCEPTION_NONCONTINUABLE ||
        record->NumberParameters != 4 || record->ExceptionInformation[0] != 0x19930520 ||
        record->ExceptionInformation[1] != (ULONG_PTR)&thrown_object ||
        record->ExceptionInformation[2] != (ULONG_PTR)throw_type ||
        record->ExceptionInformation[3] != throw_image) return 7;
    return EXCEPTION_EXECUTE_HANDLER;
}

void start(void)
{
    HMODULE ucrt = LoadLibraryW(L"ucrtbase.dll");
    void (WINAPI *throw_exception)(void *, const UINT *) =
        ucrt ? (void *)GetProcAddress(ucrt, "_CxxThrowException") : NULL;
    if (!throw_exception) ExitProcess(30);
    throw_image = (ULONG_PTR)GetModuleHandleW(NULL);
    SetUnhandledExceptionFilter(inspect_throw);
    throw_exception(&thrown_object, throw_type);
    __asm__ volatile("nop");
    ExitProcess(196);
}

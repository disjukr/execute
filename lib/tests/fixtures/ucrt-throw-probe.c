#include <windows.h>

static const UINT throw_type[4];
static int thrown_object;
static ULONG_PTR throw_image;

static void check_platform_exception(HMODULE ucrt)
{
    void **(__cdecl *current)(void)=(void *)GetProcAddress(ucrt,"__current_exception");
    void *(__cdecl *info)(int *)=(void *)GetProcAddress(ucrt,"__GetPlatformExceptionInfo");
    int allocation=-1;
    if (!current || !info || *current() || info(&allocation) || allocation) ExitProcess(31);
    static struct { void *vtable,*name; char mangled[32]; } descriptor={0,0,".?AVbad_alloc@std@@"};
    static UINT type[4],table[2],catchable[7];
    void *projection[]={&descriptor,NULL};
    void **object=projection+1;
    EXCEPTION_RECORD record={.ExceptionCode=0xe06d7363,.NumberParameters=4,
        .ExceptionInformation={0x19930520,(ULONG_PTR)&object,(ULONG_PTR)type,throw_image}};
    *current()=&record;
    type[0]=16;
    if (info(&allocation)!=&descriptor || allocation) ExitProcess(32);
    type[0]=0;
    type[3]=(UINT)((ULONG_PTR)table-throw_image);
    table[0]=1;
    table[1]=(UINT)((ULONG_PTR)catchable-throw_image);
    catchable[1]=(UINT)((ULONG_PTR)&descriptor-throw_image);
    if (info(&allocation) || allocation!=1) ExitProcess(33);
    descriptor.mangled[4]='x';
    if (info(&allocation) || allocation) ExitProcess(34);
    *current()=NULL;
}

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
    check_platform_exception(ucrt);
    SetUnhandledExceptionFilter(inspect_throw);
    throw_exception(&thrown_object, throw_type);
    __asm__ volatile("nop");
    ExitProcess(196);
}

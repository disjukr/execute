// Build with Clang's real PE TLS accesses, without a CRT initialising TLS for us.
typedef unsigned long DWORD;
typedef unsigned long long SIZE_T;
typedef void *HANDLE;
typedef void (*tls_callback)(void *, DWORD, void *);
__declspec(dllimport) void ExitProcess(DWORD);
__declspec(dllimport) int _cputs(const char *);
__declspec(dllimport) HANDLE CreateThread(void *, SIZE_T, DWORD (*)(void *), void *, DWORD, DWORD *);
__declspec(dllimport) DWORD WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) int GetExitCodeThread(HANDLE, DWORD *);
__declspec(dllimport) int CloseHandle(HANDLE);
__declspec(dllimport) unsigned short *GetCommandLineW(void);

#ifdef TLS_DLL
#define INITIAL 17
#else
#define INITIAL 31
#endif
__declspec(thread) static volatile DWORD value = INITIAL;
__declspec(thread) static volatile DWORD uninitialized;
static volatile int invalid;
static volatile DWORD attached, detached;

DWORD _tls_index;
#pragma section(".tls", long, read, write)
#pragma section(".tls$ZZZ", long, read, write)
__declspec(allocate(".tls")) static char tls_begin;
__declspec(allocate(".tls$ZZZ")) static char tls_end;

static void notify(void *image, DWORD reason, void *reserved)
{
    if (reason == 0) return;
    if (reason == 3)
    {
        if (value != INITIAL + 10 || uninitialized != 0) invalid = 1;
        detached++;
        return;
    }
    if (!image || value != INITIAL || uninitialized != 0) invalid = 1;
    value += reason == 1 ? 1 : 10;
    attached++;
#ifdef TLS_DLL
    if (reason == 1) _cputs("DLL TLS callback\n");
#else
    if (reason == 1) _cputs("EXE TLS callback\n");
#endif
}
static const tls_callback callbacks[] = {notify, 0};
const struct {
    const void *raw_begin, *raw_end, *index, *callbacks;
    DWORD zero_fill, characteristics;
} _tls_used = {&tls_begin, &tls_end, &_tls_index, callbacks, 16, 0};

#ifdef TLS_DLL
__declspec(dllexport) DWORD tls_value(void) { return invalid ? 0 : value; }
__declspec(dllexport) DWORD tls_counts(void) { return (attached << 16) | detached; }
int DllMain(void *image, DWORD reason, void *reserved)
{
    if (reason == 1)
    {
        if (invalid || value != INITIAL + 1) return 0;
        _cputs("DllMain after TLS\n");
    }
    if (reason == 2 && (invalid || value != INITIAL + 10)) invalid = 1;
    if (reason == 3 && (invalid || !detached)) invalid = 1;
    return 1;
}
#else
__declspec(dllimport) DWORD tls_value(void);
__declspec(dllimport) DWORD tls_counts(void);
__declspec(dllimport) DWORD RtlFlsAlloc(void (*fn)(void *), DWORD *slot);
__declspec(dllimport) DWORD RtlFlsFree(DWORD slot);
__declspec(dllimport) DWORD RtlFlsGetValue(DWORD slot, void **out);
__declspec(dllimport) DWORD RtlFlsSetValue(DWORD slot, void *data);
static DWORD fls_slot;
static volatile DWORD fls_callback_value;
static void fls_callback(void *data) { fls_callback_value = (DWORD)(SIZE_T)data; }
static DWORD worker(void *arg)
{
    if (invalid || value != INITIAL + 10 || tls_value() != 27 || uninitialized) return 7;
    void *seen = (void *)1;
    if (RtlFlsSetValue(fls_slot,0) || RtlFlsGetValue(fls_slot,&seen) || seen ||
        RtlFlsSetValue(fls_slot,(void *)99)) return 8;
    _cputs("Child thread TLS is fresh\n");
    return 42;
}
void start(void)
{
    if (invalid || value != INITIAL + 1 || tls_value() != 18 || uninitialized || attached != 1)
        ExitProcess(1);
    if (GetCommandLineW()[0] != '!')
    {
        DWORD code;
        void *seen = 0;
        if (RtlFlsAlloc(fls_callback,&fls_slot) || RtlFlsSetValue(fls_slot,(void *)77)) ExitProcess(3);
        value = 99;
        HANDLE thread = CreateThread(0, 0, worker, 0, 0, 0);
        if (!thread || WaitForSingleObject(thread, 5000) || !GetExitCodeThread(thread, &code) ||
            code != 42 || !CloseHandle(thread) || invalid || value != 99 || tls_value() != 18 ||
            attached != 2 || detached != 1 || tls_counts() != 0x20001)
            ExitProcess(2);
        if (fls_callback_value != 99 || RtlFlsGetValue(fls_slot,&seen) || seen != (void *)77 ||
            RtlFlsFree(fls_slot) || fls_callback_value != 77) ExitProcess(4);
    }
    _cputs("TLS verified\n");
    ExitProcess(42);
}
#endif

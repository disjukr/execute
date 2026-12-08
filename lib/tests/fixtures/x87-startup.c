typedef unsigned char BYTE;
typedef unsigned short USHORT;
typedef unsigned ULONG;
typedef unsigned long long U64;
typedef void *HANDLE;
#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) ExitProcess(ULONG);
IMPORT(HANDLE) CreateThread(void *, U64, ULONG (*)(void *), void *, ULONG, ULONG *);
IMPORT(ULONG) WaitForSingleObject(HANDLE, ULONG);
IMPORT(int) GetExitCodeThread(HANDLE, ULONG *);
IMPORT(int) CloseHandle(HANDLE);

typedef struct __declspec(align(16)) {
    USHORT control, status;
    BYTE tag;
    BYTE padding[27];
    U64 st0Significand;
    USHORT st0Exponent;
    BYTE remaining[470];
} FpImage;
_Static_assert(sizeof(FpImage) == 512, "FXSAVE image size");
_Static_assert(__builtin_offsetof(FpImage, st0Significand) == 32, "FXSAVE register offset");

static ULONG check_startup(void)
{
    FpImage before, pushed, after;
    // Do not execute FNINIT: the first use must see the thread-start state.
    __asm__ volatile("fxsave %0; fld1; fxsave %1; fstp %%st(0); fxsave %2"
                     : "=m"(before), "=m"(pushed), "=m"(after) : : "st", "memory");
    if (before.control != 0x037f || before.status || before.tag) return 1;
    if ((pushed.status & 0x38ff) != 0x3800 || pushed.tag != 0x80 ||
        pushed.st0Significand != 0x8000000000000000ull || pushed.st0Exponent != 0x3fff) return 2;
    if (after.status & 0x38ff || after.tag) return 3;
    return 42;
}

static ULONG worker(void *arg)
{
    (void)arg;
    return check_startup();
}

void start(void)
{
    ExitProcess(check_startup());
}

void threaded_start(void)
{
    ULONG code = 0;
    HANDLE handle = CreateThread(0, 0, worker, 0, 0, 0);
    if (!handle || WaitForSingleObject(handle, 5000) ||
        !GetExitCodeThread(handle, &code) || !CloseHandle(handle)) ExitProcess(4);
    ExitProcess(code);
}

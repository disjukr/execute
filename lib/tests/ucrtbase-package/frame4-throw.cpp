extern "C" __declspec(dllimport) __declspec(noreturn) void __stdcall ExitProcess(unsigned);
extern "C" __declspec(dllimport) const wchar_t * __stdcall GetCommandLineW();

struct bounds_error
{
    unsigned code;
};

static unsigned destroyed;

struct guard
{
    ~guard() { ++destroyed; }
};

__declspec(noinline) static void fail(bool bounds)
{
    guard cleanup;
    if (bounds) throw bounds_error{0x8000000b};
    throw 17;
}

extern "C" void start()
{
    if (GetCommandLineW()[0]==L'x') fail(true);
    int number=0;
    try {
        fail(false);
    } catch (int value) {
        number=value;
    }
    unsigned status=0;
    try {
        fail(true);
    } catch (const bounds_error &error) {
        status=error.code;
    }
    ExitProcess(number==17 && status==0x8000000b && destroyed==2 ? 42 : 11);
}

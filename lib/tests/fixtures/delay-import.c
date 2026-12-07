/* A real LLD /delayload image, using Wine's equivalent of the operating-system
 * delay resolver via the helper thunk. No startup import of delay-target.dll. */
#ifdef BUILD_DELAY_DLL
int _cputs(const char *);
int DllMain(void *module, unsigned reason, void *reserved)
{
#ifdef PACKAGE_COPY
    if (reason == 1) _cputs("package target attached\n");
#else
    if (reason == 1) _cputs("delay target attached\n");
#endif
    return 1;
}

int delay_by_name(int n) { return n + 40; }
int delay_by_ordinal(int n) { return n + 70; }
#elif defined(BUILD_DLL_SEARCH)
typedef unsigned long DWORD;
__declspec(dllimport) int parent_delay(void);
__declspec(dllimport) void ExitProcess(unsigned);
__declspec(dllimport) int _cputs(const char *);
__declspec(dllimport) void *LoadLibraryW(const unsigned short *);
__declspec(dllimport) void *CreateFileW(const unsigned short *, DWORD, DWORD, void *, DWORD, DWORD, void *);
__declspec(dllimport) int ReadFile(void *, void *, DWORD, DWORD *, void *);
__declspec(dllimport) int CloseHandle(void *);
void start(void)
{
    char byte = 0;
    DWORD count = 0;
    void *file = CreateFileW(L"neighbor.dat", 0x80000000, 3, 0, 3, 0, 0);
    if (file == (void *)-1 || !ReadFile(file, &byte, 1, &count, 0)) ExitProcess(1);
    CloseHandle(file);
    if (count != 1 || byte != 'C') ExitProcess(2);
    _cputs("data read used cwd\n");
    if (parent_delay() != 42) ExitProcess(3);
    if (!LoadLibraryW(L"dynamic-target")) ExitProcess(4);
    if (!LoadLibraryW(L"C:\\explicit\\dynamic-target.dll")) ExitProcess(5);
    ExitProcess(0);
}
#elif defined(BUILD_DELAY_HOST)
__declspec(dllimport) int parent_delay(void);
__declspec(dllimport) void ExitProcess(unsigned);
__declspec(dllimport) int _cputs(const char *);
void start(void)
{
    _cputs("before parent delay\n");
    ExitProcess(parent_delay() == 42 ? 0 : 2);
}
#else
typedef int (*delay_proc)(int);
extern char __ImageBase;
__declspec(dllimport) int delay_by_name(int);
__declspec(dllimport) int delay_by_ordinal(int);
__declspec(dllimport) void ExitProcess(unsigned);
__declspec(dllimport) const unsigned short *GetCommandLineW(void);
__declspec(dllimport) int _cputs(const char *);
#if defined(CRT_STYLE_DELAY)
__declspec(dllimport) void *LoadLibraryA(const char *);
__declspec(dllimport) delay_proc GetProcAddress(void *, const char *);
#else
__declspec(dllimport) delay_proc ResolveDelayLoadedAPI(void *, const void *,
                      delay_proc (*)(unsigned, const void *),
                      delay_proc (*)(const char *, const char *), delay_proc *, unsigned);
#endif

static int replacement(int n) { return n + 88; }
static delay_proc failed(unsigned reason, const void *failure)
{
    return (reason == 4 && failure) ? replacement : 0;
}

static unsigned mode(void)
{
    const unsigned short *cmd = GetCommandLineW();
    /* The direct runtime tests pass a bare mode; the browser supplies argv[0]. */
    unsigned length = 0;
    while (cmd[length]) ++length;
    return (length == 1 || (length >= 2 && cmd[length - 2] == ' ')) ? cmd[length - 1] : 0;
}

delay_proc __delayLoadHelper2(const void *desc, delay_proc *slot)
{
#ifdef CRT_STYLE_DELAY
    const unsigned *directory = desc;
    void **module = (void **)(&__ImageBase + directory[2]);
    if (!*module) *module = LoadLibraryA(&__ImageBase + directory[1]);
    if (!*module) return 0;
    const delay_proc *iat = (delay_proc *)(&__ImageBase + directory[3]);
    const unsigned long long *lookup = (const void *)(&__ImageBase + directory[4]);
    unsigned long long hint = lookup[slot - iat];
    const char *symbol = hint >> 63 ? (const char *)(hint & 65535) : &__ImageBase + hint + 2;
    delay_proc proc = GetProcAddress(*module, symbol);
    if (proc) *slot = proc;
    return proc;
#else
    return ResolveDelayLoadedAPI(&__ImageBase, desc, mode() == 'h' ? failed : 0, 0, slot, 0);
#endif
}

#ifdef BUILD_DELAY_PARENT
int DllMain(void *module, unsigned reason, void *reserved)
{
    if (reason == 1) _cputs("delay parent attached\n");
    return 1;
}
__declspec(dllexport) int parent_delay(void) { return delay_by_name(2); }
#elif !defined(BUILD_DELAY_HELPER)
void start(void)
{
    unsigned test = mode();
    _cputs("before delay\n");
    if (test == 'n') ExitProcess(0);
    int first = delay_by_name(2);
    if (test == 'h') ExitProcess(first == 90 ? 0 : 1);
    if (first != 42 || delay_by_name(3) != 43 || delay_by_ordinal(4) != 74) ExitProcess(2);
    _cputs("after delay\n");
    ExitProcess(0);
}
#endif
#endif

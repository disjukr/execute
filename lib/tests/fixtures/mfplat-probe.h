/* Exercise the deferred Media Foundation DLL without any host codecs. */
static __attribute__((noinline)) void check_media_timing(void)
{
    static const struct { UINT32 n,d; UINT64 ticks; } rate[]={
        {0,0,0}, {1,0,0}, {0,1,0}, {24,1,416667}, {48,2,416667},
        {24000,1001,417188}, {30000,1001,333667}, {60000,1001,166833},
        {120000,1001,83417}, {7,2,2857143}, {256,1,39063}, {512,1,19531},
        {1,0xffffffff,42949672950000000ULL}, {0xffffffff,0xffffffff,10000000},
    };
    static const struct { UINT64 ticks; UINT32 n,d; } duration[]={
        {0,0,0}, {416667,24,1}, {417188,24000,1001}, {166833,60000,1001},
        {333303,30,1}, {333302,5000000,166651}, {333697,30000,1001},
        {333698,5000000,166849}, {83417,10000000,83417}, {999999999999ULL,1,10},
    };
    HMODULE lib=LoadLibraryW(L"mfplat.dll");
    if (!lib) ExitProcess(1600);
    HRESULT (WINAPI *to_time)(UINT32,UINT32,UINT64 *)=(void *)required(lib,"MFFrameRateToAverageTimePerFrame");
    HRESULT (WINAPI *to_rate)(UINT64,UINT32 *,UINT32 *)=(void *)required(lib,"MFAverageTimePerFrameToFrameRate");
    LONGLONG (WINAPI *clock_time)(void)=(void *)required(lib,"MFGetSystemTime");
    for (DWORD i=0;i<sizeof(rate)/sizeof(*rate);i++)
    {
        UINT64 ticks=~0ULL;
        if (to_time(rate[i].n,rate[i].d,&ticks)!=S_OK || ticks!=rate[i].ticks) ExitProcess(1601);
    }
    for (DWORD i=0;i<sizeof(duration)/sizeof(*duration);i++)
    {
        UINT32 n=~0U,d=~0U;
        if (to_rate(duration[i].ticks,&n,&d)!=S_OK || n!=duration[i].n || d!=duration[i].d)
            ExitProcess(1602);
    }
    LARGE_INTEGER frequency,before,after;
    if (!QueryPerformanceFrequency(&frequency) || !frequency.QuadPart || !QueryPerformanceCounter(&before))
        ExitProcess(1603);
    LONGLONG a=clock_time(),b=clock_time();
    if (!QueryPerformanceCounter(&after) || a>b ||
        a<before.QuadPart/frequency.QuadPart*10000000 + before.QuadPart%frequency.QuadPart*10000000/frequency.QuadPart ||
        b>after.QuadPart/frequency.QuadPart*10000000 + after.QuadPart%frequency.QuadPart*10000000/frequency.QuadPart)
        ExitProcess(1604);
    FreeLibrary(lib);
}

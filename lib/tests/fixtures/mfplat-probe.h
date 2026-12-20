/* Exercise the deferred Media Foundation DLL without any host codecs. */
#include <mfobjects.h>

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

static __attribute__((noinline)) void check_media_buffers(void)
{
    static const GUID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const GUID other={0x1111};
    static const DWORD alignments[]={0,1,3,7,15,31,63,127,255,511,1023,2047,4095};
    HMODULE lib=LoadLibraryW(L"mfplat.dll");
    HRESULT (WINAPI *create)(DWORD,IMFMediaBuffer **)=(void *)required(lib,"MFCreateMemoryBuffer");
    HRESULT (WINAPI *aligned)(DWORD,DWORD,IMFMediaBuffer **)=(void *)required(lib,"MFCreateAlignedMemoryBuffer");
    HRESULT (WINAPI *wrap)(IMFMediaBuffer *,DWORD,DWORD,IMFMediaBuffer **)=(void *)required(lib,"MFCreateMediaBufferWrapper");
    IMFMediaBuffer *parent,*view,*part;
    BYTE *bytes,*p;
    DWORD maximum,length;
    void *obj;

    if (create(32,NULL)!=E_POINTER || create(0,&parent)!=S_OK || !parent ||
        IMFMediaBuffer_GetMaxLength(parent,&maximum)!=S_OK || maximum ||
        IMFMediaBuffer_SetCurrentLength(parent,1)!=E_INVALIDARG || IMFMediaBuffer_Release(parent))
        ExitProcess(1610);
    for (unsigned i=0;i<sizeof(alignments)/sizeof(*alignments);i++)
    {
        if (aligned(47,alignments[i],&parent)!=S_OK || !parent ||
            IMFMediaBuffer_Lock(parent,&bytes,&maximum,&length)!=S_OK || !bytes ||
            ((ULONG_PTR)bytes&alignments[i]) || maximum!=47 || length ||
            IMFMediaBuffer_SetCurrentLength(parent,48)!=E_INVALIDARG ||
            IMFMediaBuffer_Unlock(parent)!=S_OK || IMFMediaBuffer_Release(parent)) ExitProcess(1611);
    }
    if (aligned(MAXDWORD,511,&parent)!=E_OUTOFMEMORY || parent ||
        aligned(1,MAXDWORD,&parent)!=E_OUTOFMEMORY || parent ||
        create(32,&parent)!=S_OK || !parent ||
        IMFMediaBuffer_QueryInterface(parent,&unknown,NULL)!=E_POINTER ||
        IMFMediaBuffer_QueryInterface(parent,&unknown,&obj)!=S_OK || obj!=parent ||
        IMFMediaBuffer_Release(parent)!=1 ||
        IMFMediaBuffer_QueryInterface(parent,&other,&obj)!=E_NOINTERFACE || obj) ExitProcess(1612);
    if (IMFMediaBuffer_Lock(parent,NULL,NULL,NULL)!=E_INVALIDARG ||
        IMFMediaBuffer_Lock(parent,&bytes,NULL,NULL)!=S_OK) ExitProcess(1613);
    for (DWORD i=0;i<32;i++) bytes[i]=100+i;
    if (IMFMediaBuffer_Unlock(parent)!=S_OK || IMFMediaBuffer_SetCurrentLength(parent,19)!=S_OK)
        ExitProcess(1614);
    if (wrap(parent,0,4,NULL)!=E_POINTER || SUCCEEDED(wrap(NULL,0,4,&view)) || view ||
        SUCCEEDED(wrap(parent,2,18,&view)) || view || SUCCEEDED(wrap(parent,20,0,&view)) || view ||
        SUCCEEDED(wrap(parent,MAXDWORD,2,&view)) || view || SUCCEEDED(wrap(parent,1,MAXDWORD,&view)) || view ||
        wrap(parent,19,0,&view)!=S_OK || !view || IMFMediaBuffer_GetMaxLength(view,&length)!=S_OK ||
        length || IMFMediaBuffer_Release(view)) ExitProcess(1615);
    if (wrap(parent,2,11,&view)!=S_OK || !view ||
        IMFMediaBuffer_Lock(view,&p,&maximum,&length)!=S_OK || p!=bytes+2 ||
        length!=11 || maximum!=11 || p[0]!=102 || p[10]!=112) ExitProcess(1616);
    p[1]=42;
    if (IMFMediaBuffer_Unlock(view)!=S_OK || IMFMediaBuffer_SetCurrentLength(view,3)!=S_OK ||
        IMFMediaBuffer_SetCurrentLength(view,12)!=E_INVALIDARG ||
        IMFMediaBuffer_GetCurrentLength(parent,&length)!=S_OK || length!=19 ||
        IMFMediaBuffer_Lock(parent,&p,NULL,NULL)!=S_OK || p[3]!=42 ||
        IMFMediaBuffer_Unlock(parent)!=S_OK) ExitProcess(1617);
    if (wrap(view,1,2,&part)!=S_OK || !part || IMFMediaBuffer_SetCurrentLength(parent,1)!=S_OK ||
        IMFMediaBuffer_Release(parent)!=1 || IMFMediaBuffer_Release(view)!=1) ExitProcess(1618);
    if (IMFMediaBuffer_Lock(part,&p,&maximum,&length)!=S_OK || p[0]!=42 || p[1]!=104 ||
        maximum!=2 || length!=2 || IMFMediaBuffer_Unlock(part)!=S_OK || IMFMediaBuffer_Release(part))
        ExitProcess(1619);
    FreeLibrary(lib);
}

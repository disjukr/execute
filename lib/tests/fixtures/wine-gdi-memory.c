#include <windows.h>
#include <intrin.h>
#include <winternl.h>
#include <limits.h>

__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);
__declspec(dllimport) HGDIOBJ WINAPI NtGdiSelectBitmap(HDC,HGDIOBJ);
__declspec(dllimport) HBITMAP WINAPI NtGdiCreateDIBSection(HDC,HANDLE,DWORD,const BITMAPINFO *,
                                                          UINT,UINT,ULONG,ULONG_PTR,void **);

__declspec(dllimport) INT WINAPI GetDCDpiScaleValue(HDC);
__declspec(dllimport) HBITMAP WINAPI CreateDPIScaledDIBSection(HDC,const BITMAPINFO *,UINT,
                                                              void **,HANDLE,DWORD,DWORD);

#define CHECK(test, code) do { if (!(test)) return (code); } while (0)

#ifdef EXECUTE_PROCESS_WORKER_TEST
__declspec(dllimport) HDC WINAPI NtGdiCreateCompatibleDC(HDC);
__declspec(dllimport) BOOL WINAPI NtGdiGetDCDword(HDC,UINT,DWORD *);
static volatile LONG start_probe;
static DWORD WINAPI denied_thread(void *arg)
{
    HDC owner_dc=arg;
    CHECK(GetObjectType(owner_dc)==OBJ_MEMDC,60); /* Same guest PEB/table, but distinct TID. */
    for (int i=0;i<100000 && start_probe!=2;++i) {
        DWORD result=0x11223344;
        void *bits=(void *)(ULONG_PTR)0x1234;
        CHECK(!NtGdiCreateCompatibleDC(NULL) && !NtGdiDeleteObjectApp(owner_dc) &&
              !NtGdiSelectBitmap(owner_dc,NULL) &&
              !NtGdiCreateDIBSection(owner_dc,NULL,0,NULL,DIB_RGB_COLORS,0,0,0,&bits) &&
              bits==(void *)(ULONG_PTR)0x1234 &&
              !NtGdiGetDCDword(owner_dc,0x45584401u,&result) && result==0x11223344,61);
        if (!i) _InterlockedExchange(&start_probe,1);
    }
    CHECK(start_probe==2,61);
    return 42;
}

static int test_worker(HDC dc)
{
    HANDLE thread=CreateThread(NULL,0,denied_thread,dc,0,NULL);
    CHECK(thread,62);
    for (int i=0;i<80 && !start_probe;++i)
        CHECK(WaitForSingleObject(thread,50)==WAIT_TIMEOUT,62);
    CHECK(start_probe==1,62);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=32,
        .biHeight=32,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    /* Repeated VM writer transitions overlap a real sibling's allowed reads
       and denied operations; do not hold a reader lease waiting for its reply. */
    for (int i=0;i<16;++i) {
        void *pixels=NULL;
        HBITMAP h=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0,0);
        CHECK(h && pixels && NtGdiDeleteObjectApp(h),63);
    }
    _InterlockedExchange(&start_probe,2);
    DWORD code=0;
    CHECK(WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
        GetExitCodeThread(thread,&code) && CloseHandle(thread) && start_probe,64);
    CHECK(code==42 && GetDCDpiScaleValue(dc)==1 && DeleteDC(dc),65);

    /* A new process within the same broker gets no table or association. */
    WCHAR args[]=L"gdi-worker.exe |p";
    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION child;
    CHECK(CreateProcessW(L"C:\\ExecuteWineGui\\gdi-worker.exe",args,
        NULL,NULL,FALSE,0,NULL,NULL,&startup,&child),66);
    CHECK(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0 &&
        GetExitCodeProcess(child.hProcess,&code) && CloseHandle(child.hThread) &&
        CloseHandle(child.hProcess),67);
    CHECK(code==42,68);
    return 42;
}
#endif

static int test_dpi(HDC dc,HGDIOBJ stock,const unsigned char *entries,int scale)
{
    /* Exact pinned Wine memory DC_ATTR vis_rect, at offset 72. */
    CHECK(entries,43);
    const unsigned char *attr=*(const unsigned char *const *)(entries+24*LOWORD(dc)+16);
    CHECK(attr,43);
    const LONG *view=(const LONG *)(attr+72);
    const LONG dx=scale==2 ? 4 : 1;
    CHECK(view[2]==dx && view[3]==dx,43);
    CHECK(GetDCDpiScaleValue(dc)==scale && GetDCDpiScaleValue(NULL)==1 &&
          !GetDCDpiScaleValue((HDC)(ULONG_PTR)0x1234) && !GetDCDpiScaleValue((HDC)stock),44);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=32,
        .biHeight=-32,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    for (int i=0;i<2;++i) {
        void *bits=NULL;
        HBITMAP scaled=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0,i);
        CHECK(scaled && bits && GetObjectType(scaled)==OBJ_BITMAP,45);
        const LONG edge=32*scale, last=edge*edge-1;
        DWORD *pixels=bits;
        CHECK(!pixels[0] && !pixels[last],46);
        pixels[0]=0x11223344;
        pixels[last]=0xffeeaabb;
        HGDIOBJ previous=SelectObject(dc,scaled);
        CHECK(previous && GetObjectType(previous)==OBJ_BITMAP &&
              ((previous==stock)==(scale==1)),47);
        CHECK(view[2]==edge && view[3]==edge && pixels[0]==0x11223344 &&
              pixels[last]==0xffeeaabb,48);
        CHECK(SelectObject(dc,previous)==scaled && GetDCDpiScaleValue(dc)==scale &&
              view[2]==dx && view[3]==dx && NtGdiDeleteObjectApp(scaled),49);
        info.bmiHeader.biHeight=32;
    }
    void *invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDPIScaledDIBSection((HDC)(ULONG_PTR)0x1234,&info,DIB_RGB_COLORS,
                                    &invalid,NULL,0,0) && !invalid,50);
    if (scale==2) {
        info.bmiHeader.biWidth=LONG_MAX;
        CHECK(!CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,NULL,0,0) &&
              !invalid && __readgsdword(0x68)==ERROR_ARITHMETIC_OVERFLOW,51);
    }
    CHECK(DeleteDC(dc) && !GetDCDpiScaleValue(dc),52);
    return 42;
}

int start(void)
{
    PPEB peb=(PPEB)(ULONG_PTR)__readgsqword(0x60);
    const WCHAR *cmd=peb->ProcessParameters->CommandLine.Buffer;
    while (*cmd && *cmd!='|') ++cmd;
    const WCHAR mode=*cmd=='|' ? cmd[1] : 0;
#ifdef EXECUTE_PROCESS_WORKER_TEST
    if (mode=='p') return *(void *const *)((const char *)peb+0xf8) ? 69 : 42;
#endif
    HDC foreign=NULL;
    HBITMAP foreign_bitmap=NULL;
    if (mode=='x') {
        ULONG_PTR dc_value=0, bitmap_value=0;
        for (cmd+=2; *cmd>='0' && *cmd<='9'; ++cmd) dc_value=dc_value*10+*cmd-'0';
        CHECK(*cmd==',',40);
        for (++cmd; *cmd>='0' && *cmd<='9'; ++cmd) bitmap_value=bitmap_value*10+*cmd-'0';
        foreign=(HDC)dc_value;
        foreign_bitmap=(HBITMAP)bitmap_value;
    }
    HDC dc=CreateCompatibleDC(NULL);
    CHECK(dc,1);
    if (mode=='e') return (DWORD)(ULONG_PTR)dc;
#ifdef EXECUTE_PROCESS_WORKER_TEST
    if (mode=='w') return test_worker(dc);
#endif
    CHECK(GetObjectType(dc)==OBJ_MEMDC && GetMapMode(dc)==MM_TEXT,2);
    HGDIOBJ stock=GetStockObject(20); /* pinned Wine DEFAULT_BITMAP */
    CHECK(stock && GetObjectType(stock)==OBJ_BITMAP && LOWORD(stock)==52,3);
    const unsigned char *entries=*(void *const *)((const char *)peb+0xf8);
    if (mode=='s' || mode=='d') return test_dpi(dc,stock,entries,mode=='s' ? 2 : 1);
    void *table=(void *)entries;
    SIZE_T size=4096;
    ULONG old=0;
    CHECK(table && NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&table,&size,PAGE_READWRITE,&old)<0,4);
    CHECK(!foreign || (foreign!=dc && !CreateCompatibleDC(foreign) &&
          !NtGdiDeleteObjectApp(foreign) && !entries[24*LOWORD(foreign)+14]),5);
    CHECK(!CreateCompatibleDC((HDC)(ULONG_PTR)0x1234) && NtGdiDeleteObjectApp(stock),6);
    HDC child=CreateCompatibleDC(dc);
    CHECK(child && child!=dc && GetObjectType(child)==OBJ_MEMDC && GetMapMode(child)==MM_TEXT,7);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,
        .biHeight=-2,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *pixels=NULL,*other_pixels=NULL;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    CHECK(dib && pixels && GetObjectType(dib)==OBJ_BITMAP,20);
    if (mode=='b') return (DWORD)(ULONG_PTR)dib;
    CHECK(!foreign_bitmap || (foreign_bitmap!=dib && !NtGdiSelectBitmap(dc,foreign_bitmap) &&
          !NtGdiDeleteObjectApp(foreign_bitmap) && !entries[24*LOWORD(foreign_bitmap)+14]),41);
    info.bmiHeader.biHeight=2;
    HBITMAP other=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,&other_pixels,NULL,0);
    CHECK(other && other!=dib && other_pixels && other_pixels!=pixels,21);
    DWORD *dst=pixels,*other_dst=other_pixels;
    CHECK(!dst[0] && !dst[5] && !other_dst[0] && !other_dst[5],22);
    dst[0]=0x11223344;
    dst[5]=0xaabbccdd;
    other_dst[0]=0xdeadbeef;
    CHECK(SelectObject(dc,dib)==stock && NtGdiSelectBitmap(dc,dib)==dib &&
          !NtGdiSelectBitmap(child,dib),23);
    CHECK(dst[0]==0x11223344 && dst[5]==0xaabbccdd &&
          other_dst[0]==0xdeadbeef && !other_dst[5],24);
    CHECK(NtGdiDeleteObjectApp(dib) && entries[24*LOWORD(dib)+14] &&
          dst[5]==0xaabbccdd,25);
    CHECK(SelectObject(dc,stock)==dib && !entries[24*LOWORD(dib)+14] &&
          !NtGdiDeleteObjectApp(dib),26);
    SIZE_T released_size=4096;
    CHECK(NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&pixels,&released_size,PAGE_READWRITE,&old)<0,27);

    CHECK(SelectObject(child,other)==stock && NtGdiDeleteObjectApp(other) &&
          DeleteDC(child) && !entries[24*LOWORD(other)+14] &&
          !NtGdiDeleteObjectApp(other),28);
    child=CreateCompatibleDC(dc);
    CHECK(child,29);

    void *invalid=(void *)(ULONG_PTR)1;
    CHECK(!NtGdiCreateDIBSection(dc,NULL,0,&info,DIB_RGB_COLORS,0,0x10,0,&invalid) &&
          !invalid,30); /* Explicitly not the native DPI-scaled contract. */
    invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,(HANDLE)(ULONG_PTR)1,0) &&
          !invalid,31); /* Shared section mappings are intentionally out of scope. */
    info.bmiHeader.biHeight=0;
    invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,NULL,0) && !invalid,32);
    CHECK(DeleteDC(dc) && !entries[24*LOWORD(dc)+14] && !NtGdiDeleteObjectApp(dc) &&
          !CreateCompatibleDC(dc),8);
    HDC recycled=CreateCompatibleDC(child);
    CHECK(recycled && recycled!=dc && LOWORD(recycled)==LOWORD(dc) &&
          GetObjectType(recycled)==OBJ_MEMDC && !NtGdiDeleteObjectApp(dc),9);
    CHECK(DeleteDC(child) && DeleteDC(recycled) && !entries[24*LOWORD(recycled)+14],10);
    CHECK(GetStockObject(20)==stock && GetObjectType(stock)==OBJ_BITMAP,11);
    return 42;
}

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mmsystem.h>

void start(void)
{
    struct { STARTUPINFOW info; DWORD end; } data;
    data.end=42;
    GetStartupInfoW(&data.info);
    if (data.info.cb!=68 || data.end!=42) ExitProcess(1);
    HMODULE base=LoadLibraryW(L"kernelbase.dll"),kernel=GetModuleHandleW(L"kernel32.dll");
    if (!base || !kernel || base==kernel || GetModuleHandleW(L"KERNELBASE.DLL")!=base) ExitProcess(30);
    DWORD (WINAPI *process_id)(void)=(void *)GetProcAddress(base,"GetCurrentProcessId");
    if (!process_id || process_id()!=GetCurrentProcessId() ||
        GetProcAddress(base,"GetSystemWow64Directory2W")!=GetProcAddress(kernel,"GetSystemWow64Directory2W") ||
        !GetProcAddress(base,"GetSystemWow64Directory2W") || !GetProcAddress(base,"RegOpenKeyExW") ||
        !FreeLibrary(base)) ExitProcess(31);
    int argc=0;
    WCHAR **args=CommandLineToArgvW(L"\"a b\" \"\" c\\\"d",&argc);
    if (!args || argc!=3 || args[3] || args[0][1]!=' ' || *args[1] ||
        args[2][1]!='"' || args[2][2]!='d' || LocalFree(args)) ExitProcess(2);
    HMODULE argv=LoadLibraryW(L"api-ms-win-core-commandlinetoargv-l1-1-0.dll");
    LPWSTR *(WINAPI *parse)(LPCWSTR,int *)=(void *)GetProcAddress(argv,"CommandLineToArgvW");
    if (!argv || !parse) ExitProcess(23);
    args=parse(L"",&argc);
    FreeLibrary(argv);
    if (!args || argc!=1 || args[1] || !*args[0] || LocalFree(args)) ExitProcess(3);
    TIMECAPS caps;
    if (timeGetDevCaps(&caps,sizeof(caps)-1)!=TIMERR_NOCANDO ||
        timeGetDevCaps(&caps,sizeof(caps)) || caps.wPeriodMin!=1 || caps.wPeriodMax!=65535 ||
        timeBeginPeriod(0)!=TIMERR_NOCANDO || timeEndPeriod(65536)!=TIMERR_NOCANDO ||
        timeBeginPeriod(1) || timeEndPeriod(1)) ExitProcess(4);
    BYTE *p=LocalAlloc(LPTR,16);
    if (!p || p[7]) ExitProcess(5);
    p[7]=42;
    p=LocalReAlloc(p,128,LMEM_MOVEABLE);
    if (!p || LocalSize(p)<128 || p[7]!=42 || LocalFree(p)) ExitProcess(6);
    char riff[]="RIFF\x10\0\0\0WAVEdata\x04\0\0\0abcd";
    MMIOINFO info={.fccIOProc=FOURCC_MEM,.pchBuffer=riff,.cchBuffer=sizeof(riff)-1};
    HMMIO stream=mmioOpenW(NULL,&info,MMIO_READWRITE);
    MMCKINFO wave={.fccType=mmioFOURCC('W','A','V','E')},chunk={.ckid=mmioFOURCC('d','a','t','a')};
    if (!stream || mmioDescend(stream,&wave,NULL,MMIO_FINDRIFF) ||
        mmioDescend(stream,&chunk,&wave,MMIO_FINDCHUNK) || chunk.cksize!=4) ExitProcess(7);
    char dest[4];
    if (mmioRead(stream,dest,4)!=4 || dest[0]!='a' || dest[3]!='d' ||
        mmioSeek(stream,-1,2)!=23 || mmioWrite(stream,"e",1)!=1 ||
        mmioAscend(stream,&chunk,0) || mmioClose(stream,0) || riff[23]!='e') ExitProcess(8);
    SHFILEOPSTRUCTW remove={.wFunc=FO_DELETE,.pFrom=L"temp.tmp\0"};
    if (SHFileOperationW(&remove)!=ERROR_CANCELLED || !remove.fAnyOperationsAborted) ExitProcess(9);
    remove.fFlags=FOF_NOCONFIRMATION|FOF_SILENT;
    remove.pFrom=L"";
    if (SHFileOperationW(&remove) || remove.fAnyOperationsAborted) ExitProcess(10);
    WCHAR path[MAX_PATH];
    char ansi[MAX_PATH];
    path[0]='!';
    UINT needed=GetSystemWow64DirectoryW(NULL,0);
    if (needed!=20 || GetSystemWow64DirectoryW(path,needed-1)!=needed || path[0]!='!' ||
        GetSystemWow64DirectoryW(path,needed)!=needed-1 || lstrcmpiW(path,L"C:\\windows\\syswow64"))
        ExitProcess(12);
    if (GetSystemWow64DirectoryA(ansi,MAX_PATH)!=needed-1 || lstrcmpiA(ansi,"C:\\windows\\syswow64"))
        ExitProcess(13);
    if (SHGetFolderPathW(NULL,CSIDL_WINDOWS|CSIDL_FLAG_DONT_VERIFY,NULL,SHGFP_TYPE_CURRENT,path)!=S_OK ||
        !*path || !SHGetSpecialFolderPathW(NULL,path,CSIDL_WINDOWS|CSIDL_FLAG_DONT_VERIFY,FALSE) || !*path)
        ExitProcess(11);
    ExitProcess(42);
}

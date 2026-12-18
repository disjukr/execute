#include <windows.h>
#include <intrin.h>
#if !defined(MODULE_KIND) || MODULE_KIND==2
#include "wow64-static-tls.h"
#endif

#ifdef MODULE_KIND
__declspec(dllimport) BOOL WINAPI MiniDumpReadDumpStream(void *,DWORD,void **,void **,ULONG *);
static DWORD initialized;
static DWORD *volatile slot=&initialized;
static DWORD *detaches;
BOOL WINAPI DllMain(HMODULE image,DWORD reason,LPVOID reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        if (MODULE_KIND==3 || !!reserved!=(MODULE_KIND==1) ||
            image==(HMODULE)0x400000 || image!=GetModuleHandleW(
              MODULE_KIND==1 ? L"wow-static.dll" : L"wow-dynamic.dll")) return FALSE;
#if MODULE_KIND==2
        if (!static_data() || static_data()[1]!=GetCurrentThreadId() || tls_attach!=1 ||
            DisableThreadLibraryCalls(image)) return FALSE;
#else
        if (!DisableThreadLibraryCalls(image)) return FALSE;
#endif
        *slot=40;
    } else if (reason==DLL_PROCESS_DETACH && detaches) ++*detaches;
    return TRUE;
}
DWORD __cdecl Probe(DWORD add,DWORD *count)
{
#if MODULE_KIND==2
    /* An optional system import must not prevent loading the plugin. */
    if (add==MAXDWORD) return GetLargePageMinimum();
    if (add==MAXDWORD-1) return MiniDumpReadDumpStream(NULL,0,NULL,NULL,NULL);
#endif
    detaches=count;
    return initialized+add;
}
#else
__declspec(dllimport) DWORD __cdecl Probe(DWORD,DWORD *);
__declspec(dllimport) DWORD __cdecl Relay(void);
typedef DWORD (__cdecl *probe_t)(DWORD,DWORD *);
void start(void)
{
    if (!static_data() || static_data()[1]!=GetCurrentThreadId() || tls_attach!=1) ExitProcess(22);
    static_data()[2]=0xfeedface;
    HMODULE main=GetModuleHandleA(NULL),original=GetModuleHandleA("WoW-StAtIc");
    char path[MAX_PATH];
    if (main!=(HMODULE)0x400000 || !original || main==original || Probe(2,NULL)!=42) ExitProcess(1);
    if (Relay()!=GetCurrentProcessId() || GetProcAddress(original,"Cycle") ||
        GetLastError()!=ERROR_PROC_NOT_FOUND) ExitProcess(24);
    if (!GetModuleFileNameA(original,path,sizeof(path)) || path[0]!='C') ExitProcess(2);
    if (GetModuleFileNameA(original,path,4)!=4 || path[3] || GetLastError()!=ERROR_INSUFFICIENT_BUFFER)
        ExitProcess(3);
    probe_t p=(probe_t)GetProcAddress(original,"Probe");
    if (!p || p(3,NULL)!=43 || p!=(probe_t)GetProcAddress(original,MAKEINTRESOURCEA(12))) ExitProcess(4);
    if (GetProcAddress(original,"probe") || GetLastError()!=ERROR_PROC_NOT_FOUND) ExitProcess(5);
    if (LoadLibraryA("wow-absent") || GetLastError()!=ERROR_MOD_NOT_FOUND) ExitProcess(6);
    if (LoadLibraryA("wow-wrong") || GetLastError()!=ERROR_BAD_EXE_FORMAT ||
        GetModuleHandleA("wow-wrong")) ExitProcess(13);
    if (GetModuleHandleW(L"wow-dynamic.dll")) ExitProcess(7);
    if (LoadLibraryExA("wow-dynamic",(HANDLE)1,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        LoadLibraryExW(L"wow-dynamic",NULL,LOAD_WITH_ALTERED_SEARCH_PATH|LOAD_LIBRARY_SEARCH_SYSTEM32) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(14);
    HMODULE extra=LoadLibraryExA("wow-dynamic.dll   ",NULL,LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!extra || extra!=LoadLibraryExW(L"C:\\bin\\wow-dynamic.dll",NULL,LOAD_WITH_ALTERED_SEARCH_PATH) ||
        !FreeLibrary(extra) || !FreeLibrary(extra) || GetModuleHandleW(L"wow-dynamic.dll")) ExitProcess(15);
    if (LoadLibraryExW(L"kernel32",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32)!=GetModuleHandleW(L"kernel32"))
        ExitProcess(16);
    for (int i=0;i<2;i++) {
        DWORD detaches=0;
        HMODULE lib=LoadLibraryW(L"wow-dynamic.dll");
        if (!lib || lib==original || LoadLibraryA("wow-dynamic")!=lib) ExitProcess(8);
        p=(probe_t)GetProcAddress(lib,"Probe");
        if (!p || p(2,&detaches)!=42) ExitProcess(9);
        if (!FreeLibrary(lib) || detaches || GetModuleHandleA("wow-dynamic")!=lib) ExitProcess(10);
        if (!FreeLibrary(lib) || detaches!=1 || GetModuleHandleA("wow-dynamic")) ExitProcess(11);
    }
    HMODULE found;
    p=(probe_t)GetProcAddress(original,"Probe");
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)p,&found) || found!=original) ExitProcess(17);
    if (GetModuleHandleExW(0,L"wow-dynamic",&found) || found || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(18);
    if (!GetModuleHandleExW(0,NULL,&found) || found!=main ||
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           NULL,&found) || found || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(19);
    HMODULE lib=LoadLibraryW(L"wow-dynamic.dll");
    if (!lib || !GetModuleHandleExA(0,"wow-dynamic",&found) || found!=lib || !FreeLibrary(lib) ||
        GetModuleHandleA("wow-dynamic")!=lib || !FreeLibrary(found) || GetModuleHandleA("wow-dynamic"))
        ExitProcess(20);
    if (LoadLibraryA("wow-reject") || GetLastError()!=ERROR_DLL_INIT_FAILED ||
        GetModuleHandleA("wow-reject")) ExitProcess(12);
    /* Resolve a new target lazily. Its DllMain must have run by the time
     * the forwarded function is first called. Both aliases share the DLL. */
    p=(probe_t)GetProcAddress(original,"Dynamic");
    if (!p || p(2,NULL)!=42 || (probe_t)GetProcAddress(original,"Ordinal")!=p) ExitProcess(25);
    lib=LoadLibraryW(L"wow-dynamic.dll");
    if (!lib || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"wow-dynamic.dll",&found) ||
        !FreeLibrary(lib) || !FreeLibrary(found) || GetModuleHandleW(L"wow-dynamic")!=lib)
        ExitProcess(21);
    if (static_data()[2]!=0xfeedface) ExitProcess(23);
    ExitProcess(42);
}
#endif

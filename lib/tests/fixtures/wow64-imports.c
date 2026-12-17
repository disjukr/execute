#include <windows.h>
#include <stddef.h>
#include <delayloadhandler.h>

struct delay_image {
    HMODULE module;
    IMAGE_THUNK_DATA iat[2],names[2];
    char library[16];
    struct { WORD hint; char symbol[24]; } api;
};

static void *WINAPI missing(ULONG reason,DELAYLOAD_INFO *info)
{
    if (reason!=DELAYLOAD_GPA_FAILURE || info->Size!=sizeof(*info) ||
        !info->TargetModuleBase || info->TargetApiDescriptor.ImportDescribedByName ||
        info->TargetApiDescriptor.Description.Ordinal!=0xffff ||
        info->LastError!=0xc0000138) ExitProcess(13);
    return (void *)42;
}

static void delay(void)
{
    void *(WINAPI *resolve)(void *,PCIMAGE_DELAYLOAD_DESCRIPTOR,PDELAYLOAD_FAILURE_DLL_CALLBACK,
        void *,PIMAGE_THUNK_DATA,ULONG)=(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"),"ResolveDelayLoadedAPI");
    static struct delay_image image={.library="kernel32.dll",.api={0,"GetTickCount"}};
    IMAGE_DELAYLOAD_DESCRIPTOR desc={.DllNameRVA=offsetof(struct delay_image,library),
        .ModuleHandleRVA=offsetof(struct delay_image,module),.ImportAddressTableRVA=offsetof(struct delay_image,iat),
        .ImportNameTableRVA=offsetof(struct delay_image,names)};
    image.names[0].u1.AddressOfData=offsetof(struct delay_image,api);
    image.names[1].u1.Ordinal=IMAGE_ORDINAL_FLAG|0xffff;
    void *proc=resolve ? resolve(&image,&desc,missing,NULL,image.iat,0) : NULL;
    if (!proc || !image.module || proc!=(void *)GetProcAddress(image.module,"GetTickCount") ||
        (ULONG_PTR)proc!=image.iat[0].u1.Function) ExitProcess(14);
    if (resolve(&image,&desc,missing,NULL,image.iat+1,0)!=(void *)42 || image.iat[1].u1.Function)
        ExitProcess(15);
    FreeLibrary(image.module);
}

__declspec(dllimport) void * WINAPI Direct3DCreate9(UINT);

void start(void)
{
    if (GetModuleHandleA("d3d9.dll") || LoadLibraryA("d3d9.dll") || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(1);
    if (GetProcAddress(GetModuleHandleA("kernel32.dll"),"GetLargePageMinimum") || GetLastError()!=ERROR_PROC_NOT_FOUND)
        ExitProcess(2);
    if (LoadLibraryW(L"C:\\Windows\\SYSTEM32\\wow64-probe.dll") || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(4);
    switch (*GetCommandLineA()) {
        case 'v': {
            HMODULE version=LoadLibraryW(L"C:\\Windows\\SYSTEM32\\version.dll");
            if (!version || !GetProcAddress(version,"GetFileVersionInfoW")) ExitProcess(8);
            DWORD (WINAPI *wide)(DWORD,WCHAR *,DWORD)=(void *)GetProcAddress(version,"VerLanguageNameW");
            DWORD (WINAPI *ansi)(DWORD,char *,DWORD)=(void *)GetProcAddress(version,"VerLanguageNameA");
            WCHAR w[64];
            char a[64];
            DWORD count=GetLocaleInfoW(0x412,LOCALE_SENGLANGUAGE,NULL,0);
            if (!wide || !ansi || !count || count>64 ||
                wide(0x412,w,64)!=count || w[0]!='K' || w[count-1] ||
                !ansi(0x409,a,64) || a[0]!='E' || ansi(0x409,a,1) ||
                GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(9);
            FreeLibrary(version);
            ExitProcess(42);
        }
        case 's': {
            delay();
            HMODULE lib=LoadLibraryW(L"api-ms-win-core-synch-l1-2-0.dll");
            if (lib!=GetModuleHandleW(L"kernel32.dll") || !GetProcAddress(lib,"Sleep")) ExitProcess(5);
            FreeLibrary(lib);
            ExitProcess(42);
        }
        case 'a': {
            HMODULE lib=LoadLibraryA("api-ms-win-core-winrt-error-l1-1-0");
            if (!lib) ExitProcess(6);
            if (lib==GetModuleHandleA("schema-importer.dll")) ExitProcess(43);
            if (lib==GetModuleHandleA("schema-default.dll")) ExitProcess(42);
            ExitProcess(7);
        }
        case 'd': Direct3DCreate9(32); break;
        case 'o': SysAllocString(L""); break;
        case 'k': GetLargePageMinimum(); break;
        default: ExitProcess(42);
    }
    ExitProcess(3);
}

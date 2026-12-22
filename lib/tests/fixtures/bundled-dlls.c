#define COBJMACROS
#include <windows.h>
#include "desktop-dc-probe.h"
#include "user32-scroll-probe.h"
#include "native-environment.h"
#include <winternl.h>
#include <commctrl.h>
#include <d3d9.h>
#include <ddraw.h>
#include <dxgi.h>
#include <rpc.h>
#include <wincrypt.h>
#include <ncrypt.h>
#include <psapi.h>
#include <shobjidl.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <share.h>
#include <hidsdi.h>

static BOOL CALLBACK resource_name_callback(HMODULE mod,LPCWSTR type,LPWSTR name,LONG_PTR param)
{
    unsigned *seen=(unsigned *)param;
    if (mod!=GetModuleHandleW(NULL) || !FindResourceW(mod,name,type)) ExitProcess(910);
    if (IS_INTRESOURCE(type)) {
        if ((ULONG_PTR)type==10 && (ULONG_PTR)name==201) *seen|=1;
    } else if (!lstrcmpW(type,L"EXECUTETEST") && !IS_INTRESOURCE(name) && !lstrcmpW(name,L"SAMPLE")) {
        *seen|=2;
    }
    return TRUE;
}
static BOOL CALLBACK resource_type_callback(HMODULE mod,LPWSTR type,LONG_PTR param)
{
    if (!EnumResourceNamesW(mod,type,resource_name_callback,param)) ExitProcess(911);
    return TRUE;
}
static BOOL CALLBACK stop_resource_callback(HMODULE mod,LPWSTR type,LONG_PTR param)
{
    ++*(int *)param;
    return FALSE;
}
static void check_resource_enumeration(void)
{
    unsigned seen=0;
    int stops=0;
    MEMORYSTATUS memory;
    GlobalMemoryStatus(&memory);
    if (memory.dwLength!=sizeof(memory) || !memory.dwTotalPhys ||
        !EnumResourceTypesW(NULL,resource_type_callback,(LONG_PTR)&seen) || seen!=3 ||
        EnumResourceTypesW(NULL,stop_resource_callback,(LONG_PTR)&stops) || stops!=1 ||
        EnumResourceNamesW(NULL,L"DOESNOTEXIST",resource_name_callback,(LONG_PTR)&seen) ||
        GetLastError()!=ERROR_RESOURCE_TYPE_NOT_FOUND) ExitProcess(912);
}

static void check_hid(void)
{
    static const GUID hid={0x4d1e55b2,0xf16f,0x11cf,{0x88,0xcb,0x00,0x11,0x11,0x00,0x00,0x30}};
    HMODULE lib=LoadLibraryW(L"hid.dll");
    void (WINAPI *get_guid)(GUID *)=(void *)GetProcAddress(lib,"HidD_GetHidGuid");
    NTSTATUS (WINAPI *caps)(PHIDP_PREPARSED_DATA,PHIDP_CAPS)=(void *)GetProcAddress(lib,"HidP_GetCaps");
    GUID guid={0};
    HIDP_CAPS info;
    if (!lib || !get_guid || !caps || !GetProcAddress(lib,"HidD_GetAttributes") ||
        !GetProcAddress(lib,"HidP_GetUsages")) ExitProcess(1784);
    get_guid(&guid);
    if (memcmp(&guid,&hid,sizeof(hid)) || caps(NULL,&info)!=HIDP_STATUS_INVALID_PREPARSED_DATA)
        ExitProcess(1785);
    FreeLibrary(lib);
}

static void check_multimedia_thread(void)
{
    HMODULE lib=LoadLibraryW(L"avrt.dll");
    HANDLE (WINAPI *join)(LPCWSTR,DWORD *)=(void *)GetProcAddress(lib,"AvSetMmThreadCharacteristicsW");
    BOOL (WINAPI *priority)(HANDLE,int)=(void *)GetProcAddress(lib,"AvSetMmThreadPriority");
    BOOL (WINAPI *revert)(HANDLE)=(void *)GetProcAddress(lib,"AvRevertMmThreadCharacteristics");
    DWORD index=0;
    int previous=GetThreadPriority(GetCurrentThread());
    if (!lib || !join || !priority || !revert || join(L"unknown",&index) ||
        GetLastError()!=ERROR_INVALID_TASK_NAME) ExitProcess(1781);
    HANDLE task=join(L"Pro Audio",&index);
    if (!task || !index || !priority(task,1) || GetThreadPriority(GetCurrentThread())!=1 ||
        !revert(task) || GetThreadPriority(GetCurrentThread())!=previous || revert(task) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(1782);
    task=join(L"Pro Audio",&index);
    if (!task || !revert(task)) ExitProcess(1783);
    FreeLibrary(lib);
}

static void check_drive_and_capture(void)
{
    HMODULE network=LoadLibraryW(L"mpr.dll"),cap=LoadLibraryW(L"avicap32.dll");
    DWORD (WINAPI *connection)(LPCSTR,LPSTR,DWORD *)=(void *)GetProcAddress(network,"WNetGetConnectionA");
    DWORD (WINAPI *user)(LPCWSTR,LPWSTR,DWORD *)=(void *)GetProcAddress(network,"WNetGetUserW");
    HWND (WINAPI *create)(LPCSTR,DWORD,int,int,int,int,HWND,int)=
        (void *)GetProcAddress(cap,"capCreateCaptureWindowA");
    BOOL (WINAPI *describe)(WORD,LPWSTR,int,LPWSTR,int)=(void *)GetProcAddress(cap,"capGetDriverDescriptionW");
    DWORD n=32;
    char remote[32]="local";
    WCHAR name[257];
    if (!network || !cap || !connection || !user || !create || !describe ||
        connection("C:",remote,&n)!=ERROR_NOT_CONNECTED || GetLastError()!=ERROR_NOT_CONNECTED ||
        n!=32 || remote[0]!='l' || connection("..",remote,&n)!=ERROR_BAD_DEVICE) ExitProcess(1723);
    n=257;
    if (user(NULL,name,&n) || !name[0] || !n) ExitProcess(1724);
    if (describe(0,name,257,NULL,0)) ExitProcess(1725);
    HWND hwnd=create("Probe",WS_POPUP,0,0,80,20,NULL,0);
    if (!hwnd || GetWindowTextW(hwnd,name,257)!=5 || lstrcmpW(name,L"Probe") || !DestroyWindow(hwnd))
        ExitProcess(1726);
    FreeLibrary(network);
    FreeLibrary(cap);
}

static void check_storage_provider(void)
{
    HMODULE lib=LoadLibraryW(L"ncrypt.dll");
    SECURITY_STATUS (WINAPI *open_provider)(NCRYPT_PROV_HANDLE *,LPCWSTR,DWORD)=
        (void *)GetProcAddress(lib,"NCryptOpenStorageProvider");
    SECURITY_STATUS (WINAPI *get)(NCRYPT_HANDLE,LPCWSTR,BYTE *,DWORD,DWORD *,DWORD)=
        (void *)GetProcAddress(lib,"NCryptGetProperty");
    SECURITY_STATUS (WINAPI *set)(NCRYPT_HANDLE,LPCWSTR,BYTE *,DWORD,DWORD)=
        (void *)GetProcAddress(lib,"NCryptSetProperty");
    SECURITY_STATUS (WINAPI *release)(NCRYPT_HANDLE)=(void *)GetProcAddress(lib,"NCryptFreeObject");
    NCRYPT_PROV_HANDLE a=0,b=0;
    WCHAR name[64];
    DWORD needed,flags=0;
    BYTE sample[]={42,17,0},out[3]={0};
    if (!lib || !open_provider || !get || !set || !release ||
        open_provider(&a,NULL,0) || !a || open_provider(&b,MS_KEY_STORAGE_PROVIDER,0) || !b || a==b)
        ExitProcess(1720);
    if (get(a,NCRYPT_NAME_PROPERTY,NULL,0,&needed,0) || needed!=sizeof(MS_KEY_STORAGE_PROVIDER) ||
        get(a,NCRYPT_NAME_PROPERTY,(BYTE *)name,1,&needed,0)!=NTE_BUFFER_TOO_SMALL ||
        get(a,NCRYPT_NAME_PROPERTY,(BYTE *)name,sizeof(name),&needed,0) ||
        lstrcmpW(name,MS_KEY_STORAGE_PROVIDER) ||
        get(b,NCRYPT_IMPL_TYPE_PROPERTY,(BYTE *)&flags,sizeof(flags),&needed,0) ||
        flags!=NCRYPT_IMPL_SOFTWARE_FLAG) ExitProcess(1721);
    if (set(a,L"Test",sample,sizeof(sample),0) || !get(b,L"Test",out,sizeof(out),&needed,0) ||
        get(a,L"Test",out,sizeof(out),&needed,0) || needed!=3 || out[0]!=42 || out[1]!=17 ||
        out[2] || release(a) || release(a)!=NTE_INVALID_HANDLE || release(b)) ExitProcess(1722);
    FreeLibrary(lib);
}

static void check_kernelbase_services(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    LCID (WINAPI *get_locale)(void)=(void *)GetProcAddress(kernel,"GetThreadLocale");
    BOOL (WINAPI *set_locale)(LCID)=(void *)GetProcAddress(kernel,"SetThreadLocale");
    INT (WINAPI *normalize)(NORM_FORM,LPCWSTR,INT,LPWSTR,INT)=(void *)GetProcAddress(kernel,"NormalizeString");
    HANDLE (WINAPI *open_event)(DWORD,BOOL,LPCSTR)=(void *)GetProcAddress(kernel,"OpenEventA");
    BOOL (WINAPI *move)(LPCWSTR,LPCWSTR)=(void *)GetProcAddress(kernel,"MoveFileW");
    if (!get_locale || !set_locale || !normalize || !open_event || !move) ExitProcess(311);
    LCID original=get_locale();
    WCHAR text[4];
    if (!set_locale(0x407) || get_locale()!=0x407 || set_locale(0xffffffff) ||
        get_locale()!=0x407 || !set_locale(original)) ExitProcess(312);
    if (normalize(NormalizationC,L"e\x0301",-1,text,4)!=2 || text[0]!=0xe9 || text[1])
        ExitProcess(313);
    BOOL (WINAPI *normalized)(NORM_FORM,LPCWSTR,INT)=(void *)GetProcAddress(kernel,"IsNormalizedString");
    if (!normalized || !normalized(NormalizationC,text,-1) || normalized(NormalizationC,L"e\x0301",2) ||
        !normalized(NormalizationD,L"e\x0301",2) || normalized(NormalizationD,text,1)) ExitProcess(3131);
    UINT (WINAPI *drive)(LPCSTR)=(void *)GetProcAddress(kernel,"GetDriveTypeA");
    if (!drive || drive("C:\\")!=DRIVE_FIXED || drive("bad")!=DRIVE_NO_ROOT_DIR) ExitProcess(3132);
    BOOL (WINAPI *dos_time)(const FILETIME *,WORD *,WORD *)=(void *)GetProcAddress(kernel,"FileTimeToDosDateTime");
    ULARGE_INTEGER epoch={.QuadPart=119600064010000000ULL}; /* 1980-01-01 00:00:01 */
    FILETIME time={epoch.LowPart,epoch.HighPart};
    WORD date=0,clock=0;
    if (!dos_time || !dos_time(&time,&date,&clock) || date!=0x21 || clock!=1) ExitProcess(3133);
    if (open_event(SYNCHRONIZE,FALSE,"ExecuteAbsentEvent") || move(NULL,NULL))
        ExitProcess(314);
    BOOL (WINAPI *lock)(HANDLE,DWORD,DWORD,DWORD,DWORD)=(void *)GetProcAddress(kernel,"LockFile");
    BOOL (WINAPI *unlock)(HANDLE,DWORD,DWORD,DWORD,DWORD)=(void *)GetProcAddress(kernel,"UnlockFile");
    HANDLE (WINAPI *open)(LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE)=
        (void *)GetProcAddress(kernel,"CreateFileW");
    if (!lock || !unlock || !open) ExitProcess(315);
    HANDLE a=open(L"C:\\Apps\\Gpu-A.dat",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    HANDLE b=open(L"C:\\Apps\\Gpu-A.dat",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (!lock(a,1,1,3,0) || lock(b,2,1,2,0) || GetLastError()!=ERROR_LOCK_VIOLATION ||
        !unlock(a,1,1,3,0) || !lock(b,2,1,2,0) || !CloseHandle(b) ||
        !lock(a,2,1,2,0) || !CloseHandle(a)) ExitProcess(316);
}

static void check_process_parameters(void)
{
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationProcess");
    HANDLE process=GetCurrentProcess();
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    if ((FARPROC)query!=GetProcAddress(nt,"ZwQueryInformationProcess")) ExitProcess(210);
    struct registry_path { WORD length,capacity; WCHAR *buffer; } path={0};
    LONG (WINAPI *format)(struct registry_path *)=(void *)GetProcAddress(nt,"RtlFormatCurrentUserKeyPath");
    void (WINAPI *release)(struct registry_path *)=(void *)GetProcAddress(nt,"RtlFreeUnicodeString");
    static const WCHAR user[]=L"\\Registry\\User\\S-1-5-21-0-0-0-1000";
    if (!format || !release || format(&path) || path.length!=sizeof(user)-2 ||
        path.capacity!=sizeof(user) || !path.buffer) ExitProcess(211);
    for (unsigned i=0;i<sizeof(user)/sizeof(*user);i++)
        if (path.buffer[i]!=user[i]) ExitProcess(211);
    release(&path);
    struct { DWORD flags; WORD length; WCHAR title[260]; } window;
    STARTUPINFOW startup;
    GetStartupInfoW(&startup);
    ULONG needed=0;
    if (!query || query(process,50,NULL,0,&needed)!=(LONG)0xc0000004 ||
        needed<6 || needed>sizeof(window) || query(process,50,&window,needed,NULL) ||
        window.flags!=startup.dwFlags || needed!=6u+window.length) ExitProcess(211);
    for (unsigned i=0;i<window.length/2;++i)
        if (!startup.lpTitle || window.title[i]!=startup.lpTitle[i]) ExitProcess(212);
    struct { USHORT length,capacity; WCHAR *buffer; WCHAR text[512]; } result;
    WCHAR image[MAX_PATH];
    GetModuleFileNameW(NULL,image,MAX_PATH);
    for (ULONG cls=43;cls<=60;cls+=17) {
        const WCHAR *expected=cls==43 ? image : GetCommandLineW();
        if (query(process,cls,NULL,0,&needed)!=(LONG)0xc0000004 || needed>sizeof(result) ||
            query(process,cls,&result,needed,NULL) || result.buffer!=result.text ||
            result.capacity!=result.length+2 || needed!=16u+result.capacity ||
            result.text[result.length/2]) ExitProcess(213);
        for (unsigned i=0;i<=result.length/2;++i)
            if (result.text[i]!=expected[i]) ExitProcess(214);
    }
}

static void check_utf8_conversion(void)
{
    const WCHAR text[]={'A',0xd83d,0xde00,0};
    WCHAR result[4];
    char bytes[6];
    BOOL used=FALSE;
    if (WideCharToMultiByte(CP_UTF8,WC_NO_BEST_FIT_CHARS,text,-1,NULL,0,NULL,NULL) ||
        GetLastError()!=ERROR_INVALID_FLAGS ||
        WideCharToMultiByte(CP_UTF8,0,text,-1,NULL,0,NULL,NULL)!=6 ||
        WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,-1,bytes,6,NULL,NULL)!=6 ||
        bytes[0]!='A' || (BYTE)bytes[1]!=0xf0 || (BYTE)bytes[4]!=0x80 || bytes[5] ||
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,-1,result,4)!=4 ||
        result[0]!='A' || result[1]!=text[1] || result[2]!=text[2] || result[3]) ExitProcess(140);
    if (WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text+1,1,NULL,0,NULL,NULL) ||
        GetLastError()!=ERROR_NO_UNICODE_TRANSLATION ||
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,"\xc0",1,NULL,0) ||
        GetLastError()!=ERROR_NO_UNICODE_TRANSLATION) ExitProcess(141);
    if (MultiByteToWideChar(CP_ACP,MB_ERR_INVALID_CHARS,"abc",-1,result,4)!=4 ||
        result[0]!='a' || result[2]!='c' || result[3]) ExitProcess(2209);
    if (IsDBCSLeadByte(0x81) && (MultiByteToWideChar(CP_ACP,MB_ERR_INVALID_CHARS,"\x81",1,NULL,0) ||
        GetLastError()!=ERROR_NO_UNICODE_TRANSLATION)) ExitProcess(2210);
    if (WideCharToMultiByte(CP_ACP,WC_NO_BEST_FIT_CHARS,text,3,bytes,6,"!",&used)!=3 ||
        !used || bytes[0]!='A' || bytes[1]!='!' || bytes[2]!='!') ExitProcess(142);
}

static IUnknown *queried_interface;
static ULONG WINAPI record_addref(IUnknown *iface)
{
    queried_interface=iface;
    return 2;
}

static void check_qi_search(void)
{
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}},first={1},second={2},missing={3};
    const struct { const IID *iid; DWORD offset; } table[]={{&first,0},{&second,sizeof(IUnknown)},{NULL,0}};
    IUnknownVtbl methods={.AddRef=record_addref};
    IUnknown interfaces[]={{&methods},{&methods}};
    HRESULT (WINAPI *search)(void *,const void *,REFIID,void **) =
        (void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"QISearch");
    void *out=NULL;
    if (!search || search(interfaces,table,&second,&out)!=S_OK || out!=interfaces+1 ||
        queried_interface!=interfaces+1 || search(interfaces,table,&unknown,&out)!=S_OK ||
        out!=interfaces || queried_interface!=interfaces) ExitProcess(143);
    queried_interface=NULL;
    if (search(interfaces,table,&missing,&out)!=E_NOINTERFACE || out || queried_interface ||
        search(interfaces,table,&first,NULL)!=E_POINTER) ExitProcess(144);
}

static void check_native_memory(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    void *(__cdecl *fill)(void *,int,SIZE_T)=(void *)GetProcAddress(nt,"memset");
    void *(__cdecl *copy)(void *,const void *,SIZE_T)=(void *)GetProcAddress(nt,"memcpy");
    void *(__cdecl *move)(void *,const void *,SIZE_T)=(void *)GetProcAddress(nt,"memmove");
    int (__cdecl *compare)(const void *,const void *,SIZE_T)=(void *)GetProcAddress(nt,"memcmp");
    BYTE buffer[99];
    buffer[0]=buffer[98]=17;
    if (!fill || !copy || !move || !compare || fill(buffer+1,0x1a5,97)!=buffer+1 ||
        buffer[0]!=17 || buffer[98]!=17) ExitProcess(145);
    for (UINT i=1;i<98;i++) if (buffer[i]!=0xa5) ExitProcess(146);
    if (copy(buffer,"abcdef",6)!=buffer || move(buffer+1,buffer,5)!=buffer+1 ||
        compare(buffer,"aabcde",6) || compare(buffer,"aabcdf",6)>=0 ||
        compare(buffer+6,"a",1)<=0 || fill(buffer,0,0)!=buffer || buffer[0]!='a') ExitProcess(147);
}

static FARPROC required(HMODULE module,const char *name)
{
    FARPROC proc=GetProcAddress(module,name);
    if (!proc) ExitProcess(30);
    return proc;
}

#include "cabinet-probe.h"
#include "crypt32-probe.h"
#include "mfplat-probe.h"
#include "xinput-probe.h"
#include "device-discovery.h"
#include "usp10-probe.h"
#include "d3d9-state-probe.h"
void check_ddraw_readback(HWND window);
void check_d3d8_readback(HWND window);
#include "oleaut32-probe.h"
#include "named-section-probe.h"
#include "uia-hwnd-probe.h"
#include "sechost-sddl-probe.h"
#include "version-query-probe.h"
#include "avl-table-probe.h"
#include "generic-table-probe.h"
#include "service-sid-probe.h"
#include "package-sid-probe.h"
#include "local-memory-probe.h"
#include "nt-directory-probe.h"
#include "rtl-heap-probe.h"
#include "rtl-borrowed-heap-probe.h"
#include "proc-thread-attributes-probe.h"
#include "urlmon-mime-probe.h"
#include <shlwapi.h>
static void check_guest_session(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    HANDLE query=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    HANDLE restricted=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    BOOL (WINAPI *session)(DWORD,DWORD *)=(void *)required(kernel,"ProcessIdToSessionId");
    LONG (WINAPI *query_process)(HANDLE,ULONG,void *,ULONG,ULONG *)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationProcess");
    DWORD current_session=~0u,from_handle=~0u,bytes_returned=0;
    BOOL (WINAPI *times)(HANDLE,FILETIME *,FILETIME *,FILETIME *,FILETIME *)=
        (void *)required(kernel,"GetProcessTimes");
    FILETIME created,ended,cpu,user;
    LARGE_INTEGER snapshot[4];
    if (!times(GetCurrentProcess(),&created,&ended,&cpu,&user) ||
        !created.dwHighDateTime || ended.dwLowDateTime || ended.dwHighDateTime ||
        cpu.dwLowDateTime || cpu.dwHighDateTime ||
        query_process(query,4,snapshot,sizeof(snapshot),&bytes_returned) ||
        bytes_returned!=sizeof(snapshot) || snapshot[0].LowPart!=created.dwLowDateTime ||
        snapshot[0].HighPart!=created.dwHighDateTime || snapshot[1].QuadPart || snapshot[2].QuadPart ||
        (ULONGLONG)snapshot[3].QuadPart<(((ULONGLONG)user.dwHighDateTime<<32)|user.dwLowDateTime) ||
        times(restricted,&created,&ended,&cpu,&user) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(582);
    if (!session(GetCurrentProcessId(),&current_session) || current_session!=0 ||
        query_process(query,24,&from_handle,sizeof(from_handle),&bytes_returned) ||
        bytes_returned!=sizeof(DWORD) || from_handle!=current_session ||
        query_process(restricted,24,&from_handle,sizeof(from_handle),NULL)!=(LONG)0xc0000022 ||
        query_process(query,24,&from_handle,1,NULL)!=(LONG)0xc0000004 ||
        session(0xfffffff0,&from_handle)) ExitProcess(578);
    CloseHandle(restricted);
    CloseHandle(query);
}

static void check_legacy_runtime(void)
{
    HMODULE strings=GetModuleHandleW(L"kernelbase.dll");
    HMODULE kernel_strings=GetModuleHandleW(L"kernel32.dll");
    int (WINAPI *cmp_a)(LPCSTR,LPCSTR)=(void *)required(kernel_strings,"lstrcmpA");
    int (WINAPI *cmp_w)(LPCWSTR,LPCWSTR)=(void *)required(kernel_strings,"lstrcmpW");
    WCHAR *(WINAPI *reverse)(LPCWSTR,LPCWSTR,LPCWSTR)=(void *)required(strings,"StrRStrIW");
    const WCHAR *text=L"Gpu-a-GPU";
    char large[160];
    for (int i=0;i<159;i++) large[i]='x';
    large[159]=0;
    if (cmp_a(NULL,"")!=-1 || cmp_w(L"",NULL)!=1 || cmp_a(large,large) ||
        cmp_a("dev","device")>=0 || cmp_w(L"device",L"dev")<=0 ||
        reverse(text,NULL,L"gpU")!=text+6 || reverse(text,text+4,L"gPu")!=text ||
        reverse(text,NULL,L"")) ExitProcess(595);
    HMODULE legacy=LoadLibraryW(L"msvcrt.dll");
    struct { void *vtable; const char *name; int owned; } object={NULL,"old",1};
    void *(__cdecl *ctor)(void *)=(void *)GetProcAddress(legacy,"??0exception@@QEAA@XZ");
    const char *(__cdecl *what)(void *)=(void *)GetProcAddress(legacy,"?what@exception@@UEBAPEBDXZ");
    void (__cdecl *dtor)(void *)=(void *)GetProcAddress(legacy,"??1exception@@UEAA@XZ");
    SIZE_T (__cdecl *span)(const WCHAR *,const WCHAR *)=(void *)GetProcAddress(legacy,"wcscspn");
    if (!ctor || !what || !dtor || ctor(&object)!=&object || !object.vtable || object.name ||
        object.owned || what(&object)[0]!='U' || !span || span(L"abc.txt",L".:")!=3)
        ExitProcess(217);
    dtor(&object);
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    if (required(legacy,"??3@YAXPEAX@Z")!=required(crt,"free") ||
        required(legacy,"??_V@YAXPEAX@Z")!=required(crt,"free") ||
        required(legacy,"atan2")!=required(crt,"atan2") || required(legacy,"fmod")!=required(crt,"fmod"))
        ExitProcess(218);
}

static DWORD WINAPI check_extended_state(void *unused)
{
    DWORD lo,hi;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    return !hi && lo==7;
}

static void check_thread_cpu_state(void)
{
    if (!check_extended_state(NULL)) ExitProcess(1776);
    DWORD status=0;
    HANDLE thread=CreateThread(NULL,0,check_extended_state,NULL,0,NULL);
    if (!thread || WaitForSingleObject(thread,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&status) || status!=1 || !CloseHandle(thread)) ExitProcess(1777);
}

static void check_crt_environment(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    int (CDECL *init_a)(void)=(void *)required(crt,"_initialize_narrow_environment");
    int (CDECL *init_w)(void)=(void *)required(crt,"_initialize_wide_environment");
    char **(CDECL *initial)(void)=(void *)required(crt,"_get_initial_narrow_environment");
    char ***(CDECL *current)(void)=(void *)required(crt,"__p__environ");
    char *(CDECL *read_a)(const char *)=(void *)required(crt,"getenv");
    WCHAR *(CDECL *read_w)(const WCHAR *)=(void *)required(crt,"_wgetenv");
    int (CDECL *copy_w)(SIZE_T *,WCHAR *,SIZE_T,const WCHAR *)=(void *)required(crt,"_wgetenv_s");
    int (CDECL *write_a)(const char *,const char *)=(void *)required(crt,"_putenv_s");
    int (CDECL *write_w)(const WCHAR *,const WCHAR *)=(void *)required(crt,"_wputenv_s");
    int (CDECL *put)(const char *)=(void *)required(crt,"_putenv");
    WCHAR value[32];
    SIZE_T size=0;
    const WCHAR name[]=L"EXECUTE_ENV_TEST";
    if (init_a() || init_w() || !initial() || !current() || !*current()) ExitProcess(1760);
    char **before=initial();
    if (write_w(name,L"one=two") || initial()!=before || *current()==before ||
        !read_a("execute_env_test") || lstrcmpA(read_a("execute_env_test"),"one=two") ||
        GetEnvironmentVariableW(name,value,ARRAYSIZE(value))!=7 || !mime_equal(value,L"one=two"))
        ExitProcess(1761);
    if (put("EXECUTE_ENV_TEST=three") || !mime_equal(read_w(name),L"three") ||
        copy_w(&size,NULL,0,name) || size!=6 || copy_w(&size,value,ARRAYSIZE(value),name) ||
        size!=6 || !mime_equal(value,L"three")) ExitProcess(1762);
    if (write_w(name,L"\xd55c\xae00") || !mime_equal(read_w(name),L"\xd55c\xae00") ||
        GetEnvironmentVariableW(name,value,ARRAYSIZE(value))!=2 || !mime_equal(value,L"\xd55c\xae00"))
        ExitProcess(1763);
    if (write_a("EXECUTE_ENV_TEST","") || read_a("EXECUTE_ENV_TEST") || read_w(name) ||
        GetEnvironmentVariableW(name,value,ARRAYSIZE(value)) || GetLastError()!=ERROR_ENVVAR_NOT_FOUND ||
        copy_w(&size,value,ARRAYSIZE(value),name) || size || value[0]) ExitProcess(1764);
}

static void check_crt_open(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    int (CDECL *open_w)(const WCHAR *,int,...)=(void *)required(crt,"_wopen");
    int (CDECL *open_a)(const char *,int,...)=(void *)required(crt,"_open");
    int (CDECL *create)(int *,const char *,int,int,int)=(void *)required(crt,"_sopen_s");
    int (CDECL *put)(int,const void *,UINT)=(void *)required(crt,"_write");
    int (CDECL *get)(int,void *,UINT)=(void *)required(crt,"_read");
    int (CDECL *close_fd)(int)=(void *)required(crt,"_close");
    LONGLONG (CDECL *length)(int)=(void *)required(crt,"_filelengthi64");
    char **(CDECL *errors)(void)=(void *)required(crt,"__sys_errlist");
    int *(CDECL *error_count)(void)=(void *)required(crt,"__sys_nerr");
    const WCHAR path[]=L"C:\\test-crt-open.bin";
    int fd=-1;
    if (!errors() || *error_count()<=2 || !errors()[2] || !*errors()[2] ||
        open_w(path,_O_RDONLY|_O_BINARY)!=-1 ||
        open_w(path,_O_WRONLY|_O_TRUNC|_O_BINARY)!=-1) ExitProcess(1770);
    if (create(&fd,"C:\\test-crt-open.bin",_O_CREAT|_O_EXCL|_O_RDWR|_O_BINARY|_O_NOINHERIT,
            _SH_DENYNO,_S_IREAD|_S_IWRITE) || fd<0 || put(fd,"a\nb",3)!=3 ||
        length(fd)!=3 || close_fd(fd)) ExitProcess(1771);
    if (open_w(path,_O_CREAT|_O_EXCL|_O_WRONLY,_S_IREAD|_S_IWRITE)!=-1 ||
        (fd=open_w(path,_O_WRONLY|_O_APPEND|_O_TEXT))<0 || put(fd,"\n",1)!=1 ||
        close_fd(fd)) ExitProcess(1772);
    char bytes[8]={0};
    if ((fd=open_a("C:\\test-crt-open.bin",_O_RDONLY|_O_BINARY))<0 || length(fd)!=5 ||
        get(fd,bytes,7)!=5 || lstrcmpA(bytes,"a\nb\r\n") || close_fd(fd) ||
        !DeleteFileW(path)) ExitProcess(1773);
}

static void check_crt_stream_table(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    int (CDECL *get_max)(void)=(void *)required(crt,"_getmaxstdio");
    int (CDECL *set_max)(int)=(void *)required(crt,"_setmaxstdio");
    int (CDECL *open_file)(void **,const char *,const char *)=(void *)required(crt,"fopen_s");
    int (CDECL *close_file)(void *)=(void *)required(crt,"fclose");
    int (CDECL *temp)(char *,SIZE_T)=(void *)required(crt,"_mktemp_s");
    int (CDECL *access_file)(const char *,int)=(void *)required(crt,"_access");
    int (CDECL *unlink_file)(const char *)=(void *)required(crt,"_unlink");
    char path[]="C:\\test-XXXXXX";
    char next[]="C:\\test-XXXXXX";
    void *file=NULL,*other=NULL;
    int before=get_max();
    if (before!=512 || set_max(8192)!=8192 || get_max()!=8192 || set_max(4)!=4 ||
        temp(path,sizeof(path)) || access_file(path,0)!=-1 ||
        open_file(&file,path,"w+b") || !file || access_file(path,0)) ExitProcess(1741);
    if (temp(next,sizeof(next)) || !lstrcmpA(path,next) || !open_file(&other,next,"wb") ||
        other || access_file(next,0)!=-1 || close_file(file)) ExitProcess(1742);
    if (open_file(&other,path,"rb") || !other || close_file(other) || set_max(3)!=3 ||
        unlink_file(path) || set_max(before)!=before) ExitProcess(1743);
}

static void check_crt_calendar(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    struct guest_tm { int sec,min,hour,day,month,year,weekday,yearday,dst; };
    struct guest_tm *(CDECL *utc)(const LONGLONG *)=(void *)required(crt,"_gmtime64");
    LONGLONG (CDECL *stamp)(struct guest_tm *)=(void *)required(crt,"_mkgmtime64");
    int (CDECL *convert)(struct guest_tm *,const LONGLONG *)=(void *)required(crt,"_gmtime64_s");
    size_t (CDECL *format)(char *,size_t,const char *,const struct guest_tm *)=(void *)required(crt,"strftime");
    struct guest_tm copy;
    const LONGLONG leap=951827696,negative=-43201;
    struct guest_tm *value=utc(&leap);
    char date[20];
    if (!value || value->sec!=56 || value->min!=34 || value->hour!=12 || value->year!=100 ||
        value->month!=1 || value->day!=29 || value->yearday!=59 || value->weekday!=2 || value->dst ||
        format(date,sizeof(date),"%Y-%m-%d %H:%M:%S",value)!=19 ||
        lstrcmpA(date,"2000-02-29 12:34:56")) ExitProcess(1735);
    if (convert(&copy,&leap) || stamp(&copy)!=leap || !convert(&copy,&negative) ||
        copy.year!=-1 || copy.sec!=-1 || utc(&negative)) ExitProcess(1736);
}

static void check_crt_file_position(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    int (CDECL *open_file)(void **,const char *,const char *)=(void *)required(crt,"fopen_s");
    int (CDECL *close_file)(void *)=(void *)required(crt,"fclose");
    int (CDECL *descriptor)(void *)=(void *)required(crt,"_fileno");
    int (CDECL *get)(void *)=(void *)required(crt,"getc");
    int (CDECL *put)(int,void *)=(void *)required(crt,"putc");
    int (CDECL *flush)(void *)=(void *)required(crt,"fflush");
    long (CDECL *seek)(int,long,int)=(void *)required(crt,"_lseek");
    LONGLONG (CDECL *position)(void *)=(void *)required(crt,"_ftelli64");
    void (CDECL *rewind_stream)(void *)=(void *)required(crt,"rewind");
    int (CDECL *tty)(int)=(void *)required(crt,"_isatty");
    int (CDECL *pid)(void)=(void *)required(crt,"_getpid");
    const WCHAR *path=L"C:\\fixture-stream-position.bin";
    void *file=NULL;
    if (pid()!=(int)GetCurrentProcessId() || open_file(&file,"C:\\fixture-stream-position.bin","w+b") ||
        !file || put('a',file)!='a' || put('b',file)!='b' || position(file)!=2 || flush(file)) ExitProcess(1732);
    int fd=descriptor(file);
    if (fd<0 || tty(fd) || seek(fd,0,FILE_CURRENT)!=2 || seek(fd,1,FILE_BEGIN)!=1 ||
        position(file)!=1) ExitProcess(1733);
    int (CDECL *stat_w)(const WCHAR *,struct _stat64 *)=(void *)required(crt,"_wstat64");
    int (CDECL *stat_a)(const char *,struct _stat32i64 *)=(void *)required(crt,"_stat32i64");
    int (CDECL *stat_fd)(int,struct _stat64 *)=(void *)required(crt,"_fstat64");
    int (CDECL *drive)(void)=(void *)required(crt,"_getdrive");
    struct _stat64 by_path,by_handle;
    struct _stat32i64 by_name;
    if (stat_w(path,&by_path) || by_path.st_dev!=2 || by_path.st_nlink!=1 ||
        (by_path.st_mode&_S_IFMT)!=_S_IFREG || by_path.st_size!=2) ExitProcess(1765);
    if (stat_fd(fd,&by_handle) || by_handle.st_size!=by_path.st_size ||
        by_handle.st_mode!=by_path.st_mode || by_handle.st_nlink!=by_path.st_nlink ||
        by_handle.st_mtime!=by_path.st_mtime || by_handle.st_ctime!=by_path.st_ctime ||
        position(file)!=1) ExitProcess(1766);
    if (stat_a("C:\\fixture-stream-position.bin",&by_name) || by_name.st_size!=by_path.st_size ||
        by_name.st_mode!=by_path.st_mode || by_name.st_mtime!=(LONG)by_path.st_mtime ||
        drive()!=3 || stat_w(L"C:",&by_path)!=-1) ExitProcess(1767);
    if (stat_w(L"C:\\",&by_path) || (by_path.st_mode&_S_IFMT)!=_S_IFDIR ||
        !(by_path.st_mode&_S_IEXEC) || stat_fd(-1,&by_handle)!=-1) ExitProcess(1768);
    rewind_stream(file);
    if (get(file)!='a' || position(file)!=1 || get(file)!='b' || get(file)!=-1 || close_file(file) ||
        seek(fd,0,FILE_CURRENT)!=-1 || !DeleteFileW(path)) ExitProcess(1734);
    if (stat_w(path,&by_path)!=-1 || stat_fd(fd,&by_handle)!=-1) ExitProcess(1769);
}

static void check_crt_locales(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    char *(CDECL *select_locale)(int,const char *)=(void *)required(crt,"setlocale");
    void *(CDECL *create)(int,const char *)=(void *)required(crt,"_create_locale");
    void *(CDECL *snapshot)(void)=(void *)required(crt,"_get_current_locale");
    void *(CDECL *wcreate)(int,const WCHAR *)=(void *)required(crt,"_wcreate_locale");
    void (CDECL *release)(void *)=(void *)required(crt,"_free_locale");
    double (CDECL *number)(const char *,char **,void *)=(void *)required(crt,"_strtod_l");
    int (CDECL *compare)(const char *,const char *,void *)=(void *)required(crt,"_stricmp_l");
    SIZE_T (CDECL *span)(const char *,const char *)=(void *)required(crt,"strspn");
    double (CDECL *length)(double,double)=(void *)required(crt,"hypot");
    char *end=NULL,*before=select_locale(0,NULL);
    void *c=create(0,"C"),*utf8=wcreate(0,L".UTF-8"),*copy=snapshot();
    if (!c || !utf8 || !copy || c==utf8 || c==copy || create(-1,"C") ||
        create(0,"NoLocale") || select_locale(0,NULL)!=before) ExitProcess(1730);
    if (number("-1.25foo",&end,c)!=-1.25 || !end || *end!='f' ||
        compare("TeSt","test",utf8) || span("abacus","ba")!=3 || length(3,4)!=5) ExitProcess(1731);
    release(copy);
    release(c);
    release(utf8);
    release(NULL);
}

static void check_dialog_controls(void)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *info)(HWND,PCOMBOBOXINFO)=(void *)required(user,"GetComboBoxInfo");
    WNDCLASSW wc={.lpszClassName=L"DialogControls",.lpfnWndProc=DefWindowProcW};
    if (!RegisterClassW(&wc)) ExitProcess(1752);
    HWND root=CreateWindowExW(0,wc.lpszClassName,L"Controls",WS_POPUP|WS_VISIBLE,0,0,340,160,NULL,NULL,NULL,NULL);
    if (!root) ExitProcess(1744);
    DWORD child=WS_CHILD|WS_VISIBLE;
    HWND combo=CreateWindowExW(0,L"ComboBox",NULL,child|CBS_DROPDOWN|CBS_AUTOHSCROLL,
                               0,0,310,160,root,(HMENU)170,NULL,NULL);
    COMBOBOXINFO parts={.cbSize=sizeof(parts)};
    if (!combo || !info(combo,&parts) || parts.hwndCombo!=combo || !parts.hwndItem ||
        !parts.hwndList || GetParent(parts.hwndItem)!=combo ||
        parts.rcItem.right>parts.rcButton.left) ExitProcess(1745);
    WCHAR text[32];
    if (SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)L"Path") ||
        SendMessageW(combo,CB_SETCURSEL,0,0) || GetWindowTextW(parts.hwndItem,text,32)!=4 ||
        lstrcmpW(text,L"Path") || !SetWindowTextW(combo,L"Text") ||
        GetWindowTextW(combo,text,32)!=4 || lstrcmpW(text,L"Text")) ExitProcess(1746);
    SendMessageW(combo,CB_SETEDITSEL,0,MAKELPARAM(1,3));
    if (SendMessageW(combo,CB_GETEDITSEL,0,0)!=MAKELONG(1,3)) ExitProcess(1747);
    SendMessageW(parts.hwndItem,WM_CHAR,'a',0);
    if (GetWindowTextW(combo,text,32)!=3 || lstrcmpW(text,L"Tat") ||
        SendMessageW(combo,CB_GETCURSEL,0,0)!=CB_ERR) ExitProcess(1748);
    HWND buttons[3];
    for (int i=0;i<3;++i) {
        buttons[i]=CreateWindowExW(0,L"Button",L"Radio",child|BS_AUTORADIOBUTTON|(i!=1 ? WS_GROUP : 0),
                                   i*90,40,86,22,root,(HMENU)(UINT_PTR)(171+i),NULL,NULL);
        if (!buttons[i] || SendMessageW(buttons[i],WM_GETDLGCODE,0,0)!=(DLGC_BUTTON|DLGC_RADIOBUTTON))
            ExitProcess(1749);
    }
    SendMessageW(buttons[0],BM_SETCHECK,BST_CHECKED,0);
    SendMessageW(buttons[2],BM_SETCHECK,BST_CHECKED,0);
    SendMessageW(buttons[1],BM_CLICK,0,0);
    if (!SendMessageW(buttons[1],BM_GETCHECK,0,0)) ExitProcess(1753);
    if (GetWindow(buttons[0],GW_HWNDNEXT)!=buttons[1]) ExitProcess(1757);
    if (GetWindow(buttons[1],GW_HWNDPREV)!=buttons[0]) ExitProcess(1758);
    if (GetNextDlgGroupItem(root,buttons[1],FALSE)!=buttons[0] ||
        GetNextDlgGroupItem(root,buttons[0],TRUE)!=buttons[1]) ExitProcess(1759);
    if (SendMessageW(buttons[0],BM_GETCHECK,0,0)) ExitProcess(1750);
    if (!SendMessageW(buttons[2],BM_GETCHECK,0,0)) ExitProcess(1754);
    if (!(GetWindowLongW(buttons[1],GWL_STYLE)&WS_TABSTOP)) ExitProcess(1755);
    if (!CreateWindowExW(0,L"Static",L"",child|SS_ETCHEDHORZ,0,70,300,2,root,NULL,NULL,NULL))
        ExitProcess(1756);
    check_scroll_children(root,buttons[0],buttons[1]);
    if (!DestroyWindow(root)) ExitProcess(1751);
}

static void check_shell_ansi_paths(void)
{
    HMODULE sh=LoadLibraryW(L"shlwapi.dll");
    BOOL (WINAPI *append)(char *,const char *)=(void *)required(sh,"PathAppendA");
    BOOL (WINAPI *remove)(char *)=(void *)required(sh,"PathRemoveFileSpecA");
    void (WINAPI *strip)(char *)=(void *)required(sh,"PathStripPathA");
    char *(WINAPI *find)(const char *)=(void *)required(sh,"PathFindFileNameA");
    BOOL (WINAPI *unc)(const char *)=(void *)required(sh,"PathIsUNCA");
    char path[MAX_PATH]="C:\\work\\run.dll";
    if (!remove(path) || lstrcmpA(path,"C:\\work") || !append(path,"..\\data\\sample.dll") ||
        lstrcmpA(path,"C:\\data\\sample.dll") || find(path)!=path+8 || unc(path) || !unc("\\\\server\\share"))
        ExitProcess(1737);
    strip(path);
    if (lstrcmpA(path,"sample.dll") || !remove(path) || *path || remove(path)) ExitProcess(1738);
    char root[]="C:\\";
    if (remove(root) || lstrcmpA(root,"C:\\")) ExitProcess(1739);
    if (GetACP()==932) {
        char name[]="C:\\\x83\x5c\\x.dll";
        if (!remove(name) || name[3]!=(char)0x83 || name[4]!=0x5c || name[5]) ExitProcess(1740);
    }
}

static void check_association(void)
{
    static const GUID cls={0xa07034fd,0x6caa,0x4954,{0xac,0x3f,0x97,0xa2,0x72,0x16,0xf9,0x8a}};
    static const GUID iid={0xc46ca590,0x3c3f,0x11d2,{0xbe,0xe6,0,0,0xf8,5,0xca,0x57}};
    HMODULE shell=LoadLibraryW(L"shlwapi.dll");
    HRESULT (WINAPI *part)(PCWSTR,PWSTR,DWORD *,DWORD,DWORD)=(void *)required(shell,"UrlGetPartW");
    BOOL (WINAPI *canonical)(PWSTR,PCWSTR)=(void *)required(shell,"PathCanonicalizeW");
    WCHAR path[MAX_PATH];
    DWORD len=1;
    if (part(L"https://example.org:8080/test",path,&len,URL_PART_HOSTNAME,0)!=E_POINTER ||
        len!=12 || part(L"https://example.org:8080/test",path,&len,URL_PART_HOSTNAME,0)!=S_OK ||
        len!=11 || !mime_equal(path,L"example.org") ||
        !canonical(path,L"C:\\apps\\bin\\..\\.\\file") || !mime_equal(path,L"C:\\apps\\file"))
        ExitProcess(2182);
    HRESULT (WINAPI *create)(CLSID,REFIID,void **)=(void *)GetProcAddress(shell,"AssocCreate");
    IQueryAssociations *query=(void *)1;
    if (!create || create(iid,&iid,(void **)&query)!=CLASS_E_CLASSNOTAVAILABLE || query ||
        create(cls,&iid,(void **)&query)!=S_OK || !query ||
        query->lpVtbl->Init(query,0,L".execmime",NULL,NULL)!=S_OK) ExitProcess(215);
    WCHAR mime[64];
    DWORD size=ARRAYSIZE(mime);
    if (query->lpVtbl->GetString(query,0,ASSOCSTR_CONTENTTYPE,NULL,mime,&size)!=S_OK ||
        !mime_equal(mime,L"application/x-execute-probe") || query->lpVtbl->Release(query))
        ExitProcess(216);
    HRESULT (WINAPI *assoc)(ASSOCF,ASSOCSTR,LPCWSTR,LPCWSTR,WCHAR *,DWORD *)=
        (void *)GetProcAddress(shell,"AssocQueryStringW");
    int (WINAPI *logical)(LPCWSTR,LPCWSTR)=(void *)GetProcAddress(shell,"StrCmpLogicalW");
    size=ARRAYSIZE(mime);
    mime[0]=0;
    if (!assoc || assoc(0,ASSOCSTR_CONTENTTYPE,L".execmime",NULL,mime,&size)!=S_OK ||
        !mime_equal(mime,L"application/x-execute-probe") ||
        assoc(0,ASSOCSTR_CONTENTTYPE,L".execmime",NULL,NULL,NULL)!=E_UNEXPECTED) ExitProcess(2161);
    if (!logical || logical(L"File2.txt",L"file10.txt")>=0 ||
        logical(L"File10",L"file2")<=0 || logical(L"ABC",L"abc")) ExitProcess(2162);
    WCHAR *(WINAPI *bytes)(LONGLONG,WCHAR *,UINT)=(void *)GetProcAddress(shell,"StrFormatByteSizeW");
    HRESULT (WINAPI *bytes_ex)(LONGLONG,int,WCHAR *,UINT)=(void *)GetProcAddress(shell,"StrFormatByteSizeEx");
    if (!bytes || !bytes_ex || bytes(1536,mime,64)!=mime || !mime_equal(mime,L"1.50 KB") ||
        bytes(10239,mime,64)!=mime || !mime_equal(mime,L"9.99 KB") ||
        bytes_ex(10239,1,mime,64)!=S_OK || !mime_equal(mime,L"10.00 KB") ||
        bytes_ex(1024,0,mime,64)!=E_INVALIDARG || bytes_ex(0,2,mime,0)!=E_INVALIDARG) ExitProcess(2163);
    mime[4]='!';
    if (bytes(42,mime,4)!=mime || mime[0]!='4' || mime[1]!='2' || mime[2]!=' ' ||
        mime[3] || mime[4]!='!') ExitProcess(2164);
}

#include "els-language-probe.h"
#include "network-path-probe.h"
#include "ole32-lockbytes-probe.h"
#include "ole32-compound-storage-probe.h"
#include "shcore-scale-probe.h"
#include "idn-probe.h"
#include "wnf-subscription-probe.h"
#include "ui-settings-probe.h"
#include "gdiplus-bitmap-probe.h"
#include "gdi-abort-probe.h"
#include "print-no-device-probe.h"
#include "combase-runtime-probe.h"
#include "user32-dialog-message-probe.h"
#include "user32-child-probe.h"
#include "user32-dialog-resource-probe.h"
#include "ucrtbase-probe.h"
#include "trace-provider-probe.h"
#include "nt-resource-search-probe.h"
#include "d3dkmt-capability-probe.h"
#include "transient-security-probe.h"
#include "local-rpc-binding-probe.h"
#include "user32-draw-icon-probe.h"
#include "user32-message-queue-probe.h"
#include "user32-hooks-probe.h"
#include "wait-address-probe.h"
#include "win32-sync-probe.h"
#include "write-watch-probe.h"
#include "d2d-compat-probe.h"

static int __cdecl stop_initializing(void) { return 17; }
static int __cdecl unexpected_initializer(void) { ExitProcess(31); }

static void check_icon_resource(void)
{
    HMODULE controls=LoadLibraryW(L"comctl32.dll"), user=GetModuleHandleW(L"user32.dll");
    HRESULT (WINAPI *load_icon)(HINSTANCE,LPCWSTR,int,int,HICON *)=(void *)required(controls,MAKEINTRESOURCEA(381));
    BOOL (WINAPI *destroy_icon)(HICON)=(void *)required(user,"DestroyIcon");
    HICON icon=(HICON)(ULONG_PTR)1;
    if ((FARPROC)load_icon!=required(controls,"LoadIconWithScaleDown") ||
        load_icon(NULL,NULL,0,0,&icon)!=E_INVALIDARG || icon) ExitProcess(47);
    if (load_icon(GetModuleHandleW(NULL),MAKEINTRESOURCEW(101),0,0,&icon)!=S_OK ||
        !icon || !destroy_icon(icon)) ExitProcess(48);
    check_icon_rendering();
}

static BOOL CALLBACK first_ui_language(WCHAR *name,LONG_PTR param)
{
    UINT *count=(UINT *)param;
    if (!name || !*name || ++*count!=1) ExitProcess(2075);
    return FALSE;
}

static void check_ui_languages(HMODULE base)
{
    BOOL (WINAPI *enumerate)(UILANGUAGE_ENUMPROCW,DWORD,LONG_PTR)=(void *)required(base,"EnumUILanguagesW");
    BOOL (WINAPI *system)(DWORD,ULONG *,WCHAR *,ULONG *)=(void *)required(base,"GetSystemPreferredUILanguages");
    LCID (WINAPI *system_lcid)(void)=(void *)required(base,"GetSystemDefaultLCID");
    LANGID (WINAPI *system_language)(void)=(void *)required(base,"GetSystemDefaultUILanguage");
    if (required(GetModuleHandleW(L"kernel32.dll"),"GetSystemDefaultLCID")!=(FARPROC)system_lcid ||
        system_lcid()!=0x0409 || LANGIDFROMLCID(system_lcid())!=system_language()) ExitProcess(2119);
    UINT calls=0;
    ULONG count=0,size=0;
    WCHAR list[512];
    LANGID (WINAPI *current)(void)=(void *)required(base,"GetThreadUILanguage");
    LANGID (WINAPI *set)(LANGID)=(void *)required(base,"SetThreadUILanguage");
    BOOL (WINAPI *prefer)(DWORD,LPCWSTR,ULONG *)=(void *)required(base,"SetThreadPreferredUILanguages");
    BOOL (WINAPI *get)(DWORD,ULONG *,WCHAR *,ULONG *)=(void *)required(base,"GetThreadPreferredUILanguages");
    LANGID before=current();
    if (set(0x0412)!=0x0412 || current()!=0x0412 || set(0)!=0x0412 ||
        !prefer(MUI_LANGUAGE_NAME,L"ko-KR\0ko-KR\0en-US\0",&count) || count!=2 ||
        !get(MUI_LANGUAGE_ID|MUI_THREAD_LANGUAGES,&count,NULL,&size) || count!=2 || size!=11 ||
        !get(MUI_LANGUAGE_ID|MUI_THREAD_LANGUAGES,&count,list,&size) || list[3]!=L'2' ||
        list[8]!=L'9' || list[9] || list[10] ||
        !prefer(MUI_LANGUAGE_NAME,NULL,NULL) || current()!=before) ExitProcess(2191);
    count=size=0;
    if (!enumerate(first_ui_language,MUI_LANGUAGE_NAME,(LONG_PTR)&calls) || calls!=1 ||
        enumerate(NULL,0,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !system(MUI_LANGUAGE_ID,&count,NULL,&size) || !count || size!=count*5+1 || size>512 ||
        !system(MUI_LANGUAGE_ID,&count,list,&size) || !list[0] || list[4] || list[size-1]) ExitProcess(2076);
}

static void check_geo_info(HMODULE base)
{
    INT (WINAPI *geo_info)(GEOID,GEOTYPE,WCHAR *,INT,LANGID)=(void *)required(base,"GetGeoInfoW");
    GEOID (WINAPI *user_geo)(GEOCLASS)=(void *)required(base,"GetUserGeoID");
    DWORD locale_geo;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_IGEOID|LOCALE_RETURN_NUMBER,(WCHAR *)&locale_geo,2) ||
        user_geo(GEOCLASS_NATION)!=(GEOID)locale_geo || user_geo(GEOCLASS_REGION)!=39070 ||
        user_geo(0)!=GEOID_NOT_AVAILABLE) ExitProcess(2071);
    WCHAR output[32]={L'!'};
    if (geo_info(134,GEO_ISO2,NULL,0,0)!=3 || geo_info(134,GEO_ISO2,output,2,0) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || output[0]!=L'!' ||
        geo_info(134,GEO_ISO2,output,ARRAYSIZE(output),0)!=3 ||
        CompareStringOrdinal(output,-1,L"KR",-1,FALSE)!=CSTR_EQUAL ||
        geo_info(134,GEO_RFC1766,output,ARRAYSIZE(output),0x409)!=6 ||
        CompareStringOrdinal(output,-1,L"en-kr",-1,FALSE)!=CSTR_EQUAL ||
        geo_info(244,GEO_CURRENCYCODE,output,ARRAYSIZE(output),0)!=4 ||
        CompareStringOrdinal(output,-1,L"USD",-1,FALSE)!=CSTR_EQUAL ||
        geo_info(-1,GEO_ISO2,output,ARRAYSIZE(output),0) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(2072);
}

static void check_power_requests(void)
{
    REASON_CONTEXT reason={
        .Version=POWER_REQUEST_CONTEXT_VERSION,.Flags=POWER_REQUEST_CONTEXT_SIMPLE_STRING,
        .Reason.SimpleReasonString=L"Guest power request fixture"
    };
    HANDLE request=PowerCreateRequest(&reason);
    if (!request || request==INVALID_HANDLE_VALUE ||
        !PowerSetRequest(request,PowerRequestDisplayRequired) ||
        !PowerSetRequest(request,PowerRequestDisplayRequired) ||
        !PowerSetRequest(request,PowerRequestSystemRequired) ||
        !PowerClearRequest(request,PowerRequestDisplayRequired) ||
        !PowerClearRequest(request,PowerRequestDisplayRequired) ||
        PowerClearRequest(request,PowerRequestDisplayRequired) ||
        !PowerClearRequest(request,PowerRequestSystemRequired) ||
        !CloseHandle(request) || PowerSetRequest(request,PowerRequestDisplayRequired))
        ExitProcess(2073);
}

static void check_nls_search(void)
{
    INT found=93;
    if (FindNLSStringEx(L"en-US",NORM_IGNORECASE,L"x AA aa",7,L"aa",2,&found,NULL,NULL,0)!=2 || found!=2 ||
        FindNLSStringEx(L"en-US",FIND_FROMEND|NORM_IGNORECASE,L"x AA aa",7,L"aa",2,&found,NULL,NULL,0)!=5 ||
        found!=2 ||
        FindNLSStringEx(L"en-US",FIND_FROMSTART,L"\x1e69ource",-1,L"s\x0323\x0307ource",-1,
                        &found,NULL,NULL,0) || found!=6 ||
        FindNLSStringEx(L"en-US",FIND_ENDSWITH,L"abc",3,L"",-1,&found,NULL,NULL,0)!=3 || found)
        ExitProcess(2074);
    found=93;
    SetLastError(ERROR_ACCESS_DENIED);
    if (FindNLSStringEx(L"en-US",FIND_FROMSTART,L"abc",3,L"bcd",3,&found,NULL,NULL,0)!=-1 ||
        found!=93 || GetLastError()!=ERROR_SUCCESS ||
        FindNLSStringEx(L"en-US",FIND_FROMSTART|FIND_FROMEND,L"abc",3,L"b",1,&found,NULL,NULL,0)!=-1 ||
        GetLastError()!=ERROR_INVALID_FLAGS)
        ExitProcess(2075);
}

static void check_offered_memory(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    void *(WINAPI *allocate)(HANDLE,void *,SIZE_T,DWORD,DWORD)=(void *)required(kernel,"VirtualAllocEx");
    BOOL (WINAPI *protect)(HANDLE,void *,SIZE_T,DWORD,DWORD *)=(void *)required(kernel,"VirtualProtectEx");
    BOOL (WINAPI *release)(HANDLE,void *,SIZE_T,DWORD)=(void *)required(kernel,"VirtualFreeEx");
    SIZE_T (WINAPI *query)(HANDLE,const void *,MEMORY_BASIC_INFORMATION *,SIZE_T)=(void *)required(kernel,"VirtualQueryEx");
    BOOL (WINAPI *flush)(HANDLE,const void *,SIZE_T)=(void *)required(kernel,"FlushInstructionCache");
    DWORD64 (WINAPI *features)(void)=(void *)required(kernel,"GetEnabledXStateFeatures");
    BOOL (WINAPI *highest_node)(ULONG *)=(void *)required(GetModuleHandleW(L"kernelbase.dll"),"GetNumaHighestNodeNumber");
    LONG (WINAPI *system_info)(ULONG,void *,ULONG,ULONG *)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation");
    struct { ULONG highest,reserved; GROUP_AFFINITY affinity; } map;
    ULONG node=~0u,needed=0;
    SYSTEM_INFO cpu;
    GetSystemInfo(&cpu);
    BOOL (WINAPI *get_boot)(DWORD *)=(void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"GetOsSafeBootMode");
    DWORD boot=0xffffffff;
    if (!get_boot || !get_boot(&boot) || boot) ExitProcess(2581);
    if (!highest_node(&node) || node || system_info(55,NULL,0,&needed)!=(LONG)0xc0000004 ||
        needed!=sizeof(ULONG) || system_info(55,&map,sizeof(map),&needed) || needed!=sizeof(map) ||
        map.highest || map.affinity.Group || !map.affinity.Mask || map.affinity.Mask!=cpu.dwActiveProcessorMask)
        ExitProcess(584);
    HANDLE process=GetCurrentProcess();
    const SIZE_T page=4096;
    BYTE *mem=allocate(process,NULL,3*page,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    MEMORY_BASIC_INFORMATION info;
    DWORD old;
    if (!mem) ExitProcess(2076);
    HMODULE k32=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *lock_pages)(void *,SIZE_T)=(void *)required(k32,"VirtualLock");
    BOOL (WINAPI *unlock_pages)(void *,SIZE_T)=(void *)required(k32,"VirtualUnlock");
    BOOL (WINAPI *flush_view)(const void *,SIZE_T)=(void *)required(k32,"FlushViewOfFile");
    if (unlock_pages(mem,page) || GetLastError()!=ERROR_NOT_LOCKED ||
        !lock_pages(mem+page-1,2) || OfferVirtualMemory(mem,page,VmOfferPriorityNormal)!=ERROR_INVALID_PARAMETER ||
        !protect(process,mem,page,PAGE_READONLY,&old) || !unlock_pages(mem,2*page) ||
        !protect(process,mem,page,PAGE_READWRITE,&old) || unlock_pages(mem,page) ||
        GetLastError()!=ERROR_NOT_LOCKED || flush_view(NULL,page)) ExitProcess(2184);
    if (features() || !flush(process,mem,page) ||
        !protect(process,mem,page,PAGE_READONLY,&old) || old!=PAGE_READWRITE ||
        query(process,mem,&info,sizeof(info))!=sizeof(info) || info.Protect!=PAGE_READONLY ||
        !protect(process,mem,page,PAGE_READWRITE,&old) || old!=PAGE_READONLY ||
        release(process,mem,page,MEM_RELEASE) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(583);
    volatile BYTE *bytes=mem;
    bytes[0]=12;
    bytes[page]=34;
    bytes[2*page]=56;

    SetLastError(ERROR_ACCESS_DENIED);
    if (ReclaimVirtualMemory(mem,page)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem+1,page,VmOfferPriorityNormal)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem,page-1,VmOfferPriorityNormal)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem,0,VmOfferPriorityNormal)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem,page,(OFFER_PRIORITY)0)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem,page,(OFFER_PRIORITY)5)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem+page,page,VmOfferPriorityLow) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(2077);
    if (OfferVirtualMemory(mem+page,page,VmOfferPriorityLow)!=ERROR_INVALID_PARAMETER ||
        OfferVirtualMemory(mem,2*page,VmOfferPriorityLow)!=ERROR_INVALID_PARAMETER ||
        ReclaimVirtualMemory(mem,2*page)!=ERROR_INVALID_PARAMETER)
        ExitProcess(2078);
    if (!VirtualQuery(mem,&info,sizeof(info)) || info.Protect!=PAGE_READWRITE || info.RegionSize!=page ||
        !VirtualQuery(mem+page,&info,sizeof(info)) || info.BaseAddress!=mem+page ||
        info.Protect!=PAGE_NOACCESS || info.State!=MEM_COMMIT || info.RegionSize!=page ||
        ReclaimVirtualMemory(mem+page,page) || bytes[0]!=12 || bytes[page]!=34 || bytes[2*page]!=56)
        ExitProcess(2079);
    if (OfferVirtualMemory(mem,2*page,VmOfferPriorityNormal) ||
        !VirtualProtect(mem,page,PAGE_READONLY,&old) || old!=PAGE_NOACCESS || bytes[0]!=12 ||
        OfferVirtualMemory(mem,page,VmOfferPriorityNormal)!=ERROR_INVALID_PARAMETER ||
        ReclaimVirtualMemory(mem,page)!=ERROR_INVALID_PARAMETER ||
        VirtualAlloc(mem+page,page,MEM_RESET,PAGE_READWRITE)!=mem+page ||
        ReclaimVirtualMemory(mem+page,page) || bytes[page]!=34)
        ExitProcess(2080);
    if (IsBadReadPtr(mem,2*page) || !IsBadWritePtr(mem,2*page) ||
        IsBadWritePtr(mem+page,page) || IsBadCodePtr((FARPROC)mem) ||
        !IsBadReadPtr((void *)(UINT_PTR)-2,8) || IsBadWritePtr(NULL,0)) ExitProcess(2099);
    if (!VirtualProtect(mem,page,PAGE_READWRITE,&old) ||
        OfferVirtualMemory(mem,2*page,VmOfferPriorityBelowNormal) ||
        !VirtualFree(mem,page,MEM_DECOMMIT) || ReclaimVirtualMemory(mem,page)!=ERROR_INVALID_PARAMETER ||
        VirtualAlloc(mem,page,MEM_COMMIT,PAGE_READWRITE)!=mem || bytes[0] ||
        ReclaimVirtualMemory(mem,page)!=ERROR_INVALID_PARAMETER ||
        VirtualAlloc(mem+page,page,MEM_COMMIT,PAGE_READWRITE)!=mem+page ||
        ReclaimVirtualMemory(mem+page,page)!=ERROR_INVALID_PARAMETER || bytes[page]!=34)
        ExitProcess(2081);
    if (OfferVirtualMemory(mem,3*page,VmOfferPriorityVeryLow) || !VirtualFree(mem,0,MEM_RELEASE) ||
        VirtualAlloc(mem,3*page,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)!=mem ||
        ReclaimVirtualMemory(mem,3*page)!=ERROR_INVALID_PARAMETER || bytes[page] ||
        !VirtualFree(mem,0,MEM_RELEASE))
        ExitProcess(2082);
}

static DWORD WINAPI report_processor(void *arg)
{
    return GetCurrentProcessorNumber();
}

static void check_thread_affinity(HMODULE kernel)
{
    BOOL (WINAPI *get)(HANDLE,GROUP_AFFINITY *)=(void *)required(kernel,"GetThreadGroupAffinity");
    BOOL (WINAPI *set)(HANDLE,const GROUP_AFFINITY *,GROUP_AFFINITY *)=(void *)required(kernel,"SetThreadGroupAffinity");
    DWORD_PTR (WINAPI *affinity)(HANDLE,DWORD_PTR)=(void *)required(kernel,"SetThreadAffinityMask");
    DWORD (WINAPI *ideal)(HANDLE,DWORD)=(void *)required(kernel,"SetThreadIdealProcessor");
    BOOL (WINAPI *fiber)(void)=(void *)required(kernel,"IsThreadAFiber");
    HANDLE self=GetCurrentThread();
    GROUP_AFFINITY original,group={.Mask=1},previous;
    if (fiber() || !get(self,&original) || original.Group || !original.Mask ||
        !set(self,&group,&previous) || previous.Mask!=original.Mask ||
        affinity(self,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        ideal(self,0)!=64 || ideal(self,64)!=0 || affinity(self,original.Mask)!=1)
        ExitProcess(2161);
    group.Group=1;
    if (set(self,&group,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(2162);

    HANDLE (WINAPI *create)(LPSECURITY_ATTRIBUTES,SIZE_T,LPTHREAD_START_ROUTINE,LPVOID,DWORD,LPDWORD)=
        (void *)required(kernel,"CreateThread");
    DWORD worker_id;
    HANDLE worker=create(NULL,0,report_processor,NULL,CREATE_SUSPENDED,&worker_id);
    BOOL (WINAPI *snapshot)(HANDLE,CONTEXT *)=(void *)required(kernel,"GetThreadContext");
    HANDLE (WINAPI *open)(DWORD,BOOL,DWORD)=(void *)required(kernel,"OpenThread");
    CONTEXT ctx,other;
    ctx.ContextFlags=CONTEXT_FULL;
    if (!worker || !snapshot(worker,&ctx) || !ctx.Rsp || !ctx.Rip || ctx.SegCs!=0x33 ||
        ctx.MxCsr!=0x1f80 || ctx.FltSave.ControlWord!=0x37f) ExitProcess(2164);
    HANDLE limited=open(THREAD_QUERY_INFORMATION,FALSE,worker_id);
    if (!limited || snapshot(limited,&ctx) || GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(limited))
        ExitProcess(2165);
    other.ContextFlags=CONTEXT_CONTROL;
    other.Rax=0xbadf00d;
    if (!snapshot(worker,&other) || ctx.Rsp!=other.Rsp || ctx.Rip!=other.Rip ||
        other.Rax!=0xbadf00d || snapshot(worker,NULL) || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(2166);
    DWORD code;
    DWORD_PTR mask=original.Mask&2 ? 2 : 1;
    if (!worker || affinity(worker,mask)!=original.Mask || !get(worker,&previous) || previous.Mask!=mask ||
        !get(self,&previous) || previous.Mask!=original.Mask ||
        ResumeThread(worker)!=1 || WaitForSingleObject(worker,10000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&code) || code!=(mask==2) || !CloseHandle(worker)) ExitProcess(2163);
}

static void check_large_pipe(void)
{
    HANDLE reader,writer;
    DWORD count=16*1024*1024+1,inbound,outbound,read,available;
    BYTE *bytes=VirtualAlloc(NULL,count,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if (!bytes || !CreatePipe(&reader,&writer,NULL,count) ||
        !GetNamedPipeInfo(reader,NULL,&outbound,&inbound,NULL) || inbound!=count || outbound!=count)
        ExitProcess(42658);
    bytes[0]=7;
    bytes[count-1]=91;
    if (!WriteFile(writer,bytes,count,&read,NULL) || read!=count) ExitProcess(42659);
    bytes[count-1]=0;
    if (!PeekNamedPipe(reader,bytes,count,&read,&available,NULL) ||
        read!=count || available!=count || bytes[count-1]!=91) ExitProcess(42660);
    bytes[0]=bytes[count-1]=0;
    if (!ReadFile(reader,bytes,count,&read,NULL) || read!=count || bytes[0]!=7 || bytes[count-1]!=91)
        ExitProcess(42661);
    if (!CloseHandle(writer) || !CloseHandle(reader) || !VirtualFree(bytes,0,MEM_RELEASE)) ExitProcess(42662);
}

static void check_native_read(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    typedef NTSTATUS (NTAPI *Read)(HANDLE,HANDLE,void *,void *,PIO_STATUS_BLOCK,void *,ULONG,LARGE_INTEGER *,ULONG *);
    Read read=(Read)required(nt,"NtReadFile"),zw=(Read)required(nt,"ZwReadFile");
    static const WCHAR path[]=L"\\\\?\\C:\\Apps\\native-read.txt";
    HANDLE h=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,7,NULL,CREATE_NEW,0,NULL);
    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    IO_STATUS_BLOCK io;
    LARGE_INTEGER pos={.QuadPart=1};
    DWORD n;
    char data[4]={0};
    if (h==INVALID_HANDLE_VALUE || !event || !WriteFile(h,"abcdef",6,&n,NULL) || n!=6 ||
        read(h,event,NULL,NULL,&io,data,2,&pos,NULL) || io.Status || io.Information!=2 ||
        data[0]!='b' || data[1]!='c' || WaitForSingleObject(event,0)!=0 ||
        SetFilePointer(h,0,NULL,FILE_CURRENT)!=3) ExitProcess(42651);
    pos.QuadPart=-2; /* FILE_USE_FILE_POINTER_POSITION */
    if (zw(h,NULL,NULL,NULL,&io,data,1,&pos,NULL) || io.Information!=1 || data[0]!='d' ||
        read(h,NULL,NULL,NULL,&io,data,4,NULL,NULL) || io.Information!=2 || data[0]!='e' || data[1]!='f' ||
        read(h,NULL,NULL,NULL,&io,data,1,NULL,NULL)!=(NTSTATUS)0xc0000011 ||
        io.Status!=(NTSTATUS)0xc0000011 || io.Information) ExitProcess(42652);
    pos.QuadPart=2;
    if (read(h,NULL,NULL,NULL,&io,NULL,0,&pos,NULL) || io.Status || io.Information ||
        SetFilePointer(h,0,NULL,FILE_CURRENT)!=6) ExitProcess(42653);
    pos.QuadPart=-1;
    io.Status=123;
    io.Information=456;
    if (read(h,NULL,NULL,NULL,&io,data,1,&pos,NULL)!=(NTSTATUS)0xc000000d ||
        io.Status!=123 || io.Information!=456 || !CloseHandle(h) || !ResetEvent(event)) ExitProcess(42654);
    h=CreateFileW(path,GENERIC_WRITE,7,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE || read(h,event,NULL,NULL,&io,data,1,NULL,NULL)!=(NTSTATUS)0xc0000022 ||
        io.Status!=123 || io.Information!=456 || WaitForSingleObject(event,0)!=WAIT_TIMEOUT ||
        !CloseHandle(event) || !CloseHandle(h) || !DeleteFileW(path)) ExitProcess(42655);
    h=CreateFileW(L"NUL",GENERIC_READ,7,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE || read(h,NULL,NULL,NULL,&io,data,0,NULL,NULL)!=(NTSTATUS)0xc0000011 ||
        io.Status!=(NTSTATUS)0xc0000011 || io.Information || !CloseHandle(h)) ExitProcess(42656);
    HANDLE writer;
    if (!CreatePipe(&h,&writer,NULL,0) || !WriteFile(writer,"xyz",3,&n,NULL) || n!=3 ||
        read(h,NULL,NULL,NULL,&io,data,4,NULL,NULL) || io.Information!=3 ||
        data[0]!='x' || data[1]!='y' || data[2]!='z' ||
        !CloseHandle(writer) || !CloseHandle(h)) ExitProcess(42657);
}

static void check_null_device(void)
{
    SECURITY_ATTRIBUTES attrs={sizeof(attrs),NULL,TRUE};
    HANDLE h=CreateFileW(L"nul",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         &attrs,OPEN_EXISTING,0,NULL);
    DWORD flags=0,n=0;
    BYTE byte=42;
    if (h==INVALID_HANDLE_VALUE || GetFileType(h)!=FILE_TYPE_CHAR ||
        !GetHandleInformation(h,&flags) || !(flags&HANDLE_FLAG_INHERIT)) ExitProcess(42201);
    if (!WriteFile(h,"abc",3,&n,NULL) || n!=3 || !ReadFile(h,&byte,1,&n,NULL) || n || byte!=42 ||
        FlushFileBuffers(h) || GetLastError()!=ERROR_INVALID_FUNCTION) ExitProcess(42202);
    HANDLE copy;
    if (!DuplicateHandle(GetCurrentProcess(),h,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !CloseHandle(h) || !WriteFile(copy,&byte,1,&n,NULL) || n!=1 || !CloseHandle(copy))
        ExitProcess(42203);
    h=CreateFileA("\\\\.\\NUL",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE || WriteFile(h,&byte,1,&n,NULL) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(h)) ExitProcess(42204);
}

static void check_console_lifetime(HMODULE kernel)
{
    BOOL (WINAPI *get_name)(DWORD,WCHAR *)=(void *)required(kernel,"GetConsoleInputExeNameW");
    BOOL (WINAPI *set_name)(LPCWSTR)=(void *)required(kernel,"SetConsoleInputExeNameW");
    BOOL (WINAPI *get_ansi)(DWORD,char *)=(void *)required(kernel,"GetConsoleInputExeNameA");
    BOOL (WINAPI *set_ansi)(LPCSTR)=(void *)required(kernel,"SetConsoleInputExeNameA");
    WCHAR image[MAX_PATH],name[MAX_PATH];
    DWORD length=GetModuleFileNameW(NULL,image,ARRAYSIZE(image));
    if (!length || length>=ARRAYSIZE(image)) ExitProcess(42191);
    while (length && image[length-1]!=L'\\' && image[length-1]!=L'/') --length;
    if (!get_name(ARRAYSIZE(name),name) || lstrcmpW(image+length,name) ||
        set_name(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        set_ansi("") || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(42192);
    char ansi[12]={0};
    if (!set_name(L"shell.exe") || !get_ansi(sizeof(ansi),ansi) || lstrcmpA(ansi,"shell.exe") ||
        !get_name(0,NULL) || GetLastError()!=ERROR_BUFFER_OVERFLOW ||
        !set_ansi("alias.exe") || !get_name(ARRAYSIZE(name),name) || lstrcmpW(name,L"alias.exe") ||
        !set_name(image+length)) ExitProcess(42193);
    BOOL (WINAPI *alloc)(void)=(void *)required(kernel,"AllocConsole");
    BOOL (WINAPI *release)(void)=(void *)required(kernel,"FreeConsole");
    BOOL (WINAPI *get)(HANDLE,DWORD *)=(void *)required(kernel,"GetConsoleMode");
    BOOL (WINAPI *display)(DWORD *)=(void *)required(kernel,"GetConsoleDisplayMode");
    BOOL (WINAPI *set)(HANDLE,DWORD)=(void *)required(kernel,"SetConsoleMode");
    BOOL (WINAPI *set_title)(const WCHAR *)=(void *)required(kernel,"SetConsoleTitleW");
    DWORD (WINAPI *get_title)(WCHAR *,DWORD)=(void *)required(kernel,"GetConsoleTitleW");
    HANDLE save[3];
    for (int i=0;i<3;i++) save[i]=GetStdHandle(STD_INPUT_HANDLE-i);
    if (!alloc() || alloc() || GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(2165);
    HANDLE in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    WCHAR title[6];
    if (!in || !out || in==out || !get(in,&mode) || !(mode&ENABLE_LINE_INPUT) ||
        !set(out,ENABLE_PROCESSED_OUTPUT) || !get(out,&mode) || mode!=ENABLE_PROCESSED_OUTPUT ||
        !set_title(L"abc") || get_title(title,6)!=3 || title[0]!='a' || title[2]!='c' || title[3])
        ExitProcess(2166);
    BOOL (WINAPI *events)(HANDLE,DWORD *)=(void *)required(kernel,"GetNumberOfConsoleInputEvents");
    BOOL (WINAPI *peek)(HANDLE,INPUT_RECORD *,DWORD,DWORD *)=(void *)required(kernel,"PeekConsoleInputA");
    BOOL (WINAPI *read)(HANDLE,INPUT_RECORD *,DWORD,DWORD *)=(void *)required(kernel,"ReadConsoleInputW");
    INPUT_RECORD record;
    DWORD count=1;
    if (!events(in,&count) || count || !peek(in,&record,1,&count) || count ||
        !read(in,&record,1,&count) || count || events(out,&count)) ExitProcess(2168);
    BOOL (WINAPI *input_page)(UINT)=(void *)required(kernel,"SetConsoleCP");
    BOOL (WINAPI *output_page)(UINT)=(void *)required(kernel,"SetConsoleOutputCP");
    BOOL (WINAPI *cursor)(HANDLE,CONSOLE_CURSOR_INFO *)=(void *)required(kernel,"GetConsoleCursorInfo");
    BOOL (WINAPI *set_cursor)(HANDLE,const CONSOLE_CURSOR_INFO *)=(void *)required(kernel,"SetConsoleCursorInfo");
    BOOL (WINAPI *info)(HANDLE,CONSOLE_SCREEN_BUFFER_INFOEX *)=(void *)required(kernel,"GetConsoleScreenBufferInfoEx");
    BOOL (WINAPI *read_rect)(HANDLE,CHAR_INFO *,COORD,COORD,SMALL_RECT *)=(void *)required(kernel,"ReadConsoleOutputW");
    BOOL (WINAPI *write_rect)(HANDLE,const CHAR_INFO *,COORD,COORD,SMALL_RECT *)=(void *)required(kernel,"WriteConsoleOutputW");
    CONSOLE_SCREEN_BUFFER_INFOEX screen={0};
    CONSOLE_CURSOR_INFO shape={20,TRUE};
    if (!input_page(CP_UTF8) || !output_page(CP_UTF8) || input_page(1252) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        info(out,&screen) || GetLastError()!=ERROR_INVALID_PARAMETER || cursor(out,NULL) ||
        GetLastError()!=ERROR_INVALID_ACCESS || set_cursor(INVALID_HANDLE_VALUE,&shape) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(2169);
    CHAR_INFO cell={0};
    SMALL_RECT area={0,0,1,1};
    COORD size={1,1}, origin={0,0};
    if (write_rect(out,&cell,size,(COORD){-1,0},&area) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        read_rect(out,&cell,size,origin,&area) || GetLastError()!=ERROR_NOT_SUPPORTED || area.Right || area.Bottom ||
        write_rect(out,&cell,size,origin,&area) || GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(2170);
    mode=~0u;
    if (display(NULL) || GetLastError()!=ERROR_INVALID_ACCESS || !display(&mode) || mode) ExitProcess(42194);
    if (!release() || get(out,&mode) || !release()) ExitProcess(2167);
    mode=~0u;
    if (display(&mode) || GetLastError()!=ERROR_INVALID_HANDLE || mode!=~0u) ExitProcess(42195);
    for (int i=0;i<3;i++) SetStdHandle(STD_INPUT_HANDLE-i,save[i]);
}

static void check_runtime_environment(HMODULE kernel)
{
    BOOL (WINAPI *in_job)(HANDLE,HANDLE,BOOL *)=(void *)required(kernel,"IsProcessInJob");
    BOOL (WINAPI *disk)(LPCSTR,DWORD *,DWORD *,DWORD *,DWORD *)=(void *)required(kernel,"GetDiskFreeSpaceA");
    BOOL (WINAPI *space)(LPCWSTR,ULARGE_INTEGER *,ULARGE_INTEGER *,ULARGE_INTEGER *)=(void *)required(kernel,"GetDiskFreeSpaceExW");
    BOOL (WINAPI *dos)(WORD,WORD,FILETIME *)=(void *)required(kernel,"DosDateTimeToFileTime");
    BOOL (WINAPI *utc)(const FILETIME *,FILETIME *)=(void *)required(kernel,"LocalFileTimeToFileTime");
    BOOL (WINAPI *zone)(const TIME_ZONE_INFORMATION *,const SYSTEMTIME *,SYSTEMTIME *)=
        (void *)required(kernel,"TzSpecificLocalTimeToSystemTime");
    BOOL member=TRUE;
    if (!in_job(GetCurrentProcess(),NULL,&member) || member || in_job(NULL,NULL,&member)) ExitProcess(2171);
    DWORD sectors,bytes,free,total;
    ULARGE_INTEGER available,capacity;
    if (space(L"C:\\",&available,&capacity,NULL) &&
        (!disk("C:\\",&sectors,&bytes,&free,&total) || sectors*bytes!=4096 ||
         free!=available.QuadPart/4096 || total!=capacity.QuadPart/4096)) ExitProcess(2172);
    SYSTEMTIME date={.wYear=2024,.wMonth=2,.wDay=29,.wHour=12},result;
    TIME_ZONE_INFORMATION tz={.Bias=-540};
    FILETIME file,local;
    if (!zone(&tz,&date,&result) || result.wDay!=29 || result.wHour!=3) ExitProcess(2173);
    if (!dos((44<<9)|(2<<5)|29,12<<11,&file)) ExitProcess(2174);
    if (!utc(&file,&local) || file.dwHighDateTime!=local.dwHighDateTime || file.dwLowDateTime!=local.dwLowDateTime) ExitProcess(2175);
    if (dos((43<<9)|(2<<5)|29,0,&file)) ExitProcess(2176);
    BOOL (WINAPI *back)(const TIME_ZONE_INFORMATION *,const SYSTEMTIME *,SYSTEMTIME *)=
        (void *)required(kernel,"SystemTimeToTzSpecificLocalTime");
    BOOL (WINAPI *tone)(DWORD,DWORD)=(void *)required(kernel,"Beep");
    if (!back(&tz,&result,&date) || date.wDay!=29 || date.wHour!=12 ||
        tone(36,10) || GetLastError()!=ERROR_INVALID_PARAMETER || !tone(750,0)) ExitProcess(2177);
}

static unsigned calendar_count,time_count;
static BOOL CALLBACK first_calendar(WCHAR *name,CALID calendar)
{
    if (name && *name && calendar==CAL_GREGORIAN) ++calendar_count;
    return FALSE;
}

static BOOL CALLBACK first_time_format(WCHAR *text)
{
    if (text && *text) ++time_count;
    return FALSE;
}

static BOOL CALLBACK time_format_ex(WCHAR *text,LPARAM param)
{
    if (text && *text) ++*(UINT *)param;
    return FALSE;
}
static BOOL CALLBACK calendar_ex(WCHAR *text,CALID calendar,WCHAR *reserved,LPARAM param)
{
    if (calendar!=CAL_GREGORIAN || reserved) ExitProcess(42183);
    return time_format_ex(text,param);
}
static BOOL CALLBACK locale_ex(WCHAR *name,DWORD flags,LPARAM param)
{
    if (!(flags&LOCALE_SPECIFICDATA)) ExitProcess(42184);
    if (lstrcmpW(name,L"ko-KR")) return TRUE;
    ++*(UINT *)param;
    return FALSE;
}
static void check_locale_enumeration(HMODULE kernel)
{
    BOOL (WINAPI *times)(TIMEFMT_ENUMPROCW,LCID,DWORD)=(void *)required(kernel,"EnumTimeFormatsW");
    BOOL (WINAPI *calendars)(CALINFO_ENUMPROCEXW,LCID,CALID,CALTYPE)=(void *)required(kernel,"EnumCalendarInfoExW");
    INT (WINAPI *info)(LCID,CALID,CALTYPE,WCHAR *,INT,DWORD *)=(void *)required(kernel,"GetCalendarInfoW");
    BOOL (WINAPI *version)(NLS_FUNCTION,const WCHAR *,NLSVERSIONINFOEX *)=(void *)required(kernel,"GetNLSVersionEx");
    DWORD id=0;
    NLSVERSIONINFOEX nls={.dwNLSVersionInfoSize=sizeof(nls)};
    if (!times(first_time_format,0x409,0) || time_count!=1 ||
        !calendars(first_calendar,0x409,CAL_GREGORIAN,CAL_SCALNAME) || calendar_count!=1 ||
        !info(0x409,CAL_GREGORIAN,CAL_ICALINTVALUE|CAL_RETURN_NUMBER,NULL,0,&id) ||
        id!=CAL_GREGORIAN) ExitProcess(2181);
    if (!version(COMPARE_STRING,L"en-US",&nls) || !nls.dwNLSVersion || nls.dwEffectiveId!=0x409)
        ExitProcess(2182);
    BOOL (WINAPI *locales_ex)(LOCALE_ENUMPROCEX,DWORD,LPARAM,void *)=(void *)required(kernel,"EnumSystemLocalesEx");
    BOOL (WINAPI *times_ex)(TIMEFMT_ENUMPROCEX,LPCWSTR,DWORD,LPARAM)=(void *)required(kernel,"EnumTimeFormatsEx");
    BOOL (WINAPI *calendars_ex)(CALINFO_ENUMPROCEXEX,LPCWSTR,CALID,LPCWSTR,CALTYPE,LPARAM)=
        (void *)required(kernel,"EnumCalendarInfoExEx");
    int (WINAPI *calendar_info)(LPCWSTR,CALID,LPCWSTR,CALTYPE,LPWSTR,int,DWORD *)=
        (void *)required(kernel,"GetCalendarInfoEx");
    int (WINAPI *format_date)(LPCWSTR,DWORD,const SYSTEMTIME *,LPCWSTR,LPWSTR,int,LPCWSTR)=
        (void *)required(kernel,"GetDateFormatEx");
    int (WINAPI *format_time)(LPCWSTR,DWORD,const SYSTEMTIME *,LPCWSTR,LPWSTR,int)=
        (void *)required(kernel,"GetTimeFormatEx");
    UINT count=0;
    id=0;
    if (!locales_ex(locale_ex,LOCALE_SPECIFICDATA,(LPARAM)&count,NULL) || count!=1 ||
        !times_ex(time_format_ex,L"ko-KR",0,(LPARAM)&count) || count!=2 ||
        !calendars_ex(calendar_ex,L"ko-KR",CAL_GREGORIAN,NULL,CAL_SCALNAME,(LPARAM)&count) || count!=3 ||
        !calendar_info(L"ko-KR",CAL_GREGORIAN,NULL,CAL_ICALINTVALUE|CAL_RETURN_NUMBER,NULL,0,&id) ||
        id!=CAL_GREGORIAN) ExitProcess(42185);
    SYSTEMTIME stamp={2024,2,4,29,13,2,5,0};
    WCHAR text[64];
    const WCHAR pattern[]=L"yyyy'년' MM'월' dd'일'",expected[]=L"2024년 02월 29일";
    if (format_date(L"ko-KR",0,&stamp,pattern,NULL,0,NULL)!=ARRAYSIZE(expected) ||
        format_date(L"ko-KR",0,&stamp,pattern,text,ARRAYSIZE(text),NULL)!=ARRAYSIZE(expected) ||
        lstrcmpW(text,expected)) ExitProcess(42186);
    if (format_time(L"ko-KR",0,&stamp,L"HH:mm:ss",text,ARRAYSIZE(text))!=9 ||
        lstrcmpW(text,L"13:02:05") ||
        format_time(L"ko-KR",0,&stamp,L"HH:mm:ss",text,8) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER)
        ExitProcess(42187);
    int (WINAPI *number_ex)(LPCWSTR,DWORD,LPCWSTR,const NUMBERFMTW *,LPWSTR,int)=
        (void *)required(kernel,"GetNumberFormatEx");
    int (WINAPI *currency_ex)(LPCWSTR,DWORD,LPCWSTR,const CURRENCYFMTW *,LPWSTR,int)=
        (void *)required(kernel,"GetCurrencyFormatEx");
    int (WINAPI *number_w)(LCID,DWORD,LPCWSTR,const NUMBERFMTW *,LPWSTR,int)=
        (void *)required(kernel,"GetNumberFormatW");
    int (WINAPI *currency_w)(LCID,DWORD,LPCWSTR,const CURRENCYFMTW *,LPWSTR,int)=
        (void *)required(kernel,"GetCurrencyFormatW");
    NUMBERFMTW numeric={2,1,3,L".",L",",1};
    CURRENCYFMTW currency={2,1,3,L".",L",",1,3,L"USD"};
    if (number_ex(L"en-US",0,L"-12345.678",&numeric,NULL,0)!=ARRAYSIZE(L"-12,345.68") ||
        !number_w(0x409,0,L"-12345.678",&numeric,text,ARRAYSIZE(text)) || lstrcmpW(text,L"-12,345.68") ||
        !currency_ex(L"en-US",0,L"12345.675",&currency,text,ARRAYSIZE(text)) || lstrcmpW(text,L"12,345.68 USD") ||
        !currency_w(0x409,LOCALE_NOUSEROVERRIDE,L"1234",NULL,text,ARRAYSIZE(text)) || lstrcmpW(text,L"$1,234.00") ||
        number_ex(L"ko-KR",0,L"bad",NULL,text,ARRAYSIZE(text)) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        currency_ex(L"en-US",0,L"1",&currency,text,3) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER)
        ExitProcess(42670);
    WCHAR long_number[301];
    for (UINT i=0;i<300;i++) long_number[i]='2';
    long_number[300]=0;
    if (number_ex(L"ko-KR",0,long_number,&numeric,NULL,0)!=403) ExitProcess(42671);
    void (WINAPI *init)(CONDITION_VARIABLE *)=(void *)required(kernel,"InitializeConditionVariable");
    DWORD (WINAPI *temp_path)(DWORD,WCHAR *)=(void *)required(kernel,"GetTempPath2W");
    CONDITION_VARIABLE cv={(void *)1};
    init(&cv);
    if (cv.Ptr || !temp_path(0,NULL)) ExitProcess(42188);
    HRESULT (WINAPI *languages)(LPWSTR,DWORD *)=
        (void *)required(GetModuleHandleW(L"kernelbase.dll"),"GetAcceptLanguagesW");
    DWORD length=ARRAYSIZE(text);
    if (languages(NULL,&length)!=E_FAIL || languages(text,&length)!=S_OK ||
        length<2 || length>=ARRAYSIZE(text) || text[length]) ExitProcess(42189);
    length=1;
    if (languages(text,&length)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) || length)
        ExitProcess(42190);
}

static void check_file_access_mode(HANDLE handle,DWORD access,DWORD mode)
{
    NTSTATUS (NTAPI *query)(HANDLE,PIO_STATUS_BLOCK,void *,ULONG,ULONG)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationFile");
    for (DWORD kind=8;kind<=16;kind+=8) {
        IO_STATUS_BLOCK io={.Status=123,.Information=456};
        DWORD data[2]={0xcdcdcdcd,0xabababab};
        if ((DWORD)query(handle,&io,data,3,kind)!=0xc0000004 ||
            io.Status!=123 || io.Information!=456 || data[0]!=0xcdcdcdcd) ExitProcess(42663);
        if (query(handle,&io,data,sizeof(data),kind) || io.Status || io.Information!=4 ||
            data[0]!=(kind==8 ? access : mode) || data[1]!=0xabababab) ExitProcess(42664+kind);
    }
}

static void check_named_pipes(HMODULE kernel)
{
    HANDLE (WINAPI *create)(LPCWSTR,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD,SECURITY_ATTRIBUTES *)=
        (void *)required(kernel,"CreateNamedPipeW");
    BOOL (WINAPI *connect)(HANDLE,OVERLAPPED *)=(void *)required(kernel,"ConnectNamedPipe");
    BOOL (WINAPI *disconnect)(HANDLE)=(void *)required(kernel,"DisconnectNamedPipe");
    BOOL (WINAPI *wait)(LPCWSTR,DWORD)=(void *)required(kernel,"WaitNamedPipeW");
    BOOL (WINAPI *mode)(HANDLE,DWORD *,DWORD *,DWORD *)=(void *)required(kernel,"SetNamedPipeHandleState");
    BOOL (WINAPI *cancel)(HANDLE)=(void *)required(kernel,"CancelIo");
    BOOL (WINAPI *result)(HANDLE,OVERLAPPED *,DWORD *,BOOL)=(void *)required(kernel,"GetOverlappedResult");
    BOOL (WINAPI *exchange)(HANDLE,void *,DWORD,void *,DWORD,DWORD *,OVERLAPPED *)=
        (void *)required(kernel,"TransactNamedPipe");
    static const WCHAR path[]=L"\\\\.\\pipe\\execute-bundled-pipe";
    DWORD flags=PIPE_READMODE_MESSAGE;
    HANDLE server=create(path,PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED,PIPE_TYPE_MESSAGE|flags,1,1024,1024,50,NULL);
    if (server==INVALID_HANDLE_VALUE) ExitProcess(22000+GetLastError());
    OVERLAPPED io={.hEvent=CreateEventW(NULL,TRUE,FALSE,NULL)};
    if (!io.hEvent || !wait(path,1000) || connect(server,&io) || GetLastError()!=ERROR_IO_PENDING)
        ExitProcess(2191);
    HANDLE client=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    DWORD n;
    if (client==INVALID_HANDLE_VALUE || WaitForSingleObject(io.hEvent,5000)!=0 ||
        !result(server,&io,&n,FALSE) || !mode(client,&flags,NULL,NULL)) ExitProcess(2192);
    check_file_access_mode(server,FILE_GENERIC_READ|FILE_GENERIC_WRITE,0);
    check_file_access_mode(client,FILE_GENERIC_READ|FILE_GENERIC_WRITE,0x20);
    char buf[5];
    HMODULE adv=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *impersonate)(HANDLE)=(void *)required(adv,"ImpersonateNamedPipeClient");
    BOOL (WINAPI *revert)(void)=(void *)required(adv,"RevertToSelf");
    if (impersonate(server) || GetLastError()!=ERROR_CANNOT_IMPERSONATE ||
        SetFileCompletionNotificationModes(server,4) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !SetFileCompletionNotificationModes(server,FILE_SKIP_COMPLETION_PORT_ON_SUCCESS)) ExitProcess(2267);
    if (!WriteFile(server,"42",2,&n,NULL) || !exchange(client,"abc",3,buf,5,&n,NULL) ||
        n!=2 || buf[0]!='4' || buf[1]!='2') ExitProcess(2193);
    if (ReadFile(server,buf,2,&n,NULL) || GetLastError()!=ERROR_MORE_DATA || n!=2 ||
        buf[0]!='a' || buf[1]!='b' || !ReadFile(server,buf,5,&n,NULL) || n!=1 || buf[0]!='c')
        ExitProcess(2194);
    if (!impersonate(server) || !revert() || !FreeLibrary(adv)) ExitProcess(2268);
    if (!disconnect(server) || !CloseHandle(client) || !ResetEvent(io.hEvent) ||
        connect(server,&io) || GetLastError()!=ERROR_IO_PENDING || !cancel(server) ||
        WaitForSingleObject(io.hEvent,5000)!=0 || result(server,&io,&n,FALSE) ||
        GetLastError()!=ERROR_OPERATION_ABORTED) ExitProcess(2195);
    CloseHandle(io.hEvent);
    CloseHandle(server);

    HANDLE (WINAPI *create_a)(LPCSTR,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD,SECURITY_ATTRIBUTES *)=
        (void *)required(kernel,"CreateNamedPipeA");
    BOOL (WINAPI *wait_a)(LPCSTR,DWORD)=(void *)required(kernel,"WaitNamedPipeA");
    static const char ansi[]="\\\\.\\pipe\\execute-bundled-pipe";
    server=create_a(ansi,PIPE_ACCESS_DUPLEX,PIPE_TYPE_BYTE,1,256,256,50,NULL);
    if (server==INVALID_HANDLE_VALUE || !wait_a(ansi,1000) || !wait(path,1000)) ExitProcess(42661);
    client=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    if (client==INVALID_HANDLE_VALUE || !WriteFile(client,"ok",2,&n,NULL) || n!=2 ||
        !ReadFile(server,buf,2,&n,NULL) || n!=2 || buf[0]!='o' || buf[1]!='k' ||
        !CloseHandle(client) || !CloseHandle(server)) ExitProcess(42662);
}

static void check_completion_port(HMODULE kernel)
{
    HANDLE (WINAPI *create)(HANDLE,HANDLE,ULONG_PTR,DWORD)=(void *)required(kernel,"CreateIoCompletionPort");
    BOOL (WINAPI *post)(HANDLE,DWORD,ULONG_PTR,OVERLAPPED *)=(void *)required(kernel,"PostQueuedCompletionStatus");
    BOOL (WINAPI *take)(HANDLE,DWORD *,ULONG_PTR *,OVERLAPPED **,DWORD)=(void *)required(kernel,"GetQueuedCompletionStatus");
    BOOL (WINAPI *cancel)(HANDLE)=(void *)required(kernel,"CancelIo");
    BOOL (WINAPI *pair)(HANDLE *,HANDLE *,SECURITY_ATTRIBUTES *,DWORD)=(void *)required(kernel,"CreatePipe");
    HANDLE port=create(INVALID_HANDLE_VALUE,NULL,0,1),input,output;
    OVERLAPPED io={0},*done=NULL;
    ULONG_PTR token=0,key=0x12345678abcdef00ULL;
    DWORD count;
    if (!port || !post(port,313,key,&io) || !take(port,&count,&token,&done,5000) ||
        count!=313 || token!=key || done!=&io || take(port,&count,&token,&done,0) ||
        GetLastError()!=WAIT_TIMEOUT || done) ExitProcess(2211);
    if (!pair(&input,&output,NULL,0) || create(input,port,key,0)!=port ||
        create(input,port,32,0) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(2212);
    check_file_access_mode(input,FILE_GENERIC_READ|FILE_WRITE_ATTRIBUTES,0x20);
    check_file_access_mode(output,FILE_GENERIC_WRITE|FILE_READ_ATTRIBUTES,0x20);
    char buffer[3];
    if (ReadFile(input,buffer,3,NULL,&io) || GetLastError()!=ERROR_IO_PENDING ||
        !WriteFile(output,"abc",3,&count,NULL) || !take(port,&count,&token,&done,5000) ||
        count!=3 || token!=key || done!=&io || buffer[2]!='c') ExitProcess(2213);
    if (ReadFile(input,buffer,3,NULL,&io) || GetLastError()!=ERROR_IO_PENDING || !cancel(input) ||
        take(port,&count,&token,&done,5000) || GetLastError()!=ERROR_OPERATION_ABORTED ||
        count || done!=&io || token!=key) ExitProcess(2214);
    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    io.hEvent=event;
    if (ReadFile(input,buffer,3,NULL,&io) || GetLastError()!=ERROR_IO_PENDING ||
        !WriteFile(output,"Y",1,&count,NULL) || WaitForSingleObject(event,5000)!=0 ||
        !take(port,&count,&token,&done,5000) || done!=&io || count!=1 || buffer[0]!='Y' ||
        !ResetEvent(event)) ExitProcess(2216);
    io.hEvent=(HANDLE)((ULONG_PTR)event|1);
    if (ReadFile(input,buffer,3,NULL,&io) || GetLastError()!=ERROR_IO_PENDING ||
        !WriteFile(output,"X",1,&count,NULL) || WaitForSingleObject(event,5000)!=0 ||
        buffer[0]!='X' || take(port,&count,&token,&done,0) || GetLastError()!=WAIT_TIMEOUT) ExitProcess(2215);
    static const WCHAR path[]=L"C:\\Apps\\completion.dat";
    HANDLE disk=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,CREATE_ALWAYS,0,NULL),copy;
    if (disk==INVALID_HANDLE_VALUE || create(disk,port,key,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !CloseHandle(disk)) ExitProcess(42401);
    disk=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,NULL);
    io.hEvent=event;
    if (disk==INVALID_HANDLE_VALUE || create(disk,port,key,0)!=port ||
        !WriteFile(disk,"xyz",3,&count,&io) || count!=3 || io.Internal || io.InternalHigh!=3 ||
        !take(port,&count,&token,&done,5000) || done!=&io || count!=3 || token!=key ||
        !DuplicateHandle(GetCurrentProcess(),disk,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !CloseHandle(disk) || create(copy,port,99,0) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(42402);
    io.Offset=1;
    if (!ReadFile(copy,buffer,3,&count,&io) || count!=2 || buffer[0]!='y' || buffer[1]!='z' ||
        !take(port,&count,&token,&done,5000) || count!=2 || token!=key || done!=&io) ExitProcess(42403);
    io.hEvent=(HANDLE)((ULONG_PTR)event|1);
    if (!ResetEvent(event) || !ReadFile(copy,buffer,1,&count,&io) || WaitForSingleObject(event,0)!=0 ||
        take(port,&count,&token,&done,0) || GetLastError()!=WAIT_TIMEOUT) ExitProcess(42404);
    io.hEvent=event;
    if (!SetFileCompletionNotificationModes(copy,FILE_SKIP_COMPLETION_PORT_ON_SUCCESS) ||
        !ResetEvent(event) || !ReadFile(copy,buffer,1,&count,&io) || WaitForSingleObject(event,0)!=0 ||
        take(port,&count,&token,&done,0) || GetLastError()!=WAIT_TIMEOUT || !CloseHandle(copy)) ExitProcess(42405);
    CloseHandle(event);
    CloseHandle(input);
    CloseHandle(output);
    CloseHandle(port);
}

static void check_directory_packets(HMODULE kernel)
{
    HANDLE (WINAPI *create)(HANDLE,HANDLE,ULONG_PTR,DWORD)=(void *)required(kernel,"CreateIoCompletionPort");
    BOOL (WINAPI *take)(HANDLE,DWORD *,ULONG_PTR *,OVERLAPPED **,DWORD)=(void *)required(kernel,"GetQueuedCompletionStatus");
    BOOL (WINAPI *notify)(HANDLE,void *,DWORD,BOOL,DWORD,DWORD *,OVERLAPPED *,LPOVERLAPPED_COMPLETION_ROUTINE)=
        (void *)required(kernel,"ReadDirectoryChangesW");
    BOOL (WINAPI *cancel)(HANDLE,OVERLAPPED *)=(void *)required(kernel,"CancelIoEx");
    BOOL (WINAPI *move)(LPCWSTR,LPCWSTR)=(void *)required(kernel,"MoveFileW");
    HANDLE folder=CreateFileW(L"C:\\Apps",FILE_LIST_DIRECTORY,7,NULL,OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED|FILE_FLAG_BACKUP_SEMANTICS,NULL);
    HANDLE port=create(folder,NULL,77,1),event=CreateEventW(NULL,TRUE,FALSE,NULL);
    OVERLAPPED io={.hEvent=event},*done=NULL;
    DWORD data[96],count,filter=FILE_NOTIFY_CHANGE_FILE_NAME;
    ULONG_PTR key;
    FILE_NOTIFY_INFORMATION *record=(void *)data;
    static const WCHAR path[]=L"C:\\Apps\\packet.txt",target[]=L"C:\\Apps\\new.txt";
    if (folder==INVALID_HANDLE_VALUE || !port || !event ||
        !notify(folder,data,sizeof(data),TRUE,filter,NULL,&io,NULL) || io.Internal!=0x103) ExitProcess(42411);
    HANDLE file=CreateFileW(path,GENERIC_WRITE,3,NULL,CREATE_NEW,0,NULL);
    if (file==INVALID_HANDLE_VALUE || !CloseHandle(file) ||
        !take(port,&count,&key,&done,5000) || key!=77 || done!=&io || io.Internal ||
        count!=io.InternalHigh || count<32 || record->NextEntryOffset ||
        record->Action!=FILE_ACTION_ADDED || record->FileNameLength!=20 ||
        record->FileName[0]!='p' || record->FileName[9]!='t' || WaitForSingleObject(event,0)!=0)
        ExitProcess(42412);
    /* The rename happens while the guest is between read requests. */
    if (!move(path,target) || !notify(folder,data,sizeof(data),FALSE,FILE_NOTIFY_CHANGE_DIR_NAME,NULL,&io,NULL) ||
        !take(port,&count,&key,&done,5000) || key!=77 || done!=&io || count<58 ||
        record->Action!=FILE_ACTION_RENAMED_OLD_NAME || record->NextEntryOffset!=32) ExitProcess(42413);
    record=(void *)((BYTE *)data+record->NextEntryOffset);
    if (record->NextEntryOffset || record->Action!=FILE_ACTION_RENAMED_NEW_NAME ||
        record->FileNameLength!=14 || record->FileName[0]!='n') ExitProcess(42414);
    if (!notify(folder,data,sizeof(data),TRUE,filter,NULL,&io,NULL) ||
        !cancel(folder,&io) || take(port,&count,&key,&done,5000) ||
        GetLastError()!=ERROR_OPERATION_ABORTED || key!=77 || count || done!=&io)
        ExitProcess(42415);
    if (!CloseHandle(folder) || !CloseHandle(port) || !CloseHandle(event) || !DeleteFileW(target))
        ExitProcess(42416);
}

static void check_profile_file(HMODULE kernel)
{
    UINT (WINAPI *number)(LPCWSTR,LPCWSTR,INT,LPCWSTR)=(void *)required(kernel,"GetPrivateProfileIntW");
    BOOL (WINAPI *write)(LPCWSTR,LPCWSTR,LPCWSTR,LPCWSTR)=(void *)required(kernel,"WritePrivateProfileStringW");
    INT (WINAPI *read)(LPCWSTR,LPCWSTR,LPCWSTR,LPWSTR,UINT,LPCWSTR)=(void *)required(kernel,"GetPrivateProfileStringW");
    static const WCHAR path[]=L"C:\\Apps\\settings.ini";
    WCHAR value[12];
    if (number(L"Console",L"Width",91,path)!=91 ||
        !write(L"Console",L"Width",L"0x2a",path)) ExitProcess(2221);
    if (number(L"CONSOLE",L"width",0,path)!=42 ||
        !write(L"Console",L"Font",L"\"Mono\"",path) ||
        read(L"Console",L"Font",NULL,value,12,path)!=4 || value[0]!='M' || value[3]!='o' || value[4])
        ExitProcess(2222);
    if (!write(L"Console",L"Width",NULL,path) || number(L"Console",L"Width",7,path)!=7 ||
        !write(L"Console",NULL,NULL,path) || read(L"Console",L"Font",NULL,value,12,path))
        ExitProcess(2223);
}

static void check_file_association(void)
{
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    HRESULT (WINAPI *create)(REFIID,void **)=(void *)required(shell,"SHCreateAssociationRegistration");
    void (WINAPI *release)(void *)=(void *)required(shell,"SHFree");
    static const GUID iid={0x4e530b0a,0xe611,0x4c77,{0xa3,0xac,0x90,0x31,0xd0,0x22,0x28,0x1b}};
    IApplicationAssociationRegistration *registration;
    WCHAR *name;
    if (create(&iid,(void **)&registration)!=S_OK ||
        IApplicationAssociationRegistration_QueryCurrentDefault(registration,L".execmime",
            AT_FILEEXTENSION,AL_EFFECTIVE,&name)!=S_OK || !name || lstrcmpW(name,L"Execute.Test"))
        ExitProcess(42520);
    release(name);
    if (IApplicationAssociationRegistration_QueryCurrentDefault(registration,L"https",AT_URLPROTOCOL,
            AL_EFFECTIVE,&name)!=HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION) || name ||
        IApplicationAssociationRegistration_QueryCurrentDefault(registration,L"missing-dot",AT_FILEEXTENSION,
            AL_EFFECTIVE,&name)!=E_INVALIDARG || IApplicationAssociationRegistration_Release(registration))
        ExitProcess(42521);
    FreeLibrary(shell);
}

static void check_layout_id(void)
{
    WCHAR wide[KL_NAMELENGTH];
    char ansi[KL_NAMELENGTH+1];
    ansi[KL_NAMELENGTH]='!';
    if (!GetKeyboardLayoutNameW(wide) || !GetKeyboardLayoutNameA(ansi) ||
        ansi[KL_NAMELENGTH]!='!' || ansi[KL_NAMELENGTH-1]) ExitProcess(42740);
    for (unsigned i=0;i<KL_NAMELENGTH;++i)
        if ((BYTE)ansi[i]!=wide[i]) ExitProcess(42741);
    if (GetKeyNameTextW(0x001e0000,wide,KL_NAMELENGTH)!=1 || wide[0]!='A' || wide[1] ||
        GetKeyNameTextW(0x001c0000,wide,KL_NAMELENGTH)!=5 || lstrcmpW(wide,L"Enter") ||
        GetKeyNameTextW(0x011c0000,wide,4)!=3 || lstrcmpW(wide,L"Num") ||
        GetKeyNameTextW(0x001e0000,wide,1) || wide[0]) ExitProcess(42742);
    if (VkKeyScanA('a')!='A' || VkKeyScanA('A')!=MAKEWORD('A',1) ||
        VkKeyScanExA('@',GetKeyboardLayout(0))!=MAKEWORD('2',1) ||
        VkKeyScanExA(' ',NULL)!=VK_SPACE) ExitProcess(42743);
}

static void check_menu_item_info(void)
{
    HMENU menu=CreatePopupMenu(),child=CreatePopupMenu();
    MENUITEMINFOW entry={sizeof(entry),MIIM_ID|MIIM_STRING|MIIM_STATE|MIIM_DATA,0,MFS_CHECKED,72};
    entry.dwTypeData=L"&Hello";
    entry.dwItemData=0x1234567887654321ULL;
    if (!menu || !child || !InsertMenuItemW(child,0,TRUE,&entry) ||
        !AppendMenuW(menu,MF_POPUP,(UINT_PTR)child,L"Options") ||
        !AppendMenuW(menu,MF_SEPARATOR,0,NULL)) ExitProcess(42730);
    MENUITEMINFOW info={sizeof(info),MIIM_ID|MIIM_SUBMENU|MIIM_STRING|MIIM_FTYPE};
    if (!GetMenuItemInfoW(menu,0,TRUE,&info) || info.cch!=7 || info.hSubMenu!=child ||
        info.fType!=MFT_STRING) ExitProcess(42731);
    WCHAR text[6]={0,0,0,0,'!',0};
    info.fMask=MIIM_STRING|MIIM_ID|MIIM_STATE|MIIM_DATA;
    info.cch=4;
    info.dwTypeData=text;
    if (!GetMenuItemInfoW(menu,72,FALSE,&info) || info.cch!=3 || info.hSubMenu ||
        info.wID!=72 || info.dwItemData!=entry.dwItemData || info.fState!=MFS_CHECKED ||
        lstrcmpW(text,L"&He") || text[4]!='!') ExitProcess(42732);
    info.cbSize=sizeof(info)-sizeof(info.hbmpItem);
    info.fMask=MIIM_TYPE|MIIM_STATE;
    if (!GetMenuItemInfoW(menu,1,TRUE,&info) || info.fType!=MFT_SEPARATOR ||
        info.dwTypeData || info.cch || info.fState!=MFS_DISABLED) ExitProcess(42733);
    info.fMask=MIIM_TYPE|MIIM_STRING;
    if (GetMenuItemInfoW(menu,0,TRUE,&info) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(42734);
    if (!IsMenu(menu) || !InsertMenuW(child,0,MF_BYPOSITION,71,L"\xd55c\xae00") ||
        GetMenuStringW(menu,71,NULL,0,MF_BYCOMMAND)!=2 ||
        GetMenuStringW(child,0,text,2,MF_BYPOSITION)!=1 || text[0]!=0xd55c || text[1] ||
        !ModifyMenuW(menu,71,MF_BYCOMMAND,71,L"First") ||
        GetMenuStringW(menu,71,text,6,MF_BYCOMMAND)!=5 || lstrcmpW(text,L"First")) ExitProcess(42736);
    if (!CheckMenuRadioItem(menu,71,72,71,MF_BYCOMMAND) ||
        !(GetMenuState(child,0,MF_BYPOSITION)&MF_CHECKED) ||
        (GetMenuState(menu,72,MF_BYCOMMAND)&MF_CHECKED) ||
        !CheckMenuRadioItem(child,0,1,1,MF_BYPOSITION) ||
        (GetMenuState(child,71,MF_BYCOMMAND)&MF_CHECKED) ||
        GetMenuState(menu,0,MF_BYPOSITION)!=(MF_POPUP|(2<<8))) ExitProcess(42737);
    info.cbSize=sizeof(info);
    info.fMask=MIIM_FTYPE|MIIM_STATE;
    if (!GetMenuItemInfoW(child,71,FALSE,&info) || !(info.fType&MFT_RADIOCHECK) ||
        (info.fState&MFS_CHECKED) || !GetMenuItemInfoW(child,72,FALSE,&info) ||
        !(info.fType&MFT_RADIOCHECK) || !(info.fState&MFS_CHECKED)) ExitProcess(42738);
    if (!AppendMenuW(child,MF_OWNERDRAW,73,(LPCWSTR)(UINT_PTR)0x1234567812345678ULL))
        ExitProcess(42739);
    info.fMask=MIIM_DATA|MIIM_FTYPE;
    if (!GetMenuItemInfoW(child,73,FALSE,&info) || info.fType!=MFT_OWNERDRAW ||
        info.dwItemData!=0x1234567812345678ULL) ExitProcess(42743);
    info.fMask=MIIM_ID;
    if (GetMenuItemInfoW(menu,76,FALSE,&info) || GetLastError()!=ERROR_MENU_ITEM_NOT_FOUND ||
        !DestroyMenu(menu)) ExitProcess(42735);
}

static __declspec(noinline) void check_host_name(void)
{
    HMODULE module=LoadLibraryW(L"ws2_32.dll");
    int (WINAPI *startup)(WORD,WSADATA *)=(void *)required(module,"WSAStartup");
    int (WINAPI *cleanup)(void)=(void *)required(module,"WSACleanup");
    int (WINAPI *hostname)(WCHAR *,int)=(void *)required(module,"GetHostNameW");
    int (WINAPI *last_error)(void)=(void *)required(module,"WSAGetLastError");
    WSADATA wsa;
    WCHAR name[256],expected[256];
    DWORD size=ARRAYSIZE(expected);
    if (startup(MAKEWORD(2,2),&wsa) ||
        !GetComputerNameExW(ComputerNameDnsHostname,expected,&size) || !size) ExitProcess(42720);
    name[0]='!';
    if (hostname(name,size)!=SOCKET_ERROR || last_error()!=WSAEFAULT || name[0]!='!' ||
        hostname(NULL,size+1)!=SOCKET_ERROR || last_error()!=WSAEFAULT) ExitProcess(42721);
    if (hostname(name,size+1) || lstrcmpW(name,expected) || cleanup()) ExitProcess(42722);
    char ansi[256];
    size=0;
    if (GetComputerNameA(NULL,&size) || GetLastError()!=ERROR_BUFFER_OVERFLOW ||
        size<2 || size>sizeof(ansi)) ExitProcess(42723);
    DWORD capacity=size;
    if (!GetComputerNameA(ansi,&size) || size+1!=capacity || ansi[size]) ExitProcess(42724);
}

static void check_explicit_app_id(void)
{
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    HRESULT (WINAPI *set)(PCWSTR)=(void *)required(shell,"SetCurrentProcessExplicitAppUserModelID");
    HRESULT (WINAPI *get)(PWSTR *)=(void *)required(shell,"GetCurrentProcessExplicitAppUserModelID");
    void (WINAPI *release)(void *)=(void *)required(LoadLibraryW(L"combase.dll"),"CoTaskMemFree");
    PWSTR value=(PWSTR)1;
    WCHAR name[129]=L"Example.Editor";
    if (get(&value)!=E_FAIL || value || set(name)!=S_OK) ExitProcess(42710);
    name[0]='X';
    if (get(&value)!=S_OK || !value || lstrcmpW(value,L"Example.Editor")) ExitProcess(42711);
    for (unsigned i=0;i<127;++i) name[i]=L'a';
    name[127]=0;
    if (set(name)!=S_OK || lstrcmpW(value,L"Example.Editor")) ExitProcess(42712);
    release(value);
    name[127]='b';
    name[128]=0;
    if (set(name)!=E_INVALIDARG || get(&value)!=S_OK || !value) ExitProcess(42713);
    name[127]=0;
    if (lstrcmpW(value,name)) ExitProcess(42714);
    release(value);
    if (set(L"")!=S_OK || get(&value)!=E_FAIL || value) ExitProcess(42715);
}

static void check_localized_names(HMODULE kernel)
{
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    HRESULT (WINAPI *set)(PCWSTR,PCWSTR,int)=(void *)required(shell,"SHSetLocalizedName");
    HRESULT (WINAPI *get)(PCWSTR,PWSTR,UINT,int *)=(void *)required(shell,"SHGetLocalizedName");
    HRESULT (WINAPI *remove_name)(PCWSTR)=(void *)required(shell,"SHRemoveLocalizedName");
    BOOL (WINAPI *write)(LPCWSTR,LPCWSTR,LPCWSTR,LPCWSTR)=(void *)required(kernel,"WritePrivateProfileStringW");
    DWORD (WINAPI *read)(LPCWSTR,LPCWSTR,LPCWSTR,LPWSTR,DWORD,LPCWSTR)=(void *)required(kernel,"GetPrivateProfileStringW");
    static const WCHAR folder[]=L"C:\\Apps\\Names", file[]=L"C:\\Apps\\Names\\Item.txt";
    static const WCHAR ini[]=L"C:\\Apps\\Names\\desktop.ini";
    static const WCHAR module[]=L"%SystemRoot%\\System32\\\xd55c\xae00.dll";
    WCHAR buffer[MAX_PATH];
    int id=11;

    buffer[0]='!';
    if (get(folder,buffer,ARRAYSIZE(buffer),&id)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        buffer[0]!='!' || id!=11 || !CreateDirectoryW(folder,NULL)) ExitProcess(42501);
    HANDLE h=CreateFileW(file,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE || !CloseHandle(h)) ExitProcess(42502);
    if (set(folder,module,123)!=S_OK) ExitProcess(42503);
    DWORD attrs=GetFileAttributesW(ini), flags=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM;
    if (attrs==INVALID_FILE_ATTRIBUTES || (attrs&flags)!=flags ||
        !(GetFileAttributesW(folder)&FILE_ATTRIBUTE_READONLY)) ExitProcess(42504);
    if (get(folder,buffer,ARRAYSIZE(buffer),&id)!=S_OK || id!=123 || lstrcmpW(buffer,module))
        ExitProcess(42505);
    if (get(folder,buffer,4,&id)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        id!=123 || lstrcmpW(buffer,L"%Sy")) ExitProcess(42506);
    if (!write(L".ShellClassInfo",L"InfoTip",L"keep",ini) ||
        set(file,L"C:\\Path,with,commas.dll",-17)!=S_OK) ExitProcess(42507);
    if (!read(L"LocalizedFileNames",L"Item.txt",NULL,buffer,ARRAYSIZE(buffer),ini) ||
        lstrcmpW(buffer,L"@C:\\Path,with,commas.dll,17") ||
        get(file,buffer,ARRAYSIZE(buffer),&id)!=S_OK || id!=-17 ||
        lstrcmpW(buffer,L"C:\\Path,with,commas.dll")) ExitProcess(42508);
    if (remove_name(file)!=S_OK || read(L"LocalizedFileNames",L"Item.txt",NULL,buffer,ARRAYSIZE(buffer),ini) ||
        !read(L".ShellClassInfo",L"LocalizedResourceName",NULL,buffer,ARRAYSIZE(buffer),ini) ||
        lstrcmpW(buffer,L"@%SystemRoot%\\System32\\\xd55c\xae00.dll,-123")) ExitProcess(42509);
    if (remove_name(folder)!=S_OK || remove_name(folder)!=S_OK ||
        get(folder,buffer,ARRAYSIZE(buffer),&id)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        buffer[0] || id || read(L".ShellClassInfo",L"InfoTip",NULL,buffer,ARRAYSIZE(buffer),ini)!=4 ||
        lstrcmpW(buffer,L"keep")) ExitProcess(42510);
    if (!write(L".ShellClassInfo",L"InfoTip",NULL,ini) || set(folder,module,42)!=S_OK ||
        remove_name(folder)!=S_OK || GetFileAttributesW(ini)!=INVALID_FILE_ATTRIBUTES ||
        !FreeLibrary(shell)) ExitProcess(42511);
}

static void check_thread_context(HMODULE kernel)
{
    BOOL (WINAPI *init)(void *,DWORD,CONTEXT **,DWORD *)=(void *)required(kernel,"InitializeContext");
    BOOL (WINAPI *copy)(CONTEXT *,DWORD,CONTEXT *)=(void *)required(kernel,"CopyContext");
    BOOL (WINAPI *set)(CONTEXT *,DWORD64)=(void *)required(kernel,"SetXStateFeaturesMask");
    BOOL (WINAPI *get)(CONTEXT *,DWORD64 *)=(void *)required(kernel,"GetXStateFeaturesMask");
    static BYTE data[2][sizeof(CONTEXT)+96];
    CONTEXT *a,*b;
    DWORD size=0;
    DWORD64 mask;
    if (init(NULL,CONTEXT_ALL,&a,&size) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        size>sizeof(data[0])-1 || !init(data[0]+1,CONTEXT_ALL,&a,&size) ||
        !init(data[1]+1,CONTEXT_ALL,&b,&size) || ((ULONG_PTR)a&15) || ((ULONG_PTR)b&15)) ExitProcess(2224);
    a->Rbx=42;
    b->Rbx=0;
    if (!copy(b,CONTEXT_INTEGER,a) || b->Rbx!=42 || !set(b,3) || !get(b,&mask) || mask!=3)
        ExitProcess(2225);
}

static volatile ULONG_PTR callback_value;
static volatile DWORD callback_thread;
static HANDLE waiting_event;
static DWORD (WINAPI *alertable_sleep)(DWORD,BOOL);

static void CALLBACK record_callback(ULONG_PTR value)
{
    callback_value=callback_value*10+value;
    callback_thread=GetCurrentThreadId();
}

static DWORD WINAPI wait_callback(void *param)
{
    SetEvent(waiting_event);
    return alertable_sleep(5000,TRUE);
}

static void check_guest_apc(HMODULE kernel)
{
    DWORD (WINAPI *queue)(PAPCFUNC,HANDLE,ULONG_PTR)=(void *)required(kernel,"QueueUserAPC");
    HANDLE (WINAPI *create)(LPSECURITY_ATTRIBUTES,SIZE_T,LPTHREAD_START_ROUTINE,LPVOID,DWORD,LPDWORD)=
        (void *)required(kernel,"CreateThread");
    alertable_sleep=(void *)required(kernel,"SleepEx");
    HANDLE self=GetCurrentThread();
    if (!queue(record_callback,self,4) || !queue(record_callback,self,2) ||
        alertable_sleep(0,FALSE) || callback_value) ExitProcess(2231);
    if (alertable_sleep(0,TRUE)!=WAIT_IO_COMPLETION || callback_value!=42 ||
        callback_thread!=GetCurrentThreadId() || alertable_sleep(0,TRUE)) ExitProcess(2232);
    DWORD tid,exit_code;
    waiting_event=CreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE thread=create(NULL,0,wait_callback,NULL,0,&tid);
    if (!thread || WaitForSingleObject(waiting_event,5000)!=0 || !queue(record_callback,thread,7) ||
        WaitForSingleObject(thread,6000)!=0 || !GetExitCodeThread(thread,&exit_code) ||
        exit_code!=WAIT_IO_COMPLETION || callback_thread!=tid || callback_value!=427) ExitProcess(2233);
    CloseHandle(thread);
    CloseHandle(waiting_event);
}

static void check_range_locks(HMODULE kernel)
{
    BOOL (WINAPI *lock)(HANDLE,DWORD,DWORD,DWORD,DWORD,OVERLAPPED *)=(void *)required(kernel,"LockFileEx");
    BOOL (WINAPI *unlock)(HANDLE,DWORD,DWORD,DWORD,OVERLAPPED *)=(void *)required(kernel,"UnlockFileEx");
    static const WCHAR path[]=L"C:\\Apps\\locks.dat";
    HANDLE first=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,CREATE_ALWAYS,0,NULL);
    HANDLE second=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,OPEN_EXISTING,0,NULL);
    OVERLAPPED io={.Offset=3,.OffsetHigh=1};
    DWORD flags=LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY;
    if (first==INVALID_HANDLE_VALUE || second==INVALID_HANDLE_VALUE ||
        !lock(first,LOCKFILE_FAIL_IMMEDIATELY,0,7,0,&io) ||
        !lock(second,LOCKFILE_FAIL_IMMEDIATELY,0,7,0,&io) ||
        !unlock(second,0,7,0,&io) || lock(second,flags,0,7,0,&io) ||
        GetLastError()!=ERROR_LOCK_VIOLATION || !unlock(first,0,7,0,&io) ||
        !lock(second,flags,0,7,0,&io) || !unlock(second,0,7,0,&io)) ExitProcess(2241);
    CloseHandle(second);
    CloseHandle(first);
}

static void check_display_reopen(HMODULE user)
{
    HWINSTA (WINAPI *create)(LPCWSTR,DWORD,ACCESS_MASK,SECURITY_ATTRIBUTES *)=
        (void *)required(user,"CreateWindowStationW");
    BOOL (WINAPI *close)(HWINSTA)=(void *)required(user,"CloseWindowStation");
    HDESK (WINAPI *desk)(LPCWSTR,LPCWSTR,DEVMODEW *,DWORD,ACCESS_MASK,SECURITY_ATTRIBUTES *)=
        (void *)required(user,"CreateDesktopW");
    BOOL (WINAPI *close_desk)(HDESK)=(void *)required(user,"CloseDesktop");
    BOOL (WINAPI *set)(HWINSTA)=(void *)required(user,"SetProcessWindowStation");
    HWINSTA original=GetProcessWindowStation();
    HWINSTA first=create(NULL,0,GENERIC_READ|WINSTA_CREATEDESKTOP,NULL);
    HWINSTA second=create(L"",0,GENERIC_READ|WINSTA_CREATEDESKTOP,NULL);
    if (!first || !second || first==second || !original || !close(first)) ExitProcess(42650);
    if (create(NULL,1,GENERIC_READ,NULL) || GetLastError()!=ERROR_ALREADY_EXISTS) ExitProcess(42651);
    if (!set(second)) ExitProcess(42652);
    HDESK a=desk(L"TestDisplay",NULL,NULL,0,GENERIC_ALL,NULL);
    HDESK b=desk(L"testDISPLAY",NULL,NULL,0,GENERIC_READ,NULL);
    if (!a || !b || a==b || !close_desk(a) || !close_desk(b) || !set(original) || !close(second))
        ExitProcess(42653);

    /* A new security descriptor is ignored on reopen. An empty DACL on
       the existing object denies access even with a NULL descriptor. */
    ACL empty={.AclRevision=ACL_REVISION,.AclSize=sizeof(empty)};
    SECURITY_DESCRIPTOR sd={.Revision=SECURITY_DESCRIPTOR_REVISION,
                            .Control=SE_DACL_PRESENT,.Dacl=&empty};
    SECURITY_ATTRIBUTES security={sizeof(security),&sd,FALSE};
    first=create(NULL,1,GENERIC_ALL,&security);
    if (!first || create(NULL,0,WINSTA_READATTRIBUTES,NULL) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !close(first)) ExitProcess(42654);
}

static void check_user_objects(HMODULE kernel)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HWINSTA (WINAPI *station)(void)=(void *)required(user,"GetProcessWindowStation");
    HDESK (WINAPI *desktop)(DWORD)=(void *)required(user,"GetThreadDesktop");
    BOOL (WINAPI *info)(HANDLE,int,void *,DWORD,DWORD *)=(void *)required(user,"GetUserObjectInformationW");
    BOOL (WINAPI *sending)(void)=(void *)required(user,"InSendMessage");
    DWORD (WINAPI *sending_ex)(void *)=(void *)required(user,"InSendMessageEx");
    HWINSTA winsta=station();
    HDESK desk=desktop(GetCurrentThreadId());
    USEROBJECTFLAGS flags;
    WCHAR name[16];
    DWORD needed=0;
    if (!winsta || station()!=winsta || !desk || (HANDLE)winsta==(HANDLE)desk ||
        info(winsta,UOI_NAME,NULL,0,&needed) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        needed!=sizeof(L"WinSta0") || !info(winsta,UOI_NAME,name,sizeof(name),NULL) ||
        name[0]!='W' || name[6]!='0' || name[7] || !info(winsta,UOI_FLAGS,&flags,sizeof(flags),&needed) ||
        needed!=sizeof(flags) || flags.dwFlags!=WSF_VISIBLE || flags.fInherit || flags.fReserved)
        ExitProcess(2180);
    if (!info(desk,UOI_TYPE,name,sizeof(name),&needed) || needed!=sizeof(L"Desktop") ||
        name[0]!='D' || name[6]!='p' || name[7] ||
        info(GetCurrentProcess(),UOI_NAME,name,sizeof(name),NULL) || GetLastError()!=ERROR_INVALID_HANDLE ||
        sending() || sending_ex(NULL)!=ISMEX_NOSEND)
        ExitProcess(2181);
    check_display_reopen(user);
}

#include <winsafer.h>
static void check_guest_advapi(HMODULE kernel)
{
    HMODULE adv=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *open)(DWORD,DWORD,DWORD,SAFER_LEVEL_HANDLE *,void *)=(void *)required(adv,"SaferCreateLevel");
    BOOL (WINAPI *compute)(SAFER_LEVEL_HANDLE,HANDLE,HANDLE *,DWORD,void *)=
        (void *)required(adv,"SaferComputeTokenFromLevel");
    BOOL (WINAPI *close)(SAFER_LEVEL_HANDLE)=(void *)required(adv,"SaferCloseLevel");
    HANDLE (WINAPI *source)(LPCWSTR,LPCWSTR)=(void *)required(adv,"RegisterEventSourceW");
    BOOL (WINAPI *report)(HANDLE,WORD,WORD,DWORD,PSID,WORD,DWORD,LPCWSTR *,void *)=
        (void *)required(adv,"ReportEventW");
    BOOL (WINAPI *deregister)(HANDLE)=(void *)required(adv,"DeregisterEventSource");
    BOOL (WINAPI *info)(HANDLE,TOKEN_INFORMATION_CLASS,void *,DWORD,DWORD *)=
        (void *)required(adv,"GetTokenInformation");
    SAFER_LEVEL_HANDLE id;
    HANDLE token=(HANDLE)1;
    DWORD size;
    TOKEN_TYPE type;
    if (!open(SAFER_SCOPEID_USER,SAFER_LEVELID_NORMALUSER,SAFER_LEVEL_OPEN,&id,NULL) ||
        !compute(id,NULL,&token,SAFER_TOKEN_NULL_IF_EQUAL,NULL) || token ||
        !compute(id,NULL,&token,0,NULL) || !token || !info(token,TokenType,&type,sizeof(type),&size) ||
        type!=TokenPrimary || !CloseHandle(token) || !close(id) || close(id) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(2197);
    HANDLE event=source(NULL,L"ExecuteFixture");
    LPCWSTR strings[]={L"guest",L"diagnostic"};
    BYTE data[]={1,2,3};
    if (!event || close((SAFER_LEVEL_HANDLE)event) || GetLastError()!=ERROR_INVALID_HANDLE ||
        !report(event,EVENTLOG_INFORMATION_TYPE,3,42,NULL,2,sizeof(data),strings,data) ||
        !deregister(event) || report(event,0,0,0,NULL,0,0,NULL,NULL) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(2198);
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    DWORD (WINAPI *emit)(void *,LPCWSTR,WORD,WORD,DWORD,PSID,WORD,DWORD,LPCWSTR *,void *)=
        (void *)required(nt,"EvtIntReportEventAndSourceAsync");
    DWORD (WINAPI *write)(ULONGLONG,const void *,USHORT,LPCGUID,LPCGUID,ULONG,void *)=
        (void *)required(nt,"EtwEventWriteFull");
    DWORD (WINAPI *start)(LPCGUID,void *,void *,ULONGLONG *)=(void *)required(nt,"EtwEventRegister");
    DWORD (WINAPI *stop)(ULONGLONG)=(void *)required(nt,"EtwEventUnregister");
    GUID provider={1,2,3,{4}};
    ULONGLONG registration;
    if (emit(NULL,L"ExecuteFixture",EVENTLOG_INFORMATION_TYPE,3,42,NULL,2,sizeof(data),strings,data) ||
        emit(NULL,NULL,0,0,0,NULL,0,0,NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        start(&provider,NULL,NULL,&registration) ||
        write(registration,&provider,0,NULL,NULL,0,NULL) || stop(registration) ||
        write(registration,&provider,0,NULL,NULL,0,NULL)!=ERROR_INVALID_HANDLE) ExitProcess(2260);
}

#include <aclapi.h>
static void check_accounts(HMODULE kernel)
{
    HMODULE adv=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *user)(LPWSTR,DWORD *)=(void *)required(adv,"GetUserNameW");
    BOOL (WINAPI *by_name)(LPCWSTR,LPCWSTR,PSID,DWORD *,LPWSTR,DWORD *,SID_NAME_USE *)=
        (void *)required(adv,"LookupAccountNameW");
    BOOL (WINAPI *by_sid)(LPCWSTR,PSID,LPWSTR,DWORD *,LPWSTR,DWORD *,SID_NAME_USE *)=
        (void *)required(adv,"LookupAccountSidW");
    DWORD (WINAPI *entries)(ULONG,PEXPLICIT_ACCESSW,PACL,PACL *)=(void *)required(adv,"SetEntriesInAclW");
    DWORD (WINAPI *security)(LPCWSTR,SE_OBJECT_TYPE,SECURITY_INFORMATION,PSID *,PSID *,PACL *,PACL *,PSECURITY_DESCRIPTOR *)=
        (void *)required(adv,"GetNamedSecurityInfoW");
    WCHAR name[257],account[257],domain[64];
    DWORD length=ARRAYSIZE(name),n=0,d=0;
    BYTE sid[SECURITY_MAX_SID_SIZE];
    SID_NAME_USE kind;
    if (!user(name,&length) || !name[0] ||
        by_name(NULL,name,NULL,&n,NULL,&d,&kind) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        n>sizeof(sid) || d>ARRAYSIZE(domain) || !by_name(NULL,name,sid,&n,domain,&d,&kind) ||
        kind!=SidTypeUser) ExitProcess(2199);
    DWORD sid_size=n;
    n=ARRAYSIZE(account);
    d=ARRAYSIZE(domain);
    if (!by_sid(NULL,sid,account,&n,domain,&d,&kind) || kind!=SidTypeUser ||
        n+1!=length || lstrcmpW(name,account)) ExitProcess(2200);
    EXPLICIT_ACCESSW item={GENERIC_READ,GRANT_ACCESS,0,{NULL,NO_MULTIPLE_TRUSTEE,TRUSTEE_IS_SID,TRUSTEE_IS_USER,(LPWSTR)sid}};
    ACL *first,*second;
    if (entries(1,&item,NULL,&first) || !first || first->AceCount!=1) ExitProcess(2201);
    item.grfAccessMode=DENY_ACCESS;
    item.grfAccessPermissions=GENERIC_WRITE;
    item.Trustee.TrusteeForm=TRUSTEE_IS_NAME;
    item.Trustee.ptstrName=L"Everyone";
    if (entries(1,&item,first,&second) || !second || second->AceCount!=2 ||
        ((ACE_HEADER *)(second+1))->AceType!=ACCESS_DENIED_ACE_TYPE ||
        LocalFree(first) || LocalFree(second)) ExitProcess(2202);
    LONG (WINAPI *insert)(PACL,DWORD,DWORD,void *,DWORD)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"RtlAddAce");
    struct { ACL acl; BYTE data[32]; } list={{ACL_REVISION,0,sizeof(list)}};
    ACE_HEADER a={ACCESS_DENIED_ACE_TYPE,0,sizeof(a)},b={ACCESS_ALLOWED_ACE_TYPE,0,sizeof(b)};
    if (insert(&list.acl,ACL_REVISION,0,&b,sizeof(b)) || insert(&list.acl,ACL_REVISION,0,&a,sizeof(a)) ||
        list.acl.AceCount!=2 || list.data[0]!=a.AceType || list.data[sizeof(a)]!=b.AceType)
        ExitProcess(2206);
    BOOL (WINAPI *append)(PACL,DWORD,DWORD,void *,DWORD)=(void *)required(adv,"AddAce");
    BOOL (WINAPI *acl_info)(PACL,void *,DWORD,ACL_INFORMATION_CLASS)=(void *)required(adv,"GetAclInformation");
    ACL_SIZE_INFORMATION counts;
    if (!append(&list.acl,ACL_REVISION,MAXDWORD,&b,sizeof(b)) ||
        !acl_info(&list.acl,&counts,sizeof(counts),AclSizeInformation) ||
        counts.AceCount!=3 || counts.AclBytesInUse!=sizeof(ACL)+3*sizeof(ACE_HEADER)) ExitProcess(2230);
    a.AceSize=0;
    if (insert(&list.acl,ACL_REVISION,0,&a,sizeof(a))>=0 || list.acl.AceCount!=3) ExitProcess(2207);
    WCHAR image[MAX_PATH];
    PSID owner;
    PSECURITY_DESCRIPTOR sd;
    if (!GetModuleFileNameW(NULL,image,MAX_PATH) ||
        security(image,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,NULL,NULL,NULL,&sd) ||
        !owner || !sd) ExitProcess(2203);
    for (DWORD i=0;i<sid_size;i++) if (((BYTE *)owner)[i]!=sid[i]) ExitProcess(2204);
    if (LocalFree(sd)) ExitProcess(2205);
}

#include <wtsapi32.h>
static void check_session_processes(HMODULE kernel)
{
    HMODULE wts=LoadLibraryW(L"wtsapi32.dll");
    BOOL (WINAPI *list)(HANDLE,DWORD,DWORD,WTS_PROCESS_INFOW **,DWORD *)=
        (void *)required(wts,"WTSEnumerateProcessesW");
    BOOL (WINAPI *list_a)(HANDLE,DWORD,DWORD,WTS_PROCESS_INFOA **,DWORD *)=
        (void *)required(wts,"WTSEnumerateProcessesA");
    void (WINAPI *release)(void *)=(void *)required(wts,"WTSFreeMemory");
    WTS_PROCESS_INFOW *all=NULL;
    DWORD count=0,pid=GetCurrentProcessId();
    if (list(NULL,1,1,&all,&count) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !list(NULL,0,1,&all,&count) || !all || !count) ExitProcess(2211);
    DWORD i;
    for (i=0;i<count;i++) if (all[i].ProcessId==pid) break;
    if (i==count || !all[i].pUserSid || ((SID *)all[i].pUserSid)->Revision!=SID_REVISION ||
        !all[i].pProcessName || lstrcmpiW(all[i].pProcessName,L"bundled-dlls.exe")) ExitProcess(2212);
    release(all);
    WTS_PROCESS_INFOA *ansi=NULL;
    if (!list_a(NULL,0,1,&ansi,&count) || !ansi || !count) ExitProcess(2213);
    for (i=0;i<count;i++) if (ansi[i].ProcessId==pid) break;
    if (i==count || !ansi[i].pUserSid || !ansi[i].pProcessName || ansi[i].pProcessName[0]!='b')
        ExitProcess(2214);
    release(ansi);
}

static void check_ole_context_exports(HMODULE kernel)
{
    HMODULE ole=LoadLibraryW(L"ole32.dll"),base=GetModuleHandleW(L"combase.dll");
    HRESULT (WINAPI *init)(void *,DWORD)=(void *)required(ole,"CoInitializeEx");
    void (WINAPI *uninit)(void)=(void *)required(ole,"CoUninitialize");
    HRESULT (WINAPI *token)(ULONG_PTR *)=(void *)required(ole,"CoGetContextToken");
    HRESULT (WINAPI *other)(ULONG_PTR *)=(void *)required(base,"CoGetContextToken");
    static const char *names[]={"CoGetMarshalSizeMax","CoRegisterInitializeSpy",
        "CoRevokeInitializeSpy","CoCreateInstanceFromApp"};
    for (DWORD i=0;i<ARRAYSIZE(names);i++)
        if (required(ole,names[i])!=required(base,names[i])) ExitProcess(2215);
    ULONG_PTR a=0,b=0;
    HRESULT hr=init(NULL,COINIT_APARTMENTTHREADED);
    if (hr==RPC_E_CHANGED_MODE) hr=init(NULL,COINIT_MULTITHREADED);
    if (FAILED(hr) || token(&a)!=S_OK || !a || other(&b)!=S_OK || b!=a ||
        token(NULL)!=E_POINTER) ExitProcess(2216);
    uninit();
}

static void check_thread_mode(HMODULE kernel)
{
    DWORD (WINAPI *get)(void)=(void *)required(kernel,"GetThreadErrorMode");
    BOOL (WINAPI *set)(DWORD,DWORD *)=(void *)required(kernel,"SetThreadErrorMode");
    BOOL (WINAPI *current)(HANDLE *)=(void *)required(kernel,"GetCurrentActCtx");
    void (WINAPI *add)(HANDLE)=(void *)required(kernel,"AddRefActCtx");
    void (WINAPI *release)(HANDLE)=(void *)required(kernel,"ReleaseActCtx");
    DWORD old, original=get();
    HANDLE context=NULL;
    if (!set(SEM_NOOPENFILEERRORBOX,&old) || old!=original || get()!=SEM_NOOPENFILEERRORBOX ||
        set(0x80000000,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !set(original,&old) || old!=SEM_NOOPENFILEERRORBOX || !current(&context)) ExitProcess(2217);
    if (context) {
        add(context);
        release(context);
        release(context);
    }
}

static void check_language_names(HMODULE kernel)
{
    HMODULE version=LoadLibraryW(L"version.dll");
    DWORD (WINAPI *wide)(DWORD,WCHAR *,DWORD)=(void *)required(version,"VerLanguageNameW");
    DWORD (WINAPI *ansi)(DWORD,char *,DWORD)=(void *)required(version,"VerLanguageNameA");
    INT (WINAPI *info)(LCID,LCTYPE,char *,INT)=(void *)required(kernel,"GetLocaleInfoA");
    WCHAR lang[64];
    char name[64];
    DWORD n=wide(0x409,lang,ARRAYSIZE(lang));
    if (!n || n>ARRAYSIZE(lang) || lang[0]!=L'E' || lang[n-1] ||
        n!=GetLocaleInfoW(0x409,LOCALE_SENGLANGUAGE,NULL,0) ||
        n!=ansi(0x409,name,sizeof(name)) || n!=info(0x409,LOCALE_SENGLANGUAGE,NULL,0) ||
        ansi(0x409,name,1) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(2218);
    if (!FreeLibrary(version)) ExitProcess(2218);
}

static void check_privilege_names(void)
{
    HMODULE adv=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *value)(LPCWSTR,LPCWSTR,LUID *)=(void *)required(adv,"LookupPrivilegeValueW");
    BOOL (WINAPI *name)(LPCWSTR,LUID *,LPWSTR,DWORD *)=(void *)required(adv,"LookupPrivilegeNameW");
    BOOL (WINAPI *valueA)(LPCSTR,LPCSTR,LUID *)=(void *)required(adv,"LookupPrivilegeValueA");
    BOOL (WINAPI *nameA)(LPCSTR,LUID *,LPSTR,DWORD *)=(void *)required(adv,"LookupPrivilegeNameA");
    WCHAR buf[64];
    char ansi[64];
    DWORD n=0;
    LUID id;
    if (!value(NULL,L"sechangenotifyprivilege",&id) || id.LowPart!=23 || id.HighPart ||
        name(NULL,&id,NULL,&n) || n!=24 || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        !name(NULL,&id,buf,&n) || n!=23 || buf[2]!=L'C' || buf[n] ||
        !valueA(NULL,"SeBackupPrivilege",&id) || id.LowPart!=17 || id.HighPart ||
        !nameA(NULL,&id,ansi,&n) || n!=17 || ansi[2]!='B' || ansi[n] ||
        value(NULL,L"unknown",&id) || GetLastError()!=ERROR_NO_SUCH_PRIVILEGE) ExitProcess(2219);
    FreeLibrary(adv);
}

static void check_psapi(HMODULE kernel)
{
    HMODULE psapi=LoadLibraryW(L"psapi.dll");
    BOOL (WINAPI *info)(HANDLE,HMODULE,MODULEINFO *,DWORD)=(void *)required(psapi,"GetModuleInformation");
    BOOL (WINAPI *processes)(DWORD *,DWORD,DWORD *)=(void *)required(psapi,"EnumProcesses");
    BOOL (WINAPI *modules)(HANDLE,HMODULE *,DWORD,DWORD *,DWORD)=(void *)required(psapi,"EnumProcessModulesEx");
    DWORD (WINAPI *base)(HANDLE,HMODULE,WCHAR *,DWORD)=(void *)required(psapi,"GetModuleBaseNameW");
    HANDLE self=GetCurrentProcess();
    DWORD ids[128],used,needed;
    HMODULE first;
    WCHAR name[32];
    BOOL found=FALSE;
    if (!processes(ids,sizeof(ids),&used) || !used || used>sizeof(ids) || used%sizeof(DWORD)) ExitProcess(2220);
    for (DWORD i=0;i<used/sizeof(DWORD);i++) if (ids[i]==GetCurrentProcessId()) found=TRUE;
    if (!found || required(psapi,"EnumProcesses")!=required(kernel,"K32EnumProcesses") ||
        !modules(self,NULL,0,&needed,0) || needed<2*sizeof(first) ||
        !modules(self,&first,sizeof(first),&used,3) || used!=needed || first!=GetModuleHandleW(NULL) ||
        !modules(self,NULL,0,&used,1) || used ||
        modules(self,NULL,0,&used,4) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(2221);
    if (base(self,psapi,name,ARRAYSIZE(name))!=9 || name[5]!=L'.' || name[9]) ExitProcess(2222);
    HANDLE query=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,GetCurrentProcessId());
    MODULEINFO image;
    if (!query || !modules(query,&first,sizeof(first),&used,0) || used!=needed ||
        !info(query,first,&image,sizeof(image)) || image.lpBaseOfDll!=first || !image.SizeOfImage ||
        !CloseHandle(query)) ExitProcess(2223);
    FreeLibrary(psapi);
}

static void check_legacy_crt(void)
{
    HMODULE legacy=LoadLibraryW(L"msvcrt.dll");
    HMODULE ucrt=LoadLibraryW(L"ucrtbase.dll");
    long *(__cdecl *zone)(void)=(void *)required(ucrt,"__timezone");
    int *(__cdecl *day)(void)=(void *)required(ucrt,"__daylight");
    if (zone()!=(long *)required(legacy,"_timezone") ||
        day()!=(int *)required(legacy,"_daylight")) ExitProcess(2228);
    int (__cdecl *next)(void)=(void *)required(legacy,"rand");
    void (__cdecl *seed)(unsigned)=(void *)required(legacy,"srand");
    seed(1);
    if (next()!=41 || next()!=18467) ExitProcess(2226);
    seed(1);
    if (next()!=41) ExitProcess(2226);
    int (__cdecl *print)(WCHAR *,size_t,const WCHAR *,...)=(void *)required(legacy,"swprintf_s");
    int (__cdecl *printn)(WCHAR *,size_t,size_t,const WCHAR *,...)=(void *)required(legacy,"_snwprintf_s");
    int (__cdecl *scan)(WCHAR *,size_t,const WCHAR *,...)=(void *)required(legacy,"_snwscanf_s");
    int (__cdecl *to_wide)(LONGLONG,WCHAR *,size_t,int)=(void *)required(legacy,"_i64tow_s");
    int (__cdecl *to_narrow)(int,char *,size_t,int)=(void *)required(legacy,"_itoa_s");
    WCHAR text[32];
    char digits[12];
    int result;
    if (print(text,ARRAYSIZE(text),L"%s-%d",L"hi",42)!=5 || text[1]!=L'i' || text[4]!=L'2' || text[5] ||
        printn(text,ARRAYSIZE(text),4,L"%04d",78)!=4 ||
        scan(text,3,L"%d",&result)!=1 || result!=7 ||
        to_wide(-9223372036854775807LL-1,text,ARRAYSIZE(text),10) ||
        text[0]!=L'-' || text[19]!=L'8' || text[20] ||
        to_narrow(-2147483647-1,digits,sizeof(digits),10) ||
        digits[0]!='-' || digits[10]!='8' || digits[11]) ExitProcess(2227);
    FreeLibrary(legacy);
}

static void check_kernel_ansi(HMODULE kernel)
{
    HANDLE (WINAPI *mutex)(SECURITY_ATTRIBUTES *,BOOL,LPCSTR)=(void *)required(kernel,"CreateMutexA");
    HRSRC (WINAPI *find)(HMODULE,LPCSTR,LPCSTR,WORD)=(void *)required(kernel,"FindResourceExA");
    int (WINAPI *date)(LCID,DWORD,const SYSTEMTIME *,LPCSTR,LPSTR,int)=(void *)required(kernel,"GetDateFormatA");
    int (WINAPI *time)(LCID,DWORD,const SYSTEMTIME *,LPCSTR,LPSTR,int)=(void *)required(kernel,"GetTimeFormatA");
    SYSTEMTIME t={2025,9,0,18,17,8,24};
    char text[32];
    HANDLE first=mutex(NULL,FALSE,"test-bundled-ansi");
    HANDLE second=mutex(NULL,FALSE,"test-bundled-ansi");
    if (!first || !second || GetLastError()!=ERROR_ALREADY_EXISTS ||
        !CloseHandle(first) || !CloseHandle(second)) ExitProcess(2228);
    if (date(0x409,0,&t,"yyyyMMdd",text,sizeof(text))!=9 || text[3]!='5' || text[7]!='8' || text[8] ||
        time(0x409,0,&t,"HH:mm",text,sizeof(text))!=6 || text[1]!='7' || text[4]!='8' || text[5] ||
        find(NULL,MAKEINTRESOURCEA(417),MAKEINTRESOURCEA(42),0)) ExitProcess(2229);
}

static void check_nt_metadata(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll"),adv=LoadLibraryW(L"advapi32.dll");
    const WCHAR *(WINAPI *root)(void)=(void *)required(nt,"RtlGetNtSystemRoot");
    LONG (__cdecl *initialize)(PSID,SID_IDENTIFIER_AUTHORITY *,BYTE,...)=(void *)required(nt,"RtlInitializeSidEx");
    LONG (WINAPI *owner)(HANDLE,DWORD,void *,DWORD,DWORD *)=(void *)required(nt,"NtQuerySecurityObject");
    LONG (WINAPI *claims)(HANDLE,void *,DWORD,void *,DWORD,DWORD *)=(void *)required(nt,"NtQuerySecurityAttributesToken");
    LONG (WINAPI *ea)(HANDLE,void *,void *,DWORD,BYTE,void *,DWORD,DWORD *,BYTE)=(void *)required(nt,"NtQueryEaFile");
    BOOL (WINAPI *open)(HANDLE,DWORD,HANDLE *)=(void *)required(adv,"OpenProcessToken");
    BOOL (WINAPI *set_file)(LPCWSTR,DWORD,void *)=(void *)required(adv,"SetFileSecurityW");
    WCHAR dir[MAX_PATH],image[MAX_PATH];
    SID_IDENTIFIER_AUTHORITY id=SECURITY_NT_AUTHORITY;
    DECLSPEC_ALIGN(8) BYTE bytes[192];
    SID *sid=(SID *)bytes;
    if (!GetWindowsDirectoryW(dir,ARRAYSIZE(dir)) || !root() || lstrcmpiW(root(),dir) ||
        initialize(sid,&id,2,32,544) || sid->Revision!=1 || sid->SubAuthorityCount!=2 ||
        sid->SubAuthority[0]!=32 || *(DWORD *)(bytes+12)!=544 ||
        (DWORD)initialize(sid,&id,16)!=0xc000000d ||
        required(nt,"ZwQueryVolumeInformationFile")!=required(nt,"NtQueryVolumeInformationFile")) ExitProcess(2231);
    HANDLE token;
    DWORD size;
    if (!open(GetCurrentProcess(),TOKEN_QUERY,&token) ||
        (DWORD)claims(token,NULL,0,NULL,0,&size)!=0xc0000023 || size!=16 ||
        claims(token,NULL,0,bytes,sizeof(bytes),&size) || *(DWORD *)bytes!=1 || *(DWORD *)(bytes+4) ||
        !CloseHandle(token)) ExitProcess(2232);
    if ((DWORD)owner(GetCurrentProcess(),OWNER_SECURITY_INFORMATION,NULL,0,&size)!=0xc0000023 ||
        size<=sizeof(SECURITY_DESCRIPTOR_RELATIVE) || size>sizeof(bytes) ||
        owner(GetCurrentProcess(),OWNER_SECURITY_INFORMATION,bytes,sizeof(bytes),&size) ||
        ((SECURITY_DESCRIPTOR_RELATIVE *)bytes)->Owner!=sizeof(SECURITY_DESCRIPTOR_RELATIVE)) ExitProcess(2233);
    DWORD (WINAPI *length)(PSECURITY_DESCRIPTOR)=(void *)required(adv,"GetSecurityDescriptorLength");
    SECURITY_DESCRIPTOR absolute={.Revision=SECURITY_DESCRIPTOR_REVISION};
    if (length(bytes)!=size || length(&absolute)!=sizeof(absolute)) ExitProcess(42683);
    if (!GetModuleFileNameW(NULL,image,ARRAYSIZE(image)) ||
        set_file(L"no-such-guest-file.bin",OWNER_SECURITY_INFORMATION,bytes)) ExitProcess(2234);
    HANDLE file=CreateFileW(image,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    ULONG_PTR io[2]={0,1};
    if (file==INVALID_HANDLE_VALUE ||
        (DWORD)ea(file,io,bytes,sizeof(bytes),FALSE,NULL,0,NULL,FALSE)!=0xc0000052 ||
        (DWORD)io[0]!=0xc0000052 || io[1] || !CloseHandle(file)) ExitProcess(2235);
    FreeLibrary(adv);
}

static void check_nt_names(void)
{
    struct counted { WORD len,capacity; const WCHAR *s; };
    BOOLEAN (WINAPI *match)(const struct counted *,const struct counted *,BOOLEAN,const WCHAR *)=
        (void *)required(GetModuleHandleW(L"ntdll.dll"),"RtlIsNameInUnUpcasedExpression");
#define COUNTED(s) (&(struct counted){sizeof(s)-sizeof(WCHAR),sizeof(s),s})
    if (!match(COUNTED(L"f*.t?t"),COUNTED(L"File.Txt"),TRUE,NULL) ||
        match(COUNTED(L"f*.t?t"),COUNTED(L"File.Txt"),FALSE,NULL) ||
        !match(COUNTED(L"<.Txt"),COUNTED(L"one.more.Txt"),FALSE,NULL) ||
        match(COUNTED(L"one<"),COUNTED(L"one.Txt"),FALSE,NULL) ||
        !match(COUNTED(L"*.<"),COUNTED(L"one.Txt"),FALSE,NULL) ||
        !match(COUNTED(L"foo>>\""),COUNTED(L"foo"),FALSE,NULL) ||
        !match(COUNTED(L"foo>>\"txt"),COUNTED(L"foo.txt"),FALSE,NULL) ||
        match(COUNTED(L"foo?"),COUNTED(L"foo"),FALSE,NULL)) ExitProcess(2236);
#undef COUNTED
}

static void check_nt_library(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    void (WINAPI *sha_start)(void *)=(void *)required(nt,"A_SHAInit");
    void (WINAPI *sha_update)(void *,const BYTE *,UINT)=(void *)required(nt,"A_SHAUpdate");
    void (WINAPI *sha_finish)(void *,void *)=(void *)required(nt,"A_SHAFinal");
    void (WINAPI *md5_start)(void *)=(void *)required(nt,"MD5Init");
    void (WINAPI *md5_update)(void *,const BYTE *,UINT)=(void *)required(nt,"MD5Update");
    void (WINAPI *md5_finish)(void *)=(void *)required(nt,"MD5Final");
    LONGLONG (__cdecl *parse)(LPCSTR)=(void *)required(nt,"_atoi64");
    char *(__cdecl *format)(ULONGLONG,char *,int)=(void *)required(nt,"_ui64toa");
    static const BYTE sha[]={0xa9,0x99,0x3e,0x36,0x47,0x06,0x81,0x6a,0xba,0x3e,0x25,0x71,0x78,0x50,0xc2,0x6c,0x9c,0xd0,0xd8,0x9d};
    static const BYTE md5[]={0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72};
    DECLSPEC_ALIGN(8) BYTE context[128],digest[20];
    sha_start(context);
    sha_update(context,(const BYTE *)"a",1);
    sha_update(context,(const BYTE *)"bc",2);
    sha_finish(context,digest);
    for (unsigned i=0;i<sizeof(sha);i++) if (digest[i]!=sha[i]) ExitProcess(2241);
    md5_start(context);
    md5_update(context,(const BYTE *)"abc",3);
    md5_finish(context);
    for (unsigned i=0;i<sizeof(md5);i++) if (context[88+i]!=md5[i]) ExitProcess(2242);
    char text[32];
    if (format(12345678901234ULL,text,10)!=text || parse(text)!=12345678901234LL ||
        parse("\t-42x")!=-42) ExitProcess(2243);
}

static void CALLBACK signal_wait(void *context,BOOLEAN timeout)
{
    if (!timeout) SetEvent((HANDLE)context);
}

static void check_system_helpers(HMODULE kernel)
{
    BOOL (WINAPI *computer)(WCHAR *,DWORD *)=(void *)required(kernel,"GetComputerNameW");
    BOOL (WINAPI *version)(OSVERSIONINFOA *)=(void *)required(kernel,"GetVersionExA");
    BOOL (WINAPI *wide)(OSVERSIONINFOW *)=(void *)required(kernel,"GetVersionExW");
    int (WINAPI *compare)(LCID,DWORD,LPCSTR,int,LPCSTR,int)=(void *)required(kernel,"CompareStringA");
    HANDLE (WINAPI *watch)(HANDLE,WAITORTIMERCALLBACK,void *,DWORD,DWORD)=
        (void *)required(kernel,"RegisterWaitForSingleObjectEx");
    BOOL (WINAPI *cancel)(HANDLE,HANDLE)=(void *)required(kernel,"UnregisterWaitEx");
    OSVERSIONINFOA a={sizeof(a)};
    OSVERSIONINFOW w={sizeof(w)};
    DWORD chars=0;
    WCHAR text[MAX_COMPUTERNAME_LENGTH+1];
    if (computer(NULL,&chars) || GetLastError()!=ERROR_BUFFER_OVERFLOW ||
        !chars || chars>ARRAYSIZE(text) || !computer(text,&chars) || !chars || text[chars] ||
        !version(&a) || !wide(&w) || !a.dwMajorVersion || a.dwMajorVersion!=w.dwMajorVersion ||
        a.dwBuildNumber!=w.dwBuildNumber || compare(0x409,NORM_IGNORECASE,"aBc",-1,"ABC",-1)!=CSTR_EQUAL)
        ExitProcess(2244);
    HANDLE source=CreateEventW(NULL,TRUE,FALSE,NULL),done=CreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE wait=watch(source,signal_wait,done,INFINITE,WT_EXECUTEONLYONCE);
    if (!wait || !SetEvent(source) || WaitForSingleObject(done,5000)!=WAIT_OBJECT_0 ||
        !cancel(wait,INVALID_HANDLE_VALUE) || !CloseHandle(source) || !CloseHandle(done)) ExitProcess(2245);
}

static __attribute__((noinline)) void check_file_access(HMODULE adv,HANDLE restricted)
{
#define FILE_API(name) __typeof__(&name) p##name=(void *)required(adv,#name)
    FILE_API(GetFileSecurityW);
    FILE_API(GetNamedSecurityInfoW);
    FILE_API(SetNamedSecurityInfoW);
    FILE_API(GetSecurityInfo);
    FILE_API(ImpersonateSelf);
    FILE_API(OpenThreadToken);
    FILE_API(RevertToSelf);
    FILE_API(GetTokenInformation);
    FILE_API(EqualSid);
    FILE_API(AccessCheck);
    FILE_API(AreAllAccessesGranted);
    FILE_API(AreAnyAccessesGranted);
#undef FILE_API
    const DWORD fields=OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION;
    WCHAR path[MAX_PATH];
    DWORD needed=0,used;
    union { SECURITY_DESCRIPTOR_RELATIVE sd; BYTE bytes[512]; } buffer;
    if (!GetModuleFileNameW(NULL,path,MAX_PATH) ||
        pGetFileSecurityW(path,fields,NULL,0,&needed) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        needed<=sizeof(buffer.sd) || needed>=sizeof(buffer)) ExitProcess(2370);
    buffer.bytes[0]=buffer.bytes[needed-1]=buffer.bytes[needed]=0x5a;
    if (pGetFileSecurityW(path,fields,&buffer,needed-1,&used) || used!=needed ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || buffer.bytes[0]!=0x5a ||
        buffer.bytes[needed-1]!=0x5a || !pGetFileSecurityW(path,fields,&buffer,needed,&used) ||
        used!=needed || buffer.bytes[needed]!=0x5a ||
        (buffer.sd.Control&(SE_SELF_RELATIVE|SE_DACL_PRESENT))!=(SE_SELF_RELATIVE|SE_DACL_PRESENT) ||
        !buffer.sd.Owner || !buffer.sd.Group || !buffer.sd.Dacl || buffer.sd.Sacl) ExitProcess(2371);

    HANDLE token;
    union { TOKEN_PRIMARY_GROUP group; BYTE bytes[128]; } primary;
    if (!pImpersonateSelf(SecurityImpersonation) ||
        !pOpenThreadToken(GetCurrentThread(),TOKEN_QUERY,FALSE,&token) || !pRevertToSelf() ||
        !pGetTokenInformation(token,TokenPrimaryGroup,&primary,sizeof(primary),&used) ||
        !pEqualSid(primary.group.PrimaryGroup,buffer.bytes+buffer.sd.Group)) ExitProcess(2372);
    GENERIC_MAPPING mapping={FILE_GENERIC_READ,FILE_GENERIC_WRITE,FILE_GENERIC_EXECUTE,FILE_ALL_ACCESS};
    PRIVILEGE_SET set;
    DWORD granted;
    BOOL allowed;
    used=sizeof(set);
    if (!pAccessCheck(&buffer,token,FILE_GENERIC_WRITE,&mapping,&set,&used,&granted,&allowed) ||
        !allowed || granted!=FILE_GENERIC_WRITE || !CloseHandle(token) ||
        !pAreAllAccessesGranted(granted,FILE_GENERIC_WRITE) ||
        pAreAllAccessesGranted(granted,FILE_WRITE_DATA|FILE_READ_DATA) ||
        !pAreAnyAccessesGranted(granted,FILE_WRITE_DATA|FILE_READ_DATA) ||
        pAreAnyAccessesGranted(granted,FILE_READ_DATA) ||
        !pAreAllAccessesGranted(0,0) || pAreAnyAccessesGranted(0,0) ||
        !pAccessCheck(&buffer,restricted,FILE_GENERIC_WRITE,&mapping,&set,&used,&granted,&allowed) ||
        allowed || granted || GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(2373);

    PSID owner,group;
    PACL dacl;
    PSECURITY_DESCRIPTOR sd;
    if (pGetNamedSecurityInfoW(path,SE_FILE_OBJECT,fields,&owner,&group,&dacl,NULL,&sd) ||
        !dacl || !dacl->AceCount || !pEqualSid(owner,buffer.bytes+buffer.sd.Owner) ||
        !pEqualSid(group,buffer.bytes+buffer.sd.Group) || LocalFree(sd)) ExitProcess(2374);
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE ||
        pGetSecurityInfo(file,SE_FILE_OBJECT,fields,&owner,&group,&dacl,NULL,&sd) ||
        !dacl || !dacl->AceCount || !pEqualSid(group,buffer.bytes+buffer.sd.Group) ||
        !pEqualSid(owner,buffer.bytes+buffer.sd.Owner) || LocalFree(sd) || !CloseHandle(file)) ExitProcess(2375);
    if (pSetNamedSecurityInfoW(NULL,SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,NULL,NULL,NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        pSetNamedSecurityInfoW(path,SE_SERVICE,DACL_SECURITY_INFORMATION,NULL,NULL,NULL,NULL)!=ERROR_NOT_SUPPORTED ||
        pSetNamedSecurityInfoW(L"missing-acl-test-file",SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,
            NULL,NULL,(PACL)(buffer.bytes+buffer.sd.Dacl),NULL)!=ERROR_FILE_NOT_FOUND ||
        pSetNamedSecurityInfoW(path,SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,NULL,NULL,
            (PACL)(buffer.bytes+buffer.sd.Dacl),NULL)!=ERROR_NOT_SUPPORTED) ExitProcess(2377);
    if (!pGetFileSecurityW(path,DACL_SECURITY_INFORMATION,&buffer,sizeof(buffer),&used) ||
        buffer.sd.Owner || buffer.sd.Group || !buffer.sd.Dacl ||
        pGetFileSecurityW(path,SACL_SECURITY_INFORMATION,&buffer,sizeof(buffer),&used)) ExitProcess(2376);
}

static void check_restricted_token(HMODULE adv)
{
#define TOKEN_API(name) __typeof__(&name) p##name=(void *)required(adv,#name)
    TOKEN_API(OpenProcessToken);
    TOKEN_API(DuplicateTokenEx);
    TOKEN_API(CreateRestrictedToken);
    TOKEN_API(GetTokenInformation);
    TOKEN_API(SetTokenInformation);
    TOKEN_API(AdjustTokenPrivileges);
    TOKEN_API(IsTokenRestricted);
    TOKEN_API(AccessCheck);
    TOKEN_API(InitializeAcl);
    TOKEN_API(AddAccessAllowedAce);
#undef TOKEN_API
    SID world={SID_REVISION,1,SECURITY_WORLD_SID_AUTHORITY,{SECURITY_WORLD_RID}};
    SID code={SID_REVISION,1,SECURITY_NT_AUTHORITY,{SECURITY_RESTRICTED_CODE_RID}};
    SID low={SID_REVISION,1,SECURITY_MANDATORY_LABEL_AUTHORITY,{SECURITY_MANDATORY_LOW_RID}};
    SID_AND_ATTRIBUTES deny_only={&world,0},restricting={&code,0};
    LUID_AND_ATTRIBUTES remove={{23,0},0};
    TOKEN_MANDATORY_LABEL label={{&low,SE_GROUP_INTEGRITY}};
    TOKEN_PRIVILEGES privileges={1,{{{23,0},SE_PRIVILEGE_ENABLED}}};
    DWORD used,granted;
    HANDLE original,filtered,copy,impersonation;
    if (!pOpenProcessToken(GetCurrentProcess(),TOKEN_ALL_ACCESS,&original) ||
        !pCreateRestrictedToken(original,0,1,&deny_only,1,&remove,1,&restricting,&filtered) ||
        !pIsTokenRestricted(filtered) || pIsTokenRestricted(original) ||
        !pAdjustTokenPrivileges(filtered,FALSE,&privileges,0,NULL,NULL) || GetLastError()!=ERROR_NOT_ALL_ASSIGNED ||
        !pGetTokenInformation(filtered,TokenPrivileges,&privileges,sizeof(privileges),&used) ||
        privileges.PrivilegeCount || used!=sizeof(DWORD) ||
        !pGetTokenInformation(original,TokenPrivileges,&privileges,sizeof(privileges),&used) ||
        privileges.PrivilegeCount!=1) ExitProcess(2291);
    if (!DuplicateHandle(GetCurrentProcess(),filtered,GetCurrentProcess(),&copy,TOKEN_QUERY,FALSE,0) ||
        pSetTokenInformation(copy,TokenIntegrityLevel,&label,sizeof(label)) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !pSetTokenInformation(filtered,TokenIntegrityLevel,&label,sizeof(label)) ||
        !pDuplicateTokenEx(filtered,TOKEN_QUERY,NULL,SecurityImpersonation,TokenImpersonation,&impersonation) ||
        !CloseHandle(filtered)) ExitProcess(2292);
    struct { TOKEN_MANDATORY_LABEL label; SID sid; } result;
    if (!pGetTokenInformation(copy,TokenIntegrityLevel,&result,sizeof(result),&used) ||
        result.sid.SubAuthority[0]!=SECURITY_MANDATORY_LOW_RID ||
        !pGetTokenInformation(original,TokenIntegrityLevel,&result,sizeof(result),&used) ||
        result.sid.SubAuthority[0]!=SECURITY_MANDATORY_MEDIUM_RID) ExitProcess(2293);
    union { TOKEN_USER user; BYTE bytes[128]; } owner;
    union { ACL acl; BYTE bytes[256]; } access;
    if (!pGetTokenInformation(original,TokenUser,&owner,sizeof(owner),&used)) ExitProcess(2294);
    SECURITY_DESCRIPTOR descriptor={SECURITY_DESCRIPTOR_REVISION,0,SE_DACL_PRESENT,
                                    owner.user.User.Sid,&world,NULL,&access.acl};
    GENERIC_MAPPING mapping={1,2,4,7};
    PRIVILEGE_SET set;
    BOOL allowed;
    check_file_access(adv,impersonation);
    used=sizeof(set);
    if (!pInitializeAcl(&access.acl,sizeof(access),ACL_REVISION) ||
        !pAddAccessAllowedAce(&access.acl,ACL_REVISION,GENERIC_READ,&world) ||
        !pAddAccessAllowedAce(&access.acl,ACL_REVISION,GENERIC_READ,&code) ||
        !pAccessCheck(&descriptor,impersonation,1,&mapping,&set,&used,&granted,&allowed) || allowed || granted ||
        !pAddAccessAllowedAce(&access.acl,ACL_REVISION,GENERIC_ALL,owner.user.User.Sid) ||
        !pAccessCheck(&descriptor,impersonation,1,&mapping,&set,&used,&granted,&allowed) || !allowed || granted!=1 ||
        !pAccessCheck(&descriptor,impersonation,2,&mapping,&set,&used,&granted,&allowed) || allowed || granted ||
        !CloseHandle(impersonation) || !CloseHandle(copy) || !CloseHandle(original)) ExitProcess(2295);
}

static void check_shell_queries(HMODULE kernel)
{
    HMODULE adv=LoadLibraryW(L"advapi32.dll"),user=LoadLibraryW(L"user32.dll");
    check_restricted_token(adv);
    BOOL (WINAPI *member)(HANDLE,PSID,BOOL *)=(void *)required(adv,"CheckTokenMembership");
    BOOL (WINAPI *open)(HANDLE,DWORD,HANDLE *)=(void *)required(adv,"OpenProcessToken");
    BOOL (WINAPI *duplicate)(HANDLE,DWORD,SECURITY_ATTRIBUTES *,SECURITY_IMPERSONATION_LEVEL,TOKEN_TYPE,HANDLE *)=
        (void *)required(adv,"DuplicateTokenEx");
    SID group={SID_REVISION,1,SECURITY_WORLD_SID_AUTHORITY,{SECURITY_WORLD_RID}};
    BOOL found=FALSE;
    HANDLE primary,token;
    if (!member(NULL,&group,&found) || !found ||
        !open(GetCurrentProcess(),TOKEN_DUPLICATE|TOKEN_QUERY,&primary) ||
        member(primary,&group,&found) || GetLastError()!=ERROR_NO_IMPERSONATION_TOKEN ||
        !duplicate(primary,TOKEN_QUERY,NULL,SecurityImpersonation,TokenImpersonation,&token) ||
        !member(token,&group,&found) || !found) ExitProcess(2261);
    BOOL (WINAPI *restricted)(HANDLE)=(void *)required(adv,"IsTokenRestricted");
    SetLastError(ERROR_SUCCESS);
    if (restricted(token) || GetLastError()!=ERROR_SUCCESS) ExitProcess(2269);
    char narrow[8],dbcs[]={ (char)0x82, (char)0xa0, 'x', 0 };
    WCHAR wide[4];
    LPSTR (WINAPI *next)(WORD,LPCSTR,DWORD)=(void *)required(user,"CharNextExA");
    LPSTR (WINAPI *next_acp)(LPCSTR)=(void *)required(user,"CharNextA");
    if (LCMapStringA(0x409,LCMAP_UPPERCASE,"test",-1,narrow,sizeof(narrow))!=5 ||
        narrow[0]!='T' || narrow[3]!='T' || narrow[4] ||
        next(932,dbcs,0)!=dbcs+2 || next(1252,dbcs,0)!=dbcs+1 || next_acp(dbcs+3)!=dbcs+3 ||
        lstrcpynW(wide,L"abcdef",4)!=wide || wide[2]!=L'c' || wide[3] ||
        lstrcpynW(NULL,L"bad",4) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(2270);
    group.SubAuthority[0]=9999;
    if (!member(token,&group,&found) || found || !CloseHandle(token) || !CloseHandle(primary))
        ExitProcess(2262);
    BOOL (WINAPI *parameters)(UINT,UINT,void *,UINT)=(void *)required(user,"SystemParametersInfoA");
    HIGHCONTRASTA contrast={sizeof(contrast),0xfeed};
    LOGFONTA font={0};
    if (!parameters(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) || contrast.dwFlags ||
        !parameters(SPI_GETICONTITLELOGFONT,sizeof(font),&font,0) || !font.lfFaceName[0]) ExitProcess(2263);
    CONSOLE_FONT_INFOEX console={0};
    if (GetCurrentConsoleFontEx(NULL,FALSE,&console) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(2264);
    console.cbSize=sizeof(console);
    if (GetCurrentConsoleFontEx(NULL,TRUE,&console) || GetLastError()!=ERROR_INVALID_HANDLE ||
        SetCurrentConsoleFontEx(NULL,FALSE,&console) || GetLastError()!=ERROR_INVALID_HANDLE ||
        GetConsoleFontSize(NULL,0).X || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(2265);
    HMODULE bcrypt=LoadLibraryW(L"bcrypt.dll");
    LONG (WINAPI *fips)(BOOLEAN *)=(void *)required(bcrypt,"BCryptGetFipsAlgorithmMode");
    BOOLEAN enabled=TRUE;
    if ((DWORD)fips(NULL)!=0xc000000d || fips(&enabled) || enabled) ExitProcess(2266);
    BOOLEAN (WINAPI *random)(void *,ULONG)=(void *)required(adv,"SystemFunction036");
    static BYTE bytes[65536+34];
    bytes[0]=bytes[sizeof(bytes)-1]=0x5a;
    if (!random(NULL,0) || !random(bytes+1,sizeof(bytes)-2) ||
        bytes[0]!=0x5a || bytes[sizeof(bytes)-1]!=0x5a) ExitProcess(42681);
    BOOL first=FALSE,last=FALSE;
    for (unsigned i=1;i<=32;i++) {
        if (bytes[i]) first=TRUE;
        if (bytes[65536+i]) last=TRUE;
    }
    if (!first || !last) ExitProcess(42682);
    FreeLibrary(bcrypt);
    FreeLibrary(user);
    FreeLibrary(adv);
}

static void check_native_waits(HMODULE kernel)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *wait)(HANDLE,BOOLEAN,const LARGE_INTEGER *)=(void *)required(nt,"NtWaitForSingleObject");
    LONG (WINAPI *delay)(BOOLEAN,const LARGE_INTEGER *)=(void *)required(nt,"NtDelayExecution");
    BOOLEAN (WINAPI *product)(DWORD *)=(void *)required(nt,"RtlGetNtProductType");
    LONG (WINAPI *as_self)(SECURITY_IMPERSONATION_LEVEL)=(void *)required(nt,"RtlImpersonateSelf");
    LONG (WINAPI *adjust)(ULONG,BOOLEAN,BOOLEAN,BOOLEAN *)=(void *)required(nt,"RtlAdjustPrivilege");
    HMODULE adv=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *revert)(void)=(void *)required(adv,"RevertToSelf");
    BOOL (WINAPI *deny)(PACL,DWORD,DWORD,PSID)=(void *)required(adv,"AddAccessDeniedAce");
    BOOL (WINAPI *init)(PACL,DWORD,DWORD)=(void *)required(adv,"InitializeAcl");
    HANDLE event=CreateEventW(NULL,FALSE,TRUE,NULL);
    LARGE_INTEGER zero={0},interval={.QuadPart=-150000};
    if (!event || wait(event,0,&zero) || wait(event,0,&zero)!=WAIT_TIMEOUT ||
        wait(GetCurrentThread(),0,&zero)!=WAIT_TIMEOUT || wait(GetCurrentProcess(),0,&zero)!=WAIT_TIMEOUT ||
        (DWORD)wait((HANDLE)0x100000001,0,&zero)!=0xc0000008 || !CloseHandle(event)) ExitProcess(2271);
    ULONGLONG then=GetTickCount64();
    if (delay(FALSE,&interval) || GetTickCount64()-then<5) ExitProcess(2272);
    char name[MAX_COMPUTERNAME_LENGTH+1];
    DWORD n=0,type;
    if (GetComputerNameExA(ComputerNameNetBIOS,NULL,&n) || GetLastError()!=ERROR_MORE_DATA ||
        !n || n>sizeof(name) || !GetComputerNameExA(ComputerNameNetBIOS,name,&n) || !n || name[n] ||
        !product(&type) || type!=VER_NT_WORKSTATION) ExitProcess(2273);
    SID world={SID_REVISION,1,SECURITY_WORLD_SID_AUTHORITY,{SECURITY_WORLD_RID}};
    BYTE bytes[128];
    ACL *acl=(ACL *)bytes;
    BOOLEAN previous;
    if ((DWORD)adjust(10,TRUE,FALSE,&previous)!=0xc0000061 || as_self(SecurityImpersonation) || !revert() ||
        !init(acl,sizeof(bytes),ACL_REVISION) || !deny(acl,ACL_REVISION,GENERIC_WRITE,&world) ||
        acl->AceCount!=1 || ((ACE_HEADER *)(acl+1))->AceType!=ACCESS_DENIED_ACE_TYPE) ExitProcess(2274);
    FreeLibrary(adv);
}

#include <rpcasync.h>
#include <rpcndr.h>
static ULONG_PTR WINAPI rpc_multiply(ULONG_PTR a,ULONG_PTR b,ULONG_PTR unused,ULONG_PTR other)
{
    HMODULE rpc=GetModuleHandleW(L"rpcrt4.dll");
    __typeof__(&RpcServerInqCallAttributesW) attrs=(void *)required(rpc,"RpcServerInqCallAttributesW");
    RPC_CALL_ATTRIBUTES_V2_W info={.Version=2};
    if (attrs(NULL,&info) || info.ClientPID!=ULongToHandle(GetCurrentProcessId()) ||
        info.IsClientLocal!=rcclLocal || info.OpNum!=0) ExitProcess(2280);
    return a*b;
}

static void check_local_rpc(HMODULE kernel)
{
    HMODULE rpc=LoadLibraryW(L"rpcrt4.dll");
#define LOAD_RPC(name) __typeof__(&name) p##name=(void *)required(rpc,#name)
    LOAD_RPC(RpcServerRegisterIfEx);
    LOAD_RPC(RpcServerUnregisterIfEx);
    LOAD_RPC(RpcServerUseProtseqW);
    LOAD_RPC(RpcServerListen);
    LOAD_RPC(RpcMgmtStopServerListening);
    LOAD_RPC(RpcServerInqBindings);
    LOAD_RPC(RpcBindingVectorFree);
    LOAD_RPC(RpcBindingFromStringBindingW);
    LOAD_RPC(RpcBindingFree);
    LOAD_RPC(RpcBindingInqObject);
    LOAD_RPC(RpcEpResolveBinding);
    LOAD_RPC(RpcEpRegisterW);
    LOAD_RPC(RpcEpUnregister);
    LOAD_RPC(I_RpcGetBuffer);
    LOAD_RPC(I_RpcSendReceive);
    LOAD_RPC(I_RpcFreeBuffer);
    LOAD_RPC(I_RpcBindingInqTransportType);
    LOAD_RPC(RpcAsyncCompleteCall);
    LOAD_RPC(NdrServerCallAll);
#undef LOAD_RPC
    static const unsigned char format[]={
        0x33,0x40,0,0,24,0,8,0,8,0,4,3,
        0x48,0,0,0,8,0, 0x48,0,8,0,8,0, 0x70,0,16,0,8,0};
    static const unsigned short offsets[]={0};
    static const SERVER_ROUTINE managers[]={(SERVER_ROUTINE)rpc_multiply};
    MIDL_SERVER_INFO info={.DispatchTable=managers,.ProcString=format,.FmtStringOffset=offsets};
    RPC_DISPATCH_FUNCTION functions[]={pNdrServerCallAll};
    RPC_DISPATCH_TABLE table={1,functions};
    RPC_SERVER_INTERFACE server={sizeof(server),{{0x1234},{1,0}},{{0x3789},{2,0}},&table};
    server.InterpreterInfo=&info;
    RPC_CLIENT_INTERFACE client={sizeof(client),server.InterfaceId,server.TransferSyntax};
    RPC_BINDING_VECTOR *bindings=NULL;
    if (pRpcServerInqBindings(&bindings)!=RPC_S_NO_BINDINGS ||
        pRpcServerListen(1,4,TRUE)!=RPC_S_NO_PROTSEQS_REGISTERED ||
        pRpcServerUseProtseqW((RPC_WSTR)L"ncalrpc",4,NULL) ||
        pRpcServerRegisterIfEx(&server,NULL,NULL,0,4,NULL) ||
        pRpcServerInqBindings(&bindings) || !bindings || bindings->Count!=1) ExitProcess(2281);
    RPC_BINDING_HANDLE handle;
    unsigned transport;
    UUID id;
    if (pRpcBindingFromStringBindingW((RPC_WSTR)L"ncalrpc:",&handle) ||
        pRpcBindingInqObject(handle,&id) || id.Data1 ||
        pI_RpcBindingInqTransportType(handle,&transport) || transport!=TRANSPORT_TYPE_LPC ||
        pRpcEpResolveBinding(handle,&client)!=EPT_S_NOT_REGISTERED ||
        pRpcEpRegisterW(&server,bindings,NULL,NULL) || pRpcEpResolveBinding(handle,&client)) ExitProcess(2282);
    RPC_MESSAGE msg={.Handle=handle,.DataRepresentation=NDR_LOCAL_DATA_REPRESENTATION,
                     .RpcInterfaceInformation=&client,.BufferLength=8};
    if (pI_RpcGetBuffer(&msg)) ExitProcess(2283);
    ((DWORD *)msg.Buffer)[0]=6;
    ((DWORD *)msg.Buffer)[1]=7;
    if (pI_RpcSendReceive(&msg)!=RPC_S_SERVER_UNAVAILABLE || pRpcServerListen(1,4,TRUE) ||
        pI_RpcSendReceive(&msg) || msg.BufferLength!=4 || *(DWORD *)msg.Buffer!=42) ExitProcess(2284);
    msg.ProcNum=1;
    if (pI_RpcSendReceive(&msg)!=RPC_S_PROCNUM_OUT_OF_RANGE || pI_RpcFreeBuffer(&msg) ||
        pRpcAsyncCompleteCall(NULL,NULL)!=RPC_S_INVALID_ASYNC_HANDLE ||
        pRpcMgmtStopServerListening(NULL) || pRpcEpUnregister(&server,bindings,NULL) ||
        pRpcBindingVectorFree(&bindings) || bindings || pRpcBindingFree(&handle) ||
        pRpcServerUnregisterIfEx(&server,NULL,TRUE)) ExitProcess(2285);
    FreeLibrary(rpc);
}

static void check_extended_user_name(HMODULE kernel)
{
    HMODULE security=LoadLibraryW(L"secur32.dll");
    BOOLEAN (WINAPI *wide)(DWORD,WCHAR *,ULONG *)=(void *)required(security,"GetUserNameExW");
    BOOLEAN (WINAPI *ansi)(DWORD,char *,ULONG *)=(void *)required(security,"GetUserNameExA");
    DWORD n=0,m=0;
    WCHAR name[280];
    char bytes[1120],expected[1120];
    if (wide(2,NULL,&n) || GetLastError()!=ERROR_MORE_DATA || n<4 || n>ARRAYSIZE(name) ||
        !wide(2,name,&n) || name[n] || ansi(2,NULL,&m) || GetLastError()!=ERROR_MORE_DATA ||
        m>sizeof(bytes) || !ansi(2,bytes,&m) || bytes[m] ||
        WideCharToMultiByte(CP_ACP,0,name,-1,expected,sizeof(expected),NULL,NULL)!=m+1) ExitProcess(2286);
    unsigned separator=0;
    for (DWORD i=0;i<m;i++) {
        if (bytes[i]!=expected[i]) ExitProcess(2287);
        if (bytes[i]=='\\') separator=i;
    }
    if (!separator || separator+1>=m || wide(8,name,&n) || GetLastError()!=ERROR_NONE_MAPPED ||
        !FreeLibrary(security)) ExitProcess(2288);
}

static volatile DWORD image_word=0x6bbeb00b;
static void check_section_images(HMODULE kernel)
{
    WCHAR path[MAX_PATH];
    if (!GetModuleFileNameW(NULL,path,MAX_PATH)) ExitProcess(2301);
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) ExitProcess(2302);
    HANDLE image=CreateFileMappingW(file,NULL,SEC_IMAGE|PAGE_READONLY,0,0,NULL);
    HANDLE data=CreateFileMappingW(file,NULL,SEC_IMAGE_NO_EXECUTE|PAGE_READONLY,0,0,NULL);
    if (!CloseHandle(file) || !image || !data) ExitProcess(2303);
    BYTE *first=MapViewOfFile(image,FILE_MAP_READ,0,0,0);
    BYTE *second=MapViewOfFile(image,FILE_MAP_COPY,0,0,0);
    BYTE *third=MapViewOfFile(data,FILE_MAP_READ,0,0,0);
    if (!first || !second || !third || !CloseHandle(image) || !CloseHandle(data)) ExitProcess(2304);
    SIZE_T code=(uintptr_t)check_section_images-(uintptr_t)GetModuleHandleW(NULL);
    SIZE_T word=(uintptr_t)&image_word-(uintptr_t)GetModuleHandleW(NULL);
    MEMORY_BASIC_INFORMATION info;
    if (((IMAGE_DOS_HEADER *)first)->e_magic!=IMAGE_DOS_SIGNATURE ||
        !VirtualQuery(first,&info,sizeof(info)) || info.Type!=MEM_IMAGE || info.Protect!=PAGE_READONLY ||
        !VirtualQuery(first+code,&info,sizeof(info)) || info.Protect!=PAGE_EXECUTE_READ ||
        !VirtualQuery(third+code,&info,sizeof(info)) || info.Protect!=PAGE_READONLY) ExitProcess(2305);
    if (*(DWORD *)(first+word)!=image_word) ExitProcess(2306);
    *(DWORD *)(first+word)=123;
    if (*(DWORD *)(second+word)!=image_word || *(DWORD *)(third+word)!=image_word ||
        !UnmapViewOfFile(first) || !UnmapViewOfFile(second) || !UnmapViewOfFile(third)) ExitProcess(2307);
}

struct timer_events { HANDLE started,proceed; LONG calls; };
static void CALLBACK queue_timer_callback(void *context,BOOLEAN fired)
{
    struct timer_events *events=context;
    if (!fired) ExitProcess(2320);
    InterlockedIncrement(&events->calls);
    SetEvent(events->started);
    if (WaitForSingleObject(events->proceed,15000)!=WAIT_OBJECT_0) ExitProcess(2321);
}

static void check_timer_queues(HMODULE kernel)
{
    struct timer_events events={CreateEventW(NULL,TRUE,FALSE,NULL),CreateEventW(NULL,TRUE,FALSE,NULL)};
    HANDLE done=CreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE one=CreateTimerQueue(),two=CreateTimerQueue(),timer;
    if (!one || !two || one==two || !done || !events.started || !events.proceed ||
        !CreateTimerQueueTimer(&timer,one,queue_timer_callback,&events,30000,1000,0)) ExitProcess(2322);
    if (ChangeTimerQueueTimer(two,timer,0,0) || GetLastError()!=ERROR_INVALID_HANDLE ||
        DeleteTimerQueueTimer(NULL,timer,INVALID_HANDLE_VALUE) || GetLastError()!=ERROR_INVALID_HANDLE ||
        !ChangeTimerQueueTimer(one,timer,0,0) ||
        WaitForSingleObject(events.started,15000)!=WAIT_OBJECT_0) ExitProcess(2323);
    if (!ChangeTimerQueueTimer(one,timer,0,0) || DeleteTimerQueueEx(one,done) ||
        GetLastError()!=ERROR_IO_PENDING || WaitForSingleObject(done,0)!=WAIT_TIMEOUT ||
        !SetEvent(events.proceed) || WaitForSingleObject(done,15000)!=WAIT_OBJECT_0 ||
        events.calls!=1) ExitProcess(2324);
    if (ChangeTimerQueueTimer(one,timer,0,0) || GetLastError()!=ERROR_INVALID_HANDLE ||
        !CreateTimerQueueTimer(&timer,two,queue_timer_callback,&events,30000,0,0) ||
        !DeleteTimerQueueTimer(two,timer,INVALID_HANDLE_VALUE) ||
        !DeleteTimerQueueEx(two,INVALID_HANDLE_VALUE)) ExitProcess(2325);
    CloseHandle(events.started);
    CloseHandle(events.proceed);
    CloseHandle(done);
}

static void check_event_descriptors(HMODULE kernel)
{
    /* S-1-1-0. An ACE includes a full SID, not just SidStart. */
    struct {
        ACL acl;
        ACE_HEADER header;
        DWORD mask;
        SID sid;
    } access={
        .acl={.AclRevision=ACL_REVISION,.AclSize=sizeof(access),.AceCount=1},
        .header={.AceType=ACCESS_ALLOWED_ACE_TYPE,.AceSize=sizeof(access)-sizeof(ACL)},
        .mask=EVENT_ALL_ACCESS,
        .sid={.Revision=SID_REVISION,.SubAuthorityCount=1,.IdentifierAuthority=SECURITY_WORLD_SID_AUTHORITY},
    };
    SECURITY_DESCRIPTOR descriptor={.Revision=SECURITY_DESCRIPTOR_REVISION,.Control=SE_DACL_PRESENT,
                                    .Dacl=&access.acl};
    SECURITY_ATTRIBUTES attributes={sizeof(attributes),&descriptor,FALSE};
    HANDLE event=CreateEventW(&attributes,FALSE,TRUE,NULL);
    if (!event || WaitForSingleObject(event,0)!=WAIT_OBJECT_0 || WaitForSingleObject(event,0)!=WAIT_TIMEOUT ||
        !CloseHandle(event)) ExitProcess(2330);
    access.header.AceSize=sizeof(ACCESS_ALLOWED_ACE);
    if (CreateEventW(&attributes,FALSE,FALSE,NULL) || GetLastError()!=ERROR_INVALID_ACL) ExitProcess(2331);
}

#include "feature-configuration.h"

static void check_extended_file_paths(void)
{
    static const WCHAR file[]=L"\\\\?\\C:\\Apps\\Gpu-A.dat";
    DWORD attr=GetFileAttributesW(L"C:\\Apps\\Gpu-A.dat");
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (attr==INVALID_FILE_ATTRIBUTES || GetFileAttributesW(file)!=attr ||
        !GetFileAttributesExW(file,GetFileExInfoStandard,&info) || info.dwFileAttributes!=attr)
        ExitProcess(42610);
    static const WCHAR *const names[]={
        file, L"C:\\Apps\\..\\Apps\\Gpu-A.dat", L"C:\\Apps\\Gpu-A.dat. ",
        L"\\\\?\\C:\\Apps\\"
    };
    for (unsigned i=0;i<_countof(names);++i) {
        HANDLE h=CreateFileW(names[i],FILE_READ_ATTRIBUTES,7,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
        if (h==INVALID_HANDLE_VALUE || !CloseHandle(h) ||
            GetFileAttributesW(names[i])==INVALID_FILE_ATTRIBUTES) ExitProcess(42611+i);
    }
    static const struct { const WCHAR *path; DWORD error; } bad[]={
        {L"\\\\?\\C:\\Apps\\..\\Apps\\Gpu-A.dat",ERROR_INVALID_NAME},
        {L"\\\\?\\C:\\Apps\\.\\Gpu-A.dat",ERROR_PATH_NOT_FOUND},
        {L"\\\\?\\C:\\Apps\\\\Gpu-A.dat",ERROR_INVALID_NAME},
        {L"\\\\?\\C:\\Apps/Gpu-A.dat",ERROR_INVALID_NAME},
        {L"\\\\?\\C:\\Apps\\Gpu-A.dat.",ERROR_FILE_NOT_FOUND},
        {L"\\\\?\\C:\\Apps\\Gpu-A.dat ",ERROR_FILE_NOT_FOUND},
        {L"\\\\?\\C:\\Apps\\NUL",ERROR_FILE_NOT_FOUND},
        {L"\\\\?\\C:\\Apps\\Gpu-A.dat\\",ERROR_DIRECTORY}
    };
    for (unsigned i=0;i<_countof(bad);++i) {
        if (CreateFileW(bad[i].path,FILE_READ_ATTRIBUTES,7,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL)
            !=INVALID_HANDLE_VALUE || GetLastError()!=bad[i].error) ExitProcess(42620+i);
        if (GetFileAttributesW(bad[i].path)!=INVALID_FILE_ATTRIBUTES ||
            GetLastError()!=bad[i].error) ExitProcess(42630+i);
    }

    static const WCHAR folder[]=L"\\\\?\\C:\\Apps\\Extended";
    static const WCHAR src[]=L"\\\\?\\C:\\Apps\\Extended\\a";
    static const WCHAR dst[]=L"\\\\?\\C:\\Apps\\Extended\\b";
    static const WCHAR link[]=L"\\\\?\\C:\\Apps\\Extended\\link";
    if (!CreateDirectoryW(L"\\\\?\\C:\\Apps\\Extended\\",NULL) ||
        GetFileAttributesW(folder)!=GetFileAttributesW(L"C:\\Apps\\Extended")) ExitProcess(42700);
    HANDLE h=CreateFileW(src,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE || !CloseHandle(h)) ExitProcess(42701);
    if (DeleteFileW(L"\\\\?\\C:\\Apps\\Extended\\a.") || GetLastError()!=ERROR_FILE_NOT_FOUND ||
        SetFileAttributesW(L"\\\\?\\C:\\Apps\\Extended\\a ",FILE_ATTRIBUTE_HIDDEN) ||
        MoveFileExW(L"\\\\?\\C:\\Apps\\Extended\\.\\a",dst,0) ||
        MoveFileExW(src,L"\\\\?\\C:\\Apps\\Extended\\b.",0) ||
        GetFileAttributesW(src)==INVALID_FILE_ATTRIBUTES) ExitProcess(42702);
    WCHAR longer[285]=L"\\\\?\\C:\\Apps\\Extended\\";
    unsigned count=0;
    while (longer[count]) ++count;
    for (unsigned i=0;i<248;i++) longer[count++]=L'x';
    longer[count]=0;
    if (count<=MAX_PATH || !MoveFileExW(src,longer,0) ||
        GetFileAttributesW(longer)==INVALID_FILE_ATTRIBUTES || !MoveFileExW(longer,src,0))
        ExitProcess(42705);
    if (!SetFileAttributesW(src,FILE_ATTRIBUTE_HIDDEN) ||
        !(GetFileAttributesW(L"C:\\Apps\\Extended\\a")&FILE_ATTRIBUTE_HIDDEN) ||
        !MoveFileExW(src,dst,0) || GetFileAttributesW(src)!=INVALID_FILE_ATTRIBUTES ||
        !CreateHardLinkW(link,dst,NULL) || !DeleteFileW(dst) ||
        GetFileAttributesW(link)==INVALID_FILE_ATTRIBUTES || !DeleteFileW(link)) ExitProcess(42703);
    if (RemoveDirectoryW(L"\\\\?\\C:\\Apps\\Extended.") || !RemoveDirectoryW(folder))
        ExitProcess(42704);
}

static void check_file_all_information(HMODULE nt,HANDLE h,BOOL directory)
{
    NTSTATUS (NTAPI *query)(HANDLE,PIO_STATUS_BLOCK,void *,ULONG,ULONG)=
        (void *)required(nt,"NtQueryInformationFile");
    IO_STATUS_BLOCK io={.Status=123,.Information=456};
    union { BYTE bytes[256]; DWORD d[64]; ULONGLONG q[32]; } data={0};
    static const WCHAR file_name[]=L"\\Apps\\Gpu-A.dat",dir_name[]=L"\\Apps";
    const WCHAR *name=directory ? dir_name : file_name;
    const DWORD length=(directory ? sizeof(dir_name) : sizeof(file_name))-sizeof(WCHAR);
    BY_HANDLE_FILE_INFORMATION attributes;
    if (!GetFileInformationByHandle(h,&attributes)) ExitProcess(42640);
    if ((DWORD)query(h,&io,&data,103,18)!=0xc0000004 ||
        io.Status!=123 || io.Information!=456) ExitProcess(42641);
    /* Even when the caller only provides sizeof(FILE_ALL_INFORMATION),
       NTFS returns the prefix and the length of the complete counted name. */
    for (DWORD n=104;n<=105;++n) {
        data.bytes[104]=0xaf;
        if ((DWORD)query(h,&io,&data,n,18)!=0x80000005 ||
            (DWORD)io.Status!=0x80000005 || io.Information!=104 ||
            data.d[24]!=length || data.bytes[104]!=0xaf ||
            data.d[25]!=((DWORD)name[1]<<16|name[0])) ExitProcess(42642);
        if (data.d[8]!=attributes.dwFileAttributes || data.d[12]!=attributes.nFileSizeLow ||
            data.d[13]!=attributes.nFileSizeHigh || data.d[14]!=attributes.nNumberOfLinks ||
            data.bytes[60] || data.bytes[61]!=directory || data.d[16]!=attributes.nFileIndexLow ||
            data.d[17]!=attributes.nFileIndexHigh || data.d[18] || data.d[22]!=0x20) ExitProcess(42643);
        if (data.d[19]!=(directory ? (FILE_READ_ATTRIBUTES|SYNCHRONIZE) : FILE_GENERIC_READ) ||
            data.q[10]!=(directory ? 0 : 2)) ExitProcess(42644);
    }
    check_file_access_mode(h,data.d[19],data.d[22]);
    if (query(h,&io,&data,sizeof(data),18) || io.Status || io.Information!=100+length ||
        data.d[24]!=length) ExitProcess(42645);
    for (unsigned i=0;i<length/sizeof(WCHAR);++i)
        if (((WCHAR *)(data.bytes+100))[i]!=name[i]) ExitProcess(42646);
}

static void check_directory_metadata(HMODULE kernel)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    NTSTATUS (NTAPI *open)(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,ULONG,ULONG)=
        (void *)required(nt,"NtOpenFile");
    BOOL (WINAPI *standard)(HANDLE,FILE_INFO_BY_HANDLE_CLASS,void *,DWORD)=
        (void *)required(kernel,"GetFileInformationByHandleEx");
    BOOL (WINAPI *attrs)(HANDLE,BY_HANDLE_FILE_INFORMATION *)=
        (void *)required(kernel,"GetFileInformationByHandle");
    BOOL (WINAPI *volume)(LPCWSTR,LPWSTR,DWORD,DWORD *,DWORD *,DWORD *,LPWSTR,DWORD)=
        (void *)required(kernel,"GetVolumeInformationW");
    WCHAR path[]=L"\\??\\C:\\Apps";
    UNICODE_STRING name={sizeof(path)-sizeof(WCHAR),sizeof(path),path};
    OBJECT_ATTRIBUTES attr={.Length=sizeof(attr),.ObjectName=&name,.Attributes=0x40};
    IO_STATUS_BLOCK io;
    HANDLE directory;
    FILE_STANDARD_INFO info;
    BY_HANDLE_FILE_INFORMATION metadata;
    WCHAR label[32],fs[32];
    DWORD serial,component,flags;
    if (open(&directory,FILE_READ_ATTRIBUTES|SYNCHRONIZE,&attr,&io,7,0x21)) ExitProcess(865);
    if (GetFileType(directory)!=FILE_TYPE_DISK || !standard(directory,FileStandardInfo,&info,sizeof(info)) ||
        !info.Directory || info.DeletePending || !info.NumberOfLinks || info.AllocationSize.QuadPart ||
        info.EndOfFile.QuadPart) ExitProcess(866);
    check_file_all_information(nt,directory,TRUE);
    HANDLE file=CreateFileW(L"C:\\Apps\\Gpu-A.dat",GENERIC_READ,7,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE || SetFilePointer(file,2,NULL,FILE_BEGIN)!=2) ExitProcess(42647);
    check_file_all_information(nt,file,FALSE);
    if (!CloseHandle(file)) ExitProcess(42648);
    if (!attrs(directory,&metadata) || !(metadata.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
        metadata.nFileSizeLow || metadata.nFileSizeHigh || !CloseHandle(directory)) ExitProcess(867);
    if (!volume(L"C:\\",label,32,&serial,&component,&flags,fs,32) ||
        serial!=metadata.dwVolumeSerialNumber || !component || !fs[0]) ExitProcess(868);
    BOOL (WINAPI *volume_a)(LPCSTR,LPSTR,DWORD,DWORD *,DWORD *,DWORD *,LPSTR,DWORD)=
        (void *)required(kernel,"GetVolumeInformationA");
    CHAR label_a[32],fs_a[32];
    DWORD serial_a,component_a,flags_a;
    if (!volume_a("C:\\",label_a,32,&serial_a,&component_a,&flags_a,fs_a,32) ||
        serial_a!=serial || component_a!=component || flags_a!=flags || fs[0]!=fs_a[0] ||
        !volume_a("C:\\",NULL,0,&serial_a,NULL,NULL,NULL,0) || serial_a!=serial) ExitProcess(869);
}

static void check_wine_imports(void)
{
    SLIST_HEADER list;
    SLIST_ENTRY first, second;
    InitializeSListHead(&list);
    FlushProcessWriteBuffers();
    if (GetCurrentProcessorNumber()!=0) ExitProcess(67);
    if (QueryDepthSList(&list) || InterlockedPopEntrySList(&list) ||
        InterlockedPushEntrySList(&list,&first) || InterlockedPushEntrySList(&list,&second)!=&first ||
        QueryDepthSList(&list)!=2 || InterlockedPopEntrySList(&list)!=&second ||
        InterlockedPopEntrySList(&list)!=&first || QueryDepthSList(&list)) ExitProcess(69);
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"), kernel32=GetModuleHandleW(L"kernel32.dll");
    HRESULT (WINAPI *set_flags)(DWORD)=(void *)required(kernel32,"WerSetFlags");
    HRESULT (WINAPI *get_flags)(HANDLE,DWORD *)=(void *)required(kernel32,"WerGetFlags");
    DWORD old_flags,flags;
    if (get_flags(GetCurrentProcess(),&old_flags) || set_flags(3) ||
        get_flags(GetCurrentProcess(),&flags) || flags!=3 ||
        get_flags(GetCurrentProcess(),NULL)!=E_INVALIDARG || set_flags(old_flags)) ExitProcess(2224);
    HRESULT (WINAPI *register_module)(LPCWSTR,void *)=(void *)required(kernel32,"WerRegisterRuntimeExceptionModule");
    HRESULT (WINAPI *unregister_module)(LPCWSTR,void *)=(void *)required(kernel32,"WerUnregisterRuntimeExceptionModule");
    if (register_module(NULL,NULL)!=E_INVALIDARG || register_module(L"fixture.dll",base)!=S_OK ||
        unregister_module(L"fixture.dll",NULL)!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ||
        unregister_module(L"fixture.dll",base)!=S_OK ||
        unregister_module(L"fixture.dll",base)!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ExitProcess(2208);
    /* Both aliases must reach Wine's no-collector implementation. */
    HRESULT (WINAPI *wer_register)(void *,DWORD)=(void *)required(kernel32,"WerRegisterMemoryBlock");
    HRESULT (WINAPI *wer_unregister)(void *)=(void *)required(kernel32,"WerUnregisterMemoryBlock");
    if ((FARPROC)wer_register!=required(base,"WerRegisterMemoryBlock") ||
        (FARPROC)wer_unregister!=required(base,"WerUnregisterMemoryBlock") ||
        wer_register(&list,sizeof(list))!=E_NOTIMPL || wer_unregister(&list)!=E_NOTIMPL) ExitProcess(577);
    check_thread_affinity(kernel32);
    check_extended_file_paths();
    check_directory_metadata(kernel32);
    check_feature_configuration();
    check_event_descriptors(kernel32);
    check_timer_queues(kernel32);
    check_section_images(kernel32);
    check_extended_user_name(kernel32);
    check_local_rpc(kernel32);
    check_native_waits(kernel32);
    check_shell_queries(kernel32);
    check_system_helpers(kernel32);
    check_nt_library();
    check_nt_names();
    check_nt_metadata();
    check_kernel_ansi(kernel32);
    check_legacy_crt();
    check_psapi(kernel32);
    check_privilege_names();
    check_language_names(kernel32);
    check_thread_mode(kernel32);
    check_ole_context_exports(kernel32);
    check_session_processes(kernel32);
    check_accounts(kernel32);
    check_guest_advapi(kernel32);
    check_user_objects(kernel32);
    check_range_locks(kernel32);
    check_guest_apc(kernel32);
    check_thread_context(kernel32);
    check_profile_file(kernel32);
    check_file_association();
    check_layout_id();
    check_menu_item_info();
    check_host_name();
    check_explicit_app_id();
    check_localized_names(kernel32);
    check_completion_port(kernel32);
    check_directory_packets(kernel32);
    check_named_pipes(kernel32);
    check_null_device();
    check_native_read();
    check_large_pipe();
    check_console_lifetime(kernel32);
    check_native_environment();
    check_runtime_environment(kernel32);
    check_locale_enumeration(kernel32);
    check_ui_languages(base);
    check_utf8_conversion();
    check_kernelbase_services();
    check_storage_provider();
    check_drive_and_capture();
    check_multimedia_thread();
    check_hid();
    check_process_parameters();
    check_qi_search();
    check_native_memory();
    check_geo_info(base);
    check_power_requests();
    check_nls_search();
    check_offered_memory();
    check_shcore_scale();
    check_idn();
    check_wnf_subscriptions();
    check_ui_settings(FALSE);
    const WCHAR mixed[]=L"aBc.BC";
    WCHAR *(WINAPI *find_i)(const WCHAR *,const WCHAR *)=(void *)GetProcAddress(base,"StrStrIW");
    WCHAR *(WINAPI *find_n)(const WCHAR *,WCHAR,UINT)=(void *)GetProcAddress(base,"StrChrNW");
    BOOL (WINAPI *trim)(WCHAR *,const WCHAR *)=(void *)GetProcAddress(base,"StrTrimW");
    int (WINAPI *compare_n)(const WCHAR *,const WCHAR *,int)=(void *)GetProcAddress(base,"StrCmpNICW");
    WCHAR trimmed[]=L"  Abc  ";
    if (!find_i || !find_n || !trim || !compare_n ||
        find_i(mixed,L"bc")!=mixed+1 || find_n(mixed,'.',3) || find_n(mixed,'.',4)!=mixed+3 ||
        !trim(trimmed,L" ") || trimmed[0]!='A' || trimmed[3] ||
        compare_n(mixed,L"ABC",3) || compare_n(mixed,L"ABD",3)>=0)
        ExitProcess(206);
    HMODULE shlwapi_search=LoadLibraryW(L"shlwapi.dll");
    WCHAR *(WINAPI *first_char)(const WCHAR *,WCHAR)=(void *)GetProcAddress(shlwapi_search,"StrChrW");
    WCHAR *(WINAPI *last_char)(const WCHAR *,const WCHAR *,WORD)=(void *)GetProcAddress(shlwapi_search,"StrRChrW");
    const WCHAR sample[]=L"a.b.c";
    if (!first_char || !last_char || first_char(sample,'.')!=sample+1 ||
        first_char(sample,0)!=sample+5 || last_char(sample,NULL,'.')!=sample+3 ||
        last_char(sample,sample+3,'.')!=sample+1 || last_char(sample,NULL,'x'))
        ExitProcess(204);
    WCHAR *(WINAPI *dup_string)(const WCHAR *)=(void *)GetProcAddress(shlwapi_search,"StrDupW");
    WCHAR *(WINAPI *copy_string)(WCHAR *,const WCHAR *,int)=(void *)GetProcAddress(shlwapi_search,"StrCpyNW");
    BOOL (WINAPI *parse32)(const WCHAR *,DWORD,int *)=(void *)GetProcAddress(shlwapi_search,"StrToIntExW");
    BOOL (WINAPI *parse64)(const WCHAR *,DWORD,LONGLONG *)=(void *)GetProcAddress(shlwapi_search,"StrToInt64ExW");
    WCHAR *duplicate=dup_string ? dup_string(sample) : NULL;
    int small;
    LONGLONG large;
    if (!duplicate || duplicate==sample || duplicate[4]!='c' || duplicate[5] || !copy_string ||
        copy_string(duplicate,L"abcd",3)!=duplicate || duplicate[1]!='b' || duplicate[2] ||
        LocalFree(duplicate) || !parse32 || !parse32(L"-42",0,&small) || small!=-42 ||
        !parse64 || !parse64(L"4294967296",0,&large) || large!=4294967296LL)
        ExitProcess(205);
    BOOL (WINAPI *query_image)(HANDLE,DWORD,WCHAR *,DWORD *)=
        (void *)GetProcAddress(base,"QueryFullProcessImageNameW");
    WCHAR image[MAX_PATH],expected_image[MAX_PATH];
    DWORD chars=GetModuleFileNameW(NULL,expected_image,MAX_PATH),capacity=chars;
    image[0]='!';
    if (!query_image || !chars || chars>=MAX_PATH ||
        query_image(GetCurrentProcess(),0,image,&capacity) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || capacity!=chars || image[0]!='!')
        ExitProcess(201);
    ++capacity;
    if (!query_image(GetCurrentProcess(),0,image,&capacity) || capacity!=chars)
        ExitProcess(202);
    for (DWORD i=0;i<=chars;++i)
        if (image[i]!=expected_image[i]) ExitProcess(203);
    WCHAR mapped[32];
    int (WINAPI *compare_w)(LCID,DWORD,LPCWSTR,int,LPCWSTR,int)=(void *)GetProcAddress(base,"CompareStringW");
    if (!compare_w || compare_w(0x409,NORM_IGNORECASE,L"Az",-1,L"aZ",-1)!=CSTR_EQUAL ||
        compare_w(0x409,0,L"ab",2,L"ac",2)!=CSTR_LESS_THAN ||
        ResolveLocaleName(L"en-US",mapped,32)!=6 || mapped[3]!='U' ||
        CompareStringEx(L"en-US",NORM_IGNORECASE,L"Az",-1,L"aZ",-1,NULL,NULL,0)!=CSTR_EQUAL ||
        LCMapStringW(0x409,LCMAP_UPPERCASE,L"az",-1,mapped,32)!=3 || mapped[0]!='A' || mapped[1]!='Z' || mapped[2] ||
        LCMapStringEx(L"ja-JP",LCMAP_FULLWIDTH,L"A",1,mapped,32,NULL,NULL,0)!=1 || mapped[0]!=0xff21 ||
        LCMapStringEx(L"en-US",NORM_IGNORENONSPACE,L"\x00e9",1,mapped,32,NULL,NULL,0)!=1 || mapped[0]!='e' ||
        !LCMapStringW(0x409,LCMAP_SORTKEY,L"test",-1,NULL,0)) ExitProcess(68);
    static const char *forwarded[]={"GetFileAttributesW","SetEndOfFile","K32GetModuleFileNameExW",
        "GetUserDefaultUILanguage","GetLocaleInfoW","GetLocalTime","GetDateFormatW","GetTimeFormatW",
        "FindNLSString","SetCurrentDirectoryW","FormatMessageW","GetFileAttributesExW","CreateDirectoryW"};
    for (unsigned i=0;i<ARRAYSIZE(forwarded);i++)
        if (required(kernel32,forwarded[i])!=required(base,forwarded[i])) ExitProcess(70);
    if (required(LoadLibraryW(L"advapi32.dll"),"RegGetValueW")!=required(base,"RegGetValueW")) ExitProcess(71);
    HMODULE path_api=LoadLibraryW(L"shlwapi.dll");
    static const char *path_forwards[]={"PathFileExistsA","PathFileExistsW","PathMatchSpecA",
        "PathMatchSpecW","PathMatchSpecExA","PathMatchSpecExW"};
    for (unsigned i=0;i<ARRAYSIZE(path_forwards);i++)
        if (required(path_api,path_forwards[i])!=required(base,path_forwards[i])) ExitProcess(71);
    HMODULE controls=LoadLibraryW(L"comctl32.dll");
    HIMAGELIST (WINAPI *create)(int,int,UINT,int,int)=(void *)required(controls,"ImageList_Create");
    BOOL (WINAPI *destroy)(HIMAGELIST)=(void *)required(controls,"ImageList_Destroy");
    COLORREF (WINAPI *set_bg)(HIMAGELIST,COLORREF)=(void *)required(controls,"ImageList_SetBkColor");
    COLORREF (WINAPI *get_bg)(HIMAGELIST)=(void *)required(controls,"ImageList_GetBkColor");
    HIMAGELIST images=create(16,16,ILC_COLOR32,0,1);
    COLORREF ink=RGB(17,34,51);
    if (!images || get_bg(images)!=CLR_NONE || set_bg(images,ink)!=CLR_NONE ||
        get_bg(images)!=ink || set_bg(images,CLR_NONE)!=ink || !destroy(images) ||
        get_bg(images)!=CLR_NONE) ExitProcess(49);
    HMODULE rpc=LoadLibraryW(L"rpcrt4.dll"), paths=LoadLibraryW(L"shlwapi.dll");
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll"), crypt=LoadLibraryW(L"crypt32.dll");
    if (!rpc || !paths || !crt || !crypt) ExitProcess(32);
    check_cert_store(crypt);
    check_local_rpc_binding(rpc);
    RPC_STATUS (WINAPI *format)(const UUID *,RPC_WSTR *)=(void *)required(rpc,"UuidToStringW");
    RPC_STATUS (WINAPI *release)(RPC_WSTR *)=(void *)required(rpc,"RpcStringFreeW");
    const UUID id={0xf1234567,0x89ab,0xcdef,{1,2,3,4,5,6,7,8}};
    const WCHAR expected[]=L"f1234567-89ab-cdef-0102-030405060708";
    RPC_WSTR string=NULL;
    if (format(&id,&string) || !string) ExitProcess(33);
    for (unsigned i=0;i<ARRAYSIZE(expected);i++) if (string[i]!=expected[i]) ExitProcess(34);
    RPC_STATUS (WINAPI *parse)(RPC_WSTR,UUID *)=(void *)required(rpc,"UuidFromStringW");
    RPC_STATUS (WINAPI *parseA)(RPC_CSTR,UUID *)=(void *)required(rpc,"UuidFromStringA");
    UUID parsed;
    if (parse(string,&parsed) || parsed.Data1!=id.Data1 || parsed.Data2!=id.Data2 || parsed.Data3!=id.Data3 ||
        parseA((RPC_CSTR)"F1234567-89AB-CDEF-0102-030405060708",&parsed) ||
        parsed.Data1!=id.Data1 || parsed.Data4[0]!=1 || parsed.Data4[7]!=8 ||
        parse((RPC_WSTR)L"f1234567-89ab-cdef-0102-03040506070g",&parsed)!=RPC_S_INVALID_STRING_UUID ||
        parse(NULL,&parsed) || parsed.Data1 || parsed.Data3 || parsed.Data4[7]) ExitProcess(2225);
    if (release(&string)) ExitProcess(35);

    const WCHAR path[]=L"C:\\old.ext\\plain.txt";
    WCHAR *(WINAPI *extension)(const WCHAR *)=(void *)required(paths,"PathFindExtensionW");
    BOOL (WINAPI *file_spec)(const WCHAR *)=(void *)required(paths,"PathIsFileSpecW");
    if (extension(path)!=path+ARRAYSIZE(path)-5 || file_spec(path) || !file_spec(L"name.ext")) ExitProcess(36);

    BOOL (WINAPI *decode)(LPCWSTR,DWORD,DWORD,BYTE *,DWORD *,DWORD *,DWORD *)=
        (void *)required(crypt,"CryptStringToBinaryW");
    BOOL (WINAPI *encode)(const BYTE *,DWORD,DWORD,LPWSTR,DWORD *)=
        (void *)required(crypt,"CryptBinaryToStringW");
    BYTE bytes[3]; DWORD count=sizeof(bytes);
    if (!decode(L"AAH/",4,CRYPT_STRING_BASE64,bytes,&count,NULL,NULL) ||
        count!=3 || bytes[0] || bytes[1]!=1 || bytes[2]!=255) ExitProcess(37);
    WCHAR encoded[5]; count=ARRAYSIZE(encoded);
    if (!encode(bytes,3,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&count) ||
        count!=4 || encoded[0]!='A' || encoded[1]!='A' || encoded[2]!='H' ||
        encoded[3]!='/' || encoded[4]) ExitProcess(38);

    typedef int (__cdecl *initializer)(void);
    initializer table[]={NULL,stop_initializing,unexpected_initializer};
    int (__cdecl *init)(initializer *,initializer *)=(void *)required(crt,"_initterm_e");
    int (__cdecl *sign)(double)=(void *)required(crt,"_ldsign");
    short (__cdecl *classify)(double)=(void *)required(crt,"_ldclass");
    if (init(table,table+ARRAYSIZE(table))!=17 || sign(-0.0)!=0x8000 ||
        classify(0.0)!=0 || classify(1.0)!=-1) ExitProcess(39);
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    int (WINAPI *compare)(LPCWSTR,int,LPCWSTR,int,BOOL)=(void *)required(kernel,"CompareStringOrdinal");
    if (compare(L"a",-1,L"A",-1,TRUE)!=CSTR_EQUAL) ExitProcess(40);
}

void start(void)
{
    check_ucrtbase_exception_mode();
    check_media_timing();
    check_media_buffers();
    check_user32_message_queue();
    check_nt_resource_search();
    check_d3dkmt_share_capability();
    check_transient_object_security();
    check_user32_message_hooks();
    check_oleaut32();
    check_named_section();
    check_com_error_info();
    check_sechost_sddl();
    check_version_query();
    check_avl_table();
    check_generic_table();
    check_service_sid();
    check_package_sid();
    check_local_memory();
    check_directory_query();
    check_guest_session();
    check_rtl_heap_lifecycle();
    check_section_rtl_heap();
    check_private_rtl_heap();
    check_proc_thread_attributes();
    check_urlmon_mime();
    check_crt_locales();
    check_crt_file_position();
    check_crt_calendar();
    check_crt_stream_table();
    check_crt_open();
    check_thread_cpu_state();
    check_shell_ansi_paths();
    check_dialog_controls();
    check_association();
    check_legacy_runtime();
    check_language_detection();
    check_network_path();
    check_ole32_lockbytes();
    check_ole32_compound_storage();
    check_resource_enumeration();
    check_cabinet();
    check_xinput();
    check_device_discovery();
    check_uniscribe();
    check_gdiplus_bitmap();
    check_gdi_abort_proc();
    check_print_no_device();
    check_combase_runtime();
    HMODULE imm=LoadLibraryW(L"imm32.dll");
    BOOL (WINAPI *disable_legacy)(void)=(void *)required(imm,"ImmDisableLegacyIME");
    DWORD (WINAPI *tm_flags)(void)=(void *)required(imm,"CtfImmGetTMAEFlags");
    BOOL (WINAPI *started)(void)=(void *)required(imm,"CtfImmIsCiceroStartedInThread");
    HRESULT (WINAPI *set_started)(BOOL)=(void *)required(imm,"CtfImmSetCiceroStartInThread");
    if (tm_flags() || started() || set_started(TRUE)!=S_OK || !started() ||
        tm_flags() || set_started(FALSE)!=S_OK || started() ||
        (FARPROC)tm_flags!=GetProcAddress(imm,MAKEINTRESOURCEA(26))) ExitProcess(468);
    HANDLE (WINAPI *input_context)(HWND)=(void *)required(imm,"ImmGetContext");
    if (!disable_legacy() || input_context(NULL) || !GetProcAddress(imm,"ImmReleaseContext"))
        ExitProcess(468);
    HRESULT (WINAPI *last_ime_window_destroyed)(HWND)=(void *)required(imm,"CtfImmLastEnabledWndDestroy");
    if (last_ime_window_destroyed(NULL)!=S_OK ||
        (FARPROC)last_ime_window_destroyed!=GetProcAddress(imm,MAKEINTRESOURCEA(33)))
        ExitProcess(468);
    FreeLibrary(imm);
    check_dialog_message_routing();
    check_production_child_windows();
    check_dialog_resources();
    check_ucrtbase();
    check_crt_environment();
    check_wait_address();
    check_win32_sync();
    check_write_watch();
    check_d2d_dependencies();
    check_wine_imports();
    check_trace_provider();
    static const struct { const WCHAR *dll; const char *symbol; } exports[] = {
        {L"comctl32.dll", "ImageList_Create"}, {L"comdlg32.dll", "GetFileTitleW"},
        {L"propsys.dll", "PSGetPropertyDescription"}, {L"combase.dll", "WindowsCreateString"},
        {L"ole32.dll", "CoTaskMemAlloc"}, {L"dxgi.dll", "CreateDXGIFactory1"},
        {L"d3d9.dll", "Direct3DCreate9"}, {L"d3d8.dll", "Direct3DCreate8"},
        {L"ddraw.dll", "DirectDrawCreateEx"},
    };
    FARPROC funcs[ARRAYSIZE(exports)];
    for (unsigned i=0;i<ARRAYSIZE(exports);i++) {
        HMODULE dll=LoadLibraryW(exports[i].dll);
        if (!dll || !(funcs[i]=GetProcAddress(dll,exports[i].symbol))) ExitProcess(10+i);
    }
    WCHAR title[16];
    if (((short (WINAPI *)(LPCWSTR,LPWSTR,WORD))funcs[1])(L"C:\\test.txt",title,16)
            || title[0]!='t' || title[8]) ExitProcess(20);
    void *mem=((void *(WINAPI *)(SIZE_T))funcs[4])(16);
    if (!mem) ExitProcess(21);
    ((void (WINAPI *)(void *))GetProcAddress(GetModuleHandleW(L"combase.dll"),"CoTaskMemFree"))(mem);
    static const GUID factory_id={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
    IDXGIFactory1 *factory=NULL;
    if (FAILED(((HRESULT (WINAPI *)(REFIID,void **))funcs[5])(&factory_id,(void **)&factory))) ExitProcess(22);
    IDXGIAdapter1 *adapter=NULL;
    HRESULT hr=IDXGIFactory1_EnumAdapters1(factory,0,&adapter);
    if (SUCCEEDED(hr)) IDXGIAdapter1_Release(adapter);
    else if (hr!=DXGI_ERROR_NOT_FOUND) ExitProcess(23);
    IDXGIFactory1_Release(factory);
    IUnknown *d3d8=((IUnknown *(WINAPI *)(UINT))funcs[7])(220);
    IUnknown *identity=NULL;
    static const GUID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!d3d8 || IUnknown_QueryInterface(d3d8,&iid_unknown,(void **)&identity)!=S_OK ||
        identity!=d3d8 || IUnknown_Release(identity)!=1 || IUnknown_Release(d3d8)) ExitProcess(1100);
    static const GUID iid_dd7={0x15e65ec0,0x3b9c,0x11d2,{0xb9,0x2f,0x00,0x60,0x97,0x97,0xea,0x5b}};
    IDirectDraw7 *dd=NULL;
    IDirectDrawSurface7 *offscreen=NULL;
    DDSURFACEDESC2 d={.dwSize=sizeof(d),.dwFlags=DDSD_WIDTH|DDSD_HEIGHT|DDSD_CAPS,
        .dwWidth=5,.dwHeight=4,.ddsCaps.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_SYSTEMMEMORY};
    DDBLTFX fill={.dwSize=sizeof(fill),.dwFillColor=0x1f4293};
    RECT area={2,1,4,3};
    if (((HRESULT (WINAPI *)(GUID *,void **,REFIID,IUnknown *))funcs[8])(NULL,(void **)&dd,&iid_dd7,NULL) ||
        IDirectDraw7_SetCooperativeLevel(dd,NULL,DDSCL_NORMAL) ||
        IDirectDraw7_CreateSurface(dd,&d,&offscreen,NULL) ||
        IDirectDrawSurface7_Blt(offscreen,&area,NULL,NULL,DDBLT_COLORFILL,&fill) ||
        IDirectDrawSurface7_Lock(offscreen,&area,&d,DDLOCK_READONLY,NULL) ||
        d.lPitch!=20 || !d.lpSurface || (*(DWORD *)d.lpSurface&0xffffff)!=0x1f4293 ||
        IDirectDrawSurface7_Blt(offscreen,&area,NULL,NULL,DDBLT_COLORFILL,&fill)!=DDERR_SURFACEBUSY ||
        IDirectDrawSurface7_Unlock(offscreen,&area) || IDirectDrawSurface7_Release(offscreen) ||
        IDirectDraw7_Release(dd)) ExitProcess(1101);
    check_d3d9_diagnostics(GetModuleHandleW(L"d3d9.dll"));
    IDirect3D9 *d3d=((IDirect3D9 *(WINAPI *)(UINT))funcs[6])(D3D_SDK_VERSION);
    if (!d3d) ExitProcess(24);
    D3DADAPTER_IDENTIFIER9 adapter_id;
    D3DDISPLAYMODE display,enumerated;
    D3DCAPS9 caps;
    DWORD quality=0;
    if (IDirect3D9_GetAdapterCount(d3d)!=1 || !IDirect3D9_GetAdapterMonitor(d3d,0)) ExitProcess(920);
    if (IDirect3D9_GetAdapterMonitor(d3d,1)) ExitProcess(921);
    if (FAILED(IDirect3D9_GetAdapterIdentifier(d3d,0,0,&adapter_id)) || !adapter_id.Description[0]) ExitProcess(922);
    if (FAILED(IDirect3D9_GetAdapterDisplayMode(d3d,0,&display)) || !display.Width || !display.Height) ExitProcess(923);
    if (IDirect3D9_GetAdapterModeCount(d3d,0,display.Format)!=1) ExitProcess(924);
    if (FAILED(IDirect3D9_EnumAdapterModes(d3d,0,display.Format,0,&enumerated))) ExitProcess(925);
    if (display.Width!=enumerated.Width || display.Height!=enumerated.Height) ExitProcess(926);
    if (SUCCEEDED(IDirect3D9_EnumAdapterModes(d3d,0,display.Format,1,&enumerated))) ExitProcess(927);
    if (FAILED(IDirect3D9_GetDeviceCaps(d3d,0,D3DDEVTYPE_HAL,&caps)) || caps.DeviceType!=D3DDEVTYPE_HAL) ExitProcess(928);
    if (FAILED(IDirect3D9_CheckDeviceType(d3d,0,D3DDEVTYPE_HAL,display.Format,D3DFMT_UNKNOWN,TRUE))) ExitProcess(929);
    if (FAILED(IDirect3D9_CheckDeviceType(d3d,0,D3DDEVTYPE_HAL,display.Format,display.Format,FALSE)) ||
        SUCCEEDED(IDirect3D9_CheckDeviceType(d3d,0,D3DDEVTYPE_HAL,display.Format,D3DFMT_UNKNOWN,FALSE)) ||
        FAILED(IDirect3D9_CheckDeviceMultiSampleType(d3d,0,D3DDEVTYPE_HAL,display.Format,FALSE,
            D3DMULTISAMPLE_NONE,&quality)) || quality!=1) ExitProcess(930);
    if (FAILED(IDirect3D9_CheckDepthStencilMatch(d3d,0,D3DDEVTYPE_HAL,display.Format,display.Format,D3DFMT_D24S8))) ExitProcess(931);
    if (FAILED(IDirect3D9_CheckDeviceFormat(d3d,0,D3DDEVTYPE_HAL,display.Format,D3DUSAGE_QUERY_FILTER,
                                            D3DRTYPE_TEXTURE,D3DFMT_A8R8G8B8)) ||
        SUCCEEDED(IDirect3D9_CheckDeviceFormat(d3d,0,D3DDEVTYPE_HAL,display.Format,D3DUSAGE_QUERY_FILTER,
                                               D3DRTYPE_TEXTURE,D3DFMT_D24S8))) ExitProcess(1181);
    if (FAILED(IDirect3D9_CheckDeviceMultiSampleType(d3d,0,D3DDEVTYPE_HAL,display.Format,TRUE,D3DMULTISAMPLE_NONE,&quality))) ExitProcess(932);
    if (quality!=1 || SUCCEEDED(IDirect3D9_CheckDeviceMultiSampleType(d3d,0,D3DDEVTYPE_HAL,display.Format,TRUE,D3DMULTISAMPLE_4_SAMPLES,NULL))) ExitProcess(933);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd && *cmd!=' ') ++cmd;
    if (*cmd && cmd[1]=='G') {
        check_icon_resource();
        WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"BundledD3D9"};
        if (!RegisterClassW(&wc)) ExitProcess(25);
        HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"D3D9",WS_POPUP|WS_VISIBLE,0,0,16,16,NULL,NULL,NULL,NULL);
        check_ddraw_readback(hwnd);
        check_d3d8_readback(hwnd);
        HMODULE gdi=GetModuleHandleW(L"gdi32.dll");
        check_desktop_dc(gdi);
        int (WINAPI *choose)(HDC,const PIXELFORMATDESCRIPTOR *)=(void *)required(gdi,"ChoosePixelFormat");
        int (WINAPI *format)(HDC)=(void *)required(gdi,"GetPixelFormat");
        BOOL (WINAPI *set)(HDC,int,const PIXELFORMATDESCRIPTOR *)=(void *)required(gdi,"SetPixelFormat");
        BOOL (WINAPI *swap)(HDC)=(void *)required(gdi,"SwapBuffers");
        PIXELFORMATDESCRIPTOR pfd={.nSize=sizeof(pfd),.nVersion=1,
            .dwFlags=PFD_DRAW_TO_WINDOW|PFD_DOUBLEBUFFER|PFD_SUPPORT_OPENGL,
            .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24};
        HDC wdc=GetDC(hwnd);
        if (!wdc || WindowFromDC(wdc)!=hwnd || format(wdc) || choose(wdc,&pfd)!=1 || set(wdc,2,&pfd) ||
            !set(wdc,1,&pfd) || !ReleaseDC(hwnd,wdc) || !(wdc=GetDC(hwnd)) || format(wdc)!=1) ExitProcess(1102);
        HMODULE gl=GetModuleHandleW(L"opengl32.dll");
        HGLRC (WINAPI *create)(HDC)=(void *)required(gl,"wglCreateContext");
        BOOL (WINAPI *bind)(HDC,HGLRC)=(void *)required(gl,"wglMakeCurrent");
        BOOL (WINAPI *destroy)(HGLRC)=(void *)required(gl,"wglDeleteContext");
        HDC (WINAPI *current_dc)(void)=(void *)required(gl,"wglGetCurrentDC");
        void (WINAPI *viewport)(INT,INT,INT,INT)=(void *)required(gl,"glViewport");
        void (WINAPI *clear)(UINT)=(void *)required(gl,"glClear");
        void (WINAPI *begin)(UINT)=(void *)required(gl,"glBegin");
        void (WINAPI *vertex)(float,float)=(void *)required(gl,"glVertex2f");
        void (WINAPI *end)(void)=(void *)required(gl,"glEnd");
        UINT (WINAPI *error)(void)=(void *)required(gl,"glGetError");
        HGLRC rc=create(wdc);
        if (!rc || current_dc() || !bind(wdc,rc) || current_dc()!=wdc) ExitProcess(1103);
        void (WINAPI *finish)(void)=(void *)required(gl,"glFinish");
        void (WINAPI *read)(INT,INT,INT,INT,UINT,UINT,void *)=(void *)required(gl,"glReadPixels");
        void (WINAPI *store)(UINT,INT)=(void *)required(gl,"glPixelStorei");
        void (WINAPI *clear_color)(float,float,float,float)=(void *)required(gl,"glClearColor");
        void (WINAPI *color)(float,float,float,float)=(void *)required(gl,"glColor4f");
        viewport(0,0,16,16);
        clear_color(0,0,1,0);
        clear(0x4000);
        color(1,0,0,1);
        begin(7);
        vertex(-1,-1); vertex(1,-1); vertex(1,0); vertex(-1,0);
        end();
        finish();
        DWORD pixels[4]={0};
        read(1,7,2,2,0x1908,0x1401,pixels);
        if (error() || pixels[0]!=0xff0000ff || pixels[1]!=0xff0000ff ||
            pixels[2]!=0x00ff0000 || pixels[3]!=0x00ff0000) ExitProcess(1224);
        BYTE rows[32];
        for (UINT i=0;i<sizeof(rows);i++) rows[i]=0x55;
        store(0xd05,4); /* GL_PACK_ALIGNMENT */
        store(0xd02,2); /* GL_PACK_ROW_LENGTH */
        store(0xd03,1); /* GL_PACK_SKIP_ROWS */
        read(-1,7,2,2,0x1907,0x1401,rows);
        if (error() || rows[10]!=0x55 || rows[11]!=255 || rows[12] || rows[13] ||
            rows[14]!=0x55 || rows[19] || rows[20] || rows[21]!=255 || rows[22]!=0x55) ExitProcess(1225);
        read(0,0,-1,0,0x1908,0x1401,pixels);
        if (error()!=0x501) ExitProcess(1226);
        begin(7);
        finish();
        end();
        if (error()!=0x502) ExitProcess(1227);
        color(1,1,1,1);
        viewport(-2,0,20,20);
        clear(0x4100);
        begin(7);
        vertex(-1,-1); vertex(1,-1); vertex(1,1); vertex(-1,1);
        end();
        if (error() || !swap(wdc) || !bind(NULL,NULL) || current_dc() || !destroy(rc) ||
            !ReleaseDC(hwnd,wdc)) ExitProcess(1104);
        D3DPRESENT_PARAMETERS pp={.BackBufferWidth=16,.BackBufferHeight=16,.BackBufferFormat=D3DFMT_X8R8G8B8,
            .BackBufferCount=2,.SwapEffect=D3DSWAPEFFECT_DISCARD,.Windowed=TRUE,
            .EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=D3DFMT_D24S8,.Flags=D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL,
            .PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE};
        IDirect3DDevice9 *device=NULL;
        /* AMD64 keeps the caller's x87 mode without D3DCREATE_FPU_PRESERVE. */
        WORD saved_cw,device_cw,round_up=0xb7f;
        __asm__ volatile("fnstcw %0" : "=m"(saved_cw));
        __asm__ volatile("fldcw %0" : : "m"(round_up));
        if (!hwnd || FAILED(IDirect3D9_CreateDevice(d3d,0,D3DDEVTYPE_HAL,hwnd,
                D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device))) ExitProcess(26);
        __asm__ volatile("fnstcw %0" : "=m"(device_cw));
        __asm__ volatile("fldcw %0" : : "m"(saved_cw));
        if (device_cw!=round_up) ExitProcess(1190);
        IDirect3DVertexBuffer9 *points=NULL;
        if (FAILED(IDirect3DDevice9_CreateVertexBuffer(device,320,
                D3DUSAGE_DYNAMIC|D3DUSAGE_POINTS|D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&points,NULL)) ||
            IDirect3DVertexBuffer9_Release(points)) ExitProcess(1182);
        check_uia_host_provider(hwnd);
        IDirect3DSwapChain9 *chain;
        IDirect3DSurface9 *first,*second,*render,*depth,*detached;
        D3DSURFACE_DESC desc;
        D3DPRESENT_PARAMETERS actual;
        if (IDirect3DDevice9_GetNumberOfSwapChains(device)!=1 ||
            FAILED(IDirect3DDevice9_GetSwapChain(device,0,&chain)) ||
            FAILED(IDirect3DSwapChain9_GetPresentParameters(chain,&actual)) ||
            actual.BackBufferCount!=2 || actual.hDeviceWindow!=hwnd ||
            FAILED(IDirect3DSwapChain9_GetBackBuffer(chain,0,D3DBACKBUFFER_TYPE_MONO,&first)) ||
            FAILED(IDirect3DDevice9_GetBackBuffer(device,0,1,D3DBACKBUFFER_TYPE_MONO,&second)) ||
            first==second || FAILED(IDirect3DDevice9_GetRenderTarget(device,0,&render)) || render!=first ||
            FAILED(IDirect3DSurface9_GetDesc(first,&desc)) || desc.Width!=16 || desc.Height!=16 ||
            desc.Format!=D3DFMT_X8R8G8B8 || desc.Usage!=D3DUSAGE_RENDERTARGET ||
            FAILED(IDirect3DDevice9_GetDepthStencilSurface(device,&depth)) ||
            FAILED(IDirect3DSurface9_GetDesc(depth,&desc)) || desc.Format!=D3DFMT_D24S8 ||
            FAILED(IDirect3DDevice9_SetDepthStencilSurface(device,NULL)) ||
            IDirect3DDevice9_GetDepthStencilSurface(device,&detached)!=D3DERR_NOTFOUND || detached ||
            FAILED(IDirect3DDevice9_SetDepthStencilSurface(device,depth)) ||
            IDirect3DDevice9_Reset(device,&pp)!=D3DERR_INVALIDCALL) ExitProcess(935);
        IDirect3DSurface9_Release(render);
        IDirect3DSurface9_Release(first);
        IDirect3DSurface9_Release(second);
        IDirect3DSurface9_Release(depth);
        IDirect3DSwapChain9_Release(chain);
        check_d3d9_state(device);
        check_d3d9_blocks(device);
        check_d3d9_mesh(device);
        check_d3d9_buffer_identity(device);
        check_render_texture(device);
        check_d3d9_readback(device);
        check_d3d9_events(device);
        check_d3d9_fullscreen(device,hwnd,display,pp);
        if (FAILED(IDirect3DDevice9_Reset(device,&pp))) ExitProcess(936);
        check_d3d9_state(device);
        IDirect3DTexture9 *tex;
        IDirect3DBaseTexture9 *bound;
        IDirect3DSurface9 *level;
        D3DLOCKED_RECT mapped,again;
        RECT area={1,0,3,1},outside={0,0,9,1};
        if (FAILED(IDirect3DDevice9_CreateTexture(device,8,4,0,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&tex,NULL)) ||
            IDirect3DTexture9_GetLevelCount(tex)!=4 ||
            FAILED(IDirect3DTexture9_GetLevelDesc(tex,1,&desc)) || desc.Width!=4 || desc.Height!=2 ||
            desc.Pool!=D3DPOOL_MANAGED || desc.Format!=D3DFMT_A8R8G8B8 ||
            FAILED(IDirect3DTexture9_GetSurfaceLevel(tex,1,&level)) ||
            IDirect3DTexture9_LockRect(tex,1,&mapped,&outside,0)!=D3DERR_INVALIDCALL ||
            FAILED(IDirect3DTexture9_LockRect(tex,1,&mapped,&area,0)) || mapped.Pitch!=16 ||
            IDirect3DSurface9_LockRect(level,&again,NULL,D3DLOCK_READONLY)!=D3DERR_INVALIDCALL)
            ExitProcess(937);
        *(DWORD *)mapped.pBits=0xffaabbcc;
        if (FAILED(IDirect3DTexture9_UnlockRect(tex,1)) ||
            FAILED(IDirect3DDevice9_SetTexture(device,0,(IDirect3DBaseTexture9 *)tex)) ||
            FAILED(IDirect3DDevice9_SetTexture(device,1,(IDirect3DBaseTexture9 *)tex)) ||
            IDirect3DDevice9_SetTexture(device,16,(IDirect3DBaseTexture9 *)tex)!=D3DERR_INVALIDCALL ||
            IDirect3DTexture9_Release(tex)!=1 ||
            FAILED(IDirect3DSurface9_LockRect(level,&mapped,NULL,D3DLOCK_READONLY)) ||
            ((DWORD *)mapped.pBits)[1]!=0xffaabbcc || FAILED(IDirect3DSurface9_UnlockRect(level)) ||
            IDirect3DSurface9_Release(level)!=0 ||
            FAILED(IDirect3DDevice9_SetTexture(device,0,NULL)) ||
            FAILED(IDirect3DDevice9_GetTexture(device,1,&bound)) || bound!=(IDirect3DBaseTexture9 *)tex ||
            FAILED(IDirect3DDevice9_Reset(device,&pp))) ExitProcess(938);
        if (FAILED(IDirect3DTexture9_LockRect(tex,1,&mapped,NULL,D3DLOCK_READONLY)) ||
            ((DWORD *)mapped.pBits)[1]!=0xffaabbcc || FAILED(IDirect3DTexture9_UnlockRect(tex,1)) ||
            IDirect3DBaseTexture9_Release(bound) ||
            FAILED(IDirect3DDevice9_GetTexture(device,0,&bound)) || bound) ExitProcess(939);
        IDirect3DTexture9 *src,*dst;
        if (FAILED(IDirect3DDevice9_CreateTexture(device,3,2,1,0,D3DFMT_L8,D3DPOOL_SYSTEMMEM,&src,NULL)) ||
            FAILED(IDirect3DDevice9_CreateTexture(device,3,2,1,D3DUSAGE_DYNAMIC,D3DFMT_L8,D3DPOOL_DEFAULT,&dst,NULL)) ||
            FAILED(IDirect3DTexture9_LockRect(src,0,&mapped,NULL,0)) || mapped.Pitch!=4 ||
            IDirect3DDevice9_Reset(device,&pp)!=D3DERR_INVALIDCALL) ExitProcess(940);
        ((BYTE *)mapped.pBits)[mapped.Pitch+2]=0x72;
        if (FAILED(IDirect3DTexture9_UnlockRect(src,0)) ||
            FAILED(IDirect3DDevice9_UpdateTexture(device,(IDirect3DBaseTexture9 *)src,(IDirect3DBaseTexture9 *)dst)) ||
            FAILED(IDirect3DTexture9_LockRect(dst,0,&mapped,NULL,D3DLOCK_READONLY)) ||
            ((BYTE *)mapped.pBits)[mapped.Pitch+2]!=0x72 || FAILED(IDirect3DTexture9_UnlockRect(dst,0)) ||
            IDirect3DTexture9_Release(src) || IDirect3DTexture9_Release(dst)) ExitProcess(941);
        /* More live mesh pairs than the renderer's resident upload slots.
         * Applications can read and modify subranges across a Reset. */
        IDirect3DVertexBuffer9 *meshes[10];
        IDirect3DIndexBuffer9 *mesh_indices;
        D3DVERTEXBUFFER_DESC mesh_desc;
        const DWORD mesh_fvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX1;
        void *data;
        for (UINT i=0;i<ARRAYSIZE(meshes);++i) {
            if (FAILED(IDirect3DDevice9_CreateVertexBuffer(device,98304,0,mesh_fvf,D3DPOOL_MANAGED,meshes+i,NULL)) ||
                FAILED(IDirect3DVertexBuffer9_Lock(meshes[i],65536,4,&data,D3DLOCK_NOSYSLOCK))) ExitProcess(946);
            *(DWORD *)data=0x12340000+i;
            if (FAILED(IDirect3DVertexBuffer9_Unlock(meshes[i]))) ExitProcess(947);
        }
        if (FAILED(IDirect3DVertexBuffer9_GetDesc(meshes[0],&mesh_desc)) || mesh_desc.FVF!=mesh_fvf ||
            mesh_desc.Pool!=D3DPOOL_MANAGED || mesh_desc.Usage || mesh_desc.Size!=98304 ||
            FAILED(IDirect3DDevice9_CreateIndexBuffer(device,6,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&mesh_indices,NULL)) ||
            FAILED(IDirect3DDevice9_SetIndices(device,mesh_indices)) ||
            FAILED(IDirect3DDevice9_SetStreamSource(device,0,meshes[0],0,32)) ||
            FAILED(IDirect3DDevice9_Reset(device,&pp)) ||
            IDirect3DIndexBuffer9_Release(mesh_indices)) ExitProcess(948);
        for (UINT i=0;i<ARRAYSIZE(meshes);++i) {
            if (IDirect3DVertexBuffer9_Lock(meshes[i],98303,2,&data,0)!=D3DERR_INVALIDCALL ||
                FAILED(IDirect3DVertexBuffer9_Lock(meshes[i],65536,0,&data,D3DLOCK_READONLY)) ||
                *(DWORD *)data!=0x12340000+i) ExitProcess(949);
            void *alias;
            if (FAILED(IDirect3DVertexBuffer9_Lock(meshes[i],65536,4,&alias,D3DLOCK_READONLY)) ||
                alias!=data || FAILED(IDirect3DVertexBuffer9_Unlock(meshes[i])) ||
                *(DWORD *)data!=0x12340000+i || FAILED(IDirect3DVertexBuffer9_Unlock(meshes[i])) ||
                IDirect3DVertexBuffer9_Unlock(meshes[i])!=D3DERR_INVALIDCALL ||
                IDirect3DVertexBuffer9_Release(meshes[i])) ExitProcess(950);
        }
        DWORD blend=0;
        const struct { FLOAT x,y,z,w; DWORD color; } tri[]={
            {0,0,0.5f,1,0x80ff0000},{15,0,0.5f,1,0x80ff0000},{0,15,0.5f,1,0x80ff0000}};
        if (pp.BackBufferCount!=2 ||
            FAILED(IDirect3DDevice9_SetRenderState(device,D3DRS_ALPHABLENDENABLE,TRUE)) ||
            FAILED(IDirect3DDevice9_SetRenderState(device,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA)) ||
            FAILED(IDirect3DDevice9_SetRenderState(device,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA)) ||
            SUCCEEDED(IDirect3DDevice9_SetRenderState(device,D3DRS_SRCBLEND,0)) ||
            FAILED(IDirect3DDevice9_GetRenderState(device,D3DRS_SRCBLEND,&blend)) || blend!=D3DBLEND_SRCALPHA ||
            FAILED(IDirect3DDevice9_SetRenderState(device,D3DRS_CULLMODE,D3DCULL_NONE)) ||
            FAILED(IDirect3DDevice9_SetFVF(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE))) ExitProcess(934);
        IDirect3DVertexDeclaration9 *decl,*copy;
        IDirect3DDevice9 *owner;
        D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1];
        UINT element_count=0;
        DWORD fvf;
        if (FAILED(IDirect3DDevice9_GetVertexDeclaration(device,&decl)) || !decl ||
            FAILED(IDirect3DVertexDeclaration9_GetDevice(decl,&owner)) || owner!=device ||
            FAILED(IDirect3DVertexDeclaration9_GetDeclaration(decl,NULL,&element_count)) ||
            element_count!=3 || FAILED(IDirect3DVertexDeclaration9_GetDeclaration(decl,elements,&element_count)) ||
            elements[0].Type!=D3DDECLTYPE_FLOAT4 || elements[0].Usage!=D3DDECLUSAGE_POSITIONT ||
            elements[1].Offset!=16 || elements[1].Type!=D3DDECLTYPE_D3DCOLOR ||
            elements[1].Usage!=D3DDECLUSAGE_COLOR || elements[2].Stream!=0xff) ExitProcess(943);
        IDirect3DDevice9_Release(owner);
        IDirect3DVertexDeclaration9_Release(decl);
        if (FAILED(IDirect3DDevice9_CreateVertexDeclaration(device,elements,&decl)) ||
            FAILED(IDirect3DDevice9_SetVertexDeclaration(device,decl)) ||
            IDirect3DVertexDeclaration9_Release(decl) ||
            FAILED(IDirect3DDevice9_GetFVF(device,&fvf)) || fvf ||
            FAILED(IDirect3DDevice9_GetVertexDeclaration(device,&copy)) || decl!=copy ||
            IDirect3DVertexDeclaration9_Release(copy)) ExitProcess(944);
        elements[1].Type=D3DDECLTYPE_UNUSED;
        if (IDirect3DDevice9_CreateVertexDeclaration(device,elements,&decl)!=D3DERR_INVALIDCALL || decl)
            ExitProcess(945);
        for (UINT i=0;i<3;++i) {
            if (FAILED(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff4488cc,1,0)) ||
                FAILED(IDirect3DDevice9_BeginScene(device)) ||
                FAILED(IDirect3DDevice9_DrawPrimitiveUP(device,D3DPT_TRIANGLELIST,1,tri,sizeof(tri[0]))) ||
                FAILED(IDirect3DDevice9_EndScene(device))) ExitProcess(27);
            if (FAILED(IDirect3DDevice9_Present(device,NULL,NULL,NULL,NULL))) ExitProcess(28);
        }
        if (IDirect3DDevice9_Release(device)) ExitProcess(942);
        DestroyWindow(hwnd);
    }
    IDirect3D9_Release(d3d);
    ExitProcess(42);
}

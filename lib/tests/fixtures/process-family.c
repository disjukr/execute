#include <windows.h>
#include <tlhelp32.h>
#include <winver.h>
#include "process-image.h"
#include "process-dep.h"
__declspec(dllimport) int _cputs(const char *);

static void check_process_info(const PROCESS_INFORMATION *child,DWORD code)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(nt,"NtQueryInformationProcess");
    struct { LONG exit_code; void *peb; ULONG_PTR affinity; LONG priority; ULONG_PTR pid,parent; } info;
    _Static_assert(sizeof(info)==48,"native process information");
    HANDLE self=GetCurrentProcess();
    ULONG len=999;
    if (!query || query(self,0,&info,sizeof(info)-1,&len)!=(LONG)0xc0000004 || len!=999 ||
        query(self,0,&info,sizeof(info)+1,&len)!=(LONG)0xc0000004 || len!=999) ExitProcess(185);
    if (query(self,0,&info,sizeof(info),&len) || len!=sizeof(info) || info.exit_code!=STILL_ACTIVE ||
        info.pid!=GetCurrentProcessId() || !info.peb || !info.affinity || info.priority!=8) ExitProcess(186);
    if (query(child->hProcess,0,&info,sizeof(info),&len) || info.exit_code!=code ||
        info.pid!=child->dwProcessId || info.parent!=GetCurrentProcessId()) ExitProcess(187);
    ULONG_PTR wow=1;
    if (query(self,26,&wow,sizeof(wow),&len) || len!=sizeof(wow) || wow) ExitProcess(188);
}

static void check_startup_apis(void)
{
    HMODULE kernel=LoadLibraryW(L"kernelbase.dll");
    BOOL (WINAPI *get_version)(OSVERSIONINFOW *)=(void *)GetProcAddress(kernel,"GetVersionExW");
    void (WINAPI *init_once)(PINIT_ONCE)=(void *)GetProcAddress(kernel,"InitOnceInitialize");
    void (WINAPI *debug)(LPCSTR)=(void *)GetProcAddress(kernel,"OutputDebugStringA");
    void (WINAPI *debug_w)(LPCWSTR)=(void *)GetProcAddress(kernel,"OutputDebugStringW");
    BOOL (WINAPI *wow)(HANDLE,BOOL *)=(void *)GetProcAddress(kernel,"IsWow64Process");
    BOOL (WINAPI *machines)(HANDLE,USHORT *,USHORT *)=(void *)GetProcAddress(kernel,"IsWow64Process2");
    BOOL (WINAPI *disable)(void **)=(void *)GetProcAddress(kernel,"Wow64DisableWow64FsRedirection");
    BOOL (WINAPI *revert)(void *)=(void *)GetProcAddress(kernel,"Wow64RevertWow64FsRedirection");
    if (!get_version || !init_once || !debug || !debug_w || !wow || !machines || !disable || !revert) ExitProcess(18);
    OSVERSIONINFOW version;
    version.dwOSVersionInfoSize=sizeof(version);
    if (!get_version(&version) || version.dwMajorVersion<6 || version.dwPlatformId!=VER_PLATFORM_WIN32_NT)
        ExitProcess(19);
    version.dwOSVersionInfoSize=1;
    if (get_version(&version) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(20);
    INIT_ONCE once={.Ptr=(void *)1};
    BOOL pending=FALSE;
    void *context=NULL;
    init_once(&once);
    if (once.Ptr || !InitOnceBeginInitialize(&once,0,&pending,&context) || !pending ||
        !InitOnceComplete(&once,0,(void *)0x1234) ||
        !InitOnceBeginInitialize(&once,INIT_ONCE_CHECK_ONLY,&pending,&context) || pending ||
        context!=(void *)0x1234) ExitProcess(21);
    USHORT guest=1,native=0;
    BOOL is_wow=TRUE;
    if (!wow(GetCurrentProcess(),&is_wow) || is_wow ||
        !machines(GetCurrentProcess(),&guest,&native) || guest!=IMAGE_FILE_MACHINE_UNKNOWN ||
        native!=IMAGE_FILE_MACHINE_AMD64 || machines((HANDLE)0x123,&guest,&native) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(22);
    void *cookie=(void *)0x123;
    if (disable(&cookie) || GetLastError()!=ERROR_INVALID_FUNCTION || cookie!=(void *)0x123 ||
        revert(cookie) || GetLastError()!=ERROR_INVALID_FUNCTION) ExitProcess(23);
    SetLastError(123);
    debug("Guest AMD64 startup debug output");
    if (GetLastError()!=123) ExitProcess(24);
    /* Verbose application logs can exceed the host's message cap. */
    static WCHAR long_line[32770];
    for (unsigned i=0;i<32769;i++) long_line[i]=0x4141;
    debug((const char *)long_line);
    debug_w(long_line);
    if (GetLastError()!=123) ExitProcess(24);
}

static void check_file_version(void)
{
    HMODULE kernel=LoadLibraryW(L"kernelbase.dll");
    HMODULE version=LoadLibraryW(L"version.dll");
    DWORD (WINAPI *size_ex)(DWORD,LPCWSTR,DWORD *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoSizeExW");
    DWORD (WINAPI *size)(LPCWSTR,DWORD *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoSizeW");
    BOOL (WINAPI *read_ex)(DWORD,LPCWSTR,DWORD,DWORD,void *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoExW");
    BOOL (WINAPI *read)(LPCWSTR,DWORD,DWORD,void *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoW");
    DWORD (WINAPI *size_a)(LPCSTR,DWORD *)=(void *)GetProcAddress(version,"GetFileVersionInfoSizeA");
    BOOL (WINAPI *read_a)(LPCSTR,DWORD,DWORD,void *)=(void *)GetProcAddress(version,"GetFileVersionInfoA");
    DWORD (WINAPI *size_ex_a)(DWORD,LPCSTR,DWORD *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoSizeExA");
    BOOL (WINAPI *read_ex_a)(DWORD,LPCSTR,DWORD,DWORD,void *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoExA");
    BOOL (WINAPI *query)(const void *,LPCWSTR,void **,UINT *)=(void *)GetProcAddress(version,"VerQueryValueW");
    BOOL (WINAPI *by_handle)(DWORD,HANDLE,void **,DWORD *)=(void *)GetProcAddress(kernel,"GetFileVersionInfoByHandle");
    DWORD legacy=123;
    if (!size_ex || !size || !read_ex || !read || !query) ExitProcess(25);
    const DWORD length=size_ex(FILE_VER_GET_LOCALISED,L"family.exe",&legacy);
    if (!length || legacy || size(L"family.exe",NULL)!=length ||
        size(L"padded.exe",NULL)!=length || size(L"truncated.exe",NULL) ||
        GetLastError()!=ERROR_RESOURCE_DATA_NOT_FOUND || size(L"broken.exe",NULL) || GetLastError()!=ERROR_RESOURCE_DATA_NOT_FOUND) ExitProcess(26);
    void *buffer=HeapAlloc(GetProcessHeap(),0,length);
    VS_FIXEDFILEINFO *info=NULL;
    UINT info_size=0;
    if (!size_a || !read_a || !size_ex_a || !read_ex_a || !buffer ||
        size_a("family.exe",NULL)!=length || size_ex_a(FILE_VER_GET_LOCALISED,"family.exe",&legacy)!=length ||
        !read_a("family.exe",0,length,buffer) ||
        !query(buffer,L"\\",(void **)&info,&info_size) || info->dwFileVersionMS!=MAKELONG(11,7) ||
        !read_ex_a(FILE_VER_GET_NEUTRAL,"family.exe",0,length,buffer) ||
        !query(buffer,L"\\",(void **)&info,&info_size) || info->dwFileVersionLS!=MAKELONG(17,13))
        ExitProcess(29);
    if (!buffer || !read(L"padded.exe",0,length,buffer) ||
        !query(buffer,L"\\",(void **)&info,&info_size) || info_size!=sizeof(*info) ||
        info->dwSignature!=VS_FFI_SIGNATURE || info->dwFileVersionMS!=MAKELONG(11,7) ||
        !read(L"family.exe",0,length,buffer) || !read_ex(FILE_VER_GET_NEUTRAL,L"family.exe",0,length,buffer) ||
        !query(buffer,L"\\",(void **)&info,&info_size) || info_size!=sizeof(*info) ||
        info->dwSignature!=VS_FFI_SIGNATURE || info->dwFileVersionMS!=MAKELONG(11,7) ||
        info->dwFileVersionLS!=MAKELONG(17,13) || !HeapFree(GetProcessHeap(),0,buffer)) ExitProcess(27);
    HANDLE file=CreateFileW(L"family.exe",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    DWORD bytes=0;
    if (!by_handle || file==INVALID_HANDLE_VALUE || SetFilePointer(file,17,NULL,FILE_BEGIN)!=17 ||
        !by_handle(FILE_VER_GET_LOCALISED,file,&buffer,&bytes) || bytes!=length ||
        SetFilePointer(file,0,NULL,FILE_CURRENT)!=17 || !CloseHandle(file) ||
        !query(buffer,L"\\",(void **)&info,&info_size) || info_size!=sizeof(*info) ||
        info->dwFileVersionMS!=MAKELONG(11,7) || LocalFree(buffer)) ExitProcess(28);
}

static void check_process_primary_token(void)
{
    HMODULE advapi=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *open_token)(HANDLE,DWORD,HANDLE *)=(void *)GetProcAddress(advapi,"OpenProcessToken");
    BOOL (WINAPI *create)(HANDLE,LPCWSTR,LPWSTR,SECURITY_ATTRIBUTES *,SECURITY_ATTRIBUTES *,
        BOOL,DWORD,void *,LPCWSTR,STARTUPINFOW *,PROCESS_INFORMATION *)=
        (void *)GetProcAddress(advapi,"CreateProcessAsUserW");
    HANDLE query,primary;
    WCHAR command[]=L"@";
    STARTUPINFOW startup={sizeof(startup)};
    PROCESS_INFORMATION child;
    if (!open_token || !create || !open_token(GetCurrentProcess(),TOKEN_QUERY,&query) ||
        !open_token(GetCurrentProcess(),MAXIMUM_ALLOWED,&primary)) ExitProcess(13);
    if (create(query,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(query)) ExitProcess(14);
    if (create(query,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(15);
    if (!create(primary,L"family.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child) ||
        !CloseHandle(primary) || WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0) ExitProcess(16);
    DWORD id=0;
    if (!GetExitCodeProcess(child.hProcess,&id) || !id || id==GetCurrentProcessId() ||
        id!=child.dwProcessId || !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(17);
}

static void check_sid_adapters(void)
{
    HMODULE kernel=LoadLibraryW(L"kernelbase.dll");
    HMODULE sechost=LoadLibraryW(L"sechost.dll");
    BOOL (WINAPI *copy)(DWORD,PSID,PSID)=(void *)GetProcAddress(kernel,"CopySid");
    BOOL (WINAPI *owner)(PSECURITY_DESCRIPTOR,PSID *,BOOL *)=
        (void *)GetProcAddress(kernel,"GetSecurityDescriptorOwner");
    BOOL (WINAPI *format)(PSID,WCHAR **)=(void *)GetProcAddress(sechost,"ConvertSidToStringSidW");
    if (!copy || !owner || !format) ExitProcess(28);
    struct { SECURITY_DESCRIPTOR_RELATIVE descriptor; SID sid; } security={
        {SECURITY_DESCRIPTOR_REVISION,0,SE_SELF_RELATIVE|SE_OWNER_DEFAULTED,sizeof(SECURITY_DESCRIPTOR_RELATIVE),0,0,0},
        {SID_REVISION,1,SECURITY_NT_AUTHORITY,{0xffffffff}},
    };
    SID target={0};
    PSID found=NULL;
    BOOL defaulted=FALSE;
    SetLastError(0);
    if (copy(sizeof(target)-1,&target,&security.sid) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        target.Revision || !copy(sizeof(target),&target,&security.sid) || target.Revision!=SID_REVISION ||
        target.SubAuthority[0]!=0xffffffff) ExitProcess(29);
    if (!owner(&security.descriptor,&found,&defaulted) || found!=&security.sid || !defaulted ||
        !owner(&security.descriptor,&found,NULL)) ExitProcess(30);
    WCHAR *text=NULL;
    if (!format(found,&text) || !text ||
        CompareStringOrdinal(text,-1,L"S-1-5-4294967295",-1,FALSE)!=CSTR_EQUAL ||
        LocalFree(text)) ExitProcess(31);
    target.Revision=0;
    if (format(&target,&text) || GetLastError()!=ERROR_INVALID_SID) ExitProcess(32);
}

static void check_guest_impersonation(void)
{
    HMODULE kernel=LoadLibraryW(L"kernelbase.dll");
    BOOL (WINAPI *open_process)(HANDLE,DWORD,HANDLE *)=(void *)GetProcAddress(kernel,"OpenProcessToken");
    BOOL (WINAPI *open_thread)(HANDLE,DWORD,BOOL,HANDLE *)=(void *)GetProcAddress(kernel,"OpenThreadToken");
    BOOL (WINAPI *query)(HANDLE,TOKEN_INFORMATION_CLASS,void *,DWORD,DWORD *)=
        (void *)GetProcAddress(kernel,"GetTokenInformation");
    BOOL (WINAPI *impersonate)(HANDLE)=(void *)GetProcAddress(kernel,"ImpersonateLoggedOnUser");
    BOOL (WINAPI *self)(SECURITY_IMPERSONATION_LEVEL)=(void *)GetProcAddress(kernel,"ImpersonateSelf");
    BOOL (WINAPI *privilege_check)(HANDLE,PRIVILEGE_SET *,BOOL *)=(void *)GetProcAddress(kernel,"PrivilegeCheck");
    BOOL (WINAPI *revert)(void)=(void *)GetProcAddress(kernel,"RevertToSelf");
    if (!open_process || !open_thread || !query || !impersonate || !self || !privilege_check || !revert)
        ExitProcess(33);
    HANDLE process,thread;
    if (open_thread(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread) || GetLastError()!=ERROR_NO_TOKEN ||
        !open_process(GetCurrentProcess(),TOKEN_QUERY,&process) || impersonate(process) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(process)) ExitProcess(34);
    if (!open_process(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&process) ||
        !impersonate(process) || !CloseHandle(process) ||
        !open_thread(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread)) ExitProcess(35);

    DWORD size;
    TOKEN_TYPE type;
    SECURITY_IMPERSONATION_LEVEL level;
    if (!query(thread,TokenType,&type,sizeof(type),&size) || type!=TokenImpersonation ||
        !query(thread,TokenImpersonationLevel,&level,sizeof(level),&size) || level!=SecurityImpersonation)
        ExitProcess(36);
    TOKEN_PRIVILEGES privileges;
    PRIVILEGE_SET check={1,PRIVILEGE_SET_ALL_NECESSARY,{{{23,0},0}}};
    BOOL enabled=FALSE;
    if (!query(thread,TokenPrivileges,&privileges,sizeof(privileges),&size) ||
        privileges.PrivilegeCount!=1 || privileges.Privileges[0].Luid.LowPart!=23 ||
        !privilege_check(thread,&check,&enabled) || !enabled ||
        !(check.Privilege[0].Attributes&SE_PRIVILEGE_USED_FOR_ACCESS)) ExitProcess(37);
    check.Privilege[0].Luid.LowPart=20;
    check.Privilege[0].Attributes=0;
    if (!privilege_check(thread,&check,&enabled) || enabled || check.Privilege[0].Attributes ||
        !CloseHandle(thread) || !revert() ||
        open_thread(GetCurrentThread(),TOKEN_QUERY,FALSE,&thread) || GetLastError()!=ERROR_NO_TOKEN)
        ExitProcess(38);
    if (!self(SecurityIdentification) || !open_thread(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread) ||
        !query(thread,TokenImpersonationLevel,&level,sizeof(level),&size) || level!=SecurityIdentification ||
        impersonate(thread) || GetLastError()!=ERROR_BAD_IMPERSONATION_LEVEL ||
        !CloseHandle(thread) || !revert() || self(SecurityDelegation) ||
        GetLastError()!=ERROR_BAD_IMPERSONATION_LEVEL) ExitProcess(39);
}

static void check_ansi_process_launch(void)
{
    STARTUPINFOA startup={sizeof(startup)};
    PROCESS_INFORMATION child;
    DWORD code;
    char command[]="^\"one two\"";
    /* An empty set of inheritable handles is a valid launch. */
    if (!CreateProcessA("family.exe",command,NULL,NULL,TRUE,0,NULL,NULL,&startup,&child) ||
        WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.hProcess,&code) || code!=43 ||
        !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(561);
    if (CreateProcessA("family.exe",command,NULL,NULL,FALSE,EXTENDED_STARTUPINFO_PRESENT,
                       NULL,NULL,&startup,&child) || GetLastError()!=ERROR_NOT_SUPPORTED)
        ExitProcess(562);
    if (!CreateProcessA("family.exe",command,NULL,NULL,FALSE,CREATE_SUSPENDED,NULL,NULL,&startup,&child))
        ExitProcess(563);
    if (WaitForSingleObject(child.hProcess,5)!=WAIT_TIMEOUT || ResumeThread(child.hThread)!=1)
        ExitProcess(565);
    if (WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(566);
    if (code!=43) ExitProcess(code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
}

static void check_heap_snapshot(HANDLE without_heaps)
{
    DWORD pid=GetCurrentProcessId();
    HEAPLIST32 list;
    list.dwSize=sizeof(list);
    if (Heap32ListFirst(without_heaps,&list) || GetLastError()!=ERROR_NO_MORE_FILES)
        ExitProcess(111);

    HANDLE heap=HeapCreate(0,0,0);
    if (!heap) ExitProcess(112);
    BYTE *a=HeapAlloc(heap,0,61), *b=HeapAlloc(heap,0,600*1024);
    if (!a || !b) ExitProcess(112);
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST,pid);
    HANDLE later=HeapCreate(0,0,0);
    if (snap==INVALID_HANDLE_VALUE || !later || !Heap32ListFirst(snap,&list) ||
        list.th32HeapID!=(ULONG_PTR)GetProcessHeap() || list.dwFlags!=HF32_DEFAULT)
        ExitProcess(113);
    BOOL found=FALSE;
    do {
        if (list.dwSize!=sizeof(list) || list.th32ProcessID!=pid ||
            list.th32HeapID==(ULONG_PTR)later) ExitProcess(114);
        if (list.th32HeapID==(ULONG_PTR)heap) found=TRUE;
    } while (Heap32ListNext(snap,&list));
    if (GetLastError()!=ERROR_NO_MORE_FILES || !found || !Heap32ListFirst(snap,&list) ||
        list.th32HeapID!=(ULONG_PTR)GetProcessHeap() || !CloseHandle(snap))
        ExitProcess(115);

    HEAPENTRY32 block;
    block.dwSize=0;
    if (Heap32First(&block,pid,(ULONG_PTR)heap) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER)
        ExitProcess(116);
    block.dwSize=sizeof(block);
    if (!Heap32First(&block,pid,(ULONG_PTR)heap)) ExitProcess(117);
    DWORD seen=0;
    do {
        if (block.dwSize!=sizeof(block) || block.th32ProcessID!=pid ||
            block.th32HeapID!=(ULONG_PTR)heap || block.dwLockCount) ExitProcess(118);
        if (block.dwFlags==LF32_FIXED) {
            if (block.dwAddress==(ULONG_PTR)a && block.dwBlockSize>=61) seen|=1;
            if (block.dwAddress==(ULONG_PTR)b && block.dwBlockSize>=600*1024) seen|=2;
        } else if (block.dwFlags!=LF32_FREE) ExitProcess(119);
    } while (Heap32Next(&block));
    if (GetLastError()!=ERROR_NO_MORE_FILES || seen!=3) ExitProcess(120);
    if (!HeapDestroy(later) || !HeapDestroy(heap) ||
        Heap32First(&block,pid,(ULONG_PTR)heap) || GetLastError()!=ERROR_NO_MORE_FILES) ExitProcess(121);
    snap=CreateToolhelp32Snapshot(TH32CS_SNAPALL,0);
    if (snap==INVALID_HANDLE_VALUE || !Heap32ListFirst(snap,&list)) ExitProcess(122);
    MODULEENTRY32W module;
    module.dwSize=sizeof(module);
    if (!Module32FirstW(snap,&module) || module.th32ProcessID!=pid || !module.hModule ||
        !CloseHandle(snap)) ExitProcess(123);

    /* Exercise the dynamically sized ID list and a stale block cursor. */
    HANDLE many[35];
    for (unsigned i=0;i<35;i++) if (!(many[i]=HeapCreate(0,0,0))) ExitProcess(124);
    snap=CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST,0);
    if (snap==INVALID_HANDLE_VALUE || !Heap32ListFirst(snap,&list)) ExitProcess(125);
    found=FALSE;
    while (Heap32ListNext(snap,&list)) if (list.th32HeapID==(ULONG_PTR)many[34]) found=TRUE;
    if (!found || !CloseHandle(snap)) ExitProcess(126);
    if (!HeapAlloc(many[34],0,48) || !Heap32First(&block,pid,(ULONG_PTR)many[34])) ExitProcess(127);
    block.dwAddress++;
    if (Heap32Next(&block) || GetLastError()!=ERROR_INVALID_DATA) ExitProcess(128);
    for (unsigned i=0;i<35;i++) if (!HeapDestroy(many[i])) ExitProcess(129);
}

static HANDLE process_snapshot(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *snapshot)(DWORD,DWORD)=(void *)GetProcAddress(kernel,"CreateToolhelp32Snapshot");
    LONG (WINAPI *query)(ULONG,void *,ULONG,ULONG *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation");
    ULONG size=0;
    if (!query || !snapshot || query(5,NULL,0,&size)!=(LONG)0xc0000004 || size<512)
        ExitProcess(102);
    HANDLE handle=snapshot(TH32CS_SNAPPROCESS|TH32CS_SNAPTHREAD|TH32CS_SNAPMODULE,0);
    if (!handle || handle==INVALID_HANDLE_VALUE) ExitProcess(103);
    return handle;
}

/* Even after a child has exited, a snapshot taken while suspended must
 * still contain its original parent, process ID and primary thread. */
static void check_snapshot(HANDLE handle,const PROCESS_INFORMATION *child)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *first)(HANDLE,PROCESSENTRY32W *)=(void *)GetProcAddress(kernel,"Process32FirstW");
    BOOL (WINAPI *next)(HANDLE,PROCESSENTRY32W *)=(void *)GetProcAddress(kernel,"Process32NextW");
    BOOL (WINAPI *thread)(HANDLE,THREADENTRY32 *)=(void *)GetProcAddress(kernel,"Thread32First");
    BOOL (WINAPI *more)(HANDLE,THREADENTRY32 *)=(void *)GetProcAddress(kernel,"Thread32Next");
    BOOL (WINAPI *module)(HANDLE,MODULEENTRY32W *)=(void *)GetProcAddress(kernel,"Module32FirstW");
    PROCESSENTRY32W p;
    THREADENTRY32 t;
    MODULEENTRY32W m;
    DWORD pid=GetCurrentProcessId();
    BOOL found=FALSE,tid=FALSE;
    if (!first || !next || !thread || !more || !module) ExitProcess(104);
    p.dwSize=sizeof(p);
    if (!first(handle,&p)) ExitProcess(105);
    do {
        if (p.th32ProcessID==child->dwProcessId && p.th32ParentProcessID==pid &&
            p.cntThreads && (p.szExeFile[0]|32)==L'f' && p.szExeFile[6]==L'.') found=TRUE;
    } while (next(handle,&p));
    if (GetLastError()!=ERROR_NO_MORE_FILES || !found || !first(handle,&p)) ExitProcess(106);
    t.dwSize=sizeof(t);
    if (!thread(handle,&t)) ExitProcess(107);
    do {
        if (t.th32ThreadID==child->dwThreadId && t.th32OwnerProcessID==child->dwProcessId) tid=TRUE;
    } while (more(handle,&t));
    if (!tid) ExitProcess(108);
    m.dwSize=sizeof(m);
    if (!module(handle,&m) || m.th32ProcessID!=pid || !m.hModule || !m.szExePath[0])
        ExitProcess(109);
    check_heap_snapshot(handle);
    if (!CloseHandle(handle)) ExitProcess(110);
}

void start(void)
{
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION child;
    DWORD code;
    if (GetCommandLineW()[0] == L'@') ExitProcess(GetCurrentProcessId());
    if (GetCommandLineW()[0] == L'"') ExitProcess(GetCurrentThreadId());
    if (GetCommandLineW()[0] == L'^') {
        const WCHAR *expected=L"^\"one two\"";
        const WCHAR *command=GetCommandLineW();
        while (*expected && *command==*expected) { ++command; ++expected; }
        if (*command!=*expected) ExitProcess(564);
        ExitProcess(43);
    }
    if (GetCommandLineW()[0] == L'!') {
        if (!GetCurrentProcessId() || !GetCurrentThreadId() ||
            GetCurrentProcessId() == GetCurrentThreadId()) ExitProcess(9);
        _cputs("child running\n");
        ExitProcess(42);
    }
    if (CreateProcessW(L"missing.exe",0,0,0,FALSE,0,0,0,&si,&child) || GetLastError() != ERROR_FILE_NOT_FOUND) ExitProcess(1);
    if (CreateProcessW(L"broken.exe",0,0,0,FALSE,0,0,0,&si,&child) || GetLastError() != ERROR_BAD_EXE_FORMAT) ExitProcess(2);
    if (!CreateProcessW(L"family.exe",L"!",0,0,FALSE,CREATE_SUSPENDED,0,0,&si,&child)) ExitProcess(3);
    if (!GetExitCodeProcess(child.hProcess,&code) || code != STILL_ACTIVE ||
        WaitForSingleObject(child.hProcess,5) != WAIT_TIMEOUT) ExitProcess(4);
    check_process_info(&child,STILL_ACTIVE);
    check_process_names();
    check_process_dep();
    HANDLE snapshot=process_snapshot();
    _cputs("parent resuming\n");
    if (ResumeThread(child.hThread) != 1 || !CloseHandle(child.hThread)) ExitProcess(5);
    if (WaitForSingleObject(child.hProcess,INFINITE) || !GetExitCodeProcess(child.hProcess,&code) || code != 42) ExitProcess(6);
    check_process_info(&child,42);
    check_snapshot(snapshot,&child);
    if (!CloseHandle(child.hProcess) || CloseHandle(child.hProcess) || GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(7);
    if (!CreateProcessW(L"family.exe",L"!",0,0,FALSE,0,0,0,&si,&child)) ExitProcess(8);
    if (WaitForSingleObject(child.hThread,INFINITE) || !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(9);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    PROCESS_INFORMATION other;
    WCHAR command[] = L"\"family.exe\"";
    if (!CreateProcessW(NULL,command,0,0,FALSE,CREATE_SUSPENDED,0,0,&si,&child) ||
        !CreateProcessW(L"family.exe",L"@",0,0,FALSE,0,0,0,&si,&other)) ExitProcess(10);
    DWORD identity;
    if (child.dwProcessId == other.dwProcessId || other.dwProcessId == GetCurrentProcessId() ||
        WaitForSingleObject(other.hThread,INFINITE) ||
        !GetExitCodeProcess(other.hProcess,&identity) || identity != other.dwProcessId) ExitProcess(11);
    CloseHandle(other.hThread);
    CloseHandle(other.hProcess);
    if (ResumeThread(child.hThread) != 1 || WaitForSingleObject(child.hProcess,INFINITE) ||
        !GetExitCodeProcess(child.hProcess,&identity) || identity != child.dwThreadId) ExitProcess(12);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    check_process_primary_token();
    check_sid_adapters();
    check_guest_impersonation();
    check_startup_apis();
    check_file_version();
    check_ansi_process_launch();
    _cputs("parent done\n");
    ExitProcess(code);
}

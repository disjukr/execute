#include <windows.h>
#include <tlhelp32.h>
#include <winver.h>
#include "process-image.h"
#include "volume-search.h"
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
    for (DWORD flags=0;flags<=1;flags++) {
        WCHAR path[MAX_PATH],own[MAX_PATH];
        DWORD chars=MAX_PATH,own_chars=MAX_PATH;
        struct image_record { USHORT bytes,capacity; WCHAR *buffer; WCHAR data[MAX_PATH]; } image;
        if (!QueryFullProcessImageNameW(self,flags,own,&own_chars) ||
            !QueryFullProcessImageNameW(child->hProcess,flags,path,&chars) || chars!=own_chars ||
            query(child->hProcess,flags ? 27 : 43,&image,sizeof(image),&len) ||
            image.bytes!=2*chars || image.capacity!=image.bytes+2 || image.buffer!=image.data ||
            len!=FIELD_OFFSET(struct image_record,data)+image.capacity) ExitProcess(686);
        for (DWORD i=0;i<=chars;i++)
            if (own[i]!=path[i] || path[i]!=image.data[i]) ExitProcess(687);
        check_ansi_image_name(child->hProcess,flags,path);
    }
    if (code==STILL_ACTIVE) {
        HMODULE base=NULL;
        if (!info.peb || !ReadProcessMemory(child->hProcess,(BYTE *)info.peb+16,&base,sizeof(base),NULL) ||
            base!=GetModuleHandleW(NULL)) ExitProcess(611);
        FARPROC entry=GetProcAddress(nt,"NtOpenThread");
        BYTE signature[8];
        if (!entry || !ReadProcessMemory(child->hProcess,(void *)entry,signature,sizeof(signature),NULL))
            ExitProcess(612);
        for (unsigned i=0;i<sizeof(signature);++i) if (signature[i]!=((BYTE *)entry)[i]) ExitProcess(613);
        ULONG_PTR attr[]={48,0,0,0,0,0},client[]={child->dwProcessId,child->dwThreadId};
        HANDLE thread;
        LONG (WINAPI *open_thread)(HANDLE *,DWORD,void *,void *)=(void *)entry;
        if (open_thread(&thread,THREAD_QUERY_LIMITED_INFORMATION,attr,client) ||
            GetThreadId(thread)!=child->dwThreadId || !CloseHandle(thread)) ExitProcess(614);
        client[0]=GetCurrentProcessId();
        if (open_thread(&thread,THREAD_QUERY_LIMITED_INFORMATION,attr,client)!=(LONG)0xc000000b)
            ExitProcess(615);
        DWORD before,after,handles[128],seen=0;
        if (!GetProcessHandleCount(self,&before)) ExitProcess(616);
        HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
        if (!event || !GetProcessHandleCount(self,&after) || after!=before+1 ||
            query(self,58,handles,sizeof(handles),&len) || len!=after*sizeof(DWORD)) ExitProcess(617);
        for (unsigned i=0;i<after;++i) seen+=handles[i]==(DWORD)(ULONG_PTR)event;
        if (seen!=1 || !CloseHandle(event) || !GetProcessHandleCount(self,&after) || after!=before)
            ExitProcess(618);
        PROCESS_POWER_THROTTLING_STATE power={1,1,1};
        if (!SetProcessInformation(child->hProcess,ProcessPowerThrottling,&power,sizeof(power)))
            ExitProcess(622);
        if (!GetProcessInformation(self,ProcessPowerThrottling,&power,sizeof(power)) ||
            power.Version!=1 || power.ControlMask || power.StateMask) ExitProcess(623);
        if (!GetProcessInformation(child->hProcess,ProcessPowerThrottling,&power,sizeof(power)) ||
            power.Version!=1 || power.ControlMask!=1 || power.StateMask!=1) ExitProcess(624);
        HANDLE sem=CreateSemaphoreA(NULL,0,1,"family-event-semaphore");
        HANDLE alias=OpenSemaphoreA(SYNCHRONIZE,FALSE,"family-event-semaphore");
        if (!sem || !alias || WaitForSingleObject(alias,0)!=WAIT_TIMEOUT ||
            !ReleaseSemaphore(sem,1,NULL) || WaitForSingleObject(alias,0)!=WAIT_OBJECT_0 ||
            !CloseHandle(alias) || !CloseHandle(sem)) ExitProcess(625);
    }
    ULONG_PTR wow=1;
    if (query(self,26,&wow,sizeof(wow),&len) || len!=sizeof(wow) || wow) ExitProcess(188);
}

static void check_startup_memory(HANDLE child)
{
    /* Exercise both sides of the 64 KiB transfer boundary. */
    SIZE_T len=65539, copied;
    BYTE *local=VirtualAlloc(NULL,len,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    BYTE *remote=VirtualAllocEx(child,NULL,0x20000,MEM_RESERVE,PAGE_NOACCESS);
    MEMORY_BASIC_INFORMATION info;
    DWORD old;
    HANDLE reader;
    if (!local || !remote || VirtualAllocEx(child,remote,len,MEM_COMMIT,PAGE_READWRITE)!=remote)
        ExitProcess(601);
    if (VirtualQueryEx(child,remote+1,&info,sizeof(info))!=sizeof(info) ||
        info.AllocationBase!=remote || info.State!=MEM_COMMIT || info.Protect!=PAGE_READWRITE ||
        info.RegionSize<len || info.RegionSize>=0x20000) ExitProcess(602);
    for (SIZE_T i=0;i<len;i++) local[i]=(BYTE)(i*3+1);
    if (!WriteProcessMemory(child,remote,local,len,&copied) || copied!=len) ExitProcess(603);
    if (!DuplicateHandle(GetCurrentProcess(),child,GetCurrentProcess(),&reader,PROCESS_VM_READ,FALSE,0))
        ExitProcess(604);
    if (WriteProcessMemory(reader,remote,local,1,&copied) || GetLastError()!=ERROR_ACCESS_DENIED ||
        VirtualProtectEx(reader,remote,len,PAGE_READONLY,&old) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(605);
    if (!VirtualProtectEx(child,remote,len,PAGE_READONLY,&old) || old!=PAGE_READWRITE) ExitProcess(606);
    for (SIZE_T i=0;i<len;i++) local[i]=0;
    if (!ReadProcessMemory(reader,remote,local,len,&copied) || copied!=len) ExitProcess(607);
    for (SIZE_T i=0;i<len;i++) if (local[i]!=(BYTE)(i*3+1)) ExitProcess(608);
    if (!CloseHandle(reader) || !VirtualFreeEx(child,remote,0,MEM_RELEASE) ||
        !VirtualFree(local,0,MEM_RELEASE)) ExitProcess(609);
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
    BOOL (WINAPI *anonymous)(HANDLE)=(void *)GetProcAddress(kernel,"ImpersonateAnonymousToken");
    if (!anonymous || anonymous(NULL) || GetLastError()!=ERROR_INVALID_HANDLE ||
        !anonymous(GetCurrentThread()) || open_thread(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread) ||
        GetLastError()!=ERROR_CANT_OPEN_ANONYMOUS || !revert())
        ExitProcess(3301);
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

/* Exercise ordinary loads, the JIT and atomic updates without an event or
 * pipe between iterations. Each side keeps only its view during the race. */
static void check_shared_counter(const WCHAR *argument)
{
    SECURITY_ATTRIBUTES attrs={sizeof(attrs),NULL,TRUE};
    STARTUPINFOW si={sizeof(si)};
    PROCESS_INFORMATION child;
    HANDLE section;
    WCHAR cmd[10]=L"%";
    if (argument) {
        DWORD value=0;
        for (unsigned i=0;i<8;i++) value=(value<<4)|(argument[i]-L'A');
        section=(HANDLE)(ULONG_PTR)value;
    } else {
        section=CreateFileMappingW(INVALID_HANDLE_VALUE,&attrs,PAGE_READWRITE,0,8192,NULL);
        if (!section) ExitProcess(622);
        for (unsigned i=0;i<8;i++) cmd[i+1]=L'A'+(((ULONG_PTR)section>>(28-4*i))&15);
    }
    volatile LONG *view=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0);
    if (!view) ExitProcess(623);
    if (!argument && !CreateProcessW(L"family.exe",cmd,NULL,NULL,TRUE,0,NULL,NULL,&si,&child))
        ExitProcess(624);
    if (!CloseHandle(section)) ExitProcess(625);
    volatile LONG *pixels=NULL;
    if (argument) {
        HANDLE reader,writer;
        DWORD n;
        if (!CreatePipe(&reader,&writer,NULL,0) || !WriteFile(writer,"X",1,&n,NULL) ||
            n!=1 || !CloseHandle(writer)) ExitProcess(630);
        view[1]=(LONG)(ULONG_PTR)reader;
        /* A compositor surface can exceed 64 MiB. Transfer the complete
         * section and verify the last page after DUPLICATE_CLOSE_SOURCE. */
        section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,64*1024*1024+4096,NULL);
        if (!section || !(pixels=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0))) ExitProcess(633);
        pixels[16*1024*1024+17]=42;
        view[3]=(LONG)(ULONG_PTR)section;
    }
    InterlockedIncrement(view);
    DWORD started=GetTickCount();
    while (view[0]!=2) {
        for (unsigned i=0;i<10000 && view[0]!=2;i++) {}
        if (GetTickCount()-started>5000) ExitProcess(626);
    }
    if (!argument) {
        HANDLE reader;
        DWORD n,flags,count;
        ULONG pid;
        char ch;
        if (!DuplicateHandle(child.hProcess,(HANDLE)(ULONG_PTR)(DWORD)view[1],GetCurrentProcess(),
                             &reader,0,FALSE,DUPLICATE_SAME_ACCESS|DUPLICATE_CLOSE_SOURCE) ||
            !GetNamedPipeInfo(reader,&flags,NULL,NULL,&count) || flags!=PIPE_SERVER_END || count!=1 ||
            !GetNamedPipeServerProcessId(reader,&pid) || pid!=child.dwProcessId ||
            !GetNamedPipeClientProcessId(reader,&pid) || pid!=child.dwProcessId ||
            !ReadFile(reader,&ch,1,&n,NULL) || n!=1 || ch!='X' || !CloseHandle(reader)) ExitProcess(631);
        if (!DuplicateHandle(child.hProcess,(HANDLE)(ULONG_PTR)(DWORD)view[3],GetCurrentProcess(),
                             &section,0,FALSE,DUPLICATE_SAME_ACCESS|DUPLICATE_CLOSE_SOURCE) ||
            !(pixels=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0)) || pixels[16*1024*1024+17]!=42 ||
            !CloseHandle(section)) ExitProcess(634);
        pixels[16*1024*1024+17]=99;
        view[2]=1;
    } else {
        while (!view[2]) {
            for (unsigned i=0;i<10000 && !view[2];i++) {}
            if (GetTickCount()-started>5000) ExitProcess(632);
        }
        DWORD flags;
        if (GetHandleInformation(section,&flags) || GetLastError()!=ERROR_INVALID_HANDLE ||
            pixels[16*1024*1024+17]!=99) ExitProcess(635);
    }
    if (!UnmapViewOfFile((const void *)pixels)) ExitProcess(636);
    for (unsigned i=0;i<100000;i++) InterlockedIncrement(view+1024);
    if (!argument) {
        DWORD code;
        if (WaitForSingleObject(child.hProcess,10000) ||
            !GetExitCodeProcess(child.hProcess,&code) || code!=42 ||
            !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(627);
        if (view[1024]!=200000) ExitProcess(628);
    }
    if (!UnmapViewOfFile((const void *)view)) ExitProcess(629);
    if (argument) ExitProcess(42);
}

/* Reserving stack address space must not require equivalent physical RAM. */
static DWORD WINAPI probe_stack(void *context)
{
    ULONG_PTR bottom,top;
    MEMORY_BASIC_INFORMATION info;
    volatile NT_TIB *tib=(NT_TIB *)NtCurrentTeb();
    GetCurrentThreadStackLimits(&bottom,&top);
    if (top-bottom!=(32ull<<30) || (ULONG_PTR)tib->StackBase!=top) return 700;
    *(ULONG_PTR *)context=bottom;
    if (!VirtualQuery((void *)bottom,&info,sizeof(info)) || info.State!=MEM_RESERVE ||
        (ULONG_PTR)info.AllocationBase!=bottom || info.Type!=MEM_PRIVATE) return 701;
    for (unsigned pages=1;pages<=3;pages++) {
        ULONG_PTR limit=(ULONG_PTR)tib->StackLimit;
        if (!VirtualQuery((void *)(limit-1),&info,sizeof(info)) || info.State!=MEM_COMMIT ||
            info.Protect!=(PAGE_READWRITE|PAGE_GUARD) || (ULONG_PTR)info.AllocationBase!=bottom) return 702;
        ULONG_PTR low=limit-pages*4096;
        *(volatile BYTE *)low=42;
        if ((ULONG_PTR)tib->StackLimit!=low || *(volatile BYTE *)low!=42) return 703;
    }
    return 42;
}

static void check_stack_reservation(void)
{
    ULONG_PTR bottom=0;
    MEMORY_BASIC_INFORMATION info;
    HANDLE thread=CreateThread(NULL,32ull<<30,probe_stack,&bottom,STACK_SIZE_PARAM_IS_A_RESERVATION,NULL);
    DWORD code;
    if (!thread || WaitForSingleObject(thread,INFINITE) || !GetExitCodeThread(thread,&code) ||
        !CloseHandle(thread)) ExitProcess(704);
    if (code!=42) ExitProcess(code);
    if (!VirtualQuery((void *)bottom,&info,sizeof(info)) || info.State!=MEM_FREE) ExitProcess(705);
}

/* Explicit handle lists and Unicode environment blocks have independent
 * lengths. Check data beyond both former transport boundaries in the child. */
static void check_large_startup(const WCHAR *argument)
{
    if (argument) {
        WCHAR marker[2];
        DWORD handle=0;
        for (unsigned i=0;i<8;i++) handle=(handle<<4)|(argument[i]-L'A');
        if (GetEnvironmentVariableW(L"ZTEST",marker,2)!=1 || marker[0]!=L'x') ExitProcess(693);
        if (!SetEvent((HANDLE)(ULONG_PTR)handle)) ExitProcess(694);
        ExitProcess(42);
    }
    static HANDLE handles[1025];
    static WCHAR environment[64*8192+16];
    for (unsigned i=0;i<64;i++) {
        WCHAR *entry=environment+i*8192;
        entry[0]=L'A';
        entry[1]=L'0'+i/10;
        entry[2]=L'0'+i%10;
        entry[3]=L'=';
        for (unsigned j=4;j<8191;j++) entry[j]=L'x';
    }
    for (unsigned i=0;i<7;i++) environment[64*8192+i]=L"ZTEST=x"[i];
    SECURITY_ATTRIBUTES attributes={sizeof(attributes),NULL,TRUE};
    for (unsigned i=0;i<ARRAYSIZE(handles);i++)
        if (!(handles[i]=CreateEventW(&attributes,FALSE,FALSE,NULL))) ExitProcess(695);
    HANDLE last=handles[ARRAYSIZE(handles)-1];
    WCHAR cmd[10]=L"$";
    for (unsigned i=0;i<8;i++) cmd[i+1]=L'A'+(((ULONG_PTR)last>>(28-4*i))&15);
    STARTUPINFOEXW startup={0};
    startup.StartupInfo.cb=sizeof(startup);
    PROCESS_INFORMATION child;
    ULONG_PTR storage[32];
    SIZE_T bytes=sizeof(storage);
    startup.lpAttributeList=(void *)storage;
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&bytes) ||
        !UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   handles,sizeof(handles),NULL,NULL)) ExitProcess(696);
    if (!CreateProcessW(L"family.exe",cmd,NULL,NULL,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_UNICODE_ENVIRONMENT,
                        environment,NULL,&startup.StartupInfo,&child)) ExitProcess(697);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    DWORD code;
    if (WaitForSingleObject(child.hProcess,INFINITE) || !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(698);
    if (code!=42) ExitProcess(code);
    if (WaitForSingleObject(last,0)) ExitProcess(699);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    for (unsigned i=0;i<ARRAYSIZE(handles);i++) CloseHandle(handles[i]);
}

void start(void)
{
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION child;
    DWORD code;
    if (GetCommandLineW()[0] == L'$') check_large_startup(GetCommandLineW()+1);
    if (GetCommandLineW()[0] == L'@') ExitProcess(GetCurrentProcessId());
    if (GetCommandLineW()[0] == L'%') check_shared_counter(GetCommandLineW()+1);
    if (GetCommandLineW()[0] == L'"') ExitProcess(GetCurrentThreadId());
    if (GetCommandLineW()[0] == L'^') {
        const WCHAR *expected=L"^\"one two\"";
        const WCHAR *command=GetCommandLineW();
        while (*expected && *command==*expected) { ++command; ++expected; }
        if (*command!=*expected) ExitProcess(564);
        DWORD flags=3;
        if (!SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy,&flags,sizeof(flags))) ExitProcess(619);
        flags=0;
        if (SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy,&flags,sizeof(flags)) ||
            GetLastError()!=ERROR_ACCESS_DENIED ||
            !GetProcessMitigationPolicy(GetCurrentProcess(),ProcessStrictHandleCheckPolicy,&flags,sizeof(flags)) ||
            flags!=3) ExitProcess(620);
        flags=1;
        DWORD old;
        void *data=VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if (!data || !SetProcessMitigationPolicy(ProcessDynamicCodePolicy,&flags,sizeof(flags)) ||
            VirtualProtect(data,4096,PAGE_EXECUTE_READ,&old) ||
            VirtualProtect((void *)GetModuleHandleW,1,PAGE_READWRITE,&old) ||
            VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE) ||
            !VirtualFree(data,0,MEM_RELEASE)) ExitProcess(621);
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
    check_startup_memory(child.hProcess);
    check_process_names();
    check_volume_search();
    check_process_dep();
    HANDLE snapshot=process_snapshot();
    _cputs("parent resuming\n");
    if (ResumeThread(child.hThread) != 1 || !CloseHandle(child.hThread)) ExitProcess(5);
    if (WaitForSingleObject(child.hProcess,INFINITE) || !GetExitCodeProcess(child.hProcess,&code) || code != 42) ExitProcess(6);
    check_process_info(&child,42);
    check_snapshot(snapshot,&child);
    if (!CloseHandle(child.hProcess) || CloseHandle(child.hProcess) || GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(7);
    if (!CreateProcessW(L"\xd55c\xae00.exe",L"!",0,0,FALSE,0,0,0,&si,&child)) ExitProcess(8);
    if (WaitForSingleObject(child.hThread,INFINITE) || !GetExitCodeProcess(child.hProcess,&code)) ExitProcess(9);
    static const WCHAR expected[]=L"D:\\Programs\\Family\\\xd55c\xae00.exe";
    WCHAR full[MAX_PATH];
    DWORD chars=MAX_PATH;
    if (!QueryFullProcessImageNameW(child.hProcess,0,full,&chars) ||
        chars+1!=ARRAYSIZE(expected)) ExitProcess(688);
    for (DWORD i=0;i<=chars;i++) if (full[i]!=expected[i]) ExitProcess(689);
    check_ansi_image_name(child.hProcess,0,expected);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    PROCESS_INFORMATION other;
    WCHAR command[] = L"\"family.exe\"";
    if (!CreateProcessW(NULL,command,0,0,FALSE,CREATE_SUSPENDED|NORMAL_PRIORITY_CLASS|CREATE_NO_WINDOW,0,0,&si,&child) ||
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
    check_stack_reservation();
    check_large_startup(NULL);
    check_shared_counter(NULL);
    for (int i=0;i<2;i++) {
        DWORD result;
        if (!CreateProcessW(L"child32.exe",NULL,NULL,NULL,FALSE,0,NULL,NULL,&si,&child) ||
            WaitForSingleObject(child.hProcess,INFINITE) || !GetExitCodeProcess(child.hProcess,&result) ||
            result!=42 || !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(692);
    }
    _cputs("parent done\n");
    ExitProcess(code);
}

#include <windows.h>
#include <winsafer.h>

#ifndef EXECUTE_REGISTRY32
static BOOL has_argument(const WCHAR *expected)
{
    const WCHAR *command=GetCommandLineW(), *last=command;
    for (const WCHAR *p=command; *p; ++p) if (*p==L' ') last=p+1;
    while (*last && *last==*expected) { last++; expected++; }
    return !*last && !*expected;
}

static void check_package_registry(void)
{
    HMODULE env=LoadLibraryW(L"userenv.dll"),base=GetModuleHandleW(L"kernelbase.dll");
    HRESULT (WINAPI *derive)(PCWSTR,PSID *)=(void *)GetProcAddress(env,"DeriveAppContainerSidFromAppContainerName");
    HRESULT (WINAPI *add)(PSID,PCWSTR,PCWSTR)=(void *)GetProcAddress(base,"AppContainerRegisterSid");
    HRESULT (WINAPI *remove_sid)(PSID)=(void *)GetProcAddress(base,"AppContainerUnregisterSid");
    HRESULT (WINAPI *lookup)(PSID,PWSTR *)=(void *)GetProcAddress(base,"AppContainerLookupMoniker");
    void (WINAPI *release)(void *)=(void *)GetProcAddress(base,"AppContainerFreeMemory");
    static const WCHAR name[]=L"Execute.Test_1234";
    PSID sid=NULL;
    PWSTR found=NULL;
    if (!derive || !add || !remove_sid || !lookup || !release || derive(name,&sid)!=S_OK) ExitProcess(101);
    if (SUCCEEDED(lookup(sid,&found)) || found || add(sid,name,L"Execute")!=S_OK) ExitProcess(102);
    if (add(sid,L"execute.test_1234",L"Other")!=HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) ExitProcess(103);
    if (lookup(sid,&found)!=S_OK || !found || lstrcmpW(found,name)) ExitProcess(104);
    release(found);
    if (remove_sid(sid)!=S_OK || SUCCEEDED(lookup(sid,&found)) || found) ExitProcess(105);
    if (add(sid,name,L"Again")!=S_OK || remove_sid(sid)!=S_OK || FreeSid(sid)) ExitProcess(106);
}

static void check_animation_style(void)
{
    HMODULE theme=LoadLibraryW(L"uxtheme.dll");
    HANDLE (WINAPI *open)(HWND,LPCWSTR)=(void *)GetProcAddress(theme,"OpenThemeData");
    HANDLE (WINAPI *open_dpi)(HWND,LPCWSTR,UINT)=(void *)GetProcAddress(theme,"OpenThemeDataForDpi");
    int (WINAPI *prefer)(int)=(void *)GetProcAddress(theme,MAKEINTRESOURCEA(135));
    BOOLEAN (WINAPI *dark)(void)=(void *)GetProcAddress(theme,MAKEINTRESOURCEA(132));
    HRESULT (WINAPI *close)(HANDLE)=(void *)GetProcAddress(theme,"CloseThemeData");
    HRESULT (WINAPI *timing)(HANDLE,int,void *,DWORD,DWORD *)=(void *)GetProcAddress(theme,"GetThemeTimingFunction");
    HRESULT (WINAPI *property)(HANDLE,int,int,int,void *,DWORD,DWORD *)=
        (void *)GetProcAddress(theme,"GetThemeAnimationProperty");
    HRESULT (WINAPI *transform)(HANDLE,int,int,DWORD,void *,DWORD,DWORD *)=
        (void *)GetProcAddress(theme,"GetThemeAnimationTransform");
    if (!open || !close || !timing || !property || !transform) ExitProcess(80);
    if (!open_dpi || !prefer || !dark) ExitProcess(141);
    int previous=prefer(2);
    if (!dark() || prefer(3)!=2 || dark() || prefer(previous)!=3) ExitProcess(142);
    HANDLE a=open(NULL,L"Animations"),b=open(NULL,L"ANIMATIONS"),t=open(NULL,L"timingfunction");
    HANDLE zero=open_dpi(NULL,L"Animations",0),scaled=open_dpi(NULL,L"Animations",480);
    HANDLE copy=open_dpi(NULL,L"Animations",480);
    if (!scaled || scaled==a || copy!=scaled || zero!=a || close(zero)!=S_OK || close(scaled)!=S_OK ||
        open_dpi(NULL,L"Animations",481) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(143);
    DWORD bytes=0,data[16]={0};
    if (property(copy,9,3,1,data,4,&bytes)!=S_OK || data[0]!=2 || close(copy)!=S_OK ||
        close(copy)!=E_HANDLE) ExitProcess(144);
    if (!a || a!=b || !t || t==a || close(a)!=S_OK ||
        property(b,9,3,1,NULL,0,&bytes)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || bytes!=4 ||
        property(b,9,3,1,data,4,&bytes)!=S_OK || data[0]!=2 ||
        property(b,9,3,6,data,4,&bytes)!=E_INVALIDARG || bytes ||
        property(b,10,3,1,data,4,&bytes)!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || bytes!=4)
        ExitProcess(81);
    if (transform(b,9,3,0,NULL,0,&bytes)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || bytes!=44 ||
        transform(b,9,3,1,NULL,0,&bytes)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || bytes!=28 ||
        transform(b,9,3,1,data,sizeof(data),&bytes)!=S_OK || data[0]!=2 || data[1]!=19 || data[3]!=116 ||
        transform(b,9,3,2,data,sizeof(data),&bytes)!=E_INVALIDARG ||
        transform(b,11,3,0,data,sizeof(data),&bytes)!=HRESULT_FROM_WIN32(ERROR_INVALID_DATA)) ExitProcess(82);
    if (timing(b,19,data,sizeof(data),&bytes)!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ||
        timing(t,19,data,4,&bytes)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || bytes!=20 ||
        timing(t,19,data,sizeof(data),&bytes)!=S_OK || data[0]!=1 || data[2]!=0x3f000000 ||
        close(b)!=S_OK || close(b)!=E_HANDLE || close(t)!=S_OK || timing(t,19,data,4,&bytes)!=E_HANDLE)
        ExitProcess(83);
}

static void check_policy_level(void)
{
    HMODULE adv=GetModuleHandleW(L"advapi32.dll");
    BOOL (WINAPI *identify)(DWORD,SAFER_CODE_PROPERTIES *,SAFER_LEVEL_HANDLE *,void *)=
        (void *)GetProcAddress(adv,"SaferIdentifyLevel");
    BOOL (WINAPI *info)(SAFER_LEVEL_HANDLE,SAFER_OBJECT_INFO_CLASS,void *,DWORD,DWORD *)=
        (void *)GetProcAddress(adv,"SaferGetLevelInformation");
    BOOL (WINAPI *compute)(SAFER_LEVEL_HANDLE,HANDLE,HANDLE *,DWORD,void *)=
        (void *)GetProcAddress(adv,"SaferComputeTokenFromLevel");
    BOOL (WINAPI *close)(SAFER_LEVEL_HANDLE)=(void *)GetProcAddress(adv,"SaferCloseLevel");
    if (!identify || !info || !compute || !close) ExitProcess(60);
    static SAFER_CODE_PROPERTIES image={.cbSize=sizeof(image),.dwCheckFlags=SAFER_CRITERIA_IMAGEPATH,
                                 .ImagePath=L"C:\\registry.exe"};
    SAFER_LEVEL_HANDLE id=NULL;
    if (has_argument(L"rules")) {
        if (identify(1,&image,&id,NULL) || GetLastError()!=ERROR_NOT_SUPPORTED || id) ExitProcess(61);
        return;
    }
    DWORD level=MAXDWORD,needed=0,reserved=0;
    HANDLE token=NULL;
    if (!identify(1,&image,&id,&reserved) || !id ||
        !info(id,SaferObjectLevelId,&level,sizeof(level),&needed) || needed!=sizeof(level) ||
        level!=SAFER_LEVELID_DISALLOWED || compute(id,NULL,&token,SAFER_TOKEN_NULL_IF_EQUAL,NULL) ||
        GetLastError()!=ERROR_ACCESS_DISABLED_BY_POLICY || token || !close(id)) ExitProcess(62);
    image.cbSize=1;
    if (identify(1,&image,&id,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(63);
}

static void check_ansi_registry(HKEY key)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    LSTATUS (WINAPI *open)(HKEY,LPCSTR,DWORD,REGSAM,PHKEY)=(void *)GetProcAddress(base,"RegOpenKeyExA");
    LSTATUS (WINAPI *query)(HKEY,LPCSTR,DWORD *,DWORD *,BYTE *,DWORD *)=
        (void *)GetProcAddress(base,"RegQueryValueExA");
    LSTATUS (WINAPI *enumerate)(HKEY,DWORD,LPSTR,DWORD *,DWORD *,LPSTR,DWORD *,FILETIME *)=
        (void *)GetProcAddress(base,"RegEnumKeyExA");
    HMODULE advapi=GetModuleHandleW(L"advapi32.dll");
    if (!open || !query || !enumerate || !advapi ||
        GetProcAddress(advapi,"RegOpenKeyExA")!=(FARPROC)open ||
        GetProcAddress(advapi,"RegQueryValueExA")!=(FARPROC)query ||
        GetProcAddress(advapi,"RegEnumKeyExA")!=(FARPROC)enumerate) ExitProcess(29);
    HKEY nested=NULL;
    CHAR name[16]={0},class_name[16]={0};
    DWORD chars=2,class_chars=16;
    FILETIME time;
    if (open(key,"Nested",0,KEY_QUERY_VALUE,&nested) || !nested ||
        enumerate(key,0,name,&chars,NULL,class_name,&class_chars,&time)!=ERROR_MORE_DATA ||
        chars!=2 || name[0] || time.dwLowDateTime!=0x6789abcd) ExitProcess(30);
    chars=16;
    if (enumerate(key,0,name,&chars,NULL,class_name,&class_chars,&time) ||
        chars!=6 || name[0]!='N' || name[5]!='d' || name[6] ||
        class_chars!=9 || class_name[0]!='T' || class_name[9]) ExitProcess(31);
    LSTATUS (WINAPI *info)(HKEY,LPSTR,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,
        DWORD *,DWORD *,FILETIME *)=(void *)GetProcAddress(advapi,"RegQueryInfoKeyA");
    LSTATUS (WINAPI *legacy)(HKEY,LPCWSTR,LPWSTR,LONG *)=(void *)GetProcAddress(advapi,"RegQueryValueW");
    DWORD keys=1,values=0,longest=0;
    class_chars=sizeof(class_name);
    class_name[0]=0;
    if (!info || info(nested,class_name,&class_chars,NULL,&keys,NULL,NULL,&values,&longest,NULL,NULL,&time) ||
        class_chars!=9 || class_name[0]!='T' || class_name[9] || keys || values!=1 || longest!=7 ||
        time.dwLowDateTime!=0x6789abcd) ExitProcess(38);
    WCHAR empty=L'x';
    LONG length=sizeof(empty);
    if (!legacy || legacy(key,L"Nested",&empty,&length) || empty || length!=sizeof(empty)) ExitProcess(39);
    DWORD type=0,size=0;
    LSTATUS (WINAPI *values_at)(HKEY,DWORD,LPSTR,DWORD *,DWORD *,DWORD *,BYTE *,DWORD *)=
        (void *)GetProcAddress(advapi,"RegEnumValueA");
    LSTATUS (WINAPI *write)(HKEY,LPCSTR,DWORD,DWORD,const BYTE *,DWORD)=
        (void *)GetProcAddress(advapi,"RegSetValueExA");
    DWORD number=0;
    chars=sizeof(name);
    size=sizeof(number);
    if (!values_at || !write || values_at(nested,0,name,&chars,NULL,&type,(BYTE *)&number,&size) ||
        chars!=7 || name[0]!='C' || name[7] || type!=REG_DWORD || size!=4 || number!=0x12345678 ||
        write(nested,"Label",0,REG_SZ,(const BYTE *)"new",4)!=ERROR_ACCESS_DENIED ||
        write(nested,"Label",0,REG_SZ,NULL,2)!=ERROR_INVALID_PARAMETER) ExitProcess(40);
    chars=4;
    if (values_at(nested,0,name,&chars,NULL,NULL,NULL,NULL)!=ERROR_MORE_DATA ||
        name[0]!='C' || name[3] || values_at(nested,1,name,&chars,NULL,NULL,NULL,NULL)!=ERROR_NO_MORE_ITEMS)
        ExitProcess(41);
    WCHAR text[]={0x3042,0};
    CHAR expected[8]={0},data[8]={0};
    INT bytes=WideCharToMultiByte(CP_ACP,0,text,2,expected,sizeof(expected),NULL,NULL);
    if (!bytes || query(nested,"Label",NULL,&type,NULL,&size) || type!=REG_SZ || size!=(DWORD)bytes)
        ExitProcess(32);
    size=1;
    if (query(nested,"Label",NULL,&type,(BYTE *)data,&size)!=ERROR_MORE_DATA ||
        size!=(DWORD)bytes || data[0]) ExitProcess(33);
    if (query(nested,"Label",NULL,&type,(BYTE *)data,&size) || size!=(DWORD)bytes) ExitProcess(34);
    for (INT i=0;i<bytes;++i) if (expected[i]!=data[i]) ExitProcess(35);
    DWORD numeric=0;
    size=sizeof(numeric);
    if (query(nested,"Counter",NULL,&type,(BYTE *)&numeric,&size) ||
        numeric!=0x12345678 || type!=REG_DWORD || size!=4 || RegCloseKey(nested)) ExitProcess(36);
}
static void check_registry_resource(HKEY key)
{
    DWORD size=0;
    BYTE security[256];
    WCHAR text[32];
    if (RegGetKeySecurity(key,OWNER_SECURITY_INFORMATION,NULL,&size)!=ERROR_INSUFFICIENT_BUFFER ||
        size>sizeof(security) || size<=sizeof(SECURITY_DESCRIPTOR_RELATIVE) ||
        RegGetKeySecurity(key,OWNER_SECURITY_INFORMATION,security,&size) ||
        !((SECURITY_DESCRIPTOR_RELATIVE *)security)->Owner) ExitProcess(38);
    if (RegSetKeySecurity(key,0,security)!=ERROR_INVALID_PARAMETER ||
        RegSetKeySecurity(key,OWNER_SECURITY_INFORMATION,security)!=ERROR_NOT_SUPPORTED) ExitProcess(39);
    if (RegLoadMUIStringW(key,L"Label",text,sizeof(text),NULL,0,NULL)!=ERROR_INVALID_DATA)
        ExitProcess(40);
    if (RegLoadMUIStringW(key,L"Resource",NULL,0,&size,0,L"C:\\")!=ERROR_MORE_DATA ||
        size!=sizeof(L"Localized")) ExitProcess(41);
    if (RegLoadMUIStringW(key,L"Resource",text,sizeof(text),&size,0,L"C:\\") ||
        size!=sizeof(L"Localized") || text[0]!=L'L' || text[8]!=L'd' || text[9]) ExitProcess(43);
    if (RegLoadMUIStringW(key,L"Resource",text,6,NULL,REG_MUI_STRING_TRUNCATE,L"C:\\") ||
        text[0]!=L'L' || text[1]!=L'o' || text[2]) ExitProcess(44);
}

#endif

static void check_policy_notifications(void)
{
#ifdef EXECUTE_REGISTRY32
    HMODULE base=GetModuleHandleW(L"kernel32.dll");
#else
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
#endif
    BOOL (WINAPI *subscribe)(HANDLE,BOOL)=(void *)GetProcAddress(base,"RegisterGPNotificationInternal");
    BOOL (WINAPI *unsubscribe)(HANDLE)=(void *)GetProcAddress(base,"UnregisterGPNotificationInternal");
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!event || !subscribe || !unsubscribe) ExitProcess(45);
    if (!subscribe(event,FALSE)) ExitProcess(1000+GetLastError());
    HKEY watched;
    HANDLE change=CreateEventW(NULL,FALSE,FALSE,NULL);
    LSTATUS (WINAPI *notify)(HKEY,BOOL,DWORD,HANDLE,BOOL)=
        (void *)GetProcAddress(GetModuleHandleW(L"advapi32.dll"),"RegNotifyChangeKeyValue");
    if (!change || !notify || RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Policies",0,
        KEY_NOTIFY|KEY_WOW64_64KEY,&watched) ||
        notify(watched,TRUE,0,change,TRUE)!=ERROR_INVALID_PARAMETER ||
        notify(watched,TRUE,REG_NOTIFY_CHANGE_NAME,change,TRUE)) ExitProcess(52);
    const char *paths[]={"Software\\Policies\\One","Software\\Policies\\Two","Software\\Policies\\Three"};
    for (int i=0;i<3;++i) {
        HKEY policy=NULL;
        DWORD disposition=0;
        if (i==2 && !unsubscribe(event)) ExitProcess(46);
        if (RegCreateKeyExA(HKEY_CURRENT_USER,paths[i],0,NULL,0,KEY_READ|KEY_WOW64_64KEY,NULL,&policy,&disposition) ||
            !policy || disposition!=REG_CREATED_NEW_KEY || RegCloseKey(policy)) ExitProcess(47);
        if (WaitForSingleObject(change,0)!=(i ? WAIT_TIMEOUT : WAIT_OBJECT_0)) ExitProcess(53+i);
        if (WaitForSingleObject(event,i==2 ? 50 : 3000)!=(i==2 ? WAIT_TIMEOUT : WAIT_OBJECT_0)) ExitProcess(48+i);
    }
    if (RegCloseKey(watched) || !CloseHandle(change)) ExitProcess(56);
    if (unsubscribe(event) || GetLastError()!=ERROR_INVALID_HANDLE || !CloseHandle(event)) ExitProcess(51);
}

#ifndef EXECUTE_REGISTRY32
static void check_locale_sort_cache(void)
{
    for (unsigned i=0;i<64;++i) {
        if (CompareStringEx(LOCALE_NAME_INVARIANT,NORM_IGNORECASE,L"Latin",-1,L"LATIN",-1,NULL,NULL,0)!=CSTR_EQUAL ||
            CompareStringEx(L"en-US",NORM_IGNORECASE,L"Latin",-1,L"LATIN",-1,NULL,NULL,0)!=CSTR_EQUAL)
            ExitProcess(37);
    }
}
#endif

void start(void)
{
#ifdef EXECUTE_REGISTRY32
    struct { HKEY key; DWORD end; } root={NULL,42}, child={NULL,42};
    DWORD type=0,bytes=4,data=0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,"Software\\ExecuteRegistryFixture",0,KEY_READ,&root.key) ||
        !root.key || root.end!=42) ExitProcess(1);
    if (RegOpenKeyExW(root.key,L"Nested",0,KEY_READ,&child.key) ||
        !child.key || child.end!=42) ExitProcess(2);
    if (RegQueryValueExA(child.key,"Counter",NULL,&type,(BYTE *)&data,&bytes) ||
        type!=REG_DWORD || data!=0x12345678 || bytes!=4) ExitProcess(3);
    struct { FILETIME time; DWORD end; } written={{0},42};
    WCHAR name[16];
    DWORD chars=16,children,values,longest;
    if (RegQueryInfoKeyW(child.key,name,&chars,NULL,&children,NULL,NULL,&values,&longest,
                         NULL,NULL,&written.time) || children || values!=1 || longest!=7 ||
        written.time.dwLowDateTime!=0x6789abcd || written.end!=42 ||
        chars!=9 || name[0]!=L'T') ExitProcess(7);
    chars=16;
    if (RegEnumKeyExW(root.key,0,name,&chars,NULL,NULL,NULL,&written.time) ||
        chars!=6 || name[0]!=L'N' || written.end!=42) ExitProcess(8);
    char ansi[16];
    chars=sizeof(ansi);
    data=0;
    if (RegEnumValueA(child.key,0,ansi,&chars,NULL,&type,(BYTE *)&data,&bytes) ||
        chars!=7 || ansi[0]!='C' || type!=REG_DWORD || bytes!=4 || data!=0x12345678)
        ExitProcess(9);
    if (RegDeleteKeyExA(HKEY_LOCAL_MACHINE,"Software\\ExecuteRegistryFixture\\Nested",
                        KEY_WOW64_64KEY,0)!=ERROR_FILE_NOT_FOUND) ExitProcess(10);
    if (RegDeleteKeyW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture")!=ERROR_KEY_HAS_CHILDREN)
        ExitProcess(11);
    if (RegDeleteKeyW(root.key,L"Nested")) ExitProcess(12);
    if (RegQueryValueExW(child.key,L"Counter",NULL,&type,NULL,&bytes)!=ERROR_KEY_DELETED)
        ExitProcess(13);
    if (RegCloseKey(child.key) || RegCloseKey(root.key)) ExitProcess(4);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                      KEY_WOW64_64KEY|KEY_READ,&root.key)!=ERROR_FILE_NOT_FOUND) ExitProcess(5);
    char profile[8];
    if (GetPrivateProfileStringA("main","name","",profile,sizeof(profile),"C:\\fixture.ini")!=4 ||
        profile[0]!='T' || profile[3]!='t' || profile[4]) ExitProcess(6);
    check_policy_notifications();
    ExitProcess(42);
#else
    if (has_argument(L"container")) {
        check_package_registry();
        ExitProcess(42);
    }
    HKEY key = NULL, nested = NULL;
    DWORD type = 0, bytes = 0, data = 0;
    LSTATUS err;
    static const WCHAR unicode[] = {0xfeff, L'A', L'B', L'C', 0};
    INT flags = IS_TEXT_UNICODE_SIGNATURE;
    if (!IsTextUnicode(unicode,sizeof(unicode),&flags) || flags!=IS_TEXT_UNICODE_SIGNATURE)
        ExitProcess(18);

    err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                      KEY_READ | KEY_WOW64_32KEY,&key);
    if (has_argument(L"absent")) {
        if (err!=ERROR_INVALID_HANDLE || key) ExitProcess(19);
        if (RegQueryValueExW(HKEY_LOCAL_MACHINE,L"Counter",0,&type,NULL,&bytes)!=ERROR_INVALID_HANDLE)
            ExitProcess(20);
        if (RegSetValueExW(HKEY_LOCAL_MACHINE,L"Counter",0,REG_DWORD,(const BYTE *)&data,sizeof(data))
            !=ERROR_INVALID_HANDLE) ExitProcess(21);
        if (RegQueryInfoKeyW(HKEY_LOCAL_MACHINE,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL)
            !=ERROR_INVALID_HANDLE) ExitProcess(22);
        ExitProcess(42);
    }
    if(err || !key) ExitProcess(10);
    check_ansi_registry(key);
    if(RegOpenKeyExW(key,L"Nested",0,KEY_QUERY_VALUE,&nested) || !nested) ExitProcess(11);
    if(RegQueryValueExW(nested,L"Counter",0,&type,NULL,&bytes) || type!=REG_DWORD || bytes!=4) ExitProcess(12);
    bytes=2;
    if(RegQueryValueExW(nested,L"Counter",0,&type,(BYTE *)&data,&bytes)!=ERROR_MORE_DATA ||
       bytes!=4 || data!=0) ExitProcess(13);
    if(RegQueryValueExW(nested,L"Counter",0,&type,(BYTE *)&data,&bytes) || data!=0x12345678) ExitProcess(14);
    if(RegQueryValueExW(nested,L"Missing",0,&type,NULL,&bytes)!=ERROR_FILE_NOT_FOUND) ExitProcess(15);
    WCHAR name[16];
    DWORD chars=16;
    bytes=sizeof(data);
    if (RegEnumValueW(nested,0,name,&chars,NULL,&type,(BYTE *)&data,&bytes) ||
        chars!=7 || name[0]!=L'C' || name[7] || type!=REG_DWORD || bytes!=4 || data!=0x12345678)
        ExitProcess(23);
    chars=16;
    if (RegEnumValueW(nested,1,name,&chars,NULL,NULL,NULL,NULL)!=ERROR_NO_MORE_ITEMS)
        ExitProcess(24);
    FILETIME written;
    DWORD keys=1, values=0, longest_value=0, longest_data=0;
    chars=16;
    if (RegQueryInfoKeyW(nested,name,&chars,NULL,&keys,NULL,NULL,&values,&longest_value,
        &longest_data,NULL,&written) || chars!=9 || name[0]!=L'T' || keys || values!=1 ||
        longest_value!=7 || longest_data!=4 || written.dwLowDateTime!=0x6789abcd ||
        written.dwHighDateTime!=0x0012345) ExitProcess(25);
    check_registry_resource(nested);
    check_animation_style();
    if (has_argument(L"delete-value")) {
        LSTATUS (WINAPI *delete_value)(HKEY,LPCWSTR,LPCWSTR)=
            (void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"RegDeleteKeyValueW");
        HKEY writable;
        if (!delete_value || delete_value(nested,NULL,L"Counter")!=ERROR_ACCESS_DENIED ||
            RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                          KEY_SET_VALUE|KEY_WOW64_32KEY,&writable)) ExitProcess(81);
        if (delete_value(writable,L"Nested",L"Counter") ||
            delete_value(writable,L"Nested",L"Counter")!=ERROR_FILE_NOT_FOUND ||
            RegQueryValueExW(nested,L"Counter",NULL,&type,NULL,&bytes)!=ERROR_FILE_NOT_FOUND ||
            RegCloseKey(writable)) ExitProcess(82);
        if (RegCloseKey(nested) || RegCloseKey(key)) ExitProcess(83);
        ExitProcess(42);
    }
    if (RegDeleteKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",
        KEY_WOW64_32KEY,0)!=ERROR_KEY_HAS_CHILDREN) ExitProcess(26);
    if (RegDeleteKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture\\Nested",
        KEY_WOW64_32KEY,0)) ExitProcess(27);
    if (RegQueryValueExW(nested,L"Counter",NULL,&type,NULL,&bytes)!=ERROR_KEY_DELETED) ExitProcess(28);
    if(RegCloseKey(nested) || RegCloseKey(key) || RegCloseKey(nested)!=ERROR_INVALID_HANDLE) ExitProcess(16);
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                     KEY_SET_VALUE,&key)!=ERROR_ACCESS_DENIED) ExitProcess(17);
    HMODULE bcrypt=LoadLibraryW(L"bcrypt.dll");
    LONG (WINAPI *fips)(BOOLEAN *)=(void *)GetProcAddress(bcrypt,"BCryptGetFipsAlgorithmMode");
    BOOLEAN enabled=FALSE;
    if (!fips || fips(&enabled) || !enabled || !FreeLibrary(bcrypt)) ExitProcess(52);
    check_policy_level();
    check_policy_notifications();
    check_locale_sort_cache();
    ExitProcess(42);
#endif
}

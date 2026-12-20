#include <windows.h>
#include "native-environment.h"

static DWORD format64(WCHAR *buf, ...)
{
    va_list args;
    va_start(args,buf);
    DWORD len=FormatMessageW(FORMAT_MESSAGE_FROM_STRING,L"%1!I64u!+%2!u!",0,0,buf,48,&args);
    va_end(args);
    return len;
}

static void messages(void)
{
    WCHAR buf[48];
    if (format64(buf,0x100000002ULL,7)!=12 || lstrcmpW(buf,L"4294967298+7")) ExitProcess(51);
    ULONG_PTR inputs[]={42,(ULONG_PTR)L"wide"};
    struct { WCHAR *text; DWORD end; } result={NULL,42};
    if (FormatMessageW(FORMAT_MESSAGE_FROM_STRING|FORMAT_MESSAGE_ARGUMENT_ARRAY|FORMAT_MESSAGE_ALLOCATE_BUFFER,
                       L"%2 %1!04u!",0,0,(WCHAR *)&result.text,0,(va_list *)inputs)!=9 ||
        result.end!=42 || lstrcmpW(result.text,L"wide 0042") || LocalFree(result.text)) ExitProcess(52);
    char code[32];
    if (FormatMessageA(FORMAT_MESSAGE_FROM_STRING|FORMAT_MESSAGE_ARGUMENT_ARRAY,
                       "err%1!u!",0,0,code,sizeof(code),(va_list *)inputs)!=5 ||
        code[3]!='4' || code[4]!='2' || code[5]) ExitProcess(53);
    if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,NULL,
                        ERROR_FILE_NOT_FOUND,0,buf,48,NULL)) ExitProcess(54);
}

static unsigned wide_count,ansi_count;
static BOOL found_english,found_korean;
static BOOL CALLBACK first_locale(char *id)
{
    if (++ansi_count!=1 || lstrlenA(id)!=8) ExitProcess(71);
    return FALSE;
}
static BOOL CALLBACK check_locale(WCHAR *id)
{
    if (!wide_count++ && !EnumSystemLocalesA(first_locale,LCID_INSTALLED)) ExitProcess(72);
    if (lstrlenW(id)!=8) ExitProcess(73);
    if (!lstrcmpW(id,L"00000409")) found_english=TRUE;
    if (!lstrcmpW(id,L"00000412")) found_korean=TRUE;
    return TRUE;
}
static unsigned nls_count;
static BOOL CALLBACK calendar(WCHAR *name,CALID id)
{
    if (!name || !*name || id!=CAL_GREGORIAN) ExitProcess(75);
    nls_count++;
    return FALSE;
}
static BOOL CALLBACK calendar_ex(WCHAR *name,CALID id,WCHAR *reserved,LPARAM param)
{
    if (param!=-7 || reserved) ExitProcess(76);
    return calendar(name,id);
}
static BOOL CALLBACK time_format(WCHAR *text)
{
    if (!text || !*text) ExitProcess(77);
    nls_count++;
    return FALSE;
}
static BOOL CALLBACK time_format_ex(WCHAR *text,LPARAM param)
{
    if (param!=42) ExitProcess(78);
    return time_format(text);
}
static BOOL CALLBACK locale_ex(WCHAR *name,DWORD flags,LPARAM param)
{
    if (!(flags&LOCALE_SPECIFICDATA) || !name || param!=123) ExitProcess(79);
    if (!*name) return TRUE; /* invariant locale */
    nls_count++;
    return FALSE;
}
static void calendar_formats(void)
{
    DWORD id=0;
    if (!EnumCalendarInfoExW(calendar,0x409,CAL_GREGORIAN,CAL_SCALNAME) ||
        !EnumCalendarInfoExEx(calendar_ex,L"en-US",CAL_GREGORIAN,NULL,CAL_SCALNAME,-7) ||
        !EnumTimeFormatsW(time_format,0x409,0) || !EnumTimeFormatsEx(time_format_ex,L"en-US",TIME_NOSECONDS,42) ||
        !EnumSystemLocalesEx(locale_ex,LOCALE_SPECIFICDATA,123,NULL) || nls_count!=5) ExitProcess(80);
    if (!GetCalendarInfoEx(L"en-US",CAL_GREGORIAN,NULL,CAL_ICALINTVALUE|CAL_RETURN_NUMBER,NULL,0,&id) ||
        id!=CAL_GREGORIAN || EnumCalendarInfoExW(NULL,0x409,1,0) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(81);
}
void start(void)
{
    if (!EnumSystemLocalesW(check_locale,0) || !found_english || !found_korean || ansi_count!=1 ||
        EnumSystemLocalesW(NULL,0) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(74);
    calendar_formats();
    messages();
    WCHAR name[LOCALE_NAME_MAX_LENGTH], mapped[LOCALE_NAME_MAX_LENGTH];
    LCID lcid=GetUserDefaultLCID();
    if (!GetUserDefaultLocaleName(name,ARRAYSIZE(name)) ||
        !IsValidLocaleName(name) || LocaleNameToLCID(name,0)!=lcid ||
        !LCIDToLocaleName(lcid,mapped,ARRAYSIZE(mapped),0) || lstrcmpW(name,mapped) ||
        !ResolveLocaleName(name,mapped,ARRAYSIZE(mapped)) || lstrcmpW(name,mapped) ||
        !GetLocaleInfoEx(name,LOCALE_SNAME,mapped,ARRAYSIZE(mapped)) ||
        lstrcmpW(name,mapped)) ExitProcess(55);
    OSVERSIONINFOA a;
    a.dwOSVersionInfoSize=sizeof(a);
    OSVERSIONINFOW w;
    w.dwOSVersionInfoSize=sizeof(w);
    if (!GetVersionExA(&a) || !GetVersionExW(&w) || !a.dwMajorVersion ||
        a.dwMajorVersion!=w.dwMajorVersion || a.dwBuildNumber!=w.dwBuildNumber ||
        LOBYTE(LOWORD(GetVersion()))!=a.dwMajorVersion) ExitProcess(1);
    static OSVERSIONINFOEXW target;
    target.dwOSVersionInfoSize=sizeof(target);
    target.dwMajorVersion=w.dwMajorVersion;
    ULONGLONG mask=VerSetConditionMask(1ULL<<41,VER_MAJORVERSION,VER_EQUAL);
    if (!(mask&(1ULL<<41)) || !VerifyVersionInfoW(&target,VER_MAJORVERSION,mask)) ExitProcess(40);
    BOOL wow=FALSE;
    USHORT machine=0,native=0;
    if (!IsWow64Process(GetCurrentProcess(),&wow) || !wow ||
        !IsWow64Process2(GetCurrentProcess(),&machine,&native) ||
        machine!=IMAGE_FILE_MACHINE_I386 || native!=IMAGE_FILE_MACHINE_AMD64 ||
        GetProcessId(GetCurrentProcess())!=GetCurrentProcessId()) ExitProcess(41);
    struct { SIZE_T bytes; DWORD end; } copied={0,42};
    DWORD read=0;
    if (!ReadProcessMemory(GetCurrentProcess(),&w.dwMajorVersion,&read,sizeof(read),&copied.bytes) ||
        read!=w.dwMajorVersion || copied.bytes!=sizeof(read) || copied.end!=42) ExitProcess(43);
    struct { SYSTEM_INFO info; DWORD sentinel; } sys;
    sys.sentinel=0xabcdef01;
    GetSystemInfo(&sys.info);
    BOOL (WINAPI *get_boot)(DWORD *)=(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetOsSafeBootMode");
    DWORD boot=0xffffffff;
    if (!get_boot || !get_boot(&boot) || boot) ExitProcess(93);
    if (sys.info.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_INTEL ||
        sys.info.dwPageSize!=4096 || sys.info.dwAllocationGranularity!=65536 ||
        sys.info.lpMaximumApplicationAddress!=(void *)0x7ffeffff ||
        !sys.info.dwNumberOfProcessors || sys.info.dwNumberOfProcessors>32 ||
        sys.sentinel!=0xabcdef01) ExitProcess(2);
    WCHAR architecture[8];
    if (GetEnvironmentVariableW(L"PROCESSOR_ARCHITECTURE",architecture,ARRAYSIZE(architecture))!=3 ||
        lstrcmpW(architecture,L"x86") ||
        GetEnvironmentVariableW(L"PROCESSOR_ARCHITEW6432",architecture,ARRAYSIZE(architecture))!=5 ||
        lstrcmpW(architecture,L"AMD64")) ExitProcess(94);
    MEMORYSTATUSEX mem;
    mem.dwLength=sizeof(mem);
    if (!GlobalMemoryStatusEx(&mem) || !mem.ullTotalPhys) ExitProcess(3);
    struct { MEMORYSTATUS status; DWORD sentinel; } legacy;
    legacy.sentinel=0xdecafbad;
    GlobalMemoryStatus(&legacy.status);
    if (legacy.sentinel!=0xdecafbad || legacy.status.dwLength!=sizeof(MEMORYSTATUS) ||
        legacy.status.dwTotalPhys!=min(mem.ullTotalPhys,MAXLONG) ||
        legacy.status.dwTotalVirtual!=min(mem.ullTotalVirtual,MAXLONG) ||
        legacy.status.dwMemoryLoad>100) ExitProcess(39);
    /* The Windows physical page count at KUSER_SHARED_DATA+0x2e8
     * stays constant when the process grows its linear memory. */
    DWORD pages=*(volatile const DWORD *)0x7ffe02e8;
    if (!pages || (ULONGLONG)pages*sys.info.dwPageSize!=mem.ullTotalPhys) ExitProcess(36);
    const DWORD size=8u<<20;
    volatile BYTE *extra=VirtualAlloc(NULL,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!extra) ExitProcess(37);
    for (DWORD i=0;i<size;i+=sys.info.dwPageSize) extra[i]=1;
    MEMORYSTATUSEX after={.dwLength=sizeof(after)};
    if (!GlobalMemoryStatusEx(&after) || mem.ullTotalPhys!=after.ullTotalPhys ||
        after.ullAvailPhys>=mem.ullAvailPhys || after.ullAvailPhys>after.ullTotalPhys ||
        !VirtualFree((void *)extra,0,MEM_RELEASE)) ExitProcess(38);
    CPINFO cp;
    if (!IsValidCodePage(1252) || IsValidCodePage(99999) || !GetOEMCP() ||
        !GetCPInfo(1252,&cp) || cp.MaxCharSize!=1) ExitProcess(4);
    if (!IsValidLocale(0x409,LCID_SUPPORTED) || !GetThreadLocale() || !GetUserDefaultLCID() ||
        !GetSystemDefaultLCID() || !GetUserDefaultLangID() || !GetSystemDefaultLangID()) ExitProcess(5);
    char text[10];
    WCHAR wide[10];
    WORD type;
    if (GetLocaleInfoA(0x409,LOCALE_SISO639LANGNAME,text,10)!=3 || text[0]!='e' || text[1]!='n' ||
        GetLocaleInfoW(0x409,LOCALE_SISO639LANGNAME,wide,10)!=3 || wide[0]!='e' || wide[1]!='n' ||
        !GetStringTypeW(CT_CTYPE1,L"A",1,&type) || !(type & C1_UPPER)) ExitProcess(6);
    ULONG count=0,units=0;
    WCHAR list[512];
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,NULL,&units) || !count ||
        units<3 || units>512 || !GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,list,&units) ||
        !list[0] || list[units-1] || list[units-2]) ExitProcess(2612);
    units=512;
    if (!GetSystemPreferredUILanguages(MUI_LANGUAGE_ID,&count,list,&units) || !count ||
        units!=count*5+1 || list[units-1] || list[units-2]) ExitProcess(2613);
    units=512;
    if (!SetProcessPreferredUILanguages(MUI_LANGUAGE_NAME,L"en-US\0",&count) || count!=1 ||
        !GetProcessPreferredUILanguages(MUI_LANGUAGE_NAME,&count,list,&units) ||
        count!=1 || lstrcmpW(list,L"en-US") ||
        !SetThreadPreferredUILanguages(MUI_LANGUAGE_NAME,L"ko-KR\0",&count) || count!=1 ||
        GetThreadUILanguage()!=0x0412) ExitProcess(2614);
    units=512;
    if (!GetThreadPreferredUILanguages(MUI_LANGUAGE_NAME|MUI_THREAD_LANGUAGES,&count,list,&units) ||
        count!=1 || lstrcmpW(list,L"ko-KR") || !SetThreadPreferredUILanguages(MUI_LANGUAGE_NAME,NULL,NULL) ||
        GetThreadUILanguage()!=0x0409 || !SetProcessPreferredUILanguages(MUI_LANGUAGE_NAME,NULL,NULL))
        ExitProcess(2615);
    int matched;
    if (FindNLSStringEx(L"en-US",FIND_FROMEND|NORM_IGNORECASE,L"ab AB",-1,L"ab",2,&matched,NULL,NULL,0)!=3 ||
        matched!=2) ExitProcess(2616);
    NLSVERSIONINFOEX nls;
    nls.dwNLSVersionInfoSize=sizeof(nls);
    if (!GetNLSVersionEx(COMPARE_STRING,L"en-US",&nls) || !nls.dwNLSVersion || nls.dwEffectiveId!=0x409 ||
        LCMapStringEx(L"en-US",LCMAP_UPPERCASE,L"abc",-1,NULL,0,NULL,NULL,0)!=4 ||
        LCMapStringEx(L"en-US",LCMAP_UPPERCASE,L"ab!",2,wide,10,NULL,NULL,0)!=2 ||
        wide[0]!='A' || wide[1]!='B' ||
        CompareStringEx(L"en-US",NORM_IGNORECASE,L"ab",-1,L"AB",-1,NULL,NULL,0)!=CSTR_EQUAL ||
        CompareStringEx(L"en-US",0,L"az",1,L"b",1,NULL,NULL,0)!=CSTR_LESS_THAN) ExitProcess(2611);
    if (LCMapStringA(0x409,LCMAP_UPPERCASE,"ab",-1,text,10)!=3 || text[1]!='B' ||
        LCMapStringW(0x409,LCMAP_LOWERCASE,L"ED",-1,wide,10)!=3 || wide[1]!='d' ||
        CompareStringA(0x409,NORM_IGNORECASE,"Ab",-1,"AB",-1)!=CSTR_EQUAL ||
        CompareStringW(0x409,0,L"A",1,L"B",1)!=CSTR_LESS_THAN) ExitProcess(7);
    WORD types[5]={0,0,0,0,0x7654};
    WCHAR scripts[8];
    if (GetStringScripts(0,L"Hello",-1,scripts,8)!=6 || lstrcmpW(scripts,L"Latn;")) ExitProcess(31);
    if (!GetStringTypeA(0x409,CT_CTYPE1,"Ab7",-1,types) || !(types[0]&C1_UPPER) ||
        !(types[1]&C1_LOWER) || !(types[2]&C1_DIGIT) || !(types[3]&C1_CNTRL) ||
        types[4]!=0x7654) ExitProcess(12);
    if (!SetEnvironmentVariableW(L"EXECUTE_TEST",L"one")) ExitProcess(8);
    check_native_environment();
    WCHAR *env=GetEnvironmentStringsW();
    char *ansi=GetEnvironmentStrings();
    if (!env || !ansi || !SetEnvironmentVariableA("EXECUTE_TEST","two")) ExitProcess(9);
    BOOL found=FALSE;
    for (WCHAR *p=env;*p;p+=lstrlenW(p)+1)
        if (!lstrcmpW(p,L"EXECUTE_TEST=one")) found=TRUE;
    if (!found || !FreeEnvironmentStringsW(env)) ExitProcess(10);
    found=FALSE;
    for (char *p=ansi;*p;p+=lstrlenA(p)+1) {
        const char expected[]="EXECUTE_TEST=one";
        unsigned i=0;
        while (expected[i] && p[i]==expected[i]) ++i;
        if (!expected[i] && !p[i]) found=TRUE;
    }
    if (!found || !FreeEnvironmentStringsA(ansi) ||
        GetEnvironmentVariableW(L"EXECUTE_TEST",wide,10)!=3 || wide[0]!='t' ||
        !SetEnvironmentVariableW(L"EXECUTE_TEST",NULL)) ExitProcess(11);
    ExitProcess(42);
}

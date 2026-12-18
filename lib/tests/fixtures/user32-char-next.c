#include <windows.h>

static const WCHAR sample[]={0x0041,0xd83d,0xde00,0xdc00,0x4e2d,0,0x005a};

static int format_wide(WCHAR *out,const WCHAR *format,...)
{
    va_list args;
    va_start(args,format);
    int len=wvsprintfW(out,format,args);
    va_end(args);
    return len;
}

static int format_ansi(char *out,const char *format,...)
{
    va_list args;
    va_start(args,format);
    int len=wvsprintfA(out,format,args);
    va_end(args);
    return len;
}

static void check_format(void)
{
    WCHAR wide[64];
    char ansi[64];
    const WCHAR expected[]=L"한글:00A3/4294967297";
    int len=wsprintfW(wide,L"%s:%04X/%I64u",L"한글",0xa3,0x100000001ULL);
    if (len!=sizeof(expected)/sizeof(*expected)-1) ExitProcess(13);
    for (int i=0;i<=len;++i) if (wide[i]!=expected[i]) ExitProcess(14);
    if (format_wide(wide,L"%S %d","A",-4)!=4 || wide[0]!='A' || wide[2]!='-' ||
        wide[3]!='4' || wide[4]) ExitProcess(15);
    if (wsprintfA(ansi,"%S%%",L"OK")!=3 || ansi[0]!='O' || ansi[1]!='K' ||
        ansi[2]!='%' || ansi[3]) ExitProcess(16);
    if (format_ansi(ansi,"%04u",27)!=4 || ansi[0]!='0' || ansi[1]!='0' ||
        ansi[2]!='2' || ansi[3]!='7' || ansi[4]) ExitProcess(17);
}

void start(void)
{
    if (*GetCommandLineW()=='!')
    {
        CharNextW(NULL); /* The Wine helper really reads its argument. */
        ExitProcess(11);
    }
    SetLastError(911);
    if (CharNextW(sample)!=sample+1 ||
        CharNextW(sample+1)!=sample+2 || /* high surrogate advances to low */
        CharNextW(sample+2)!=sample+3 ||
        CharNextW(sample+3)!=sample+4 || /* isolated low surrogate */
        CharNextW(sample+4)!=sample+5 ||
        CharNextW(sample+5)!=sample+5 || GetLastError()!=911) ExitProcess(12);
    check_format();
    ExitProcess(42);
}

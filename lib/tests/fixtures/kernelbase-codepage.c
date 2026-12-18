#include <windows.h>

void start(void)
{
    const WCHAR *arg=GetCommandLineW();
    UINT page=0;
    for (;*arg>=L'0' && *arg<=L'9';++arg) page=page*10+*arg-L'0';
    WCHAR ch;
    WORD encoded;
    switch (page) {
    case 932: ch=0x3042; encoded=0x82a0; break;
    case 936: ch=0x4e2d; encoded=0xd6d0; break;
    case 949: ch=0xac00; encoded=0xb0a1; break;
    case 950: ch=0x4e2d; encoded=0xa4a4; break;
    default: ExitProcess(1);
    }
    LCID lcid=page==932 ? 0x0411 : page==936 ? 0x0804 : page==949 ? 0x0412 : 0x0404;
    LCID user=*arg==' ' ? 0x0411 : lcid;
    LANGID ui=*arg==' ' ? 0x0409 : lcid;
    if (GetUserDefaultLCID()!=user || GetSystemDefaultLCID()!=lcid ||
        GetSystemDefaultUILanguage()!=ui || GetUserDefaultUILanguage()!=ui ||
        GetThreadLocale()!=user) ExitProcess(5);
    DWORD default_page=0;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER,
                        (WCHAR *)&default_page, 2) || default_page!=(*arg==' ' ? 932 : page)) ExitProcess(6);
    CPINFO info;
    if (GetACP()!=page || GetOEMCP()!=page || !GetCPInfo(CP_OEMCP,&info) ||
        info.MaxCharSize!=2) ExitProcess(2);
    const UINT pages[]={CP_ACP,CP_OEMCP,page};
    for (unsigned i=0;i<ARRAYSIZE(pages);++i) {
        char bytes[2];
        WCHAR decoded=0;
        if (WideCharToMultiByte(pages[i],0,&ch,1,bytes,2,NULL,NULL)!=2 ||
            (BYTE)bytes[0]!=(encoded>>8) || (BYTE)bytes[1]!=(encoded&255)) ExitProcess(3);
        if (MultiByteToWideChar(pages[i],MB_ERR_INVALID_CHARS,bytes,2,&decoded,1)!=1 ||
            decoded!=ch) ExitProcess(4);
    }
    ExitProcess(42);
}

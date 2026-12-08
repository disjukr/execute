#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) BOOL WINAPI OrdinalReadCabinetState(CABINETSTATE *,int);
static void fill(BYTE *p,UINT size)
{
    for (UINT i=0;i<size;++i) p[i]=0xcc;
}
static BOOL untouched(const BYTE *p,UINT size)
{
    for (UINT i=0;i<size;++i) if (p[i]!=0xcc) return FALSE;
    return TRUE;
}

void start(void)
{
    static const BYTE defaults[]={12,0,2,0,0x0a,1,0,0,0x60,0,0,0};
    static const BYTE selected[]={12,0,2,0,0x21,0,0,0,0x20,0,0,0};
    static const BYTE extended[]={16,0,2,0,0x42,0,0,0,0x40,0,0,0,0xa1,0xb2,0xc3,0xd4};
    union { CABINETSTATE state; BYTE bytes[24]; } dest;
    fill(dest.bytes,sizeof(dest.bytes));
    if (OrdinalReadCabinetState(NULL,sizeof(dest.state)) ||
        OrdinalReadCabinetState(&dest.state,-1) ||
        OrdinalReadCabinetState(&dest.state,sizeof(dest.state)-1) ||
        !untouched(dest.bytes,sizeof(dest.bytes))) ExitProcess(1);

    LPCWSTR args=GetCommandLineW();
    while (*args) ++args;
    UINT total=args[-1]==L'1' ? 9 : 1;
    for (UINT i=0;i<total;++i) {
        const BYTE *expected=total==1 || i>=2 ? defaults : i==0 ? selected : extended;
        UINT bytes=expected[0];
        fill(dest.bytes,sizeof(dest.bytes));
        SetLastError(0x12bc);
        BOOL result=(i&1) ? ReadCabinetState(&dest.state,16) :
            OrdinalReadCabinetState(&dest.state,sizeof(dest.state));
        if (!!result!=(expected!=defaults) || GetLastError()!=0x12bc) ExitProcess(10+i);
        for (UINT j=0;j<bytes;++j) if (dest.bytes[j]!=expected[j]) ExitProcess(30+i);
        if (!untouched(dest.bytes+bytes,sizeof(dest.bytes)-bytes)) ExitProcess(50+i);
    }
    ExitProcess(42);
}

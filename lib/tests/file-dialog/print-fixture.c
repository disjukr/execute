#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include "../../wine/print/printer-profile.h"

__declspec(dllimport) DWORD WINAPI ExecuteConfigureDefaultPrinter(uint64_t,const struct print_printer_profile *);
__declspec(dllimport) void WINAPI ExecuteClearDefaultPrinter(void);

static const struct print_printer_profile configured={
    .device_id=0x1234,.name=L"Guest PDF \x6d4b",
    .width_tenth_mm=2100,.length_tenth_mm=2970,
    .left_tenth_mm=123,.top_tenth_mm=95,.right_tenth_mm=71,.bottom_tenth_mm=139,
    .x_dpi=300,.y_dpi=240,
};

static BOOL equal_string(LPCWSTR left,LPCWSTR right)
{
    while (*left && *left==*right) { ++left; ++right; }
    return *left==*right;
}

/* Freestanding fixture's compiler-emitted struct copies. */
void *memcpy(void *out,const void *in,SIZE_T bytes)
{
    volatile BYTE *dst=out;
    const BYTE *src=in;
    for (SIZE_T i=0;i<bytes;i++) dst[i]=src[i];
    return out;
}

static BOOL same_bytes(const void *a,const void *b,SIZE_T size)
{
    const BYTE *left=a,*right=b;
    for (SIZE_T i=0;i<size;i++) if (left[i]!=right[i]) return FALSE;
    return TRUE;
}

static BOOL owned_metadata(HGLOBAL mode,HGLOBAL names)
{
    if (!mode || !names || mode==names || GlobalSize(mode)<sizeof(DEVMODEW) ||
        GlobalSize(names)<sizeof(DEVNAMES)+3*sizeof(WCHAR)) return FALSE;
    DEVMODEW *dm=GlobalLock(mode);
    DEVNAMES *dn=GlobalLock(names);
    if (!dm || !dn) return FALSE;
    const WCHAR *words=(const WCHAR *)dn;
    const SIZE_T cap=GlobalSize(names)/sizeof(WCHAR);
    if (dm==(void *)mode || dn==(void *)names || !equal_string(dm->dmDeviceName,configured.name) ||
        dm->dmSize!=sizeof(*dm) || dm->dmDriverExtra || dm->dmOrientation!=DMORIENT_PORTRAIT ||
        dm->dmFields!=(DM_ORIENTATION|DM_PAPERWIDTH|DM_PAPERLENGTH|DM_PRINTQUALITY|DM_YRESOLUTION) ||
        dm->dmPaperWidth!=2100 || dm->dmPaperLength!=2970 || dm->dmPrintQuality!=300 || dm->dmYResolution!=240 ||
        dn->wDefault!=DN_DEFAULTPRN || dn->wDriverOffset<sizeof(*dn)/sizeof(*words) ||
        dn->wDeviceOffset<=dn->wDriverOffset || dn->wOutputOffset<=dn->wDeviceOffset || dn->wOutputOffset>=cap ||
        !equal_string(words+dn->wDriverOffset,L"Execute raster PDF") ||
        !equal_string(words+dn->wDeviceOffset,configured.name) || words[dn->wOutputOffset]) return FALSE;
    GlobalUnlock(names);
    GlobalUnlock(mode);
    return TRUE;
}

void start(void)
{
    WCHAR title[16]={0};
    if (GetFileTitleW(L"C:/Docs/\x6d4b.txt",title,ARRAYSIZE(title)) || !equal_string(title,L"\x6d4b.txt"))
        ExitProcess(1);
    if (CommDlgExtendedError()) ExitProcess(2);
    const HWND owner=GetDesktopWindow();
    if (!owner || !IsWindow(owner)) ExitProcess(3);
    if (PageSetupDlgW(NULL) || CommDlgExtendedError()!=CDERR_INITIALIZATION ||
        PrintDlgExW(NULL)!=E_INVALIDARG) ExitProcess(4);
    PAGESETUPDLGW bad_page={.lStructSize=1};
    PRINTDLGEXW bad_print={.lStructSize=1};
    if (PageSetupDlgW(&bad_page) || CommDlgExtendedError()!=CDERR_STRUCTSIZE || PrintDlgExW(&bad_print)!=E_INVALIDARG)
        ExitProcess(5);

    PAGESETUPDLGW page={.lStructSize=sizeof(page),.Flags=PSD_RETURNDEFAULT|PSD_NOWARNING,
        .ptPaperSize={7,8},.rtMargin={11,12,13,14},.rtMinMargin={17,18,19,20}};
    PRINTDLGEXW print={.lStructSize=sizeof(print),.hwndOwner=owner,
        .Flags=PD_RETURNDEFAULT|PD_NOPAGENUMS,.nStartPage=START_PAGE_GENERAL,
        .hDC=(HDC)(UINT_PTR)77,.dwResultAction=0x2468};
    PAGESETUPDLGW old_page=page;
    PRINTDLGEXW old_print=print;
    if (PageSetupDlgW(&page) || CommDlgExtendedError()!=PDERR_NODEFAULTPRN ||
        !same_bytes(&page,&old_page,sizeof(page)) ||
        PrintDlgExW(&print)!=E_FAIL || CommDlgExtendedError()!=PDERR_NODEFAULTPRN ||
        !same_bytes(&print,&old_print,sizeof(print))) ExitProcess(6);
    page.Flags=PSD_NOWARNING;
    print.Flags=PD_NOPAGENUMS;
    if (PageSetupDlgW(&page) || CommDlgExtendedError()!=PDERR_NODEFAULTPRN ||
        PrintDlgExW(&print)!=E_FAIL || CommDlgExtendedError()!=PDERR_NODEFAULTPRN)
        ExitProcess(7);

    print=old_print; print.hwndOwner=(HWND)(UINT_PTR)1;
    if (PrintDlgExW(&print)!=E_HANDLE) ExitProcess(8);
    print=old_print; print.Flags=PD_RETURNDEFAULT;
    if (PrintDlgExW(&print)!=E_INVALIDARG) ExitProcess(9);
    print=old_print; print.nStartPage=1;
    if (PrintDlgExW(&print)!=E_INVALIDARG) ExitProcess(10);
    page=old_page; page.Flags|=PSD_ENABLEPAGEPAINTHOOK;
    if (PageSetupDlgW(&page) || CommDlgExtendedError()!=CDERR_NOHOOK) ExitProcess(11);
    page=old_page; page.hDevMode=(HGLOBAL)(UINT_PTR)123;
    print=old_print; print.hDevNames=(HGLOBAL)(UINT_PTR)456;
    if (PageSetupDlgW(&page) || CommDlgExtendedError()!=PDERR_RETDEFFAILURE ||
        page.hDevMode!=(HGLOBAL)(UINT_PTR)123 || page.hDevNames ||
        PrintDlgExW(&print)!=E_INVALIDARG || CommDlgExtendedError()!=PDERR_RETDEFFAILURE ||
        print.hDevMode || print.hDevNames!=(HGLOBAL)(UINT_PTR)456) ExitProcess(12);

    /* An explicitly absent profile still must not create a guest printer. */
    if (ExecuteConfigureDefaultPrinter(1,NULL)) ExitProcess(13);
    page=old_page;
    if (PageSetupDlgW(&page) || CommDlgExtendedError()!=PDERR_NODEFAULTPRN) ExitProcess(14);
    ExecuteClearDefaultPrinter();

    struct print_printer_profile invalid=configured;
    invalid.x_dpi=0;
    if (ExecuteConfigureDefaultPrinter(2,&invalid)!=ERROR_INVALID_DATA ||
        ExecuteConfigureDefaultPrinter(2,&configured)) ExitProcess(15);
    page=old_page; print=old_print;
    if (PageSetupDlgW(&page) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        CommDlgExtendedError()!=CDERR_DIALOGFAILURE || !same_bytes(&page,&old_page,sizeof(page)))
        ExitProcess(16);
    page.Flags=PSD_NOWARNING;
    print.Flags=PD_NOPAGENUMS;
    if (PageSetupDlgW(&page) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        CommDlgExtendedError()!=CDERR_DIALOGFAILURE ||
        PrintDlgExW(&print)!=E_NOTIMPL || CommDlgExtendedError()!=CDERR_DIALOGFAILURE ||
        print.dwResultAction!=old_print.dwResultAction) ExitProcess(17);

    for (unsigned type=0;type<2;type++) {
        print=old_print;
        print.Flags|=type ? PD_RETURNDC : PD_RETURNIC;
        PRINTDLGEXW old=print;
        if (PrintDlgExW(&print)!=E_NOTIMPL || CommDlgExtendedError()!=CDERR_DIALOGFAILURE ||
            !same_bytes(&print,&old,sizeof(print))) ExitProcess(18);
    }
    page=old_page;
    page.Flags|=PSD_INHUNDREDTHSOFMILLIMETERS|PSD_MARGINS;
    if (!PageSetupDlgW(&page) || CommDlgExtendedError() ||
        page.ptPaperSize.x!=21000 || page.ptPaperSize.y!=29700 ||
        page.rtMinMargin.left!=1230 || page.rtMinMargin.top!=950 ||
        page.rtMinMargin.right!=710 || page.rtMinMargin.bottom!=1390 ||
        !same_bytes(&page.rtMargin,&old_page.rtMargin,sizeof(RECT)) ||
        !owned_metadata(page.hDevMode,page.hDevNames)) ExitProcess(19);
    PAGESETUPDLGW imperial=old_page;
    imperial.Flags|=PSD_INTHOUSANDTHSOFINCHES;
    if (!PageSetupDlgW(&imperial) || imperial.ptPaperSize.x!=8268 ||
        imperial.ptPaperSize.y!=11693 || imperial.rtMinMargin.left!=484 ||
        !owned_metadata(imperial.hDevMode,imperial.hDevNames)) ExitProcess(20);
    print=old_print;
    if (PrintDlgExW(&print)!=S_OK || CommDlgExtendedError() ||
        !owned_metadata(print.hDevMode,print.hDevNames) ||
        page.hDevMode==print.hDevMode || page.hDevNames==print.hDevNames ||
        print.hDC!=old_print.hDC || print.dwResultAction!=old_print.dwResultAction)
        ExitProcess(21);
    PRINTDLGEXW held=print;
    held.hDevMode=NULL; held.hDevNames=NULL;
    if (!same_bytes(&held,&old_print,sizeof(held))) ExitProcess(22);
    ExecuteClearDefaultPrinter();
    if (!owned_metadata(page.hDevMode,page.hDevNames) ||
        !owned_metadata(print.hDevMode,print.hDevNames) ||
        GlobalFree(page.hDevMode) || GlobalFree(page.hDevNames) ||
        GlobalFree(print.hDevMode) || GlobalFree(print.hDevNames) ||
        GlobalFree(imperial.hDevMode) || GlobalFree(imperial.hDevNames)) ExitProcess(23);
    print=old_print;
    if (PrintDlgExW(&print)!=E_FAIL || CommDlgExtendedError()!=PDERR_NODEFAULTPRN) ExitProcess(24);
    ExitProcess(42);
}

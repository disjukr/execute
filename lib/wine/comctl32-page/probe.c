#include <windows.h>
#include <commctrl.h>
#include <stddef.h>

struct extended_page {
    PROPSHEETPAGEW page;
    UINT64 opaque_v4;
    UINT64 tail;
};
static struct extended_page input;
static WCHAR template_name[]=L"template";
static WCHAR icon_name[]=L"icon";
static WCHAR title_text[]={0xd55c,0xd83d,0xde00,0};
static WCHAR heading[]=L"heading";
static WCHAR subheading[]=L"subheading";
static const WCHAR replaced_title[]=L"borrowed";
static const UINT64 marker=0x1654aabb7788ee99ull;
static const LPCTSTR foreign_address=MAKEINTRESOURCE(891);
static HPROPSHEETPAGE destroying;
static WCHAR *owned[5];
static UINT addrefs,releases,mode;
static const PROPSHEETPAGEW *descriptor;
static const struct { WORD dummy; } template_storage={0xffff};

#define CHECK(expr,id) do { if (!(expr)) ExitProcess(id); } while (0)
static BOOL equal(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static UINT CALLBACK thunk(HWND hwnd,UINT msg,PROPSHEETPAGEW *desc)
{
    CHECK(!hwnd && desc!=&input.page && desc->dwSize==input.page.dwSize &&
        desc->lParam==(LPARAM)&input,11);
    if (mode==0) {
        CHECK(desc->dwFlags==(PSP_USECALLBACK|PSP_USEICONID|PSP_USETITLE|
            PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE),12);
        CHECK(((const struct extended_page *)desc)->tail==marker &&
            ((const struct extended_page *)desc)->opaque_v4==(marker^0x42),13);
        if (msg==PSPCB_ADDREF) {
            CHECK(desc->pszTemplate!=template_name && equal(desc->pszTemplate,template_name) &&
                desc->pszIcon!=icon_name && equal(desc->pszIcon,icon_name) &&
                desc->pszTitle!=title_text && equal(desc->pszTitle,title_text) &&
                desc->pszHeaderTitle!=heading && equal(desc->pszHeaderTitle,heading) &&
                desc->pszHeaderSubTitle!=subheading && equal(desc->pszHeaderSubTitle,subheading),14);
            owned[0]=(WCHAR *)desc->pszTemplate;
            owned[1]=(WCHAR *)desc->pszIcon;
            owned[2]=(WCHAR *)desc->pszTitle;
            owned[3]=(WCHAR *)desc->pszHeaderTitle;
            owned[4]=(WCHAR *)desc->pszHeaderSubTitle;
            descriptor=desc;
        } else {
            CHECK(descriptor==desc && equal(desc->pszTemplate,L"template") &&
                equal(desc->pszIcon,L"icon") && desc->pszTitle[0]==0xd55c &&
                equal(desc->pszHeaderTitle,L"heading") && equal(desc->pszHeaderSubTitle,L"subheading"),15);
            /* Replacing a callback-visible field does not transfer ownership. */
            desc->pszTitle=replaced_title;
        }
    } else if (mode==1) {
        CHECK(desc->pResource==(LPCDLGTEMPLATE)&template_storage &&
            desc->pszTitle==(const WCHAR *)foreign_address && desc->hIcon==(HICON)(UINT_PTR)0x3821 &&
            desc->dwFlags==(PSP_USECALLBACK|PSP_DLGINDIRECT|PSP_USEHICON|PSP_USETITLE|PSP_HIDEHEADER),16);
    } else if (mode==2) {
        CHECK(desc->pszTemplate==MAKEINTRESOURCEW(20) && desc->pszIcon==MAKEINTRESOURCEW(22) &&
            desc->pszTitle==title_text,17);
        if (msg==PSPCB_ADDREF) CHECK(((BYTE *)desc)[PROPSHEETPAGEW_V1_SIZE]==0x5c,18);
    } else CHECK(FALSE,19);

    if (msg==PSPCB_ADDREF) {
        ++addrefs;
        CHECK(desc->dwSize>PROPSHEETPAGEW_V1_SIZE,20);
        /* This must not deadlock on the registry lock. */
        const PROPSHEETPAGEW nested={.dwSize=PROPSHEETPAGEW_V1_SIZE,.pszTemplate=MAKEINTRESOURCEW(89)};
        HPROPSHEETPAGE page=CreatePropertySheetPageW(&nested);
        CHECK(page && DestroyPropertySheetPage(page),21);
    } else if (msg==PSPCB_RELEASE) {
        ++releases;
        CHECK(destroying && !DestroyPropertySheetPage(destroying),22);
    } else CHECK(FALSE,23);
    return 0; /* Non-CREATE callback return is not a veto. */
}

static void drop(HPROPSHEETPAGE page)
{
    destroying=page;
    CHECK(page && DestroyPropertySheetPage(page) && !DestroyPropertySheetPage(page),24);
    destroying=NULL;
}

void start(void)
{
    const WCHAR *cmd=GetCommandLineW(),*end=cmd;
    while (*end) ++end;
    BOOL fault=end>cmd && end[-1]==L'1';
    PROPSHEETPAGEW bad={.dwSize=PROPSHEETPAGEW_V1_SIZE-1};
    CHECK(!CreatePropertySheetPageW(NULL) && !CreatePropertySheetPageW(&bad) &&
        !DestroyPropertySheetPage(NULL) && !DestroyPropertySheetPage((HPROPSHEETPAGE)&bad),1);
    bad.dwSize=PROPSHEETPAGEW_V1_SIZE;
    bad.dwFlags=PSP_USEHEADERTITLE;
    CHECK(!CreatePropertySheetPageW(&bad),2);
    bad.dwFlags=PSP_USEREFPARENT;
    CHECK(!CreatePropertySheetPageW(&bad),3);
    bad.dwFlags=PSP_PREMATURE;
    CHECK(!CreatePropertySheetPageW(&bad),4);

    input=(struct extended_page){
        .page={.dwSize=sizeof(input),.dwFlags=PSP_USECALLBACK|PSP_USEICONID|PSP_USETITLE|
            PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE,.pszTemplate=template_name,.pszIcon=icon_name,
            .pszTitle=title_text,.lParam=(LPARAM)&input,.pfnCallback=thunk,
            .pszHeaderTitle=heading,.pszHeaderSubTitle=subheading},
        .opaque_v4=marker^0x42,.tail=marker
    };
    HPROPSHEETPAGE first=CreatePropertySheetPageW(&input.page);
    if (fault) CHECK(!first && !addrefs && !releases,5);
    else {
        CHECK(first && addrefs==1 && !releases,6);
        for (UINT i=0;i<ARRAYSIZE(owned);++i) CHECK(HeapValidate(GetProcessHeap(),0,owned[i]),7);
        template_name[0]=icon_name[0]=title_text[0]=heading[0]=subheading[0]=L'X';
        drop(first);
        for (UINT i=0;i<ARRAYSIZE(owned);++i) CHECK(!HeapValidate(GetProcessHeap(),0,owned[i]),8);
        CHECK(releases==1,9);
    }

    mode=1;
    input.page.dwSize=PROPSHEETPAGEW_V1_SIZE;
    input.page.dwFlags=PSP_USECALLBACK|PSP_DLGINDIRECT|PSP_USEHICON|PSP_USETITLE|PSP_HIDEHEADER|
        PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE;
    input.page.pResource=(LPCDLGTEMPLATE)&template_storage;
    input.page.hIcon=(HICON)(UINT_PTR)0x3821;
    input.page.pszTitle=(const WCHAR *)foreign_address;
    input.page.pszHeaderTitle=(const WCHAR *)0xaaaaaaaa; /* Hidden, must not be read. */
    HPROPSHEETPAGE legacy=CreatePropertySheetPageW(&input.page);
    CHECK(legacy && legacy!=first && addrefs==(UINT)!fault &&
        input.page.dwFlags&PSP_USEHEADERTITLE,10);
    drop(legacy);

    mode=2;
    input.page.dwSize=PROPSHEETPAGEW_V1_SIZE+1;
    input.page.dwFlags=PSP_USECALLBACK|PSP_USEICONID;
    input.page.pszTemplate=MAKEINTRESOURCEW(20);
    input.page.pszIcon=MAKEINTRESOURCEW(22);
    input.page.pszTitle=title_text; /* No USETITLE: callback sees the borrowed pointer. */
    ((BYTE *)&input.page)[PROPSHEETPAGEW_V1_SIZE]=0x5c;
    HPROPSHEETPAGE odd=CreatePropertySheetPageW(&input.page);
    CHECK(odd && odd!=legacy && odd!=first && addrefs==(UINT)(fault?1:2),25);
    drop(odd);
    CHECK(releases==(UINT)(fault?2:3),26);

    input.page.dwFlags=PSP_USECALLBACK;
    input.page.pfnCallback=NULL;
    HPROPSHEETPAGE absent=CreatePropertySheetPageW(&input.page);
    CHECK(absent && DestroyPropertySheetPage(absent) && releases==(UINT)(fault?2:3),27);
    ExitProcess(42);
}

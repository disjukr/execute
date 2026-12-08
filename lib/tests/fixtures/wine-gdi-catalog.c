/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Neither PE contains the two authorized provider faces or a readiness
 * function. The peer holds normal selected HFONT/DC pairs from DllMain. */
#include <windows.h>

#ifdef EXECUTE_CATALOG_PEER
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);
#include "authored-metrics-font.inc"

static HDC dcs[2];
static HFONT fonts[2];
static HGDIOBJ previous[2];
static HANDLE public_resource;
static unsigned attach_result;
static const WCHAR families[2][LF_FACESIZE]={L"Execute Catalog One",L"Execute Catalog Two"};
static WCHAR public_family[]=L"테스트 Sans";

static HFONT request_face(const WCHAR *family)
{
    LOGFONTW request={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET};
    for (unsigned i=0;family[i];++i) request.lfFaceName[i]=family[i];
    return CreateFontIndirectW(&request);
}

static BOOL read_face(HDC dc,const WCHAR *family)
{
    TEXTMETRICW metrics;
    WCHAR actual[LF_FACESIZE]={0};
    int count=GetTextFaceW(dc,LF_FACESIZE,actual);
    if (count<=0 || count>LF_FACESIZE || !GetTextMetricsW(dc,&metrics) || metrics.tmAscent!=29) return FALSE;
    for (int i=0;i<count;++i) if (actual[i]!=family[i]) return FALSE;
    return !actual[count-1];
}

static int open_both(BOOL retain)
{
    unsigned visible=0;
    for (unsigned i=0;i<2;++i) {
        HDC dc=CreateCompatibleDC(NULL);
        HFONT font=request_face(families[i]);
        if (!dc || !font) return -1;
        HGDIOBJ stock=SelectObject(dc,font);
        if (stock) {
            if (!read_face(dc,families[i])) return -1;
            visible|=1u<<i;
        } else if (GetTextFaceW(dc,0,NULL)) return -1;
        if (retain) {
            dcs[i]=dc;
            fonts[i]=font;
            previous[i]=stock;
        } else if ((stock && SelectObject(dc,stock)!=font) || !NtGdiDeleteObjectApp(font) || !DeleteDC(dc)) return -1;
    }
    return visible;
}

static BOOL see_public(BOOL expect_present)
{
    HDC dc=CreateCompatibleDC(NULL);
    HFONT font=request_face(public_family);
    if (!dc || !font) return FALSE;
    HGDIOBJ stock=SelectObject(dc,font);
    return (expect_present ? stock && read_face(dc,public_family) && SelectObject(dc,stock)==font
                           : !stock && !GetTextFaceW(dc,0,NULL)) &&
           NtGdiDeleteObjectApp(font) && DeleteDC(dc);
}

__declspec(dllexport) unsigned WINAPI ExerciseCatalog(void)
{
    if (attach_result!=0 && attach_result!=3) return 20;
    const int now=open_both(FALSE);
    for (unsigned i=0;i<2;++i) {
        if (previous[i] && (!read_face(dcs[i],families[i]) ||
            SelectObject(dcs[i],previous[i])!=fonts[i])) return 21;
        if (!NtGdiDeleteObjectApp(fonts[i]) || !DeleteDC(dcs[i])) return 22;
        fonts[i]=NULL;
        dcs[i]=NULL;
    }
    if (!see_public(TRUE) || !RemoveFontMemResourceEx(public_resource) ||
        RemoveFontMemResourceEx(public_resource) || !see_public(FALSE)) return 23;
    public_resource=NULL;
    if (open_both(FALSE)!=now) return 24;
    if (!attach_result && !now) return 43;
    if (attach_result==3 && now==3) return 42;
    if (attach_result==3 && !now) return 44;
    return 25;
}

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,void *unused)
{
    (void)instance; (void)unused;
    if (reason==DLL_PROCESS_ATTACH) {
        /* Ordinary public registration must not certify a missing, failed,
         * pending, or committed host generation, and is not retired with it. */
        DWORD count=0;
        public_resource=AddFontMemResourceEx(authored_font,sizeof(authored_font),NULL,&count);
        if (!public_resource || count!=1 || !see_public(TRUE)) return FALSE;
        attach_result=open_both(TRUE);
        if (attach_result!=0 && attach_result!=3) return FALSE;
    } else if (reason==DLL_PROCESS_DETACH) {
        if (public_resource) RemoveFontMemResourceEx(public_resource);
    }
    return TRUE;
}
#else
__declspec(dllimport) unsigned WINAPI ExerciseCatalog(void);
unsigned start(void) { return ExerciseCatalog(); }
#endif

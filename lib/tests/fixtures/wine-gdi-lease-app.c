/* SPDX-License-Identifier: GPL-2.0-or-later */
/* This app does not contain the authored TTF, does not open its lease,
 * and never imports a font registration API. */
#include <windows.h>
#include "wine-gdi-lease.h"

__declspec(dllimport) BOOL WINAPI ReadFontFixtureLease(struct fixture_lease *);
__declspec(dllimport) BOOL WINAPI DropFontFixtureLease(void);
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);
static BYTE bytes[LEASE_MAX];

#define EXPECT(test, code) do { if (!(test)) return code; } while (0)

static BOOL marker(const WCHAR *path)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    return file!=INVALID_HANDLE_VALUE && CloseHandle(file);
}

unsigned start(void)
{
    EXPECT(marker(LEASE_STARTED),1);
    HDC dc=CreateCompatibleDC(NULL);
    LOGFONTW request={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET,.lfQuality=NONANTIALIASED_QUALITY,
                      .lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&request);
    struct fixture_lease lease={0};
    EXPECT(dc && font,2);
    if (!ReadFontFixtureLease(&lease)) {
        /* No fallback, no fabricated ready marker and no registration in app entry. */
        EXPECT(!lease.sid && !SelectObject(dc,font) && !GetTextFaceW(dc,0,NULL) &&
               !DropFontFixtureLease() && NtGdiDeleteObjectApp(font) && DeleteDC(dc),3);
        return 43;
    }
    EXPECT(lease.sid && lease.pid==GetCurrentProcessId() && lease.tid==GetCurrentThreadId(),4);
    HGDIOBJ stock_font=SelectObject(dc,font);
    WCHAR name[LF_FACESIZE];
    const WCHAR expected[]=L"테스트 Sans";
    TEXTMETRICW text;
    EXPECT(stock_font && GetTextMetricsW(dc,&text) && text.tmAscent==29 &&
           GetTextFaceW(dc,LF_FACESIZE,name)==sizeof(expected)/sizeof(WCHAR) &&
           lease.size<sizeof(bytes) && GetFontData(dc,0,0,bytes,sizeof(bytes))==lease.size &&
           fixture_digest(bytes,lease.size)==lease.digest,5);
    for (unsigned i=0;i<sizeof(expected)/sizeof(WCHAR);++i) EXPECT(name[i]==expected[i],6);
    EXPECT(DropFontFixtureLease() && !DropFontFixtureLease() &&
           GetFontData(dc,0,0,bytes,sizeof(bytes))==lease.size &&
           fixture_digest(bytes,lease.size)==lease.digest,7);

    const INT width=64,height=48;
    const DWORD bg=0x5adce6f0, ink=0x5a000000;
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
        .biHeight=-height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *buffer=NULL;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&buffer,NULL,0);
    HGDIOBJ stock=dib ? SelectObject(dc,dib) : NULL;
    EXPECT(stock && buffer && SetBkMode(dc,TRANSPARENT)==OPAQUE,8);
    DWORD *pixels=buffer;
    for (INT i=0;i<width*height;++i) pixels[i]=bg;
    EXPECT(TextOutW(dc,4,5,L"A한",2),9);
    unsigned latin=0,korean=0;
    for (INT y=0;y<height;++y) for (INT x=0;x<width;++x) {
        const DWORD sample=pixels[y*width+x];
        if (x==0 || y==0 || x==width-1 || y==height-1) EXPECT(sample==bg,10);
        if (sample!=bg) {
            EXPECT(sample==ink,11);
            if (x<21) ++latin;
            else ++korean;
        }
    }
    EXPECT(latin>20 && korean>20 && pixels[(5+text.tmAscent-11)*width+13]==bg,12);
    EXPECT(SelectObject(dc,stock)==dib && NtGdiDeleteObjectApp(dib) &&
           SelectObject(dc,stock_font)==font && NtGdiDeleteObjectApp(font),13);
    HFONT retry=CreateFontIndirectW(&request);
    EXPECT(retry && !SelectObject(dc,retry) && NtGdiDeleteObjectApp(retry) && DeleteDC(dc),14);
    EXPECT(marker(LEASE_PROOF),15);
    return 42;
}

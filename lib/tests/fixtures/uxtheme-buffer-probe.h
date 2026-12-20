#include <uxtheme.h>

static void check_buffered_paint(HMODULE theme,HWND window)
{
    HRESULT (WINAPI *transition)(HTHEME,int,int,int,int,DWORD *)=
        (void *)GetProcAddress(theme,"GetThemeTransitionDuration");
    HRESULT (WINAPI *content)(HTHEME,HDC,int,int,const RECT *,RECT *)=
        (void *)GetProcAddress(theme,"GetThemeBackgroundContentRect");
    HRESULT (WINAPI *draw)(HTHEME,HDC,int,int,LPCWSTR,int,DWORD,DWORD,const RECT *)=
        (void *)GetProcAddress(theme,"DrawThemeText");
    DWORD duration=100;
    RECT output={1,2,3,4};
    if (!draw || draw(NULL,NULL,0,0,L"Test",4,0,DTT_GRAYED,&output)!=E_HANDLE) ExitProcess(304);
    if (!transition || !content || transition(NULL,0,0,1,0,&duration)!=E_INVALIDARG ||
        transition(NULL,0,1,2,0,&duration)!=E_HANDLE || duration!=100 ||
        content(NULL,NULL,0,0,&output,&output)!=E_HANDLE || output.left!=1 || output.bottom!=4)
        ExitProcess(302);
    HPAINTBUFFER (WINAPI *begin)(HDC,const RECT *,BP_BUFFERFORMAT,BP_PAINTPARAMS *,HDC *) =
        (void *)GetProcAddress(theme,"BeginBufferedPaint");
    HRESULT (WINAPI *end)(HPAINTBUFFER,BOOL)=(void *)GetProcAddress(theme,"EndBufferedPaint");
    HRESULT (WINAPI *bits)(HPAINTBUFFER,RGBQUAD **,int *)=(void *)GetProcAddress(theme,"GetBufferedPaintBits");
    HRESULT (WINAPI *alpha)(HPAINTBUFFER,const RECT *,BYTE)=(void *)GetProcAddress(theme,"BufferedPaintSetAlpha");
    HRESULT (WINAPI *clear)(HPAINTBUFFER,const RECT *)=(void *)GetProcAddress(theme,"BufferedPaintClear");
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HDC (WINAPI *get_dc)(HWND)=(void *)GetProcAddress(user,"GetDC");
    int (WINAPI *release_dc)(HWND,HDC)=(void *)GetProcAddress(user,"ReleaseDC");
    RECT bounds={3,4,9,8},area={1,2,4,5};
    HDC target=get_dc(window),memory;
    if (!target || !begin || !end || !bits || !alpha || !clear) ExitProcess(299);
    for (int i=0;i<2;i++) {
        HPAINTBUFFER buffer=begin(target,&bounds,i ? BPBF_DIB : BPBF_TOPDOWNDIB,NULL,&memory);
        RGBQUAD *pixels;
        int stride,first=i ? 18 : 0;
        if (!buffer || !memory || bits(buffer,&pixels,&stride) || stride!=6 || !pixels ||
            alpha(buffer,NULL,127) || alpha(buffer,&area,255) ||
            pixels[first].rgbReserved!=255 || pixels[first+1].rgbReserved!=127) ExitProcess(300);
        pixels[first].rgbRed=42;
        if (clear(buffer,&area) || pixels[first].rgbReserved || pixels[first].rgbRed ||
            pixels[first+1].rgbReserved!=127 || end(buffer,FALSE)) ExitProcess(301);
    }
    release_dc(window,target);
}

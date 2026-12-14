#include <uxtheme.h>

static void check_buffered_paint(HMODULE theme,HWND window)
{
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

#include <windows.h>

#define CHECK(test,n) do { if (!(test)) ExitProcess(n); } while (0)

/* Shared DIB pixels must remain mapped until the last DC releases the
 * bitmap, even if the section handle has already been closed. */
static void check_section_bitmap(void)
{
    const DWORD offset=65536+12;
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,offset+64,NULL);
    DWORD *view=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=4,
        .biHeight=-4,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels;
    CHECK(section && view && !CreateDIBSection(NULL,&info,DIB_RGB_COLORS,(void **)&pixels,section,1),61);
    HBITMAP bitmap=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,(void **)&pixels,section,offset);
    DIBSECTION data;
    CHECK(bitmap && pixels && GetObjectW(bitmap,sizeof(data),&data)==sizeof(data) &&
          data.dshSection==section && data.dsOffset==offset && data.dsBm.bmBits==pixels,62);
    HDC dc=CreateCompatibleDC(NULL);
    HGDIOBJ old=SelectObject(dc,bitmap);
    CHECK(dc && old && CloseHandle(section),63);
    pixels[0]=0x00123456;
    CHECK(view[offset/4]==0x00123456,64);
    view[offset/4+1]=0x00563412;
    CHECK(GetPixel(dc,1,0)==RGB(0x56,0x34,0x12) && DeleteObject(bitmap),65);
    CHECK(pixels[1]==0x00563412 && SelectObject(dc,old)==bitmap,66);
    MEMORY_BASIC_INFORMATION memory;
    CHECK(VirtualQuery(pixels,&memory,sizeof(memory)) && memory.State==MEM_FREE &&
          view[offset/4]==0x00123456 && UnmapViewOfFile(view) && DeleteDC(dc),67);
}

/* Positive height exercises a bottom-up source. The destination is top-down. */
void start(void)
{
    check_section_bitmap();
    HDC src=CreateCompatibleDC(NULL),dst=CreateCompatibleDC(NULL);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=4,
        .biHeight=4,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *in,*out;
    HBITMAP a=CreateDIBSection(src,&info,DIB_RGB_COLORS,(void **)&in,NULL,0);
    info.bmiHeader.biHeight=-4;
    HBITMAP b=CreateDIBSection(dst,&info,DIB_RGB_COLORS,(void **)&out,NULL,0);
    CHECK(src && dst && a && b && in && out,1);
    HGDIOBJ old_src=SelectObject(src,a),old_dst=SelectObject(dst,b);
    CHECK(old_src && old_dst,2);
    BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    in[12]=0x80800000;
    in[13]=0xff00ff00;
    for (int i=0;i<16;i++) out[i]=0xff0000ff;
    CHECK(AlphaBlend(dst,0,0,4,1,src,0,0,2,1,blend) && out[0]==0xff80007f &&
        out[1]==out[0] && out[2]==in[13] && out[3]==out[2],3);
    blend.SourceConstantAlpha=128;
    CHECK(GdiAlphaBlend(dst,0,1,1,1,src,0,0,1,1,blend) && out[4]==0xff4000bf,4);
    blend.AlphaFormat=0;
    CHECK(AlphaBlend(dst,1,1,1,1,src,1,0,1,1,blend) && out[5]==0xff00807f,5);
    CHECK(!AlphaBlend(dst,0,0,1,1,dst,0,0,1,1,blend) &&
        !AlphaBlend(dst,1,0,1,1,src,3,0,2,1,blend),6);
    blend.BlendFlags=1;
    CHECK(!AlphaBlend(dst,0,0,1,1,src,0,0,1,1,blend) && out[0]==0xff80007f,7);
    CHECK(TransparentBlt(dst,0,2,2,1,src,0,0,2,1,RGB(128,0,0)) &&
        out[8]==0xff0000ff && out[9]==0xff00ff00,8);
    CHECK(GdiTransparentBlt(dst,1,2,2,1,dst,0,2,2,1,RGB(255,255,255)) &&
        out[9]==0xff0000ff && out[10]==0xff00ff00,9);
    TRIVERTEX v[]={{0,0,65535,0,0,65535},{4,4,0,0,65535,65535},{4,0,0,65535,0,65535}};
    GRADIENT_RECT rect[]={{1,0},{0,3}};
    CHECK(!GradientFill(dst,v,3,rect,2,GRADIENT_FILL_RECT_H) && out[0]==0xff80007f,10);
    CHECK(GradientFill(dst,v,3,rect,1,GRADIENT_FILL_RECT_H) &&
        out[0]==0xffff0000 && out[5]==0xffbf003f && out[15]==0xff3f00bf,11);
    HRGN clip=CreateRectRgn(1,0,3,4);
    CHECK(clip && SelectClipRgn(dst,clip)==SIMPLEREGION &&
        GdiGradientFill(dst,v,3,rect,1,GRADIENT_FILL_RECT_V) &&
        out[1]==0xffff0000 && out[10]==0xff7f007f && out[12]==0xffff0000,12);
    SelectClipRgn(dst,NULL);
    GRADIENT_TRIANGLE tri={0,2,1};
    v[1].x=0;
    CHECK(GradientFill(dst,v,3,&tri,1,GRADIENT_FILL_TRIANGLE) &&
        out[5]==0xff7f3f3f && out[15]==0xff3f00bf,13);
    SelectObject(src,old_src);
    SelectObject(dst,old_dst);
    CHECK(DeleteObject(a) && DeleteObject(b) && DeleteObject(clip) && DeleteDC(src) && DeleteDC(dst),14);
    ExitProcess(42);
}

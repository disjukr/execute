#include <windows.h>
#include <winternl.h>

__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) LONG WINAPI NtCreateSection(HANDLE *,ACCESS_MASK,OBJECT_ATTRIBUTES *,
                                                 LARGE_INTEGER *,ULONG,ULONG,HANDLE);
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);
__declspec(dllimport) BOOL WINAPI GdiAlphaBlend(HDC,int,int,int,int,HDC,int,int,int,int,BLENDFUNCTION);

#define CHECK(test, code) do { if (!(test)) return (code); } while (0)
struct dib { HDC dc; HBITMAP bitmap; HGDIOBJ previous; DWORD *bits; int width,height; };

static int open_dib(struct dib *d,int width,int height,HANDLE section)
{
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
        .biHeight=height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *pixels=NULL;
    d->width=width;
    d->height=height;
    d->dc=CreateCompatibleDC(NULL);
    d->bitmap=d->dc ? CreateDIBSection(d->dc,&info,DIB_RGB_COLORS,&pixels,section,0) : NULL;
    d->bits=pixels;
    d->previous=d->bitmap ? SelectObject(d->dc,d->bitmap) : NULL;
    return d->dc && d->bitmap && d->bits && d->previous;
}
static int close_dib(struct dib *d)
{
    return SelectObject(d->dc,d->previous)==d->bitmap &&
        NtGdiDeleteObjectApp(d->bitmap) && DeleteDC(d->dc);
}
static DWORD *pixel(struct dib *d,int x,int y)
{
    return d->bits+x+(d->height<0 ? y : d->height-1-y)*d->width;
}
static int protect(void *p,ULONG rights)
{
    SIZE_T size=4096;
    ULONG old;
    return !NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&p,&size,rights,&old);
}

#ifdef TEST_ALPHA
static const BLENDFUNCTION alpha={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
#define BLEND(d,x,y,w,h,s,sx,sy) GdiAlphaBlend(d,x,y,w,h,s,sx,sy,w,h,alpha)
#endif

/* Both binaries import an ordinary AMD64 gdi32.dll API; no naked syscall,
 * synthetic no-op or patched frontend involved. */
DWORD WINAPI start(void)
{
    struct dib source,target,section,alias,bigsrc,bigdst;
    LARGE_INTEGER maximum={.QuadPart=4096};
    HANDLE mapping=NULL;
    CHECK(open_dib(&source,3,2,NULL) && open_dib(&target,3,-3,NULL),60);
    CHECK(!NtCreateSection(&mapping,SECTION_MAP_READ|SECTION_MAP_WRITE,NULL,
                           &maximum,PAGE_READWRITE,SEC_COMMIT,NULL) &&
          open_dib(&section,3,-3,mapping) && open_dib(&alias,3,-3,mapping),61);
#ifdef TEST_ALPHA
    const DWORD bg=0xffaa5522;
    *pixel(&source,0,0)=0;
    *pixel(&source,1,0)=0x80402010;
    *pixel(&source,2,0)=0xffbbccdd;
    *pixel(&source,0,1)=0x5a353535;
    *pixel(&source,1,1)=0x80010000;
    *pixel(&source,2,1)=0x01010101;
    for (int i=0;i<9;++i) target.bits[i]=section.bits[i]=bg;
    CHECK(BLEND(target.dc,0,0,3,2,source.dc,0,0),62);
    CHECK(*pixel(&target,0,0)==bg && *pixel(&target,1,0)==0xff954a21 &&
          *pixel(&target,2,0)==0xffbbccdd && *pixel(&target,0,1)==0xffa36c4b &&
          *pixel(&target,2,2)==bg && *pixel(&source,0,1)==0x5a353535,63);
    for (int i=0;i<9;++i) target.bits[i]=bg;
    CHECK(BLEND(target.dc,-1,1,3,2,source.dc,0,0) &&
          *pixel(&target,0,1)==0xff954a21 && *pixel(&target,1,1)==0xffbbccdd &&
          *pixel(&target,2,1)==bg,64);
    for (int i=0;i<9;++i) target.bits[i]=bg;
    CHECK(BLEND(target.dc,1,2,3,2,source.dc,0,0) &&
          *pixel(&target,1,2)==bg && *pixel(&target,2,2)==0xff954a21,65);
    for (int i=0;i<9;++i) target.bits[i]=bg;
    CHECK(BLEND(target.dc,5,5,3,2,source.dc,0,0) &&
          !BLEND(target.dc,5,5,3,2,source.dc,-1,0) &&
          !BLEND(target.dc,-1,0,3,2,source.dc,1,0),66);
    *pixel(&source,0,0)=0x00443322; /* Outside destination clip, but in original source. */
    CHECK(!BLEND(target.dc,-1,0,3,2,source.dc,0,0) && target.bits[0]==bg,67);
    *pixel(&source,0,0)=0x5a353535;
    *pixel(&target,2,1)=0x00aa5522;
    const BLENDFUNCTION wrong={AC_SRC_OVER,0,128,AC_SRC_ALPHA};
    CHECK(!BLEND(target.dc,0,0,3,2,source.dc,0,0) && target.bits[0]==bg &&
          *pixel(&target,2,1)==0x00aa5522 &&
          !GdiAlphaBlend(target.dc,0,0,1,1,source.dc,0,0,2,1,alpha) &&
          !GdiAlphaBlend(target.dc,0,0,1,1,source.dc,0,0,1,1,wrong) &&
          !BLEND(source.dc,0,0,2,1,source.dc,0,0) &&
          !BLEND(section.dc,0,0,2,1,source.dc,0,0),68);
#else
    for (int y=0;y<2;++y)
        for (int x=0;x<3;++x) *pixel(&source,x,y)=0x12344050+(y*3+x)*0x01000102;
    for (int i=0;i<9;++i) target.bits[i]=0x88776655;
    CHECK(BitBlt(target.dc,-1,1,3,2,source.dc,0,0,SRCCOPY) &&
          *pixel(&target,0,1)==*pixel(&source,1,0) &&
          *pixel(&target,1,2)==*pixel(&source,2,1) &&
          *pixel(&target,2,1)==0x88776655 && target.bits[0]==0x88776655,62);
    CHECK(BitBlt(target.dc,0,0,3,2,source.dc,-1,0,SRCCOPY) &&
          *pixel(&target,0,0)==0x88776655 && *pixel(&target,1,0)==*pixel(&source,0,0) &&
          *pixel(&target,2,1)==*pixel(&source,1,1),63);
    CHECK(BitBlt(target.dc,2,2,3,2,source.dc,0,0,SRCCOPY) &&
          *pixel(&target,2,2)==*pixel(&source,0,0) &&
          BitBlt(target.dc,5,5,3,2,source.dc,0,0,SRCCOPY) &&
          BitBlt(target.dc,0,0,0,2,source.dc,0,0,SRCCOPY),64);
    CHECK(!BitBlt(target.dc,0,0,-1,2,source.dc,0,0,SRCCOPY) &&
          !BitBlt(target.dc,0,0,2,1,source.dc,0,0,SRCINVERT) &&
          !BitBlt(source.dc,0,0,2,1,source.dc,0,0,SRCCOPY) &&
          !BitBlt(target.dc,0,0,2,1,(HDC)source.bitmap,0,0,SRCCOPY) &&
          target.bits[0]==0x88776655,65);
    CHECK(BitBlt(section.dc,0,0,2,1,source.dc,0,0,SRCCOPY) &&
          *pixel(&alias,1,0)==*pixel(&source,1,0) &&
          !BitBlt(alias.dc,1,0,1,1,section.dc,0,0,SRCCOPY) &&
          *pixel(&alias,1,0)==*pixel(&source,1,0),66);
#endif
    const HDC stale=source.dc;
    CHECK(close_dib(&source) && close_dib(&section) && close_dib(&alias) && !NtClose(mapping),70);
    CHECK(open_dib(&bigsrc,1024,-2,NULL) && open_dib(&bigdst,1024,-2,NULL) &&
          bigsrc.dc!=stale,71);
    for (int i=0;i<2048;++i) bigdst.bits[i]=0xff123456;
    bigsrc.bits[0]=0xffccddaa; bigsrc.bits[1024]=0xffaaddcc;
    bigdst.bits[0]=0xff123456; bigdst.bits[1024]=0xff123456;
#ifdef TEST_ALPHA
#define COPY(d,s) BLEND(d,0,0,1024,2,s,0,0)
#else
#define COPY(d,s) BitBlt(d,0,0,1024,2,s,0,0,SRCCOPY)
#endif
    CHECK(!COPY(bigdst.dc,stale) && !COPY(bigdst.dc,(HDC)bigsrc.bitmap),72);
    CHECK(protect(bigsrc.bits+1024,PAGE_NOACCESS) && !COPY(bigdst.dc,bigsrc.dc) &&
          bigdst.bits[0]==0xff123456 && protect(bigsrc.bits+1024,PAGE_READWRITE),73);
    CHECK(protect(bigdst.bits+1024,PAGE_READONLY) && !COPY(bigdst.dc,bigsrc.dc) &&
          bigdst.bits[0]==0xff123456 && bigdst.bits[1024]==0xff123456 &&
          protect(bigdst.bits+1024,PAGE_READWRITE),74);
    CHECK(COPY(bigdst.dc,bigsrc.dc) && bigdst.bits[0]==0xffccddaa &&
          bigdst.bits[1024]==0xffaaddcc,75);
    CHECK(close_dib(&bigsrc) && close_dib(&bigdst) && close_dib(&target),76);
    return 42;
}

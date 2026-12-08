#include <windows.h>
#include <intrin.h>
#include <winternl.h>
#include <limits.h>
#include <stdint.h>
#include "authored-metrics-font.inc"
#include "authored-outline-font.inc"

__declspec(dllimport) LONG WINAPI NtCreateSection(HANDLE *,ACCESS_MASK,OBJECT_ATTRIBUTES *,
                                                  LARGE_INTEGER *,ULONG,ULONG,HANDLE);
__declspec(dllimport) LONG WINAPI NtMapViewOfSection(HANDLE,HANDLE,void **,ULONG_PTR,SIZE_T,
    LARGE_INTEGER *,SIZE_T *,ULONG,ULONG,ULONG);
__declspec(dllimport) LONG WINAPI NtUnmapViewOfSection(HANDLE,void *);

__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) INT WINAPI NtGdiExtGetObjectW(HGDIOBJ,INT,void *);
__declspec(dllimport) BOOL WINAPI NtGdiGetTextExtentExW(HDC,const void *,INT,INT,INT *,INT *,SIZE *,UINT);
__declspec(dllimport) BOOL WINAPI NtGdiExtTextOutW(HDC,INT,INT,UINT,const RECT *,const WCHAR *,UINT,const INT *,DWORD);
__declspec(dllimport) BOOL WINAPI NtGdiGetAndSetDCDword(HDC,UINT,DWORD,DWORD *);
__declspec(dllimport) HGDIOBJ WINAPI NtGdiGetDCObject(HDC,UINT);
__declspec(dllimport) HGDIOBJ WINAPI NtGdiSelectFont(HDC,HGDIOBJ);
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);
__declspec(dllimport) HGDIOBJ WINAPI NtGdiSelectBitmap(HDC,HGDIOBJ);
__declspec(dllimport) HBITMAP WINAPI NtGdiCreateDIBSection(HDC,HANDLE,DWORD,const BITMAPINFO *,
                                                          UINT,UINT,ULONG,ULONG_PTR,void **);

__declspec(dllimport) INT WINAPI GetDCDpiScaleValue(HDC);
__declspec(dllimport) HBITMAP WINAPI CreateDPIScaledDIBSection(HDC,const BITMAPINFO *,UINT,
                                                              void **,HANDLE,DWORD,DWORD);

#define CHECK(test, code) do { if (!(test)) return (code); } while (0)

#ifdef EXECUTE_PROCESS_WORKER_TEST
__declspec(dllimport) HDC WINAPI NtGdiCreateCompatibleDC(HDC);
__declspec(dllimport) BOOL WINAPI NtGdiGetDCDword(HDC,UINT,DWORD *);
static volatile LONG start_probe;
static DWORD WINAPI denied_thread(void *arg)
{
    HDC owner_dc=arg;
    CHECK(GetObjectType(owner_dc)==OBJ_MEMDC,60); /* Same guest PEB/table, but distinct TID. */
    const LOGFONTW logical={.lfHeight=-20,.lfFaceName=L"테스트 Sans"};
    CHECK(!CreateFontIndirectW(&logical),70);
    for (int i=0;i<100000 && start_probe!=2;++i) {
        DWORD result=0x11223344;
        BITMAP metadata={.bmWidth=778};
        void *bits=(void *)(ULONG_PTR)0x1234;
        CHECK(!NtGdiCreateCompatibleDC(NULL) && !NtGdiDeleteObjectApp(owner_dc) &&
              !NtGdiSelectBitmap(owner_dc,NULL) &&
              !NtGdiCreateDIBSection(owner_dc,NULL,0,NULL,DIB_RGB_COLORS,0,0,0,&bits) &&
              bits==(void *)(ULONG_PTR)0x1234 &&
              !NtGdiExtGetObjectW(GetStockObject(20),sizeof(metadata),&metadata) &&
              !GetCurrentObject(owner_dc,OBJ_BITMAP) && metadata.bmWidth==778 &&
              !NtGdiGetDCDword(owner_dc,0x45584401u,&result) && result==0x11223344,61);
        if (!i) _InterlockedExchange(&start_probe,1);
    }
    CHECK(start_probe==2,61);
    return 42;
}

static int test_worker(HDC dc)
{
    HANDLE thread=CreateThread(NULL,0,denied_thread,dc,0,NULL);
    CHECK(thread,62);
    for (int i=0;i<80 && !start_probe;++i)
        CHECK(WaitForSingleObject(thread,50)==WAIT_TIMEOUT,62);
    CHECK(start_probe==1,62);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=32,
        .biHeight=32,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    /* Repeated VM writer transitions overlap a real sibling's allowed reads
       and denied operations; do not hold a reader lease waiting for its reply. */
    for (int i=0;i<16;++i) {
        void *pixels=NULL;
        HBITMAP h=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0,0);
        CHECK(h && pixels && NtGdiDeleteObjectApp(h),63);
    }
    _InterlockedExchange(&start_probe,2);
    DWORD code=0;
    CHECK(WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
        GetExitCodeThread(thread,&code) && CloseHandle(thread) && start_probe,64);
    CHECK(code==42 && GetDCDpiScaleValue(dc)==1 && DeleteDC(dc),65);

    /* A new process within the same broker gets no table or association. */
    WCHAR args[]=L"gdi-worker.exe |p";
    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION child;
    CHECK(CreateProcessW(L"C:\\ExecuteWineGui\\gdi-worker.exe",args,
        NULL,NULL,FALSE,0,NULL,NULL,&startup,&child),66);
    CHECK(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0 &&
        GetExitCodeProcess(child.hProcess,&code) && CloseHandle(child.hThread) &&
        CloseHandle(child.hProcess),67);
    CHECK(code==42,68);
    return 42;
}
#endif

static int test_dpi(HDC dc,HGDIOBJ stock,const unsigned char *entries,int scale)
{
    /* Exact pinned Wine memory DC_ATTR vis_rect, at offset 72. */
    CHECK(entries,43);
    const unsigned char *attr=*(const unsigned char *const *)(entries+24*LOWORD(dc)+16);
    CHECK(attr,43);
    const LONG *view=(const LONG *)(attr+72);
    const LONG dx=scale==2 ? 4 : 1;
    CHECK(view[2]==dx && view[3]==dx,43);
    const HGDIOBJ original=GetCurrentObject(dc,OBJ_BITMAP);
    CHECK(original && GetObjectType(original)==OBJ_BITMAP && ((original==stock)==(scale==1)),107);
    CHECK(GetDCDpiScaleValue(dc)==scale && GetDCDpiScaleValue(NULL)==1 &&
          !GetDCDpiScaleValue((HDC)(ULONG_PTR)0x1234) && !GetDCDpiScaleValue((HDC)stock),44);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=32,
        .biHeight=-32,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    for (int i=0;i<2;++i) {
        void *bits=NULL;
        HBITMAP scaled=CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0,i);
        CHECK(scaled && bits && GetObjectType(scaled)==OBJ_BITMAP,45);
        const LONG edge=32*scale, last=edge*edge-1;
        DIBSECTION physical;
        CHECK(GetObjectW(scaled,sizeof(physical),&physical)==sizeof(physical) &&
              physical.dsBm.bmBits==bits && physical.dsBm.bmWidth==edge &&
              physical.dsBm.bmHeight==edge && physical.dsBmih.biHeight==edge &&
              physical.dsBmih.biSizeImage==4*edge*edge,106);
        DWORD *pixels=bits;
        CHECK(!pixels[0] && !pixels[last],46);
        pixels[0]=0x11223344;
        pixels[last]=0xffeeaabb;
        HGDIOBJ previous=SelectObject(dc,scaled);
        CHECK(previous==original && GetObjectType(previous)==OBJ_BITMAP &&
              GetCurrentObject(dc,OBJ_BITMAP)==scaled,47);
        CHECK(view[2]==edge && view[3]==edge && pixels[0]==0x11223344 &&
              pixels[last]==0xffeeaabb,48);
        CHECK(SelectObject(dc,previous)==scaled && GetCurrentObject(dc,OBJ_BITMAP)==original &&
              GetDCDpiScaleValue(dc)==scale && view[2]==dx && view[3]==dx && NtGdiDeleteObjectApp(scaled),49);
        info.bmiHeader.biHeight=32;
    }
    void *invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDPIScaledDIBSection((HDC)(ULONG_PTR)0x1234,&info,DIB_RGB_COLORS,
                                    &invalid,NULL,0,0) && !invalid,50);
    if (scale==2) {
        info.bmiHeader.biWidth=LONG_MAX;
        CHECK(!CreateDPIScaledDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,NULL,0,0) &&
              !invalid && __readgsdword(0x68)==ERROR_ARITHMETIC_OVERFLOW,51);
    }
    CHECK(DeleteDC(dc) && !GetDCDpiScaleValue(dc) && !GetCurrentObject(dc,OBJ_BITMAP),52);
    return 42;
}

_Static_assert(sizeof(BITMAP)==32 && sizeof(DIBSECTION)==104 &&
    __builtin_offsetof(DIBSECTION,dshSection)==88 && __builtin_offsetof(DIBSECTION,dsOffset)==96,
    "Test uses the actual AMD64 headers");

static int test_bitmap_metadata(HDC dc,HGDIOBJ stock)
{
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=5,.biHeight=-3,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,.biSizeImage=321,
        .biXPelsPerMeter=111,.biYPelsPerMeter=-222,.biClrImportant=7}};
    void *bits=NULL;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,9);
    CHECK(dib && bits,90);
    CHECK(GetObjectW(dib,0,NULL)==sizeof(BITMAP) &&
          GetObjectW(dib,-4,NULL)==sizeof(BITMAP) && GetObjectW(stock,0,NULL)==sizeof(BITMAP),91);
    union {
        struct { DIBSECTION section; uint64_t guard; } item;
        BYTE bytes[sizeof(DIBSECTION)+sizeof(uint64_t)];
    } buffer;
    BYTE *raw=buffer.bytes;
    for (unsigned i=0;i<sizeof(buffer.bytes);++i) raw[i]=0xa5;
    CHECK(!GetObjectW(dib,-1,raw) && !GetObjectW(dib,sizeof(BITMAP)-1,raw),92);
    for (unsigned i=0;i<sizeof(buffer.bytes);++i) CHECK(raw[i]==0xa5,93);

    CHECK(GetObjectW(dib,sizeof(DIBSECTION)-1,raw)==sizeof(BITMAP),94);
    BITMAP bm=buffer.item.section.dsBm;
    CHECK(!bm.bmType && bm.bmWidth==5 && bm.bmHeight==3 && bm.bmWidthBytes==20 &&
          bm.bmPlanes==1 && bm.bmBitsPixel==32 && bm.bmBits==bits,95);
    for (unsigned i=sizeof(BITMAP);i<sizeof(buffer.bytes);++i) CHECK(raw[i]==0xa5,96);
    CHECK(GetObjectW(dib,sizeof(buffer.bytes),raw)==sizeof(DIBSECTION),97);
    const DIBSECTION *ds=&buffer.item.section;
    CHECK(ds->dsBm.bmBits==bits && ds->dsBmih.biSize==sizeof(BITMAPINFOHEADER) &&
          ds->dsBmih.biWidth==5 && ds->dsBmih.biHeight==3 && ds->dsBmih.biPlanes==1 &&
          ds->dsBmih.biBitCount==32 && ds->dsBmih.biCompression==BI_RGB &&
          ds->dsBmih.biSizeImage==60 && ds->dsBmih.biXPelsPerMeter==111 &&
          ds->dsBmih.biYPelsPerMeter==-222 && ds->dsBmih.biClrImportant==7 && !ds->dsBmih.biClrUsed &&
          !ds->dsBitfields[0] && !ds->dsBitfields[1] && !ds->dsBitfields[2] &&
          !ds->dshSection && !ds->dsOffset && buffer.item.guard==0xa5a5a5a5a5a5a5a5ull,98);
    CHECK(!GetObjectW(dib,0,(void *)(ULONG_PTR)1) && __readgsdword(0x68)==ERROR_NOACCESS &&
          !GetObjectW(dib,sizeof(BITMAP),(void *)(ULONG_PTR)0x7ffe0000) &&
          __readgsdword(0x68)==ERROR_NOACCESS,99);
    CHECK(!NtGdiExtGetObjectW(dc,0,NULL) &&
          !NtGdiExtGetObjectW((HGDIOBJ)(ULONG_PTR)LOWORD(dib),0,NULL),100);

    for (unsigned i=0;i<sizeof(buffer.bytes);++i) raw[i]=0xa5;
    CHECK(GetObjectW(stock,sizeof(buffer.bytes),raw)==sizeof(BITMAP),101);
    bm=buffer.item.section.dsBm;
    CHECK(!bm.bmType && bm.bmWidth==1 && bm.bmHeight==1 && bm.bmWidthBytes==2 &&
          bm.bmPlanes==1 && bm.bmBitsPixel==1 && !bm.bmBits,102);
    for (unsigned i=sizeof(BITMAP);i<sizeof(buffer.bytes);++i) CHECK(raw[i]==0xa5,103);
    CHECK(NtGdiDeleteObjectApp(dib) && !GetObjectW(dib,0,NULL) && DeleteDC(dc),104);
    return 42;
}

static int test_section(HDC dc,HGDIOBJ stock,WCHAR mode,const WCHAR *cmd,
                        const unsigned char *entries)
{
    const HANDLE self=(HANDLE)(LONG_PTR)-1;
    LARGE_INTEGER maximum={.QuadPart=0x12000};
    const DWORD offset=0x10ffc;
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *bits=(void *)(ULONG_PTR)1;
    if (mode=='r') {
        ULONG_PTR value=0;
        for (cmd+=2; *cmd>='0' && *cmd<='9'; ++cmd) value=value*10+*cmd-'0';
        CHECK(value && !*cmd && !CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,
             (HANDLE)value,offset) && !bits,73);
        CHECK(DeleteDC(dc),74);
        return 42;
    }
    HANDLE section=NULL, denied=NULL;
    CHECK(!NtCreateSection(&section,SECTION_MAP_READ|SECTION_MAP_WRITE,NULL,
                           &maximum,PAGE_READWRITE,SEC_COMMIT,NULL),75);
    if (mode=='k') return (DWORD)(ULONG_PTR)section;
    CHECK(!NtCreateSection(&denied,SECTION_MAP_READ,NULL,&maximum,PAGE_READWRITE,SEC_COMMIT,NULL) &&
          !CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,denied,offset) && !bits &&
          !NtClose(denied),76);
    CHECK(!NtCreateSection(&denied,SECTION_MAP_READ|SECTION_MAP_WRITE,NULL,&maximum,
                          PAGE_READONLY,SEC_COMMIT,NULL) &&
          !CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,denied,offset) && !bits &&
          !NtClose(denied),77);
    CHECK(!CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,section,offset+2) && !bits &&
          !CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,section,0x11ffc) && !bits,78);

    void *other=NULL;
    SIZE_T length=0;
    CHECK(!NtMapViewOfSection(section,self,&other,0,0,NULL,&length,2,0,PAGE_READWRITE) &&
          other && length==0x12000,79);
    DWORD *alias=(DWORD *)((BYTE *)other+offset);
    alias[-1]=0x01ab2345;
    alias[0]=0x10203040;
    alias[5]=0xaabbccdd;
    alias[6]=0x55c0ffee;
    HBITMAP h=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,section,offset);
    CHECK(h && GetObjectType(h)==OBJ_BITMAP && bits && bits!=alias,80);
    DWORD *pixels=bits;
    DIBSECTION metadata;
    CHECK(GetObjectW(h,sizeof(metadata),&metadata)==sizeof(metadata) &&
          metadata.dsBm.bmBits==bits && metadata.dsBm.bmWidthBytes==12 &&
          metadata.dshSection==section && metadata.dsOffset==offset,105);
    CHECK(pixels[0]==0x10203040 && pixels[5]==0xaabbccdd,81);
    pixels[0]=0x12345678;
    alias[5]=0x87654321;
    CHECK(alias[0]==0x12345678 && pixels[5]==0x87654321 &&
          alias[-1]==0x01ab2345 && alias[6]==0x55c0ffee,82);
    CHECK(NtGdiDeleteObjectApp(h) && !NtGdiDeleteObjectApp(h) &&
          alias[0]==0x12345678 && alias[5]==0x87654321,83);

    /* Deleting a DIB does not close the caller's section handle. */
    h=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,section,offset);
    CHECK(h && bits && SelectObject(dc,h)==stock,84);
    pixels=bits;
    CHECK(!NtClose(section) && NtClose(section)==(LONG)0xc0000008 &&
          !CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,section,offset) && !bits &&
          pixels[0]==0x12345678 && GetObjectW(h,sizeof(metadata),&metadata)==sizeof(metadata) &&
          metadata.dsBm.bmBits==pixels && metadata.dshSection==section && metadata.dsOffset==offset,85);
    CHECK(NtUnmapViewOfSection(self,pixels)==(LONG)0xc0000019 &&
          NtGdiDeleteObjectApp(h) && entries[24*LOWORD(h)+14],86);
    pixels[5]=0xcdabcdefu;
    CHECK(alias[5]==0xcdabcdefu &&
          SelectObject(dc,stock)==h && !NtGdiDeleteObjectApp(h) && !entries[24*LOWORD(h)+14],87);
    void *released=pixels;
    SIZE_T changed=4096;
    ULONG previous;
    CHECK(NtProtectVirtualMemory(self,&released,&changed,PAGE_READWRITE,&previous)<0 &&
          alias[5]==0xcdabcdefu && !NtUnmapViewOfSection(self,other) &&
          NtUnmapViewOfSection(self,other)==(LONG)0xc0000019,88);
    h=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,offset+2);
    CHECK(h && bits && NtGdiDeleteObjectApp(h) && DeleteDC(dc),89); /* Anonymous ignores offset. */
    return 42;
}

_Static_assert(sizeof(LOGFONTW)==92 && sizeof(ENUMLOGFONTEXW)==348 &&
    sizeof(ENUMLOGFONTEXDVW)==420 && sizeof(TEXTMETRICW)==60,"Pinned AMD64 font front ABI");

static DWORD font_be32(const BYTE *p)
{
    return (DWORD)p[0]<<24 | (DWORD)p[1]<<16 | (DWORD)p[2]<<8 | p[3];
}

static int test_owned_font_bytes(HDC dc,const BYTE *original,DWORD bytes)
{
    /* Byte-identity check from the standalone selected-face proof, without
       invoking or claiming its outline and raster stages. */
    BYTE collected[sizeof(authored_font)];
    CHECK(GetFontData(dc,0,0,NULL,0)==bytes &&
          GetFontData(dc,0,0,collected,sizeof(collected))==bytes,123);
    for (DWORD i=0;i<bytes;++i) CHECK(collected[i]==original[i],124);

    const DWORD tables=(DWORD)original[4]<<8 | original[5];
    DWORD hmtx_offset=0,hmtx_size=0;
    for (DWORD i=0;i<tables;++i) {
        const BYTE *row=original+12+i*16;
        if (font_be32(row)==0x686d7478u) {
            hmtx_offset=font_be32(row+8);
            hmtx_size=font_be32(row+12);
        }
    }
    CHECK(hmtx_size>=4 && hmtx_offset<bytes && hmtx_size<=bytes-hmtx_offset,125);
    const DWORD hmtx=0x78746d68u; /* Native little-endian four-character name. */
    BYTE slice[8];
    for (unsigned i=0;i<sizeof(slice);++i) slice[i]=0xa5;
    CHECK(GetFontData(dc,hmtx,1,NULL,0)==hmtx_size &&
          GetFontData(dc,hmtx,0,NULL,UINT32_MAX)==hmtx_size &&
          GetFontData(dc,hmtx,1,slice,0)==hmtx_size && slice[0]==0xa5 &&
          GetFontData(dc,hmtx,1,slice,3)==3,126);
    for (unsigned i=0;i<3;++i) CHECK(slice[i]==original[hmtx_offset+1+i],127);
    for (unsigned i=0;i<sizeof(slice);++i) slice[i]=0xa5;
    CHECK(GetFontData(dc,hmtx,hmtx_size-2,slice,sizeof(slice))==2 &&
          slice[0]==original[hmtx_offset+hmtx_size-2] &&
          slice[1]==original[hmtx_offset+hmtx_size-1],128);
    for (unsigned i=2;i<sizeof(slice);++i) CHECK(slice[i]==0xa5,129);
    CHECK(GetFontData(dc,hmtx,hmtx_size,slice,sizeof(slice))==GDI_ERROR &&
          GetFontData(dc,hmtx,UINT32_MAX,slice,sizeof(slice))==GDI_ERROR &&
          GetFontData(dc,hmtx,hmtx_size,NULL,0)==GDI_ERROR &&
          GetFontData(dc,0x5a5a5a5au,0,slice,sizeof(slice))==GDI_ERROR &&
          GetFontData(dc,hmtx,0,(void *)(ULONG_PTR)0x7ffe0000,4)==GDI_ERROR &&
          slice[0]==original[hmtx_offset+hmtx_size-2] && slice[2]==0xa5,130);
    CHECK(GetFontData(dc,0,bytes-1,slice,sizeof(slice))==1 && slice[0]==original[bytes-1],131);
    return 42;
}

static int restrict_authored_cmap(int disable_all)
{
    const DWORD size=sizeof(authored_font);
    const DWORD tables=(DWORD)authored_font[4]<<8 | authored_font[5];
    BYTE *cmap=NULL,*os2=NULL;
    DWORD cmap_size=0,os2_size=0;
    for (DWORD i=0;i<tables;++i) {
        BYTE *row=authored_font+12+16*i;
        const DWORD offset=font_be32(row+8),length=font_be32(row+12);
        if (offset>size || length>size-offset) return 0;
        if (font_be32(row)==0x636d6170u) cmap=authored_font+offset,cmap_size=length;
        if (font_be32(row)==0x4f532f32u) os2=authored_font+offset,os2_size=length;
    }
    if (!cmap || cmap_size<4 || !os2 || os2_size<92 || os2[1]<2) return 0;
    const uint32_t count=(uint32_t)cmap[2]<<8 | cmap[3];
    if (count>(cmap_size-4)/8) return 0;
    unsigned four=0,twelve=0;
    for (DWORD i=0;i<count;++i) {
        BYTE *rec=cmap+4+8*i;
        const DWORD offset=font_be32(rec+4);
        if (offset>cmap_size-2) return 0;
        const uint32_t format=(uint32_t)cmap[offset]<<8 | cmap[offset+1];
        if (format==4) ++four;
        if (format==12) ++twelve;
        if (disable_all || format==12) rec[0]=0,rec[1]=1; /* non-Unicode platform */
    }
    os2[90]=0; os2[91]='A'; /* A real nonzero OS/2 default, glyph index two. */
    return four && twelve;
}

static int test_glyph_indices(HDC dc,BOOL bmp_only)
{
    /* Exact d15-style authored Unicode cmap proof: A, Hangul U+D55C,
       and a missing BMP code point. This does not evaluate outlines. */
    const WCHAR sample[]={L'A',0xd55c,0xeeee};
    WORD output[4]={0xa5a5,0xa5a5,0xa5a5,0xa5a5};
    CHECK(GetGlyphIndicesW(dc,sample,3,output,GGI_MARK_NONEXISTING_GLYPHS)==3 &&
          output[0]==2 && output[1]==4 && output[2]==0xffff && output[3]==0xa5a5,133);
    CHECK(GetGlyphIndicesW(dc,sample,3,output,0)==3 &&
          output[0]==2 && output[1]==4 && output[2]==(bmp_only ? 2 : 0) && output[3]==0xa5a5,134);
    CHECK(GetGlyphIndicesW(dc,NULL,0,NULL,0)==0,135);
    const WCHAR bad[]={L'A',0xd800,L'B'};
    const WCHAR pair[]={0xd83d,0xde00};
    for (unsigned i=0;i<4;++i) output[i]=0x1234;
    CHECK(GetGlyphIndicesW(dc,bad,3,output,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,pair,2,output,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,pair+1,1,output,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,sample,-1,output,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,sample,3,output,2)==GDI_ERROR &&
          GetGlyphIndicesW(dc,NULL,1,output,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,sample,3,NULL,0)==GDI_ERROR &&
          GetGlyphIndicesW(dc,sample,3,(WORD *)(ULONG_PTR)0x7ffe0000,0)==GDI_ERROR &&
          output[0]==0x1234 && output[1]==0x1234 && output[2]==0x1234 && output[3]==0x1234,136);
    WORD overlap[301];
    for (int i=0;i<300;++i) overlap[i]=sample[i%3];
    CHECK(GetGlyphIndicesW(dc,overlap,300,overlap+1,GGI_MARK_NONEXISTING_GLYPHS)==300 &&
          overlap[0]==L'A',137);
    for (int i=1;i<=300;++i)
        CHECK(overlap[i]==((i%3)==1 ? 2 : (i%3)==2 ? 4 : 0xffff),138);
    return 42;
}

static void font_write16(BYTE *out,WORD value)
{
    out[0]=value>>8; out[1]=value;
}
static void font_write32(BYTE *out,DWORD value)
{
    font_write16(out,value>>16); font_write16(out+2,value);
}

static int64_t outline_fixed(FIXED a)
{
    return (int64_t)a.value*65536+a.fract;
}
static int64_t outline_cross(POINTFX a,POINTFX b)
{
    return outline_fixed(a.x)*outline_fixed(b.y)-outline_fixed(a.y)*outline_fixed(b.x);
}

static int test_selected_face(HDC dc)
{
    const WCHAR expected[]=L"테스트 Sans";
    const INT needed=sizeof(expected)/sizeof(WCHAR);
    WCHAR name[32];
    for (UINT i=0;i<32;++i) name[i]=0x9669;
    CHECK(GetTextFaceW(dc,0,NULL)==needed && GetTextFaceW(dc,1,NULL)==needed &&
          GetTextFaceW(dc,0,name)==0 && name[0]==0x9669 &&
          GetTextFaceW(dc,-1,name)==0 && name[0]==0x9669,160);
    CHECK(GetTextFaceW(dc,1,name)==1 && !name[0] && name[1]==0x9669 &&
          GetTextFaceW(dc,2,name)==2 && name[0]==expected[0] && !name[1] &&
          name[2]==0x9669,161);
    CHECK(GetTextFaceW(dc,INT_MAX,name)==needed,162);
    for (INT i=0;i<needed;++i) CHECK(name[i]==expected[i],163);
    CHECK(name[needed]==0x9669 &&
          GetTextFaceW(dc,needed,(WCHAR *)(ULONG_PTR)0x7ffe0000)==0,164);
    return 42;
}

static int test_owned_extent(HDC dc)
{
    const WCHAR text[]=L"A한";
    WORD index[2]={0,0};
    SIZE extent={0};
    CHECK(GetGlyphIndicesW(dc,text,2,index,GGI_MARK_NONEXISTING_GLYPHS)==2 &&
          index[0]==2 && index[1]==4,165);
    /* Full pinned Wine executes its ordinary LTR BIDI wrapper and allocator,
       not an alternate compact GDI text path. */
    CHECK(GetTextExtentPoint32W(dc,text,2,&extent) && extent.cx==29 && extent.cy==28,166);
    CHECK(GetTextExtentPointI(dc,index,2,&extent) && extent.cx==29 && extent.cy==28,167);
    CHECK(GetTextExtentPoint32W(dc,NULL,0,&extent) && extent.cx==0 && extent.cy==0 &&
          GetTextExtentPointI(dc,NULL,0,&extent) && extent.cx==0 && extent.cy==0,168);
    extent=(SIZE){0x1212,0x3434};
    const WCHAR bad[]={L'A',0xd800},missing[]={L'A',0xeeee};
    index[1]=0xffff;
    INT fit=123;
    CHECK(!GetTextExtentPoint32W(dc,text,-1,&extent) &&
          !GetTextExtentPointI(dc,index,2,&extent) &&
          !NtGdiGetTextExtentExW(dc,bad,2,0,NULL,NULL,&extent,0) &&
          !NtGdiGetTextExtentExW(dc,missing,2,0,NULL,NULL,&extent,0) &&
          !NtGdiGetTextExtentExW(dc,text,2,0,&fit,NULL,&extent,0) && fit==123 &&
          !NtGdiGetTextExtentExW(dc,text,2,0,NULL,NULL,&extent,2) &&
          !NtGdiGetTextExtentExW(dc,text,65537,0,NULL,NULL,&extent,0) &&
          !NtGdiGetTextExtentExW(dc,text,2,0,NULL,NULL,(SIZE *)(ULONG_PTR)0x7ffe0000,0) &&
          extent.cx==0x1212 && extent.cy==0x3434,169);
    return 42;
}

static int test_native_outline(HDC dc,WCHAR mode)
{
    const LOGFONTW request={.lfHeight=-25,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    BYTE input[sizeof(outline_font)+64];
    size_t input_size=sizeof(outline_font);
    for (size_t i=0;i<input_size;++i) input[i]=outline_font[i];
    BYTE *head=NULL,*loca=NULL,*loca_record=NULL,*glyf=NULL;
    const UINT records=input[4]*256+input[5];
    for (UINT i=0;i<records;++i) {
        BYTE *entry=input+12+16*i;
        switch (font_be32(entry)) {
        case 0x68656164: head=input+font_be32(entry+8); break;
        case 0x6c6f6361: loca=input+font_be32(entry+8); loca_record=entry; break;
        case 0x676c7966: glyf=input+font_be32(entry+8); break;
        }
    }
    CHECK(head && loca && glyf && font_be32(loca_record+12)==16,141);
    if (mode=='l') {
        for (UINT i=0;i<8;++i)
            font_write32(input+input_size+4*i,2*(loca[2*i]*256u+loca[2*i+1]));
        font_write16(head+50,1);
        font_write32(loca_record+8,input_size);
        font_write32(loca_record+12,32);
        input_size+=32;
    } else if (mode=='j') {
        /* Selected glyph A's end is earlier than its beginning. */
        font_write16(loca+6,1);
    } else if (mode=='z') {
        /* First point flag repeat exceeds the actual contour point count. */
        BYTE *a=glyf+2*(loca[4]*256u+loca[5]);
        a[16]=9; a[17]=255;
    }

    DWORD count=0;
    HANDLE resource=AddFontMemResourceEx(input,input_size,NULL,&count);
    HFONT font=CreateFontIndirectW(&request),stock;
    CHECK(resource && count==1 && font && (stock=SelectObject(dc,font)),142);
    for (size_t i=0;i<input_size;++i) ((volatile BYTE *)input)[i]=0;
    const UINT format=GGO_NATIVE|GGO_GLYPH_INDEX|GGO_UNHINTED;
    const MAT2 identity={.eM11={.value=1},.eM22={.value=1}},
               shifted={.eM11={.value=1},.eM12={.value=1},.eM22={.value=1}};
    const GLYPHMETRICS untouched={.gmBlackBoxX=533,.gmBlackBoxY=619,.gmCellIncX=-123};
    GLYPHMETRICS m=untouched;
    union {DWORD aligned;BYTE bytes[256];} out;
    for (UINT i=0;i<sizeof(out.bytes);++i) out.bytes[i]=0x5a;
    if (mode=='j' || mode=='z') {
        CHECK(GetGlyphOutlineW(dc,2,format,&m,sizeof(out.bytes),out.bytes,&identity)==GDI_ERROR &&
              m.gmBlackBoxX==533 && m.gmBlackBoxY==619 && m.gmCellIncX==-123,143);
        for (UINT i=0;i<sizeof(out.bytes);++i) CHECK(out.bytes[i]==0x5a,144);
        goto teardown;
    }
    CHECK(GetGlyphOutlineW(dc,2,format,&m,0,NULL,&identity)==192 &&
          m.gmBlackBoxX==12 && m.gmBlackBoxY==18 && m.gmptGlyphOrigin.x==1 &&
          m.gmptGlyphOrigin.y==18 && m.gmCellIncX==14 && m.gmCellIncY==0,145);
    CHECK(GetGlyphOutlineW(dc,4,format,&m,0,NULL,&identity)==132 &&
          m.gmCellIncX==15 && m.gmBlackBoxX>0 && m.gmBlackBoxY>0,146);
    CHECK(GetGlyphOutlineW(dc,1,format,&m,0,NULL,&identity)==0 && m.gmCellIncX==7,147);
    m=untouched;
    CHECK(GetGlyphOutlineW(dc,2,format,&m,191,out.bytes,&identity)==GDI_ERROR &&
          GetGlyphOutlineW(dc,6,format,&m,sizeof(out.bytes),out.bytes,&identity)==GDI_ERROR &&
          GetGlyphOutlineW(dc,7,format,&m,sizeof(out.bytes),out.bytes,&identity)==GDI_ERROR &&
          GetGlyphOutlineW(dc,2,GGO_BITMAP|GGO_GLYPH_INDEX,&m,sizeof(out.bytes),out.bytes,&identity)==GDI_ERROR &&
          GetGlyphOutlineW(dc,2,format,&m,sizeof(out.bytes),out.bytes,&shifted)==GDI_ERROR &&
          GetGlyphOutlineW(dc,2,format,&m,sizeof(out.bytes),out.bytes,NULL)==GDI_ERROR &&
          GetGlyphOutlineW(dc,2,format,NULL,sizeof(out.bytes),out.bytes,&identity)==GDI_ERROR &&
          GetGlyphOutlineW(dc,2,format,&m,192,(void *)(ULONG_PTR)0x7ffe0000,&identity)==GDI_ERROR &&
          m.gmBlackBoxX==533 && m.gmBlackBoxY==619 && m.gmCellIncX==-123,148);
    for (UINT i=0;i<sizeof(out.bytes);++i) CHECK(out.bytes[i]==0x5a,149);
    CHECK(GetGlyphOutlineW(dc,2,format,&m,0,out.bytes,&identity)==192 && out.bytes[0]==0x5a &&
          GetGlyphOutlineW(dc,2,format,&m,192,NULL,&identity)==192,150);
    CHECK(RemoveFontMemResourceEx(resource) && !RemoveFontMemResourceEx(resource) &&
          GetGlyphOutlineW(dc,2,format,&m,sizeof(out.bytes),out.bytes,&identity)==192,151);
    resource=NULL;
    int name_outcome=test_selected_face(dc);
    if (name_outcome!=42) return name_outcome;
    int64_t area[2]={0};
    for (UINT c=0;c<2;++c) {
        const TTPOLYGONHEADER *poly=(const TTPOLYGONHEADER *)(out.bytes+96*c);
        CHECK(poly->cb==96 && poly->dwType==TT_POLYGON_TYPE &&
              outline_fixed(poly->pfxStart.x)==((c ? 4 : 1)*65536) &&
              outline_fixed(poly->pfxStart.y)==9*65536,152);
        POINTFX last=poly->pfxStart;
        for (UINT j=0;j<4;++j) {
            const TTPOLYCURVE *curve=(const TTPOLYCURVE *)(out.bytes+96*c+16+20*j);
            CHECK(curve->wType==TT_PRIM_QSPLINE && curve->cpfx==2,153);
            for (UINT p=0;p<2;++p) {
                area[c]+=outline_cross(last,curve->apfx[p]);
                last=curve->apfx[p];
            }
        }
        CHECK(outline_fixed(last.x)==outline_fixed(poly->pfxStart.x) &&
              outline_fixed(last.y)==outline_fixed(poly->pfxStart.y),154);
    }
    const TTPOLYCURVE *first_outer=(const TTPOLYCURVE *)(out.bytes+16),
                     *first_inner=(const TTPOLYCURVE *)(out.bytes+112);
    CHECK(first_outer->apfx[0].x.value==1 && first_outer->apfx[0].y.value==18 &&
          first_outer->apfx[1].x.value==7 && !first_outer->apfx[1].x.fract &&
          first_inner->apfx[0].y.value==3 && first_inner->apfx[0].y.fract==0xc30c &&
          area[0]<0 && area[1]>0,155);
    for (UINT i=192;i<sizeof(out.bytes);++i) CHECK(out.bytes[i]==0x5a,156);
    if (mode=='v') {
        int extent_outcome=test_owned_extent(dc);
        if (extent_outcome!=42) return extent_outcome;
    }

teardown:
    if (resource) CHECK(RemoveFontMemResourceEx(resource),157);
    CHECK(SelectObject(dc,stock)==font && NtGdiDeleteObjectApp(font) && DeleteDC(dc),158);
    m=untouched;
    CHECK(GetGlyphOutlineW(dc,2,format,&m,0,NULL,&identity)==GDI_ERROR && m.gmBlackBoxX==533,159);
    return 42;
}

static int raster_region(INT x,INT y,RECT r)
{
    return x>=r.left && x<r.right && y>=r.top && y<r.bottom;
}

static DWORD raster_bgrx(COLORREF color,DWORD previous)
{
    return (previous&0xff000000u) | ((color&0xffu)<<16) | (color&0xff00u) | ((color>>16)&0xffu);
}

static int test_raster_rectangles(HDC dc,HDC foreign,HFONT font,HGDIOBJ stock_font,DWORD *pixels,
                                  INT width,INT height,DWORD sentinel)
{
    /* Drive actual pinned full-Wine public setters and verify the old
       value on consecutive updates. No seed/test write to DC_ATTR. */
    const COLORREF prior_bk=GetBkColor(dc),prior_ink=GetTextColor(dc);
    const COLORREF middle_bk=RGB(0x22,0x33,0x44),middle_ink=RGB(0x92,0x83,0x56);
    CHECK(SetBkColor(dc,middle_bk)==prior_bk && SetTextColor(dc,middle_ink)==prior_ink &&
          SetBkColor(dc,RGB(0xd7,0x51,0x28))==middle_bk &&
          SetTextColor(dc,RGB(0x12,0xb4,0x69))==middle_ink,181);
    const COLORREF bk=GetBkColor(dc),foreground=GetTextColor(dc);
    CHECK(bk==RGB(0xd7,0x51,0x28) && foreground==RGB(0x12,0xb4,0x69),182);
    DWORD untouched=0x13579bdf;
    CHECK(SetBkColor(dc,PALETTEINDEX(7))==CLR_INVALID &&
          SetTextColor(dc,PALETTERGB(0x52,0x85,0x30))==CLR_INVALID &&
          SetTextColor(foreign,RGB(1,2,3))==CLR_INVALID &&
          !NtGdiGetAndSetDCDword(dc,101,1,&untouched) &&
          !NtGdiGetAndSetDCDword(dc,100,RGB(1,2,3),NULL) &&
          !NtGdiGetAndSetDCDword(dc,102,RGB(1,2,3),(DWORD *)(ULONG_PTR)0x7ffe0000) &&
          !NtGdiGetAndSetDCDword((HDC)font,100,RGB(1,2,3),&untouched) &&
          !NtGdiGetAndSetDCDword(foreign,102,RGB(3,2,1),&untouched) &&
          untouched==0x13579bdf && GetBkColor(dc)==bk && GetTextColor(dc)==foreground,202);
    /* A caller must not alias the old-value output with the provider
       projection itself. Read the verified original native table only to
       build this illegal argument; do not write the projection directly. */
    const BYTE *peb=(const BYTE *)(ULONG_PTR)__readgsqword(0x60);
    const BYTE *entries=*(const BYTE *const *)(peb+0xf8);
    DWORD *attr=*(DWORD *const *)(entries+24*LOWORD(dc)+16);
    CHECK(attr && attr[0]==(DWORD)(ULONG_PTR)dc &&
          !NtGdiGetAndSetDCDword(dc,102,RGB(88,6,7),&attr[6]) &&
          GetTextColor(dc)==foreground,203);
    const DWORD paper=raster_bgrx(bk,sentinel),ink=raster_bgrx(foreground,sentinel);
    const WCHAR sample[]=L"A한";
    static DWORD ordinary[64*48];
    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    CHECK(TextOutW(dc,4,5,sample,2),183);
    for (INT i=0;i<width*height;++i) ordinary[i]=pixels[i];

    const RECT reversed={24,25,8,8},ordered={8,8,24,25};
    for (UINT mode=0;mode<3;++mode) {
        for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
        const UINT flags=mode==0 ? ETO_CLIPPED : mode==1 ? ETO_OPAQUE : ETO_CLIPPED|ETO_OPAQUE;
        if (mode==2) CHECK(SetBkMode(dc,OPAQUE)==TRANSPARENT,184);
        CHECK(ExtTextOutW(dc,4,5,flags,&reversed,sample,2,NULL),185+mode);
        UINT inside_ink=0,outside_original=0,paper_count=0;
        for (INT y=0;y<height;++y) for (INT x=0;x<width;++x) {
            const INT i=y*width+x;
            const int inside=raster_region(x,y,ordered);
            const int drew=ordinary[i]==ink;
            if (inside && drew) ++inside_ink;
            if (!inside && drew) ++outside_original;
            const DWORD want=(drew && (inside || mode==1)) ? ink :
                             (inside && mode ? paper : sentinel);
            if (pixels[i]==paper) ++paper_count;
            CHECK(pixels[i]==want,188+mode);
        }
        CHECK(inside_ink && outside_original && (!!paper_count)==(mode!=0),191);
    }
    /* Zero-length public Unicode fill with the default stock font selected.
       Also assert unaffected opaque background when the ordered rect lies
       entirely outside the physically owned target. */
    CHECK(SelectObject(dc,stock_font)==font,192);
    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    const RECT beyond={7,9,INT_MIN,INT_MIN};
    CHECK(ExtTextOutW(dc,INT_MIN,INT_MAX,ETO_OPAQUE,&beyond,NULL,0,NULL),193);
    const RECT outside={INT_MAX,INT_MAX,INT_MAX-2,INT_MAX-5};
    CHECK(ExtTextOutW(dc,0,0,ETO_OPAQUE|ETO_CLIPPED,&outside,NULL,0,NULL) &&
          ExtTextOutW(dc,0,0,ETO_CLIPPED,&ordered,NULL,0,NULL) &&
          ExtTextOutW(dc,0,0,0,NULL,NULL,0,NULL),194);
    for (INT y=0;y<height;++y) for (INT x=0;x<width;++x)
        CHECK(pixels[y*width+x]==(x<7 && y<9 ? paper : sentinel),195);

    /* RECT is allowed to share the destination bytes. Copy it before fill;
       no write even within an overlapping region can change later bounds. */
    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    RECT *alias=(RECT *)(void *)pixels;
    *alias=(RECT){0,0,4,2};
    CHECK(ExtTextOutW(dc,0,0,ETO_OPAQUE,alias,NULL,0,NULL),196);
    for (INT y=0;y<height;++y) for (INT x=0;x<width;++x) {
        const DWORD want=y<2 && x<4 ? (y==0 ? paper&0xffffffu : paper) : sentinel;
        CHECK(pixels[y*width+x]==want,197);
    }
    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    CHECK(SelectObject(dc,font)==stock_font && SetBkMode(dc,TRANSPARENT)==OPAQUE,198);
    const WCHAR fail_late[]={L'A',0xeeee};
    CHECK(!ExtTextOutW(dc,4,5,ETO_OPAQUE|ETO_CLIPPED,&ordered,fail_late,2,NULL) &&
          !ExtTextOutW(dc,4,5,ETO_OPAQUE|ETO_CLIPPED,NULL,sample,2,NULL) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_OPAQUE,(const RECT *)(ULONG_PTR)0x1000,NULL,0,NULL,0) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_OPAQUE|ETO_IGNORELANGUAGE,&ordered,
                            (const WCHAR *)(ULONG_PTR)0x1000,2,NULL,0),199);
    for (INT i=0;i<width*height;++i) CHECK(pixels[i]==sentinel,200);
    return 42;
}

static int test_native_raster(HDC dc,const WCHAR *command)
{
    ULONG_PTR foreign=0;
    for (command+=2;*command>='0' && *command<='9';++command) foreign=foreign*10+*command-'0';
    CHECK(foreign && (HDC)foreign!=dc && !*command,170);
    DWORD num=0;
    HANDLE resource=AddFontMemResourceEx(outline_font,sizeof(outline_font),NULL,&num);
    const LOGFONTW request={.lfHeight=-32,.lfCharSet=HANGEUL_CHARSET,
                            .lfQuality=NONANTIALIASED_QUALITY,.lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&request);
    HGDIOBJ stock_font=font ? SelectObject(dc,font) : NULL;
    TEXTMETRICW metrics;
    CHECK(resource && num==1 && stock_font && GetTextMetricsW(dc,&metrics),171);
    const INT width=64,height=48;
    BITMAPINFO info={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,.biHeight=-height,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB,
    }};
    void *buffer=NULL;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&buffer,NULL,0);
    HGDIOBJ stock=dib ? SelectObject(dc,dib) : NULL;
    CHECK(stock && buffer && SetBkMode(dc,TRANSPARENT)==OPAQUE,172);
    DWORD *pixels=buffer;
    const DWORD sentinel=0xa5dce6f0, ink=0xa5000000;
    const WCHAR actual[]=L"A한";
    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    /* Actual public Wine TextOutW and its ordinary BIDI+guest heap path. */
    CHECK(TextOutW(dc,4,5,actual,2),173);
    UINT latin=0,korean=0;
    for (INT y=0;y<height;++y) {
        for (INT x=0;x<width;++x) {
            DWORD got=pixels[y*width+x];
            if (x==0 || y==0 || x==width-1 || y==height-1) CHECK(got==sentinel,174);
            if (got!=sentinel) {
                CHECK(got==ink,175);
                if (x<21) ++latin;
                else ++korean;
            }
        }
    }
    CHECK(latin>20 && korean>20 && pixels[(5+metrics.tmAscent-11)*width+13]==sentinel,176);
    int rectangle_outcome=test_raster_rectangles(dc,(HDC)foreign,font,stock_font,pixels,width,height,sentinel);
    if (rectangle_outcome!=42) return rectangle_outcome;
    CHECK(RemoveFontMemResourceEx(resource) && TextOutW(dc,4,5,actual,2) &&
          pixels[0]==sentinel && pixels[(5+metrics.tmAscent-11)*width+13]==sentinel,201);

    for (INT i=0;i<width*height;++i) pixels[i]=sentinel;
    const WCHAR missing[]={L'A',0xeeee},surrogate[]={L'A',0xd800};
    const RECT clip={0,0,14,14};
    const INT dx[]={16,16};
    CHECK(!TextOutW(dc,4,5,missing,2) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_IGNORELANGUAGE,NULL,surrogate,2,NULL,0) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_OPAQUE|ETO_CLIPPED|ETO_IGNORELANGUAGE,&clip,missing,2,NULL,0) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_IGNORELANGUAGE,NULL,actual,2,dx,0) &&
          !NtGdiExtTextOutW((HDC)foreign,4,5,ETO_IGNORELANGUAGE,NULL,actual,2,NULL,0) &&
          !NtGdiExtTextOutW((HDC)font,4,5,ETO_IGNORELANGUAGE,NULL,actual,2,NULL,0) &&
          !NtGdiExtTextOutW(dc,4,5,ETO_IGNORELANGUAGE,NULL,actual,2,NULL,65001) &&
          SetBkMode(dc,OPAQUE)==TRANSPARENT && !TextOutW(dc,4,5,actual,2),177);
    for (INT i=0;i<width*height;++i) CHECK(pixels[i]==sentinel,178);
    CHECK(SelectObject(dc,stock)==dib && NtGdiDeleteObjectApp(dib) &&
          SelectObject(dc,stock_font)==font && NtGdiDeleteObjectApp(font) && DeleteDC(dc),179);
    CHECK(!NtGdiExtTextOutW(dc,4,5,ETO_IGNORELANGUAGE,NULL,actual,2,NULL,0) &&
          SetBkColor(dc,RGB(1,2,3))==CLR_INVALID,180);
    return 42;
}

static int test_font(HDC dc,WCHAR mode,const WCHAR *cmd,const unsigned char *entries)
{
    const LOGFONTW request={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,
                            .lfUnderline=1,.lfFaceName=L"테스트 sANS"};
    HFONT font=CreateFontIndirectW(&request);
    CHECK(font && GetObjectType(font)==OBJ_FONT,110);
    if (mode=='h') return (DWORD)(ULONG_PTR)font;
    if (mode=='y') {
        ULONG_PTR value=0;
        for (cmd+=2;*cmd>='0' && *cmd<='9';++cmd) value=value*10+*cmd-'0';
        CHECK(value && !*cmd && (HFONT)value!=font && !NtGdiSelectFont(dc,(HFONT)value),111);
        CHECK(NtGdiDeleteObjectApp(font) && DeleteDC(dc),112);
        return 42;
    }
    TEXTMETRICW tm={.tmHeight=12345,.tmAscent=-7};
    CHECK(!GetTextFaceW(dc,0,NULL) && !GetTextMetricsW(dc,&tm) && tm.tmHeight==12345 && tm.tmAscent==-7 &&
          GetFontData(dc,0,0,NULL,0)==GDI_ERROR && !SelectObject(dc,font),113);
    DWORD count=123;
    CHECK(!AddFontMemResourceEx(authored_font,sizeof(authored_font)-4,NULL,&count) && count==123 &&
          !AddFontMemResourceEx(authored_font,sizeof(authored_font),(void *)(ULONG_PTR)1,&count) &&
          count==123 &&
          !AddFontMemResourceEx(authored_font,sizeof(authored_font),NULL,(DWORD *)(ULONG_PTR)0x7ffe0000),114);
    if (mode=='g' || mode=='u') CHECK(restrict_authored_cmap(mode=='u'),139);
    HANDLE resource=AddFontMemResourceEx(authored_font,sizeof(authored_font),NULL,&count);
    CHECK(resource && count==1 && !RemoveFontMemResourceEx((HANDLE)font),115);
    BYTE original[sizeof(authored_font)];
    volatile BYTE *clear=authored_font;
    for (unsigned i=0;i<sizeof(authored_font);++i) { original[i]=clear[i]; clear[i]=0; }

    HDC two=CreateCompatibleDC(dc),three=CreateCompatibleDC(NULL);
    HFONT stock=SelectObject(dc,font);
    CHECK(two && three && stock && stock!=font && LOWORD(stock)==45 &&
          GetObjectType(stock)==OBJ_FONT && SelectObject(two,font)==stock,116);
    int name_outcome=test_selected_face(dc);
    if (name_outcome!=42) return name_outcome;
    if (mode=='u') {
        WORD untouched=0x1234;
        CHECK(GetTextMetricsW(dc,&tm) && tm.tmHeight==23 &&
              GetGlyphIndicesW(dc,L"A",1,&untouched,GGI_MARK_NONEXISTING_GLYPHS)==GDI_ERROR &&
              untouched==0x1234 && RemoveFontMemResourceEx(resource) &&
              DeleteDC(dc) && DeleteDC(two) && DeleteDC(three) && NtGdiDeleteObjectApp(font),140);
        return 42;
    }
    int glyph_outcome=test_glyph_indices(dc,mode=='g');
    if (glyph_outcome!=42) return glyph_outcome;
    int bytes_outcome=test_owned_font_bytes(dc,original,sizeof(original));
    if (bytes_outcome!=42) return bytes_outcome;
    CHECK(GetTextMetricsW(dc,&tm) && tm.tmHeight==23 && tm.tmAscent==18 &&
          tm.tmDescent==5 && tm.tmInternalLeading==3 && tm.tmExternalLeading==0 &&
          tm.tmAveCharWidth==9 && tm.tmMaxCharWidth==11 && tm.tmWeight==400 &&
          tm.tmDigitizedAspectX==96 && tm.tmDigitizedAspectY==96 &&
          tm.tmFirstChar==32 && tm.tmLastChar==0xffff && tm.tmDefaultChar==31 &&
          tm.tmBreakChar==32 && !tm.tmItalic && tm.tmUnderlined==255 && !tm.tmStruckOut &&
          tm.tmCharSet==HANGEUL_CHARSET,117);
    CHECK(!GetTextMetricsW(two,NULL) &&
          !GetTextMetricsW(two,(TEXTMETRICW *)(ULONG_PTR)0x7ffe0000) &&
          !NtGdiSelectFont(dc,(HGDIOBJ)(ULONG_PTR)LOWORD(font)),118);
    LOGFONTW larger=request;
    larger.lfHeight=46;
    larger.lfCharSet=ANSI_CHARSET;
    larger.lfUnderline=0;
    larger.lfStrikeOut=1;
    HFONT second=CreateFontIndirectW(&larger);
    CHECK(second && SelectObject(three,second)==stock && GetTextMetricsW(three,&tm) &&
          tm.tmHeight==46 && tm.tmAscent==36 && tm.tmDescent==10 &&
          tm.tmAveCharWidth==17 && tm.tmMaxCharWidth==21 &&
          !tm.tmUnderlined && tm.tmStruckOut==255 && tm.tmCharSet==ANSI_CHARSET &&
          SelectObject(three,stock)==second && NtGdiDeleteObjectApp(second),122);
    CHECK(RemoveFontMemResourceEx(resource) && !RemoveFontMemResourceEx(resource) &&
          !SelectObject(three,font) && GetTextMetricsW(two,&tm) && tm.tmHeight==23,119);
    name_outcome=test_selected_face(two);
    if (name_outcome!=42) return name_outcome;
    glyph_outcome=test_glyph_indices(two,mode=='g');
    if (glyph_outcome!=42) return glyph_outcome; /* retained selected face after unregister */
    bytes_outcome=test_owned_font_bytes(two,original,sizeof(original));
    if (bytes_outcome!=42) return bytes_outcome; /* a retained DC has the exact retired face */
    CHECK(GetFontData(three,0,0,NULL,0)==GDI_ERROR,132);
    CHECK(NtGdiDeleteObjectApp(font) && entries[24*LOWORD(font)+14] &&
          SelectObject(dc,stock)==font && entries[24*LOWORD(font)+14] &&
          GetTextMetricsW(two,&tm) && tm.tmHeight==23 && !SelectObject(dc,font),120);
    tm.tmHeight=31337;
    CHECK(!GetTextMetricsW(dc,&tm) && tm.tmHeight==31337 &&
          SelectObject(two,stock)==font && !entries[24*LOWORD(font)+14] &&
          !NtGdiDeleteObjectApp(font) && !NtGdiSelectFont(two,font) &&
          GetFontData(two,0,0,NULL,0)==GDI_ERROR && NtGdiDeleteObjectApp(stock) &&
          DeleteDC(dc) && DeleteDC(two) && DeleteDC(three),121);
    WORD stale_output=0xa5a5;
    CHECK(GetGlyphIndicesW(dc,L"A",1,&stale_output,0)==GDI_ERROR && stale_output==0xa5a5,141);
    return 42;
}

int start(void)
{
    PPEB peb=(PPEB)(ULONG_PTR)__readgsqword(0x60);
    const WCHAR *cmd=peb->ProcessParameters->CommandLine.Buffer;
    while (*cmd && *cmd!='|') ++cmd;
    const WCHAR mode=*cmd=='|' ? cmd[1] : 0;
#ifdef EXECUTE_PROCESS_WORKER_TEST
    if (mode=='p') return *(void *const *)((const char *)peb+0xf8) ? 69 : 42;
#endif
    HDC foreign=NULL;
    HBITMAP foreign_bitmap=NULL;
    if (mode=='x') {
        ULONG_PTR dc_value=0, bitmap_value=0;
        for (cmd+=2; *cmd>='0' && *cmd<='9'; ++cmd) dc_value=dc_value*10+*cmd-'0';
        CHECK(*cmd==',',40);
        for (++cmd; *cmd>='0' && *cmd<='9'; ++cmd) bitmap_value=bitmap_value*10+*cmd-'0';
        foreign=(HDC)dc_value;
        foreign_bitmap=(HBITMAP)bitmap_value;
    }
    HDC dc=CreateCompatibleDC(NULL);
    CHECK(dc,1);
    if (mode=='e') return (DWORD)(ULONG_PTR)dc;
#ifdef EXECUTE_PROCESS_WORKER_TEST
    if (mode=='w') return test_worker(dc);
#endif
    CHECK(GetObjectType(dc)==OBJ_MEMDC && GetMapMode(dc)==MM_TEXT,2);
    HGDIOBJ stock=GetStockObject(20); /* pinned Wine DEFAULT_BITMAP */
    CHECK(stock && GetObjectType(stock)==OBJ_BITMAP && LOWORD(stock)==52,3);
    if (mode!='s') CHECK(GetCurrentObject(dc,OBJ_BITMAP)==stock,108);
    CHECK(!GetCurrentObject(dc,OBJ_PEN) && !GetCurrentObject(dc,OBJ_REGION) &&
          !GetCurrentObject((HDC)stock,OBJ_BITMAP) && !GetCurrentObject(NULL,OBJ_BITMAP) &&
          !NtGdiGetDCObject(dc,0x090000u) && /* NTGDI_OBJ_BITMAP is not the query selector. */
          !GetCurrentObject((HDC)(ULONG_PTR)LOWORD(dc),OBJ_BITMAP),109);
    const unsigned char *entries=*(void *const *)((const char *)peb+0xf8);
    if (mode=='t') return test_native_raster(dc,cmd);
    if (mode=='a' || mode=='l' || mode=='j' || mode=='z' || mode=='v') return test_native_outline(dc,mode);
    if (mode=='f' || mode=='g' || mode=='u' || mode=='h' || mode=='y') return test_font(dc,mode,cmd,entries);
    if (mode=='o') return test_bitmap_metadata(dc,stock);
    if (mode=='m' || mode=='k' || mode=='r') return test_section(dc,stock,mode,cmd,entries);
    if (mode=='s' || mode=='d') return test_dpi(dc,stock,entries,mode=='s' ? 2 : 1);
    void *table=(void *)entries;
    SIZE_T size=4096;
    ULONG old=0;
    CHECK(table && NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&table,&size,PAGE_READWRITE,&old)<0,4);
    DWORD foreign_data=0x11223344;
    WORD foreign_glyph=0xa5a5;
    GLYPHMETRICS foreign_outline={.gmBlackBoxX=777};
    WCHAR foreign_name=0x9669;
    const MAT2 identity={.eM11={.value=1},.eM22={.value=1}};
    CHECK(!foreign || (foreign!=dc && !CreateCompatibleDC(foreign) &&
          GetFontData(foreign,0,0,&foreign_data,sizeof(foreign_data))==GDI_ERROR &&
          GetGlyphIndicesW(foreign,L"A",1,&foreign_glyph,GGI_MARK_NONEXISTING_GLYPHS)==GDI_ERROR &&
          GetGlyphOutlineW(foreign,2,GGO_NATIVE|GGO_GLYPH_INDEX|GGO_UNHINTED,
                           &foreign_outline,0,NULL,&identity)==GDI_ERROR &&
          !GetTextFaceW(foreign,1,&foreign_name) && foreign_name==0x9669 &&
          foreign_data==0x11223344 && foreign_glyph==0xa5a5 && foreign_outline.gmBlackBoxX==777 &&
          !GetCurrentObject(foreign,OBJ_BITMAP) && !NtGdiDeleteObjectApp(foreign) && !entries[24*LOWORD(foreign)+14]),5);
    CHECK(!CreateCompatibleDC((HDC)(ULONG_PTR)0x1234) && NtGdiDeleteObjectApp(stock),6);
    HDC child=CreateCompatibleDC(dc);
    CHECK(child && child!=dc && GetObjectType(child)==OBJ_MEMDC && GetMapMode(child)==MM_TEXT,7);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,
        .biHeight=-2,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *pixels=NULL,*other_pixels=NULL;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    CHECK(dib && pixels && GetObjectType(dib)==OBJ_BITMAP,20);
    if (mode=='b') return (DWORD)(ULONG_PTR)dib;
    CHECK(!foreign_bitmap || (foreign_bitmap!=dib && !NtGdiSelectBitmap(dc,foreign_bitmap) &&
          !NtGdiDeleteObjectApp(foreign_bitmap) && !NtGdiExtGetObjectW(foreign_bitmap,0,NULL) &&
          !entries[24*LOWORD(foreign_bitmap)+14]),41);
    info.bmiHeader.biHeight=2;
    HBITMAP other=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,&other_pixels,NULL,0);
    CHECK(other && other!=dib && other_pixels && other_pixels!=pixels,21);
    DWORD *dst=pixels,*other_dst=other_pixels;
    CHECK(!dst[0] && !dst[5] && !other_dst[0] && !other_dst[5],22);
    dst[0]=0x11223344;
    dst[5]=0xaabbccdd;
    other_dst[0]=0xdeadbeef;
    CHECK(SelectObject(dc,dib)==stock && NtGdiSelectBitmap(dc,dib)==dib &&
          !NtGdiSelectBitmap(child,dib) && GetCurrentObject(dc,OBJ_BITMAP)==dib &&
          GetCurrentObject(child,OBJ_BITMAP)==stock,23);
    CHECK(dst[0]==0x11223344 && dst[5]==0xaabbccdd &&
          other_dst[0]==0xdeadbeef && !other_dst[5],24);
    CHECK(NtGdiDeleteObjectApp(dib) && entries[24*LOWORD(dib)+14] &&
          GetCurrentObject(dc,OBJ_BITMAP)==dib && dst[5]==0xaabbccdd,25);
    CHECK(SelectObject(dc,stock)==dib && !entries[24*LOWORD(dib)+14] &&
          GetCurrentObject(dc,OBJ_BITMAP)==stock && !NtGdiDeleteObjectApp(dib),26);
    SIZE_T released_size=4096;
    CHECK(NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&pixels,&released_size,PAGE_READWRITE,&old)<0,27);

    CHECK(SelectObject(child,other)==stock && NtGdiDeleteObjectApp(other) &&
          DeleteDC(child) && !entries[24*LOWORD(other)+14] &&
          !NtGdiDeleteObjectApp(other),28);
    child=CreateCompatibleDC(dc);
    CHECK(child,29);

    void *invalid=(void *)(ULONG_PTR)1;
    CHECK(!NtGdiCreateDIBSection(dc,NULL,0,&info,DIB_RGB_COLORS,0,0x10,0,&invalid) &&
          !invalid,30); /* Explicitly not the native DPI-scaled contract. */
    invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,(HANDLE)(ULONG_PTR)1,0) &&
          !invalid,31); /* A raw handle is not a valid local section. */
    info.bmiHeader.biHeight=0;
    invalid=(void *)(ULONG_PTR)1;
    CHECK(!CreateDIBSection(dc,&info,DIB_RGB_COLORS,&invalid,NULL,0) && !invalid,32);
    CHECK(DeleteDC(dc) && !entries[24*LOWORD(dc)+14] && !NtGdiDeleteObjectApp(dc) &&
          !CreateCompatibleDC(dc),8);
    HDC recycled=CreateCompatibleDC(child);
    CHECK(recycled && recycled!=dc && LOWORD(recycled)==LOWORD(dc) &&
          GetObjectType(recycled)==OBJ_MEMDC && GetCurrentObject(recycled,OBJ_BITMAP)==stock &&
          !GetCurrentObject(dc,OBJ_BITMAP) && !NtGdiDeleteObjectApp(dc),9);
    CHECK(DeleteDC(child) && DeleteDC(recycled) && !entries[24*LOWORD(recycled)+14],10);
    CHECK(GetStockObject(20)==stock && GetObjectType(stock)==OBJ_BITMAP,11);
    return 42;
}

#include <windows.h>

__declspec(dllimport) INT WINAPI GetDCDpiScaleValue(HDC);
#include <limits.h>

__declspec(dllimport) HDC DisplayDC(HWND,int,int,HMENU);
__declspec(dllimport) void *DisplayBits(HDC);
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
__declspec(dllimport) HMENU DisplayFreeDC(HDC);
__declspec(dllimport) HDC WINAPI ExecuteBorrowWindowDC(HWND);
__declspec(dllimport) BOOL WINAPI ExecuteReturnWindowDC(HWND,HDC);
__declspec(dllimport) void *WINAPI ExecuteWindowDCPixels(HWND,HDC,int,int);
__declspec(dllimport) DWORD WINAPI ExecuteGdiHandleCount(void);

static void require(BOOL ok, unsigned code)
{
    if (!ok) ExitProcess(code);
}
static BOOL inside(int x,int y,int l,int t,int r,int b)
{
    return x>=l && x<r && y>=t && y<b;
}
static void verify_region_paint(HDC dst, HBRUSH selected)
{
    HBRUSH fill=CreateSolidBrush(RGB(0x12,0x34,0x56));
    HRGN shape=CreateRectRgn(-2,0,7,7), hole=CreateRectRgn(2,2,5,5);
    HRGN clip=CreateRectRgn(1,1,8,8), empty=CreateRectRgn(0,0,0,0);
    require(fill && shape && hole && clip && empty,20);
    require(CombineRgn(shape,shape,hole,RGN_DIFF)==COMPLEXREGION &&
            CombineRgn(clip,clip,hole,RGN_DIFF)==COMPLEXREGION,21);
    require(DisplayResizeDC(dst,8,8) && SelectClipRgn(dst,clip)==COMPLEXREGION &&
            FillRgn(dst,shape,fill),22);

    DWORD *pixels=DisplayBits(dst);
    for (int y=0;y<8;y++)
        for (int x=0;x<8;x++)
            require(pixels[y*8+x]==(inside(x,y,1,1,7,7) && !inside(x,y,2,2,5,5) ?
                                   0xff563412u : 0),23);
    /* Invert only the intersection, including untouched black pixels, and
     * keep the hole and transparency of unrelated pixels. */
    require(SetRectRgn(hole,0,0,8,3) && InvertRgn(dst,hole),24);
    require(pixels[1*8+1]==0xffa9cbedu && pixels[1*8+7]==0xffffffffu &&
            pixels[2*8+2]==0 && pixels[0]==0,25);
    require(PaintRgn(dst,hole) && pixels[1*8+1]==0xff424242u &&
            pixels[1*8+7]==0xff424242u && pixels[2*8+2]==0,26);

    /* Exercise Wine's frame erosion on the outer box and around its hole,
     * then intersect the result with a fresh clip. */
    require(DisplayResizeDC(dst,8,8) && SetRectRgn(shape,0,0,8,8) &&
            SetRectRgn(hole,3,3,5,5) &&
            CombineRgn(shape,shape,hole,RGN_DIFF)==COMPLEXREGION &&
            SetRectRgn(clip,1,0,8,8) && SelectClipRgn(dst,clip)==SIMPLEREGION &&
            FrameRgn(dst,shape,fill,1,1),27);
    pixels=DisplayBits(dst);
    for (int y=0;y<8;y++)
        for (int x=0;x<8;x++) {
            BOOL hole_neighbor=(inside(x,y,3,2,5,3)||inside(x,y,3,5,5,6)||
                                inside(x,y,2,3,3,5)||inside(x,y,5,3,6,5));
            BOOL framed=x>0 && (x==7 || y==0 || y==7 || hole_neighbor);
            require(pixels[y*8+x]==(framed ? 0xff563412u : 0),28);
        }
    require(FillRgn(dst,empty,fill) && PaintRgn(dst,empty) && InvertRgn(dst,empty) &&
            !FrameRgn(dst,empty,fill,1,1) && !FrameRgn(dst,shape,fill,INT_MIN,1),29);
    require(!FillRgn(NULL,shape,fill) && !FillRgn(dst,NULL,fill) &&
            !FillRgn(dst,shape,(HBRUSH)shape) && !InvertRgn(dst,(HRGN)fill),30);
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION && PatBlt(dst,1,1,1,1,PATCOPY) &&
            pixels[1*8+1]==0xff424242u,31);
    require(SelectObject(dst,selected)==selected && DeleteObject(fill) &&
            DeleteObject(shape) && DeleteObject(hole) && DeleteObject(clip) &&
            DeleteObject(empty),32);
}
static void verify_memory_dib(HDC window, unsigned bpp, BOOL top_down)
{
    /* A 7-pixel indexed scanline has one padding byte.  Deliberately select
     * an RGB that is nearest to palette entry 1, not an exact match. */
    static struct { BITMAPINFOHEADER head; RGBQUAD colors[8]; } info;
    info.head=(BITMAPINFOHEADER){
        .biSize=sizeof(info.head),.biWidth=7,.biHeight=top_down ? -5 : 5,
        .biPlanes=1,.biBitCount=bpp,.biCompression=BI_RGB,.biClrUsed=bpp==8 ? 8 : 0
    };
    info.colors[1]=(RGBQUAD){0x30,0x20,0x0f,0};
    info.colors[5]=(RGBQUAD){0x20,0x70,0xe0,0};
    HDC memory=CreateCompatibleDC(NULL), second=CreateCompatibleDC(NULL);
    HBRUSH background=CreateSolidBrush(RGB(0x10,0x20,0x30));
    HBRUSH fill=CreateSolidBrush(RGB(0xe0,0x70,0x20));
    HRGN shape=CreateRectRgn(1,1,6,4), aux=CreateRectRgn(3,2,4,3);
    require(memory && second && background && fill && shape && aux &&
            !FillRgn(memory,shape,fill),33);
    BYTE *bits=(BYTE *)1;
    info.head.biCompression=BI_BITFIELDS;
    require(!CreateDIBSection(memory,(BITMAPINFO *)&info,DIB_RGB_COLORS,(void **)&bits,NULL,0) && !bits,34);
    info.head.biCompression=BI_RGB;
    HBITMAP bitmap=CreateDIBSection(memory,(BITMAPINFO *)&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    require(bitmap && bits,35);

    HGDIOBJ stock=SelectObject(memory,bitmap);
    RECT bounds;
    require(stock && SelectObject(memory,bitmap)==bitmap &&
            !SelectObject(second,bitmap) && !SelectObject(window,bitmap) &&
            GetClipBox(memory,&bounds)==SIMPLEREGION &&
            bounds.left==0 && bounds.top==0 && bounds.right==7 && bounds.bottom==5,36);
    unsigned stride=bpp==8 ? 8 : 28;
    for (unsigned i=0;i<stride*5;i++) bits[i]=0xa5;
    HGDIOBJ brush0=SelectObject(memory,background);
    require(brush0 && PatBlt(memory,0,0,8,6,PATCOPY) &&
            IntersectClipRect(memory,2,0,7,5)==SIMPLEREGION &&
            CombineRgn(shape,shape,aux,RGN_DIFF)==COMPLEXREGION &&
            FillRgn(memory,shape,fill),37);
    require(SetRectRgn(aux,4,1,5,2) && InvertRgn(memory,aux) &&
            SetRectRgn(aux,5,1,6,2) && PaintRgn(memory,aux) &&
            SetRectRgn(aux,2,4,6,5) && FrameRgn(memory,aux,fill,1,1),38);

    for (int y=0;y<5;y++) {
        BYTE *scan=bits+(top_down ? y : 4-y)*stride;
        for (int x=0;x<7;x++) {
            BOOL filled=(inside(x,y,2,1,6,4) && !(x==3 && y==2) && !(x==5 && y==1)) ||
                        inside(x,y,2,4,6,5);
            DWORD expected=bpp==8 ? (filled ? 5 : 1) : (filled ? 0x00e07020u : 0x00102030u);
            if (x==4 && y==1) expected^=bpp==8 ? 0xffu : 0xffffffffu;
            require((bpp==8 ? scan[x] : ((DWORD *)scan)[x])==expected,39);
        }
        if (bpp==8) require(scan[7]==0xa5,40);
    }
    RGBQUAD entry;
    require(GetDIBColorTable(memory,1,1,&entry)==(bpp==8 ? 1 : 0),41);
    if (bpp==8) require(entry.rgbRed==0x0f,47);

    require(DisplayResizeDC(window,8,8) && StretchBlt(window,0,0,7,5,memory,0,0,7,5,SRCCOPY),43);
    DWORD *pixels=DisplayBits(window);
    require(pixels[0]==(bpp==8 ? 0xff30200fu : 0xff302010u) &&
            pixels[2*8+4]==0xff2070e0u && pixels[2*8+3]==pixels[0],44);

    /* A deleted selected bitmap stays live until the drawing DC releases it. */
    require(DeleteObject(bitmap) && !SelectObject(second,bitmap) &&
            FillRgn(memory,aux,fill) && SelectObject(memory,stock)==bitmap &&
            !DeleteObject(bitmap) && !SelectObject(memory,bitmap),45);
    require(SelectObject(memory,brush0)==background && DeleteObject(background) &&
            DeleteObject(fill) && DeleteObject(shape) && DeleteObject(aux) &&
            DeleteDC(memory) && DeleteDC(second),46);
}
static HBITMAP create_copy_bitmap(HDC dc,int width,int height,UINT bpp,int palette_shift,void **bits)
{
    struct { BITMAPINFOHEADER header; RGBQUAD palette[256]; } info;
    info.header=(BITMAPINFOHEADER){.biSize=sizeof(info.header),.biWidth=width,.biHeight=height,
        .biPlanes=1,.biBitCount=bpp,.biCompression=BI_RGB};
    if (bpp==8)
        for (int i=0;i<256;i++) info.palette[i]=(RGBQUAD){0x90,0x40,(BYTE)(i+palette_shift),0};
    return CreateDIBSection(dc,(BITMAPINFO *)&info,DIB_RGB_COLORS,bits,NULL,0);
}
static DWORD copy_pattern(int x,int y,UINT bpp)
{
    DWORD index=1+x+9*y;
    return bpp==8 ? index : 0x80000000u|0x010101u*index;
}
static void verify_overlap(UINT bpp,BOOL top_down)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *pixels=NULL;
    HBITMAP bitmap=create_copy_bitmap(dc,6,top_down ? -5 : 5,bpp,0,&pixels);
    HGDIOBJ stock=SelectObject(dc,bitmap);
    require(dc && bitmap && pixels && stock,48);
    unsigned stride=bpp==8 ? 8 : 24;
    for (int pass=0;pass<3;pass++) {
        require(SelectClipRgn(dc,NULL)==SIMPLEREGION,49);
        for (int y=0;y<5;y++) {
            BYTE *row=(BYTE *)pixels+(top_down ? y : 4-y)*stride;
            for (int x=0;x<6;x++) {
                DWORD pixel=copy_pattern(x,y,bpp);
                if (bpp==8) row[x]=(BYTE)pixel;
                else ((DWORD *)row)[x]=pixel;
            }
            if (bpp==8) row[6]=row[7]=0xa5;
        }
        if (!pass)
            require(IntersectClipRect(dc,1,1,6,5)==SIMPLEREGION &&
                    ExcludeClipRect(dc,3,2,4,3)==COMPLEXREGION &&
                    BitBlt(dc,1,1,5,4,dc,0,0,SRCCOPY),50);
        else if (pass==1)
            require(StretchBlt(dc,0,0,6,4,dc,2,1,3,4,SRCCOPY),51);
        else
            require(BitBlt(dc,0,0,3,3,dc,-1,-1,SRCCOPY),52);
        for (int y=0;y<5;y++) {
            BYTE *row=(BYTE *)pixels+(top_down ? y : 4-y)*stride;
            for (int x=0;x<6;x++) {
                DWORD pixel=copy_pattern(x,y,bpp);
                if (!pass && x>=1 && y>=1 && !(x==3 && y==2)) pixel=copy_pattern(x-1,y-1,bpp);
                if (pass==1 && y<4) pixel=copy_pattern(2+x/2,1+y,bpp);
                if (pass==2 && x>=1 && x<3 && y>=1 && y<3) pixel=copy_pattern(x-1,y-1,bpp);
                require((bpp==8 ? row[x] : ((DWORD *)row)[x])==pixel,53+pass);
            }
            if (bpp==8) require(row[6]==0xa5 && row[7]==0xa5,56);
        }
    }
    require(SelectObject(dc,stock)==bitmap && DeleteObject(bitmap) && DeleteDC(dc),57);
}

static void verify_copy_formats(HDC window)
{
    HDC index0=CreateCompatibleDC(NULL), index1=CreateCompatibleDC(NULL), rgb=CreateCompatibleDC(NULL);
    BYTE *a=NULL,*b=NULL;
    DWORD *c=NULL;
    HBITMAP bmpA=create_copy_bitmap(index0,2,-2,8,0,(void **)&a);
    HBITMAP bmpB=create_copy_bitmap(index1,2,2,8,10,(void **)&b);
    HBITMAP bmpC=create_copy_bitmap(rgb,2,-2,32,0,(void **)&c);
    HGDIOBJ stockA=SelectObject(index0,bmpA), stockB=SelectObject(index1,bmpB), stockC=SelectObject(rgb,bmpC);
    require(index0 && index1 && rgb && bmpA && bmpB && bmpC && a && b && c && stockA && stockB && stockC,58);
    a[0]=10; a[1]=20; a[4]=30; a[5]=40;
    RECT box;
    require(IntersectClipRect(index0,0,0,0,0)!=ERROR &&
            GetClipBox(index0,&box)==NULLREGION &&
            BitBlt(index1,0,0,2,2,index0,0,0,SRCCOPY) &&
            b[4]==0 && b[5]==10 && b[0]==20 && b[1]==30,59);
    require(BitBlt(rgb,0,0,2,2,index1,0,0,SRCCOPY) &&
            c[0]==0x000a4090u && c[1]==0x00144090u && c[2]==0x001e4090u && c[3]==0x00284090u,60);
    c[0]=0x87634090u;
    require(SelectClipRgn(index0,NULL)==SIMPLEREGION &&
            BitBlt(index0,0,0,2,2,rgb,0,0,SRCCOPY) && a[0]==99 && a[1]==20 && a[4]==30 && a[5]==40,61);
    require(DisplayResizeDC(window,8,8) && BitBlt(window,0,0,2,2,index0,0,0,SRCCOPY),62);
    DWORD *display=DisplayBits(window);
    require(display[0]==0xff904063u && display[8]==0xff90401eu &&
            BitBlt(rgb,0,0,2,2,window,0,0,SRCCOPY) && c[0]==0x00634090u && c[2]==0x001e4090u,63);
    HBRUSH brush=CreateSolidBrush(RGB(0x12,0x63,0x97));
    HGDIOBJ prev=SelectObject(rgb,brush);
    require(brush && prev && BitBlt(rgb,0,0,1,1,index1,0,0,MERGECOPY) && c[0]==0x00024090u &&
            BitBlt(rgb,0,0,1,1,NULL,0,0,PATCOPY) && c[0]==0x00126397u &&
            c[1]==0x00144090u && SelectObject(rgb,prev)==brush && DeleteObject(brush),64);
    /* Convert source red 99 to index 89 in the destination palette before XOR. */
    b[4]=0x96;
    require(BitBlt(index1,0,0,1,1,index0,0,0,SRCINVERT) && b[4]==(0x96^89),66);
    require(SelectObject(index0,stockA)==bmpA && SelectObject(index1,stockB)==bmpB &&
            SelectObject(rgb,stockC)==bmpC && DeleteObject(bmpA) && DeleteObject(bmpB) &&
            DeleteObject(bmpC) && DeleteDC(index0) && DeleteDC(index1) && DeleteDC(rgb),65);
}
static void put_rop_pixel(void *row,UINT bpp,int x,DWORD value)
{
    if (bpp==8) ((BYTE *)row)[x]=(BYTE)value;
    else ((DWORD *)row)[x]=value;
}
static DWORD get_rop_pixel(const void *row,UINT bpp,int x)
{
    return bpp==8 ? ((const BYTE *)row)[x] : ((const DWORD *)row)[x];
}
static DWORD expected_rop(DWORD rop,DWORD src,DWORD dst)
{
    switch (rop) {
    case SRCAND: return src&dst;
    case SRCPAINT: return src|dst;
    case SRCINVERT: return src^dst;
    case NOTSRCCOPY: return ~src;
    case SRCERASE: return src&~dst;
    case NOTSRCERASE: return ~(src|dst);
    case MERGEPAINT: return ~src|dst;
    default: ExitProcess(67);
    }
}
static void verify_source_rops(UINT bpp)
{
    static const DWORD ops[]={SRCAND,SRCPAINT,SRCINVERT,NOTSRCCOPY,SRCERASE,NOTSRCERASE,MERGEPAINT};
    static const DWORD s[]={0x10203040u,0x87654321u,0x000000afu,0x70805e13u};
    static const DWORD d[]={0xfecadf11u,0xfeacf007u,0x89ab1003u,0xb0c9cdb5u};
    HDC src=CreateCompatibleDC(NULL), dst=CreateCompatibleDC(NULL);
    void *a=NULL,*b=NULL;
    HBITMAP bmpA=create_copy_bitmap(src,4,-2,bpp,0,&a), bmpB=create_copy_bitmap(dst,4,-2,bpp,0,&b);
    HGDIOBJ stockA=SelectObject(src,bmpA), stockB=SelectObject(dst,bmpB);
    DWORD mask=bpp==8 ? 0xffu : 0xffffffffu;
    require(src && dst && bmpA && bmpB && a && b && stockA && stockB,68);
    require(IntersectClipRect(dst,0,0,4,1)==SIMPLEREGION &&
            ExcludeClipRect(dst,2,0,3,1)==COMPLEXREGION,69);
    for (unsigned i=0;i<sizeof(ops)/sizeof(*ops);i++) {
        for (int x=0;x<8;x++) {
            put_rop_pixel(a,bpp,x,s[x%4]);
            put_rop_pixel(b,bpp,x,d[x%4]);
        }
        require(BitBlt(dst,0,0,4,2,src,0,0,ops[i]),70);
        for (int x=0;x<8;x++) {
            DWORD want=x>=4 || x==2 ? d[x%4] : expected_rop(ops[i],s[x],d[x]);
            require(get_rop_pixel(b,bpp,x)==(want&mask),71+i);
        }
    }

    /* A non-SRCCOPY ROP must snapshot aliased source pixels too. */
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION,78);
    for (int x=0;x<4;x++) put_rop_pixel(b,bpp,x,d[x]);
    require(BitBlt(dst,1,0,3,1,dst,0,0,SRCINVERT),79);
    for (int x=0;x<4;x++)
        require(get_rop_pixel(b,bpp,x)==((x ? d[x]^d[x-1] : d[x])&mask),80);
    require(PatBlt(dst,0,0,1,1,DSTINVERT) && get_rop_pixel(b,bpp,0)==(~d[0]&mask) &&
            BitBlt(dst,0,0,1,1,NULL,0,0,BLACKNESS) && !get_rop_pixel(b,bpp,0) &&
            BitBlt(dst,0,0,1,1,NULL,0,0,WHITENESS) && get_rop_pixel(b,bpp,0)==mask,81);
    require(SelectObject(src,stockA)==bmpA && SelectObject(dst,stockB)==bmpB &&
            DeleteObject(bmpA) && DeleteObject(bmpB) && DeleteDC(src) && DeleteDC(dst),82);
}
static void verify_pattern_brushes(void)
{
    HDC dst=CreateCompatibleDC(NULL), src=CreateCompatibleDC(NULL);
    BYTE *tile=NULL,*output=NULL;
    HBITMAP pattern=create_copy_bitmap(src,3,2,8,0,(void **)&tile);
    HBITMAP bmp=create_copy_bitmap(dst,6,-3,8,0,(void **)&output);
    HGDIOBJ stock=SelectObject(dst,bmp);
    require(src && dst && pattern && tile && bmp && output && stock,90);
    RGBQUAD swapped[2]={{0x90,0x40,2,0},{0x90,0x40,1,0}};
    require(SetDIBColorTable(dst,1,2,swapped)==2,90);
    tile[4]=1; tile[5]=2; tile[6]=1; /* top logical row of the bottom-up tile */
    tile[0]=2; tile[1]=1; tile[2]=2;
    HBRUSH brush=CreatePatternBrush(pattern);
    require(brush && !CreatePatternBrush((HBITMAP)brush) &&
            !CreatePatternBrush((HBITMAP)stock),91);
    tile[4]=tile[0]=0;
    require(DeleteObject(pattern),92); /* the brush must still use its snapshot */

    POINT origin={7,7};
    require(GetBrushOrgEx(dst,&origin) && origin.x==0 && origin.y==0 &&
            SetBrushOrgEx(dst,1,-1,&origin) && origin.x==0 && origin.y==0 &&
            GetBrushOrgEx(dst,&origin) && origin.x==1 && origin.y==-1 &&
            GetBrushOrgEx(src,&origin) && origin.x==0 && origin.y==0 &&
            !SetBrushOrgEx(NULL,0,0,NULL) && !GetBrushOrgEx(dst,NULL),93);
    HGDIOBJ old=SelectObject(dst,brush);
    require(old && DeleteObject(brush),94); /* selected pattern survives deferred delete */
    for (int i=0;i<24;i++) output[i]=0x99;
    require(IntersectClipRect(dst,1,0,6,3)==SIMPLEREGION &&
            ExcludeClipRect(dst,3,1,4,2)==COMPLEXREGION &&
            PatBlt(dst,-3,-2,9,5,PATCOPY),95);
    for (int y=0;y<3;y++) for (int x=0;x<8;x++) {
        unsigned want=(x==0 || x>=6 || (x==3 && y==1)) ? 0x99 :
            ((((y+1)%2)^((x-1)%3==1)) ? 1 : 2); /* destination palette swaps 1/2 */
        require(output[y*8+x]==want,96);
    }

    /* PATINVERT/PATCOPY via the source-independent BitBlt path use device
     * phase, including extreme signed origins and separated clip pieces. */
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION &&
            SetBrushOrgEx(dst,2147483647,(-2147483647-1),&origin) &&
            origin.x==1 && origin.y==-1 &&
            BitBlt(dst,0,0,1,1,NULL,0,0,PATINVERT) && output[0]==(0x99^2),97);
    HRGN rect=CreateRectRgn(0,0,1,1);
    require(rect && PaintRgn(dst,rect) && output[0]==2,98);
    require(SelectObject(dst,old)==brush && !DeleteObject(brush) &&
            DeleteObject(rect) && SelectObject(dst,stock)==bmp &&
            DeleteObject(bmp) && DeleteDC(dst) && DeleteDC(src),99);
}
static DWORD expected_ternary(DWORD rop,DWORD src,DWORD dst,DWORD pattern)
{
    switch (rop) {
    case MERGECOPY: return src&pattern;
    case PATPAINT: return dst|pattern|~src;
    case 0x00e20746: return (dst&~src)|(pattern&src); /* DSPDxax */
    default: ExitProcess(100);
    }
}

static void verify_ternary_rops(UINT bpp)
{
    static const DWORD ops[]={MERGECOPY,PATPAINT,0x00e20746};
    const DWORD m=bpp==8 ? 0xffu : 0xffffffffu;
    HDC from=CreateCompatibleDC(NULL), into=CreateCompatibleDC(NULL);
    void *s=NULL,*d=NULL,*p=NULL;
    HBITMAP in=create_copy_bitmap(from,6,-1,bpp,0x10,&s);
    HBITMAP out=create_copy_bitmap(into,6,1,bpp,0,&d);
    HBITMAP tile=create_copy_bitmap(NULL,2,-1,bpp,0x20,&p);
    HGDIOBJ prev_in=SelectObject(from,in),prev_out=SelectObject(into,out);
    require(from && into && in && out && tile && s && d && p && prev_in && prev_out,101);
    const DWORD srcword[]={0x0000000f,0x00000030,0x000000a5};
    for (int x=0;x<3;x++) put_rop_pixel(s,bpp,x,srcword[x]);
    put_rop_pixel(p,bpp,0,0x05);
    put_rop_pixel(p,bpp,1,0x06);
    HBRUSH brush=CreatePatternBrush(tile);
    HGDIOBJ previous=SelectObject(into,brush);
    const DWORD mapped_source=bpp==8 ? 0x10 : 0;
    const DWORD mapped_brush=bpp==8 ? 0x20 : 0;
    const DWORD background=0x80a0c055;
    require(brush && previous && DeleteObject(tile) &&
            SetBrushOrgEx(into,1,0,NULL) &&
            IntersectClipRect(into,1,0,6,1)==SIMPLEREGION &&
            ExcludeClipRect(into,3,0,4,1)==COMPLEXREGION,102);
    for (unsigned j=0;j<sizeof(ops)/sizeof(*ops);j++) {
        for (int x=0;x<6;x++) put_rop_pixel(d,bpp,x,background);
        require(StretchBlt(into,0,0,6,1,from,0,0,3,1,ops[j]),103+j);
        for (int x=0;x<6;x++) {
            DWORD want=x==0 || x==3 ? background : expected_ternary(ops[j],
                srcword[x/2]+mapped_source,background,0x05+((x-1)&1)+mapped_brush);
            require(get_rop_pixel(d,bpp,x)==(want&m),106+j);
        }
        require(!BitBlt(into,0,0,1,1,NULL,0,0,ops[j]),109);
    }

    /* Overlap must read the original pixel left of the destination, not a
     * pixel already changed by the same call. Brush phase is still unscaled. */
    require(SelectClipRgn(into,NULL)==SIMPLEREGION,110);
    const DWORD original[]={0x80808081,0x99f01123,0x2aabbc45,0x55ffa5a5,0x7e7f7e7f,0x89caaa02};
    for (int x=0;x<6;x++) put_rop_pixel(d,bpp,x,original[x]);
    require(BitBlt(into,1,0,5,1,into,0,0,PATPAINT),111);
    for (int x=0;x<6;x++) {
        DWORD want=x==0 ? original[x] : expected_ternary(PATPAINT,original[x-1],
            original[x],0x05+((x-1)&1)+mapped_brush);
        require(get_rop_pixel(d,bpp,x)==(want&m),112);
    }

    require(SelectObject(into,previous)==brush && DeleteObject(brush) &&
            SelectObject(into,prev_out)==out && SelectObject(from,prev_in)==in &&
            DeleteObject(out) && DeleteObject(in) && DeleteDC(into) && DeleteDC(from),113);
}

static COLORREF dib_index(WORD index) { return 0x10ff0000u|index; }

static void verify_pixels(void)
{
    HDC dc=CreateCompatibleDC(NULL), other=CreateCompatibleDC(NULL);
    void *indexed=NULL,*rgb=NULL;
    HBITMAP a=create_copy_bitmap(dc,3,2,8,0,&indexed);
    HBITMAP b=create_copy_bitmap(other,3,-2,32,0,&rgb);
    HGDIOBJ default_a=SelectObject(dc,a), default_b=SelectObject(other,b);
    require(dc && other && a && b && indexed && rgb && default_a && default_b,114);
    BYTE *rows=indexed;
    DWORD *pixels=rgb;
    rows[3]=rows[7]=0x5a;
    require(GetROP2(dc)==R2_COPYPEN && GetROP2(other)==R2_COPYPEN &&
            SetROP2(dc,R2_WHITE+1)==0 && GetROP2(dc)==R2_COPYPEN &&
            GetPixel(NULL,0,0)==CLR_INVALID && !SetPixelV(NULL,0,0,0) &&
            GetPixel(dc,3,0)==CLR_INVALID && GetPixel(dc,-1,0)==CLR_INVALID &&
            GetPixel(dc,0,(-2147483647-1))==CLR_INVALID,115);
    require(SetPixel(dc,1,0,RGB(15,0xc4,1))==RGB(15,0x40,0x90) &&
            rows[5]==15 && GetPixel(dc,1,0)==RGB(15,0x40,0x90) &&
            SetPixelV(dc,1,1,dib_index(99)) && rows[1]==99 &&
            GetPixel(dc,1,1)==RGB(99,0x40,0x90),116);

    require(IntersectClipRect(dc,0,0,3,2)==SIMPLEREGION &&
            ExcludeClipRect(dc,1,1,2,2)==COMPLEXREGION &&
            SetPixel(dc,1,1,dib_index(5))==RGB(5,0x40,0x90) && rows[1]==99 &&
            GetPixel(dc,1,1)==RGB(99,0x40,0x90) &&
            SetPixelV(dc,2147483647,2147483647,dib_index(55)),117);
    require(SetROP2(dc,R2_XORPEN)==R2_COPYPEN && GetROP2(other)==R2_COPYPEN &&
            SetPixel(dc,1,0,dib_index(99))==RGB(99,0x40,0x90) &&
            rows[5]==(15^99) && GetPixel(dc,1,0)==RGB(15^99,0x40,0x90) &&
            rows[3]==0x5a && rows[7]==0x5a,118);
    RGBQUAD replacement={0xba,0xbe,0x0a,0};
    require(SetDIBColorTable(dc,15^99,1,&replacement)==1 &&
            GetPixel(dc,1,0)==RGB(0x0a,0xbe,0xba),119);

    require(SetPixel(other,2,1,RGB(0x12,0x34,0x56))==RGB(0x12,0x34,0x56) &&
            pixels[5]==0x00123456 && pixels[2]==0 &&
            GetPixel(other,2,1)==RGB(0x12,0x34,0x56) &&
            SetROP2(other,R2_NOT)==R2_COPYPEN && SetPixelV(other,2,1,RGB(1,2,3)) &&
            pixels[5]==0xffedcba9u && GetPixel(other,2,1)==RGB(0xed,0xcb,0xa9),120);
    /* NOP must preserve even the compact window's initial transparent backing. */
    HDC window=DisplayDC((HWND)2,2,2,NULL);
    const DWORD *window_bits=DisplayBits(window);
    require(window && window_bits && !window_bits[0] && SetROP2(window,R2_NOP)==R2_COPYPEN &&
            SetPixelV(window,0,0,RGB(1,2,3)) && !window_bits[0] &&
            GetPixel(window,0,0)==RGB(0,0,0),122);
    DisplayFreeDC(window);
    require(SelectObject(dc,default_a)==a && SelectObject(other,default_b)==b &&
            DeleteObject(a) && DeleteObject(b) && DeleteDC(dc) && DeleteDC(other),121);
}
static void verify_strokes(UINT bpp)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *pixels=NULL;
    HBITMAP bitmap=create_copy_bitmap(dc,8,-8,bpp,0,&pixels);
    HGDIOBJ old=SelectObject(dc,bitmap);
    POINT p={-1,-1};
    require(dc && bitmap && pixels && old && GetCurrentPositionEx(dc,&p) && !p.x && !p.y,123);
    HPEN stroke=CreatePen(PS_SOLID,0,bpp==8 ? dib_index(7) : RGB(0x91,0x82,0x73));
    HPEN default_pen=SelectObject(dc,stroke);
    require(stroke && default_pen==GetStockObject(BLACK_PEN) && !DeleteObject(default_pen) &&
            !CreatePen(PS_DASH,1,0) && !CreatePen(PS_SOLID,2,0) &&
            DeleteObject(stroke),124);
    DWORD ink=bpp==8 ? 7 : 0x00918273;
    require(MoveToEx(dc,0,0,&p) && !p.x && !p.y && SetROP2(dc,R2_XORPEN)==R2_COPYPEN &&
            LineTo(dc,6,3) && GetCurrentPositionEx(dc,&p) && p.x==6 && p.y==3,125);
    for (int y=0;y<4;y++) for (int x=0;x<8;x++)
        require(get_rop_pixel(pixels,bpp,y*8+x)==(x<6 && y==x/2 ? ink : 0),126);

    /* Reversing the line swaps its excluded endpoint; disjoint clipping
     * preserves the original tie phase rather than starting a new line. */
    require(IntersectClipRect(dc,0,0,8,8)==SIMPLEREGION &&
            ExcludeClipRect(dc,3,1,4,2)==COMPLEXREGION && LineTo(dc,0,0),127);
    for (int y=0;y<4;y++) for (int x=0;x<8;x++) {
        BOOL forward=x<6 && y==x/2;
        BOOL reverse=x>=1 && x<=6 && y==x/2 && !(x==3 && y==1);
        require(get_rop_pixel(pixels,bpp,y*8+x)==(forward!=reverse ? ink : 0),128);
    }
    require(SelectClipRgn(dc,NULL)==SIMPLEREGION &&
            MoveToEx(dc,(-2147483647-1),7,NULL) && LineTo(dc,2147483647,7),129);
    for (int x=0;x<8;x++) require(get_rop_pixel(pixels,bpp,56+x)==ink,130);
    HPEN silent=GetStockObject(NULL_PEN);
    require(silent && SelectObject(dc,silent)==stroke && !DeleteObject(stroke) &&
            MoveToEx(dc,2,6,NULL) && LineTo(dc,3,6) && GetCurrentPositionEx(dc,&p) &&
            p.x==3 && p.y==6 && !get_rop_pixel(pixels,bpp,50) &&
            SelectObject(dc,default_pen)==silent && !DeleteObject(silent),131);
    require(SelectObject(dc,old)==bitmap && DeleteObject(bitmap) && DeleteDC(dc),132);
}
static void verify_closed_figures(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=create_copy_bitmap(dc,16,-16,32,0,&bits);
    HGDIOBJ previous=SelectObject(dc,bitmap);
    HPEN pen=CreatePen(PS_SOLID,1,RGB(255,0,0)),old=SelectObject(dc,pen);
    HBRUSH brush=SelectObject(dc,GetStockObject(WHITE_BRUSH));
    const COLORREF edge=RGB(255,0,0),white=RGB(255,255,255);
    const POINT points[]={{1,2},{10,2},{7,12},{3,11},{1,3},{6,2},{7,6},{12,4},{12,8}};
    const INT counts[]={5,4},bad[]={2,1},overflow[]={INT_MAX,2};
    POINT pos,path[16];
    BYTE type[16];

    require(dc && bits && bitmap && previous && old && brush && MoveToEx(dc,3,4,NULL) &&
            !Polygon(dc,points,1) && !PolyPolygon(dc,points,counts,0) &&
            !PolyPolygon(dc,points,bad,2) && !PolyPolygon(dc,points,overflow,2),361);
    require(Polygon(dc,points,5) && GetPixel(dc,1,2)==edge && GetPixel(dc,5,4)==white &&
            GetPixel(dc,7,12)==edge && GetPixel(dc,11,7)==0,362);
    const POINT rings[]={{1,1},{14,1},{14,14},{1,14},{5,5},{10,5},{10,10},{5,10}};
    const INT ring_counts[]={4,4};
    require(PatBlt(dc,0,0,16,16,BLACKNESS) && PolyPolygon(dc,rings,ring_counts,2) &&
            GetPixel(dc,3,3)==white && GetPixel(dc,5,7)==edge && GetPixel(dc,7,7)==0 &&
            SetPolyFillMode(dc,WINDING)==ALTERNATE && PolyPolygon(dc,rings,ring_counts,2) &&
            GetPixel(dc,7,7)==white,363);
    require(PatBlt(dc,0,0,16,16,BLACKNESS) && RoundRect(dc,1,2,14,12,6,8) &&
            GetPixel(dc,1,2)==0 && GetPixel(dc,3,2)==edge && GetPixel(dc,4,3)==white &&
            GetPixel(dc,1,7)==edge && GetPixel(dc,12,10)==edge && GetPixel(dc,13,11)==0,364);
    require(PatBlt(dc,0,0,16,16,BLACKNESS) && Ellipse(dc,1,2,14,12) &&
            GetPixel(dc,3,2)==0 && GetPixel(dc,6,2)==edge && GetPixel(dc,7,3)==white &&
            GetPixel(dc,1,7)==edge && GetPixel(dc,7,11)==edge && GetPixel(dc,14,7)==0 &&
            GetCurrentPositionEx(dc,&pos) && pos.x==3 && pos.y==4,365);
    require(BeginPath(dc) && PolyPolygon(dc,points,counts,2) && EndPath(dc) &&
            GetPath(dc,path,type,16)==9 && type[0]==PT_MOVETO && type[4]==(PT_LINETO|PT_CLOSEFIGURE) &&
            type[5]==PT_MOVETO && type[8]==(PT_LINETO|PT_CLOSEFIGURE) && AbortPath(dc),366);
    require(BeginPath(dc) && RoundRect(dc,1,2,14,12,6,8) && EndPath(dc) &&
            GetPath(dc,path,type,16)==16 && path[0].x==13 && path[0].y==6 &&
            type[4]==PT_LINETO && type[15]==(PT_BEZIERTO|PT_CLOSEFIGURE) && AbortPath(dc),367);
    require(BeginPath(dc) && Ellipse(dc,1,2,14,12) && EndPath(dc) &&
            GetPath(dc,path,type,16)==13 && path[0].x==13 && path[0].y==7 &&
            type[0]==PT_MOVETO && type[12]==(PT_BEZIERTO|PT_CLOSEFIGURE) && AbortPath(dc),368);
    SetLastError(0);
    require(!AngleArc(dc,7,7,0x80000000u,0,90) && GetLastError()==ERROR_INVALID_PARAMETER &&
            GetCurrentPositionEx(dc,&pos) && pos.x==3 && pos.y==4,370);
    require(PatBlt(dc,0,0,16,16,BLACKNESS) && AngleArc(dc,7,7,5,0,90) &&
            GetCurrentPositionEx(dc,&pos) && pos.x==7 && pos.y==2 &&
            GetPixel(dc,3,4)==edge && GetPixel(dc,12,7)==edge &&
            GetPixel(dc,7,2)==0 && GetPixel(dc,7,7)==0,371);
    require(MoveToEx(dc,3,4,NULL) && BeginPath(dc) && AngleArc(dc,7,7,5,0,-90) &&
            EndPath(dc) && GetPath(dc,path,type,16)==8 &&
            type[0]==PT_MOVETO && path[0].x==3 && path[0].y==4 &&
            type[1]==PT_LINETO && path[1].x==12 && path[1].y==7 &&
            type[2]==PT_BEZIERTO && path[2].x==12 && path[2].y==10 &&
            type[7]==PT_BEZIERTO && path[7].x==7 && path[7].y==12 &&
            GetCurrentPositionEx(dc,&pos) && pos.x==7 && pos.y==12 && AbortPath(dc),372);
    require(BeginPath(dc) && AngleArc(dc,7,7,5,0,450) && EndPath(dc) &&
            GetPath(dc,NULL,NULL,0)==26 && GetCurrentPositionEx(dc,&pos) &&
            pos.x==7 && pos.y==2 && AbortPath(dc),373);
    require(SelectObject(dc,brush) && SelectObject(dc,old)==pen && SelectObject(dc,previous)==bitmap &&
            DeleteObject(bitmap) && DeleteObject(pen) && DeleteDC(dc),369);
}

static void verify_paths(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bitmap=create_copy_bitmap(dc,16,-16,32,0,&bits);
    HGDIOBJ old=SelectObject(dc,bitmap);
    HPEN previous=SelectObject(dc,GetStockObject(DC_PEN));
    HBRUSH brush=CreateSolidBrush(RGB(20,128,110)),oldbrush=SelectObject(dc,brush);
    COLORREF ink=RGB(31,68,183);
    POINT pts[40],pos;
    BYTE flags[40];
    FLOAT limit=0;
    require(dc && bits && old && previous && oldbrush && !EndPath(dc) &&
            GetLastError()==ERROR_CAN_NOT_COMPLETE && SetDCPenColor(dc,ink)==0 &&
            GetDCPenColor(dc)==ink && SetArcDirection(dc,AD_CLOCKWISE)==AD_COUNTERCLOCKWISE &&
            GetArcDirection(dc)==AD_CLOCKWISE && SetMiterLimit(dc,4,&limit) && limit==10,301);
    require(BeginPath(dc) && MoveToEx(dc,2,2,NULL) && LineTo(dc,10,2) &&
            SaveDC(dc)==1 && LineTo(dc,15,1) && SetMiterLimit(dc,9,NULL) &&
            EndPath(dc) && GetPath(dc,NULL,NULL,0)==3 && RestoreDC(dc,-1) &&
            GetMiterLimit(dc,&limit) && limit==4 && GetPath(dc,NULL,NULL,0)==-1 &&
            LineTo(dc,10,10) && LineTo(dc,2,10) && CloseFigure(dc) && EndPath(dc),302);
    require(GetPath(dc,pts,flags,3)==-1 && GetPath(dc,pts,flags,4)==4 &&
            pts[1].x==10 && pts[1].y==2 && flags[0]==PT_MOVETO &&
            flags[3]==(PT_LINETO|PT_CLOSEFIGURE) && GetPixel(dc,2,2)==0,303);
    require(SetViewportOrgEx(dc,3,3,NULL) && StrokeAndFillPath(dc) &&
            SetViewportOrgEx(dc,0,0,NULL) && GetPath(dc,NULL,NULL,0)==-1 &&
            GetPixel(dc,2,2)==ink && GetPixel(dc,2,8)==ink && GetPixel(dc,10,6)==ink &&
            GetPixel(dc,5,5)==RGB(20,128,110) && GetPixel(dc,11,6)==0,304);
    const POINT curve[3]={{1,12},{14,12},{14,1}};
    require(BeginPath(dc) && MoveToEx(dc,1,1,NULL) && PolyBezierTo(dc,curve,3) &&
            GetCurrentPositionEx(dc,&pos) && pos.x==14 && pos.y==1 && EndPath(dc) &&
            GetPath(dc,pts,flags,40)==4 && flags[2]==PT_BEZIERTO &&
            FlattenPath(dc) && GetPath(dc,pts,flags,40)>3 && flags[1]==PT_LINETO &&
            StrokePath(dc) && GetPixel(dc,1,1)==ink,305);
    require(BeginPath(dc) && Rectangle(dc,3,3,14,14) && EndPath(dc) &&
            SelectClipPath(dc,RGN_COPY) && PtVisible(dc,5,5) && !PtVisible(dc,2,2) &&
            SelectClipRgn(dc,NULL) && BeginPath(dc) && Rectangle(dc,5,5,12,12) && EndPath(dc),306);
    HRGN region=PathToRegion(dc);
    require(region && PtInRegion(region,6,6) && !PtInRegion(region,4,6) && DeleteObject(region),307);
    LOGBRUSH stroke={BS_SOLID,ink,0};
    HPEN geometric=ExtCreatePen(PS_GEOMETRIC|PS_SOLID,1,&stroke,0,NULL);
    const POINT lines[]={{1,2},{13,5},{12,13},{7,1},{3,14},{14,9},{4,4},{0,4},{0,15},{15,0}};
    require(BeginPath(dc) && Polyline(dc,lines,ARRAYSIZE(lines)) && EndPath(dc) &&
            !WidenPath(dc) && GetLastError()==ERROR_CAN_NOT_COMPLETE &&
            geometric && SelectObject(dc,geometric)==GetStockObject(DC_PEN) &&
            WidenPath(dc) && PatBlt(dc,0,0,16,16,BLACKNESS) && CancelDC(dc),310);
    region=PathToRegion(dc);
    require(region && Polyline(dc,lines,ARRAYSIZE(lines)),311);
    for (int y=0;y<16;y++) for (int x=0;x<16;x++)
        require(!!PtInRegion(region,x,y)==(GetPixel(dc,x,y)==ink),312);
    require(DeleteObject(region) && SelectObject(dc,GetStockObject(DC_PEN))==geometric &&
            DeleteObject(geometric),313);
    WCHAR filename[MAX_PATH];
    DWORD length=0;
    require(!GetICMProfileW(dc,&length,NULL) && length>1 && length<=MAX_PATH &&
            GetLastError()==ERROR_INSUFFICIENT_BUFFER && GetICMProfileW(dc,&length,filename) &&
            filename[length-1]==0 && !CancelDC(NULL),314);
    require(BeginPath(dc) && MoveToEx(dc,0,0,NULL),308);
    for (int i=1;i<38;i++) require(LineTo(dc,i,i%4),308);
    require(EndPath(dc) && GetPath(dc,pts,flags,40)==38 && pts[37].x==37 && flags[37]==PT_LINETO &&
            AbortPath(dc) && !StrokePath(dc) && SelectObject(dc,oldbrush)==brush && DeleteObject(brush) &&
            SelectObject(dc,previous)==GetStockObject(DC_PEN) && SelectObject(dc,old)==bitmap &&
            DeleteObject(bitmap) && DeleteDC(dc),309);
}
static void verify_polylines(UINT bpp)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *storage=NULL;
    HBITMAP bmp=create_copy_bitmap(dc,8,8,bpp,0,&storage);
    HGDIOBJ stock=SelectObject(dc,bmp);
    COLORREF color=bpp==8 ? dib_index(23) : RGB(0x17,0x26,0x35);
    HPEN pen=CreatePen(PS_SOLID,1,color), old=SelectObject(dc,pen);
    POINT pos;
    const POINT shape[]={{1,1},{4,1},{4,4}};
    require(dc && bmp && storage && stock && pen && old && MoveToEx(dc,1,7,NULL) &&
            SetROP2(dc,R2_XORPEN)==R2_COPYPEN &&
            IntersectClipRect(dc,0,0,8,8)==SIMPLEREGION &&
            ExcludeClipRect(dc,4,2,5,3)==COMPLEXREGION &&
            Polyline(dc,shape,3) && GetCurrentPositionEx(dc,&pos) &&
            pos.x==1 && pos.y==7,133);
    const POINT continuation[]={{3,7},{3,5},{3,5},{6,5}};
    require(PolylineTo(dc,continuation,4) && GetCurrentPositionEx(dc,&pos) &&
            pos.x==6 && pos.y==5,134);
    const POINT groups[]={{0,0},{3,0},{7,3},{7,6}};
    const DWORD counts[]={2,2}, bad_counts[]={2,1}, overflow[]={2147483647u,2};
    require(PolyPolyline(dc,groups,counts,2) && GetCurrentPositionEx(dc,&pos) &&
            pos.x==6 && pos.y==5,135);
    /* Malformed later groups must not paint the already validated prefix. */
    require(!PolyPolyline(dc,groups,bad_counts,2) && !PolyPolyline(dc,groups,overflow,2) &&
            !Polyline(dc,NULL,2) && !Polyline(dc,shape,1) && !Polyline(dc,shape,-1) &&
            !PolylineTo(dc,continuation,0) && !PolylineTo(dc,NULL,1) &&
            GetCurrentPositionEx(dc,&pos) && pos.x==6 && pos.y==5,136);
    COLORREF ink=bpp==8 ? RGB(23,0x40,0x90) : color;
    COLORREF base=bpp==8 ? RGB(0,0x40,0x90) : RGB(0,0,0);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        BOOL drawn=(y==1 && x>=1 && x<=4) || (x==4 && y==3) ||
            (y==7 && x>=1 && x<=3) || (y==6 && x==3) || (y==5 && x>=3 && x<=5) ||
            (y==0 && x<3) || (x==7 && y>=3 && y<6);
        require(GetPixel(dc,x,y)==(drawn ? ink : base),137);
    }
    const POINT silent[]={{0,7}};
    require(SelectObject(dc,GetStockObject(NULL_PEN))==pen &&
            PolylineTo(dc,silent,1) && GetCurrentPositionEx(dc,&pos) &&
            pos.x==0 && pos.y==7 && GetPixel(dc,6,5)==base &&
            SelectObject(dc,old)==GetStockObject(NULL_PEN) && DeleteObject(pen) &&
            SelectObject(dc,stock)==bmp && DeleteObject(bmp) && DeleteDC(dc),138);
}
static void verify_rectangles(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    void *storage=NULL,*tile=NULL;
    HBITMAP bitmap=create_copy_bitmap(dc,8,-8,8,0,&storage);
    HBITMAP pattern=create_copy_bitmap(NULL,2,-1,8,0,&tile);
    HGDIOBJ stock=SelectObject(dc,bitmap);
    require(dc && bitmap && storage && pattern && tile && stock,139);
    BYTE *pixels=storage;
    ((BYTE *)tile)[0]=0x0a; ((BYTE *)tile)[1]=0x15;
    HBRUSH brush=CreatePatternBrush(pattern);
    HBRUSH old=SelectObject(dc,brush);
    HPEN pen=CreatePen(PS_SOLID,1,dib_index(0x0c)), old_pen=SelectObject(dc,pen);
    for (int i=0;i<64;i++) pixels[i]=0x06;
    require(brush && old && pen && old_pen && DeleteObject(pattern) &&
            SetBrushOrgEx(dc,1,-1,NULL) && MoveToEx(dc,3,3,NULL) &&
            SetROP2(dc,R2_XORPEN)==R2_COPYPEN &&
            IntersectClipRect(dc,0,0,8,8)==SIMPLEREGION &&
            ExcludeClipRect(dc,3,2,4,3)==COMPLEXREGION &&
            ExcludeClipRect(dc,6,4,7,5)==COMPLEXREGION &&
            Rectangle(dc,7,7,1,1) && Rectangle(dc,2,2,2,2),140);
    POINT cursor;
    require(GetCurrentPositionEx(dc,&cursor) && cursor.x==3 && cursor.y==3,141);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        BYTE want=0x06;
        if (inside(x,y,1,1,7,7) && !(x==3 && y==2) && !(x==6 && y==4))
            want^=x==1 || x==6 || y==1 || y==6 ? 0x0c : ((x-1)&1 ? 0x15 : 0x0a);
        require(pixels[y*8+x]==want,142);
    }

    /* Hollow suppresses the fill/PatBlt, with a real outline; a null pen
     * instead keeps just Wine's clipped brush interior. */
    HBRUSH hollow=GetStockObject(HOLLOW_BRUSH), black=GetStockObject(BLACK_BRUSH);
    HPEN silent=GetStockObject(NULL_PEN);
    require(hollow && hollow==GetStockObject(NULL_BRUSH) && black &&
            !DeleteObject(hollow) && !DeleteObject(black) &&
            SelectClipRgn(dc,NULL)==SIMPLEREGION &&
            SetROP2(dc,R2_COPYPEN)==R2_XORPEN &&
            SelectObject(dc,hollow)==brush && Rectangle(dc,0,0,4,4) &&
            PatBlt(dc,0,0,1,1,PATCOPY) && pixels[0]==0x0c &&
            pixels[2*8+2]==(0x06^0x15),143);
    require(SelectObject(dc,black)==hollow && SelectObject(dc,silent)==pen &&
            Rectangle(dc,0,0,4,4) && !pixels[0] && pixels[3]==0x0c &&
            !pixels[2*8+2] && pixels[3*8+3]==0x0c,144);
    require(SelectObject(dc,old)==black && SelectObject(dc,old_pen)==silent &&
            DeleteObject(pen) && DeleteObject(brush) && SelectObject(dc,stock)==bitmap &&
            DeleteObject(bitmap) && DeleteDC(dc),145);
}
static void verify_long_bitmaps(void)
{
    enum { width=65539 };
    HDC display=DisplayDC((HWND)3,width,2,(HMENU)7);
    HBITMAP ddb=CreateCompatibleBitmap(display,width,3);
    BITMAP bm;
    require(display && ddb && GetObjectW(ddb,sizeof(bm),&bm)==sizeof(bm) &&
            bm.bmWidth==width && bm.bmHeight==3 && bm.bmWidthBytes==width*4 &&
            DeleteObject(ddb),270);
    ddb=CreateBitmap(1,width,1,32,NULL);
    require(ddb && GetObjectW(ddb,sizeof(bm),&bm)==sizeof(bm) &&
            bm.bmWidth==1 && bm.bmHeight==width && DeleteObject(ddb),271);

    /* Exercise the paletted display fast path across multiple source blocks. */
    void *bits=NULL;
    HBITMAP dib=create_copy_bitmap(display,width,-2,8,0,&bits);
    HDC src=CreateCompatibleDC(display);
    HGDIOBJ saved=SelectObject(src,dib);
    require(dib && bits && src && saved,272);
    BYTE *row=bits;
    row[0]=12;
    row[16384]=29;
    row[width-1]=77;
    row[((width+3)&~3)+width-1]=139;
    require(BitBlt(display,0,0,width,2,src,0,0,SRCCOPY) &&
            GetPixel(display,0,0)==RGB(12,0x40,0x90) &&
            GetPixel(display,16384,0)==RGB(29,0x40,0x90) &&
            GetPixel(display,width-1,0)==RGB(77,0x40,0x90) &&
            GetPixel(display,width-1,1)==RGB(139,0x40,0x90),273);
    require(SelectObject(src,saved)==dib && DeleteObject(dib) && DeleteDC(src),274);

    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),width,-1,1,32,BI_RGB}};
    dib=CreateDIBSection(display,&info,DIB_RGB_COLORS,&bits,NULL,0);
    require(dib && bits,275);
    ((DWORD *)bits)[width-1]=0x123456;
    require(StretchDIBits(display,0,0,width,1,0,0,width,1,bits,&info,DIB_RGB_COLORS,SRCCOPY)==1 &&
            GetPixel(display,width-1,0)==RGB(0x12,0x34,0x56) && DeleteObject(dib),276);
    /* A wrapped scanline or image extent must fail before allocation. */
    info.bmiHeader.biWidth=INT_MAX/4+1;
    require(!CreateDIBSection(display,&info,DIB_RGB_COLORS,&bits,NULL,0) && !bits,277);
    info.bmiHeader.biWidth=65536;
    info.bmiHeader.biHeight=-16384;
    require(!CreateDIBSection(display,&info,DIB_RGB_COLORS,&bits,NULL,0) && !bits &&
            DisplayFreeDC(display)==(HMENU)7,278);
}
static void verify_compatible_bitmaps(void)
{
    HDC window=DisplayDC((HWND)2,8,8,NULL), dc=CreateCompatibleDC(window);
    HBITMAP ddb=CreateCompatibleBitmap(window,-3,2);
    HGDIOBJ stock=SelectObject(dc,ddb);
    BITMAP bm;
    DIBSECTION section;
    section.dsBmih.biSize=0xdecaf;
    require(window && dc && ddb && stock && !CreateCompatibleDC((HDC)ddb) &&
            CreateCompatibleBitmap(dc,0,2)==stock &&
            !CreateCompatibleBitmap((HDC)ddb,3,2) && !CreateCompatibleBitmap(window,INT_MAX,3) &&
            !CreateCompatibleBitmap(window,(-2147483647-1),3) &&
            GetObjectW(stock,sizeof(bm),&bm)==sizeof(bm) &&
            bm.bmWidth==1 && bm.bmHeight==1 && bm.bmBitsPixel==1 && !bm.bmBits,146);
    require(GetObjectW(ddb,0,NULL)==sizeof(bm) && !GetObjectA(ddb,sizeof(bm)-1,&bm) &&
            GetObjectA(ddb,sizeof(section),&section)==sizeof(bm) &&
            section.dsBm.bmWidth==3 && section.dsBm.bmHeight==2 &&
            section.dsBm.bmWidthBytes==12 && section.dsBm.bmPlanes==1 &&
            section.dsBm.bmBitsPixel==32 && !section.dsBm.bmBits &&
            section.dsBmih.biSize==0xdecaf,147);
    COLORREF color=RGB(0x68,0x24,0xac);
    require(SetPixelV(dc,2,1,color) && GetPixel(dc,2,1)==color &&
            BitBlt(window,4,4,3,2,dc,0,0,SRCCOPY) && GetPixel(window,6,5)==color &&
            GetPixel(window,5,5)==RGB(0,0,0),148);
    HBITMAP other_ddb=CreateCompatibleBitmap(dc,2,2);
    require(other_ddb && SelectObject(dc,other_ddb)==ddb &&
            GetPixel(dc,0,0)==RGB(0,0,0) && GetObjectW(other_ddb,sizeof(bm),&bm)==sizeof(bm) &&
            bm.bmBitsPixel==32 && !bm.bmBits && DeleteObject(ddb),149);

    /* A selected DIB makes a fresh DIB, copying its active palette but not pixels. */
    void *bits=NULL;
    HBITMAP source=create_copy_bitmap(dc,4,2,8,0,&bits);
    require(source && bits && SelectObject(dc,source)==other_ddb && DeleteObject(other_ddb),150);
    RGBQUAD palette={0xed,0xbe,0xac,0};
    require(SetDIBColorTable(dc,1,1,&palette)==1 && SetPixelV(dc,1,0,dib_index(1)),151);
    HBITMAP clone=CreateCompatibleBitmap(dc,3,-2);
    require(clone && GetObjectW(clone,sizeof(section),&section)==sizeof(section) &&
            section.dsBm.bmWidth==3 && section.dsBm.bmHeight==2 &&
            section.dsBm.bmWidthBytes==4 && section.dsBm.bmBitsPixel==8 &&
            section.dsBmih.biHeight==2 && section.dsBmih.biSizeImage==8 &&
            section.dsBmih.biClrUsed==256 && !section.dshSection &&
            section.dsBm.bmBits && section.dsBm.bmBits!=bits &&
            !((BYTE *)section.dsBm.bmBits)[1],152);
    BYTE *clone_bits=section.dsBm.bmBits;
    palette=(RGBQUAD){0x11,0x22,0x33,0};
    require(SetDIBColorTable(dc,1,1,&palette)==1 &&
            SelectObject(dc,clone)==source && DeleteObject(source) &&
            SetPixelV(dc,1,1,dib_index(1)) && clone_bits[5]==1 &&
            GetPixel(dc,1,1)==RGB(0xac,0xbe,0xed),153);
    require(SelectObject(dc,stock)==clone && !CreateCompatibleBitmap(dc,3,2) &&
            DeleteObject(clone) && DeleteDC(dc),154);
    DisplayFreeDC(window);
}
static void verify_mapping(void)
{
    HDC dc=CreateCompatibleDC(NULL), other=CreateCompatibleDC(NULL);
    void *bits=NULL;
    HBITMAP bmp=create_copy_bitmap(dc,8,-8,32,0,&bits);
    HGDIOBJ old_bmp=SelectObject(dc,bmp);
    SIZE prev;
    POINT org;
    require(dc && other && bmp && bits && old_bmp && GetMapMode(dc)==MM_TEXT &&
            !SetMapMode(dc,0) && !SetMapMode(dc,MM_ANISOTROPIC+1) &&
            !SetWindowExtEx(NULL,1,1,NULL) && !GetViewportOrgEx(dc,NULL) &&
            SetWindowExtEx(dc,0,0,&prev) && prev.cx==1 && prev.cy==1 &&
            GetWindowExtEx(dc,&prev) && prev.cx==1 && prev.cy==1,155);
    require(SetMapMode(dc,MM_ANISOTROPIC)==MM_TEXT &&
            SetWindowExtEx(dc,4,6,&prev) && prev.cx==1 && prev.cy==1 &&
            SetViewportExtEx(dc,10,-9,&prev) && prev.cx==1 && prev.cy==1 &&
            !SetViewportExtEx(dc,0,1,&prev) && prev.cx==10 && prev.cy==-9 &&
            GetViewportExtEx(dc,&prev) && prev.cx==10 && prev.cy==-9 &&
            SetWindowOrgEx(dc,3,4,&org) && !org.x && !org.y &&
            SetViewportOrgEx(dc,12,20,&org) && !org.x && !org.y &&
            GetWindowOrgEx(dc,&org) && org.x==3 && org.y==4 &&
            GetViewportOrgEx(dc,&org) && org.x==12 && org.y==20,156);
    POINT pts[]={{3,4},{5,6},{2,3},{4,5},{-2,18}};
    require(LPtoDP(dc,pts,5) && pts[0].x==12 && pts[0].y==20 &&
            pts[1].x==17 && pts[1].y==17 && pts[2].x==10 && pts[2].y==22 &&
            pts[3].x==15 && pts[3].y==19 && pts[4].x==0 && pts[4].y==-1,157);
    require(DPtoLP(dc,pts,5) && pts[2].x==2 && pts[2].y==3 &&
            pts[3].x==4 && pts[3].y==5 &&
            GetMapMode(other)==MM_TEXT && LPtoDP(other,pts,5) && pts[4].x==-2 && pts[4].y==18 &&
            !LPtoDP(dc,NULL,1) && !DPtoLP(dc,pts,-1) && LPtoDP(dc,NULL,0),158);
    POINT overflow[]={{3,4},{2147483647,1}};
    require(!LPtoDP(dc,overflow,2) && overflow[0].x==3 && overflow[0].y==4 &&
            overflow[1].x==2147483647 && overflow[1].y==1 &&
            SetMapMode(dc,MM_ANISOTROPIC)==MM_ANISOTROPIC &&
            GetViewportExtEx(dc,&prev) && prev.cx==10 && prev.cy==-9 &&
            SetWindowOrgEx(dc,0,0,NULL) && SetViewportOrgEx(dc,0,0,NULL),159);
    POINT inch={254,254};
    require(SetMapMode(dc,MM_LOMETRIC)==MM_ANISOTROPIC && LPtoDP(dc,&inch,1) &&
            inch.x==96 && inch.y==-96 &&
            SetMapMode(dc,MM_ISOTROPIC)==MM_LOMETRIC && SetWindowExtEx(dc,4,8,NULL) &&
            SetViewportExtEx(dc,20,-20,NULL) && GetViewportExtEx(dc,&prev) &&
            prev.cx==10 && prev.cy==-20,160);
    POINT iso={4,8};
    require(LPtoDP(dc,&iso,1) && iso.x==10 && iso.y==-20 &&
            SetMapMode(dc,MM_TEXT)==MM_ISOTROPIC &&
            SetMapMode(dc,MM_ANISOTROPIC)==MM_TEXT &&
            SetWindowExtEx(dc,2,2,NULL) && SetViewportExtEx(dc,4,2,NULL) &&
            SetViewportOrgEx(dc,1,0,NULL),161);
    RECT box;
    HRGN clip=CreateRectRgn(0,0,0,0);
    require(clip && IntersectClipRect(dc,1,1,3,4)==SIMPLEREGION &&
            ExcludeClipRect(dc,2,2,3,3)==COMPLEXREGION && GetClipBox(dc,&box)==COMPLEXREGION &&
            box.left==1 && box.top==1 && box.right==3 && box.bottom==4 &&
            GetClipRgn(dc,clip)==1 && PtInRegion(clip,3,1) && !PtInRegion(clip,5,2) &&
            PtVisible(dc,1,1) && !PtVisible(dc,2,2) &&
            RectVisible(dc,&(RECT){1,1,2,2}),162);
    COLORREF red=RGB(0x44,0x20,0x19), green=RGB(0x2b,0x55,0x13);
    HBRUSH fill=CreateSolidBrush(red), old_fill=SelectObject(dc,fill);
    HPEN pen=CreatePen(PS_SOLID,1,green), old_pen=SelectObject(dc,pen);
    require(fill && old_fill && pen && old_pen && PatBlt(dc,0,0,3,4,PATCOPY) &&
            GetPixel(dc,1,2)==red && GetPixel(dc,2,2)==RGB(0,0,0) &&
            SetPixelV(dc,2,1,green) && GetPixel(dc,2,1)==green &&
            MoveToEx(dc,1,3,NULL) && LineTo(dc,3,3) &&
            GetCurrentPositionEx(dc,&org) && org.x==3 && org.y==3,163);
    DWORD *pixels=bits;
    require(pixels[1*8+2]==0 && pixels[1*8+3]==0x00442019 &&
            pixels[1*8+5]==0x002b5513 && pixels[2*8+5]==0 &&
            pixels[3*8+3]==0x002b5513 && pixels[3*8+6]==0x002b5513 && !pixels[3*8+7] &&
            !StretchBlt(dc,0,0,1,1,dc,0,0,2,1,SRCCOPY) && !PaintRgn(dc,clip),164);
    require(SelectObject(dc,old_fill)==fill && SelectObject(dc,old_pen)==pen &&
            DeleteObject(fill) && DeleteObject(pen) && DeleteObject(clip) &&
            SelectObject(dc,old_bmp)==bmp && DeleteObject(bmp) && DeleteDC(dc) && DeleteDC(other),165);
}
static void verify_mapped_blits(void)
{
    HDC src=CreateCompatibleDC(NULL),dst=CreateCompatibleDC(NULL);
    void *source=NULL,*target=NULL;
    HBITMAP in=create_copy_bitmap(src,8,8,32,0,&source);
    HBITMAP out=create_copy_bitmap(dst,8,-8,32,0,&target);
    HGDIOBJ stock_src=SelectObject(src,in),stock_dst=SelectObject(dst,out);
    DWORD *a=source,*b=target;
    HRGN visible=CreateRectRgn(1,3,7,7),hole=CreateRectRgn(3,4,5,5);
    require(src && dst && in && out && a && b && stock_src && stock_dst && visible && hole,166);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        a[(7-y)*8+x]=copy_pattern(x,y,32);
        b[y*8+x]=0x00001122;
    }
    require(SetMapMode(src,MM_ANISOTROPIC)==MM_TEXT && SetWindowExtEx(src,2,2,NULL) &&
            SetViewportExtEx(src,-4,2,NULL) && SetViewportOrgEx(src,7,1,NULL) &&
            SetMapMode(dst,MM_ANISOTROPIC)==MM_TEXT && SetWindowExtEx(dst,2,2,NULL) &&
            SetViewportExtEx(dst,6,-4,NULL) && SetViewportOrgEx(dst,1,6,NULL) &&
            IntersectClipRect(src,0,0,0,0)!=ERROR &&
            CombineRgn(visible,visible,hole,RGN_DIFF)==COMPLEXREGION &&
            SelectClipRgn(dst,visible)==COMPLEXREGION &&
            StretchBlt(dst,0,0,2,2,src,1,0,2,2,SRCCOPY),167);
    /* Unequal x enlargement exercises Wine's center/tie sample, not a
     * simple floor from the increasing edge. Source app clip is ignored. */
    const int sx[]={5,5,4,3,3,2};
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        DWORD want=0x00001122;
        if (inside(x,y,1,3,7,7) && !(y==4 && x>=3 && x<5))
            want=copy_pattern(sx[x-1],y<5 ? 2 : 1,32);
        require(b[y*8+x]==want,168);
    }
    require(!StretchBlt(dst,0,0,1,2,src,1,0,2,2,SRCCOPY) &&
            !StretchBlt(dst,0,0,2,2,src,3,0,2,2,SRCCOPY) &&
            !BitBlt(dst,2147483647,0,1,1,src,0,0,SRCCOPY),169);

    /* Equal-size mirrored-device self blit writes into the original
     * source area in increasing physical order; its source must be staged. */
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION &&
            SetViewportExtEx(dst,-2,2,NULL) && SetViewportOrgEx(dst,7,0,NULL),170);
    for (int x=0;x<8;x++) b[8+x]=copy_pattern(x,1,32);
    require(BitBlt(dst,0,1,4,1,dst,1,1,SRCINVERT),171);
    for (int x=0;x<8;x++)
        require(b[8+x]==(x<4 ? copy_pattern(x,1,32) :
                        copy_pattern(x,1,32)^copy_pattern(x-1,1,32)),172);
    require(SelectObject(src,stock_src)==in && SelectObject(dst,stock_dst)==out &&
            DeleteObject(in) && DeleteObject(out) && DeleteObject(visible) && DeleteObject(hole) &&
            DeleteDC(src) && DeleteDC(dst),173);
}
static void verify_scan_deletion(UINT bpp)
{
    HDC src=CreateCompatibleDC(NULL),dst=CreateCompatibleDC(NULL);
    void *source=NULL,*target=NULL;
    HBITMAP in=create_copy_bitmap(src,8,8,bpp,0,&source);
    HBITMAP out=create_copy_bitmap(dst,8,-8,bpp,0,&target);
    HGDIOBJ stock_src=SelectObject(src,in),stock_dst=SelectObject(dst,out);
    require(src && dst && in && out && source && target && stock_src && stock_dst,174);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++)
        put_rop_pixel(source,bpp,(7-y)*8+x,copy_pattern(x,y,bpp));
    require(GetStretchBltMode(dst)==BLACKONWHITE && SetStretchBltMode(dst,0)==0 &&
            SetStretchBltMode(dst,HALFTONE+1)==0 && !SetStretchBltMode(NULL,COLORONCOLOR) &&
            SetStretchBltMode(dst,COLORONCOLOR)==BLACKONWHITE &&
            GetStretchBltMode(src)==BLACKONWHITE && GetStretchBltMode(dst)==COLORONCOLOR &&
            StretchBlt(dst,1,2,3,3,src,0,0,5,5,SRCCOPY),175);
    const int columns[]={1,2,4}, rows[]={0,2,3};
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        DWORD want=inside(x,y,1,2,4,5) ? copy_pattern(columns[x-1],rows[y-2],bpp) : 0;
        require(get_rop_pixel(target,bpp,y*8+x)==want,176);
    }
    /* The same COLORONCOLOR groups measured from reflected starts. */
    require(SetMapMode(src,MM_ANISOTROPIC)==MM_TEXT && SetViewportExtEx(src,-1,1,NULL) &&
            SetViewportOrgEx(src,5,1,NULL) && SetMapMode(dst,MM_ANISOTROPIC)==MM_TEXT &&
            SetViewportExtEx(dst,1,-1,NULL) && SetViewportOrgEx(dst,4,6,NULL) &&
            StretchBlt(dst,0,0,3,3,src,0,0,5,5,SRCCOPY),177);
    for (int y=4;y<=6;y++) for (int x=4;x<=6;x++)
        require(get_rop_pixel(target,bpp,y*8+x)==copy_pattern(5-columns[x-4],1+rows[6-y],bpp),178);

    require(SetStretchBltMode(dst,WHITEONBLACK)==COLORONCOLOR &&
            !StretchBlt(dst,0,0,3,3,src,0,0,5,5,SRCCOPY) &&
            SetStretchBltMode(dst,HALFTONE)==WHITEONBLACK &&
            !StretchBlt(dst,0,0,3,3,src,0,0,5,5,SRCCOPY) &&
            GetStretchBltMode(dst)==HALFTONE &&
            SelectObject(src,stock_src)==in && SelectObject(dst,stock_dst)==out &&
            DeleteObject(in) && DeleteObject(out) && DeleteDC(src) && DeleteDC(dst),179);
}
static void verify_partial_mapped_blits(void)
{
    HDC src=CreateCompatibleDC(NULL),dst=CreateCompatibleDC(NULL);
    void *source=NULL,*target=NULL;
    HBITMAP in=create_copy_bitmap(src,8,8,32,0,&source);
    HBITMAP out=create_copy_bitmap(dst,8,-8,32,0,&target);
    HGDIOBJ stock_src=SelectObject(src,in),stock_dst=SelectObject(dst,out);
    DWORD *a=source,*b=target, untouched=0x00061728;
    HRGN clip=CreateRectRgn(4,4,5,5);
    require(src && dst && in && out && a && b && stock_src && stock_dst && clip,180);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        a[(7-y)*8+x]=copy_pattern(x,y,32);
        b[y*8+x]=untouched;
    }

    /* Differently scaled logical extents map to the same signed 6x3
     * device spans. A source column lies before zero; do not stretch
     * the remaining columns or move the destination start. */
    require(SetMapMode(src,MM_ANISOTROPIC)==MM_TEXT && SetWindowExtEx(src,2,2,NULL) &&
            SetViewportExtEx(src,4,2,NULL) && SetViewportOrgEx(src,-1,1,NULL) &&
            SetMapMode(dst,MM_ANISOTROPIC)==MM_TEXT &&
            SetViewportExtEx(dst,3,1,NULL) && SetViewportOrgEx(dst,1,3,NULL) &&
            ExtSelectClipRgn(dst,clip,RGN_DIFF)==COMPLEXREGION &&
            StretchBlt(dst,0,0,2,3,src,0,0,3,3,SRCCOPY),181);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        DWORD want=inside(x,y,2,3,7,6) && !(x==4 && y==4) ? copy_pattern(x-2,y-2,32) : untouched;
        require(b[y*8+x]==want,182);
    }

    /* Both axes run backwards on both DCs: this is translation of the
     * common pixels, not opposite-sign mirroring or edge repetition. */
    for (int i=0;i<64;i++) b[i]=untouched;
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION &&
            SetViewportExtEx(src,-4,-2,NULL) && SetViewportOrgEx(src,9,8,NULL) &&
            SetViewportExtEx(dst,-3,-1,NULL) && SetViewportOrgEx(dst,7,6,NULL) &&
            StretchBlt(dst,0,0,2,3,src,0,0,3,3,SRCCOPY),183);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
        DWORD want=inside(x,y,2,4,6,6) ? copy_pattern(x+2,y+2,32) : untouched;
        require(b[y*8+x]==want,184);
    }
    require(SetViewportExtEx(dst,3,-1,NULL) && SetViewportOrgEx(dst,1,6,NULL) &&
            !StretchBlt(dst,0,0,2,3,src,0,0,3,3,SRCCOPY) &&
            !StretchBlt(dst,0,0,2,3,src,0,0,2,3,SRCCOPY) &&
            SetViewportOrgEx(src,20,20,NULL) &&
            StretchBlt(dst,0,0,2,3,src,0,0,3,3,SRCCOPY) && b[6*8+1]==untouched,185);

    /* Partial source and true aliasing: clips leave source x=0..3
     * and destination x=2..5, which must sample the old pixels. */
    require(SetViewportExtEx(dst,-1,1,NULL) && SetViewportOrgEx(dst,7,0,NULL),186);
    for (int x=0;x<8;x++) b[8+x]=copy_pattern(x,1,32);
    require(BitBlt(dst,2,1,5,1,dst,4,1,SRCCOPY),187);
    for (int x=0;x<8;x++)
        require(b[8+x]==copy_pattern(x>=2 && x<=5 ? x-2 : x,1,32),188);
    require(SelectObject(src,stock_src)==in && SelectObject(dst,stock_dst)==out &&
            DeleteObject(in) && DeleteObject(out) && DeleteObject(clip) &&
            DeleteDC(src) && DeleteDC(dst),189);
}
static void verify_dib_upload(void)
{
    DWORD *pixels;
    BITMAPINFO destination={{sizeof(BITMAPINFOHEADER),6,-6,1,32,BI_RGB}};
    HDC dc=CreateCompatibleDC(NULL);
    HBITMAP image=CreateDIBSection(dc,&destination,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    require(dc && image && pixels,460);
    HGDIOBJ old=SelectObject(dc,image);
    require(old && SetStretchBltMode(dc,COLORONCOLOR)>0,461);

    static const BYTE rgb24[]={255,0,0,255,255,255,0,0, 0,0,255,0,255,0,0,0};
    BITMAPINFO source={{sizeof(BITMAPINFOHEADER),2,2,1,24,BI_RGB}};
    HBITMAP initialized=CreateDIBitmap(dc,&source.bmiHeader,CBM_INIT,rgb24,&source,DIB_RGB_COLORS);
    require(initialized && SelectObject(dc,initialized)==image &&
            GetPixel(dc,0,0)==RGB(255,0,0) && GetPixel(dc,0,1)==RGB(0,0,255) &&
            SelectObject(dc,image)==initialized && DeleteObject(initialized),486);
    BITMAPINFOHEADER header=source.bmiHeader;
    header.biHeight=-2;
    HBITMAP empty=CreateDIBitmap(dc,&header,0,NULL,NULL,DIB_RGB_COLORS);
    BITMAP desc;
    require(empty && GetObjectW(empty,sizeof(desc),&desc)==sizeof(desc) &&
            desc.bmWidth==2 && desc.bmHeight==2 && DeleteObject(empty),487);
    header.biHeight=INT_MIN;
    require(!CreateDIBitmap(dc,&header,0,NULL,NULL,DIB_RGB_COLORS) &&
            !CreateDIBitmap(dc,&source.bmiHeader,CBM_INIT,NULL,&source,DIB_RGB_COLORS) &&
            !CreateDIBitmap(dc,NULL,0,NULL,NULL,DIB_RGB_COLORS),488);
    HBRUSH brush=CreateSolidBrush(RGB(20,30,40));
    require(brush && UnrealizeObject(brush) && DeleteObject(brush) &&
            !UnrealizeObject(brush) && !UnrealizeObject(NULL),489);

    void *upload=NULL;
    HBITMAP standalone=create_copy_bitmap(dc,2,-2,32,0,&upload);
    DWORD *data=upload;
    require(standalone && SetDIBits(dc,standalone,0,2,rgb24,&source,DIB_RGB_COLORS)==2 &&
            data[0]==0xff0000 && data[1]==0x00ff00 && data[2]==0x0000ff && data[3]==0xffffff,471);
    source.bmiHeader.biHeight=-2;
    require(SetDIBits(dc,standalone,0,2,rgb24,&source,DIB_RGB_COLORS)==2 &&
            data[0]==0x0000ff && data[1]==0xffffff && data[2]==0xff0000 && data[3]==0x00ff00,472);
    source.bmiHeader.biHeight=2;
    require(SetDIBits(dc,standalone,1,1,rgb24+8,&source,DIB_RGB_COLORS)==1 &&
            data[0]==0xff0000 && data[1]==0x00ff00 && data[2]==0xff0000 && data[3]==0x00ff00 &&
            !SetDIBits(dc,standalone,2,1,rgb24,&source,DIB_RGB_COLORS) && DeleteObject(standalone),473);
    require(StretchDIBits(dc,0,0,4,4,0,0,2,2,rgb24,&source,DIB_RGB_COLORS,SRCCOPY)==2 &&
            pixels[0]==0xff0000 && pixels[3]==0x00ff00 && pixels[18]==0x0000ff && pixels[21]==0xffffff,462);
    require(SetDIBitsToDevice(dc,4,0,2,2,0,0,1,1,rgb24+8,&source,DIB_RGB_COLORS)==1 &&
            pixels[4]==0xff0000 && pixels[5]==0x00ff00 && !pixels[10] && !pixels[11],463);
    require(SetDIBitsToDevice(dc,4,0,2,2,0,0,0,1,rgb24,&source,DIB_RGB_COLORS)==1 &&
            pixels[10]==0x0000ff && pixels[11]==0xffffff,464);

    struct { BITMAPINFOHEADER header; DWORD masks[3]; } bitfields={
        {sizeof(BITMAPINFOHEADER),2,-1,1,16,BI_BITFIELDS}, {0xf800,0x07e0,0x001f}
    };
    const WORD rgb16[]={0xf800,0x07e0};
    require(StretchDIBits(dc,0,4,2,1,0,0,2,1,rgb16,(BITMAPINFO *)&bitfields,DIB_RGB_COLORS,SRCCOPY)==1 &&
            pixels[24]==0xff0000 && pixels[25]==0x00ff00,465);
    struct { BITMAPINFOHEADER header; RGBQUAD colors[2]; } indexed={
        {sizeof(BITMAPINFOHEADER),2,-1,1,1,BI_RGB}, {{0x22,0x11,0x77,0},{0x99,0x88,0x33,0}}
    };
    const BYTE indices[]={0x40,0,0,0};
    require(IntersectClipRect(dc,1,5,2,6)!=ERROR &&
            SetDIBitsToDevice(dc,0,5,2,1,0,0,0,1,indices,(BITMAPINFO *)&indexed,DIB_RGB_COLORS)==1 &&
            !pixels[30] && pixels[31]==0x338899,466);
    SelectClipRgn(dc,NULL);
    require(!SetDIBitsToDevice(dc,0,0,2,2,0,0,2,1,rgb24,&source,DIB_RGB_COLORS) &&
            !StretchDIBits(dc,0,0,2,2,0,0,2,2,rgb24,&source,DIB_PAL_COLORS,SRCCOPY) &&
            GetLastError()==ERROR_INVALID_PARAMETER,467);
    require(SelectObject(dc,old)==image && DeleteObject(image) && DeleteDC(dc),468);
}

static void verify_dib_readback(void)
{
    HDC display=DisplayDC((HWND)2,8,8,NULL),dc=CreateCompatibleDC(display);
    DWORD pixels[]={0x123456,0x6789ab,0x234567,0x789abc};
    HBITMAP rgb=CreateBitmap(2,2,1,32,pixels);
    pixels[0]=0;
    HGDIOBJ original=SelectObject(dc,rgb);
    require(rgb && original && GetPixel(dc,0,0)==RGB(0x12,0x34,0x56) &&
            GetPixel(dc,1,1)==RGB(0x78,0x9a,0xbc) && SelectObject(dc,original)==rgb && DeleteObject(rgb),211);
    const WORD rows[]={0x0080,0x8000};
    BITMAP desc;
    HBITMAP mono=CreateBitmap(9,2,1,1,rows);
    BITMAPINFO readback={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=9,
        .biHeight=-2,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD expanded[18];
    require(mono && GetObjectW(mono,sizeof(desc),&desc)==sizeof(desc) &&
            desc.bmWidthBytes==2 && desc.bmBitsPixel==1 && !desc.bmBits &&
            GetDIBits(display,mono,0,2,expanded,&readback,DIB_RGB_COLORS)==2 &&
            expanded[0]==0xffffff && expanded[9]==0 && expanded[17]==0xffffff && DeleteObject(mono),212);
    HBITMAP ddb=CreateCompatibleBitmap(display,3,4);
    HGDIOBJ stock=SelectObject(dc,ddb);
    struct { BITMAPINFOHEADER header; RGBQUAD table[256]; } info;
    info.header=(BITMAPINFOHEADER){.biSize=sizeof(info.header)};
    info.table[0]=(RGBQUAD){0x7e,0x7e,0x7e,0x7e};
    info.table[3]=(RGBQUAD){0,0,0,0};
    require(display && dc && ddb && stock &&
            GetDIBits(display,ddb,0,0,NULL,(BITMAPINFO *)&info,DIB_RGB_COLORS)==4 &&
            info.header.biWidth==3 && info.header.biHeight==4 && info.header.biPlanes==1 &&
            info.header.biCompression==BI_BITFIELDS && info.header.biBitCount==32 &&
            info.header.biSizeImage==48 && info.table[0].rgbRed==0x7e,190);

    for (int y=0;y<4;y++) for (int x=0;x<3;x++)
        require(SetPixelV(dc,x,y,RGB(40+10*x,61+7*y,100+10*y+x)),191);
    DWORD data[12];
    for (int i=0;i<12;i++) data[i]=0xaaaaaaaa;
    require(GetDIBits(display,ddb,1,2,data,(BITMAPINFO *)&info,DIB_RGB_COLORS)==2 &&
            info.header.biHeight==4 && info.header.biSizeImage==48,192);
    for (int i=0;i<6;i++) {
        int x=i%3,y=2-i/3;
        DWORD want=((40+10*x)<<16)|((61+7*y)<<8)|(100+10*y+x);
        require(data[i]==want,193);
    }
    const BYTE *masks=(BYTE *)info.table;
    require(masks[0]==0 && masks[1]==0 && masks[2]==0xff &&
            masks[4]==0 && masks[5]==0xff && masks[8]==0xff && masks[12]==0 &&
            data[6]==0xaaaaaaaa && data[11]==0xaaaaaaaa,194);
    info.header.biHeight=-4;
    info.header.biCompression=BI_RGB;
    require(GetDIBits(display,ddb,1,2,data,(BITMAPINFO *)&info,DIB_RGB_COLORS)==2 &&
            info.header.biHeight==-4 && info.header.biSizeImage==48 &&
            data[0]==0x0028446e && data[3]==0x00284b78 &&
            GetDIBits(display,ddb,4,3,data,(BITMAPINFO *)&info,DIB_RGB_COLORS)==1 &&
            data[6]==0xaaaaaaaa,195);

    void *bits=NULL;
    HBITMAP indexed=create_copy_bitmap(dc,3,-4,8,0,&bits);
    require(indexed && bits && SelectObject(dc,indexed)==ddb && DeleteObject(ddb),196);
    BYTE *input=bits,*raw=(BYTE *)data;
    for (int y=0;y<4;y++) {
        for (int x=0;x<3;x++) input[y*4+x]=x+4*y;
        input[y*4+3]=0x7f;
    }
    RGBQUAD vivid={0x11,0xab,0xde,0};
    require(SetDIBColorTable(dc,6,1,&vivid)==1,197);
    info.header=(BITMAPINFOHEADER){
        .biSize=sizeof(info.header),.biWidth=3,.biHeight=-3,.biPlanes=1,.biBitCount=8,.biCompression=BI_RGB,
    };
    for (int i=0;i<12;i++) data[i]=0xaaaaaaaa;
    require(GetDIBits(display,indexed,0,3,raw,(BITMAPINFO *)&info,DIB_RGB_COLORS)==3 &&
            info.header.biSizeImage==12 && info.header.biClrUsed==0 &&
            info.table[6].rgbRed==0xde && info.table[6].rgbGreen==0xab && info.table[6].rgbBlue==0x11 &&
            raw[4]==4 && raw[5]==5 && raw[6]==6 && !raw[7] && raw[8]==8 && !raw[11] && raw[12]==0xaa &&
            !GetDIBits(display,indexed,0,2,bits,(BITMAPINFO *)&info,DIB_RGB_COLORS) && input[3]==0x7f,198);
    info.header.biBitCount=24;
    info.header.biHeight=-4;
    require(GetDIBits(display,indexed,1,2,raw,(BITMAPINFO *)&info,DIB_RGB_COLORS)==2 &&
            info.header.biSizeImage==48 && raw[6]==0x11 && raw[7]==0xab && raw[8]==0xde &&
            !raw[9] && !raw[10] && !raw[11] && raw[12]==0x90 && raw[14]==8 &&
            raw[24]==0xaa && !GetDIBits(NULL,indexed,0,0,NULL,(BITMAPINFO *)&info,DIB_RGB_COLORS),199);
    info.header.biWidth=4;
    require(!GetDIBits(display,indexed,0,2,raw,(BITMAPINFO *)&info,DIB_RGB_COLORS) &&
            SelectObject(dc,stock)==indexed && DeleteObject(indexed) && DeleteDC(dc),200);
    DisplayFreeDC(display);
}
static void verify_background_mode(void)
{
    HDC dst=DisplayDC((HWND)(UINT_PTR)45,8,8,NULL);
    HDC memory=CreateCompatibleDC(NULL);
    HBRUSH hatch=CreateHatchBrush(HS_HORIZONTAL,RGB(140,60,20));
    HBRUSH base=CreateSolidBrush(RGB(5,20,80));
    require(dst && memory && hatch && base,220);
    require(GetLayout(dst)==0 && GetLayout(memory)==0 && GetBkMode(dst)==OPAQUE &&
            GetBkMode(memory)==OPAQUE,221);
    HGDIOBJ previous=SelectObject(dst,base);
    require(previous && PatBlt(dst,0,0,8,8,PATCOPY) &&
            SelectObject(dst,hatch)==base && SetBrushOrgEx(dst,0,1,NULL),222);
    require(SetBkMode(dst,TRANSPARENT)==OPAQUE && GetBkMode(dst)==TRANSPARENT &&
            GetBkMode(memory)==OPAQUE,223);
    SetLastError(0);
    require(!SetBkMode(dst,3) && GetLastError()==ERROR_INVALID_PARAMETER && GetBkMode(dst)==TRANSPARENT,224);
    require(PatBlt(dst,0,0,8,8,PATCOPY),225);
    const DWORD *pixels=DisplayBits(dst);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++)
        require(pixels[y*8+x]==(y==4 ? 0xff143c8cu : 0xff501405u),226);
    require(SetBkMode(dst,OPAQUE)==TRANSPARENT && PatBlt(dst,0,0,8,8,PATCOPY),227);
    for (int y=0;y<8;y++) for (int x=0;x<8;x++)
        require(pixels[y*8+x]==(y==4 ? 0xff143c8cu : 0xffffffffu),228);
    require(SetMapMode(memory,MM_ANISOTROPIC)==MM_TEXT && SetViewportExtEx(memory,-2,1,NULL) &&
            GetLayout(memory)==0,229); /* Mapping reflection is not layout. */
    SetLastError(0);
    require(GetLayout((HDC)hatch)==GDI_ERROR && GetLastError()==ERROR_INVALID_HANDLE,230);
    SetLastError(0);
    require(GetBkMode(NULL)==0 && GetLastError()==ERROR_INVALID_HANDLE &&
            !CreateHatchBrush(7,RGB(0,0,0)),233);
    require(SelectObject(dst,previous)==hatch && DeleteObject(hatch) && DeleteObject(base) &&
            DeleteDC(memory),231);
    DisplayFreeDC(dst);
    require(GetLayout(dst)==GDI_ERROR,232);
    SetLastError(0);
    require(SetBkMode(dst,TRANSPARENT)==0 && GetLastError()==ERROR_INVALID_HANDLE &&
            GetBkMode(dst)==0,234);
}

static void verify_graphics_mode(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    HBRUSH brush=CreateSolidBrush(RGB(1,2,3));
    require(dc && brush,245);
    SetLastError(0x4321);
    require(GetGraphicsMode(dc)==GM_COMPATIBLE && GetLastError()==0x4321 &&
            SetMapMode(dc,MM_ANISOTROPIC)==MM_TEXT &&
            SetWindowExtEx(dc,2,3,NULL) && SetViewportExtEx(dc,-4,5,NULL) &&
            GetGraphicsMode(dc)==GM_COMPATIBLE,246);
    const HDC invalid[]={NULL,(HDC)brush,(HDC)(ULONG_PTR)0x89abcdefu};
    for (UINT i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        SetLastError(0x4321);
        require(GetGraphicsMode(invalid[i])==0 && GetLastError()==ERROR_INVALID_HANDLE,247);
    }
    require(DeleteDC(dc),248);
    HDC replacement=CreateCompatibleDC(NULL);
    require(replacement && replacement!=dc,249);
    SetLastError(0x4321);
    require(GetGraphicsMode(dc)==0 && GetLastError()==ERROR_INVALID_HANDLE &&
            GetGraphicsMode(replacement)==GM_COMPATIBLE &&
            DeleteDC(replacement) && DeleteObject(brush),250);
}
static void verify_dc_dpi_scale(void)
{
    HDC dc=CreateCompatibleDC(NULL),related=CreateCompatibleDC(dc);
    HBRUSH unrelated=CreateSolidBrush(RGB(1,2,3));
    POINT logical={5,4};
    require(dc && related && unrelated && GetDCDpiScaleValue(NULL)==1 &&
            GetDCDpiScaleValue(dc)==1 && GetDCDpiScaleValue(related)==1 &&
            GetDCDpiScaleValue((HDC)unrelated)==0 &&
            GetDCDpiScaleValue((HDC)(ULONG_PTR)0x89abcdefu)==0,242);
    require(GetDeviceCaps(dc,LOGPIXELSX)==96 && GetDeviceCaps(dc,LOGPIXELSY)==96 &&
            SetMapMode(dc,MM_ANISOTROPIC)==MM_TEXT &&
            SetWindowExtEx(dc,2,2,NULL) && SetViewportExtEx(dc,6,-4,NULL) &&
            LPtoDP(dc,&logical,1) && logical.x==15 && logical.y==-8 &&
            GetDCDpiScaleValue(dc)==1 && GetDCDpiScaleValue(related)==1,243);
    require(DeleteObject(unrelated) && DeleteDC(dc) && GetDCDpiScaleValue(dc)==0 &&
            GetDCDpiScaleValue(related)==1 && DeleteDC(related) &&
            GetDCDpiScaleValue(related)==0,244);
}
static void verify_borrowed_dc_resize(void)
{
    HWND hwnd=(HWND)3;
    DWORD handles=ExecuteGdiHandleCount();
    HDC owner=DisplayDC(hwnd,2,3,(HMENU)4);
    HDC first=ExecuteBorrowWindowDC(hwnd),second=ExecuteBorrowWindowDC(hwnd);
    COLORREF red=RGB(255,0,0),green=RGB(0,255,0);
    require(owner && first && second && first!=second &&
            SetPixelV(first,1,2,red) && GetPixel(second,1,2)==red &&
            SetTextColor(first,red)!=CLR_INVALID,245);
    /* A presenter may still be reading its previous raster when the owner
     * resizes. Pin it through the resize and use a second DC to draw. */
    DWORD *pinned=ExecuteWindowDCPixels(hwnd,second,2,3);
    require(pinned && !DisplayResizeDC(owner,0,1) && GetPixel(owner,1,2)==red &&
            DisplayResizeDC(owner,7,5) && !ExecuteWindowDCPixels(hwnd,first,2,3) &&
            PtVisible(first,6,4) && !PtVisible(first,7,4) && GetTextColor(first)==red &&
            SetPixelV(first,6,4,green) && GetPixel(owner,6,4)==green &&
            pinned[5]==0xff0000ffu,246);
    require(GetPixel(second,6,4)==green && DisplayResizeDC(owner,1,1) &&
            !PtVisible(second,1,0) && !PtVisible(first,0,1) &&
            SetPixelV(owner,0,0,red) && GetPixel(first,0,0)==red,247);
    require(ExecuteReturnWindowDC(hwnd,first) && !ExecuteReturnWindowDC(hwnd,first) &&
            DisplayFreeDC(owner)==(HMENU)4 && ExecuteReturnWindowDC(hwnd,second) &&
            ExecuteGdiHandleCount()==handles,248);
}
static void check_extended_dib_headers(void)
{
    HDC memory=CreateCompatibleDC(NULL);
    BITMAPV5HEADER v5={.bV5Width=2,.bV5Height=-2,.bV5Planes=1,.bV5BitCount=32,
        .bV5Compression=BI_BITFIELDS,.bV5RedMask=0xff0000,.bV5GreenMask=0xff00,
        .bV5BlueMask=0xff,.bV5AlphaMask=0xff000000};
    const DWORD sizes[]={sizeof(BITMAPINFOHEADER),sizeof(BITMAPV4HEADER),sizeof(BITMAPV5HEADER)};
    for (unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);i++) {
        v5.bV5Size=sizes[i];
        DWORD *pixels=NULL;
        HBITMAP bitmap=CreateDIBSection(memory,(BITMAPINFO *)&v5,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
        require(bitmap && pixels,211);
        pixels[1]=0x807f2030;
        HGDIOBJ old=SelectObject(memory,bitmap);
        DIBSECTION section;
        require(old && GetPixel(memory,1,0)==RGB(0x7f,0x20,0x30) &&
                GetObjectW(bitmap,sizeof(section),&section)==sizeof(section) &&
                section.dsBm.bmBits==pixels && section.dsBmih.biSize==sizeof(BITMAPINFOHEADER) &&
                section.dsBmih.biHeight==2 && section.dsBmih.biCompression==BI_BITFIELDS &&
                section.dsBitfields[0]==0xff0000 && section.dsBitfields[1]==0xff00 &&
                section.dsBitfields[2]==0xff,212);
        HBITMAP other=CreateCompatibleBitmap(memory,3,4);
        require(other && GetObjectW(other,sizeof(section),&section)==sizeof(section) &&
                section.dsBmih.biCompression==BI_BITFIELDS && section.dsBitfields[1]==0xff00,213);
        require(SelectObject(memory,old)==bitmap && DeleteObject(bitmap) && DeleteObject(other),214);
    }
    static const struct { BITMAPV5HEADER header; RGBQUAD table[2]; } palette={
        .header={.bV5Size=sizeof(BITMAPV5HEADER),.bV5Width=4,.bV5Height=1,
                 .bV5Planes=1,.bV5BitCount=8,.bV5ClrUsed=2},
        .table={{0},{7,8,9,0}},
    };
    BYTE *bytes;
    HBITMAP indexed=CreateDIBSection(memory,(BITMAPINFO *)&palette,DIB_RGB_COLORS,(void **)&bytes,NULL,0);
    require(indexed && bytes,215);
    HGDIOBJ old=SelectObject(memory,indexed);
    bytes[0]=1;
    require(old && GetPixel(memory,0,0)==RGB(9,8,7),216);
    require(SelectObject(memory,old)==indexed && DeleteObject(indexed) && DeleteDC(memory),217);
}

void start(void)
{
    check_extended_dib_headers();
    RECT box;
    HRGN a=CreateRectRgn(1,1,4,4), b=CreateRectRgn(5,4,8,7), copy=CreateRectRgn(0,0,0,0);
    HDC dst=DisplayDC((HWND)1,8,8,0), src=CreateCompatibleDC(NULL);
    require(a && b && copy && dst && src, 1);
    require(GetClipRgn(dst,copy)==0 && GetClipBox(dst,&box)==SIMPLEREGION &&
            box.left==0 && box.top==0 && box.right==8 && box.bottom==8 &&
            PtVisible(dst,7,7) && !PtVisible(dst,8,7), 2);
    require(CombineRgn(a,a,b,RGN_OR)==COMPLEXREGION && SelectClipRgn(dst,a)==COMPLEXREGION &&
            GetClipRgn(dst,copy)==1 && EqualRgn(copy,a),3);
    require(DeleteObject(a) && DeleteObject(b) && ExtSelectClipRgn(dst,a,RGN_COPY)==ERROR,4);
    require(GetClipBox(dst,&box)==COMPLEXREGION && box.left==1 && box.top==1 &&
            box.right==8 && box.bottom==7 && PtVisible(dst,3,3) && !PtVisible(dst,4,3) &&
            RectVisible(dst,&(RECT){0,0,2,2}) && !RectVisible(dst,&(RECT){4,0,5,8}),5);
    HBRUSH brush=CreateSolidBrush(RGB(0x42,0x42,0x42));
    HGDIOBJ original=SelectObject(dst,brush);
    require(brush && original && PatBlt(dst,0,0,8,8,PATCOPY),6);
    DWORD *pixels=DisplayBits(dst);
    for (int y=0;y<8;y++)
        for (int x=0;x<8;x++)
            require(pixels[y*8+x]==(inside(x,y,1,1,4,4) || inside(x,y,5,4,8,7) ?
                                   0xff424242u : 0),7);

    /* Independent clipping and exact source sampling after crossing a gap. */
    require(DisplayResizeDC(dst,8,8),8);
    require(OffsetClipRgn(dst,1,0)==COMPLEXREGION &&
            IntersectClipRect(dst,0,0,8,8)==COMPLEXREGION &&
            ExcludeClipRect(dst,2,2,3,3)==COMPLEXREGION,9);
    require(!PtVisible(dst,2,2) && PtVisible(dst,2,3) &&
            !RectVisible(dst,&(RECT){8,4,9,7}) && !RectVisible(dst,&(RECT){2,2,3,3}),10);

    static struct { BITMAPINFOHEADER head; RGBQUAD colors[16]; } info={
        .head={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=4,.biHeight=-4,.biPlanes=1,
               .biBitCount=8,.biCompression=BI_RGB,.biClrUsed=16}
    };
    for (unsigned i=0;i<16;i++) info.colors[i]=(RGBQUAD){i,i,i,0};
    BYTE *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(src,(BITMAPINFO *)&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    require(bitmap && bits,11);
    for (unsigned i=0;i<16;i++) bits[i]=i;
    HGDIOBJ prev=SelectObject(src,bitmap);
    require(prev && StretchBlt(dst,0,0,8,8,src,0,0,4,4,SRCCOPY),12);
    pixels=DisplayBits(dst);
    for (int y=0;y<8;y++)
        for (int x=0;x<8;x++) {
            BOOL visible=((inside(x,y,2,1,5,4) && !(x==2 && y==2)) || inside(x,y,6,4,8,7));
            DWORD expected=visible ? 0xff000000u | (DWORD)(4*(y/2)+x/2)*0x10101u : 0;
            require(pixels[y*8+x]==expected,13);
        }

    require(SelectClipRgn(dst,NULL)==SIMPLEREGION && GetClipRgn(dst,copy)==0,14);
    require(PtInRegion(copy,1,1) && !PtInRegion(copy,4,4) &&
            PtVisible(dst,2,2) && !PtVisible(dst,-1,1),15);
    require(SetRectRgn(copy,0,0,0,0) && SelectClipRgn(dst,copy)==NULLREGION &&
            GetClipBox(dst,&box)==NULLREGION && !PtVisible(dst,0,0) &&
            PatBlt(dst,0,0,8,8,PATCOPY) && pixels[0]==0,16);
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION && PatBlt(dst,0,0,8,8,PATCOPY) &&
            pixels[0]==0xff424242u,17);
    verify_region_paint(dst,brush);
    verify_memory_dib(dst,8,FALSE);
    verify_memory_dib(dst,8,TRUE);
    verify_memory_dib(dst,32,FALSE);
    verify_memory_dib(dst,32,TRUE);
    verify_overlap(8,FALSE);
    verify_overlap(8,TRUE);
    verify_overlap(32,FALSE);
    verify_overlap(32,TRUE);
    verify_copy_formats(dst);
    verify_source_rops(8);
    verify_source_rops(32);
    verify_pattern_brushes();
    verify_ternary_rops(8);
    verify_ternary_rops(32);
    verify_pixels();
    verify_strokes(8);
    verify_strokes(32);
    verify_polylines(8);
    verify_polylines(32);
    verify_closed_figures();
    verify_paths();
    verify_rectangles();
    verify_compatible_bitmaps();
    verify_long_bitmaps();
    verify_mapping();
    verify_mapped_blits();
    verify_scan_deletion(8);
    verify_scan_deletion(32);
    verify_partial_mapped_blits();
    verify_dib_readback();
    verify_dib_upload();
    verify_background_mode();
    verify_dc_dpi_scale();
    verify_borrowed_dc_resize();
    verify_graphics_mode();
    require(SelectObject(src,prev)==bitmap && DeleteObject(bitmap) && DeleteDC(src) &&
            SelectObject(dst,original)==brush && DeleteObject(brush) && DeleteObject(copy),18);
    DisplayFreeDC(dst);
    require(GetClipRgn(dst,NULL)==-1 && !PtVisible(dst,0,0),19);
    ExitProcess(42);
}

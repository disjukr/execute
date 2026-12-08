#include <windows.h>
#include <limits.h>

__declspec(dllimport) HDC DisplayDC(HWND,int,int,HMENU);
__declspec(dllimport) void *DisplayBits(HDC);
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
__declspec(dllimport) HMENU DisplayFreeDC(HDC);

static void require(BOOL ok, unsigned code)
{
    if (!ok) ExitProcess(code);
}
static BOOL inside(int x,int y,int l,int t,int r,int b)
{
    return x>=l && x<r && y>=t && y<b;
}
static void verify_region_paint(HDC dst, HDC memory, HBRUSH selected)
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
            !FillRgn(dst,shape,(HBRUSH)shape) && !FillRgn(memory,shape,fill) &&
            !InvertRgn(dst,(HRGN)fill),30);
    require(SelectClipRgn(dst,NULL)==SIMPLEREGION && PatBlt(dst,1,1,1,1,PATCOPY) &&
            pixels[1*8+1]==0xff424242u,31);
    require(SelectObject(dst,selected)==selected && DeleteObject(fill) &&
            DeleteObject(shape) && DeleteObject(hole) && DeleteObject(clip) &&
            DeleteObject(empty),32);
}
void start(void)
{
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
    verify_region_paint(dst,src,brush);
    require(SelectObject(src,prev)==bitmap && DeleteObject(bitmap) && DeleteDC(src) &&
            SelectObject(dst,original)==brush && DeleteObject(brush) && DeleteObject(copy),18);
    DisplayFreeDC(dst);
    require(GetClipRgn(dst,NULL)==-1 && !PtVisible(dst,0,0),19);
    ExitProcess(42);
}

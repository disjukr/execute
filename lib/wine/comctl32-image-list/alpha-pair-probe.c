#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <stdint.h>
#include "alpha-pair.h"

#define CHECK(condition,code) do { if (!(condition)) return (code); } while (0)
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};

static DWORD sample(UINT which,UINT index,UINT x,UINT y)
{
    /* Known premultiplied document.ico pixel values, rest authored. */
    if (!which && !index && x==13 && !y) return 0x562c2c2c;
    if (which && index && x==4 && y==2) return 0x5a353535;
    if (!which && !index && x==1 && !y) return 0xffc08040;
    if (!which && !index && !x && !y) return 0;
    return (index?0xc0000000:0x80000000)|((x+which*32)<<16)|((y+2)<<8)|(index+0x0a);
}

static BOOL write_strip(UINT_PTR cookie,UINT which,UINT edge)
{
    for (UINT y=0;y<edge;++y)
        for (UINT i=0;i<2;++i)
            for (UINT x=0;x<edge;x+=4) {
                UINT64 lo=(UINT64)sample(which,i,x,y)|((UINT64)sample(which,i,x+1,y)<<32);
                UINT64 hi=(UINT64)sample(which,i,x+2,y)|((UINT64)sample(which,i,x+3,y)<<32);
                if (!ExecuteAppendOwnedImageListPixels(cookie,which,4,lo,hi)) return FALSE;
            }
    return TRUE;
}

#ifdef COMCTL_ALPHA_DRAW
enum { TARGET_W=5,TARGET_H=4 };
static void fill(DWORD *pixels,DWORD value)
{
    for (UINT i=0;i<TARGET_W*TARGET_H;++i) pixels[i]=value;
}
static DWORD expected_blend(DWORD src,DWORD dest)
{
    const DWORD inverse=255-(src>>24);
    DWORD value=0xff000000;
    for (UINT bit=0;bit<24;bit+=8)
        value|=(((src>>bit)&255)+(((dest>>bit)&255)*inverse+127)/255)<<bit;
    return value;
}
static BOOL exact(const DWORD *pixels,DWORD dest,UINT which,UINT index,INT left,INT top)
{
    const INT edge=which?32:16;
    for (INT y=0;y<TARGET_H;++y)
        for (INT x=0;x<TARGET_W;++x) {
            DWORD expected=dest;
            if (x>=left && y>=top && x-left<edge && y-top<edge)
                expected=expected_blend(sample(which,index,x-left,y-top),dest);
            if (pixels[y*TARGET_W+x]!=expected) return FALSE;
        }
    return TRUE;
}
static int verify_blend(HIMAGELIST small,HIMAGELIST large,IImageList *held,HDC dc,HBITMAP dib,DWORD *pixels)
{
    const DWORD first=0xff102030,second=0xffaa5522;
    fill(pixels,first);
    CHECK(ImageList_Draw(small,0,dc,-12,1,ILD_NORMAL) &&
          exact(pixels,first,0,0,-12,1) && pixels[TARGET_W+1]==0xff37414c,60);
    fill(pixels,second);
    CHECK(ImageList_Draw(small,0,dc,-12,1,ILD_NORMAL) &&
          exact(pixels,second,0,0,-12,1) && pixels[TARGET_W+1]==0xff9d6443,61);
    fill(pixels,second);
    CHECK(ImageList_Draw(large,1,dc,-3,-1,ILD_NORMAL) &&
          exact(pixels,second,1,1,-3,-1) && pixels[TARGET_W+1]==0xffa36c4b,62);
    fill(pixels,first);
    IMAGELISTDRAWPARAMS params={.cbSize=sizeof(params),.himl=large,.i=0,.hdcDst=dc,
        .x=3,.y=2,.rgbBk=CLR_DEFAULT,.rgbFg=CLR_DEFAULT,.fStyle=ILD_NORMAL,.fState=ILS_NORMAL};
    CHECK(IImageList_Draw(held,&params)==S_OK && params.himl==large &&
          exact(pixels,first,0,0,3,2) &&
          pixels[TARGET_W*2+3]==first && pixels[TARGET_W*2+4]==0xffc08040,63);
    fill(pixels,first);
    pixels[TARGET_W*3+4]=0x00336699;
    CHECK(!ImageList_Draw(small,0,dc,0,0,ILD_NORMAL) &&
          !ImageList_Draw(small,0,(HDC)dib,0,0,ILD_NORMAL) &&
          !ImageList_Draw((HIMAGELIST)dib,0,dc,0,0,ILD_NORMAL) &&
          !ImageList_Draw(small,0,dc,0,0,ILD_TRANSPARENT) &&
          !ImageList_Draw(small,2,dc,0,0,ILD_NORMAL),64);
    CHECK(ImageList_Draw(small,0,dc,TARGET_W,0,ILD_NORMAL),65);
    for (UINT i=0;i<TARGET_W*TARGET_H;++i)
        CHECK(pixels[i]==(i==TARGET_W*TARGET_H-1?0x00336699:first),66);
    return 42;
}
#else
enum { TARGET_W=1,TARGET_H=1 };
#endif

int start(void)
{
    CHECK(!ExecuteBeginOwnedImageListPair(0,32,2) &&
          !ExecuteBeginOwnedImageListPair(32,16,2) &&
          !ExecuteBeginOwnedImageListPair(16,UINT_MAX,2) &&
          !ExecuteBeginOwnedImageListPair(16,32,UINT_MAX),1);
    UINT_PTR pending=ExecuteBeginOwnedImageListPair(16,32,2);
    CHECK(pending && write_strip(pending,EXECUTE_PAIR_SMALL,16),2);
    CHECK(!ExecuteAppendOwnedImageListPixels(pending,EXECUTE_PAIR_LARGE,2,0x0100020080000001,0) &&
          !ExecuteCommitOwnedImageListPair(pending) &&
          !ExecuteBorrowOwnedImageListPair(pending,EXECUTE_PAIR_SMALL) &&
          !ExecuteBorrowOwnedImageListPair(pending,EXECUTE_PAIR_LARGE) &&
          !ExecuteTestReadOwnedImagePixel(pending,EXECUTE_PAIR_SMALL,0,13,0) &&
          ExecuteRetireOwnedImageListPair(pending) && !ExecuteRetireOwnedImageListPair(pending),3);
    UINT_PTR pair=ExecuteBeginOwnedImageListPair(16,32,2);
    CHECK(pair && pair!=pending &&
          !ExecuteAppendOwnedImageListPixels(pending,EXECUTE_PAIR_SMALL,1,0,0) &&
          !ExecuteAppendOwnedImageListPixels(pair,2,1,0,0) &&
          !ExecuteAppendOwnedImageListPixels(pair,EXECUTE_PAIR_SMALL,0,0,0) &&
          !ExecuteAppendOwnedImageListPixels(pair,EXECUTE_PAIR_SMALL,5,0,0),4);
    CHECK(write_strip(pair,EXECUTE_PAIR_SMALL,16) &&
          !ExecuteAppendOwnedImageListPixels(pair,EXECUTE_PAIR_SMALL,1,0,0) &&
          !ExecuteCommitOwnedImageListPair(pair) &&
          !ExecuteBorrowOwnedImageListPair(pair,EXECUTE_PAIR_SMALL),5);
    CHECK(!ExecuteAppendOwnedImageListPixels(pair,EXECUTE_PAIR_LARGE,2,0x0100020080000001,0) &&
          write_strip(pair,EXECUTE_PAIR_LARGE,32) && ExecuteCommitOwnedImageListPair(pair) &&
          !ExecuteCommitOwnedImageListPair(pair) &&
          !ExecuteAppendOwnedImageListPixels(pair,EXECUTE_PAIR_LARGE,1,0,0),6);
    HIMAGELIST small=ExecuteBorrowOwnedImageListPair(pair,EXECUTE_PAIR_SMALL),
              large=ExecuteBorrowOwnedImageListPair(pair,EXECUTE_PAIR_LARGE);
    INT cx,cy;
    CHECK(small && large && small!=large && !ExecuteBorrowOwnedImageListPair(pair,2) &&
          ImageList_GetIconSize(small,&cx,&cy) && cx==16 && cy==16 &&
          ImageList_GetIconSize(large,&cx,&cy) && cx==32 && cy==32 &&
          ImageList_GetImageCount(small)==2 && ImageList_GetImageCount(large)==2,7);
    CHECK(ExecuteTestReadOwnedImagePixel(pair,0,0,13,0)==UINT64_C(0x1562c2c2c) &&
          ExecuteTestReadOwnedImagePixel(pair,0,0,0,0)==UINT64_C(0x100000000) &&
          ExecuteTestReadOwnedImagePixel(pair,1,1,31,31)==UINT64_C(0x1c03f210b) &&
          !ExecuteTestReadOwnedImagePixel(pair,1,2,0,0) &&
          !ExecuteTestReadOwnedImagePixel(pair,0,0,16,0),8);
    for (UINT which=0;which<2;++which)
        for (UINT i=0;i<2;++i) {
            const UINT edge=which?32:16;
            for (UINT y=0;y<edge;++y)
                for (UINT x=0;x<edge;++x)
                    CHECK(ExecuteTestReadOwnedImagePixel(pair,which,i,x,y)==
                        (UINT64_C(1)<<32|sample(which,i,x,y)),9);
        }
    IImageList *held=NULL;
    CHECK(!ExecuteRetireOwnedImageListPair((UINT_PTR)small) &&
          !ExecuteBorrowOwnedImageListPair((UINT_PTR)large,EXECUTE_PAIR_SMALL),17);
    CHECK(HIMAGELIST_QueryInterface(small,&iid_list,(void **)&held)==S_OK &&
          (HIMAGELIST)held==small && !ImageList_Destroy(small) && !ImageList_Destroy(large),10);
    HDC dc=CreateCompatibleDC(NULL);
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
        .biWidth=TARGET_W,.biHeight=-TARGET_H,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixel=NULL;
    HBITMAP target=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixel,NULL,0);
    CHECK(dc && target && pixel && SelectObject(dc,target),11);
#ifdef COMCTL_ALPHA_DRAW
    const int blend=verify_blend(small,large,held,dc,target,pixel);
    CHECK(blend==42,blend);
    CHECK(ImageList_Add(small,target,NULL)==-1,12);
#else
    *pixel=0xff102030;
    CHECK(!ImageList_Draw(small,0,dc,0,0,ILD_NORMAL) && *pixel==0xff102030 &&
          ImageList_Add(small,target,NULL)==-1,12);
#endif
    CHECK(ExecuteRetireOwnedImageListPair(pair) && !ExecuteRetireOwnedImageListPair(pair) &&
          !ExecuteBorrowOwnedImageListPair(pair,0) && !ExecuteBorrowOwnedImageListPair(pair,1) &&
          !ExecuteTestReadOwnedImagePixel(pair,0,0,13,0) && !ImageList_GetImageCount(large),13);
#ifdef COMCTL_ALPHA_DRAW
    fill(pixel,0xff102030);
    CHECK(!ImageList_Draw(large,0,dc,0,0,ILD_NORMAL),67);
    IMAGELISTDRAWPARAMS retained={.cbSize=sizeof(retained),.i=0,.hdcDst=dc,.x=-12,.y=1,
        .rgbBk=CLR_DEFAULT,.rgbFg=CLR_DEFAULT,.fStyle=ILD_NORMAL,.fState=ILS_NORMAL};
    CHECK(IImageList_Draw(held,&retained)==S_OK && exact(pixel,0xff102030,0,0,-12,1),68);
#endif
    CHECK(ImageList_GetImageCount(small)==2 && !ImageList_Destroy(small) &&
          ImageList_Add(small,target,NULL)==-1 && IImageList_Release(held)==0 &&
          !ImageList_GetImageCount(small),14);
    CHECK(DeleteDC(dc) && DeleteObject(target),15);
    for (UINT i=0;i<100;++i) {
        UINT_PTR more=ExecuteBeginOwnedImageListPair(1,2,1);
        CHECK(more && ExecuteAppendOwnedImageListPixels(more,0,1,0,0) &&
              !ExecuteCommitOwnedImageListPair(more) && ExecuteRetireOwnedImageListPair(more),16);
    }
    return 42;
}

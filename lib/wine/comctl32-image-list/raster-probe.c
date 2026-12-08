#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#define CHECK(condition,code) do { if (!(condition)) return (code); } while (0)
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};

static HBITMAP create(HDC dc,INT width,INT height,DWORD **bits)
{
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
        .biWidth=width,.biHeight=height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    return CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)bits,NULL,0);
}

int start(void)
{
    HDC source_dc=CreateCompatibleDC(NULL),dest=CreateCompatibleDC(NULL);
    DWORD *top=NULL,*bottom=NULL,*pixels=NULL,*bad=NULL;
    HBITMAP a=create(source_dc,4,-2,&top),b=create(source_dc,2,2,&bottom);
    HBITMAP target=create(dest,5,-4,&pixels),invalid_image=create(source_dc,2,-2,&bad);
    CHECK(source_dc && dest && a && b && target && invalid_image && top && bottom && pixels && bad,1);
    const HBITMAP previous=(HBITMAP)SelectObject(dest,target);
    CHECK(previous && GetCurrentObject(dest,OBJ_BITMAP)==target,2);
    HIMAGELIST list=ImageList_Create(2,2,ILC_COLOR32,4,1);
    HIMAGELIST other=ImageList_Create(1,1,ILC_COLOR32,0,1);
    IImageList *com=NULL;
    CHECK(list && other && HIMAGELIST_QueryInterface(list,&iid_list,(void **)&com)==S_OK &&
          (HIMAGELIST)com==list,3);
    top[0]=0x00010203;top[1]=0x00040506;top[2]=0x00213345;top[3]=0x00133254;
    top[4]=0x00416283;top[5]=0x00904126;top[6]=0x00557798;top[7]=0x00447743;
    bottom[0]=0x001155ab;bottom[1]=0x00abcdef;bottom[2]=0x00112233;bottom[3]=0x00445566;
    bad[0]=0x80000123;
    const HBITMAP stock=(HBITMAP)SelectObject(source_dc,a);
    CHECK(stock && ImageList_Add(list,a,NULL)==-1 &&
          SelectObject(source_dc,stock)==a && ImageList_GetImageCount(list)==0,4);
    CHECK(ImageList_Add(list,(HBITMAP)source_dc,NULL)==-1 &&
          ImageList_Add(list,a,invalid_image)==-1 && ImageList_Add(list,target,NULL)==-1 &&
          ImageList_Add(list,invalid_image,NULL)==-1 && ImageList_GetImageCount(list)==0,5);
    CHECK(ImageList_Add(list,a,NULL)==0 && ImageList_GetImageCount(list)==2,6);
    INT index=-11;
    CHECK(IImageList_Add(com,b,NULL,&index)==S_OK && index==2 &&
          ImageList_GetImageCount(list)==3 && !ImageList_GetImageCount(other),7);
    CHECK(IImageList_Add(com,invalid_image,NULL,&index)==E_FAIL && index==2,8);
    for (INT i=0;i<8;++i) top[i]=0xffff0000;
    for (INT i=0;i<4;++i) bottom[i]=0xffff00ff;
    CHECK(DeleteObject(a) && DeleteObject(b) && ImageList_Add(list,a,NULL)==-1 &&
          ImageList_Add(list,b,NULL)==-1 && ImageList_GetImageCount(list)==3,9);
    const DWORD blank=0x00101010;
    for (INT i=0;i<20;++i) pixels[i]=blank;
    HDC stale=CreateCompatibleDC(NULL);
    CHECK(stale && !ImageList_Draw(list,0,stale,0,0,ILD_NORMAL) && DeleteDC(stale),58);
    CHECK(!ImageList_Draw(list,0,stale,0,0,ILD_NORMAL) &&
          !ImageList_Draw(list,-1,dest,0,0,ILD_NORMAL) &&
          !ImageList_Draw(list,3,dest,0,0,ILD_NORMAL) &&
          !ImageList_Draw(list,0,dest,0,0,ILD_TRANSPARENT) &&
          !ImageList_Draw(list,0,(HDC)target,0,0,ILD_NORMAL) &&
          !ImageList_Draw(other,0,dest,0,0,ILD_NORMAL),10);
    for (INT i=0;i<20;++i) CHECK(pixels[i]==blank,59);
    CHECK(ImageList_Draw(list,0,dest,-1,1,ILD_NORMAL),11);
    CHECK(ImageList_Draw(list,1,dest,3,3,ILD_NORMAL),12);
    IMAGELISTDRAWPARAMS params={.cbSize=sizeof(params),.himl=other,.i=2,.hdcDst=dest,
        .x=2,.y=0,.rgbBk=CLR_DEFAULT,.rgbFg=CLR_DEFAULT,.fStyle=ILD_NORMAL,.fState=ILS_NORMAL};
    CHECK(IImageList_Draw(com,&params)==S_OK && params.himl==other,13);
    const DWORD expected[20]={
        blank,blank,0x00112233,0x00445566,blank,
        0x00040506,blank,0x001155ab,0x00abcdef,blank,
        0x00904126,blank,blank,blank,blank,
        blank,blank,blank,0x00213345,0x00133254
    };
    for (INT i=0;i<20;++i) CHECK(pixels[i]==expected[i],20+i);
    params.fState=ILS_ALPHA;
    CHECK(IImageList_Draw(com,&params)==E_INVALIDARG,40);
    params.fState=ILS_NORMAL;params.cx=1;
    CHECK(IImageList_Draw(com,&params)==E_INVALIDARG,41);
    params.cx=0;params.cbSize=IMAGELISTDRAWPARAMS_V3_SIZE;
    CHECK(IImageList_Draw(com,&params)==S_OK,50);
    for (INT i=0;i<20;++i) CHECK(pixels[i]==expected[i],51);
    CHECK(ImageList_Destroy(list) && !ImageList_Destroy(list) && ImageList_Draw(list,2,dest,2,0,ILD_NORMAL) &&
          IImageList_Release(com)==0 && !ImageList_Draw(list,0,dest,0,0,ILD_NORMAL) &&
          ImageList_Add(list,invalid_image,NULL)==-1,52);
    CHECK(ImageList_Destroy(other) && DeleteObject(invalid_image) && DeleteDC(source_dc) &&
          SelectObject(dest,previous)==target && DeleteObject(target) && DeleteDC(dest),53);
    for (INT i=0;i<150;++i) {
        HIMAGELIST transient=ImageList_Create(1,1,ILC_COLOR32,0,1);
        DWORD *one=NULL;
        HBITMAP tile=create(NULL,1,-1,&one);
        CHECK(transient && tile && one,55);
        *one=0x80000001;
        CHECK(ImageList_Add(transient,tile,NULL)==-1 && !ImageList_GetImageCount(transient),56);
        *one=0x00010203;
        CHECK(ImageList_Add(transient,tile,NULL)==0 && ImageList_Destroy(transient) && DeleteObject(tile),57);
    }
    return 42;
}

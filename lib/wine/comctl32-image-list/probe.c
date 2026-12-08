#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>

static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
static const IID iid_list2={0x192b9d83,0x50fc,0x457b,{0x90,0xa0,0x2b,0x82,0xa8,0xb5,0xda,0xe1}};
static void check(BOOL condition,DWORD code) { if (!condition) ExitProcess(code); }

void start(void)
{
    check(!ImageList_Create(0,16,ILC_COLOR32,0,1) &&
          !ImageList_Create(16,-1,ILC_COLOR32,0,1) &&
          !ImageList_Create(16,16,ILC_COLOR32,-1,1) &&
          !ImageList_Create(16,16,ILC_COLOR32,0,-1) &&
          !ImageList_Create(16,16,ILC_COLOR32|ILC_MASK,0,1) &&
          !ImageList_Create(16,16,ILC_COLOR24,0,1),1);
    HIMAGELIST first=ImageList_Create(16,19,ILC_COLOR32,9,0);
    HIMAGELIST second=ImageList_Create(32,28,ILC_COLOR32,0,4);
    check(first && second && first!=second,2);
    INT cx=-33,cy=-34,count=-35;
    check(ImageList_GetIconSize(first,&cx,&cy) && cx==16 && cy==19 &&
          ImageList_GetImageCount(first)==0 &&
          ImageList_GetIconSize(second,&cx,&cy) && cx==32 && cy==28 &&
          !ImageList_GetIconSize(first,NULL,&cy) && cy==28,3);

    IImageList *list=NULL;
    check(HIMAGELIST_QueryInterface(first,&iid_list,(void **)&list)==S_OK &&
          (HIMAGELIST)list==first && IImageList_GetIconSize(list,&cx,&cy)==S_OK &&
          cx==16 && cy==19 && IImageList_GetImageCount(list,&count)==S_OK && !count &&
          IImageList_GetImageCount(list,NULL)==E_INVALIDARG,4);
    IUnknown *identity=NULL;
    check(IImageList_QueryInterface(list,&iid_unknown,(void **)&identity)==S_OK &&
          (void *)identity==(void *)list && IUnknown_Release(identity)==2,5);
    void *unsupported=(void *)1;
    check(IImageList_QueryInterface(list,&iid_list2,&unsupported)==E_NOINTERFACE && !unsupported &&
          HIMAGELIST_QueryInterface(first,&iid_list,NULL)==E_POINTER,6);

    INT index=-77;
    check(IImageList_SetImageCount(list,4)==E_NOTIMPL &&
          IImageList_Add(list,NULL,NULL,&index)==E_NOTIMPL && index==-77 &&
          IImageList_Draw(list,NULL)==E_NOTIMPL &&
          IImageList_GetImageCount(list,&count)==S_OK && !count,7);

    const HIMAGELIST invalid[]={NULL,(HIMAGELIST)GetProcessHeap(),(HIMAGELIST)(ULONG_PTR)0x1729};
    for (UINT i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        cx=-33;cy=-34;unsupported=(void *)1;
        check(!ImageList_GetIconSize(invalid[i],&cx,&cy) && cx==-33 && cy==-34 &&
              ImageList_GetImageCount(invalid[i])==0 && !ImageList_Destroy(invalid[i]) &&
              HIMAGELIST_QueryInterface(invalid[i],&iid_list,&unsupported)==E_INVALIDARG && !unsupported,8);
    }

    /* The Win32 holder releases its reference. The retained COM identity
     * is still a valid list until its own final Release. */
    check(ImageList_Destroy(first) && !ImageList_Destroy(first) && IImageList_GetIconSize(list,&cx,&cy)==S_OK && cx==16 && cy==19 &&
          IImageList_AddRef(list)==2 && IImageList_Release(list)==1 && IImageList_Release(list)==0,9);
    unsupported=(void *)1;
    check(!ImageList_Destroy(first) && !ImageList_GetIconSize(first,&cx,&cy) &&
          HIMAGELIST_QueryInterface(first,&iid_list,&unsupported)==E_INVALIDARG && !unsupported,10);
    check(ImageList_GetIconSize(second,&cx,&cy) && cx==32 && cy==28 &&
          ImageList_Destroy(second) && !ImageList_Destroy(second),11);
    ExitProcess(42);
}

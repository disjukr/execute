#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <stdint.h>

BOOL WINAPI Shell_GetImageLists(HIMAGELIST *,HIMAGELIST *);
BOOL WINAPI ExecuteTestRetireShellImageLists(void);
#define CHECK(condition,code) do { if (!(condition)) return (code); } while (0)
#ifndef ABSENT_PROVIDER
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
static unsigned draw(HIMAGELIST list,INT edge)
{
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=edge,
        .biHeight=-edge,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    const HDC dc=CreateCompatibleDC(NULL);
    DWORD *dst=NULL;
    const HBITMAP target=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&dst,NULL,0);
    CHECK(dc && target && dst && SelectObject(dc,target),1);
    for (INT index=0;index<2;++index) {
        for (INT i=0;i<edge*edge;++i) dst[i]=0xff102030;
        CHECK(ImageList_Draw(list,index,dc,0,0,ILD_NORMAL),2);
        if (edge==16) CHECK(dst[13]==0xff37414c && dst[0]==0xff6c7177,3);
        else CHECK(dst[2*32+4]==0xff3f4a54,4);
        UINT64 fnv=UINT64_C(14695981039346656037);
        for (INT i=0;i<edge*edge*4;++i) fnv=(fnv^((const BYTE *)dst)[i])*UINT64_C(1099511628211);
        CHECK(fnv==(edge==16 ? UINT64_C(0xa79bdc4ae77aaef1) : UINT64_C(0x83e5db2523a59156)),5);
    }
    CHECK(!ImageList_Draw(list,2,dc,0,0,ILD_NORMAL),6);
    CHECK(DeleteDC(dc) && DeleteObject(target),7);
    return 0;
}
#endif
int start(void)
{
    HIMAGELIST small=(void *)1,large=(void *)2;
#ifdef ABSENT_PROVIDER
    CHECK(!GetModuleHandleW(L"comctl32.dll"),1);
    CHECK(!Shell_GetImageLists(&large,&small) && !large && !small,2);
    CHECK(!Shell_GetImageLists(NULL,NULL) && !GetModuleHandleW(L"comctl32.dll"),3);
#ifndef ORDINAL_ONLY
    CHECK(!ExecuteTestRetireShellImageLists(),4);
#endif
#else
    const HMODULE shell=GetModuleHandleW(L"shell32.dll"),comctl=GetModuleHandleW(L"comctl32.dll");
    CHECK(shell && comctl,1);
    const FARPROC exported=GetProcAddress(shell,"Shell_GetImageLists");
    CHECK(exported && exported==GetProcAddress(shell,(const char *)71) &&
          GetProcAddress(comctl,"ImageList_Draw"),2);
    CHECK(Shell_GetImageLists(NULL,NULL) && Shell_GetImageLists(&large,&small) &&
          large && small && large!=small,3);
    INT cx,cy;
    CHECK(ImageList_GetImageCount(large)==2 && ImageList_GetImageCount(small)==2 &&
          ImageList_GetIconSize(large,&cx,&cy) && cx==32 && cy==32 &&
          ImageList_GetIconSize(small,&cx,&cy) && cx==16 && cy==16,4);
    HIMAGELIST one=NULL;
    CHECK(Shell_GetImageLists(&one,NULL) && one==large && Shell_GetImageLists(NULL,&one) &&
          one==small && Shell_GetImageLists(&one,&one) && one==small,5);
    CHECK(!ImageList_Destroy(large) && !ImageList_Destroy(small),6);
    IImageList *held=NULL;
    CHECK(HIMAGELIST_QueryInterface(small,&iid_list,(void **)&held)==S_OK && (HIMAGELIST)held==small,7);
    unsigned result=draw(large,32);
    if (result) return 100+result;
    result=draw(small,16);
    if (result) return 120+result;
    CHECK(ExecuteTestRetireShellImageLists() && !ExecuteTestRetireShellImageLists() &&
          !ImageList_GetImageCount(large) && ImageList_GetImageCount(small)==2,8);
    CHECK(!Shell_GetImageLists(&large,&one) && !large && !one && !Shell_GetImageLists(NULL,NULL),9);
    CHECK(!ImageList_Destroy(small) && IImageList_Release(held)==0 && !ImageList_GetImageCount(small),10);
#endif
    return 42;
}

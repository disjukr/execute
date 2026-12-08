#define COBJMACROS
#include "extractor.h"

#define CHECK(test,code) do { if (!(test)) return (code); } while (0)
static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}},unsupported={0x1234,0,0,{0}};
static const WCHAR target[]=L"C:\\Icons\\圖版.dll",other[]=L"C:\\Icons\\other.dll";
static BYTE pixels[32*32*4];

static BOOL same(PCWSTR a,PCWSTR b)
{
    while (*a && *a==*b) { ++a;++b; }
    return *a==*b;
}
static BOOL pixels_agree(const BYTE *pixels,UINT edge,UINT variant)
{
    /* Independent straight-pixel oracle for the authored bottom-up PE
     * resource; red and green identify the row and variant, alpha is 86. */
    for (UINT y=0;y<edge;++y)
        for (UINT x=0;x<edge;++x) {
            const BYTE *p=pixels+(y*edge+x)*4;
            if (p[0]!=(129+x)*86u/255u + (((129+x)*86u)%255u>=128u) ||
                p[1]!=(65+y+variant*31)*86u/255u + (((65+y+variant*31)*86u)%255u>=128u) ||
                p[2]!=(24+variant*105)*86u/255u + (((24+variant*105)*86u)%255u>=128u) ||
                p[3]!=86) return FALSE;
        }
    return TRUE;
}
static int successful(INT selector,UINT variant)
{
    IExtractIconW *icon=NULL;
    CHECK(execute_pe_icon_extractor(target,selector,&icon)==S_OK && icon,1);
    IUnknown *result=NULL;
    CHECK(icon_methods(icon)->QueryInterface(icon,&iid_unknown,(void **)&result)==S_OK &&
          result==(void *)icon && IUnknown_Release(result)==1,2);
    CHECK(icon_methods(icon)->QueryInterface(icon,&unsupported,(void **)&result)==E_NOINTERFACE && !result,3);
    WCHAR path[MAX_PATH]; path[0]=1;
    INT index=-999;
    UINT policy=123;
    CHECK(icon_methods(icon)->GetIconLocation(icon,0,path,2,&index,&policy)
          ==HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) && !*path && !index && !policy,4);
    CHECK(icon_methods(icon)->GetIconLocation(icon,GIL_ASYNC,path,MAX_PATH,&index,&policy)==E_NOTIMPL &&
          !*path && !index && !policy,5);
    CHECK(icon_methods(icon)->GetIconLocation(icon,0,path,MAX_PATH,&index,&policy)==S_OK &&
          same(path,target) && index==selector && policy==GIL_DONTCACHE,6);
    HICON large=(HICON)1,small=(HICON)2;
    CHECK(icon_methods(icon)->Extract(icon,other,index,&large,&small,MAKELONG(32,16))==E_INVALIDARG &&
          !large && !small,7);
    CHECK(icon_methods(icon)->Extract(icon,path,index+1,&large,&small,MAKELONG(32,16))==E_INVALIDARG,8);
    CHECK(icon_methods(icon)->Extract(icon,path,index,&large,&small,MAKELONG(48,16))==E_NOTIMPL,9);
    CHECK(icon_methods(icon)->Extract(icon,path,index,&large,&small,MAKELONG(32,16))==S_FALSE &&
          !large && !small,10);
    pixels[0]=123;
    CHECK(execute_pe_icon_decode(icon,path,index,32,pixels,1)==E_INVALIDARG && pixels[0]==123,11);
    CHECK(execute_pe_icon_decode(icon,path,index,16,pixels,16*16*4)==S_OK && pixels_agree(pixels,16,variant),12);
    CHECK(execute_pe_icon_decode(icon,path,index,32,pixels,32*32*4)==S_OK && pixels_agree(pixels,32,variant),13);
    CHECK(icon_methods(icon)->Release(icon)==0,14);
    return 0;
}

static struct execute_icon_pair pair,previous;
static BOOL uniform_pair(BYTE byte)
{
    for (SIZE_T i=0;i<sizeof(pair);++i)
        if (((const BYTE *)&pair)[i]!=byte) return FALSE;
    return TRUE;
}
static void reset_pair(BYTE byte)
{
    for (SIZE_T i=0;i<sizeof(pair);++i) ((BYTE *)&pair)[i]=byte;
}
static BOOL source_agrees(const struct execute_icon_pair *item,UINT group,UINT variant)
{
    return item->group_id==group && item->group_language==0x409 &&
           item->small_source.image_id && item->large_source.image_id &&
           item->small_source.image_id!=item->large_source.image_id &&
           item->small_source.language==0x409 && item->large_source.language==0x409 &&
           pixels_agree(item->small,16,variant) && pixels_agree(item->large,32,variant);
}
static int coherent_pair(void)
{
    const WCHAR changing[]=L"C:\\Icons\\paired.dll", broken[]=L"C:\\Icons\\paired-bad.dll";
    IExtractIconW *icon=NULL;
    CHECK(execute_pe_icon_extractor(changing,0,&icon)==S_OK && icon,1);
    reset_pair(0xa5);
    CHECK(execute_pe_icon_decode_pair(icon,other,0,&pair)==E_INVALIDARG && uniform_pair(0xa5) &&
          execute_pe_icon_decode_pair(icon,changing,1,&pair)==E_INVALIDARG && uniform_pair(0xa5) &&
          execute_pe_icon_decode_pair(NULL,changing,0,&pair)==E_INVALIDARG && uniform_pair(0xa5) &&
          execute_pe_icon_decode_pair(icon,changing,0,NULL)==E_POINTER,2);
    /* The provider alternates two independently linked valid PEs at this
     * same guest pathname. Both sizes must agree with one immutable byte
     * view, not with two separately opened and parsed files. */
    CHECK(execute_pe_icon_decode_pair(icon,changing,0,&previous)==S_OK &&
          source_agrees(&previous,3,1),3);
    CHECK(execute_pe_icon_decode_pair(icon,changing,0,&pair)==S_OK &&
          source_agrees(&pair,3,0) && source_agrees(&previous,3,1) &&
          icon_methods(icon)->Release(icon)==0,4);
    CHECK(execute_pe_icon_extractor(target,-37,&icon)==S_OK && icon &&
          execute_pe_icon_decode_pair(icon,target,-37,&pair)==S_OK &&
          source_agrees(&pair,37,1) && icon_methods(icon)->Release(icon)==0,5);

    CHECK(execute_pe_icon_extractor(broken,0,&icon)==S_OK && icon,6);
    reset_pair(0xa5);
    /* 16px remains valid, but 32px is malformed on this new file open. */
    CHECK(execute_pe_icon_decode_pair(icon,broken,0,&pair)==HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) &&
          uniform_pair(0xa5) && icon_methods(icon)->Release(icon)==0,7);
    return 0;
}

int start(void)
{
    IExtractIconW *icon=(void *)1;
    CHECK(execute_pe_icon_extractor(L"\\\\server\\share\\foreign.dll",0,&icon)==E_INVALIDARG && !icon,1);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\..\\x.dll",0,&icon)==E_INVALIDARG && !icon &&
          execute_pe_icon_extractor(L"C:\\Icons\\NUL.dll",0,&icon)==E_INVALIDARG && !icon &&
          execute_pe_icon_extractor(L"C:\\Icons\\COM1 .dll",0,&icon)==E_INVALIDARG && !icon &&
          execute_pe_icon_extractor(L"C:\\Icons\\x.dll:ads",0,&icon)==E_INVALIDARG && !icon &&
          execute_pe_icon_extractor(L"x.dll",0,&icon)==E_INVALIDARG && !icon,2);
    CHECK(execute_pe_icon_extractor(target,-1,&icon)==E_INVALIDARG && !icon,3);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\missing.dll",0,&icon)==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && !icon,4);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\denied.dll",0,&icon)==E_ACCESSDENIED && !icon,5);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\bad.dll",0,&icon)==HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) && !icon,6);
    CHECK(execute_pe_icon_extractor(target,9,&icon)==HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND) && !icon,7);
    CHECK(execute_pe_icon_extractor(target,-4,&icon)==HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND) && !icon,8);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\wrong-tree.dll",0,&icon)
          ==HRESULT_FROM_WIN32(ERROR_RESOURCE_TYPE_NOT_FOUND) && !icon,9);
    CHECK(execute_pe_icon_extractor(L"C:\\Icons\\missing-image.dll",0,&icon)
          ==HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND) && !icon,10);
    const WCHAR drift[]=L"C:\\Icons\\drift.dll";
    CHECK(execute_pe_icon_extractor(drift,0,&icon)==S_OK && icon,11);
    HICON large=(HICON)1,small=(HICON)2;
    CHECK(icon_methods(icon)->Extract(icon,drift,0,&large,&small,MAKELONG(32,16))
          ==HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) && !large && !small &&
          !icon_methods(icon)->Release(icon),12);
    int status=successful(0,0);
    if (status) return 100+status;
    status=successful(1,1);
    if (status) return 120+status;
    status=successful(-37,1);
    if (status) return 140+status;
    status=coherent_pair();
    return status ? 160+status : 42;
}

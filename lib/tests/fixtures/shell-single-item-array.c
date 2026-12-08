#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <shlobj.h>

static const GUID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
struct test_item {
    IShellItem iface;
    ULONG refs,adds,drops,attributes,unexpected;
};
static BOOL same_iid(REFIID a,REFIID b)
{
    if (!a || !b || a->Data1!=b->Data1 || a->Data2!=b->Data2 || a->Data3!=b->Data3) return FALSE;
    for (UINT i=0;i<8;++i) if (a->Data4[i]!=b->Data4[i]) return FALSE;
    return TRUE;
}
static ULONG WINAPI item_add(IShellItem *iface)
{
    struct test_item *item=(struct test_item *)iface;
    ++item->adds;
    return ++item->refs;
}
static ULONG WINAPI item_drop(IShellItem *iface)
{
    struct test_item *item=(struct test_item *)iface;
    ++item->drops;
    return --item->refs;
}
static HRESULT WINAPI item_query(IShellItem *iface,REFIID id,void **out)
{
    ++((struct test_item *)iface)->unexpected;
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(id,&unknown_id) && !same_iid(id,&IID_IShellItem)) return E_NOINTERFACE;
    *out=iface;
    item_add(iface);
    return S_OK;
}
static HRESULT WINAPI item_handler(IShellItem *iface,IBindCtx *ctx,REFGUID handler,REFIID iid,void **out)
{
    ++((struct test_item *)iface)->unexpected;
    if (out) *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI item_parent(IShellItem *iface,IShellItem **out)
{
    ++((struct test_item *)iface)->unexpected;
    if (out) *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI item_display(IShellItem *iface,SIGDN kind,LPWSTR *out)
{
    ++((struct test_item *)iface)->unexpected;
    if (out) *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI item_attributes(IShellItem *iface,SFGAOF mask,SFGAOF *out)
{
    ++((struct test_item *)iface)->attributes;
    if (!out) return E_POINTER;
    *out=mask&(SFGAO_FOLDER|SFGAO_CANRENAME);
    return *out==mask ? S_OK : S_FALSE;
}
static HRESULT WINAPI item_compare(IShellItem *iface,IShellItem *other,SICHINTF hint,int *order)
{
    ++((struct test_item *)iface)->unexpected;
    return E_NOTIMPL;
}
static IShellItemVtbl test_vtbl={
    item_query,item_add,item_drop,item_handler,item_parent,item_display,item_attributes,item_compare,
};

static BOOL same_path(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
void start(void)
{
    struct test_item synthetic={{&test_vtbl},1,0,0,0,0};
    void *out=(void *)1;
    if (SHCreateShellItemArrayFromShellItem(NULL,&IID_IShellItemArray,&out)!=E_INVALIDARG || out ||
        SHCreateShellItemArrayFromShellItem(&synthetic.iface,&IID_IShellItemArray,NULL)!=E_POINTER)
        ExitProcess(1);
    out=(void *)1;
    if (SHCreateShellItemArrayFromShellItem(&synthetic.iface,NULL,&out)!=E_INVALIDARG || out)
        ExitProcess(2);
    out=(void *)1;
    if (SHCreateShellItemArrayFromShellItem(&synthetic.iface,&IID_IEnumShellItems,&out)!=E_NOINTERFACE ||
        out || synthetic.refs!=1 || synthetic.adds!=synthetic.drops) ExitProcess(3);

    if (SHCreateShellItemArrayFromShellItem(&synthetic.iface,&unknown_id,&out)!=S_OK || !out ||
        synthetic.refs!=2 || IShellItem_Release(&synthetic.iface)!=1) ExitProcess(4);
    IShellItemArray *arr=NULL;
    if (IUnknown_QueryInterface((IUnknown *)out,&IID_IShellItemArray,(void **)&arr)!=S_OK ||
        IUnknown_Release((IUnknown *)out)!=1 || (void *)arr!=out) ExitProcess(5);
    DWORD count=0;
    IShellItem *item=NULL;
    if (IShellItemArray_GetCount(arr,&count)!=S_OK || count!=1 ||
        IShellItemArray_GetItemAt(arr,0,&item)!=S_OK || item!=&synthetic.iface ||
        IShellItem_Release(item)!=1) ExitProcess(6);
    item=(IShellItem *)1;
    if (IShellItemArray_GetItemAt(arr,1,&item)!=E_FAIL || item ||
        IShellItemArray_GetItemAt(arr,(DWORD)-1,&item)!=E_FAIL || item) ExitProcess(7);

    SFGAOF attr;
    if (IShellItemArray_GetAttributes(arr,SIATTRIBFLAGS_AND,SFGAO_FOLDER,&attr)!=S_OK ||
        attr!=SFGAO_FOLDER ||
        IShellItemArray_GetAttributes(arr,SIATTRIBFLAGS_OR,SFGAO_FOLDER|SFGAO_FILESYSTEM,&attr)!=S_FALSE ||
        attr!=SFGAO_FOLDER || synthetic.attributes!=2) ExitProcess(8);
    out=(void *)1;
    if (IShellItemArray_GetPropertyStore(arr,GPS_DEFAULT,&unknown_id,&out)!=E_NOTIMPL || out)
        ExitProcess(9);

    IEnumShellItems *it=NULL,*clone=NULL;
    if (IShellItemArray_EnumItems(arr,&it)!=S_OK || IEnumShellItems_Clone(it,&clone)!=S_OK ||
        IShellItemArray_Release(arr)!=2 || synthetic.refs!=1) ExitProcess(10);
    IShellItem *values[2]={NULL,NULL};
    ULONG fetched=9;
    if (IEnumShellItems_Next(it,2,values,&fetched)!=S_FALSE || fetched!=1 ||
        values[0]!=&synthetic.iface || IShellItem_Release(values[0])!=1 ||
        IEnumShellItems_Skip(it,1)!=S_FALSE) ExitProcess(11);
    if (IEnumShellItems_Next(clone,1,values,NULL)!=S_OK ||
        values[0]!=&synthetic.iface || IShellItem_Release(values[0])!=1) ExitProcess(12);
    if (IEnumShellItems_Reset(it)!=S_OK || IEnumShellItems_Next(it,1,values,&fetched)!=S_OK ||
        fetched!=1 || values[0]!=&synthetic.iface || IShellItem_Release(values[0])!=1 ||
        IEnumShellItems_Release(it)!=0 || synthetic.refs!=1 ||
        IEnumShellItems_Release(clone)!=0 || synthetic.refs || synthetic.drops!=synthetic.adds+1 ||
        synthetic.attributes!=2 || synthetic.unexpected) ExitProcess(13);

    LPCWSTR cmd=GetCommandLineW(),end=cmd;
    while (*end) ++end;
    if (!(end>cmd && end[-1]==L'1')) ExitProcess(42);

    const WCHAR target[]=L"C:\\Tools\\日本.ExE";
    if (SHCreateItemFromParsingName(target,NULL,&IID_IShellItem,(void **)&item)!=S_OK)
        ExitProcess(14);
    IShellItem *retained=NULL;
    if (SHCreateShellItemArrayFromShellItem(item,&IID_IShellItemArray,(void **)&arr)!=S_OK ||
        IShellItemArray_GetItemAt(arr,0,&retained)!=S_OK || retained!=item ||
        IShellItem_Release(item)!=2 || IShellItemArray_Release(arr)!=0)
        ExitProcess(15);
    PWSTR path=NULL;
    if (IShellItem_GetDisplayName(retained,SIGDN_FILESYSPATH,&path)!=S_OK ||
        !same_path(path,target) || IShellItem_Release(retained)!=0 ||
        !HeapFree(GetProcessHeap(),0,path)) ExitProcess(16);
    ExitProcess(42);
}

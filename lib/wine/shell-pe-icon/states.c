#define COBJMACROS
#include "extractor.h"

/* Test-only immutable counterpart to separately setting normal/open icons
 * through IDefaultExtractIconInit. No private native API or activation. */
struct visual_states {
    struct execute_icon_iface iface;
    LONG refs;
    IExtractIconW *normal, *open;
};
static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_icon={0x000214fa,0,0,{0xc0,0,0,0,0,0,0,0x46}};

static struct visual_states *states(IExtractIconW *icon)
{ return (struct visual_states *)icon; }

static BOOL equal(REFIID a,REFIID b)
{
    for (UINT i=0;i<sizeof(IID);i++)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static ULONG WINAPI add(IExtractIconW *icon)
{ return InterlockedIncrement(&states(icon)->refs); }

static ULONG WINAPI release(IExtractIconW *icon)
{
    struct visual_states *s=states(icon);
    const ULONG n=InterlockedDecrement(&s->refs);
    if (!n) {
        icon_methods(s->normal)->Release(s->normal);
        icon_methods(s->open)->Release(s->open);
        HeapFree(GetProcessHeap(),0,s);
    }
    return n;
}
static HRESULT WINAPI query(IExtractIconW *icon,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!equal(iid,&iid_icon) && !equal(iid,&iid_unknown)) return E_NOINTERFACE;
    add(icon);
    *out=icon;
    return S_OK;
}
static HRESULT WINAPI location(IExtractIconW *icon,UINT flags,PWSTR file,UINT capacity,INT *index,UINT *out_flags)
{
    struct visual_states *s=states(icon);
    IExtractIconW *selected;
    if (flags==GIL_FORSHELL) selected=s->normal;
    else if (flags==(GIL_FORSHELL|GIL_OPENICON)) selected=s->open;
    else {
        if (file && capacity) *file=0;
        if (index) *index=0;
        if (out_flags) *out_flags=0;
        return E_NOTIMPL;
    }
    return icon_methods(selected)->GetIconLocation(selected,0,file,capacity,index,out_flags);
}
static HRESULT WINAPI extract(IExtractIconW *icon,PCWSTR file,UINT index,HICON *large,HICON *small,UINT sizes)
{
    struct visual_states *s=states(icon);
    HRESULT hr=icon_methods(s->normal)->Extract(s->normal,file,index,large,small,sizes);
    if (hr==E_INVALIDARG)
        hr=icon_methods(s->open)->Extract(s->open,file,index,large,small,sizes);
    return hr;
}
static const struct execute_icon_vtable vtable={query,add,release,location,extract};

HRESULT WINAPI ExecuteTestCreateShellVisualStates(PCWSTR normal_file,INT normal_index,
                                                   PCWSTR open_file,INT open_index,IExtractIconW **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!normal_file || !open_file) return E_INVALIDARG;
    const HANDLE heap=GetProcessHeap();
    struct visual_states *s=HeapAlloc(heap,0,sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    s->iface.vtable=&vtable;
    s->refs=1;
    HRESULT hr=execute_pe_icon_extractor(normal_file,normal_index,&s->normal);
    if (SUCCEEDED(hr)) {
        hr=execute_pe_icon_extractor(open_file,open_index,&s->open);
        if (FAILED(hr)) icon_methods(s->normal)->Release(s->normal);
    }
    if (FAILED(hr)) HeapFree(heap,0,s);
    else *out=(IExtractIconW *)&s->iface;
    return hr;
}

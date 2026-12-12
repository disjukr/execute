/* Compact guest adapters for Wine dataexchange. */
#include "dragdrop-events.h"

static const WCHAR dragdrop_name[]=L"Windows.ApplicationModel.DataTransfer.DragDrop.Core.CoreDragDropManager";

static HRESULT dragdrop_copy_iids(const IID *source,ULONG count,ULONG *iid_count,IID **iids)
{
    if (!iid_count || !iids) return E_POINTER;
    *iid_count=0;
    *iids=CoTaskMemAlloc(count*sizeof(**iids));
    if (!*iids) return E_OUTOFMEMORY;
    string_copy(*iids,source,count*sizeof(**iids));
    *iid_count=count;
    return S_OK;
}

static HRESULT guest_dragdrop_validate_window(HWND *window)
{
    HWND hwnd=*window;
    unsigned words[4]={0};
    if (!hwnd || (UINT_PTR)hwnd>UINT32_MAX ||
        !GuiRequest(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_FULL_HANDLE,words) || words[0])
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    hwnd=(HWND)(UINT_PTR)words[1];
    if (!GuiRequest(hwnd,GUI_IS_WINDOW,0,NULL) || GuiRequest(hwnd,GUI_IS_WINDOW_IN_DESTROY,0,NULL))
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);

    if (GuiRequest(NULL,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_DESKTOP,words) &&
        !words[0] && words[1]==(UINT_PTR)hwnd) return E_ACCESSDENIED;
    if (!GuiRequest(hwnd,GUI_QUERY_WINDOW_THREAD,0,words) || words[0] || !words[1])
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (words[2]!=GetCurrentProcessId()) return E_ACCESSDENIED;
    if (words[1]!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    *window=hwnd;
    return S_OK;
}

static HRESULT guest_main_hwnd(HWND *hwnd)
{
    static const IID interop={0x45d64a29,0xa63e,0x4cb6,{0xb4,0x98,0x57,0x81,0xd2,0x98,0xcb,0x4f}};
    IUnknown *access=NULL;
    HRESULT hr;
    *hwnd=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId() || !guest_core_window)
        return E_NOTIMPL;
    hr=IInspectable_QueryInterface(guest_core_window,&interop,(void **)&access);
    if (FAILED(hr)) return hr;
    /* ICoreWindowInterop::get_WindowHandle */
    typedef HRESULT (WINAPI *get_handle)(IUnknown *,HWND *);
    hr=((get_handle *)access->lpVtbl)[3](access,hwnd);
    IUnknown_Release(access);
    return hr;
}

#include "wine-dataexchange.inc"

static HRESULT guest_dragdrop_factory(REFIID iid,void **out)
{
    return dataexchange_QueryInterface(&dataexchange.IActivationFactory_iface,iid,out);
}

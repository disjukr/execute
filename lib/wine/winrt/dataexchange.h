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

#include "wine-dataexchange.inc"

static HRESULT guest_dragdrop_factory(REFIID iid,void **out)
{
    return dataexchange_QueryInterface(&dataexchange.IActivationFactory_iface,iid,out);
}

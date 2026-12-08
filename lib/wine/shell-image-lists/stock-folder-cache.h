/* Private, compiled only into the explicit stock-folder diagnostic.
 * No path association, desktop.ini selection, fallback, or native ordinal. */
#include "wine-stock-folder-bytes.h"

struct stock_folder_entry { const BYTE *ico; size_t length; INT index; };
static struct stock_folder_entry stock_folders[]={
    {wine_stock_folder_4,sizeof(wine_stock_folder_4),-1},
    {wine_stock_folder_5,sizeof(wine_stock_folder_5),-1},
};

/* Keys are the two disjoint compiled Wine resource identities, not arbitrary
 * file paths or the caller's chosen label. Entries never transfer between
 * process modules or survive pair retirement. The pair cannot be recreated in
 * this module after retirement, even while a caller holds an IImageList ref. */
HRESULT WINAPI ExecuteTestGetPinnedStockFolderIndex(UINT resource_id,INT *index)
{
    if (!index) return E_POINTER;
    *index=-1;
    if (resource_id!=4 && resource_id!=5) return E_INVALIDARG;
    if (InterlockedCompareExchange(&state,LIVE,LIVE)!=LIVE || GetCurrentThreadId()!=builder_tid ||
        !owner || !backend.module || GetModuleHandleW(L"comctl32.dll")!=backend.module)
        return E_ACCESSDENIED;
    struct stock_folder_entry *entry=stock_folders+(resource_id-4);
    const INT count=backend.count(small_list);
    if (count<ALIAS_COUNT || backend.count(large_list)!=count ||
        backend.borrow(owner,SMALL_SIDE)!=small_list || backend.borrow(owner,LARGE_SIDE)!=large_list)
        return E_ACCESSDENIED;
    if (entry->index>=0) {
        if (entry->index<ALIAS_COUNT || entry->index>=count) return E_ACCESSDENIED;
        *index=entry->index;
        return S_OK;
    }
    struct append_provider api;
    if (!mapped_append(backend.module,&api)) return E_NOTIMPL;
    const HANDLE heap=GetProcessHeap();
    struct execute_icon_pair *decoded=HeapAlloc(heap,0,sizeof(*decoded));
    if (!decoded) return E_OUTOFMEMORY;
    BYTE mask[LARGE_EDGE*4];
    HRESULT hr=HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
    if (execute_shell_icon32_decode(entry->ico,entry->length,SMALL_EDGE,
                                    decoded->small,sizeof(decoded->small),mask,SMALL_EDGE*4) &&
        execute_shell_icon32_decode(entry->ico,entry->length,LARGE_EDGE,
                                    decoded->large,sizeof(decoded->large),mask,LARGE_EDGE*4)) {
        INT committed=-1;
        hr=append_tiles(&api,owner,decoded->small,decoded->large,&committed);
        if (hr==S_OK) {
            if (committed!=count || backend.count(small_list)!=count+1 ||
                backend.count(large_list)!=count+1) hr=E_FAIL;
            else *index=entry->index=committed;
        }
    }
    HeapFree(heap,0,decoded);
    return hr;
}

/* Diagnostic only. Use the caller's already mapped guest COMCTL32;
 * no other loader, host UI, or host file access is admitted. */
#include <windows.h>
#include <commctrl.h>
#include "icon32.h"
#include "wine-document-bytes.h"
#ifdef EXECUTE_SHELL_PE_ICON_APPEND
#include "../shell-pe-icon/decode-pair.h"
#endif

enum { SMALL_SIDE,LARGE_SIDE };
enum { EMPTY,BUILDING,LIVE,RETIRING,ENDED };
enum { SMALL_EDGE=16,LARGE_EDGE=32,ALIAS_COUNT=2 };
struct provider
{
#ifdef EXECUTE_SHELL_PE_ICON_APPEND
    HMODULE module;
#endif
    UINT_PTR (WINAPI *begin)(UINT,UINT,UINT);
    BOOL (WINAPI *append)(UINT_PTR,UINT,UINT,UINT64,UINT64);
    BOOL (WINAPI *commit)(UINT_PTR);
    HIMAGELIST (WINAPI *borrow)(UINT_PTR,UINT);
    BOOL (WINAPI *retire)(UINT_PTR);
    INT (WINAPI *count)(HIMAGELIST);
    BOOL (WINAPI *size)(HIMAGELIST,INT *,INT *);
};
static volatile LONG state;
static UINT_PTR owner;
static DWORD builder_tid;
static struct provider backend;
static HIMAGELIST small_list,large_list;
#ifdef EXECUTE_SHELL_PE_ICON_ASYNC
static volatile LONG icon_completion_leases;
#endif

static BOOL mapped_provider(struct provider *out)
{
    const HMODULE module=GetModuleHandleW(L"comctl32.dll");
    if (!module) return FALSE;
#ifdef EXECUTE_SHELL_PE_ICON_APPEND
    out->module=module;
#endif
#define NEED(member,name) do { \
    out->member=(__typeof__(out->member))GetProcAddress(module,name); \
    if (!out->member) return FALSE; \
} while (0)
    NEED(begin,"ExecuteBeginOwnedImageListPair");
    NEED(append,"ExecuteAppendOwnedImageListPixels");
    NEED(commit,"ExecuteCommitOwnedImageListPair");
    NEED(borrow,"ExecuteBorrowOwnedImageListPair");
    NEED(retire,"ExecuteRetireOwnedImageListPair");
    NEED(count,"ImageList_GetImageCount");
    NEED(size,"ImageList_GetIconSize");
#undef NEED
    return TRUE;
}
static BOOL provide_strip(const struct provider *p,UINT_PTR cookie,UINT side,UINT edge)
{
    BYTE mask[LARGE_EDGE*4];
    const UINT size=edge*edge*4;
    const HANDLE heap=GetProcessHeap();
    BYTE *pixels=HeapAlloc(heap,0,size);
    if (!pixels) return FALSE;
    BOOL ok=execute_shell_icon32_decode(wine_document_ico,sizeof(wine_document_ico),edge,
                                        pixels,size,mask,edge*4);
    /* Wine's IDI_SHELL_FILE - 1 and -IDI_SHELL_FILE aliases occupy
     * separate indices. The provider receives repeated rows, not frames. */
    for (UINT y=0;ok && y<edge;++y)
        for (UINT i=0;ok && i<ALIAS_COUNT;++i)
            for (UINT x=0;ok && x<edge;x+=4) {
                const BYTE *src=pixels+(y*edge+x)*4;
                UINT64 low=0,high=0;
                for (UINT j=0;j<8;++j) {
                    low|=(UINT64)src[j]<<(8*j);
                    high|=(UINT64)src[8+j]<<(8*j);
                }
                ok=p->append(cookie,side,4,low,high);
            }
    HeapFree(heap,0,pixels);
    return ok;
}
static BOOL realized(const struct provider *p,HIMAGELIST list,INT edge)
{
    INT width=0,height=0;
    return list && p->count(list)==ALIAS_COUNT && p->size(list,&width,&height) &&
        width==edge && height==edge;
}
static BOOL construct_pair(void)
{
    struct provider p;
    if (!mapped_provider(&p)) return FALSE;
    const UINT_PTR cookie=p.begin(SMALL_EDGE,LARGE_EDGE,ALIAS_COUNT);
    if (!cookie) return FALSE;
    if (provide_strip(&p,cookie,SMALL_SIDE,SMALL_EDGE) &&
        provide_strip(&p,cookie,LARGE_SIDE,LARGE_EDGE) && p.commit(cookie)) {
        const HIMAGELIST small=p.borrow(cookie,SMALL_SIDE),large=p.borrow(cookie,LARGE_SIDE);
        if (small!=large && realized(&p,small,SMALL_EDGE) && realized(&p,large,LARGE_EDGE)) {
            backend=p;
            owner=cookie;
            builder_tid=GetCurrentThreadId();
            large_list=large;
            small_list=small;
            return TRUE;
        }
    }
    if (!p.retire(cookie)) InterlockedExchange(&state,ENDED);
    return FALSE;
}

BOOL WINAPI Shell_GetImageLists(HIMAGELIST *large,HIMAGELIST *small)
{
    if (large) *large=NULL;
    if (small) *small=NULL;
    const LONG prior=InterlockedCompareExchange(&state,BUILDING,EMPTY);
    if (prior==EMPTY) {
        if (!construct_pair()) {
            InterlockedCompareExchange(&state,EMPTY,BUILDING);
            return FALSE;
        }
        InterlockedExchange(&state,LIVE);
    } else if (prior!=LIVE) return FALSE;

    if (large) *large=large_list;
    if (small) *small=small_list;
    return TRUE;
}

/* Test-only call for an already quiesced list, on the initializer thread.
 * Do not expose an ordinary API that can outdate borrowed handles. */
BOOL WINAPI ExecuteTestRetireShellImageLists(void)
{
#ifdef EXECUTE_SHELL_PE_ICON_ASYNC
    if (InterlockedCompareExchange(&icon_completion_leases,0,0)) return FALSE;
#endif
    if (InterlockedCompareExchange(&state,RETIRING,LIVE)!=LIVE) return FALSE;
    if (GetCurrentThreadId()!=builder_tid || !backend.retire(owner)) {
        InterlockedExchange(&state,LIVE);
        return FALSE;
    }
    small_list=large_list=NULL;
    owner=0;
    InterlockedExchange(&state,ENDED);
    return TRUE;
}

#ifdef EXECUTE_SHELL_PE_ICON_APPEND
struct append_provider {
    UINT_PTR (WINAPI *begin)(UINT_PTR,UINT,UINT);
    BOOL (WINAPI *stage)(UINT_PTR,UINT_PTR,UINT,UINT,UINT64,UINT64);
    INT (WINAPI *commit)(UINT_PTR,UINT_PTR);
    BOOL (WINAPI *abort)(UINT_PTR,UINT_PTR);
};

static BOOL stage_decoded(const struct append_provider *p,UINT_PTR cookie,UINT_PTR tx,
                          UINT which,const BYTE *tile,UINT texels)
{
    for (UINT i=0;i<texels;i+=4) {
        const BYTE *src=tile+i*4;
        UINT64 low=0,high=0;
        for (UINT j=0;j<8;++j) {
            low|=(UINT64)src[j]<<(8*j);
            high|=(UINT64)src[8+j]<<(8*j);
        }
        if (!p->stage(cookie,tx,which,4,low,high)) return FALSE;
    }
    return TRUE;
}

static BOOL mapped_append(HMODULE module,struct append_provider *api)
{
    *api=(struct append_provider){
        (__typeof__(api->begin))GetProcAddress(module,"ExecuteBeginOwnedImageListAppend"),
        (__typeof__(api->stage))GetProcAddress(module,"ExecuteStageOwnedImageListAppendPixels"),
        (__typeof__(api->commit))GetProcAddress(module,"ExecuteCommitOwnedImageListAppend"),
        (__typeof__(api->abort))GetProcAddress(module,"ExecuteAbortOwnedImageListAppend"),
    };
    return api->begin && api->stage && api->commit && api->abort;
}

static HRESULT append_tiles(const struct append_provider *api,UINT_PTR cookie,
                            const BYTE *small,const BYTE *large,INT *index)
{
    const UINT_PTR tx=api->begin(cookie,SMALL_EDGE,LARGE_EDGE);
    if (!tx) return E_FAIL;
    INT added=-1;
    if (stage_decoded(api,cookie,tx,SMALL_SIDE,small,SMALL_EDGE*SMALL_EDGE) &&
        stage_decoded(api,cookie,tx,LARGE_SIDE,large,LARGE_EDGE*LARGE_EDGE))
        added=api->commit(cookie,tx);
    if (added>=0) {
        *index=added;
        return S_OK;
    }
    api->abort(cookie,tx);
    return E_FAIL;
}

/* Test-only handoff into the exact already published #71 pair. No native
 * Shell ordinal, cache key or host extraction. The caller must own the
 * existing pair on this same guest thread. */
HRESULT WINAPI ExecuteTestAppendPeImageListIcon(PCWSTR path,INT selector,INT *index)
{
    if (!index) return E_POINTER;
    *index=-1;
    if (InterlockedCompareExchange(&state,LIVE,LIVE)!=LIVE ||
        GetCurrentThreadId()!=builder_tid) return E_ACCESSDENIED;
    const UINT_PTR cookie=owner;
    const HMODULE module=backend.module;
    if (!cookie || !module || GetModuleHandleW(L"comctl32.dll")!=module) return E_ACCESSDENIED;
    struct append_provider api;
    if (!mapped_append(module,&api)) return E_NOTIMPL;
    const HANDLE heap=GetProcessHeap();
    struct execute_icon_pair *decoded=HeapAlloc(heap,0,sizeof(*decoded));
    if (!decoded) return E_OUTOFMEMORY;
    HRESULT status=execute_pe_icon_decode_pair_path(path,selector,decoded);
    if (SUCCEEDED(status)) {
        /* The guest filesystem call may yield. Recheck the original pair
         * before staging anything visible to the provider. */
        if (InterlockedCompareExchange(&state,LIVE,LIVE)!=LIVE ||
            owner!=cookie || backend.module!=module || GetCurrentThreadId()!=builder_tid) status=E_ACCESSDENIED;
        else status=append_tiles(&api,cookie,decoded->small,decoded->large,index);
    }
    HeapFree(heap,0,decoded);
    return status;
}
#endif

#ifdef EXECUTE_SHELL_PE_ICON_ASYNC
#include "../shell-pe-icon/async-completion.h"
#endif

#ifdef EXECUTE_SHELL_STOCK_FOLDER_CACHE
#include "stock-folder-cache.h"
#endif

/* Diagnostic only. Use the caller's already mapped guest COMCTL32;
 * no other loader, host UI, or host file access is admitted. */
#include <windows.h>
#include <commctrl.h>
#include "icon32.h"
#include "wine-document-bytes.h"

enum { SMALL_SIDE,LARGE_SIDE };
enum { EMPTY,BUILDING,LIVE,RETIRING,ENDED };
enum { SMALL_EDGE=16,LARGE_EDGE=32,ALIAS_COUNT=2 };
struct provider
{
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

static BOOL mapped_provider(struct provider *out)
{
    const HMODULE module=GetModuleHandleW(L"comctl32.dll");
    if (!module) return FALSE;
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

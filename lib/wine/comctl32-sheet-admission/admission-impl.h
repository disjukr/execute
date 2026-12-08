#include "../comctl32-sheet-admission/admission.h"
#include <intrin.h>

_Static_assert(sizeof(PROPSHEETHEADERW)==0x60 && offsetof(PROPSHEETHEADERW,phpage)==0x38 &&
               offsetof(PROPSHEETHEADERW,pfnCallback)==0x40,"AMD64 handle-array sheet header");
#define EXACT_SHEET_FLAGS (PSH_USEICONID|PSH_NOCONTEXTHELP)

struct sheet_reservation {
    struct sheet_reservation *next;
    UINT_PTR handle;
    DWORD tid;
    BOOL adopted;
    struct sheet_admission_snapshot snapshot;
    struct sheet_slot {
        HPROPSHEETPAGE token;
        struct owned_page *page; /* Only valid under the same page lock. */
    } slots[];
};
static struct sheet_reservation *sheets;
static UINT_PTR next_sheet;

static struct sheet_reservation **sheet_slot(UINT_PTR handle)
{
    struct sheet_reservation **link=&sheets;
    while (*link && (*link)->handle!=handle) link=&(*link)->next;
    return link;
}

static BOOL eligible_owner(HWND owner,DWORD tid)
{
    return owner && IsWindow(owner) && IsWindowVisible(owner) && IsWindowEnabled(owner) &&
        GetActiveWindow()==owner && GetWindowThreadProcessId(owner,NULL)==tid &&
        GetAncestor(owner,GA_ROOT)==owner;
}

UINT_PTR WINAPI ExecuteReserveSheetPages(const PROPSHEETHEADERW *input)
{
    if (!input || input->dwSize!=sizeof(*input)) return 0;
    /* Capture the caller's fixed-size header before any calls can yield:
       count, array address and validation must refer to one owned snapshot. */
    PROPSHEETHEADERW copied_header;
    __movsb((BYTE *)&copied_header,(const BYTE *)input,sizeof(copied_header));
    const PROPSHEETHEADERW *header=&copied_header;
    if (header->dwSize!=sizeof(*header) ||
        (header->dwFlags&~PSH_NOAPPLYNOW)!=EXACT_SHEET_FLAGS || !header->hInstance ||
        !header->pszIcon || !IS_INTRESOURCE(header->pszIcon) ||
        !header->pszCaption || IS_INTRESOURCE(header->pszCaption) ||
        header->nStartPage || !header->nPages || header->nPages>MAXPROPPAGES || !header->phpage ||
        header->pfnCallback || header->hbmWatermark || header->hplWatermark || header->hbmHeader)
        return 0;
    DWORD tid=GetCurrentThreadId();
    if (!eligible_owner(header->hwndParent,tid)) return 0;
    const UINT count=header->nPages;
    HANDLE heap=GetProcessHeap();
    struct sheet_reservation *lease=HeapAlloc(heap,HEAP_ZERO_MEMORY,
        offsetof(struct sheet_reservation,slots)+count*sizeof(struct sheet_slot));
    if (!lease) return 0;
    lease->tid=tid;
    lease->snapshot.owner=header->hwndParent;
    lease->snapshot.instance=header->hInstance;
    lease->snapshot.icon=(UINT)(UINT_PTR)header->pszIcon;
    lease->snapshot.flags=header->dwFlags;
    lease->snapshot.count=count;
    UINT len=0;
    for (;len<ARRAYSIZE(lease->snapshot.caption);++len) {
        WCHAR ch=header->pszCaption[len];
        lease->snapshot.caption[len]=ch;
        if (!ch) break;
    }
    if (!len || len==ARRAYSIZE(lease->snapshot.caption)) goto fail;
    /* The later dialog owner must repeat the ownership check at creation;
       this only admits actual currently eligible windows. */
    if (!eligible_owner(lease->snapshot.owner,tid)) goto fail;
    for (UINT i=0;i<count;++i) lease->slots[i].token=header->phpage[i];

    EnterCriticalSection(&page_lock);
    BOOL valid=next_sheet<(UINTPTR_MAX>>16);
    for (UINT i=0;i<count && valid;++i) {
        struct owned_page *page=*find_page(lease->slots[i].token);
        if (!page || page->reservation) {valid=FALSE;break;}
        for (UINT earlier=0;earlier<i;++earlier)
            if (lease->slots[earlier].page==page) {valid=FALSE;break;}
        lease->slots[i].page=page;
    }
    UINT_PTR handle=0;
    if (valid) {
        for (UINT i=0;i<count;++i) lease->slots[i].page->reservation=lease;
        handle=lease->handle=(++next_sheet<<16)|0x5348u;
        lease->next=sheets;
        sheets=lease;
    }
    LeaveCriticalSection(&page_lock);
    if (handle) return handle;
fail:
    HeapFree(heap,0,lease);
    return 0;
}

BOOL WINAPI ExecuteReadSheetReservation(UINT_PTR ticket,UINT index,struct sheet_admission_snapshot *output)
{
    if (!output) return FALSE;
    struct sheet_admission_snapshot copy;
    DWORD tid=GetCurrentThreadId();
    BOOL found=FALSE;
    EnterCriticalSection(&page_lock);
    struct sheet_reservation *lease=*sheet_slot(ticket);
    if (lease && lease->tid==tid && index<lease->snapshot.count) {
        __movsb((BYTE *)&copy,(const BYTE *)&lease->snapshot,sizeof(copy));
        copy.page=lease->slots[index].token;
        found=TRUE;
    }
    LeaveCriticalSection(&page_lock);
    if (found) __movsb((BYTE *)output,(const BYTE *)&copy,sizeof(copy));
    return found;
}

BOOL WINAPI ExecuteAdoptReservedSheetPages(UINT_PTR ticket)
{
    DWORD tid=GetCurrentThreadId();
    HWND owner=NULL;
    EnterCriticalSection(&page_lock);
    struct sheet_reservation *lease=*sheet_slot(ticket);
    if (lease && lease->tid==tid && !lease->adopted) owner=lease->snapshot.owner;
    LeaveCriticalSection(&page_lock);
    if (!eligible_owner(owner,tid)) return FALSE;
    /* Re-read the uniquely typed handle after the USER calls. An abort or
       reentrant user action cannot publish a reservation that has retired. */
    BOOL adopted=FALSE;
    EnterCriticalSection(&page_lock);
    lease=*sheet_slot(ticket);
    if (lease && lease->tid==tid && !lease->adopted && lease->snapshot.owner==owner)
        adopted=lease->adopted=TRUE;
    LeaveCriticalSection(&page_lock);
    return adopted;
}

BOOL WINAPI ExecuteCloseSheetReservation(UINT_PTR ticket)
{
    DWORD tid=GetCurrentThreadId();
    EnterCriticalSection(&page_lock);
    struct sheet_reservation **slot=sheet_slot(ticket),*lease=*slot;
    if (!lease || lease->tid!=tid) {LeaveCriticalSection(&page_lock);return FALSE;}
    *slot=lease->next;
    for (UINT i=0;i<lease->snapshot.count;++i) {
        struct owned_page *page=lease->slots[i].page;
        if (lease->adopted) {
            struct owned_page **entry=find_page(lease->slots[i].token);
            *entry=page->next; /* Reservations prevent public Destroy or any competing claim. */
        }
        page->reservation=NULL;
    }
    LeaveCriticalSection(&page_lock);
    if (lease->adopted)
        for (UINT left=lease->snapshot.count;left>0;--left) release_page(lease->slots[left-1].page);
    HeapFree(GetProcessHeap(),0,lease);
    return TRUE;
}

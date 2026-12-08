/*
 * Common Controls property-page descriptor lifetime (not property sheets).
 * Adapted from Wine dlls/comctl32/propsheet.c, LGPL-2.1-or-later:
 * Copyright 1998 Francis Beaudet
 * Copyright 1999 Thuy Nguyen
 * Copyright 2004 Maxime Bellenge and Filip Navara
 */
#include <windows.h>
#include <commctrl.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(PROPSHEETPAGEW_V1_SIZE==72 && PROPSHEETPAGEW_V2_SIZE==88,
               "this capsule uses the AMD64 property-page ABI");

#ifdef EXECUTE_PAGE_SHEET_ADMISSION_FIXTURE
struct sheet_reservation;
#endif
struct owned_page {
    struct owned_page *next;
#ifdef EXECUTE_PAGE_SHEET_ADMISSION_FIXTURE
    struct sheet_reservation *reservation;
#endif
    HPROPSHEETPAGE token;
    WCHAR *strings[5];
    _Alignas(PROPSHEETPAGEW) BYTE desc[];
};

static struct owned_page *pages;
static UINT_PTR next_serial;
static CRITICAL_SECTION page_lock={.LockCount=-1};

static PROPSHEETPAGEW *desc_of(struct owned_page *page)
{ return (PROPSHEETPAGEW *)page->desc; }

static BOOL copy_string(HANDLE heap, struct owned_page *page, UINT index, const WCHAR **slot)
{
    const WCHAR *text=*slot;
    /* NULL and low-16-bit integer resources are not strings. */
    if (IS_INTRESOURCE(text)) return TRUE;
    SIZE_T chars=0;
    while (text[chars]) {
        if (chars==SIZE_MAX/sizeof(WCHAR)-1) return FALSE;
        ++chars;
    }
    ++chars;
#ifdef EXECUTE_PAGE_FIXTURE_FAIL_COPY
    /* Test-only object: fail after earlier selected strings allocated. */
    if (index==4) return FALSE;
#endif
    WCHAR *copy=HeapAlloc(heap,0,chars*sizeof(*copy));
    if (!copy) return FALSE;
    for (SIZE_T i=0;i<chars;++i) copy[i]=text[i];
    page->strings[index]=copy;
    *slot=copy;
    return TRUE;
}

static void free_page(HANDLE heap, struct owned_page *page)
{
    /* Track the original allocations separately so callback changes to the
     * mutable descriptor cannot turn a borrowed value into owned memory. */
    for (UINT i=0;i<ARRAYSIZE(page->strings);++i)
        if (page->strings[i]) HeapFree(heap,0,page->strings[i]);
    HeapFree(heap,0,page);
}

#define ADMITTED_FLAGS (PSP_DLGINDIRECT|PSP_USEHICON|PSP_USEICONID|PSP_USETITLE|PSP_RTLREADING|\
    PSP_HASHELP|PSP_USECALLBACK|PSP_HIDEHEADER|PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE)
#define HAS_MEMBER(bytes,member) ((bytes)>=offsetof(PROPSHEETPAGEW,member)+sizeof(((PROPSHEETPAGEW *)0)->member))

HPROPSHEETPAGE WINAPI execute_CreatePropertySheetPageW(const PROPSHEETPAGEW *input)
{
    if (!input || input->dwSize<PROPSHEETPAGEW_V1_SIZE) return NULL;
    const DWORD size=input->dwSize;
    DWORD flags=input->dwFlags;
    if ((flags&~ADMITTED_FLAGS) || ((flags&PSP_USEHICON)&&(flags&PSP_USEICONID))) return NULL;
    if (flags&PSP_HIDEHEADER) flags&=~(PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE);
    if (((flags&PSP_USEHEADERTITLE) && !HAS_MEMBER(size,pszHeaderTitle)) ||
        ((flags&PSP_USEHEADERSUBTITLE) && !HAS_MEMBER(size,pszHeaderSubTitle))) return NULL;
    /* Supply aligned, zero-padded storage for known fields; preserve every
     * caller-declared byte, including an extension tail, as Wine does. */
    const SIZE_T capacity=size>sizeof(PROPSHEETPAGEW) ? size : sizeof(PROPSHEETPAGEW);
    if (capacity>SIZE_MAX-offsetof(struct owned_page,desc)) return NULL;
    HANDLE heap=GetProcessHeap();
    struct owned_page *page=HeapAlloc(heap,HEAP_ZERO_MEMORY,offsetof(struct owned_page,desc)+capacity);
    if (!page) return NULL;
    const BYTE *bytes=(const BYTE *)input;
    for (DWORD i=0;i<size;++i) page->desc[i]=bytes[i];
    PROPSHEETPAGEW *desc=desc_of(page);
    desc->dwFlags=flags;
    if ((!(flags&PSP_DLGINDIRECT) && !copy_string(heap,page,0,&desc->pszTemplate)) ||
        ((flags&PSP_USEICONID) && !copy_string(heap,page,1,&desc->pszIcon)) ||
        ((flags&PSP_USETITLE) && !copy_string(heap,page,2,&desc->pszTitle)) ||
        ((flags&PSP_USEHEADERTITLE) && !copy_string(heap,page,3,&desc->pszHeaderTitle)) ||
        ((flags&PSP_USEHEADERSUBTITLE) && !copy_string(heap,page,4,&desc->pszHeaderSubTitle)))
        goto fail;

    /* Opaque typed, non-reused values: do not dereference HWNDs or unknown
     * handles in Destroy or accidentally reaccept a recycled heap address. */
    EnterCriticalSection(&page_lock);
    if (next_serial<INT32_MAX)
        page->token=(HPROPSHEETPAGE)((++next_serial<<16)|0x5034);
    LeaveCriticalSection(&page_lock);
    if (!page->token) goto fail;
    if (size>PROPSHEETPAGEW_V1_SIZE && (flags&PSP_USECALLBACK) && desc->pfnCallback)
        desc->pfnCallback(NULL,PSPCB_ADDREF,desc);

    /* Guest callbacks can reenter this capsule. No lock is held while
     * calling them, and this handle is not visible until create returns. */
    const HPROPSHEETPAGE token=page->token;
    EnterCriticalSection(&page_lock);
    page->next=pages;
    pages=page;
    LeaveCriticalSection(&page_lock);
    return token;
fail:
    free_page(heap,page);
    return NULL;
}

static struct owned_page **find_page(HPROPSHEETPAGE token)
{
    struct owned_page **slot=&pages;
    while (*slot && (*slot)->token!=token) slot=&(*slot)->next;
    return slot;
}

static void release_page(struct owned_page *page)
{
    PROPSHEETPAGEW *desc=desc_of(page);
    if ((desc->dwFlags&PSP_USECALLBACK) && desc->pfnCallback)
        desc->pfnCallback(NULL,PSPCB_RELEASE,desc);
    free_page(GetProcessHeap(),page);
}

BOOL WINAPI execute_DestroyPropertySheetPage(HPROPSHEETPAGE token)
{
    if (!token) return FALSE;
    EnterCriticalSection(&page_lock);
    struct owned_page **slot=find_page(token),*page=*slot;
#ifdef EXECUTE_PAGE_SHEET_ADMISSION_FIXTURE
    if (page && page->reservation) page=NULL;
#endif
    if (page) *slot=page->next;
    LeaveCriticalSection(&page_lock);
    if (!page) return FALSE;
    release_page(page);
    return TRUE;
}

#ifdef EXECUTE_PAGE_SHEET_ADMISSION_FIXTURE
#include "../comctl32-sheet-admission/admission-impl.h"
#endif

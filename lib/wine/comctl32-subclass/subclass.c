/* SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Scoped Common Controls subclassing, adapted from pinned Wine
 * dlls/comctl32/commctrl.c at 6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987.
 * Copyright 1997 Dimitrie O. Paun, 1998 Juergen Schmied,
 * 1998, 2000 Eric Kohl, 2014-2015 Michael Müller.
 */
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>

#ifdef _WIN64
__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
#else
#define RtlEnterCriticalSection EnterCriticalSection
#define RtlLeaveCriticalSection LeaveCriticalSection
#endif

struct callback {
    struct callback *next;
    SUBCLASSPROC proc;
    UINT_PTR id;
    DWORD_PTR data;
    BOOL removed;
};
struct dispatch {
    struct dispatch *outer;
    struct callback *next;
};
struct subclass {
    struct subclass *next;
    HWND window;
    DWORD owner;
    WNDPROC original;
    struct callback *head;
    struct dispatch *frame;
    BOOL destroying;
};
static struct subclass *live_subclasses;
static RTL_CRITICAL_SECTION registry_lock={.LockCount=-1};
static const WCHAR property[]=L"ExecutePrivateCOMCTL.Subclass";
static LRESULT CALLBACK dispatch_subclass(HWND,UINT,WPARAM,LPARAM);

static BOOL own_window(HWND window,DWORD tid)
{
    DWORD pid=0;
    return window && tid && GetWindowThreadProcessId(window,&pid)==tid &&
        pid==GetCurrentProcessId();
}

/* Property values are never dereferenced. Only our own typed live registry
 * can nominate an allocation; a different thread cannot retire its owner. */
static struct subclass *find_subclass(HWND window,DWORD tid)
{
    RtlEnterCriticalSection(&registry_lock);
    struct subclass *state=live_subclasses;
    while (state && (state->window!=window || state->owner!=tid)) state=state->next;
    RtlLeaveCriticalSection(&registry_lock);
    return state;
}

static void unlink_subclass(struct subclass *state)
{
    RtlEnterCriticalSection(&registry_lock);
    struct subclass **link=&live_subclasses;
    while (*link && *link!=state) link=&(*link)->next;
    if (*link) *link=state->next;
    RtlLeaveCriticalSection(&registry_lock);
}

static struct callback *alloc_callback(SUBCLASSPROC proc,UINT_PTR id,DWORD_PTR data)
{
    struct callback *item=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*item));
    if (item) {
        item->proc=proc;
        item->id=id;
        item->data=data;
    }
    return item;
}

static void sweep(struct subclass *state)
{
    /* Nested calls hold cursor pointers to this list. Until the outermost
     * return, removal changes visibility but cannot reclaim those nodes. */
    if (state->frame) return;
    struct callback **link=&state->head;
    while (*link) {
        struct callback *item=*link;
        if (item->removed || state->destroying) {
            *link=item->next;
            HeapFree(GetProcessHeap(),0,item);
        } else link=&item->next;
    }
    if (state->head) return;
    unlink_subclass(state);
    if (own_window(state->window,state->owner)) {
        if ((WNDPROC)GetWindowLongPtrW(state->window,GWLP_WNDPROC)==dispatch_subclass)
            SetWindowLongPtrW(state->window,GWLP_WNDPROC,(LONG_PTR)state->original);
        if (GetPropW(state->window,property)==state) RemovePropW(state->window,property);
    }
    HeapFree(GetProcessHeap(),0,state);
}

BOOL WINAPI SetWindowSubclass(HWND window,SUBCLASSPROC proc,UINT_PTR id,DWORD_PTR data)
{
    const DWORD tid=GetCurrentThreadId();
    /* Existing compact guest USER has raw local WNDPROCs, but no ANSI
     * CallWindowProc conversion. Do not claim that separate path. */
    if (!proc || !own_window(window,tid) || !IsWindowUnicode(window)) return FALSE;
    struct subclass *state=find_subclass(window,tid);
    if (state) {
        if (state->destroying || GetPropW(window,property)!=state ||
            (WNDPROC)GetWindowLongPtrW(window,GWLP_WNDPROC)!=dispatch_subclass) return FALSE;
        for (struct callback *item=state->head;item;item=item->next) {
            if (!item->removed && item->proc==proc && item->id==id) {
                item->data=data;
                return TRUE;
            }
        }
        struct callback *item=alloc_callback(proc,id,data);
        if (!item) return FALSE;
        item->next=state->head;
        state->head=item;
        return TRUE;
    }

    const WNDPROC original=(WNDPROC)GetWindowLongPtrW(window,GWLP_WNDPROC);
    if (!original || original==dispatch_subclass || GetPropW(window,property)) return FALSE;
    struct callback *item=alloc_callback(proc,id,data);
    if (!item) return FALSE;
    state=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*state));
    if (!state) {HeapFree(GetProcessHeap(),0,item);return FALSE;}
    state->window=window;
    state->owner=tid;
    state->original=original;
    state->head=item;
    if (!SetPropW(window,property,state)) goto fail;
    if ((WNDPROC)SetWindowLongPtrW(window,GWLP_WNDPROC,(LONG_PTR)dispatch_subclass)!=original) {
        if ((WNDPROC)GetWindowLongPtrW(window,GWLP_WNDPROC)==dispatch_subclass)
            SetWindowLongPtrW(window,GWLP_WNDPROC,(LONG_PTR)original);
        if (GetPropW(window,property)==state) RemovePropW(window,property);
        goto fail;
    }
    RtlEnterCriticalSection(&registry_lock);
    state->next=live_subclasses;
    live_subclasses=state;
    RtlLeaveCriticalSection(&registry_lock);
    return TRUE;
fail:
    HeapFree(GetProcessHeap(),0,item);
    HeapFree(GetProcessHeap(),0,state);
    return FALSE;
}

BOOL WINAPI GetWindowSubclass(HWND window,SUBCLASSPROC proc,UINT_PTR id,DWORD_PTR *data)
{
    const DWORD tid=GetCurrentThreadId();
    struct subclass *state=find_subclass(window,tid);
    if (state && GetPropW(window,property)==state) {
        for (const struct callback *item=state->head;item;item=item->next) {
            if (!item->removed && item->proc==proc && item->id==id) {
                if (data) *data=item->data;
                return TRUE;
            }
        }
    }
    if (data) *data=0;
    return FALSE;
}

BOOL WINAPI RemoveWindowSubclass(HWND window,SUBCLASSPROC proc,UINT_PTR id)
{
    const DWORD tid=GetCurrentThreadId();
    if (!proc || !own_window(window,tid)) return FALSE;
    struct subclass *state=find_subclass(window,tid);
    if (!state || GetPropW(window,property)!=state) return FALSE;
    for (struct callback *item=state->head;item;item=item->next) {
        if (!item->removed && item->proc==proc && item->id==id) {
            item->removed=TRUE;
            sweep(state);
            return TRUE;
        }
    }
    return FALSE;
}

static LRESULT next_proc(struct subclass *state,UINT msg,WPARAM w,LPARAM l)
{
    struct callback *item=state->frame ? state->frame->next : NULL;
    while (item && item->removed) item=item->next;
    if (state->frame) state->frame->next=item ? item->next : NULL;
    if (item) return item->proc(state->window,msg,w,l,item->id,item->data);
    return CallWindowProcW(state->original,state->window,msg,w,l);
}

LRESULT WINAPI DefSubclassProc(HWND window,UINT msg,WPARAM w,LPARAM l)
{
    const DWORD tid=GetCurrentThreadId();
    if (!own_window(window,tid)) return 0;
    struct subclass *state=find_subclass(window,tid);
    return state && GetPropW(window,property)==state ? next_proc(state,msg,w,l) : 0;
}

static LRESULT CALLBACK dispatch_subclass(HWND window,UINT msg,WPARAM w,LPARAM l)
{
    const DWORD tid=GetCurrentThreadId();
    if (!own_window(window,tid)) return 0;
    struct subclass *state=find_subclass(window,tid);
    if (!state) return 0;
    if (msg==WM_NCDESTROY) state->destroying=TRUE;

    /* If a caller tampered with our marker, forward the active message to
     * the recorded original without executing or dereferencing that value. */
    struct dispatch frame={state->frame,GetPropW(window,property)==state ? state->head : NULL};
    state->frame=&frame;
    const LRESULT result=next_proc(state,msg,w,l);
    state->frame=frame.outer;
    sweep(state);
    return result;
}

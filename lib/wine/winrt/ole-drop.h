#ifndef EXECUTE_OLE_DROP_H
#define EXECUTE_OLE_DROP_H

#include "../../process/process-services.h"

typedef LRESULT (CALLBACK *drop_subclass_proc)(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
struct ole_drop_registration
{
    IDropTarget *target;
    BOOL (WINAPI *transport)(HWND,UINT,unsigned *);
    BOOL (WINAPI *remove)(HWND,drop_subclass_proc,UINT_PTR);
    LRESULT (WINAPI *next)(HWND,UINT,WPARAM,LPARAM);
    BOOL (WINAPI *screen)(HWND,POINT *);
};

struct ole_drop_packet
{
    UINT token;
    LONG x,y;
    DWORD keys;
    UINT64 text; /* fixed-width address for the GUI transport */
};

static const WCHAR ole_drop_property[]=L"Execute.OleDropTarget";
static LRESULT CALLBACK ole_drop_window(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);

static BOOL drop_is_registered(HWND window,struct ole_drop_registration *expected)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HANDLE (WINAPI *get)(HWND,LPCWSTR)=(void *)GetProcAddress(user,"GetPropW");
    return get && get(window,ole_drop_property)==(HANDLE)expected;
}

static void release_drop_target(HWND window,struct ole_drop_registration *registration)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HANDLE (WINAPI *remove_prop)(HWND,LPCWSTR)=(void *)GetProcAddress(user,"RemovePropW");
    remove_prop(window,ole_drop_property);
    registration->transport(window,GUEST_OLE_TEXT_DROP_REVOKE,NULL);
    registration->remove(window,ole_drop_window,0);
    registration->target->lpVtbl->Release(registration->target);
    HeapFree(GetProcessHeap(),0,registration);
}

static LRESULT CALLBACK ole_drop_window(HWND window,UINT message,WPARAM wparam,LPARAM lparam,
                                       UINT_PTR id,DWORD_PTR value)
{
    struct ole_drop_registration *registration=(void *)value;
    if (message==WM_NCDESTROY) {
        LRESULT (WINAPI *next)(HWND,UINT,WPARAM,LPARAM)=registration->next;
        release_drop_target(window,registration);
        return next(window,message,wparam,lparam);
    }
    if (message!=GUEST_OLE_TEXT_DROP_MESSAGE) return registration->next(window,message,wparam,lparam);

    struct ole_clipboard_text *object=HeapAlloc(GetProcessHeap(),0,
        sizeof(*object)+GUEST_OLE_TEXT_DROP_LIMIT*sizeof(WCHAR));
    if (!object) return 0;
    struct ole_drop_packet packet={(UINT)wparam,0,0,0,(UINT_PTR)object->text};
    POINT client;
    if (!registration->transport(window,GUEST_OLE_TEXT_DROP_TAKE,(unsigned *)&packet)) {
        HeapFree(GetProcessHeap(),0,object);
        return 0;
    }
    object->iface.lpVtbl=&clipboard_vtbl;
    object->refs=1;
    object->bytes=((SIZE_T)packet.token+1)*sizeof(WCHAR);
    client.x=packet.x;
    client.y=packet.y;
    if (registration->screen(window,&client)) {
        POINTL point={client.x,client.y};
        IDropTarget *target=registration->target;
        DWORD effect=DROPEFFECT_COPY;
        target->lpVtbl->AddRef(target);
        HRESULT hr=target->lpVtbl->DragEnter(target,&object->iface,packet.keys,point,&effect);
        if (SUCCEEDED(hr) && drop_is_registered(window,registration)) {
            if (effect & DROPEFFECT_COPY) {
                effect=DROPEFFECT_COPY;
                hr=target->lpVtbl->DragOver(target,packet.keys,point,&effect);
                if (SUCCEEDED(hr) && (effect & DROPEFFECT_COPY) && drop_is_registered(window,registration)) {
                    effect=DROPEFFECT_COPY;
                    target->lpVtbl->Drop(target,&object->iface,packet.keys,point,&effect);
                } else target->lpVtbl->DragLeave(target);
            } else target->lpVtbl->DragLeave(target);
        }
        target->lpVtbl->Release(target);
    }
    object->iface.lpVtbl->Release(&object->iface);
    return 0;
}

HRESULT WINAPI RegisterDragDrop(HWND window,IDropTarget *target)
{
    DWORD slot=context_get_slot(FALSE);
    const struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!context || !context->ole_refs) return CO_E_NOTINITIALIZED;
    if (!target) return E_INVALIDARG;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HMODULE controls=GetModuleHandleW(L"comctl32.dll");
    if (!controls) controls=LoadLibraryW(L"comctl32.dll");
    if (!user || !controls) return E_NOTIMPL;
    HANDLE (WINAPI *get)(HWND,LPCWSTR)=(void *)GetProcAddress(user,"GetPropW");
    BOOL (WINAPI *set)(HWND,LPCWSTR,HANDLE)=(void *)GetProcAddress(user,"SetPropW");
    DWORD (WINAPI *thread)(HWND,LPDWORD)=(void *)GetProcAddress(user,"GetWindowThreadProcessId");
    BOOL (WINAPI *install)(HWND,drop_subclass_proc,UINT_PTR,DWORD_PTR)=
        (void *)GetProcAddress(controls,"SetWindowSubclass");
    struct ole_drop_registration provider={target,
        (void *)GetProcAddress(user,"ExecuteOleDropTransport"),
        (void *)GetProcAddress(controls,"RemoveWindowSubclass"),
        (void *)GetProcAddress(controls,"DefSubclassProc"),
        (void *)GetProcAddress(user,"ClientToScreen")};
    if (!thread || !get || !set || !install || !provider.transport ||
        !provider.remove || !provider.next || !provider.screen) return E_NOTIMPL;
    if (thread(window,NULL)!=GetCurrentThreadId()) return DRAGDROP_E_INVALIDHWND;
    if (get(window,ole_drop_property)) return DRAGDROP_E_ALREADYREGISTERED;
    struct ole_drop_registration *registration=HeapAlloc(GetProcessHeap(),0,sizeof(*registration));
    if (!registration) return E_OUTOFMEMORY;
    *registration=provider;
    if (!install(window,ole_drop_window,0,(DWORD_PTR)registration)) {
        HeapFree(GetProcessHeap(),0,registration);
        return E_OUTOFMEMORY;
    }
    target->lpVtbl->AddRef(target);
    if (!set(window,ole_drop_property,(HANDLE)registration) ||
        !provider.transport(window,GUEST_OLE_TEXT_DROP_REGISTER,NULL)) {
        release_drop_target(window,registration);
        return E_FAIL;
    }
    return S_OK;
}

HRESULT WINAPI RevokeDragDrop(HWND window)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) return DRAGDROP_E_INVALIDHWND;
    HANDLE (WINAPI *get)(HWND,LPCWSTR)=(void *)GetProcAddress(user,"GetPropW");
    DWORD (WINAPI *thread)(HWND,LPDWORD)=(void *)GetProcAddress(user,"GetWindowThreadProcessId");
    if (!thread || thread(window,NULL)!=GetCurrentThreadId()) return DRAGDROP_E_INVALIDHWND;
    struct ole_drop_registration *registration=get ? (void *)get(window,ole_drop_property) : NULL;
    if (!registration) return DRAGDROP_E_NOTREGISTERED;
    release_drop_target(window,registration);
    return S_OK;
}

#endif

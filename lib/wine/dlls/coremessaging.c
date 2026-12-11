/* Use the application's in-process dispatcher and its guest ALPC registrar.
 * A separate OS CoreMessaging instance would require the Windows service
 * registrar and would not own the thread's App SDK dispatcher. */
#include <windows.h>

HRESULT WINAPI CoreUICreateEx(DWORD flags,IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    if ((flags&~7u) || (flags&6)==6) return E_INVALIDARG;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *create)(DWORD,IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgCreateSession");
    return create ? create(flags,session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

HRESULT WINAPI CoreUICreate(IUnknown **session)
{
    return CoreUICreateEx(0,session);
}

HRESULT WINAPI CoreUIOpenExisting(IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *open)(IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgGetExistingSession");
    return open ? open(session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

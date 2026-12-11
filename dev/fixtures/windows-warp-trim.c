/* SPDX-License-Identifier: MIT */
#include <windows.h>

struct trim_notification {
    void *context;
    UINT flags;
    UINT64 bytes;
};
typedef void (WINAPI *trim_proc)(struct trim_notification *);

struct register_trim {
    LUID adapter;
    UINT device;
    trim_proc callback;
    void *context;
    void *handle;
};
struct unregister_trim {
    void *handle;
    trim_proc callback;
};

static volatile LONG calls;

static void WINAPI callback(struct trim_notification *notification)
{
    InterlockedIncrement(&calls);
}

void start(void)
{
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    if (!gdi) ExitProcess(50);
    LONG (WINAPI *register_trim)(struct register_trim *) =
        (void *)GetProcAddress(gdi,"D3DKMTRegisterTrimNotification");
    LONG (WINAPI *unregister_trim)(const struct unregister_trim *) =
        (void *)GetProcAddress(gdi,"D3DKMTUnregisterTrimNotification");
    if (!register_trim || !unregister_trim) ExitProcess(51);

    /* Trim registrations may use a LUID without a device handle. */
    struct register_trim first={{0x57415250,0},0,callback,(void *)1};
    struct register_trim second={{0x57415250,0},0,callback,(void *)2};
    LONG result=register_trim(&first);
    if (result) ExitProcess(result);
    if (!first.handle || calls) ExitProcess(52);
    if (register_trim(&second) || !second.handle || first.handle==second.handle || calls) ExitProcess(53);

    const struct unregister_trim individual={first.handle,NULL};
    const struct unregister_trim group={NULL,callback};
    if (unregister_trim(&individual) || unregister_trim(&group) || calls) ExitProcess(54);

    first.handle=NULL;
    result=register_trim(&first);
    if (result) ExitProcess(result);
    if (!first.handle || unregister_trim(&group) || calls) ExitProcess(55);
    FreeLibrary(gdi);
    ExitProcess(42);
}

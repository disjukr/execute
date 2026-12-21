/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Guest multimedia tasks. Keep the association on the registering thread.
 * The browser owns host scheduling. Only adjust the guest's thread priority. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <avrt.h>

static DWORD slot;
static LONG serial;
struct registration {
    HANDLE handle;
    int previous;
};

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
        return (slot = TlsAlloc()) != TLS_OUT_OF_INDEXES;
    if (reason == DLL_THREAD_DETACH || reason == DLL_PROCESS_DETACH) {
        struct registration *r = TlsGetValue(slot);
        if (r) HeapFree(GetProcessHeap(), 0, r);
        if (reason == DLL_PROCESS_DETACH) TlsFree(slot);
    }
    return TRUE;
}

HANDLE WINAPI AvSetMmThreadCharacteristicsW(LPCWSTR name, DWORD *index)
{
    static const WCHAR *const tasks[] = {
        L"Audio", L"Capture", L"Distribution", L"Games", L"Playback",
        L"Pro Audio", L"Window Manager", L"DisplayPostProcessing"
    };
    unsigned i = 0;
    if (name) while (i < ARRAYSIZE(tasks) && lstrcmpiW(tasks[i], name)) ++i;
    if (!name || i == ARRAYSIZE(tasks)) {
        SetLastError(ERROR_INVALID_TASK_NAME);
        return NULL;
    }
    if (!index || (*index && *index != i+1)) {
        SetLastError(index ? ERROR_INVALID_TASK_INDEX : ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (TlsGetValue(slot)) {
        SetLastError(ERROR_ALREADY_REGISTERED);
        return NULL;
    }
    int previous = GetThreadPriority(GetCurrentThread());
    if (previous == THREAD_PRIORITY_ERROR_RETURN) return NULL;
    struct registration *r = HeapAlloc(GetProcessHeap(), 0, sizeof(*r));
    if (!r) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    r->previous = previous;
    do r->handle = ULongToHandle(InterlockedIncrement(&serial)); while (!r->handle);
    if (!TlsSetValue(slot, r)) {
        HeapFree(GetProcessHeap(), 0, r);
        return NULL;
    }
    *index = i + 1;
    return r->handle;
}

HANDLE WINAPI AvSetMmThreadCharacteristicsA(LPCSTR name, DWORD *index)
{
    WCHAR wide[MAX_PATH];
    if (!name || !MultiByteToWideChar(CP_ACP, 0, name, -1, wide, ARRAYSIZE(wide))) {
        SetLastError(ERROR_INVALID_TASK_NAME);
        return NULL;
    }
    return AvSetMmThreadCharacteristicsW(wide, index);
}

static struct registration *lookup(HANDLE handle)
{
    struct registration *r = TlsGetValue(slot);
    if (r && r->handle == handle) return r;
    SetLastError(ERROR_INVALID_HANDLE);
    return NULL;
}

BOOL WINAPI AvSetMmThreadPriority(HANDLE handle, AVRT_PRIORITY priority)
{
    if (!lookup(handle)) return FALSE;
    if (priority < AVRT_PRIORITY_VERYLOW || priority > AVRT_PRIORITY_CRITICAL) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return SetThreadPriority(GetCurrentThread(), priority);
}

BOOL WINAPI AvRevertMmThreadCharacteristics(HANDLE handle)
{
    struct registration *r = lookup(handle);
    if (!r || !SetThreadPriority(GetCurrentThread(), r->previous) || !TlsSetValue(slot, NULL))
        return FALSE;
    HeapFree(GetProcessHeap(), 0, r);
    return TRUE;
}

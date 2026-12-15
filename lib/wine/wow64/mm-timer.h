/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Wine winmm/time.c selects, dispatches and cancels timers. Use an
 * auto-reset guest event for its condition variable. Set and close the
 * wake handle under WINMM_cs to cover the last timer racing a new one. */
static CRITICAL_SECTION WINMM_cs={.LockCount=-1}, TIME_cbcrst={.LockCount=-1};
static HANDLE timer_wake;
static BOOL start_timer_thread(void);
static int complete_wave_headers(void);
DWORD GuestAudioWait(HANDLE,DWORD);
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#include "wine-mm-timer32.inc"
#undef ARRAY_SIZE

static DWORD WINAPI timer_thread(void *module)
{
    EnterCriticalSection(&WINMM_cs);
    for (;;) {
        int delay=TIME_MMSysTimeCallback();
        int wave=complete_wave_headers();
        if (wave<0 && delay<0) break;
        LeaveCriticalSection(&WINMM_cs);
        if (wave>=0 && wave!=INT_MAX) {
            if (delay>=0 && delay<wave) wave=delay;
            if (wave) GuestAudioWait(timer_wake,wave);
        } else WaitForSingleObject(timer_wake,delay<0 ? INFINITE : (DWORD)delay);
        EnterCriticalSection(&WINMM_cs);
    }
    CloseHandle(timer_wake);
    timer_wake=NULL;
    LeaveCriticalSection(&WINMM_cs);
    FreeLibraryAndExitThread(module,0);
}

static BOOL start_timer_thread(void)
{
    if (timer_wake) return SetEvent(timer_wake);
    HMODULE module=LoadLibraryW(L"winmm.dll");
    if (!module) return FALSE;
    timer_wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE thread=timer_wake ? CreateThread(NULL,0,timer_thread,module,0,NULL) : NULL;
    if (!thread) {
        if (timer_wake) CloseHandle(timer_wake);
        timer_wake=NULL;
        FreeLibrary(module);
        return FALSE;
    }
    SetThreadPriority(thread,THREAD_PRIORITY_TIME_CRITICAL);
    CloseHandle(thread);
    return TRUE;
}

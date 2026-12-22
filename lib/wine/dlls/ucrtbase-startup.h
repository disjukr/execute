/* Wine startup routines adapted to the guest's Unicode process state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static int MSVCRT___argc;
static char **MSVCRT___argv;
char **MSVCRT___initenv;
static char **MSVCRT__environ;
static WCHAR **MSVCRT___wargv;
static WCHAR **MSVCRT___winitenv;
static WCHAR **MSVCRT__wenviron;
static CRITICAL_SECTION startup_lock = {NULL, -1, 0, NULL, NULL, 0};
WCHAR *MSVCRT__wcmdln;
char *MSVCRT__acmdln;

static ULONGLONG crt_load_time;

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        __atomic_store_n(&crt_heap, GetProcessHeap(), __ATOMIC_RELEASE);
        crt_load_time=GetTickCount64();
        MSVCRT__wcmdln = GetCommandLineW();
        char *command = GetCommandLineA();
        if (command) MSVCRT__acmdln = _strdup(command);
    }
    /* A dynamically loaded text engine can be the last reference to the CRT.
     * Unregister its FLS callback while the code is still mapped. */
    if (reason == DLL_PROCESS_DETACH && !reserved)
    {
        free(MSVCRT__acmdln);
        ULONG slot = __atomic_exchange_n(&thread_slot, FLS_OUT_OF_INDEXES, __ATOMIC_ACQ_REL);
        if (slot != FLS_OUT_OF_INDEXES) RtlFlsFree(slot);
    }
    return TRUE;
}

#define lstrlenW wcslen
#include "wine-ucrt-env-length.inc"
#undef lstrlenW

static char *narrow_copy(const WCHAR *wide, SIZE_T length)
{
    int bytes;
    char *narrow;
    if (length > INT_MAX) return NULL;
    bytes = WideCharToMultiByte(CP_ACP, 0, wide, (int)length, NULL, 0, NULL, NULL);
    if (!bytes || !(narrow = malloc(bytes))) return NULL;
    if (WideCharToMultiByte(CP_ACP, 0, wide, (int)length, narrow, bytes, NULL, NULL))
        return narrow;
    free(narrow);
    return NULL;
}

static char *narrow_environment(void)
{
    WCHAR *wide = GetEnvironmentStringsW();
    if (!wide) return NULL;
    char *narrow = narrow_copy(wide, get_env_length(wide));
    FreeEnvironmentStringsW(wide);
    return narrow;
}

#undef GetEnvironmentStringsA
#define GetEnvironmentStringsA narrow_environment
#define FreeEnvironmentStringsA free
#include "wine-ucrt-env.inc"

int CDECL _strnicmp(const char *,const char *,size_t);
int CDECL _wcsnicmp(const WCHAR *,const WCHAR *,size_t);
#define _lock(mode) EnterCriticalSection(&startup_lock)
#define _unlock(mode) LeaveCriticalSection(&startup_lock)
#include "wine-ucrt-getenv.inc"
#undef _lock
#undef _unlock

int CDECL _initialize_narrow_environment(void)
{
    EnterCriticalSection(&startup_lock);
    int ret = env_init(FALSE, FALSE);
    LeaveCriticalSection(&startup_lock);
    return ret;
}

int CDECL _initialize_wide_environment(void)
{
    EnterCriticalSection(&startup_lock);
    int ret = env_init(TRUE, FALSE);
    LeaveCriticalSection(&startup_lock);
    return ret;
}

#include "wine-ucrt-startup.inc"

int CDECL _configure_wide_argv(int mode)
{
    enum { no_arguments, unexpanded_arguments, expanded_arguments };
    static WCHAR **initial;
    static int initial_argc;
    if (mode == expanded_arguments) return ENOSYS;
    if (!MSVCRT_CHECK_PMT(mode == no_arguments || mode == unexpanded_arguments)) return EINVAL;

    EnterCriticalSection(&startup_lock);
    if (mode == unexpanded_arguments && !initial &&
        !(initial = cmdline_to_argv(GetCommandLineW(), &initial_argc))) {
        LeaveCriticalSection(&startup_lock);
        return ENOMEM;
    }
    MSVCRT___argc = mode == unexpanded_arguments ? initial_argc : 0;
    MSVCRT___wargv = mode == unexpanded_arguments ? initial : NULL;
    LeaveCriticalSection(&startup_lock);
    return 0;
}

/* Wine msvcrt/data.c __wgetmainargs, using the same argument and
 * environment storage as the guest UCRT startup entry points. */
int CDECL __wgetmainargs(int *argc, WCHAR ***argv, WCHAR ***envp, int expand, int *new_mode)
{
    if (!argc || !argv || !envp) return EINVAL;
    EnterCriticalSection(&startup_lock);
    int err = _configure_wide_argv(expand ? 2 : 1);
    if (!err) err = env_init(TRUE, FALSE);
    if (!err) {
        *argc = MSVCRT___argc;
        *argv = MSVCRT___wargv;
        *envp = MSVCRT__wenviron;
        if (new_mode) _set_new_mode(*new_mode);
    }
    LeaveCriticalSection(&startup_lock);
    return err;
}

/* Wine constructs unexpanded argv in msvcrt_init_args before its UCRT
 * configure callback runs. This guest initializes it on the startup call. */
int CDECL _configure_narrow_argv(int mode)
{
    enum { no_arguments, unexpanded_arguments, expanded_arguments };
    static char **initial;
    static int initial_argc;
    if (mode == expanded_arguments) return ENOSYS;
    if (!MSVCRT_CHECK_PMT(mode == no_arguments || mode == unexpanded_arguments)) return EINVAL;

    EnterCriticalSection(&startup_lock);
    if (mode == unexpanded_arguments && !initial)
    {
        WCHAR **wide = cmdline_to_argv(GetCommandLineW(), &initial_argc);
        if (wide)
        {
            initial = build_argv(wide);
            HeapFree(GetProcessHeap(), 0, wide);
        }
        if (!initial)
        {
            LeaveCriticalSection(&startup_lock);
            return ENOMEM;
        }
    }
    MSVCRT___argc = mode == unexpanded_arguments ? initial_argc : 0;
    MSVCRT___argv = mode == unexpanded_arguments ? initial : NULL;
    LeaveCriticalSection(&startup_lock);
    return 0;
}

/* The legacy ANSI CRT uses the same Wine parser and initial environment
 * as _configure_narrow_argv and _get_initial_narrow_environment. */
int CDECL __getmainargs(int *argc, char ***argv, char ***envp, int expand, int *new_mode)
{
    if (!argc || !argv || !envp) return EINVAL;
    EnterCriticalSection(&startup_lock);
    int err = _configure_narrow_argv(expand ? 2 : 1);
    if (!err) err = env_init(FALSE, FALSE);
    if (!err) {
        *argc = MSVCRT___argc;
        *argv = MSVCRT___argv;
        *envp = MSVCRT__environ;
        if (new_mode) _set_new_mode(*new_mode);
    }
    LeaveCriticalSection(&startup_lock);
    return err;
}

#undef GetEnvironmentStringsA
#undef FreeEnvironmentStringsA

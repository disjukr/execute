/* Wine startup routines adapted to the guest's Unicode process state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static int MSVCRT___argc;
static char **MSVCRT___argv;
static char **MSVCRT___initenv;
static char **MSVCRT__environ;
static WCHAR **MSVCRT___wargv;
static WCHAR **MSVCRT___winitenv;
static WCHAR **MSVCRT__wenviron;
static CRITICAL_SECTION startup_lock = {NULL, -1, 0, NULL, NULL, 0};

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

static char *narrow_command(void)
{
    static char *command;
    EnterCriticalSection(&startup_lock);
    if (!command)
    {
        const WCHAR *wide = GetCommandLineW();
        if (wide) command = narrow_copy(wide, wcslen(wide) + 1);
    }
    LeaveCriticalSection(&startup_lock);
    return command;
}

#undef GetEnvironmentStringsA
#define GetEnvironmentStringsA narrow_environment
#define FreeEnvironmentStringsA free
#define GetCommandLineA narrow_command
#include "wine-ucrt-env.inc"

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

#undef GetEnvironmentStringsA
#undef FreeEnvironmentStringsA
#undef GetCommandLineA

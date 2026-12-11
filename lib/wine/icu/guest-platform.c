#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* The browser scheduler runs guests concurrently. A zero delay reaches its
 * scheduling checkpoint, but cannot report a discrete thread handoff. */
static BOOL WINAPI yield_at_checkpoint(void)
{
    Sleep(0);
    return FALSE;
}

/* ICU and libc++ share the runtime's FILETIME clock. */
static void WINAPI read_filetime(FILETIME *value)
{
    GetSystemTimeAsFileTime(value);
}

BOOL (WINAPI *__imp_SwitchToThread)(void)=yield_at_checkpoint;
void (WINAPI *__imp_GetSystemTimePreciseAsFileTime)(FILETIME *)=read_filetime;

/* WinINet on the offline PE32 desktop. There is no dialler, host
 * network interface or socket provider to establish a route through. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef DECLSPEC_IMPORT
#define DECLSPEC_IMPORT
#include <wininet.h>

BOOL WINAPI InternetCheckConnectionW(LPCWSTR url,DWORD flags,DWORD reserved)
{
    /* Wine's InternetCheckConnectionW failure path. Never launch a host
     * command or open a host connection on behalf of the guest. */
    SetLastError(ERROR_NOT_CONNECTED);
    return FALSE;
}
BOOL WINAPI InternetCheckConnectionA(LPCSTR url,DWORD flags,DWORD reserved)
{
    return InternetCheckConnectionW(NULL,flags,reserved);
}
DWORD WINAPI InternetAttemptConnect(DWORD reserved)
{
    return reserved ? ERROR_INVALID_PARAMETER : ERROR_NOT_CONNECTED;
}
BOOL WINAPI InternetGetConnectedState(DWORD *status,DWORD reserved)
{
    if (reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (status) *status=INTERNET_CONNECTION_OFFLINE;
    return FALSE;
}

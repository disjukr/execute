/* Local workstation calls for netapi32. No redirector or host network access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <lm.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define wcsicmp lstrcmpiW
#include "wine-netapi-local.inc"

NET_API_STATUS WINAPI NetWkstaGetInfo(LMSTR server, DWORD level, LPBYTE *bufptr)
{
    if (!bufptr) return ERROR_INVALID_PARAMETER;
    *bufptr = NULL;
    if (!NETAPI_IsLocalComputer(server)) return ERROR_BAD_NETPATH;
    if (level != 100 && level != 101 && level != 102) return ERROR_INVALID_LEVEL;

    WCHAR computerName[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD computerNameLen = ARRAY_SIZE(computerName);
    if (!GetComputerNameW(computerName, &computerNameLen)) return GetLastError();
    ++computerNameLen;

    /* The guest's local SAM domain is its computer name, as in kernelbase-account.h.
       NT does not have a LAN Manager installation directory. */
    static const WCHAR lanroot[] = L"";
    DWORD domainNameLen = computerNameLen, size;
    NET_API_STATUS ret;
#include "wine-netapi-wksta.inc"
    return ret;
}

/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Resolve the local account through the guest token and computer name.
 * Wine's GetUserNameExW uses the SAM-compatible local account format. */
#define SECURITY_WIN32
#include <windows.h>
#include <secext.h>
#include <lmcons.h>

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
static void copy_account(WCHAR *dst,const WCHAR *src)
{
    while ((*dst++=*src++)) {}
}
#include "wine-functions.inc"

BOOLEAN WINAPI GetUserNameExA(EXTENDED_NAME_FORMAT format,LPSTR buffer,PULONG size)
{
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR name[MAX_COMPUTERNAME_LENGTH+UNLEN+2];
    ULONG length=ARRAYSIZE(name);
    if (!GetUserNameExW(format,name,&length)) return FALSE;
    int needed=WideCharToMultiByte(CP_ACP,0,name,-1,NULL,0,NULL,NULL);
    if (!needed) return FALSE;
    if (!buffer || *size<(ULONG)needed) {
        *size=needed;
        SetLastError(ERROR_MORE_DATA);
        return FALSE;
    }
    if (!WideCharToMultiByte(CP_ACP,0,name,-1,buffer,needed,NULL,NULL)) return FALSE;
    *size=needed-1;
    return TRUE;
}

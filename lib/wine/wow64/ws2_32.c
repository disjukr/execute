/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Winsock in the offline guest. No network provider or host socket handles
 * are available. Keep negotiation, conversion and error state in PE32. */
#define WINSOCK_API_LINKAGE
#include <winsock2.h>
#include <windows.h>
#define TRACE(...) ((void)0)
#define RtlUlongByteSwap __builtin_bswap32
#define RtlUshortByteSwap __builtin_bswap16
#define SOCKET2HANDLE(s) ((HANDLE)(s))
static unsigned num_startup;
static const unsigned socket_list_size=0;
static SOCKET socket_list[1];
#define memset __builtin_memset
static char *copy_description(char *dst,const char *src)
{
    char *p=dst;
    while ((*p++=*src++)) {}
    return dst;
}
#define strcpy copy_description
#include "wine-winsock32.inc"

static int offline(int error)
{
    SetLastError(num_startup ? error : WSANOTINITIALISED);
    return SOCKET_ERROR;
}
SOCKET WINAPI socket(int family,int type,int protocol)
{
    offline(WSAENETDOWN);
    return INVALID_SOCKET;
}
struct hostent *WINAPI gethostbyname(const char *name)
{
    offline(WSAENETDOWN);
    return NULL;
}
int WINAPI gethostname(char *name,int len)
{
    if (!num_startup) return offline(WSANOTINITIALISED);
    if (!name || len<=0) return offline(WSAEFAULT);
    WCHAR wide[MAX_COMPUTERNAME_LENGTH+1];
    DWORD chars=MAX_COMPUTERNAME_LENGTH+1;
    if (!GetComputerNameW(wide,&chars)) return offline(WSAENETDOWN);
    if (!WideCharToMultiByte(CP_ACP,0,wide,-1,name,len,NULL,NULL)) return offline(WSAEFAULT);
    return 0;
}

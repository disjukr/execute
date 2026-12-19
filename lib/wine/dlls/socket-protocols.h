/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest provider lives in ws2_32 itself. No host providers are loaded. */
#include "wine-protocols.inc"

static BOOL protocol_available(const WSAPROTOCOL_INFOW *entry, BOOL network)
{
    return entry->iAddressFamily==AF_INET || network;
}

static BOOL same_provider(const GUID *a,const GUID *b)
{
    return !__builtin_memcmp(a,b,sizeof(*a));
}

static void copy_protocol(void *out,const WSAPROTOCOL_INFOW *entry,BOOL wide)
{
    if (wide) memcpy(out,entry,sizeof(*entry));
    else {
        WSAPROTOCOL_INFOA *ansi=out;
        _Static_assert(offsetof(WSAPROTOCOL_INFOA,szProtocol)==offsetof(WSAPROTOCOL_INFOW,szProtocol),
                       "protocol info prefix");
        memcpy(ansi,entry,offsetof(WSAPROTOCOL_INFOA,szProtocol));
        /* The four names in the TCP/IP catalog are ASCII. */
        for (unsigned i=0;i<ARRAYSIZE(ansi->szProtocol);i++)
            ansi->szProtocol[i]=(char)entry->szProtocol[i];
    }
}

static int enumerate_protocols(const int *filter,void *buffer,DWORD *length,BOOL wide,int *error)
{
    EnterCriticalSection(&socket_cs);
    BOOL started=num_startup!=0;
    BOOL network=started ? network_enabled : FALSE;
    LeaveCriticalSection(&socket_cs);
    /* SPI enumeration does not require WSAStartup. */
    if (!started && !error) return fail(WSANOTINITIALISED);
    if (!started) network=!!network_call(NET_AVAILABLE,NULL);
    int status=WSAEFAULT;
    if (length) {
        const WSAPROTOCOL_INFOW *matches[ARRAYSIZE(supported_protocols)];
        DWORD size=wide ? sizeof(WSAPROTOCOL_INFOW) : sizeof(WSAPROTOCOL_INFOA);
        unsigned count=0;
        for (unsigned i=0;i<ARRAYSIZE(supported_protocols);i++)
            if (protocol_available(&supported_protocols[i],network) && protocol_matches_filter(filter,i))
                matches[count++]=&supported_protocols[i];
        if (!count) { *length=0; return 0; }
        if (*length<count*size || !buffer) {
            *length=count*size;
            status=WSAENOBUFS;
        } else {
            for (unsigned i=0;i<count;i++) copy_protocol((char *)buffer+i*size,matches[i],wide);
            *length=count*size;
            return count;
        }
    }
    if (!error) return fail(status);
    *error=status;
    return SOCKET_ERROR;
}

int WINAPI WSAEnumProtocolsA(int *filter,WSAPROTOCOL_INFOA *entries,DWORD *size)
{
    return enumerate_protocols(filter,entries,size,FALSE,NULL);
}

int WINAPI WSAEnumProtocolsW(int *filter,WSAPROTOCOL_INFOW *entries,DWORD *size)
{
    return enumerate_protocols(filter,entries,size,TRUE,NULL);
}

int WINAPI WSCEnumProtocols(int *filter,WSAPROTOCOL_INFOW *entries,DWORD *size,int *error)
{
    if (!error) return SOCKET_ERROR;
    return enumerate_protocols(filter,entries,size,TRUE,error);
}

int WINAPI WSCGetProviderPath(GUID *provider,WCHAR *path,int *length,int *error)
{
    if (!error) return SOCKET_ERROR;
    if (!provider || !length) { *error=WSAEFAULT; return SOCKET_ERROR; }
    for (unsigned i=0;i<ARRAYSIZE(supported_protocols);i++) {
        const WSAPROTOCOL_INFOW *entry=&supported_protocols[i];
        if (!same_provider(provider,&entry->ProviderId)) continue;
        if (entry->iAddressFamily==AF_INET6 && !network_call(NET_AVAILABLE,NULL)) break;
        WCHAR name[MAX_PATH];
        HMODULE module=GetModuleHandleW(L"ws2_32.dll");
        DWORD n=module ? GetModuleFileNameW(module,name,ARRAYSIZE(name)) : 0;
        if (!n || n>=ARRAYSIZE(name)) break;
        int capacity=*length;
        *length=n+1;
        if (!path || capacity<*length) { *error=WSAEFAULT; return SOCKET_ERROR; }
        memcpy(path,name,(n+1)*sizeof(WCHAR));
        return 0;
    }
    *error=WSAEINVAL;
    return SOCKET_ERROR;
}

static int socket_protocol_info(struct endpoint *s,char *out,int *length,BOOL wide)
{
    int size=wide ? sizeof(WSAPROTOCOL_INFOW) : sizeof(WSAPROTOCOL_INFOA);
    if (*length<size) return WSAEFAULT;
    for (unsigned i=0;i<ARRAYSIZE(supported_protocols);i++) {
        const WSAPROTOCOL_INFOW *entry=&supported_protocols[i];
        if (entry->iAddressFamily!=s->local.sin_family || entry->iSocketType!=s->type) continue;
        copy_protocol(out,entry,wide);
        *length=size;
        return 0;
    }
    return WSAEPROTONOSUPPORT;
}

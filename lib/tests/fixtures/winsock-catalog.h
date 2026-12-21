#include <ws2spi.h>
#include <mswsock.h>

static void check_namespaces(BOOL connected)
{
    static union { WSANAMESPACE_INFOW w[2]; WSANAMESPACE_INFOA a[2]; BYTE bytes[256]; } wide,ansi;
    DWORD a=0,w=0;
    if (WSAEnumNameSpaceProvidersA(NULL,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSAEFAULT ||
        WSAEnumNameSpaceProvidersA(&a,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSAEFAULT ||
        WSAEnumNameSpaceProvidersW(&w,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSAEFAULT ||
        a<=sizeof(ansi.a) || w-sizeof(wide.w)!=2*(a-sizeof(ansi.a)) || w>=sizeof(wide)) ExitProcess(187);
    DWORD short_size=w-1;
    wide.bytes[0]=0x42;
    if (WSAEnumNameSpaceProvidersW(&short_size,wide.w)!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEFAULT || short_size!=w || wide.bytes[0]!=0x42) ExitProcess(188);
    ansi.bytes[a]=wide.bytes[w]=0x5a;
    if (WSAEnumNameSpaceProvidersW(&w,wide.w)!=2 || WSAEnumNameSpaceProvidersA(&a,ansi.a)!=2 ||
        ansi.bytes[a]!=0x5a || wide.bytes[w]!=0x5a) ExitProcess(189);
    char *name=(char *)(ansi.a+2);
    WCHAR *label=(WCHAR *)(wide.w+2);
    for (int i=0;i<2;i++) {
        WSANAMESPACE_INFOA *s=ansi.a+i;
        WSANAMESPACE_INFOW *t=wide.w+i;
        if (s->dwNameSpace!=(i ? NS_NLA : NS_DNS) || s->dwNameSpace!=t->dwNameSpace ||
            !s->fActive || !t->fActive || !s->dwVersion || s->dwVersion!=t->dwVersion ||
            s->NSProviderId.Data1!=t->NSProviderId.Data1 || s->lpszIdentifier!=name ||
            t->lpszIdentifier!=label || !*name) ExitProcess(190);
        do {
            if ((BYTE *)name>=ansi.bytes+a || (BYTE *)label>=wide.bytes+w || *name++!=*label++)
                ExitProcess(191);
        } while (name[-1]);
    }
    if ((BYTE *)name!=ansi.bytes+a || (BYTE *)label!=wide.bytes+w) ExitProcess(192);
    WSAQUERYSETW q={.dwSize=sizeof(q),.dwNameSpace=NS_NLA,.lpNSProviderId=&wide.w[1].NSProviderId};
    WSAQUERYSETA p={.dwSize=sizeof(p),.dwNameSpace=NS_ALL,.lpNSProviderId=&ansi.a[1].NSProviderId};
    HANDLE first,second;
    DWORD size=0;
    if (WSALookupServiceBeginW(&q,LUP_RETURN_ALL,&first) ||
        WSALookupServiceBeginA(&p,LUP_RETURN_ALL,&second) || first==second) ExitProcess(193);
    if (connected) {
        // Only the active Ethernet connection is visible. Name-only queries
        // must fit even when the caller initially requested all fields.
        union { WSAQUERYSETW w; WSAQUERYSETA a; BYTE bytes[512]; } result;
        if (WSALookupServiceNextW(first,LUP_RETURN_NAME,&size,NULL)!=SOCKET_ERROR ||
            WSAGetLastError()!=WSAEFAULT || size!=sizeof(result.w)+sizeof(L"eth0")) ExitProcess(197);
        result.bytes[size]=0x5a;
        if (WSALookupServiceNextW(first,LUP_RETURN_NAME,&size,&result.w) ||
            result.w.dwSize!=sizeof(result.w) || result.w.dwNameSpace!=NS_NLA ||
            result.w.lpBlob || result.w.lpszComment ||
            result.w.lpszServiceInstanceName!=(WCHAR *)(&result.w+1) ||
            result.w.lpszServiceInstanceName[3]!=L'0' || result.w.lpszServiceInstanceName[4] ||
            result.bytes[size]!=0x5a) ExitProcess(198);
        size=sizeof(result);
        if (WSALookupServiceNextA(second,0,&size,&result.a) || !result.a.lpBlob ||
            !result.a.lpszServiceInstanceName || result.a.lpszServiceInstanceName[3]!='0' ||
            !result.a.lpszComment || result.a.lpszComment[0]!='E') ExitProcess(199);
        NLA_BLOB *info=(NLA_BLOB *)result.a.lpBlob->pBlobData;
        if (info->header.type!=NLA_INTERFACE || info->header.nextOffset ||
            info->header.dwSize!=result.a.lpBlob->cbSize || info->data.interfaceData.dwType!=6 ||
            info->data.interfaceData.adapterName[3]!='0') ExitProcess(200);
    }
    if (WSALookupServiceNextW(first,0,&size,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSA_E_NO_MORE ||
        WSALookupServiceEnd(first) || WSALookupServiceEnd(first)!=SOCKET_ERROR ||
        WSAGetLastError()!=WSA_INVALID_HANDLE || WSALookupServiceNextA(second,0,&size,NULL)!=SOCKET_ERROR ||
        WSAGetLastError()!=WSA_E_NO_MORE || WSALookupServiceEnd(second)) ExitProcess(193);
    q.lpNSProviderId=&wide.w[0].NSProviderId;
    if (WSALookupServiceBeginW(&q,0,&first)!=SOCKET_ERROR || WSAGetLastError()!=WSASERVICE_NOT_FOUND)
        ExitProcess(194);
#ifdef _WIN64
    ADDRINFOEXW *info=NULL;
    if (GetAddrInfoExW(L"localhost",NULL,NS_DNS,&wide.w[0].NSProviderId,NULL,&info,NULL,NULL,NULL,NULL) ||
        !info || info->ai_family!=AF_INET) ExitProcess(195);
    FreeAddrInfoExW(info);
    if (GetAddrInfoExW(L"localhost",NULL,NS_DNS,&wide.w[1].NSProviderId,NULL,&info,NULL,NULL,NULL,NULL)
        !=WSAEINVAL || info) ExitProcess(196);
#endif
}

/* Exercise the same protocol catalog through Winsock, SPI and socket
 * options, with and without the deterministic network transport. */
static void check_socket_catalog(int families,BOOL connected)
{
    check_namespaces(connected);
    static WSAPROTOCOL_INFOW entries[4],info;
    static WSAPROTOCOL_INFOA ansi[2];
    static WCHAR path[MAX_PATH];
    int tcp[]={IPPROTO_TCP,IPPROTO_TCP,0},udp[]={IPPROTO_UDP,0},raw[]={IPPROTO_RAW,0};
    int count=2*families,error=0;
    DWORD size=0;
    if (WSAEnumProtocolsW(NULL,NULL,&size)!=SOCKET_ERROR) ExitProcess(171);
    if (WSAGetLastError()!=WSAENOBUFS) ExitProcess(185);
    if (size!=count*sizeof(info)) ExitProcess(186);
    entries[0].iProtocol=-1;
    size--;
    if (WSCEnumProtocols(NULL,entries,&size,&error)!=SOCKET_ERROR || error!=WSAENOBUFS ||
        size!=count*sizeof(info) || entries[0].iProtocol!=-1) ExitProcess(172);
    if (WSAEnumProtocolsW(NULL,entries,&size)!=count) ExitProcess(173);
    unsigned seen=0;
    for (int i=0;i<count;i++) {
        WSAPROTOCOL_INFOW *entry=entries+i;
        int v6=entry->iAddressFamily==AF_INET6;
        int stream=entry->iSocketType==SOCK_STREAM;
        if ((!v6 && entry->iAddressFamily!=AF_INET) || (!stream && entry->iSocketType!=SOCK_DGRAM) ||
            entry->iProtocol!=(stream ? IPPROTO_TCP : IPPROTO_UDP) || !entry->szProtocol[0] ||
            entry->iMaxSockAddr!=(v6 ? sizeof(struct sockaddr_in6) : sizeof(struct sockaddr_in)) ||
            entry->ProtocolChain.ChainLen!=1 || !entry->dwCatalogEntryId ||
            (entry->dwServiceFlags1&XP1_IFS_HANDLES)) ExitProcess(174);
        seen|=1u<<(2*v6+stream);
        int n=1;
        path[0]='!';
        if (WSCGetProviderPath(&entry->ProviderId,path,&n,&error)!=SOCKET_ERROR || error!=WSAEFAULT ||
            n<10 || n>MAX_PATH || path[0]!='!' || WSCGetProviderPath(&entry->ProviderId,path,&n,&error) ||
            path[n-1] || !path[n-2] || GetModuleHandleW(path)!=GetModuleHandleW(L"ws2_32.dll"))
            ExitProcess(175);
        SOCKET s=WSASocketW(FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,entry,0,0);
        n=sizeof(info)-1;
        if (s==INVALID_SOCKET || getsockopt(s,SOL_SOCKET,SO_PROTOCOL_INFOW,(char *)&info,&n)!=SOCKET_ERROR ||
            WSAGetLastError()!=WSAEFAULT) ExitProcess(176);
        n=sizeof(info);
        if (getsockopt(s,SOL_SOCKET,SO_PROTOCOL_INFOW,(char *)&info,&n) || n!=sizeof(info) ||
            info.dwCatalogEntryId!=entry->dwCatalogEntryId || closesocket(s)) ExitProcess(177);
    }
    if (seen!=(1u<<count)-1) ExitProcess(178);
    size=sizeof(entries);
    if (WSCEnumProtocols(tcp,entries,&size,&error)!=families || entries[0].iProtocol!=IPPROTO_TCP)
        ExitProcess(179);
    entries[0].ProviderId.Data1^=1;
    int n=MAX_PATH;
    if (WSCGetProviderPath(&entries[0].ProviderId,path,&n,&error)!=SOCKET_ERROR || error!=WSAEINVAL ||
        WSASocketW(0,0,0,entries,0,0)!=INVALID_SOCKET || WSAGetLastError()!=WSAEINVAL)
        ExitProcess(180);
    size=0;
    if (WSAEnumProtocolsA(udp,NULL,&size)!=SOCKET_ERROR || WSAGetLastError()!=WSAENOBUFS ||
        size!=families*sizeof(*ansi) || WSAEnumProtocolsA(udp,ansi,&size)!=families) ExitProcess(181);
    for (int i=0;i<families;i++) {
        if (ansi[i].iProtocol!=IPPROTO_UDP || ansi[i].szProtocol[0]!='U') ExitProcess(182);
        SOCKET s=WSASocketA(0,0,0,ansi+i,0,0);
        n=sizeof(*ansi);
        DWORD id=ansi[i].dwCatalogEntryId;
        ansi[i].dwCatalogEntryId=0;
        if (s==INVALID_SOCKET || getsockopt(s,SOL_SOCKET,SO_PROTOCOL_INFOA,(char *)(ansi+i),&n) ||
            n!=sizeof(*ansi) || ansi[i].dwCatalogEntryId!=id || closesocket(s)) ExitProcess(183);
    }
    if (WSAEnumProtocolsA(raw,ansi,&size)!=0 || size!=0) ExitProcess(184);
}

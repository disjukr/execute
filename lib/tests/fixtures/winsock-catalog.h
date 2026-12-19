#include <ws2spi.h>

/* Exercise the same protocol catalog through Winsock, SPI and socket
 * options, with and without the deterministic network transport. */
static void check_socket_catalog(int families)
{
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

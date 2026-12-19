/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Only advertise the guest resolver and the guest's empty NLA snapshot.
 * Their provider IDs are stable across processes and architectures. */
static const GUID dns_provider={0x22059d40,0x7e9e,0x11cf,{0xae,0x5a,0,0xaa,0,0xa7,0x11,0x2b}};
static const GUID nla_provider={0x6642243a,0x3ba8,0x4aa6,{0xba,0xa5,0x0e,0x0b,0xd7,0x1f,0xdd,0x83}};

static int enumerate_namespaces(DWORD *length,void *buffer,BOOL wide)
{
    static const char dns[]="TCP/IP",nla[]="Network Location Awareness";
    static const struct {
        const GUID *id;
        DWORD space;
        const char *name;
        unsigned count;
    } providers[]={
        {&dns_provider,NS_DNS,dns,sizeof(dns)},
        {&nla_provider,NS_NLA,nla,sizeof(nla)},
    };
    if (!resolver_available()) return fail(WSANOTINITIALISED);
    if (!length) return fail(WSAEFAULT);
    DWORD fixed=ARRAYSIZE(providers)*(wide ? sizeof(WSANAMESPACE_INFOW) : sizeof(WSANAMESPACE_INFOA));
    DWORD required=fixed+(sizeof(dns)+sizeof(nla))*(wide ? sizeof(WCHAR) : 1);
    if (!buffer || *length<required) {
        *length=required;
        return fail(WSAEFAULT);
    }
    /* Winsock places all fixed-size entries first, then the strings. */
    char *text=(char *)buffer+fixed;
    for (unsigned i=0;i<ARRAYSIZE(providers);i++) {
        const unsigned count=providers[i].count;
        if (wide) {
            WSANAMESPACE_INFOW *entries=buffer;
            entries[i]=(WSANAMESPACE_INFOW){*providers[i].id,providers[i].space,TRUE,1,(WCHAR *)text};
            for (unsigned j=0;j<count;j++) entries[i].lpszIdentifier[j]=providers[i].name[j];
            text+=count*sizeof(WCHAR);
        } else {
            WSANAMESPACE_INFOA *entries=buffer;
            entries[i]=(WSANAMESPACE_INFOA){*providers[i].id,providers[i].space,TRUE,1,text};
            __builtin_memcpy(text,providers[i].name,count);
            text+=count;
        }
    }
    return ARRAYSIZE(providers);
}

int WINAPI WSAEnumNameSpaceProvidersA(DWORD *length,WSANAMESPACE_INFOA *entries)
{
    return enumerate_namespaces(length,entries,FALSE);
}

int WINAPI WSAEnumNameSpaceProvidersW(DWORD *length,WSANAMESPACE_INFOW *entries)
{
    return enumerate_namespaces(length,entries,TRUE);
}

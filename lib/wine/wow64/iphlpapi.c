/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The PE32 ABI for IP_ADAPTER_INFO uses 32-bit lease times. */
#ifndef _WIN64
#define _USE_32BIT_TIME_T
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdlib.h>
#include <windows.h>
#undef DECLSPEC_IMPORT
#define DECLSPEC_IMPORT
#include <iphlpapi.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);

#include "../dlls/network-adapters.h"
#ifndef _WIN64
_Static_assert(sizeof(IP_ADAPTER_INFO) == 640, "PE32 adapter layout");
_Static_assert(sizeof(FIXED_INFO) == 584, "PE32 fixed info layout");
#endif

/* Use only guest-visible configuration. A socket resolver need not reveal
 * host DNS servers, and a DHCP server is not necessarily a DNS server. */
struct network_settings
{
    DWORD routing;
    IN_ADDR servers[64];
};

static DWORD read_settings(struct network_settings *settings)
{
    static const WCHAR key[] = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    DWORD bytes = sizeof(DWORD), count = 0;
    WCHAR buf[1025], *p = buf;
    WCHAR *end;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"IPEnableRouter", RRF_RT_REG_DWORD,
                     NULL, &settings->routing, &bytes)) settings->routing = 0;
    settings->routing = !!settings->routing;
    bytes = sizeof(buf) - sizeof(WCHAR);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"NameServer", RRF_RT_REG_SZ, NULL, buf, &bytes) || !buf[0])
    {
        bytes = sizeof(buf) - sizeof(WCHAR);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"DhcpNameServer", RRF_RT_REG_SZ, NULL, buf, &bytes))
            return 0;
    }
    buf[bytes / sizeof(WCHAR)] = 0;
    while (*p && count < _countof(settings->servers))
    {
        WCHAR *start;
        while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t') p++;
        start = p;
        while (*p && *p != ' ' && *p != ',' && *p != ';' && *p != '\t') p++;
        if (*p) *p++ = 0;
        if (*start && !RtlIpv4StringToAddressW(start, TRUE, &end, &settings->servers[count]) && !*end) count++;
    }
    return count;
}

static void copy_servers(FIXED_INFO *info, const struct network_settings *settings, DWORD count)
{
    IP_ADDR_STRING *item = &info->DnsServerList, *extra = (IP_ADDR_STRING *)(info + 1);
    for (DWORD i = 0; i < count; i++)
    {
        WCHAR text[16];
        RtlIpv4AddressToStringW(&settings->servers[i], text);
        for (unsigned j = 0; j < _countof(text) && text[j]; j++)
            item->IpAddress.String[j] = (char)text[j];
        if (i + 1 != count)
        {
            item->Next = extra++;
            item = item->Next;
        }
    }
}

#define TRACE(...) ((void)0)
#include "wine-network-params.inc"

static void copy_text(char *dest, DWORD size, const WCHAR *src, DWORD capacity)
{
    char bytes[4*260];
    DWORD i = 0, n;
    while (i < capacity && src[i]) i++;
    n = i ? WideCharToMultiByte(CP_ACP, 0, src, i, bytes, sizeof(bytes), NULL, NULL) : 0;
    if (n >= size) n = size - 1;
    memcpy(dest, bytes, n);
    dest[n] = 0;
}

static DWORD fill_adapters(IP_ADAPTER_INFO *info, ULONG *size, const struct adapter_list *list)
{
    const DWORD count = list->count;
    DWORD i, j, needed = count * sizeof(*info);
    IP_ADDR_STRING *extra;
    for (i = 0; i < count; i++)
    {
        const struct adapter *entry = list->entries[i];
        if (entry->address_count > 1)
            needed += (entry->address_count - 1) * sizeof(*extra);
    }
    if (!info || *size < needed)
    {
        *size = needed;
        return ERROR_BUFFER_OVERFLOW;
    }

    memset(info, 0, needed);
    extra = (IP_ADDR_STRING *)(info + count);
    for (i = 0; i < count; i++, info++)
    {
        const struct adapter *entry = list->entries[i];
        const struct address *addresses = (const struct address *)(entry + 1);
        IP_ADDR_STRING *addr = &info->IpAddressList;
        info->Next = i + 1 < count ? info + 1 : NULL;
        copy_text(info->AdapterName, sizeof(info->AdapterName), entry->name, _countof(entry->name));
        copy_text(info->Description, sizeof(info->Description), entry->description, _countof(entry->description));
        info->Index = entry->index;
        info->Type = entry->type;
        info->DhcpEnabled = entry->dhcp;
        info->AddressLength = entry->physical_size;
        memcpy(info->Address, entry->physical, info->AddressLength);
        if (!entry->address_count)
        {
            memcpy(addr->IpAddress.String, "0.0.0.0", 8);
            memcpy(addr->IpMask.String, "0.0.0.0", 8);
        }
        for (j = 0; j < entry->address_count; j++)
        {
            if (j)
            {
                addr->Next = extra++;
                addr = addr->Next;
            }
            memcpy(addr->IpAddress.String, addresses[j].ip, 15);
            memcpy(addr->IpMask.String, addresses[j].mask, 15);
        }
        memcpy(info->GatewayList.IpAddress.String, entry->gateway, 15);
        memcpy(info->GatewayList.IpMask.String, "255.255.255.255", 16);
        memcpy(info->DhcpServer.IpAddress.String, entry->server, 15);
    }
    return ERROR_SUCCESS;
}

DWORD WINAPI GetAdaptersInfo(IP_ADAPTER_INFO *info, ULONG *size)
{
    struct adapter_list list;
    DWORD status;
    if (!size) return ERROR_INVALID_PARAMETER;
    status = read_adapters(&list, NET_ADAPTERS);
    if (!status) status = fill_adapters(info, size, &list);
    HeapFree(GetProcessHeap(), 0, list.data);
    return status;
}

/* Wine's GetInterfaceInfo uses the IPv4 list without software loopback.
 * Keep the provider's guest name after the TCP/IP device prefix. */
DWORD WINAPI GetInterfaceInfo(IP_INTERFACE_INFO *info, ULONG *size)
{
    static const WCHAR prefix[] = L"\\DEVICE\\TCPIP_";
    struct adapter_list list;
    if (!size) return ERROR_INVALID_PARAMETER;
    DWORD status = read_adapters(&list, NET_ADAPTERS);
    if (!status)
    {
        DWORD needed = FIELD_OFFSET(IP_INTERFACE_INFO, Adapter) + list.count * sizeof(*info->Adapter);
        if (!info || *size < needed)
        {
            *size = needed;
            status = ERROR_INSUFFICIENT_BUFFER;
        }
        else
        {
            memset(info, 0, needed);
            info->NumAdapters = list.count;
            for (DWORD i = 0; i < list.count; i++)
            {
                const struct adapter *entry = list.entries[i];
                IP_ADAPTER_INDEX_MAP *row = &info->Adapter[i];
                row->Index = entry->index;
                memcpy(row->Name, prefix, sizeof(prefix) - sizeof(WCHAR));
                DWORD offset = _countof(prefix) - 1;
                for (DWORD j = 0; offset + 1 < _countof(row->Name) && entry->name[j]; j++)
                    row->Name[offset++] = entry->name[j];
                if (row->Name[offset - 1] >= 0xd800 && row->Name[offset - 1] <= 0xdbff)
                    row->Name[offset - 1] = 0;
            }
        }
    }
    if (list.data) HeapFree(GetProcessHeap(), 0, list.data);
    return status;
}

static DWORD adapters_addresses_alloc(ULONG, ULONG, IP_ADAPTER_ADDRESSES **, ULONG *);
#include "wine-adapter-addresses.inc"

/* Wine frees each address node in a single allocation. All list entries
 * start with Length, Flags/Reserved, Next and SOCKET_ADDRESS. */
static void *ipv4_entry(ULONG length, IN_ADDR address)
{
    IP_ADAPTER_DNS_SERVER_ADDRESS *item = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                                   length + sizeof(SOCKADDR_IN));
    if (!item) return NULL;
    SOCKADDR_IN *socket = (SOCKADDR_IN *)((BYTE *)item + length);
    item->Length = length;
    item->Address.iSockaddrLength = sizeof(*socket);
    item->Address.lpSockaddr = (SOCKADDR *)socket;
    socket->sin_family = AF_INET;
    socket->sin_addr = address;
    return item;
}

static BOOL ipv4_value(const char *text, IN_ADDR *addr)
{
    WCHAR wide[16];
    WCHAR *end;
    for (int i = 0; i < 16; i++)
    {
        wide[i] = (BYTE)text[i];
        if (!wide[i]) return i && !RtlIpv4StringToAddressW(wide, TRUE, &end, addr) && !*end;
    }
    return FALSE;
}

static DWORD adapter_addresses(IP_ADAPTER_ADDRESSES *aa, const struct adapter *entry, ULONG flags,
                               const struct network_settings *settings, DWORD dns_count)
{
    const struct address *pair = (const struct address *)(entry + 1);
    IP_ADAPTER_UNICAST_ADDRESS **unicast = &aa->FirstUnicastAddress;
    IP_ADAPTER_PREFIX **prefix = &aa->FirstPrefix;
    IP_ADAPTER_DNS_SERVER_ADDRESS **dns = &aa->FirstDnsServerAddress;
    for (DWORD j = 0; j < entry->address_count; j++)
    {
        IN_ADDR address, mask;
        if (!ipv4_value(pair[j].ip, &address) || !ipv4_value(pair[j].mask, &mask))
            return ERROR_INVALID_DATA;
        ULONG bits = 0;
        while (bits < 32 && (((BYTE *)&mask)[bits / 8] & (0x80 >> (bits % 8)))) bits++;
        if (!(flags & GAA_FLAG_SKIP_UNICAST))
        {
            IP_ADAPTER_UNICAST_ADDRESS *node = ipv4_entry(sizeof(*node), address);
            if (!node) return ERROR_NOT_ENOUGH_MEMORY;
            node->PrefixOrigin = entry->dhcp ? IpPrefixOriginDhcp : IpPrefixOriginOther;
            node->SuffixOrigin = entry->dhcp ? IpSuffixOriginDhcp : IpSuffixOriginOther;
            node->DadState = IpDadStatePreferred;
            node->OnLinkPrefixLength = bits;
            *unicast = node;
            unicast = &node->Next;
        }
        if (flags & GAA_FLAG_INCLUDE_PREFIX)
        {
            address.s_addr &= mask.s_addr;
            IP_ADAPTER_PREFIX *node = ipv4_entry(sizeof(*node), address);
            if (!node) return ERROR_NOT_ENOUGH_MEMORY;
            node->PrefixLength = bits;
            *prefix = node;
            prefix = &node->Next;
        }
    }
    if (flags & GAA_FLAG_INCLUDE_GATEWAYS)
    {
        IN_ADDR gateway;
        if (!ipv4_value(entry->gateway, &gateway)) return ERROR_INVALID_DATA;
        if (gateway.s_addr && !(aa->FirstGatewayAddress = ipv4_entry(sizeof(*aa->FirstGatewayAddress), gateway)))
            return ERROR_NOT_ENOUGH_MEMORY;
    }
    for (DWORD i = 0; i < dns_count; i++)
    {
        *dns = ipv4_entry(sizeof(**dns), settings->servers[i]);
        if (!*dns) return ERROR_NOT_ENOUGH_MEMORY;
        dns = &(*dns)->Next;
    }
    return ERROR_SUCCESS;
}

struct adapter_names
{
    char name[4 * 260];
    WCHAR friendly[260], description[132];
};

static DWORD adapters_addresses_alloc(ULONG family, ULONG flags, IP_ADAPTER_ADDRESSES **info, ULONG *count)
{
    struct network_settings settings;
    struct adapter_list adapters;
    DWORD dns_count = 0;
    IP_ADAPTER_ADDRESSES *list = NULL;
    if (family != AF_UNSPEC && family != AF_INET && family != AF_INET6) return ERROR_INVALID_PARAMETER;
    if (family == AF_INET6 && !(flags & GAA_FLAG_INCLUDE_ALL_INTERFACES)) return ERROR_NO_DATA;
    DWORD status = read_adapters(&adapters, NET_ADAPTER_ADDRESSES);
    if (status) goto done;
    *count = adapters.count;
    list = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                     *count * (sizeof(*list) + sizeof(struct adapter_names)));
    if (!list) { status = ERROR_NOT_ENOUGH_MEMORY; goto done; }
    if (family != AF_INET6 && !(flags & GAA_FLAG_SKIP_DNS_SERVER)) dns_count = read_settings(&settings);
    struct adapter_names *names = (struct adapter_names *)(list + *count);
    for (DWORD i = 0; i < *count; i++)
    {
        const struct adapter *entry = adapters.entries[i];
        IP_ADAPTER_ADDRESSES *aa = list + i;
        aa->Length = sizeof(*aa);
        if (i) list[i - 1].Next = aa;
        aa->IfIndex = entry->index;
        aa->IfType = entry->type;
        aa->OperStatus = entry->oper_status;
        aa->Flags = IP_ADAPTER_IPV4_ENABLED | (entry->dhcp ? IP_ADAPTER_DHCP_ENABLED : 0);
        aa->PhysicalAddressLength = entry->physical_size;
        memcpy(aa->PhysicalAddress, entry->physical, entry->physical_size);
        copy_text(names[i].name, sizeof(names[i].name), entry->name, _countof(entry->name));
        aa->AdapterName = names[i].name;
        memcpy(names[i].description, entry->description, sizeof(entry->description) - sizeof(WCHAR));
        aa->Description = names[i].description;
        if (!(flags & GAA_FLAG_SKIP_FRIENDLY_NAME))
        {
            memcpy(names[i].friendly, entry->name, sizeof(entry->name) - sizeof(WCHAR));
            aa->FriendlyName = names[i].friendly;
        }
        aa->DnsSuffix = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(WCHAR));
        if (!aa->DnsSuffix) { status = ERROR_NOT_ENOUGH_MEMORY; goto done; }
        if (family != AF_INET6 && (status = adapter_addresses(aa, entry, flags, &settings, dns_count))) goto done;
    }
    *info = list;
done:
    if (status && list) adapters_addresses_free(list);
    HeapFree(GetProcessHeap(), 0, adapters.data);
    return status;
}

/* The provider describes IPv4 subnets and each adapter's default gateway.
 * Prefer the longest connected prefix, using snapshot order for ties. */
DWORD WINAPI GetBestInterfaceEx(struct sockaddr *dst, DWORD *index)
{
    if (!dst || !index || (dst->sa_family != AF_INET && dst->sa_family != AF_INET6))
        return ERROR_INVALID_PARAMETER;
    if (dst->sa_family == AF_INET6) return ERROR_NOT_FOUND;
    IN_ADDR target = ((struct sockaddr_in *)dst)->sin_addr;
    struct adapter_list adapters;
    DWORD status = read_adapters(&adapters, NET_ADAPTER_ADDRESSES);
    int longest = -1;
    DWORD best = 0;
    if (!status) for (DWORD i = 0; i < adapters.count; ++i) {
        const struct adapter *a = adapters.entries[i];
        if (a->oper_status != IfOperStatusUp) continue;
        const struct address *pair = (const struct address *)(a + 1);
        IN_ADDR gateway;
        if (longest < 0 && ipv4_value(a->gateway, &gateway) && gateway.s_addr) {
            longest = 0;
            best = a->index;
        }
        for (DWORD j = 0; j < a->address_count; ++j) {
            IN_ADDR ip, mask;
            if (!ipv4_value(pair[j].ip, &ip) || !ipv4_value(pair[j].mask, &mask) ||
                ((ip.s_addr ^ target.s_addr) & mask.s_addr)) continue;
            int bits = 0;
            while (bits < 32 && (((BYTE *)&mask)[bits / 8] & (0x80 >> (bits % 8)))) ++bits;
            if (bits > longest) {
                longest = bits;
                best = a->index;
            }
        }
    }
    if (adapters.data) HeapFree(GetProcessHeap(), 0, adapters.data);
    if (status && status != ERROR_NO_DATA) return status;
    if (longest < 0) return ERROR_NOT_FOUND;
    *index = best;
    return NO_ERROR;
}

DWORD WINAPI GetBestInterface(IPAddr address, DWORD *index)
{
    struct sockaddr_in dst = { .sin_family = AF_INET, .sin_addr.s_addr = address };
    return GetBestInterfaceEx((struct sockaddr *)&dst, index);
}

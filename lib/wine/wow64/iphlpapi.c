/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The PE32 ABI for IP_ADAPTER_INFO uses 32-bit lease times. */
#define _USE_32BIT_TIME_T
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#undef DECLSPEC_IMPORT
#define DECLSPEC_IMPORT
#include <iphlpapi.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);
NTSTATUS WINAPI RtlIpv4StringToAddressW(const WCHAR *, BOOLEAN, const WCHAR **, IN_ADDR *);
WCHAR *WINAPI RtlIpv4AddressToStringW(const IN_ADDR *, WCHAR *);

#define ADAPTER_BUFFER_SIZE (256 * 1024)

/* Pointer-free records from network-host.js. IP_ADDR_STRING and adapter
 * links must point into the caller's buffer in the guest address space. */
struct adapter
{
    DWORD index, type, physical_size, dhcp, address_count;
    BYTE physical[8];
    WCHAR name[260], description[132];
    char gateway[16], server[16];
};
struct address { char ip[16], mask[16]; };

_Static_assert(sizeof(struct adapter) == 844, "adapter transport layout");
_Static_assert(sizeof(IP_ADAPTER_INFO) == 640, "PE32 adapter layout");
_Static_assert(sizeof(FIXED_INFO) == 584, "PE32 fixed info layout");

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
    const WCHAR *end;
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
    n = WideCharToMultiByte(CP_ACP, 0, src, i, bytes, sizeof(bytes), NULL, NULL);
    if (n >= size) n = size - 1;
    memcpy(dest, bytes, n);
    dest[n] = 0;
}

static DWORD fill_adapters(IP_ADAPTER_INFO *info, ULONG *size, const BYTE *data)
{
    const BYTE *p = data + sizeof(DWORD), *end = data + ADAPTER_BUFFER_SIZE;
    const DWORD count = *(const DWORD *)data;
    DWORD i, j, needed = count * sizeof(*info);
    IP_ADDR_STRING *extra;

    if (!count) return ERROR_NO_DATA;
    if (count > 256) return ERROR_INVALID_DATA;
    for (i = 0; i < count; i++)
    {
        const struct adapter *entry = (const struct adapter *)p;
        if (end - p < sizeof(*entry)) return ERROR_INVALID_DATA;
        p += sizeof(*entry);
        if (entry->physical_size > sizeof(entry->physical) ||
            entry->address_count > (end - p) / sizeof(struct address)) return ERROR_INVALID_DATA;
        if (entry->address_count > 1)
            needed += (entry->address_count - 1) * sizeof(*extra);
        p += entry->address_count * sizeof(struct address);
    }
    if (!info || *size < needed)
    {
        *size = needed;
        return ERROR_BUFFER_OVERFLOW;
    }

    memset(info, 0, needed);
    extra = (IP_ADDR_STRING *)(info + count);
    p = data + sizeof(DWORD);
    for (i = 0; i < count; i++, info++)
    {
        const struct adapter *entry = (const struct adapter *)p;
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
        p = (const BYTE *)(addresses + entry->address_count);
    }
    return ERROR_SUCCESS;
}

DWORD WINAPI GetAdaptersInfo(IP_ADAPTER_INFO *info, ULONG *size)
{
    BYTE *data;
    DWORD status;
    if (!size) return ERROR_INVALID_PARAMETER;
    data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ADAPTER_BUFFER_SIZE);
    if (!data) return ERROR_NOT_ENOUGH_MEMORY;
    status = GuiRequest(NULL, GUI_GUEST_NETWORK, NET_ADAPTERS, (unsigned *)data);
    if (!status) status = fill_adapters(info, size, data);
    HeapFree(GetProcessHeap(), 0, data);
    return status;
}

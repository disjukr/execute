/* SPDX-License-Identifier: LGPL-2.1-or-later
 * One provider snapshot format for IP Helper and Winsock NLA. */
#define ADAPTER_BUFFER_SIZE (256 * 1024)

/* Pointer-free records from network-host.js. IP_ADDR_STRING and adapter
 * links must point into the caller's buffer in the guest address space. */
struct adapter
{
    DWORD index, type, physical_size, dhcp, address_count;
    BYTE physical[8];
    WCHAR name[260], description[132];
    char gateway[16], server[16];
    DWORD oper_status;
};
struct address { char ip[16], mask[16]; };

_Static_assert(sizeof(struct adapter) == 848, "adapter transport layout");
struct adapter_list
{
    BYTE *data;
    DWORD count;
    const struct adapter *entries[256];
};

/* The adapter queries share the transport. Validate each variable-length record
 * once, before computing sizes or touching the caller's buffer. */
static DWORD read_adapters(struct adapter_list *list, unsigned action)
{
    list->data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ADAPTER_BUFFER_SIZE);
    if (!list->data) return ERROR_NOT_ENOUGH_MEMORY;
    DWORD status = GuiRequest(NULL, GUI_GUEST_NETWORK, action, (unsigned *)list->data);
    if (status) return status;
    list->count = *(const DWORD *)list->data;
    if (!list->count) return ERROR_NO_DATA;
    if (list->count > _countof(list->entries)) return ERROR_INVALID_DATA;
    const BYTE *p = list->data + sizeof(DWORD), *end = list->data + ADAPTER_BUFFER_SIZE;
    for (DWORD i = 0; i < list->count; i++)
    {
        const struct adapter *entry = (const struct adapter *)p;
        if (end - p < sizeof(*entry)) return ERROR_INVALID_DATA;
        p += sizeof(*entry);
        if (!entry->oper_status || entry->oper_status > 7 || entry->name[259] || entry->description[131] ||
            entry->physical_size > sizeof(entry->physical) ||
            entry->address_count > (end - p) / sizeof(struct address)) return ERROR_INVALID_DATA;
        list->entries[i] = entry;
        p += entry->address_count * sizeof(struct address);
    }
    return ERROR_SUCCESS;
}

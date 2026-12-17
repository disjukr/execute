#include <windows.h>
#include <winver.h>
#include <winternl.h>
#include <string.h>
#include <wchar.h>

#define TRACE(...) ((void)0)
#define tolower version_tolower
#define _strnicmp version_strnicmp
#define _wcsnicmp version_wcsnicmp
#define _wcsicmp version_wcsicmp
#define strnicmp version_strnicmp
#define wcsnicmp version_wcsnicmp
#define wcsicmp version_wcsicmp
#define lstrlenW wcslen
#include "wine-version-string.inc"
#include "wine-version-layout.inc"

/* Locate a complete bounded key before Wine's resource traversal reads it. */
static BOOL version_node_valid(const void *node, SIZE_T available, SIZE_T header, SIZE_T unit)
{
    if (available < header + unit) return FALSE;
    const WORD length = *(const WORD *)node;
    if (length < header + unit || length > available) return FALSE;
    const BYTE *bytes = node;
    for (SIZE_T offset = header; offset + unit <= length; offset += unit)
    {
        if (bytes[offset] || (unit == sizeof(WCHAR) && bytes[offset + 1])) continue;
        const WORD *words = node;
        SIZE_T value_size = words[1];
        if (!value_size) return TRUE;
        if (unit == sizeof(WCHAR) && words[2]) value_size *= sizeof(WCHAR);
        SIZE_T value_offset = (offset + unit + 3) & ~(SIZE_T)3;
        return value_offset <= length && value_size <= length - value_offset;
    }
    return FALSE;
}

static BOOL version_root_valid(const void *data)
{
    if (!data) return FALSE;
    const WORD length = *(const WORD *)data;
    if (length < FIELD_OFFSET(VS_VERSION_INFO_STRUCT16, szKey) + sizeof(char)) return FALSE;
    if (VersionInfoIs16(data))
        return version_node_valid(data, length, FIELD_OFFSET(VS_VERSION_INFO_STRUCT16, szKey), sizeof(char));
    return version_node_valid(data, length, FIELD_OFFSET(VS_VERSION_INFO_STRUCT32, szKey), sizeof(WCHAR));
}

#include "wine-version-query.inc"
#include "version-file.h"
#include "wine-version-ansi.inc"

#define _ADVAPI32_
#ifndef NDEBUG
#define NDEBUG
#endif
#include <windows.h>
#include <assert.h>
#include <iads.h>
#include <sddl.h>
#include <string.h>
#include <wchar.h>

#define __msvcrt_ulong unsigned long
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

static int sechost_iswctype(WCHAR value, WORD mask)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &value, 1, &type) && (type & mask);
}

static void *sechost_alloc(SIZE_T size) { return HeapAlloc(GetProcessHeap(), 0, size); }
static void sechost_free(void *value) { HeapFree(GetProcessHeap(), 0, value); }

#undef iswspace
#undef iswdigit
#define iswspace(value) sechost_iswctype((value), C1_SPACE)
#define iswdigit(value) sechost_iswctype((value), C1_DIGIT)
#define GetSidLengthRequired(count) FIELD_OFFSET(SID, SubAuthority[count])
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define malloc sechost_alloc
#define free sechost_free
#define _wcsnicmp sechost_wcsnicmp
#define wcsnicmp sechost_wcsnicmp
#define DECLSPEC_HOTPATCH
#include "wine-sechost-string.inc"
#include "wine-sechost-sddl.inc"

/* Execute's file provider exposes ordinary files, with no EFS metadata. */
BOOL WINAPI DecryptFileW(LPCWSTR path, DWORD reserved)
{
    if (!path || reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD attributes=GetFileAttributesW(path);
    if (attributes==INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(attributes & FILE_ATTRIBUTE_ENCRYPTED)) return TRUE;
    SetLastError(ERROR_NO_EFS);
    return FALSE;
}

DWORD WINAPI DuplicateEncryptionInfoFile(LPCWSTR source, LPCWSTR destination,
    DWORD creation, DWORD attributes, LPSECURITY_ATTRIBUTES security)
{
    if (!source || !destination) return ERROR_INVALID_PARAMETER;
    DWORD source_attributes=GetFileAttributesW(source);
    if (source_attributes==INVALID_FILE_ATTRIBUTES) return GetLastError();
    return source_attributes & FILE_ATTRIBUTE_ENCRYPTED ? ERROR_NO_EFS : ERROR_FILE_NOT_ENCRYPTED;
}

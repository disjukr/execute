/* Adapter for the pinned Wine DOS-to-NT pathname routines.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static BOOL guest_path_separator(WCHAR ch) { return ch==L'\\' || ch==L'/'; }

static int guest_path_compare_bytes(const void *first,const void *second,SIZE_T size)
{
    const BYTE *a=first,*b=second;
    for (SIZE_T i=0;i<size;++i)
        if (a[i]!=b[i]) return a[i]-b[i];
    return 0;
}

/* Wine's inputs here are the fixed ASCII device names. */
static int guest_path_case_compare_n(const WCHAR *first,const WCHAR *second,int size)
{
    return CompareStringOrdinal(first,size,second,size,TRUE)!=CSTR_EQUAL;
}

static int guest_path_case_compare(const WCHAR *first,const WCHAR *second)
{
    return guest_path_case_compare_n(first,second,-1);
}

static BOOL guest_path_is_directory(const WCHAR *path)
{
    DWORD attributes=GetFileAttributesW(path);
    return attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY);
}

#include "wine-dos-to-nt-path.inc"

ULONG WINAPI ExecuteRtlIsDosDeviceNameU(PCWSTR name)
{
    return guest_dos_device(name);
}

NTSTATUS WINAPI execute_dos_to_nt_path(const WCHAR *dos,UNICODE_STRING *out,WCHAR **file_part,CURDIR *relative)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    if (file_part) *file_part=NULL;
    WCHAR *part=NULL;
    DWORD last_error=GetLastError();
    NTSTATUS status=guest_convert_dos_path(dos,out,&part,relative);
    SetLastError(last_error);
    if (!status && file_part) *file_part=part;
    return status;
}

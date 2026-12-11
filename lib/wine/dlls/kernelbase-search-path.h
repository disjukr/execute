/* SPDX-License-Identifier: GPL-2.0-or-later */
int guest_search_path_type(const WCHAR *);
static WCHAR *guest_search_first(const WCHAR *text, WCHAR character)
{
    while (*text && *text!=character) ++text;
    return *text==character ? (WCHAR *)text : NULL;
}

static WCHAR *guest_search_last(const WCHAR *text, WCHAR character)
{
    const WCHAR *last=NULL;
    do {
        if (*text==character) last=text;
    } while (*text++);
    return (WCHAR *)last;
}

static const WCHAR *guest_skip_search_spaces(const WCHAR *text)
{
    while (*text==L' ') ++text;
    return text;
}

static void guest_search_append(WCHAR *destination, const WCHAR *text)
{
    guest_version_wide_copy(destination+guest_wide_length(destination),text);
}

static BOOL guest_file_exists(const WCHAR *path)
{
    const DWORD error=GetLastError();
    const DWORD attributes=GetFileAttributesW(path);
    SetLastError(error);
    return attributes!=INVALID_FILE_ATTRIBUTES;
}

static ULONG guest_get_full_path(const WCHAR *path, ULONG bytes, WCHAR *buffer, WCHAR **last)
{
    return GetFullPathNameW(path,bytes/sizeof(WCHAR),buffer,last)*sizeof(WCHAR);
}

static NTSTATUS guest_get_search_path(WCHAR **result);
#include "wine-search-path.inc"

static NTSTATUS guest_get_search_path(WCHAR **result)
{
    const WCHAR *image=NtCurrentTeb()->Peb->ProcessParameters->ImagePathName.Buffer;
    const SIZE_T image_length=get_module_path_end(image)-image;
    static const WCHAR system_path[]=L"C:\\windows\\system32;C:\\windows\\system;C:\\windows";
    const SIZE_T prefix=image_length+1+2+ARRAY_SIZE(system_path);
    const DWORD last_error=GetLastError();
    DWORD path_capacity=GetEnvironmentVariableW(L"PATH",NULL,0);
    for (;;) {
        WCHAR *path=RtlAllocateHeap(GetProcessHeap(),0,(prefix+path_capacity+1)*sizeof(WCHAR));
        if (!path) return STATUS_NO_MEMORY;
        WCHAR *end=append_path(path,image,image_length);
        end=append_path(end,L".",-1);
        end=append_path(end,system_path,-1);
        DWORD length=path_capacity ? GetEnvironmentVariableW(L"PATH",end,path_capacity) : 0;
        if (!length || length<path_capacity) {
            end[length]=0;
            SetLastError(last_error);
            *result=path;
            return STATUS_SUCCESS;
        }
        RtlFreeHeap(GetProcessHeap(),0,path);
        path_capacity=length;
    }
}

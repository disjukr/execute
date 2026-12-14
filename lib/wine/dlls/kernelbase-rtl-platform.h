/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Rtl helpers share the guest loader, Unicode tables and heap. */
NTSTATUS WINAPI ExecuteRtlIsApiSetImplemented(const char *name)
{
    if (!name || !*name) return STATUS_INVALID_PARAMETER;
    return IsApiSetImplemented(name) ? STATUS_SUCCESS : STATUS_APISET_NOT_PRESENT;
}

WCHAR *WINAPI ExecuteRtlFindUnicodeSubstring(const UNICODE_STRING *string,const UNICODE_STRING *needle,
                                            BOOLEAN insensitive)
{
    if (!string || !needle || string->Length<needle->Length || !string->Buffer ||
        !needle->Buffer || !needle->Length || ((string->Length|needle->Length)&1)) return NULL;
    UINT n=needle->Length/2,limit=(string->Length-needle->Length)/2;
    for (UINT i=0;i<=limit;++i)
        if (!RtlCompareUnicodeStrings(string->Buffer+i,n,needle->Buffer,n,insensitive)) return string->Buffer+i;
    return NULL;
}

NTSTATUS WINAPI ExecuteRtlStringFromGUIDEx(const GUID *guid,UNICODE_STRING *out,BOOLEAN allocate)
{
    if (!guid || !out) return STATUS_INVALID_PARAMETER;
    if (allocate) return RtlStringFromGUID(guid,out);
    if (!out->Buffer || out->MaximumLength<39*sizeof(WCHAR)) return STATUS_BUFFER_TOO_SMALL;
    UNICODE_STRING tmp;
    NTSTATUS status=RtlStringFromGUID(guid,&tmp);
    if (!status) {
        registry_copy(out->Buffer,tmp.Buffer,tmp.Length+sizeof(WCHAR));
        out->Length=tmp.Length;
        RtlFreeUnicodeString(&tmp);
    }
    return status;
}

/* This desktop guest has a unified filesystem and registry with no
 * separate state partitions. Return the caller's normal fallback path. */
BOOLEAN WINAPI ExecuteRtlIsStateSeparationEnabled(void)
{
    return FALSE;
}
NTSTATUS WINAPI ExecuteRtlGetPersistedStateLocation(const WCHAR *source,const WCHAR *value,
                                                    const WCHAR *fallback,ULONG type,WCHAR *path,
                                                    ULONG capacity,ULONG *needed)
{
    if (!source || type>1) return STATUS_INVALID_PARAMETER;
    if (!fallback) return STATUS_OBJECT_NAME_NOT_FOUND;
    ULONG count=0;
    while (fallback[count]) if (++count>=32767) return STATUS_NAME_TOO_LONG;
    ULONG bytes=(count+1)*sizeof(WCHAR);
    if (needed) *needed=bytes;
    if (!path || capacity<bytes) return STATUS_BUFFER_TOO_SMALL;
    registry_copy(path,fallback,bytes);
    return STATUS_SUCCESS;
}

/* Guest process groups have no firmware store or boot manager. The
 * interactive guest token cannot modify global system configuration. */
NTSTATUS WINAPI ExecuteNtQuerySystemEnvironmentValueEx(UNICODE_STRING *name,GUID *vendor,void *data,
                                                       ULONG *size,ULONG *attributes)
{
    if (!name || !vendor || !size) return STATUS_INVALID_PARAMETER;
    return STATUS_PRIVILEGE_NOT_HELD;
}

NTSTATUS WINAPI ExecuteZwFilterBootOption(ULONG operation,ULONG object,ULONG element,void *data,ULONG size)
{
    return STATUS_PRIVILEGE_NOT_HELD;
}

NTSTATUS WINAPI ExecuteNtSetSystemInformation(ULONG cls,void *data,ULONG size)
{
    if (size && !data) return STATUS_ACCESS_VIOLATION;
    return STATUS_PRIVILEGE_NOT_HELD;
}

NTSTATUS WINAPI ExecuteNtQuerySecurityPolicy(void)
{
    /* The guest exposes no system-wide security policy store. */
    return STATUS_NOT_SUPPORTED;
}

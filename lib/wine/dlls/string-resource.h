/* Wine stores each string block as sixteen counted, contiguous UTF-16 strings. */
static const WCHAR *string_resource_lang(HINSTANCE instance, UINT id, WORD lang, UINT *length)
{
    HRSRC resource = FindResourceExW(instance, (LPCWSTR)RT_STRING, MAKEINTRESOURCEW((LOWORD(id) >> 4) + 1), lang);
    if (!resource) return NULL;
    DWORD remaining = SizeofResource(instance, resource) / sizeof(WCHAR);
    const WCHAR *entry = LockResource(LoadResource(instance, resource));
    if (!entry) return NULL;
    for (UINT index = 0; index <= (id & 15); ++index)
    {
        if (!remaining || *entry >= remaining)
        {
            SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
            return NULL;
        }
        UINT count = *entry++;
        if (index == (id & 15))
        {
            *length = count;
            return entry;
        }
        remaining -= count + 1;
        entry += count;
    }
    return NULL;
}

static const WCHAR *string_resource(HINSTANCE instance, UINT id, UINT *length)
{
    return string_resource_lang(instance,id,0,length);
}

INT WINAPI LoadStringW(HINSTANCE instance, UINT id, WCHAR *buffer, INT capacity)
{
    if (!buffer || capacity < 0) return 0;
    UINT length;
    const WCHAR *entry = string_resource(instance, id, &length);
    if (!entry)
    {
        if (capacity) buffer[0] = 0;
        return 0;
    }
    if (!capacity)
    {
        *(const WCHAR **)buffer = entry;
        return length;
    }
    if (length >= (UINT)capacity) length = capacity - 1;
    for (UINT i = 0; i < length; ++i) buffer[i] = entry[i];
    buffer[length] = 0;
    return length;
}

INT WINAPI LoadStringA(HINSTANCE instance, UINT id, char *buffer, INT capacity)
{
    if (!capacity) return -1;
    if (!buffer || capacity < 0) return 0;
    UINT length;
    DWORD converted = 0;
    const WCHAR *entry = string_resource(instance, id, &length);
    if (entry && length)
        RtlUnicodeToMultiByteN(buffer, capacity - 1, &converted, entry, length * sizeof(WCHAR));
    buffer[converted] = 0;
    return converted;
}

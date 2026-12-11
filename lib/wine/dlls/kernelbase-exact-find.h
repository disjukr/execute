/* The direct-name branch of Wine kernelbase/file.c FindFirstFileExW.
 * Return one filesystem entry and a real search handle. */
struct exact_search {
    struct exact_search *next;
};
static struct exact_search *exact_searches;
static RTL_CRITICAL_SECTION exact_search_lock={.LockCount=-1};

static struct exact_search **exact_search_slot(HANDLE handle)
{
    struct exact_search **slot=&exact_searches;
    while (*slot && *slot!=handle) slot=&(*slot)->next;
    return slot;
}

HANDLE WINAPI FindFirstFileExW(LPCWSTR name,FINDEX_INFO_LEVELS level,void *buffer,
                              FINDEX_SEARCH_OPS search_op,void *filter,DWORD flags)
{
    WIN32_FIND_DATAW *data=buffer;
    if (!name || !*name || !data) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    if ((level!=FindExInfoStandard && level!=FindExInfoBasic) ||
        (search_op!=FindExSearchNameMatch && search_op!=FindExSearchLimitToDirectories) ||
        filter || flags&~(FIND_FIRST_EX_CASE_SENSITIVE|FIND_FIRST_EX_LARGE_FETCH)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    if (flags&FIND_FIRST_EX_CASE_SENSITIVE) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return INVALID_HANDLE_VALUE;
    }
    WCHAR path[MAX_PATH],*leaf=NULL;
    const DWORD length=GetFullPathNameW(name,MAX_PATH,path,&leaf);
    if (!length) return INVALID_HANDLE_VALUE;
    if (length>=MAX_PATH || !leaf || !*leaf) {
        SetLastError(length>=MAX_PATH ? ERROR_FILENAME_EXCED_RANGE : ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    for (const WCHAR *p=path;*p;p++) if (*p==L'*' || *p==L'?') {
        SetLastError(ERROR_NOT_SUPPORTED);
        return INVALID_HANDLE_VALUE;
    }
    WIN32_FILE_ATTRIBUTE_DATA attrs;
    if (!GetFileAttributesExW(path,GetFileExInfoStandard,&attrs)) return INVALID_HANDLE_VALUE;
    if (search_op==FindExSearchLimitToDirectories && !(attrs.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    struct exact_search *search=HeapAlloc(GetProcessHeap(),0,sizeof(*search));
    if (!search) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    __stosb((BYTE *)data,0,sizeof(*data));
    data->dwFileAttributes=attrs.dwFileAttributes;
    data->ftCreationTime=attrs.ftCreationTime;
    data->ftLastAccessTime=attrs.ftLastAccessTime;
    data->ftLastWriteTime=attrs.ftLastWriteTime;
    data->nFileSizeHigh=attrs.nFileSizeHigh;
    data->nFileSizeLow=attrs.nFileSizeLow;
    for (UINT i=0;;i++) {
        data->cFileName[i]=leaf[i];
        if (!leaf[i]) break;
    }
    EnterCriticalSection(&exact_search_lock);
    search->next=exact_searches;
    exact_searches=search;
    LeaveCriticalSection(&exact_search_lock);
    return search;
}

HANDLE WINAPI FindFirstFileW(LPCWSTR name,WIN32_FIND_DATAW *data)
{
    return FindFirstFileExW(name,FindExInfoStandard,data,FindExSearchNameMatch,NULL,0);
}

BOOL WINAPI FindNextFileW(HANDLE handle,WIN32_FIND_DATAW *data)
{
    if (!data) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    EnterCriticalSection(&exact_search_lock);
    const BOOL found=*exact_search_slot(handle)!=NULL;
    LeaveCriticalSection(&exact_search_lock);
    SetLastError(found ? ERROR_NO_MORE_FILES : ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL WINAPI FindClose(HANDLE handle)
{
    EnterCriticalSection(&exact_search_lock);
    struct exact_search **slot=exact_search_slot(handle),*search=*slot;
    if (search) *slot=search->next;
    LeaveCriticalSection(&exact_search_lock);
    if (!search) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    return HeapFree(GetProcessHeap(),0,search);
}

/* Exact names use a single attributes query. Wildcard searches keep an
 * NT directory handle and a reusable batch of FILE_DIRECTORY_INFORMATION. */
struct exact_search {
    struct exact_search *next;
    HANDLE directory;
    BOOL directories,stream;
    DWORD capacity,cursor,used;
    BYTE buffer[];
};
static struct exact_search *exact_searches;
static RTL_CRITICAL_SECTION exact_search_lock={.LockCount=-1};

static struct exact_search **exact_search_slot(HANDLE handle)
{
    struct exact_search **slot=&exact_searches;
    while (*slot && *slot!=handle) slot=&(*slot)->next;
    return slot;
}

/* Like Wine kernelbase/file.c, keep the first mask on the NT directory
 * handle and consume the records from each NtQueryDirectoryFile batch. */
struct find_name { USHORT length,maximum; const WCHAR *text; };
struct find_attributes {
    ULONG length;
    HANDLE root;
    struct find_name *name;
    ULONG flags;
    void *security,*quality;
};
struct find_io { ULONG_PTR status,bytes; };
struct find_record {
    DWORD next,index;
    FILETIME created,accessed,written,changed;
    ULARGE_INTEGER size,allocation;
    DWORD attributes,length;
    WCHAR name[1];
};
_Static_assert(offsetof(struct find_record,name)==64,"FILE_DIRECTORY_INFORMATION");
__declspec(dllimport) NTSTATUS WINAPI NtOpenFile(HANDLE *,ACCESS_MASK,struct find_attributes *,
                                                struct find_io *,ULONG,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtQueryDirectoryFile(HANDLE,HANDLE,void *,void *,struct find_io *,
                                                           void *,ULONG,ULONG,BOOLEAN,struct find_name *,BOOLEAN);

static DWORD find_batch(struct exact_search *search,struct find_name *mask,WIN32_FIND_DATAW *data)
{
    if (!search->directory) return ERROR_NO_MORE_FILES;
    for (;;) {
        if (search->cursor==search->used) {
            struct find_io io;
            NTSTATUS status=NtQueryDirectoryFile(search->directory,NULL,NULL,NULL,&io,
                search->buffer,search->capacity,1,FALSE,mask,FALSE);
            if (status==STATUS_NO_MORE_FILES || status==STATUS_NO_MORE_ENTRIES || status==STATUS_NO_SUCH_FILE)
                return ERROR_NO_MORE_FILES;
            if (status) return RtlNtStatusToDosErrorNoTeb(status);
            if (!io.bytes || io.bytes>search->capacity) return ERROR_INVALID_DATA;
            search->cursor=0;
            search->used=io.bytes;
            mask=NULL;
        }
        const struct find_record *record=(const void *)(search->buffer+search->cursor);
        ULONG left=search->used-search->cursor;
        if (left<64 || record->length>left-64 || (record->length&1) ||
            (record->next && ((record->next&7) || record->next<64+record->length || record->next>left)))
            return ERROR_INVALID_DATA;
        search->cursor=record->next ? search->cursor+record->next : search->used;
        if (search->directories && !(record->attributes&FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (record->length>=sizeof(data->cFileName)) continue;
        __stosb((BYTE *)data,0,sizeof(*data));
        data->dwFileAttributes=record->attributes;
        data->ftCreationTime=record->created;
        data->ftLastAccessTime=record->accessed;
        data->ftLastWriteTime=record->written;
        data->nFileSizeHigh=record->size.HighPart;
        data->nFileSizeLow=record->size.LowPart;
        for (UINT i=0;i<record->length/sizeof(WCHAR);i++) data->cFileName[i]=record->name[i];
        return ERROR_SUCCESS;
    }
}

#include "wine-find-mask.inc"

static DWORD open_search(struct exact_search *search,const WCHAR *path,const WCHAR *leaf,WIN32_FIND_DATAW *data)
{
    WCHAR directory[MAX_PATH+4]=L"\\??\\";
    UINT n=leaf-path;
    if (n>3 && path[n-1]==L'\\') --n;
    for (UINT i=0;i<n;i++) directory[4+i]=path[i];
    USHORT bytes=(n+4)*sizeof(WCHAR);
    struct find_name name={bytes,bytes,directory};
    struct find_attributes attr={sizeof(attr),NULL,&name,0x40,NULL,NULL};
    struct find_io io;
    NTSTATUS status=NtOpenFile(&search->directory,FILE_LIST_DIRECTORY|SYNCHRONIZE,&attr,&io,
                               FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,0x21);
    if (status) return status==STATUS_OBJECT_NAME_NOT_FOUND || status==STATUS_NOT_A_DIRECTORY
        ? ERROR_PATH_NOT_FOUND : RtlNtStatusToDosErrorNoTeb(status);
    WCHAR *pattern=fixup_mask(leaf);
    if (!pattern) return ERROR_NOT_ENOUGH_MEMORY;
    UINT chars=wide_length(pattern);
    struct find_name mask={chars*sizeof(WCHAR),chars*sizeof(WCHAR),pattern};
    DWORD error=find_batch(search,&mask,data);
    HeapFree(GetProcessHeap(),0,pattern);
    return error==ERROR_NO_MORE_FILES ? ERROR_FILE_NOT_FOUND : error;
}

static HANDLE publish_search(struct exact_search *search)
{
    EnterCriticalSection(&exact_search_lock);
    search->next=exact_searches;
    exact_searches=search;
    LeaveCriticalSection(&exact_search_lock);
    return search;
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
        if (p<leaf) { SetLastError(ERROR_INVALID_NAME); return INVALID_HANDLE_VALUE; }
        UINT capacity=flags&FIND_FIRST_EX_LARGE_FETCH ? 65536 : 8192;
        struct exact_search *search=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*search)+capacity);
        if (!search) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return INVALID_HANDLE_VALUE; }
        search->capacity=capacity;
        search->directories=search_op==FindExSearchLimitToDirectories;
        DWORD error=open_search(search,path,leaf,data);
        if (!error) return publish_search(search);
        if (search->directory) CloseHandle(search->directory);
        HeapFree(GetProcessHeap(),0,search);
        SetLastError(error);
        return INVALID_HANDLE_VALUE;
    }
    WIN32_FILE_ATTRIBUTE_DATA attrs;
    if (!GetFileAttributesExW(path,GetFileExInfoStandard,&attrs)) return INVALID_HANDLE_VALUE;
    if (search_op==FindExSearchLimitToDirectories && !(attrs.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    struct exact_search *search=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*search));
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
    return publish_search(search);
}

HANDLE WINAPI FindFirstFileW(LPCWSTR name,WIN32_FIND_DATAW *data)
{
    return FindFirstFileExW(name,FindExInfoStandard,data,FindExSearchNameMatch,NULL,0);
}

BOOL WINAPI FindNextFileW(HANDLE handle,WIN32_FIND_DATAW *data)
{
    if (!data) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    EnterCriticalSection(&exact_search_lock);
    struct exact_search *search=*exact_search_slot(handle);
    DWORD error=search && !search->stream ? find_batch(search,NULL,data) : ERROR_INVALID_HANDLE;
    LeaveCriticalSection(&exact_search_lock);
    if (error) SetLastError(error);
    return !error;
}

/* The guest filesystem stores one unnamed data stream per regular file.
 * Directories have no such stream. Like a Win32 stream search, the returned
 * snapshot remains valid even if the file is renamed or removed. */
HANDLE WINAPI FindFirstStreamW(LPCWSTR name,STREAM_INFO_LEVELS level,void *buffer,DWORD flags)
{
    if (level!=FindStreamInfoStandard || flags || !buffer || !name || !*name) {
        SetLastError(name && !*name ? ERROR_PATH_NOT_FOUND : ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    DWORD previous=GetLastError();
    WIN32_FILE_ATTRIBUTE_DATA attrs;
    if (!GetFileAttributesExW(name,GetFileExInfoStandard,&attrs)) return INVALID_HANDLE_VALUE;
    if (attrs.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
        SetLastError(ERROR_HANDLE_EOF);
        return INVALID_HANDLE_VALUE;
    }
    struct exact_search *search=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*search));
    if (!search) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    search->stream=TRUE;
    WIN32_FIND_STREAM_DATA *data=buffer;
    data->StreamSize.HighPart=attrs.nFileSizeHigh;
    data->StreamSize.LowPart=attrs.nFileSizeLow;
    static const WCHAR stream[]=L"::$DATA";
    for (UINT i=0;i<ARRAYSIZE(stream);i++) data->cStreamName[i]=stream[i];
    HANDLE handle=publish_search(search);
    SetLastError(previous);
    return handle;
}

BOOL WINAPI FindNextStreamW(HANDLE handle,void *buffer)
{
    if (!buffer) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    EnterCriticalSection(&exact_search_lock);
    struct exact_search *search=*exact_search_slot(handle);
    DWORD error=search && search->stream ? ERROR_HANDLE_EOF : ERROR_INVALID_HANDLE;
    LeaveCriticalSection(&exact_search_lock);
    SetLastError(error);
    return FALSE;
}

BOOL WINAPI FindClose(HANDLE handle)
{
    EnterCriticalSection(&exact_search_lock);
    struct exact_search **slot=exact_search_slot(handle),*search=*slot;
    if (search) *slot=search->next;
    LeaveCriticalSection(&exact_search_lock);
    if (!search) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (search->directory) CloseHandle(search->directory);
    return HeapFree(GetProcessHeap(),0,search);
}

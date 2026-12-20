/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine shell32 enumidlist.c, shfldr_fs.c and shfldr_mycomp.c semantics.
 * Snapshot guest entries so Reset and Clone don't reopen a directory and
 * returned child PIDLs have independent lifetimes. */
static const IID shell_enum_idlist={0x000214f2,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const CLSID shell_computer_class={0x20d04fe0,0x3aea,0x1069,{0xa2,0xd8,8,0,0x2b,0x30,0x30,0x9d}};

struct shell_children {
    LONG refs;
    SIZE_T count, capacity;
    PITEMID_CHILD *items;
};
struct shell_id_cursor {
    IEnumIDList iface;
    LONG refs;
    struct shell_children *children;
    SIZE_T index;
};

static struct shell_id_cursor *shell_cursor(IEnumIDList *iface)
{ return CONTAINING_RECORD(iface,struct shell_id_cursor,iface); }
static ULONG WINAPI shell_cursor_add(IEnumIDList *iface)
{ return InterlockedIncrement(&shell_cursor(iface)->refs); }
static HRESULT WINAPI shell_cursor_query(IEnumIDList *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id || (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_enum_idlist)))
        return E_NOINTERFACE;
    shell_cursor_add(iface);
    *out=iface;
    return S_OK;
}
static void shell_children_release(struct shell_children *children)
{
    if (InterlockedDecrement(&children->refs)) return;
    for (SIZE_T i=0;i<children->count;++i) shell_item_task_free(children->items[i]);
    if (children->items) HeapFree(GetProcessHeap(),0,children->items);
    HeapFree(GetProcessHeap(),0,children);
}
static ULONG WINAPI shell_cursor_drop(IEnumIDList *iface)
{
    struct shell_id_cursor *cursor=shell_cursor(iface);
    ULONG refs=InterlockedDecrement(&cursor->refs);
    if (!refs) {
        shell_children_release(cursor->children);
        HeapFree(GetProcessHeap(),0,cursor);
    }
    return refs;
}
static HRESULT WINAPI shell_cursor_next(IEnumIDList *iface,ULONG count,PITEMID_CHILD *items,ULONG *fetched)
{
    struct shell_id_cursor *cursor=shell_cursor(iface);
    if (fetched) *fetched=0;
    if (!items || (!fetched && count>1)) return E_INVALIDARG;
    ULONG n=0;
    while (n<count && cursor->index+n<cursor->children->count) {
        items[n]=(PITEMID_CHILD)ILClone((PCUIDLIST_RELATIVE)cursor->children->items[cursor->index+n]);
        if (!items[n]) {
            while (n) {
                shell_item_task_free(items[--n]);
                items[n]=NULL;
            }
            return E_OUTOFMEMORY;
        }
        ++n;
    }
    if (n<count) items[n]=NULL;
    cursor->index+=n;
    if (fetched) *fetched=n;
    return n==count ? S_OK : S_FALSE;
}
static HRESULT WINAPI shell_cursor_skip(IEnumIDList *iface,ULONG count)
{
    struct shell_id_cursor *cursor=shell_cursor(iface);
    SIZE_T left=cursor->children->count-cursor->index;
    cursor->index+=min(left,count);
    return left>=count ? S_OK : S_FALSE;
}
static HRESULT WINAPI shell_cursor_reset(IEnumIDList *iface)
{
    shell_cursor(iface)->index=0;
    return S_OK;
}
static HRESULT shell_cursor_create(struct shell_children *children,SIZE_T index,IEnumIDList **out);
static HRESULT WINAPI shell_cursor_clone(IEnumIDList *iface,IEnumIDList **out)
{
    struct shell_id_cursor *cursor=shell_cursor(iface);
    return shell_cursor_create(cursor->children,cursor->index,out);
}
static IEnumIDListVtbl shell_cursor_methods={
    shell_cursor_query,shell_cursor_add,shell_cursor_drop,shell_cursor_next,
    shell_cursor_skip,shell_cursor_reset,shell_cursor_clone
};
static HRESULT shell_cursor_create(struct shell_children *children,SIZE_T index,IEnumIDList **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct shell_id_cursor *cursor=HeapAlloc(GetProcessHeap(),0,sizeof(*cursor));
    if (!cursor) return E_OUTOFMEMORY;
    cursor->iface.lpVtbl=&shell_cursor_methods;
    cursor->refs=1;
    cursor->index=index;
    cursor->children=children;
    InterlockedIncrement(&children->refs);
    *out=&cursor->iface;
    return S_OK;
}

static PIDLIST_ABSOLUTE shell_computer_pidl(void)
{
    BYTE *item=shell_item_task_alloc(sizeof(shell_computer_item)+2);
    if (item) {
        for (UINT i=0;i<sizeof(shell_computer_item);++i) item[i]=shell_computer_item[i];
        shell_item_write_word(item+sizeof(shell_computer_item),0);
    }
    return (PIDLIST_ABSOLUTE)item;
}
static HRESULT shell_children_append(struct shell_children *children,PITEMID_CHILD item)
{
    if (!item) return E_OUTOFMEMORY;
    if (children->count==children->capacity) {
        SIZE_T n=children->capacity ? children->capacity*2 : 8;
        void *list=NULL;
        if (n>children->capacity && n<=(SIZE_T)-1/sizeof(item))
            list=children->items ? HeapReAlloc(GetProcessHeap(),0,children->items,n*sizeof(item)) :
                                   HeapAlloc(GetProcessHeap(),0,n*sizeof(item));
        if (!list) {
            shell_item_task_free(item);
            return E_OUTOFMEMORY;
        }
        children->capacity=n;
        children->items=list;
    }
    children->items[children->count++]=item;
    return S_OK;
}
static HRESULT shell_children_scan(struct shell_children *children,LPCWSTR path,SHCONTF flags)
{
    WCHAR pattern[MAX_PATH];
    UINT n=shell_path_length(path);
    if (n<3 || n+3>MAX_PATH) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    for (UINT i=0;i<n;++i) pattern[i]=path[i];
    if (pattern[n-1]!=L'\\') pattern[n++]=L'\\';
    pattern[n++]=L'*';
    pattern[n]=0;
    WIN32_FIND_DATAW entry;
    HANDLE scan=FindFirstFileW(pattern,&entry);
    if (scan==INVALID_HANDLE_VALUE) {
        DWORD error=GetLastError();
        if (error==ERROR_FILE_NOT_FOUND || error==ERROR_NO_MORE_FILES) return S_OK;
        return HRESULT_FROM_WIN32(error);
    }
    HRESULT status=S_OK;
    do {
        DWORD attr=entry.dwFileAttributes;
        BOOL folder=!!(attr&FILE_ATTRIBUTE_DIRECTORY);
        if (!(flags&(folder ? SHCONTF_FOLDERS : SHCONTF_NONFOLDERS))) continue;
        if ((attr&FILE_ATTRIBUTE_HIDDEN) && (!(flags&SHCONTF_INCLUDEHIDDEN) ||
            ((attr&FILE_ATTRIBUTE_SYSTEM) && !(flags&SHCONTF_INCLUDESUPERHIDDEN)))) continue;
        LPCWSTR name=entry.cFileName;
        LPCWSTR end=name+shell_path_length(name);
        if (!shell_valid_component(name,end) || shell_exec_device(name,end)) continue;
        /* The enumerator returns a single child, relative to this folder. */
        WIN32_FILE_ATTRIBUTE_DATA info={attr,entry.ftCreationTime,entry.ftLastAccessTime,
                                       entry.ftLastWriteTime,entry.nFileSizeHigh,entry.nFileSizeLow};
        PITEMID_CHILD child=(PITEMID_CHILD)shell_item_encode(name,0,folder,FALSE,&info);
        status=shell_children_append(children,child);
        if (FAILED(status)) break;
    } while (FindNextFileW(scan,&entry));
    DWORD error=GetLastError();
    FindClose(scan);
    if (SUCCEEDED(status) && error!=ERROR_NO_MORE_FILES) return HRESULT_FROM_WIN32(error);
    return status;
}

enum shell_enumeration_root { SHELL_DESKTOP, SHELL_COMPUTER, SHELL_DIRECTORY };
static HRESULT shell_enumerate(enum shell_enumeration_root root,LPCWSTR path,SHCONTF flags,IEnumIDList **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct shell_children *children=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*children));
    if (!children) return E_OUTOFMEMORY;
    children->refs=1;
    HRESULT status=S_OK;
    if ((flags&SHCONTF_FOLDERS) && root==SHELL_DESKTOP)
        status=shell_children_append(children,(PITEMID_CHILD)shell_computer_pidl());
    if ((flags&SHCONTF_FOLDERS) && root==SHELL_COMPUTER) {
        DWORD mask=GetLogicalDrives();
        WCHAR drive[]=L"A:\\";
        for (UINT i=0;i<26 && SUCCEEDED(status);++i) if (mask&(1u<<i)) {
            drive[0]=L'A'+i;
            status=shell_children_append(children,(PITEMID_CHILD)shell_item_path_pidl(drive,TRUE));
        }
    }
    if (SUCCEEDED(status) && path && (flags&(SHCONTF_FOLDERS|SHCONTF_NONFOLDERS))) {
        status=shell_children_scan(children,path,flags);
        /* The virtual desktop still exists without a physical Desktop. */
        if (root==SHELL_DESKTOP && status==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) status=S_OK;
    }
    if (SUCCEEDED(status)) status=shell_cursor_create(children,0,out);
    shell_children_release(children);
    return status;
}

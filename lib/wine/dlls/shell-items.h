/* A filesystem-only portion of Wine shell32/pidl.c and shellitem.c. The
 * browser filesystem supplies type/existence; there is no desktop
 * namespace, property system or native Explorer behind these COM items. */
__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(LPCWCH,SIZE_T,LPCWCH,SIZE_T,BOOLEAN);

static const GUID shell_iunknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID shell_ipersist = {0x0000010c,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID shell_ipersistidlist = {0x1079acfc,0x29bd,0x11d3,{0x8e,0x0d,0x00,0xc0,0x4f,0x68,0x37,0xd5}};
static const GUID shell_ishellitem = {0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const GUID shell_item_class = {0x9ac9fbe1,0xe0a2,0x4ad6,{0xb4,0xee,0xe2,0x12,0x01,0x3e,0xa9,0x17}};

/* Wine pidl.c asks the filesystem Shell folder for its parsing name.
 * Decode Execute's supported filesystem SHITEMID layout directly instead:
 * the file may have been removed since the caller acquired the PIDL. A
 * desktop PIDL is the one special case with a known-folder filesystem path. */
static HRESULT shell_resolve_pidl_path(PCIDLIST_ABSOLUTE pidl, WCHAR path[MAX_PATH])
{
    if (!pidl || !pidl_word((const BYTE *)pidl)) {
        PWSTR desktop=NULL;
        HRESULT result=SHGetKnownFolderPath(&FOLDERID_Desktop,0,NULL,&desktop);
        if (FAILED(result)) return result;
        BOOL valid=shell_exec_path(desktop,path,FALSE);
        shell_item_task_free(desktop);
        if (!valid) return E_INVALIDARG;
    } else {
        WCHAR decoded[MAX_PATH];
        if (!shell_pidl_path(pidl,decoded,NULL) || !shell_exec_path(decoded,path,FALSE))
            return E_INVALIDARG;
    }
    return S_OK;
}

/* Shell32 #853 (SHGetPathFromIDListAlloc) takes an absolute PIDL, a COM
 * task-allocated UTF-16 output and GPFIDL flags. Like Wine's caller-buffer
 * variant, it resolves the parsing name without requiring a stale path to
 * exist. Only the normal guest filesystem namespace is implemented. */
HRESULT WINAPI SHGetPathFromIDListAlloc(PCIDLIST_ABSOLUTE pidl, PWSTR *output, GPFIDL_FLAGS flags)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (flags!=GPFIDL_DEFAULT) return E_NOTIMPL;
    WCHAR path[MAX_PATH];
    HRESULT result=shell_resolve_pidl_path(pidl,path);
    if (FAILED(result)) return result;
    UINT length=shell_path_length(path);
    PWSTR copy=shell_item_task_alloc((length+1)*sizeof(WCHAR));
    if (!copy) return E_OUTOFMEMORY;
    for (UINT i=0;i<=length;++i) copy[i]=path[i];
    *output=copy;
    return S_OK;
}

BOOL WINAPI SHGetPathFromIDListEx(PCIDLIST_ABSOLUTE pidl, LPWSTR output, DWORD capacity, GPFIDL_FLAGS flags)
{
    if (!output || !capacity) return FALSE;
    output[0]=0;
    if (!pidl || (flags!=GPFIDL_DEFAULT && flags!=SFGAO_FILESYSTEM)) return FALSE;

    WCHAR path[MAX_PATH];
    if (FAILED(shell_resolve_pidl_path(pidl,path))) return FALSE;
    UINT length=shell_path_length(path);
    if (length>=capacity) return FALSE;
    for (UINT i=0;i<=length;++i) output[i]=path[i];
    return TRUE;
}

BOOL WINAPI SHGetPathFromIDListW(PCIDLIST_ABSOLUTE pidl, LPWSTR output)
{
    return SHGetPathFromIDListEx(pidl,output,MAX_PATH,GPFIDL_DEFAULT);
}

BOOL WINAPI SHGetPathFromIDListA(PCIDLIST_ABSOLUTE pidl, LPSTR output)
{
    if (!output) return FALSE;
    output[0]=0;
    WCHAR path[MAX_PATH];
    if (!SHGetPathFromIDListW(pidl,path)) return FALSE;
    if (WideCharToMultiByte(CP_ACP,0,path,-1,output,MAX_PATH,NULL,NULL)) return TRUE;
    output[0]=0;
    return FALSE;
}

static HRESULT shell_item_stat(LPCWSTR path, BOOL *folder)
{
    HRESULT status = (HRESULT)GuiRequest(NULL,GUI_SHELL_STAT,1,(unsigned *)path);
    if (FAILED(status)) return status;
    if (status != S_OK && status != S_FALSE) return E_FAIL;
    *folder = status == S_OK; /* Internal classifier: 0 directory, 1 file. */
    return S_OK;
}

static HRESULT shell_item_resolve_info(LPCWSTR input, WCHAR path[MAX_PATH], BOOL *folder,
                                       WIN32_FILE_ATTRIBUTE_DATA *info)
{
    if (!input || !*input) return E_INVALIDARG;
    if (!shell_exec_path(input,path,FALSE)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    UINT length = shell_path_length(path);
    if (length > 3 && path[length-1] == L'\\') path[--length] = 0;
    if (path[0]>=L'a' && path[0]<=L'z') path[0] -= L'a'-L'A';
    if (!info) return shell_item_stat(path,folder);
    /* Fixed-width pointers for both guest ABIs. Return the same scoped
     * stat as shell_item_stat, including its metadata for the new PIDL. */
    ULONGLONG query[]={(ULONG_PTR)path,(ULONG_PTR)info};
    HRESULT result=(HRESULT)GuiRequest(NULL,GUI_SHELL_STAT,7,(unsigned *)query);
    if (FAILED(result)) return result;
    *folder=!!(info->dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
    return S_OK;
}

static HRESULT shell_item_resolve_path(LPCWSTR input, WCHAR path[MAX_PATH], BOOL *folder)
{
    return shell_item_resolve_info(input,path,folder,NULL);
}

/* Resolve a known parent plus a relative filesystem name without a shell
 * namespace, current-directory lookup or path traversal. The caller still
 * verifies the resulting entry through the guest filesystem, if needed. */
static BOOL shell_item_join_path(LPCWSTR root,LPCWSTR suffix,WCHAR path[MAX_PATH])
{
    if (!suffix || !*suffix || *suffix==L'\\' || *suffix==L'/') return FALSE;
    UINT length=shell_path_length(root);
    if (length<3 || length>=MAX_PATH-1) return FALSE;
    WCHAR full[MAX_PATH];
    for (UINT i=0;i<length;++i) full[i]=root[i];
    if (full[length-1]!=L'\\') full[length++]=L'\\';
    while (length<MAX_PATH && *suffix) full[length++]=*suffix++;
    if (length>=MAX_PATH) return FALSE;
    full[length]=0;
    return shell_exec_path(full,path,FALSE);
}

static SFGAOF shell_item_attributes(BOOL folder)
{
    return SFGAO_FILESYSTEM | (folder ? (SFGAO_FOLDER | SFGAO_FILESYSANCESTOR) : 0);
}

static void shell_item_write_word(BYTE *data, WORD value)
{
    data[0] = value & 255;
    data[1] = value >> 8;
}

static void shell_item_store_time(BYTE *data,const FILETIME *time)
{
    FILETIME local;
    WORD date,clock;
    if (!(time->dwLowDateTime|time->dwHighDateTime) ||
        !FileTimeToLocalFileTime(time,&local) || !FileTimeToDosDateTime(&local,&date,&clock)) return;
    shell_item_write_word(data,date);
    shell_item_write_word(data+2,clock);
}

/* FileStruct only has a DWORD size and a DOS modification timestamp.
 * Preserve the other bits after FileStructW's NUL-terminated name so
 * cloning the ID also preserves the original Win32 find data. */
struct shell_item_extra { DWORD size_high; FILETIME written; };

/* Wine's FileStruct/Unicode extension layout. Reserve identical space in
 * every component so a parent PIDL has the same size on its own and as a
 * prefix. Only the final component carries the scan or stat result. */
static PIDLIST_RELATIVE shell_item_encode(LPCWSTR components, WCHAR letter, BOOL folder, BOOL from_desktop,
                                         const WIN32_FILE_ATTRIBUTE_DATA *info)
{
    const SIZE_T prefix=from_desktop ? sizeof(shell_computer_item) : 0;
    SIZE_T total = prefix + (letter ? 25 : 0) + sizeof(WORD);
    for (LPCWSTR start=components, end; *start; start=*end ? end+1 : end) {
        end=start;
        while (*end && *end!=L'\\') ++end;
        int chars=end-start;
        int ansi=WideCharToMultiByte(CP_ACP,0,start,chars,NULL,0,NULL,NULL);
        if (!ansi) return NULL;
        UINT ext = 14 + ((ansi+2) & ~1);
        total += ext+20+2*(chars+1)+sizeof(struct shell_item_extra)+sizeof(WORD);
    }
    BYTE *result=shell_item_task_alloc(total);
    if (!result) return NULL;
    for (SIZE_T i=0;i<total;++i) result[i]=0;
    for (SIZE_T i=0;i<prefix;++i) result[i]=shell_computer_item[i];
    BYTE *item=result+prefix;
    if (letter) {
        item[0]=25;
        item[2]=0x23; /* PT_DRIVE */
        item[3]=(BYTE)letter;
        item[4]=':';
        item[5]='\\';
        item+=25;
    }
    for (LPCWSTR start=components, end; *start; start=*end ? end+1 : end) {
        end=start;
        while (*end && *end!=L'\\') ++end;
        int chars=end-start;
        int ansi=WideCharToMultiByte(CP_ACP,0,start,chars,NULL,0,NULL,NULL);
        UINT ext=14+((ansi+2)&~1);
        UINT size=ext+20+2*(chars+1)+sizeof(struct shell_item_extra)+sizeof(WORD);
        if (!ansi || WideCharToMultiByte(CP_ACP,0,start,chars,(char *)item+14,ansi,NULL,NULL)!=ansi) {
            shell_item_task_free(result);
            return NULL;
        }
        BOOL is_dir=*end || folder;
        if (!*end && info) {
            shell_item_write_word(item+4,LOWORD(info->nFileSizeLow));
            shell_item_write_word(item+6,HIWORD(info->nFileSizeLow));
            shell_item_write_word(item+12,(WORD)info->dwFileAttributes);
            shell_item_store_time(item+8,&info->ftLastWriteTime);
            shell_item_store_time(item+ext+8,&info->ftCreationTime);
            shell_item_store_time(item+ext+12,&info->ftLastAccessTime);
            struct shell_item_extra extra={info->nFileSizeHigh,info->ftLastWriteTime};
            BYTE *tail=item+size-sizeof(WORD)-sizeof(extra);
            for (UINT i=0;i<sizeof(extra);++i) tail[i]=((const BYTE *)&extra)[i];
        } else if (is_dir) shell_item_write_word(item+12,FILE_ATTRIBUTE_DIRECTORY);
        shell_item_write_word(item,size);
        item[2]=is_dir ? 0x31 : 0x32;
        shell_item_write_word(item+ext,size-ext);
        for (int i=0;i<chars;++i) shell_item_write_word(item+ext+20+2*i,start[i]);
        shell_item_write_word(item+size-sizeof(WORD),ext);
        item+=size;
    }
    return (PIDLIST_RELATIVE)result;
}

static PIDLIST_ABSOLUTE shell_item_path_pidl_ex(LPCWSTR path, BOOL folder, BOOL from_desktop)
{
    return (PIDLIST_ABSOLUTE)shell_item_encode(path+3,path[0],folder,from_desktop,NULL);
}

static PIDLIST_ABSOLUTE shell_item_path_pidl(LPCWSTR path,BOOL folder)
{
    return shell_item_path_pidl_ex(path,folder,FALSE);
}

/* Wine's ordinal #162 uses the Unicode contract on NT and creates an
 * absolute, simple PIDL without requiring the target to exist. Intermediate
 * elements and explicitly named directories retain filesystem folder type. */
PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR name)
{
    WCHAR path[MAX_PATH];
    if (!shell_exec_path(name,path,FALSE)) return NULL;
    if (path[0]>=L'a' && path[0]<=L'z') path[0]-=L'a'-L'A';
    UINT length=shell_path_length(path);
    BOOL folder=path[length-1]==L'\\';
    if (folder && length>3) path[length-1]=0;
    if (!folder) {
        BOOL known_directory;
        if (SUCCEEDED(shell_item_stat(path,&known_directory))) folder=known_directory;
    }
    return shell_item_path_pidl(path,folder);
}

static HRESULT shell_parse_path(LPCWSTR name,IBindCtx *context,PIDLIST_ABSOLUTE *pidl,
                                SFGAOF requested,SFGAOF *attributes,BOOL from_desktop)
{
    if (attributes) *attributes=0;
    if (!pidl) return E_INVALIDARG;
    *pidl=NULL;
    if (context) return E_NOTIMPL;
    BOOL folder;
    WCHAR path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA info;
    HRESULT status=shell_item_resolve_info(name,path,&folder,&info);
    if (FAILED(status)) return status;
    *pidl=(PIDLIST_ABSOLUTE)shell_item_encode(path+3,path[0],folder,from_desktop,&info);
    if (!*pidl) return E_OUTOFMEMORY;
    if (attributes) *attributes=shell_item_attributes(folder)&requested;
    return S_OK;
}

HRESULT WINAPI SHParseDisplayName(LPCWSTR name,IBindCtx *context,PIDLIST_ABSOLUTE *pidl,
                                  SFGAOF requested,SFGAOF *attributes)
{
    return shell_parse_path(name,context,pidl,requested,attributes,FALSE);
}

/* Wine's Shell32 #28 feeds the path and in/out attribute mask to the
 * desktop parser, whose absolute drive paths start at My Computer.
 * Share the scoped physical resolver and allocator, keeping that
 * ancestry and snapshotting the shared DWORD before output. */
HRESULT WINAPI SHILCreateFromPath(LPCWSTR path,PIDLIST_ABSOLUTE *pidl,DWORD *attributes)
{
    SFGAOF requested=attributes ? *attributes : 0;
    return shell_parse_path(path,NULL,pidl,requested,attributes,TRUE);
}

struct shell_item {
    IShellItem item;
    IPersistIDList persist;
    LONG ref;
    BOOL folder;
    BOOL has_absolute_id;
    WCHAR path[MAX_PATH];
    BYTE absolute_id[]; /* Optional immutable PIDL in the object's own heap block. */
};

static struct shell_item *shell_item_from_item(IShellItem *item)
{
    return CONTAINING_RECORD(item,struct shell_item,item);
}

static struct shell_item *shell_item_from_persist(IPersistIDList *persist)
{
    return CONTAINING_RECORD(persist,struct shell_item,persist);
}

static ULONG WINAPI shell_item_addref(IShellItem *item)
{
    return InterlockedIncrement(&shell_item_from_item(item)->ref);
}

static ULONG WINAPI shell_item_release(IShellItem *item)
{
    struct shell_item *object=shell_item_from_item(item);
    LONG refs=InterlockedDecrement(&object->ref);
    if (!refs) HeapFree(GetProcessHeap(),0,object);
    return refs;
}

static BOOL shell_item_persist_iid(REFIID id)
{
    return shell_is_equal_id(id,&shell_ipersistidlist) || shell_is_equal_id(id,&shell_ipersist);
}

static BOOL shell_item_supports_iid(REFIID id)
{
    return id && (shell_is_equal_id(id,&shell_iunknown) || shell_is_equal_id(id,&shell_ishellitem) ||
                  shell_item_persist_iid(id));
}

static HRESULT WINAPI shell_item_query(IShellItem *item, REFIID id, void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!id) return E_INVALIDARG;
    struct shell_item *object=shell_item_from_item(item);
    if (shell_is_equal_id(id,&shell_iunknown) || shell_is_equal_id(id,&shell_ishellitem)) *output=item;
    else if (shell_item_persist_iid(id))
        *output=&object->persist;
    else return E_NOINTERFACE;
    shell_item_addref(item);
    return S_OK;
}

static HRESULT WINAPI shell_item_handler(IShellItem *item, IBindCtx *ctx, REFGUID handler,
                                           REFIID id, void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    return MK_E_NOOBJECT;
}

static HRESULT shell_item_make(LPCWSTR path, BOOL folder, REFIID id, void **output);

static HRESULT WINAPI shell_item_parent(IShellItem *item, IShellItem **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    LPCWSTR path=shell_item_from_item(item)->path;
    UINT len=shell_path_length(path);
    if (len==3) return MK_E_NOOBJECT; /* Drive root has no filesystem parent. */
    while (path[len-1]!=L'\\') --len;
    if (len>3) --len;
    WCHAR parent[MAX_PATH];
    for (UINT i=0;i<len;++i) parent[i]=path[i];
    parent[len]=0;
    BOOL folder;
    HRESULT status=shell_item_stat(parent,&folder);
    if (FAILED(status)) return status;
    if (!folder) return HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    return shell_item_make(parent,TRUE,&shell_ishellitem,(void **)output);
}

/* Shared normal-display spelling for the physical path model. This
 * intentionally does not infer localized names or registry class policy. */
static LPCWSTR shell_item_leaf_name(LPCWSTR path)
{
    LPCWSTR name=path;
    if (shell_path_length(path)>3)
        for (LPCWSTR p=path; *p; ++p) if (*p==L'\\') name=p+1;
    return name;
}

static HRESULT WINAPI shell_item_display(IShellItem *item, SIGDN display, PWSTR *output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    LPCWSTR name=shell_item_from_item(item)->path;
    UINT len=shell_path_length(name);
    switch (display) {
        case SIGDN_NORMALDISPLAY:
        case SIGDN_PARENTRELATIVEPARSING:
        case SIGDN_PARENTRELATIVEEDITING:
        case SIGDN_PARENTRELATIVEFORADDRESSBAR:
        case SIGDN_PARENTRELATIVE:
        case SIGDN_PARENTRELATIVEFORUI:
            name=shell_item_leaf_name(name);
            len=shell_path_length(name);
            break;
        case SIGDN_FILESYSPATH:
        case SIGDN_DESKTOPABSOLUTEPARSING:
        case SIGDN_DESKTOPABSOLUTEEDITING:
            break;
        default: return E_NOTIMPL;
    }
    WCHAR *copy=shell_item_task_alloc((len+1)*sizeof(WCHAR));
    if (!copy) return E_OUTOFMEMORY;
    for (UINT i=0;i<=len;++i) copy[i]=name[i];
    *output=copy;
    return S_OK;
}

static HRESULT WINAPI shell_item_get_attributes(IShellItem *item, SFGAOF mask, SFGAOF *output)
{
    if (!output) return E_POINTER;
    *output=shell_item_attributes(shell_item_from_item(item)->folder)&mask;
    return *output==mask ? S_OK : S_FALSE;
}

static HRESULT WINAPI shell_item_compare(IShellItem *item, IShellItem *other, SICHINTF hint, int *order)
{
    if (!order) return E_POINTER;
    *order=0;
    if (!other) return E_INVALIDARG;
    if (hint & ~(SICHINT_CANONICAL|SICHINT_TEST_FILESYSPATH_IF_NOT_EQUAL)) return E_NOTIMPL;
    LPWSTR path=NULL;
    HRESULT status=IShellItem_GetDisplayName(other,SIGDN_FILESYSPATH,&path);
    if (FAILED(status)) return status;
    if (!path) return E_FAIL;
    LPCWSTR own=shell_item_from_item(item)->path;
    LONG compare=RtlCompareUnicodeStrings(own,shell_path_length(own),path,shell_path_length(path),TRUE);
    shell_item_task_free(path);
    *order=(compare>0)-(compare<0);
    return *order ? S_FALSE : S_OK;
}

static HRESULT WINAPI shell_persist_query(IPersistIDList *item, REFIID id, void **output)
{
    return shell_item_query(&shell_item_from_persist(item)->item,id,output);
}
static ULONG WINAPI shell_persist_addref(IPersistIDList *item)
{
    return shell_item_addref(&shell_item_from_persist(item)->item);
}
static ULONG WINAPI shell_persist_release(IPersistIDList *item)
{
    return shell_item_release(&shell_item_from_persist(item)->item);
}
static HRESULT WINAPI shell_persist_class(IPersistIDList *item, CLSID *output)
{
    if (!output) return E_POINTER;
    *output=shell_item_class;
    return S_OK;
}
static HRESULT WINAPI shell_persist_set(IPersistIDList *item, PCIDLIST_ABSOLUTE pidl)
{
    return E_NOTIMPL; /* This filesystem view is immutable. */
}
static HRESULT WINAPI shell_persist_get(IPersistIDList *item, PIDLIST_ABSOLUTE *output)
{
    if (!output) return E_POINTER;
    struct shell_item *object=shell_item_from_persist(item);
    *output=object->has_absolute_id ?
        (PIDLIST_ABSOLUTE)ILClone((PCUIDLIST_RELATIVE)object->absolute_id) :
        shell_item_path_pidl(object->path,object->folder);
    return *output ? S_OK : E_OUTOFMEMORY;
}

static IShellItemVtbl shell_item_vtable = {
    shell_item_query,shell_item_addref,shell_item_release,shell_item_handler,shell_item_parent,
    shell_item_display,shell_item_get_attributes,shell_item_compare
};
static IPersistIDListVtbl shell_persist_vtable = {
    shell_persist_query,shell_persist_addref,shell_persist_release,
    shell_persist_class,shell_persist_set,shell_persist_get
};

static HRESULT shell_item_make_with_absolute_id(LPCWSTR path,BOOL folder,PCIDLIST_ABSOLUTE absolute,
                                                 REFIID id,void **output)
{
    UINT size=absolute ? ILGetSize((PCUIDLIST_RELATIVE)absolute) : 0;
    if (absolute && !size) return E_INVALIDARG;
    if ((SIZE_T)size>(SIZE_T)-1-sizeof(struct shell_item)) return E_OUTOFMEMORY;
    struct shell_item *object=HeapAlloc(GetProcessHeap(),0,sizeof(*object)+size);
    if (!object) return E_OUTOFMEMORY;
    object->item.lpVtbl=&shell_item_vtable;
    object->persist.lpVtbl=&shell_persist_vtable;
    object->ref=1;
    object->folder=folder;
    object->has_absolute_id=absolute!=NULL;
    for (UINT i=0;i<size;++i) object->absolute_id[i]=((const BYTE *)absolute)[i];
    UINT len=shell_path_length(path);
    for (UINT i=0;i<=len;++i) object->path[i]=path[i];

    HRESULT result=shell_item_query(&object->item,id,output);
    shell_item_release(&object->item);
    return result;
}

static HRESULT shell_item_make(LPCWSTR path,BOOL folder,REFIID id,void **output)
{
    return shell_item_make_with_absolute_id(path,folder,NULL,id,output);
}

HRESULT WINAPI SHCreateItemFromIDList(PCIDLIST_ABSOLUTE pidl, REFIID id, void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!pidl || !id) return E_INVALIDARG;
    WCHAR path[MAX_PATH];
    BOOL folder;
    if (!shell_pidl_path(pidl,path,NULL) || !shell_absolute_path(path)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    HRESULT status=shell_item_stat(path,&folder);
    if (FAILED(status)) return status;
    return shell_item_make(path,folder,id,output);
}

HRESULT WINAPI SHCreateItemFromParsingName(PCWSTR path, IBindCtx *context, REFIID id, void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!id) return E_INVALIDARG;
    if (context) return E_NOTIMPL;
    BOOL folder;
    WCHAR name[MAX_PATH];
    HRESULT status=shell_item_resolve_path(path,name,&folder);
    if (FAILED(status)) return status;
    return shell_item_make(name,folder,id,output);
}

/* Filesystem-only form of Wine's known-folder/relative-item composition.
 * The flags are resolved by the existing guest-known-folder authority;
 * no namespace shell or native host COM is involved. */
HRESULT WINAPI SHCreateItemInKnownFolder(REFKNOWNFOLDERID folder_id, DWORD flags,
                                        PCWSTR filename, REFIID id, void **output)
{
    if (!output) return E_INVALIDARG;
    *output=NULL;
    if (!folder_id || !id || (filename && !*filename)) return E_INVALIDARG;

    PWSTR root=NULL;
    HRESULT status=SHGetKnownFolderPath(folder_id,flags,NULL,&root);
    if (FAILED(status)) return status;

    WCHAR path[MAX_PATH];
    BOOL valid=filename ? shell_item_join_path(root,filename,path) : shell_exec_path(root,path,FALSE);
    shell_item_task_free(root);
    if (!valid) return E_INVALIDARG;
    if (filename) return SHCreateItemFromParsingName(path,NULL,id,output);

    /* The known-folder path provider has verified a directory unless the
     * caller explicitly requested DONT_VERIFY. Do not stat it again. */
    if (path[0]>=L'a' && path[0]<=L'z') path[0]-=L'a'-L'A';
    return shell_item_make(path,TRUE,id,output);
}

/* The namespace identity is part of SHGetKnownFolderIDList's result:
 * a physical-path PIDL cannot stand in for a virtual known-folder alias. */
HRESULT WINAPI SHGetKnownFolderIDList(REFKNOWNFOLDERID folder_id, DWORD flags,
                                     HANDLE token, PIDLIST_ABSOLUTE *output)
{
    if (!output) return E_INVALIDARG;
    *output=NULL;
    if (!folder_id) return E_INVALIDARG;
    const DWORD path_flags=KF_FLAG_DONT_VERIFY|KF_FLAG_NO_ALIAS|KF_FLAG_DEFAULT_PATH|KF_FLAG_NOT_PARENT_RELATIVE;
    if (token || (flags&~path_flags)) return E_NOTIMPL;

    if (shell_is_equal_id(folder_id,&FOLDERID_Desktop)) {
        /* The observed default Desktop request gets the namespace root,
         * not the current user's physical Desktop directory. */
        if (flags) return E_NOTIMPL;
        WORD *desktop=shell_item_task_alloc(sizeof(*desktop));
        if (!desktop) return E_OUTOFMEMORY;
        *desktop=0;
        *output=(PIDLIST_ABSOLUTE)desktop;
        return S_OK;
    }

    static const GUID *const fixed[]={
        &FOLDERID_Windows,&FOLDERID_System,&FOLDERID_SystemX86,
        &FOLDERID_ProgramFiles,&FOLDERID_ProgramFilesX64,&FOLDERID_ProgramFilesX86,
    };
    BOOL supported=(flags&KF_FLAG_NO_ALIAS) &&
        (shell_is_equal_id(folder_id,&FOLDERID_ProgramData) || shell_is_equal_id(folder_id,&FOLDERID_Public));
    for (UINT i=0;!supported && i<ARRAYSIZE(fixed);++i)
        supported=shell_is_equal_id(folder_id,fixed[i]);
    if (!supported) {
        if (shell_is_equal_id(folder_id,&FOLDERID_UsersFiles) ||
            shell_is_equal_id(folder_id,&FOLDERID_PrintersFolder) ||
            shell_is_equal_id(folder_id,&FOLDERID_DocumentsLibrary))
            return E_NOTIMPL;
        for (UINT i=0;i<ARRAYSIZE(shell_known_folders);++i)
            if (shell_is_equal_id(folder_id,shell_known_folders[i].id)) return E_NOTIMPL;
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }

    PWSTR root=NULL;
    HRESULT status=SHGetKnownFolderPath(folder_id,flags,NULL,&root);
    if (FAILED(status)) return status;
    WCHAR path[MAX_PATH];
    BOOL valid=shell_exec_path(root,path,FALSE);
    shell_item_task_free(root);
    if (!valid) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    if (path[0]>=L'a' && path[0]<=L'z') path[0]-=L'a'-L'A';
    *output=shell_item_path_pidl_ex(path,TRUE,TRUE);
    return *output ? S_OK : E_OUTOFMEMORY;
}

/* Follow Wine shellpath.c's known-folder PIDL -> Shell item composition,
 * preserving the verified compact provider's exact filesystem ancestry.
 * Keep DONT_VERIFY as a lookup of configured identity, not existence. */
HRESULT WINAPI SHGetKnownFolderItem(REFKNOWNFOLDERID folder_id, KNOWN_FOLDER_FLAG flags,
                                     HANDLE token, REFIID id, void **output)
{
    if (!output) return E_INVALIDARG;
    *output=NULL;
    if (!folder_id || !id) return E_INVALIDARG;
    if (!shell_item_supports_iid(id)) return E_NOINTERFACE;

    PIDLIST_ABSOLUTE pidl=NULL;
    HRESULT status=SHGetKnownFolderIDList(folder_id,(DWORD)flags,token,&pidl);
    if (FAILED(status)) return status;
    WCHAR path[MAX_PATH];
    BOOL directory;
    if (!shell_pidl_path(pidl,path,&directory) || !shell_absolute_path(path) || !directory) {
        /* A virtual identity cannot be substituted with a physical folder.
         * The existing compact item provider is filesystem-only. */
        status=E_NOTIMPL;
    } else {
        status=shell_item_make_with_absolute_id(path,TRUE,pidl,id,output);
    }
    shell_item_task_free(pidl);
    return status;
}

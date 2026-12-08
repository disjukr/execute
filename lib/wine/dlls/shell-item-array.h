/* The real filesystem subset of Wine's IShellItemArray/IEnumShellItems.
 * CF_HDROP carries filenames. Wine shellitem.c also builds from the parent
 * and child PIDLs in the registered Shell IDList Array clipboard format. */
static const GUID shell_iitemarray = {0xb63ea76d,0x1f85,0x456f,{0xa1,0x9c,0x48,0x15,0x9e,0xfa,0x85,0x8b}};
static const GUID shell_ienumitems = {0x70629033,0xe363,0x4a28,{0xa5,0x67,0x0d,0xb7,0x80,0x06,0xe6,0xd7}};

struct shell_item_array {
    IShellItemArray iface;
    LONG ref;
    ULONG count;
    IShellItem *items[];
};

struct shell_item_enum {
    IEnumShellItems iface;
    LONG ref;
    ULONG cursor;
    struct shell_item_array *array;
};

static ULONG WINAPI shell_array_addref(IShellItemArray *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface,struct shell_item_array,iface)->ref);
}
static ULONG WINAPI shell_array_release(IShellItemArray *iface)
{
    struct shell_item_array *array=CONTAINING_RECORD(iface,struct shell_item_array,iface);
    LONG refs=InterlockedDecrement(&array->ref);
    if (!refs) {
        for (ULONG i=0;i<array->count;++i) IShellItem_Release(array->items[i]);
        HeapFree(GetProcessHeap(),0,array);
    }
    return refs;
}
static HRESULT WINAPI shell_array_query(IShellItemArray *iface,REFIID id,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!id) return E_INVALIDARG;
    if (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_iitemarray)) return E_NOINTERFACE;
    *output=iface;
    shell_array_addref(iface);
    return S_OK;
}

static ULONG WINAPI shell_enum_addref(IEnumShellItems *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface,struct shell_item_enum,iface)->ref);
}
static ULONG WINAPI shell_enum_release(IEnumShellItems *iface)
{
    struct shell_item_enum *enumerator=CONTAINING_RECORD(iface,struct shell_item_enum,iface);
    LONG refs=InterlockedDecrement(&enumerator->ref);
    if (!refs) {
        shell_array_release(&enumerator->array->iface);
        HeapFree(GetProcessHeap(),0,enumerator);
    }
    return refs;
}
static HRESULT WINAPI shell_enum_query(IEnumShellItems *iface,REFIID id,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!id) return E_INVALIDARG;
    if (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_ienumitems)) return E_NOINTERFACE;
    *output=iface;
    shell_enum_addref(iface);
    return S_OK;
}
static HRESULT WINAPI shell_enum_next(IEnumShellItems *iface,ULONG count,IShellItem **output,ULONG *fetched)
{
    if (fetched) *fetched=0;
    if ((count && !output) || (count>1 && !fetched)) return E_POINTER;
    struct shell_item_enum *enumerator=CONTAINING_RECORD(iface,struct shell_item_enum,iface);
    ULONG remaining=enumerator->array->count-enumerator->cursor;
    ULONG available=count<remaining ? count : remaining;
    for (ULONG i=0;i<available;++i) {
        output[i]=enumerator->array->items[enumerator->cursor++];
        IShellItem_AddRef(output[i]);
    }
    if (fetched) *fetched=available;
    return count==available ? S_OK : S_FALSE;
}
static HRESULT WINAPI shell_enum_skip(IEnumShellItems *iface,ULONG count)
{
    struct shell_item_enum *enumerator=CONTAINING_RECORD(iface,struct shell_item_enum,iface);
    ULONG remaining=enumerator->array->count-enumerator->cursor;
    ULONG skipped=count<remaining ? count : remaining;
    enumerator->cursor+=skipped;
    return count==skipped ? S_OK : S_FALSE;
}
static HRESULT WINAPI shell_enum_reset(IEnumShellItems *iface)
{
    CONTAINING_RECORD(iface,struct shell_item_enum,iface)->cursor=0;
    return S_OK;
}

static HRESULT shell_enum_create(struct shell_item_array *array,ULONG cursor,IEnumShellItems **output);
static HRESULT WINAPI shell_enum_clone(IEnumShellItems *iface,IEnumShellItems **output)
{
    struct shell_item_enum *enumerator=CONTAINING_RECORD(iface,struct shell_item_enum,iface);
    return shell_enum_create(enumerator->array,enumerator->cursor,output);
}
static IEnumShellItemsVtbl shell_enum_vtbl = {
    shell_enum_query,shell_enum_addref,shell_enum_release,shell_enum_next,
    shell_enum_skip,shell_enum_reset,shell_enum_clone
};
static HRESULT shell_enum_create(struct shell_item_array *array,ULONG cursor,IEnumShellItems **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    struct shell_item_enum *enumerator=HeapAlloc(GetProcessHeap(),0,sizeof(*enumerator));
    if (!enumerator) return E_OUTOFMEMORY;
    enumerator->iface.lpVtbl=&shell_enum_vtbl;
    enumerator->ref=1;
    enumerator->cursor=cursor;
    enumerator->array=array;
    shell_array_addref(&array->iface);
    *output=&enumerator->iface;
    return S_OK;
}

static HRESULT shell_array_unsupported(void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI shell_array_handler(IShellItemArray *iface,IBindCtx *ctx,REFGUID handler,REFIID id,void **output)
{
    return shell_array_unsupported(output);
}
static HRESULT WINAPI shell_array_store(IShellItemArray *iface,GETPROPERTYSTOREFLAGS flags,REFIID id,void **output)
{
    return shell_array_unsupported(output);
}
static HRESULT WINAPI shell_array_descriptions(IShellItemArray *iface,REFPROPERTYKEY key,REFIID id,void **output)
{
    return shell_array_unsupported(output);
}
static HRESULT WINAPI shell_array_attributes(IShellItemArray *iface,SIATTRIBFLAGS flags,SFGAOF mask,SFGAOF *output)
{
    if (!output) return E_POINTER;
    *output=0;
    if (flags!=SIATTRIBFLAGS_AND && flags!=SIATTRIBFLAGS_OR) return E_NOTIMPL;
    struct shell_item_array *array=CONTAINING_RECORD(iface,struct shell_item_array,iface);
    SFGAOF result=flags==SIATTRIBFLAGS_AND ? mask : 0;
    for (ULONG i=0;i<array->count;++i) {
        SFGAOF item;
        HRESULT status=IShellItem_GetAttributes(array->items[i],mask,&item);
        if (FAILED(status)) return status;
        if (flags==SIATTRIBFLAGS_AND) result&=item;
        else result|=item;
    }
    *output=result;
    return result==mask ? S_OK : S_FALSE;
}
static HRESULT WINAPI shell_array_count(IShellItemArray *iface,DWORD *output)
{
    if (!output) return E_POINTER;
    *output=CONTAINING_RECORD(iface,struct shell_item_array,iface)->count;
    return S_OK;
}
static HRESULT WINAPI shell_array_item(IShellItemArray *iface,DWORD index,IShellItem **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    struct shell_item_array *array=CONTAINING_RECORD(iface,struct shell_item_array,iface);
    if (index>=array->count) return E_FAIL;
    *output=array->items[index];
    IShellItem_AddRef(*output);
    return S_OK;
}
static HRESULT WINAPI shell_array_enum(IShellItemArray *iface,IEnumShellItems **output)
{
    return shell_enum_create(CONTAINING_RECORD(iface,struct shell_item_array,iface),0,output);
}
static IShellItemArrayVtbl shell_array_vtbl = {
    shell_array_query,shell_array_addref,shell_array_release,shell_array_handler,
    shell_array_store,shell_array_descriptions,shell_array_attributes,
    shell_array_count,shell_array_item,shell_array_enum
};

static struct shell_item_array *shell_array_allocate(SIZE_T count)
{
    if (count>((SIZE_T)-1-sizeof(struct shell_item_array))/sizeof(IShellItem *)) return NULL;
    struct shell_item_array *array=HeapAlloc(GetProcessHeap(),0,sizeof(*array)+count*sizeof(array->items[0]));
    if (!array) return NULL;
    array->iface.lpVtbl=&shell_array_vtbl;
    array->ref=1;
    array->count=0;
    return array;
}

/* Wine's one-item constructor retains the supplied COM object itself;
 * no PIDL translation, property lookup, or namespace binding is involved. */
HRESULT WINAPI SHCreateShellItemArrayFromShellItem(IShellItem *item,REFIID id,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!item || !id) return E_INVALIDARG;

    struct shell_item_array *array=shell_array_allocate(1);
    if (!array) return E_OUTOFMEMORY;
    IShellItem_AddRef(item);
    array->items[0]=item;
    array->count=1;
    HRESULT status=shell_array_query(&array->iface,id,output);
    shell_array_release(&array->iface);
    return status;
}

HRESULT WINAPI SHCreateShellItemArrayFromIDLists(UINT count,PCIDLIST_ABSOLUTE_ARRAY pidls,
                                                IShellItemArray **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!count || !pidls) return E_INVALIDARG;
    struct shell_item_array *array=shell_array_allocate(count);
    if (!array) return E_OUTOFMEMORY;
    /* Follow Wine shellitem.c's per-entry construction. Build real objects
     * rather than borrowing the PIDLs or resolving against the host shell. */
    for (;array->count<count;++array->count) {
        HRESULT status=SHCreateItemFromIDList(pidls[array->count],&shell_ishellitem,
                                             (void **)&array->items[array->count]);
        if (FAILED(status)) {
            shell_array_release(&array->iface);
            return status;
        }
    }
    *output=&array->iface; /* transfer the creator's reference */
    return S_OK;
}

/* Pinned Wine builds this form from a parent PIDL plus relative children,
 * or obtains the parent from the IShellFolder's IPersistFolder2. Only the
 * guest filesystem namespace is available. */
HRESULT WINAPI SHCreateShellItemArray(PCIDLIST_ABSOLUTE parent,IShellFolder *folder,UINT count,
                                      PCUITEMID_CHILD_ARRAY children,IShellItemArray **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!parent && !folder) return E_POINTER;
    if (!children) return E_INVALIDARG;
    if (!count) return E_FAIL;

    PIDLIST_ABSOLUTE owned_parent=NULL;
    struct shell_item_array *array=NULL;
    HRESULT status=S_OK;
    if (!parent) {
        IPersistFolder2 *persist=NULL;
        if (FAILED(IShellFolder_QueryInterface(folder,&shell_ipersistfolder2,(void **)&persist))) return E_NOINTERFACE;
        status=IPersistFolder2_GetCurFolder(persist,&owned_parent);
        IPersistFolder2_Release(persist);
        if (FAILED(status) || !owned_parent) {
            status=E_NOINTERFACE;
            goto done;
        }
        parent=owned_parent;
    }

    WCHAR path[MAX_PATH];
    enum pidl_identity kind=shell_pidl_identity((const BYTE *)parent,path);
    if (kind==PIDL_DRIVE_PATH) {
        BOOL directory;
        status=shell_item_stat(path,&directory);
        if (FAILED(status)) goto done;
        if (!directory) {status=HRESULT_FROM_WIN32(ERROR_DIRECTORY);goto done;}
    } else if (kind!=PIDL_DESKTOP) {
        status=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        goto done;
    }

    array=shell_array_allocate(count);
    if (!array) {status=E_OUTOFMEMORY;goto done;}
    for (;array->count<count;++array->count) {
        PCUITEMID_CHILD child=children[array->count];
        if (!child) {status=E_INVALIDARG;goto done;}
        enum pidl_identity child_kind=shell_pidl_identity((const BYTE *)child,path);
        if (child_kind!=(kind==PIDL_DESKTOP ? PIDL_DRIVE_PATH : PIDL_RELATIVE_PATH)) {
            status=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
            goto done;
        }
        PIDLIST_ABSOLUTE combined=NULL;
        PCIDLIST_ABSOLUTE target=(PCIDLIST_ABSOLUTE)child;
        if (kind!=PIDL_DESKTOP) {
            combined=ILCombine(parent,(PCUIDLIST_RELATIVE)child);
            if (!combined) {status=E_OUTOFMEMORY;goto done;}
            target=combined;
        }
        status=SHCreateItemFromIDList(target,&shell_ishellitem,(void **)&array->items[array->count]);
        ILFree((PIDLIST_RELATIVE)combined);
        if (FAILED(status)) goto done;
    }
    *output=&array->iface;
    array=NULL; /* caller receives initial reference */
done:
    if (array) shell_array_release(&array->iface);
    ILFree((PIDLIST_RELATIVE)owned_parent);
    return status;
}

static void shell_drop_release_medium(STGMEDIUM *medium)
{
    /* pUnkForRelease owns the union, including its HGLOBAL. An unwrapped
     * HGLOBAL instead belongs to this caller per STGMEDIUM's contract. */
    if (medium->pUnkForRelease) IUnknown_Release(medium->pUnkForRelease);
    else if (medium->tymed==TYMED_HGLOBAL) GlobalFree(medium->hGlobal);
    else if (medium->tymed==TYMED_ISTREAM && medium->pstm) IStream_Release(medium->pstm);
    else if (medium->tymed==TYMED_ISTORAGE && medium->pstg) IStorage_Release(medium->pstg);
}

typedef WCHAR shell_item_array_path[MAX_PATH];

static HRESULT shell_array_from_paths(shell_item_array_path *paths, ULONG count, REFIID id, void **output)
{
    struct shell_item_array *array=shell_array_allocate(count);
    if (!array) return E_OUTOFMEMORY;
    HRESULT result=S_OK;
    for (;array->count<count;++array->count) {
        result=SHCreateItemFromParsingName(paths[array->count],NULL,&shell_ishellitem,
                                          (void **)&array->items[array->count]);
        if (FAILED(result)) break;
    }
    if (SUCCEEDED(result)) result=shell_array_query(&array->iface,id,output);
    shell_array_release(&array->iface);
    return result;
}

static HRESULT shell_paths_from_drop(HGLOBAL block, shell_item_array_path **output, ULONG *length_out)
{
    struct shell_drop_view view;
    shell_item_array_path *paths=NULL;
    ULONG count=0;
    HRESULT result=DV_E_FORMATETC;
    if (!shell_drop_open(block,&view)) return result;

    /* Collect and validate the full filename list before calling the
     * workspace filesystem. The provider can free STGMEDIUM immediately
     * after this copy, and no stat callback runs with its memory locked. */
    struct shell_drop_view scan=view;
    int next;
    const BYTE *name;
    SIZE_T length;
    while ((next=shell_drop_next(&scan,&name,&length))>0) {
        if (count==ULONG_MAX) goto unlock;
        ++count;
    }
    if (next<0 || !count) goto unlock;
    paths=HeapAlloc(GetProcessHeap(),0,count*sizeof(*paths));
    if (!paths) { result=E_OUTOFMEMORY; goto unlock; }

    for (ULONG i=0;i<count;++i) {
        if (shell_drop_next(&view,&name,&length)!=1) goto unlock;
        if (view.width==1) {
            int converted=length<=INT_MAX ?
                MultiByteToWideChar(CP_ACP,0,(LPCSTR)name,length,paths[i],MAX_PATH-1) : 0;
            if (!converted) { result=HRESULT_FROM_WIN32(ERROR_INVALID_NAME); goto unlock; }
            length=converted;
        } else {
            if (length>=MAX_PATH) { result=HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE); goto unlock; }
            for (UINT j=0;j<length;++j) paths[i][j]=pidl_word(name+2*j);
        }
        paths[i][length]=0;
    }
    if (shell_drop_next(&view,&name,&length)==0) result=S_OK;
unlock:
    GlobalUnlock(view.block);
    if (SUCCEEDED(result)) {
        *output=paths;
        *length_out=count;
    } else if (paths) HeapFree(GetProcessHeap(),0,paths);
    return result;
}

struct shell_cida_ref { DWORD offset; };

static DWORD shell_cida_dword(const BYTE *p)
{
    return pidl_word(p) | (DWORD)pidl_word(p+2)<<16;
}

/* CIDA offsets need not be in physical order. Sort a separate copy so every
 * PIDL is checked against the next span without changing array enumeration. */
static void shell_cida_sift(struct shell_cida_ref *refs, SIZE_T count, SIZE_T i)
{
    while (i<count/2) {
        SIZE_T next=i*2+1;
        if (next+1<count && refs[next+1].offset>refs[next].offset) ++next;
        if (refs[i].offset>=refs[next].offset) break;
        struct shell_cida_ref value=refs[i];
        refs[i]=refs[next];
        refs[next]=value;
        i=next;
    }
}

static BOOL shell_cida_pidl_bounded(const BYTE *item, SIZE_T remaining)
{
    if (remaining>65536) remaining=65536;
    while (remaining>=sizeof(WORD)) {
        WORD length=pidl_word(item);
        if (!length) return TRUE;
        if (length<3 || length>remaining-sizeof(WORD)) return FALSE;
        item+=length;
        remaining-=length;
    }
    return FALSE;
}

static BOOL shell_cida_relative(const BYTE *item, LPCWSTR parent, WCHAR path[MAX_PATH])
{
    UINT length=shell_path_length(parent);
    for (UINT i=0;i<=length;++i) path[i]=parent[i];
    WORD count=pidl_word(item);
    if (!count) return FALSE;
    do {
        if (path[length-1]!=L'\\') {
            if (length>=MAX_PATH-1) return FALSE;
            path[length++]=L'\\';
        }
        if (!shell_pidl_component(item,path,&length)) return FALSE;
        BOOL folder=item[2]!=0x32;
        item+=count; /* Each item and terminator are already bounded. */
        if ((count=pidl_word(item)) && !folder) return FALSE;
    } while (count);
    return TRUE;
}

static HRESULT shell_paths_from_cida(HGLOBAL block, shell_item_array_path **output, ULONG *length_out,
                                     WCHAR parent[MAX_PATH])
{
    SIZE_T size=GlobalSize(block);
    if (size<sizeof(DWORD)*3+sizeof(WORD)*2) return DV_E_FORMATETC;
    const BYTE *source=GlobalLock(block);
    if (!source) return DV_E_FORMATETC;
    BYTE *data=HeapAlloc(GetProcessHeap(),0,size);
    if (data) for (SIZE_T i=0;i<size;++i) data[i]=source[i];
    GlobalUnlock(block);
    if (!data) return E_OUTOFMEMORY;

    HRESULT result=DV_E_FORMATETC;
    struct shell_cida_ref *refs=NULL;
    shell_item_array_path *paths=NULL;
    DWORD count=shell_cida_dword(data);
    SIZE_T total=(SIZE_T)count+1;
    if (!count || total>(size-sizeof(DWORD))/(sizeof(WORD)+sizeof(DWORD))) goto done;
    SIZE_T header=(total+1)*sizeof(DWORD);
    refs=HeapAlloc(GetProcessHeap(),0,total*sizeof(*refs));
    if (!refs) { result=E_OUTOFMEMORY; goto done; }
    for (SIZE_T i=0;i<total;++i) {
        DWORD offset=shell_cida_dword(data+(i+1)*sizeof(DWORD));
        if (offset<header || offset>size-sizeof(WORD)) goto done;
        refs[i].offset=offset;
    }
    for (SIZE_T i=total/2;i;--i) shell_cida_sift(refs,total,i-1);
    for (SIZE_T i=total-1;i;--i) {
        struct shell_cida_ref value=refs[i];
        refs[i]=refs[0];
        refs[0]=value;
        shell_cida_sift(refs,i,0);
    }
    for (SIZE_T i=0;i<total;++i) {
        SIZE_T end=i+1<total ? refs[i+1].offset : size;
        if (!shell_cida_pidl_bounded(data+refs[i].offset,end-refs[i].offset)) goto done;
    }

    const BYTE *directory=data+shell_cida_dword(data+sizeof(DWORD));
    const BOOL desktop=!pidl_word(directory);
    if (!desktop) {
        BOOL is_directory;
        if (!shell_pidl_path((PCIDLIST_ABSOLUTE)directory,parent,&is_directory) || !is_directory) {
            result=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
            goto done;
        }
        WCHAR verified[MAX_PATH];
        if (!shell_exec_path(parent,verified,FALSE)) {
            result=HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
            goto done;
        }
    }
    paths=HeapAlloc(GetProcessHeap(),0,count*sizeof(*paths));
    if (!paths) { result=E_OUTOFMEMORY; goto done; }
    for (ULONG i=0;i<count;++i) {
        const BYTE *child=data+shell_cida_dword(data+((SIZE_T)i+2)*sizeof(DWORD));
        BOOL valid=desktop ? shell_pidl_path((PCIDLIST_ABSOLUTE)child,paths[i],NULL) :
                             shell_cida_relative(child,parent,paths[i]);
        if (!valid) {
            result=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
            goto done;
        }
    }
    *output=paths;
    *length_out=count;
    result=S_OK;
done:
    HeapFree(GetProcessHeap(),0,data);
    if (refs) HeapFree(GetProcessHeap(),0,refs);
    if (FAILED(result) && paths) HeapFree(GetProcessHeap(),0,paths);
    return result;
}

UINT RegisterUserAtom(LPCWSTR name);

HRESULT WINAPI SHCreateShellItemArrayFromDataObject(IDataObject *object,REFIID id,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!object || !id) return E_INVALIDARG;
    if (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_iitemarray))
        return E_NOINTERFACE;

    FORMATETC format={CF_HDROP,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium={0};
    BOOL cida=FALSE;
    HRESULT result=IDataObject_GetData(object,&format,&medium);
    if (result==DV_E_FORMATETC || result==DV_E_CLIPFORMAT) {
        /* Keep HDROP first, including for data objects whose consumers
         * explicitly queried it. Only negotiate on format unavailability;
         * never mask a denied or corrupt transfer using another format. */
        UINT atom=RegisterUserAtom(L"Shell IDList Array");
        if (!atom) return result;
        format=(FORMATETC){(CLIPFORMAT)atom,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
        medium=(STGMEDIUM){0};
        cida=TRUE;
        result=IDataObject_GetData(object,&format,&medium);
    }
    if (FAILED(result)) return result;

    shell_item_array_path *paths=NULL;
    ULONG count=0;
    WCHAR parent[MAX_PATH];
    parent[0]=0;
    result=DV_E_TYMED;
    if (medium.tymed==TYMED_HGLOBAL && medium.hGlobal) {
        result=cida ? shell_paths_from_cida(medium.hGlobal,&paths,&count,parent) :
                      shell_paths_from_drop(medium.hGlobal,&paths,&count);
    }
    shell_drop_release_medium(&medium);
    /* Host adapters are never called with STGMEDIUM locked or owned. */
    if (SUCCEEDED(result) && *parent) {
        BOOL folder;
        result=shell_item_stat(parent,&folder);
        if (SUCCEEDED(result) && !folder) result=HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    }
    if (SUCCEEDED(result)) result=shell_array_from_paths(paths,count,id,output);
    if (paths) HeapFree(GetProcessHeap(),0,paths);
    return result;
}

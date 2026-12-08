/* The real filesystem subset of Wine's IShellItemArray/IEnumShellItems.
 * CF_HDROP is a registered-by-contract clipboard format (value 15), so
 * it does not require the separate named clipboard/CIDA implementation. */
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

static void shell_drop_release_medium(STGMEDIUM *medium)
{
    /* pUnkForRelease owns the union, including its HGLOBAL. An unwrapped
     * HGLOBAL instead belongs to this caller per STGMEDIUM's contract. */
    if (medium->pUnkForRelease) IUnknown_Release(medium->pUnkForRelease);
    else if (medium->tymed==TYMED_HGLOBAL) GlobalFree(medium->hGlobal);
    else if (medium->tymed==TYMED_ISTREAM && medium->pstm) IStream_Release(medium->pstm);
    else if (medium->tymed==TYMED_ISTORAGE && medium->pstg) IStorage_Release(medium->pstg);
}

HRESULT WINAPI SHCreateShellItemArrayFromDataObject(IDataObject *object,REFIID id,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!object || !id) return E_INVALIDARG;
    if (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_iitemarray))
        return E_NOINTERFACE;

    FORMATETC format={CF_HDROP,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium={0};
    HRESULT result=IDataObject_GetData(object,&format,&medium);
    if (FAILED(result)) return result;

    struct shell_drop_view view;
    WCHAR (*paths)[MAX_PATH]=NULL;
    ULONG count=0;
    result=DV_E_TYMED;
    if (medium.tymed!=TYMED_HGLOBAL || !medium.hGlobal) goto release_medium;
    result=DV_E_FORMATETC;
    if (!shell_drop_open(medium.hGlobal,&view)) goto release_medium;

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
release_medium:
    shell_drop_release_medium(&medium);
    if (SUCCEEDED(result)) {
        struct shell_item_array *array=HeapAlloc(GetProcessHeap(),0,sizeof(*array)+count*sizeof(array->items[0]));
        if (!array) result=E_OUTOFMEMORY;
        else {
            array->iface.lpVtbl=&shell_array_vtbl;
            array->ref=1;
            array->count=0;
            for (;array->count<count;++array->count) {
                result=SHCreateItemFromParsingName(paths[array->count],NULL,&shell_ishellitem,
                                                  (void **)&array->items[array->count]);
                if (FAILED(result)) break;
            }
            if (SUCCEEDED(result)) result=shell_array_query(&array->iface,id,output);
            shell_array_release(&array->iface);
        }
    }
    if (paths) HeapFree(GetProcessHeap(),0,paths);
    return result;
}

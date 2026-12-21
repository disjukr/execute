/* Guest STA event subscriptions; their lifetime does not cross the picker gate. */
struct dialog_event {
    struct dialog_event *next;
    IFileDialogEvents *sink;
    DWORD cookie;
};
struct file_dialog {
    IFileDialog iface;
    LONG refs;
    DWORD mode, options, filter_count, filter_index;
    BOOL showing, notifying, close_requested, live;
    HRESULT close_status;
    DWORD next_cookie;
    struct dialog_event *events;
    struct selected_array *result, *selection;
    WCHAR current_folder[MAX_PATH];
    COMDLG_FILTERSPEC *filters;
    WCHAR folder[MAX_PATH], start_folder[MAX_PATH], filename[MAX_PATH], extension[MAX_PATH];
    WCHAR title[EXECUTE_FILE_PICKER_MAX_TEXT], ok[EXECUTE_FILE_PICKER_MAX_TEXT],
          filename_label[EXECUTE_FILE_PICKER_MAX_TEXT];
};
static struct file_dialog *as_dialog(IFileDialog *iface)
{
    return CONTAINING_RECORD(iface,struct file_dialog,iface);
}
static struct file_dialog *as_open(IFileOpenDialog *iface) { return as_dialog((IFileDialog *)iface); }
static struct file_dialog *as_save(IFileSaveDialog *iface) { return as_dialog((IFileDialog *)iface); }

static void release_filters(COMDLG_FILTERSPEC *filters,DWORD count)
{
    if (!filters) return;
    for (DWORD i=0;i<count;++i) {
        if (filters[i].pszName) HeapFree(GetProcessHeap(),0,(void *)filters[i].pszName);
        if (filters[i].pszSpec) HeapFree(GetProcessHeap(),0,(void *)filters[i].pszSpec);
    }
    HeapFree(GetProcessHeap(),0,filters);
}
static ULONG WINAPI dlg_add(IFileDialog *iface) { return InterlockedIncrement(&as_dialog(iface)->refs); }
static ULONG WINAPI dlg_drop(IFileDialog *iface)
{
    struct file_dialog *d=as_dialog(iface);
    ULONG refs=InterlockedDecrement(&d->refs);
    if (!refs) {
        if (d->result) IShellItemArray_Release(&d->result->iface);
        if (d->selection) IShellItemArray_Release(&d->selection->iface);
        while (d->events) {
            struct dialog_event *event=d->events;
            d->events=event->next;
            IFileDialogEvents_Release(event->sink);
            HeapFree(GetProcessHeap(),0,event);
        }
        release_filters(d->filters,d->filter_count);
        HeapFree(GetProcessHeap(),0,d);
    }
    return refs;
}
static HRESULT WINAPI dlg_query(IFileDialog *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct file_dialog *d=as_dialog(iface);
    if (!same_guid(id,&d_iunknown) && !same_guid(id,&d_modal) && !same_guid(id,&d_dialog) &&
        !same_guid(id,d->mode==EXECUTE_PICK_OPEN ? &d_open : &d_save)) return E_NOINTERFACE;
    *out=iface; dlg_add(iface); return S_OK;
}
static LPCWSTR optional_text(LPCWSTR value) { return *value ? value : NULL; }
static HRESULT set_text(struct file_dialog *d,LPCWSTR value,LPWSTR field,UINT capacity)
{
    if (d->showing) return E_UNEXPECTED;
    if (!value) return E_INVALIDARG;
    UINT n=0;
    while (n<capacity && value[n]) ++n;
    if (n==capacity) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    return copy_string(value,field,capacity);
}
static HRESULT filter_copy(LPCWSTR text,LPCWSTR *output)
{
    UINT n=0;
    if (!text) return E_INVALIDARG;
    while (n<EXECUTE_FILE_PICKER_MAX_TEXT && text[n]) ++n;
    if (!n || n==EXECUTE_FILE_PICKER_MAX_TEXT) return E_INVALIDARG;
    LPWSTR copy=HeapAlloc(GetProcessHeap(),0,(n+1)*sizeof(WCHAR));
    if (!copy) return E_OUTOFMEMORY;
    copy_string(text,copy,n+1);
    *output=copy;
    return S_OK;
}
static HRESULT WINAPI dlg_filters(IFileDialog *iface,UINT count,const COMDLG_FILTERSPEC *filters)
{
    struct file_dialog *d=as_dialog(iface);
    if (d->showing || d->filter_count) return E_UNEXPECTED;
    if (count>EXECUTE_FILE_PICKER_MAX_FILTERS || (count && !filters)) return E_INVALIDARG;
    if (!count) return S_OK;
    COMDLG_FILTERSPEC *made=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*sizeof(*made));
    if (!made) return E_OUTOFMEMORY;
    for (UINT i=0;i<count;++i) {
        HRESULT status=filter_copy(filters[i].pszName,&made[i].pszName);
        if (SUCCEEDED(status)) status=filter_copy(filters[i].pszSpec,&made[i].pszSpec);
        if (FAILED(status)) {
            release_filters(made,count);
            return status;
        }
    }
    d->filters=made;
    d->filter_count=count;
    d->filter_index=1;
    return S_OK;
}
static HRESULT WINAPI dlg_set_index(IFileDialog *iface,UINT index)
{
    struct file_dialog *d=as_dialog(iface);
    if (d->showing) return E_UNEXPECTED;
    if (!d->filter_count) return E_FAIL;
    /* As in Wine's IFileDialog2_fnSetFileTypeIndex, clamp the caller's
     * requested index to the available one-based list. */
    d->filter_index=!index ? 1 : index>d->filter_count ? d->filter_count : index;
    return S_OK;
}
static HRESULT WINAPI dlg_get_index(IFileDialog *iface,UINT *index)
{
    if (!index) return E_INVALIDARG;
    *index=as_dialog(iface)->filter_index;
    return S_OK;
}
static HRESULT WINAPI dlg_advise(IFileDialog *iface,IFileDialogEvents *sink,DWORD *cookie)
{
    if (cookie) *cookie=0;
    if (!sink || !cookie) return E_INVALIDARG;
    struct file_dialog *d=as_dialog(iface);
    if (d->next_cookie==MAXDWORD) return E_OUTOFMEMORY;
    struct dialog_event *event=HeapAlloc(GetProcessHeap(),0,sizeof(*event));
    if (!event) return E_OUTOFMEMORY;
    event->next=NULL;
    event->cookie=++d->next_cookie;
    event->sink=sink;
    IFileDialogEvents_AddRef(sink);
    struct dialog_event **tail=&d->events;
    while (*tail) tail=&(*tail)->next;
    *tail=event;
    *cookie=event->cookie;
    return S_OK;
}
static HRESULT WINAPI dlg_unadvise(IFileDialog *iface,DWORD cookie)
{
    struct dialog_event **link=&as_dialog(iface)->events;
    while (*link && (*link)->cookie!=cookie) link=&(*link)->next;
    if (!*link) return E_INVALIDARG;
    struct dialog_event *event=*link;
    *link=event->next;
    IFileDialogEvents_Release(event->sink);
    HeapFree(GetProcessHeap(),0,event);
    return S_OK;
}

static HRESULT notify_dialog_events(struct file_dialog *d,DWORD kind,IShellItem *item,FDE_OVERWRITE_RESPONSE *choice)
{
    const DWORD last=d->next_cookie;
    DWORD sent=0;
    d->notifying=TRUE;
    HRESULT result=S_OK;
    while (!d->close_requested) {
        struct dialog_event *event=d->events;
        while (event && event->cookie<=sent) event=event->next;
        if (!event || event->cookie>last) break;
        /* Callback may unregister itself/others or register a new sink. */
        sent=event->cookie;
        IFileDialogEvents *sink=event->sink;
        IFileDialogEvents_AddRef(sink);
        HRESULT status=S_OK;
        switch (kind) {
            case EXECUTE_DIALOG_TYPE:
                IFileDialogEvents_OnTypeChange(sink,&d->iface);
                break;
            case EXECUTE_DIALOG_CHANGING:
                status=IFileDialogEvents_OnFolderChanging(sink,&d->iface,item);
                break;
            case EXECUTE_DIALOG_FOLDER:
                IFileDialogEvents_OnFolderChange(sink,&d->iface);
                break;
            case EXECUTE_DIALOG_SELECTION:
                IFileDialogEvents_OnSelectionChange(sink,&d->iface);
                break;
            case EXECUTE_DIALOG_OVERWRITE: {
                FDE_OVERWRITE_RESPONSE response=FDEOR_DEFAULT;
                status=IFileDialogEvents_OnOverwrite(sink,&d->iface,item,&response);
                if (status==S_OK && (response==FDEOR_ACCEPT || response==FDEOR_REFUSE)) *choice=response;
                break;
            }
            case EXECUTE_DIALOG_OK:
                status=IFileDialogEvents_OnFileOk(sink,&d->iface);
                break;
        }
        IFileDialogEvents_Release(sink);
        if (status!=S_OK && status!=E_NOTIMPL) { result=status; break; }
        if (choice && *choice==FDEOR_REFUSE) break;
    }
    d->notifying=FALSE;
    return result;
}

static HRESULT WINAPI dlg_set_options(IFileDialog *iface,FILEOPENDIALOGOPTIONS options)
{
    struct file_dialog *d=as_dialog(iface);
    if (d->showing) return E_UNEXPECTED;
    DWORD supported=FOS_STRICTFILETYPES|FOS_NOCHANGEDIR|FOS_FORCEFILESYSTEM|
                    FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT;
    supported|=d->mode==EXECUTE_PICK_OPEN ? FOS_FILEMUSTEXIST|FOS_PICKFOLDERS|FOS_ALLOWMULTISELECT :
               FOS_OVERWRITEPROMPT|FOS_NOREADONLYRETURN|FOS_NOTESTFILECREATE;
    if ((DWORD)options&~supported) return E_NOTIMPL;
    d->options=options;
    return S_OK;
}
static HRESULT WINAPI dlg_get_options(IFileDialog *iface,FILEOPENDIALOGOPTIONS *options)
{
    if (!options) return E_POINTER;
    *options=as_dialog(iface)->options;
    return S_OK;
}
static HRESULT set_selected_folder(IFileDialog *iface,IShellItem *item,LPWSTR field)
{
    if (as_dialog(iface)->showing) return E_UNEXPECTED;
    if (!item) { *field=0;return S_OK; }
    LPWSTR text=NULL;
    HRESULT status=IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&text);
    if (FAILED(status)) return status;
    WCHAR normalized[MAX_PATH];
    BOOL valid=canonical_path(text,normalized);
    free_com(text);
    if (!valid) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    status=stat_path(normalized);
    if (status!=S_OK) return FAILED(status) ? status : HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    return copy_string(normalized,field,MAX_PATH);
}
static HRESULT WINAPI dlg_default_folder(IFileDialog *iface,IShellItem *item)
{
    return set_selected_folder(iface,item,as_dialog(iface)->start_folder);
}
static HRESULT WINAPI dlg_set_folder(IFileDialog *iface,IShellItem *item)
{
    return set_selected_folder(iface,item,as_dialog(iface)->folder);
}
static HRESULT WINAPI dlg_get_folder(IFileDialog *iface,IShellItem **item)
{
    struct file_dialog *d=as_dialog(iface);
    if (d->showing && d->live) {
        if (!item) return E_POINTER;
        *item=NULL;
        if (!*d->current_folder) return E_FAIL;
        return make_item(d->current_folder,TRUE,item);
    }
    WCHAR parent[MAX_PATH];
    if (d->result && parent_path(as_item(d->result->items[0])->path,parent)) return make_item(parent,TRUE,item);
    return make_item(*d->folder ? d->folder : d->start_folder,TRUE,item);
}
static HRESULT WINAPI dlg_get_result(IFileDialog *iface,IShellItem **out)
{
    if (!out) return E_POINTER;
    struct selected_array *array=as_dialog(iface)->result;
    *out=array && array->count==1 ? array->items[0] : NULL;
    if (!*out) return E_UNEXPECTED;
    IShellItem_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI dlg_current(IFileDialog *iface,IShellItem **out)
{
    if (!out) return E_POINTER;
    struct file_dialog *d=as_dialog(iface);
    struct selected_array *a=d->selection ? d->selection : d->result;
    *out=a ? a->items[0] : NULL;
    if (!*out) return E_FAIL;
    IShellItem_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI dlg_set_filename(IFileDialog *iface,LPCWSTR text)
{
    struct file_dialog *d=as_dialog(iface);
    return set_text(d,text,d->filename,ARRAYSIZE(d->filename));
}
static HRESULT WINAPI dlg_get_filename(IFileDialog *iface,LPWSTR *out)
{
    struct file_dialog *d=as_dialog(iface);
    const struct selected_array *a=d->result ? d->result : d->selection;
    return result_string(a ? leaf_name(as_item(a->items[0])->path) : d->filename,out);
}
static HRESULT WINAPI dlg_title(IFileDialog *iface,LPCWSTR text)
{
    struct file_dialog *d=as_dialog(iface);return set_text(d,text,d->title,ARRAYSIZE(d->title));
}
static HRESULT WINAPI dlg_ok(IFileDialog *iface,LPCWSTR text)
{
    struct file_dialog *d=as_dialog(iface);return set_text(d,text,d->ok,ARRAYSIZE(d->ok));
}
static HRESULT WINAPI dlg_label(IFileDialog *iface,LPCWSTR text)
{
    struct file_dialog *d=as_dialog(iface);return set_text(d,text,d->filename_label,ARRAYSIZE(d->filename_label));
}
static HRESULT WINAPI dlg_add_place(IFileDialog *iface,IShellItem *item,FDAP where) { return E_NOTIMPL; }
static HRESULT WINAPI dlg_extension(IFileDialog *iface,LPCWSTR text)
{
    struct file_dialog *d=as_dialog(iface);
    if (!text) return E_INVALIDARG;
    for (LPCWSTR s=text;*s;++s)
        if (*s==L'\\' || *s==L'/' || *s==L':' || *s==L'*' || *s==L'?') return E_INVALIDARG;
    return set_text(d,text,d->extension,ARRAYSIZE(d->extension));
}
static HRESULT WINAPI dlg_close(IFileDialog *iface,HRESULT status)
{
    struct file_dialog *d=as_dialog(iface);
    if (!d->showing) return E_UNEXPECTED;
    if (!d->notifying) return E_NOTIMPL; /* Cannot abort a broker wait from here. */
    d->close_requested=TRUE;
    d->close_status=status;
    return S_OK;
}
static HRESULT WINAPI dlg_guid(IFileDialog *iface,REFGUID id) { return E_NOTIMPL; }
static HRESULT WINAPI dlg_clear(IFileDialog *iface) { return E_NOTIMPL; }
static HRESULT WINAPI dlg_filter_object(IFileDialog *iface,IShellItemFilter *filter) { return E_NOTIMPL; }

/* Match the filename against the explicitly selected filter when strict
 * file types are requested. Slashes were rejected by canonical_path. */
static BOOL filter_match(LPCWSTR name,LPCWSTR begin,LPCWSTR end)
{
    if (end-begin==3 && begin[0]==L'*' && begin[1]==L'.' && begin[2]==L'*') return TRUE;
    LPCWSTR star=NULL, retry=NULL;
    while (*name) {
        if (begin<end && *begin==L'*') { star=++begin;retry=name;continue; }
        if (begin<end && (*begin==L'?' || upper_ascii(*begin)==upper_ascii(*name))) {
            ++begin;++name;continue;
        }
        if (!star) return FALSE;
        begin=star;name=++retry;
    }
    while (begin<end && *begin==L'*') ++begin;
    return begin==end;
}
static BOOL filter_accepts(struct file_dialog *d,LPCWSTR path)
{
    if (!(d->options&FOS_STRICTFILETYPES) || !d->filter_index) return TRUE;
    LPCWSTR spec=d->filters[d->filter_index-1].pszSpec, end;
    do {
        end=spec;
        while (*end && *end!=L';') ++end;
        if (filter_match(leaf_name(path),spec,end)) return TRUE;
        spec=end+1;
    } while (*end);
    return FALSE;
}
static HRESULT check_selection(struct file_dialog *d,LPCWSTR path,DWORD flags,BOOL *folder)
{
    if (flags&~(EXECUTE_PICK_OVERWRITE_CONFIRMED|EXECUTE_PICK_WRITABLE)) return E_INVALIDARG;
    if (d->mode==EXECUTE_PICK_OPEN) {
        *folder=!!(d->options&FOS_PICKFOLDERS);
        HRESULT status=stat_path(path);
        if (FAILED(status)) return status;
        if (status!=(*folder ? S_OK : S_FALSE)) return HRESULT_FROM_WIN32(ERROR_DIRECTORY);
        return *folder || filter_accepts(d,path) ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    }
    *folder=FALSE;
    WCHAR parent[MAX_PATH];
    if (!parent_path(path,parent) || !filter_accepts(d,path)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    HRESULT status=stat_path(parent);
    if (status!=S_OK) return FAILED(status) ? status : HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    status=stat_path(path);
    if (status==S_OK) return HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    if (status!=S_FALSE && status!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        return FAILED(status) ? status : E_FAIL;
    if ((d->options&FOS_NOREADONLYRETURN) && !(flags&EXECUTE_PICK_WRITABLE))
        return E_ACCESSDENIED;
    if (status==S_FALSE && (d->options&FOS_OVERWRITEPROMPT) &&
        !(flags&EXECUTE_PICK_OVERWRITE_CONFIRMED))
        return HRESULT_FROM_WIN32(ERROR_FILE_EXISTS);
    return S_OK;
}
static void drop_result(struct file_dialog *d)
{
    if (d->result) IShellItemArray_Release(&d->result->iface);
    d->result=NULL;
}

/* The COM dialog exchanges complete, NUL-separated paths. Unlike the
 * legacy OPENFILENAME layout this also represents a drive root directly. */
static HRESULT dialog_items(struct file_dialog *d,LPCWSTR paths,DWORD chars,DWORD flags,
        BOOL final,struct selected_array **out)
{
    DWORD count=0;
    for (DWORD i=0;i<chars;i++) if (!paths[i]) count++;
    if (!count || paths[chars-1] || (count>1 && !(d->options&FOS_ALLOWMULTISELECT)))
        return E_INVALIDARG;
    struct selected_array *array=make_array(count);
    if (!array) return E_OUTOFMEMORY;
    HRESULT status=S_OK;
    for (DWORD i=0;i<count;i++) {
        WCHAR path[MAX_PATH];
        BOOL folder;
        if (!canonical_path(paths,path)) { status=HRESULT_FROM_WIN32(ERROR_INVALID_NAME);break; }
        if (final) {
            status=check_selection(d,path,flags,&folder);
            if (status!=S_OK) { if (SUCCEEDED(status)) status=E_FAIL;break; }
        } else {
            folder=stat_path(path)==S_OK;
        }
        status=make_item(path,folder,array->items+i);
        if (FAILED(status)) break;
        array->count++;
        paths+=wlength(paths)+1;
    }
    if (FAILED(status)) IShellItemArray_Release(&array->iface);
    else *out=array;
    return status;
}

static void set_current(struct file_dialog *d,struct selected_array *items)
{
    if (items) IShellItemArray_AddRef(&items->iface);
    if (d->selection) IShellItemArray_Release(&d->selection->iface);
    d->selection=items;
}

/* All event sinks run on the calling STA. Yield only data to the host.
 * Returning a decision from one event waits for the next on the same view. */
static HRESULT dialog_event(struct file_dialog *d,struct execute_dialog_exchange *packet)
{
    struct execute_file_picker_exchange *p=&packet->picker;
    const DWORD kind=packet->event;
    const DWORD chars=p->result_capacity;
    packet->action=EXECUTE_DIALOG_DEFAULT;
    if (kind==EXECUTE_DIALOG_TYPE) {
        d->filter_index=p->filter_index;
        return notify_dialog_events(d,kind,NULL,NULL);
    }
    if (kind==EXECUTE_DIALOG_SELECTION) {
        struct selected_array *selected=NULL;
        if (*p->result) {
            HRESULT hr=dialog_items(d,p->result,chars,0,FALSE,&selected);
            if (FAILED(hr)) return hr;
        }
        set_current(d,selected);
        if (selected) IShellItemArray_Release(&selected->iface);
        return notify_dialog_events(d,kind,NULL,NULL);
    }
    if (kind==EXECUTE_DIALOG_OK) {
        drop_result(d);
        HRESULT hr=dialog_items(d,p->result,chars,p->result_flags,TRUE,&d->result);
        if (FAILED(hr)) return hr;
        set_current(d,d->result);
        hr=notify_dialog_events(d,kind,NULL,NULL);
        if (hr!=S_OK) drop_result(d);
        packet->action=hr==S_OK ? EXECUTE_DIALOG_ACCEPT : EXECUTE_DIALOG_REFUSE;
        return S_OK;
    }
    WCHAR path[MAX_PATH];
    if (!canonical_path(p->result,path)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    if (kind==EXECUTE_DIALOG_FOLDER) {
        set_current(d,NULL);
        copy_string(path,d->current_folder,ARRAYSIZE(d->current_folder));
        if (d->options&FOS_PICKFOLDERS) {
            HRESULT hr=dialog_items(d,path,wlength(path)+1,0,FALSE,&d->selection);
            if (FAILED(hr)) return hr;
        }
        return notify_dialog_events(d,kind,NULL,NULL);
    }
    if (kind!=EXECUTE_DIALOG_CHANGING && kind!=EXECUTE_DIALOG_OVERWRITE) return E_INVALIDARG;
    IShellItem *item=NULL;
    HRESULT hr=make_item(path,kind==EXECUTE_DIALOG_CHANGING,&item);
    if (FAILED(hr)) return hr;
    FDE_OVERWRITE_RESPONSE choice=FDEOR_DEFAULT;
    hr=notify_dialog_events(d,kind,item,&choice);
    IShellItem_Release(item);
    if (hr!=S_OK || choice==FDEOR_REFUSE) packet->action=EXECUTE_DIALOG_REFUSE;
    else if (choice==FDEOR_ACCEPT) packet->action=EXECUTE_DIALOG_ACCEPT;
    return S_OK;
}

static HRESULT WINAPI dlg_show(IFileDialog *iface,HWND owner)
{
    struct file_dialog *d=as_dialog(iface);
    if (d->showing) return E_UNEXPECTED;
    drop_result(d);
    WCHAR first[MAX_PATH], retry_folder[MAX_PATH], retry_name[MAX_PATH];
    LPCWSTR start=optional_text(*d->folder ? d->folder : d->start_folder);
    LPCWSTR filename=optional_text(d->filename);
    dlg_add(iface); /* Keep the dialog alive through reentrant guest events. */
    d->showing=TRUE;
    d->close_requested=FALSE;
    d->live=d->events!=NULL;
    *d->current_folder=0;
    HRESULT status;
    const BOOL multi=!!(d->options&FOS_ALLOWMULTISELECT);
    const DWORD mode=(d->live || multi) ? EXECUTE_DIALOG_OPEN+d->mode : d->mode;
    DWORD action=d->live ? EXECUTE_DIALOG_SUBSCRIBE : EXECUTE_DIALOG_SHOW;
    struct execute_dialog_exchange packet;
    LPWSTR buffer=first;
    DWORD capacity=ARRAYSIZE(first);
    for (;;) {
        packet=(struct execute_dialog_exchange){.action=action,.picker={
            d->options,d->filter_count,d->filter_index,capacity,start,filename,
            optional_text(d->title),optional_text(d->extension),optional_text(d->ok),
            optional_text(d->filename_label),d->filters,buffer,0,
        }};
        struct execute_file_picker_exchange *p=&packet.picker;
        buffer[0]=0;
        status=(HRESULT)GuiRequest(owner,GUI_FILE_DIALOG_PICK,mode,(unsigned *)&packet);
        if (multi && status==HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) {
            if (p->result_capacity<=capacity) { status=E_INVALIDARG;break; }
            LPWSTR larger=HeapAlloc(GetProcessHeap(),0,(SIZE_T)p->result_capacity*sizeof(WCHAR));
            if (!larger) { status=E_OUTOFMEMORY;break; }
            if (buffer!=first) HeapFree(GetProcessHeap(),0,buffer);
            buffer=larger;
            capacity=p->result_capacity;
            action=EXECUTE_DIALOG_RESIZE;
            continue;
        }
        if (status!=S_OK) break;
        if (p->filter_index>d->filter_count || (d->filter_count && !p->filter_index)) {
            status=E_INVALIDARG;
            break;
        }
        if (!multi) p->result_capacity=wlength(buffer)+1;
        if (packet.event) {
            status=dialog_event(d,&packet);
            if (FAILED(status) || d->close_requested) break;
            action=packet.action;
            continue;
        }
        /* A live provider has already returned the decision from OnFileOk.
         * A one-shot provider may only return a candidate, so notify here. */
        if (d->result) break;
        if (p->filter_index!=d->filter_index) {
            d->filter_index=p->filter_index;
            notify_dialog_events(d,EXECUTE_DIALOG_TYPE,NULL,NULL);
            if (d->close_requested) break;
        }
        status=dialog_items(d,buffer,p->result_capacity,p->result_flags,TRUE,&d->result);
        if (FAILED(status)) break;
        status=notify_dialog_events(d,EXECUTE_DIALOG_OK,NULL,NULL);
        if (d->close_requested || status==S_OK) break;
        LPCWSTR path=as_item(d->result->items[0])->path;
        if (parent_path(path,retry_folder)) start=retry_folder;
        copy_string(leaf_name(path),retry_name,ARRAYSIZE(retry_name));
        filename=retry_name;
        drop_result(d);
        action=d->live ? EXECUTE_DIALOG_SUBSCRIBE : EXECUTE_DIALOG_SHOW;
    }
    if (d->live && (packet.event || status==E_OUTOFMEMORY)) {
        packet.action=EXECUTE_DIALOG_CLOSE;
        packet.picker.result_capacity=capacity;
        GuiRequest(owner,GUI_FILE_DIALOG_PICK,mode,(unsigned *)&packet);
    }
    if (d->close_requested) status=d->close_status;
    if (buffer!=first) HeapFree(GetProcessHeap(),0,buffer);
    if (status!=S_OK) drop_result(d);
    set_current(d,NULL);
    d->showing=FALSE;
    dlg_drop(iface);
    return status;
}

static HRESULT WINAPI open_results(IFileOpenDialog *iface,IShellItemArray **out)
{
    if (!out) return E_POINTER;
    struct selected_array *array=as_open(iface)->result;
    *out=array ? &array->iface : NULL;
    if (!array) return E_FAIL;
    IShellItemArray_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI open_selected(IFileOpenDialog *iface,IShellItemArray **out)
{
    if (!out) return E_POINTER;
    struct selected_array *array=as_open(iface)->selection;
    if (!array) return open_results(iface,out);
    *out=&array->iface;
    IShellItemArray_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI save_set_item(IFileSaveDialog *iface,IShellItem *item)
{
    if (!item) return E_POINTER;
    struct file_dialog *d=as_save(iface);
    if (d->showing) return E_UNEXPECTED;
    LPWSTR raw=NULL;
    HRESULT status=IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&raw);
    if (FAILED(status)) return status;
    WCHAR path[MAX_PATH], parent[MAX_PATH];
    BOOL valid=canonical_path(raw,path) && parent_path(path,parent);
    free_com(raw);
    if (!valid) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    status=stat_path(parent);
    if (status!=S_OK) return FAILED(status) ? status : HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    copy_string(parent,d->folder,MAX_PATH);
    return set_text(d,leaf_name(path),d->filename,ARRAYSIZE(d->filename));
}
static HRESULT WINAPI save_set_properties(IFileSaveDialog *iface,IPropertyStore *props) { return E_NOTIMPL; }
static HRESULT WINAPI save_collect(IFileSaveDialog *iface,IPropertyDescriptionList *list,BOOL append) { return E_NOTIMPL; }
static HRESULT WINAPI save_get_properties(IFileSaveDialog *iface,IPropertyStore **props) { return no_object((void **)props); }
static HRESULT WINAPI save_apply(IFileSaveDialog *iface,IShellItem *item,IPropertyStore *store,HWND owner,IFileOperationProgressSink *sink)
{ return E_NOTIMPL; }

#define FILE_DIALOG_COMMON { \
    dlg_query,dlg_add,dlg_drop,dlg_show,dlg_filters,dlg_set_index,dlg_get_index,dlg_advise,dlg_unadvise, \
    dlg_set_options,dlg_get_options,dlg_default_folder,dlg_set_folder,dlg_get_folder,dlg_current, \
    dlg_set_filename,dlg_get_filename,dlg_title,dlg_ok,dlg_label,dlg_get_result,dlg_add_place, \
    dlg_extension,dlg_close,dlg_guid,dlg_clear,dlg_filter_object \
}
struct open_vtable {
    IFileDialogVtbl common;
    HRESULT (WINAPI *results)(IFileOpenDialog *,IShellItemArray **);
    HRESULT (WINAPI *selected)(IFileOpenDialog *,IShellItemArray **);
};
struct save_vtable {
    IFileDialogVtbl common;
    HRESULT (WINAPI *set_item)(IFileSaveDialog *,IShellItem *);
    HRESULT (WINAPI *set_properties)(IFileSaveDialog *,IPropertyStore *);
    HRESULT (WINAPI *collect)(IFileSaveDialog *,IPropertyDescriptionList *,BOOL);
    HRESULT (WINAPI *get_properties)(IFileSaveDialog *,IPropertyStore **);
    HRESULT (WINAPI *apply)(IFileSaveDialog *,IShellItem *,IPropertyStore *,HWND,IFileOperationProgressSink *);
};
C_ASSERT(FIELD_OFFSET(IFileOpenDialogVtbl,GetResults)==sizeof(IFileDialogVtbl));
C_ASSERT(FIELD_OFFSET(IFileSaveDialogVtbl,SetSaveAsItem)==sizeof(IFileDialogVtbl));
C_ASSERT(sizeof(struct open_vtable)==sizeof(IFileOpenDialogVtbl));
C_ASSERT(sizeof(struct save_vtable)==sizeof(IFileSaveDialogVtbl));
static struct open_vtable open_vtable={FILE_DIALOG_COMMON,open_results,open_selected};
static struct save_vtable save_vtable={FILE_DIALOG_COMMON,save_set_item,save_set_properties,save_collect,save_get_properties,save_apply};
#undef FILE_DIALOG_COMMON

struct file_factory { IClassFactory iface; DWORD mode; };
static ULONG WINAPI file_factory_add(IClassFactory *iface) { return 2; }
static ULONG WINAPI file_factory_drop(IClassFactory *iface) { return 1; }
static HRESULT WINAPI file_factory_query(IClassFactory *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(id,&d_iunknown) && !same_guid(id,&d_factory)) return E_NOINTERFACE;
    *out=iface;
    IClassFactory_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI file_factory_create(IClassFactory *iface,IUnknown *outer,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    struct file_dialog *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->mode=CONTAINING_RECORD(iface,struct file_factory,iface)->mode;
    d->iface.lpVtbl=d->mode==EXECUTE_PICK_OPEN ? &open_vtable.common : &save_vtable.common;
    d->refs=1;
    d->options=FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR;
    d->options|=d->mode==EXECUTE_PICK_OPEN ? FOS_FILEMUSTEXIST : FOS_OVERWRITEPROMPT|FOS_NOREADONLYRETURN;
    HRESULT status=dlg_query(&d->iface,id,out);
    dlg_drop(&d->iface);
    return status;
}
static HRESULT WINAPI file_factory_lock(IClassFactory *iface,BOOL lock) { return S_OK; }
static IClassFactoryVtbl factory_vtable={file_factory_query,file_factory_add,file_factory_drop,file_factory_create,file_factory_lock};
static struct file_factory open_factory={{&factory_vtable},EXECUTE_PICK_OPEN};
static struct file_factory save_factory={{&factory_vtable},EXECUTE_PICK_SAVE};

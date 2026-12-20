/* OPENFILENAMEW adapter over the same guest picker and selection
 * validation as IFileDialog. */
#include <commdlg.h>
#include <cderr.h>

void WINAPI COMDLG32_SetCommDlgExtendedError(DWORD error);

static BOOL legacy_error(DWORD error)
{
    COMDLG32_SetCommDlgExtendedError(error);
    return FALSE;
}

static BOOL legacy_status(HRESULT hr)
{
    switch ((DWORD)hr) {
    case HRESULT_FROM_WIN32(ERROR_CANCELLED): return legacy_error(0);
    case E_OUTOFMEMORY: return legacy_error(CDERR_MEMALLOCFAILURE);
    case HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE):
    case HRESULT_FROM_WIN32(ERROR_INVALID_NAME):
    case HRESULT_FROM_WIN32(ERROR_DIRECTORY): return legacy_error(FNERR_INVALIDFILENAME);
    default: return legacy_error(CDERR_DIALOGFAILURE);
    }
}

static SIZE_T legacy_count(LPCWSTR text, SIZE_T capacity)
{
    SIZE_T n=0;
    while (n<capacity && text[n]) ++n;
    return n;
}

static HRESULT legacy_filters(IFileDialog *dialog,LPCWSTR list,DWORD index)
{
    if (!list || !*list) return S_OK;
    COMDLG_FILTERSPEC filters[EXECUTE_FILE_PICKER_MAX_FILTERS];
    UINT count=0;
    while (*list) {
        if (count==ARRAYSIZE(filters)) return E_INVALIDARG;
        SIZE_T name=legacy_count(list,EXECUTE_FILE_PICKER_MAX_TEXT);
        if (!name || name==EXECUTE_FILE_PICKER_MAX_TEXT) return E_INVALIDARG;
        filters[count].pszName=list;
        list+=name+1;
        SIZE_T pattern=legacy_count(list,EXECUTE_FILE_PICKER_MAX_TEXT);
        if (!pattern || pattern==EXECUTE_FILE_PICKER_MAX_TEXT) return E_INVALIDARG;
        filters[count++].pszSpec=list;
        list+=pattern+1;
    }
    if (index>count) return E_INVALIDARG;
    HRESULT hr=IFileDialog_SetFileTypes(dialog,count,filters);
    if (SUCCEEDED(hr) && index) hr=IFileDialog_SetFileTypeIndex(dialog,index);
    return hr;
}

static HRESULT legacy_folder(IFileDialog *dialog,LPCWSTR initial)
{
    if (!initial || !*initial) return S_OK;
    WCHAR path[MAX_PATH];
    if (!canonical_path(initial,path)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    IShellItem *folder;
    HRESULT hr=make_item(path,TRUE,&folder);
    if (FAILED(hr)) return hr;
    hr=IFileDialog_SetFolder(dialog,folder);
    IShellItem_Release(folder);
    return hr;
}

static HRESULT legacy_prepare(IFileDialog *dialog,const OPENFILENAMEW *ofn,BOOL saving)
{
    DWORD options=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST;
    if (ofn->Flags&OFN_NOCHANGEDIR) options|=FOS_NOCHANGEDIR;
    if (ofn->Flags&OFN_DONTADDTORECENT) options|=FOS_DONTADDTORECENT;
    if (!saving) options|=FOS_FILEMUSTEXIST;
    else {
        /* The scoped provider can validate write access without creating a
         * temporary file. Require its affirmative answer for ordinary Save. */
        if (ofn->Flags&OFN_NOTESTFILECREATE) options|=FOS_NOTESTFILECREATE;
        if (!(ofn->Flags&OFN_NOTESTFILECREATE) || (ofn->Flags&OFN_NOREADONLYRETURN))
            options|=FOS_NOREADONLYRETURN;
        if (ofn->Flags&OFN_OVERWRITEPROMPT) options|=FOS_OVERWRITEPROMPT;
    }
    HRESULT hr=IFileDialog_SetOptions(dialog,options);
    if (SUCCEEDED(hr)) hr=legacy_filters(dialog,ofn->lpstrFilter,ofn->nFilterIndex);
    if (SUCCEEDED(hr) && ofn->lpstrTitle && *ofn->lpstrTitle) hr=IFileDialog_SetTitle(dialog,ofn->lpstrTitle);
    if (FAILED(hr)) return hr;
    LPCWSTR initial=ofn->lpstrInitialDir, suggested=ofn->lpstrFile;
    WCHAR full[MAX_PATH], parent[MAX_PATH];
    if (*suggested && legacy_count(suggested,min(ofn->nMaxFile,MAX_PATH))==min(ofn->nMaxFile,MAX_PATH))
        return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    if (canonical_path(suggested,full)) {
        if (!parent_path(full,parent)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
        initial=parent;
        suggested=leaf_name(full);
    } else {
        for (LPCWSTR p=suggested;*p;++p)
            if (*p==L'\\' || *p==L'/' || *p==L':') return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    }
    hr=legacy_folder(dialog,initial);
    if (SUCCEEDED(hr) && *suggested) hr=IFileDialog_SetFileName(dialog,suggested);
    if (SUCCEEDED(hr) && saving && ofn->lpstrDefExt && *ofn->lpstrDefExt)
        hr=IFileDialog_SetDefaultExtension(dialog,ofn->lpstrDefExt);
    return hr;
}

static BOOL legacy_extension_matches(LPCWSTR a,LPCWSTR b)
{
    while (upper_ascii(*a)==upper_ascii(*b)) {
        if (!*a) return TRUE;
        ++a;++b;
    }
    return FALSE;
}

static void legacy_recent(LPCWSTR path)
{
    /* Same per-desktop MRU as SHAddToRecentDocs(SHARD_PATHW). */
    const WCHAR *entry[2]={path,NULL};
    GuiRequest(NULL,GUI_SHELL_RECENT,1,(unsigned *)entry);
}

static BOOL legacy_commit(OPENFILENAMEW *ofn,LPCWSTR path,UINT filter,BOOL saving)
{
    const SIZE_T size=wlength(path)+1,required=size+!!(ofn->Flags&OFN_ALLOWMULTISELECT);
    if (required>ofn->nMaxFile) {
        ofn->lpstrFile[0]=(WORD)required; /* UTF-16 count, including the terminator. */
        return legacy_error(FNERR_BUFFERTOOSMALL);
    }
    LPCWSTR leaf=leaf_name(path), ext=NULL;
    for (LPCWSTR p=leaf;*p;++p) if (*p==L'.' && p[1]) ext=p+1;
    DWORD flags=ofn->Flags&~(OFN_READONLY|OFN_EXTENSIONDIFFERENT);
    if (saving && ofn->lpstrDefExt && *ofn->lpstrDefExt && !legacy_extension_matches(ofn->lpstrDefExt,ext ? ext : L""))
        flags|=OFN_EXTENSIONDIFFERENT;
    for (SIZE_T i=0;i<size;++i) ofn->lpstrFile[i]=path[i];
    if (required>size) ofn->lpstrFile[size]=0;
    if (ofn->lpstrFileTitle && ofn->nMaxFileTitle) {
        SIZE_T take=legacy_count(leaf,ofn->nMaxFileTitle-1);
        for (SIZE_T i=0;i<take;++i) ofn->lpstrFileTitle[i]=leaf[i];
        ofn->lpstrFileTitle[take]=0;
    }
    ofn->nFileOffset=(WORD)(leaf-path);
    ofn->nFileExtension=ext ? (WORD)(ext-path) : 0;
    ofn->nFilterIndex=filter;
    ofn->Flags=flags;
    WCHAR parent[MAX_PATH];
    if (!(flags&OFN_NOCHANGEDIR) && parent_path(path,parent)) SetCurrentDirectoryW(parent);
    if (!(flags&OFN_DONTADDTORECENT)) legacy_recent(path);
    return TRUE;
}

static BOOL legacy_join(LPCWSTR dir,LPCWSTR name,WCHAR path[MAX_PATH])
{
    SIZE_T n=wlength(dir),length=wlength(name);
    if (n+(dir[n-1]!=L'\\')+length>=MAX_PATH || leaf_name(name)!=name) return FALSE;
    for (SIZE_T i=0;i<n;++i) path[i]=dir[i];
    if (path[n-1]!=L'\\') path[n++]=L'\\';
    for (SIZE_T i=0;i<=length;++i) path[n+i]=name[i];
    return canonical_path(path,path);
}

/* Wine filedlg.c appends a second NUL for one Explorer selection. For
 * several files, nFileOffset points past the folder's terminating NUL. */
static BOOL legacy_commit_list(OPENFILENAMEW *ofn,struct file_dialog *d,
                               const struct execute_file_picker_exchange *answer)
{
    LPCWSTR list=answer->result;
    const DWORD size=answer->result_capacity;
    WCHAR first[MAX_PATH],path[MAX_PATH];
    if (size<3 || size>ofn->nMaxFile || list[size-1] || list[size-2] ||
        !canonical_path(list,first) || answer->filter_index>d->filter_count ||
        (d->filter_count && !answer->filter_index)) return legacy_error(FNERR_INVALIDFILENAME);
    d->filter_index=answer->filter_index;
    const DWORD offset=wlength(first)+1;
    BOOL folder;
    if (offset==size-1) {
        HRESULT status=check_selection(d,first,answer->result_flags,&folder);
        if (status!=S_OK) return legacy_status(status);
        return legacy_commit(ofn,first,d->filter_index,FALSE);
    }
    if (stat_path(first)!=S_OK) return legacy_error(FNERR_INVALIDFILENAME);
    for (LPCWSTR entry=list+offset;entry<list+size-1;entry+=wlength(entry)+1) {
        if (!*entry || !legacy_join(first,entry,path)) return legacy_error(FNERR_INVALIDFILENAME);
        HRESULT status=check_selection(d,path,answer->result_flags,&folder);
        if (status!=S_OK) return legacy_status(status);
    }
    for (DWORD i=0;i<size;++i) ofn->lpstrFile[i]=list[i];
    ofn->nFileOffset=(WORD)offset;
    ofn->nFileExtension=0;
    ofn->nFilterIndex=d->filter_index;
    ofn->Flags&=~(OFN_READONLY|OFN_EXTENSIONDIFFERENT);
    if (!(ofn->Flags&OFN_NOCHANGEDIR)) SetCurrentDirectoryW(first);
    if (!(ofn->Flags&OFN_DONTADDTORECENT))
        for (LPCWSTR entry=list+offset;*entry;entry+=wlength(entry)+1)
            if (legacy_join(first,entry,path)) legacy_recent(path);
    return TRUE;
}

static BOOL legacy_open_list(OPENFILENAMEW *ofn,struct file_dialog *d)
{
    WCHAR *selected=HeapAlloc(GetProcessHeap(),0,(SIZE_T)ofn->nMaxFile*sizeof(WCHAR));
    if (!selected) return legacy_error(CDERR_MEMALLOCFAILURE);
    struct execute_file_picker_exchange exchange={
        d->options|FOS_ALLOWMULTISELECT,d->filter_count,d->filter_index,ofn->nMaxFile,
        optional_text(*d->folder ? d->folder : d->start_folder),optional_text(d->filename),
        optional_text(d->title),NULL,NULL,NULL,d->filters,selected,0,
    };
    HRESULT hr=(HRESULT)GuiRequest(ofn->hwndOwner,GUI_FILE_DIALOG_PICK,EXECUTE_PICK_OPEN,(unsigned *)&exchange);
    BOOL result;
    if (hr==HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) {
        ofn->lpstrFile[0]=(WORD)exchange.result_capacity;
        result=legacy_error(FNERR_BUFFERTOOSMALL);
    } else result=hr==S_OK ? legacy_commit_list(ofn,d,&exchange) : legacy_status(hr);
    HeapFree(GetProcessHeap(),0,selected);
    return result;
}

static BOOL legacy_show(OPENFILENAMEW *ofn,BOOL saving)
{
    if (!ofn || ofn->lStructSize!=sizeof(*ofn)) return legacy_error(CDERR_STRUCTSIZE);
    /* Multiple selection without OFN_EXPLORER uses a short-name format. */
    const DWORD common=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_HIDEREADONLY|OFN_PATHMUSTEXIST;
    const DWORD supported=common|(saving ? OFN_OVERWRITEPROMPT|OFN_NOREADONLYRETURN|OFN_NOTESTFILECREATE
                                        : OFN_FILEMUSTEXIST|OFN_ALLOWMULTISELECT);
    const DWORD required=OFN_HIDEREADONLY|(saving ? 0 : OFN_FILEMUSTEXIST)|
        (!saving && !(ofn->Flags&OFN_EXPLORER) ? OFN_NOCHANGEDIR|OFN_DONTADDTORECENT : 0);
    if (ofn->FlagsEx || ofn->lpstrCustomFilter || (ofn->Flags&~(supported|OFN_EXTENSIONDIFFERENT)) ||
        ((ofn->Flags&OFN_ALLOWMULTISELECT) && !(ofn->Flags&OFN_EXPLORER)) ||
        (ofn->Flags&required)!=required || (!saving && ofn->lpstrDefExt && *ofn->lpstrDefExt))
        return legacy_error(CDERR_DIALOGFAILURE);
    if (!ofn->lpstrFile || !ofn->nMaxFile) return legacy_error(FNERR_INVALIDFILENAME);

    COMDLG32_SetCommDlgExtendedError(0);
    IClassFactory *factory;
    HRESULT hr=ExecuteGetFileDialogClassObject(saving ? &d_clssave : &d_clsopen,&d_factory,(void **)&factory);
    if (FAILED(hr)) return legacy_status(hr);
    IFileDialog *dialog;
    hr=IClassFactory_CreateInstance(factory,NULL,&d_dialog,(void **)&dialog);
    IClassFactory_Release(factory);
    if (FAILED(hr)) return legacy_status(hr);

    WCHAR path[MAX_PATH];
    UINT filter=0;
    hr=legacy_prepare(dialog,ofn,saving);
    if (SUCCEEDED(hr) && (ofn->Flags&OFN_ALLOWMULTISELECT)) {
        BOOL result=legacy_open_list(ofn,as_dialog(dialog));
        IFileDialog_Release(dialog);
        return result;
    }
    if (SUCCEEDED(hr)) hr=IFileDialog_Show(dialog,ofn->hwndOwner);
    if (hr==S_OK) {
        IShellItem *item;
        hr=IFileDialog_GetResult(dialog,&item);
        if (SUCCEEDED(hr)) {
            LPWSTR text=NULL;
            hr=IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&text);
            if (SUCCEEDED(hr)) hr=copy_string(text,path,ARRAYSIZE(path));
            free_com(text);
            IShellItem_Release(item);
        }
        if (SUCCEEDED(hr)) hr=IFileDialog_GetFileTypeIndex(dialog,&filter);
    }
    IFileDialog_Release(dialog);
    return hr==S_OK ? legacy_commit(ofn,path,filter,saving) : legacy_status(hr);
}

BOOL WINAPI ExecuteLegacyGetOpenFileNameW(OPENFILENAMEW *ofn) { return legacy_show(ofn,FALSE); }
BOOL WINAPI ExecuteLegacyGetSaveFileNameW(OPENFILENAMEW *ofn) { return legacy_show(ofn,TRUE); }

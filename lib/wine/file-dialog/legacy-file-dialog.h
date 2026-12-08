/* Optional OPENFILENAMEW adapter over the same guest picker and selection
 * validation as IFileDialog. Only included by the isolated combined build. */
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
    DWORD options=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_DONTADDTORECENT;
    if (!saving) options|=FOS_FILEMUSTEXIST;
    else {
        options|=FOS_NOTESTFILECREATE;
        if (ofn->Flags&OFN_OVERWRITEPROMPT) options|=FOS_OVERWRITEPROMPT;
        if (ofn->Flags&OFN_NOREADONLYRETURN) options|=FOS_NOREADONLYRETURN;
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

static BOOL legacy_commit(OPENFILENAMEW *ofn,LPCWSTR path,UINT filter,BOOL saving)
{
    const SIZE_T required=wlength(path)+1;
    if (required>ofn->nMaxFile) {
        ofn->lpstrFile[0]=(WORD)required; /* UTF-16 count, including the terminator. */
        return legacy_error(FNERR_BUFFERTOOSMALL);
    }
    LPCWSTR leaf=leaf_name(path), ext=NULL;
    for (LPCWSTR p=leaf;*p;++p) if (*p==L'.' && p[1]) ext=p+1;
    DWORD flags=ofn->Flags&~(OFN_READONLY|OFN_EXTENSIONDIFFERENT);
    if (saving && ofn->lpstrDefExt && *ofn->lpstrDefExt && !legacy_extension_matches(ofn->lpstrDefExt,ext ? ext : L""))
        flags|=OFN_EXTENSIONDIFFERENT;
    for (SIZE_T i=0;i<required;++i) ofn->lpstrFile[i]=path[i];
    if (ofn->lpstrFileTitle && ofn->nMaxFileTitle) {
        SIZE_T take=legacy_count(leaf,ofn->nMaxFileTitle-1);
        for (SIZE_T i=0;i<take;++i) ofn->lpstrFileTitle[i]=leaf[i];
        ofn->lpstrFileTitle[take]=0;
    }
    ofn->nFileOffset=(WORD)(leaf-path);
    ofn->nFileExtension=ext ? (WORD)(ext-path) : 0;
    ofn->nFilterIndex=filter;
    ofn->Flags=flags;
    return TRUE;
}

static BOOL legacy_show(OPENFILENAMEW *ofn,BOOL saving)
{
    if (!ofn || ofn->lStructSize!=sizeof(*ofn)) return legacy_error(CDERR_STRUCTSIZE);
    /* No template, hook, custom filter, multi-select, speculative write,
     * native cwd/MRU or read-only-checkbox behavior is implemented. */
    const DWORD common=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_HIDEREADONLY|OFN_PATHMUSTEXIST;
    const DWORD supported=common|(saving ? OFN_OVERWRITEPROMPT|OFN_NOREADONLYRETURN|OFN_NOTESTFILECREATE
                                        : OFN_FILEMUSTEXIST);
    const DWORD required=OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_HIDEREADONLY|
                         (saving ? OFN_NOTESTFILECREATE : OFN_FILEMUSTEXIST);
    if (ofn->FlagsEx || ofn->lpstrCustomFilter || (ofn->Flags&~(supported|OFN_EXTENSIONDIFFERENT)) ||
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

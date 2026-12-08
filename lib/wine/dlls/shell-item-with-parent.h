/* A filesystem-only SHCreateItemWithParent. A supplied ShellFolder is
 * useful only if it is our scoped physical provider, rather than a virtual
 * object whose children may merely look like files. Preserve the combined
 * absolute PIDL as part of the resulting independent COM object. */
HRESULT WINAPI SHCreateItemWithParent(PCIDLIST_ABSOLUTE parent,IShellFolder *folder,
                                      PCUITEMID_CHILD child,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((!parent && !folder) || !child || !id) return E_INVALIDARG;
    if (!shell_item_supports_iid(id)) return E_NOINTERFACE;

    const BYTE *first=(const BYTE *)child;
    WCHAR relative[MAX_PATH];
    WORD span=pidl_word(first);
    if (span<sizeof(WORD) || span>65536-sizeof(WORD) || pidl_word(first+span) ||
        shell_pidl_identity(first,relative)!=PIDL_RELATIVE_PATH)
        return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);

    HRESULT status;
    PIDLIST_ABSOLUTE owned=NULL, combined=NULL;
    if (folder) {
        if (folder->lpVtbl!=&shell_fs_folder_vtbl) return E_NOTIMPL;
        IPersistFolder2 *persist=NULL;
        status=IShellFolder_QueryInterface(folder,&shell_ipersistfolder2,(void **)&persist);
        if (FAILED(status)) return status;
        status=IPersistFolder2_GetCurFolder(persist,&owned);
        IPersistFolder2_Release(persist);
        if (FAILED(status) || !owned) {
            if (SUCCEEDED(status)) status=E_UNEXPECTED;
            goto done;
        }
        if (parent) {
            if (!ILIsEqual(parent,owned)) { status=E_INVALIDARG; goto done; }
        } else parent=owned;
    }

    WCHAR path[MAX_PATH], joined[MAX_PATH], decoded[MAX_PATH];
    if (shell_pidl_identity((const BYTE *)parent,path)!=PIDL_DRIVE_PATH ||
        !shell_item_join_path(path,relative+3,joined)) {
        status=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        goto done;
    }
    BOOL directory;
    status=shell_item_stat(path,&directory);
    if (FAILED(status)) goto done;
    if (!directory) { status=HRESULT_FROM_WIN32(ERROR_DIRECTORY); goto done; }

    combined=ILCombine(parent,(PCUIDLIST_RELATIVE)child);
    if (!combined) { status=E_OUTOFMEMORY; goto done; }
    if (shell_pidl_identity((const BYTE *)combined,decoded)!=PIDL_DRIVE_PATH ||
        RtlCompareUnicodeStrings(joined,shell_path_length(joined),decoded,shell_path_length(decoded),TRUE)) {
        status=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        goto done;
    }
    status=shell_item_stat(decoded,&directory);
    if (SUCCEEDED(status))
        status=shell_item_make_with_absolute_id(decoded,directory,combined,id,out);
done:
    ILFree((PIDLIST_RELATIVE)combined);
    ILFree((PIDLIST_RELATIVE)owned);
    return status;
}

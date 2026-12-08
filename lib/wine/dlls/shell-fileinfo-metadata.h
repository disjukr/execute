/* The filesystem subset of Wine's SHGetFileInfoW metadata query. Report
 * the same verified SFGAO subset as our filesystem IShellFolder; do not
 * infer mutable metadata, device roots, or Shell capabilities from a path.
 * Caller-supplied FILE_ATTRIBUTE_* is not an SFGAO source. */
static BOOL shell_file_info_metadata(LPCWSTR input, SHFILEINFOW *info, UINT flags)
{
    const SFGAOF requested=(flags & SHGFI_ATTR_SPECIFIED) ? info->dwAttributes : ~(SFGAOF)0;
    const DWORD saved=GetLastError();
    WCHAR decoded[MAX_PATH], path[MAX_PATH];
    BOOL folder;

    info->szDisplayName[0]=0;
    info->szTypeName[0]=0;
    info->iIcon=0;
    if (flags & SHGFI_PIDL) {
        if (!shell_pidl_path((PCIDLIST_ABSOLUTE)input,decoded,NULL)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        input=decoded;
    }

    /* This classifies an actual guest entry. Missing metadata cannot be
     * replaced by a PIDL type hint or by optimistic file/dir attributes. */
    HRESULT status=shell_item_resolve_path(input,path,&folder);
    if (FAILED(status)) {
        const DWORD error=HRESULT_FACILITY(status)==FACILITY_WIN32 ? HRESULT_CODE(status)
            : status==E_NOTIMPL ? ERROR_NOT_SUPPORTED : ERROR_GEN_FAILURE;
        SetLastError(error);
        return FALSE;
    }
    if (flags & SHGFI_DISPLAYNAME) {
        const WCHAR *name=shell_item_leaf_name(path);
        BOOL exact=name!=path && *name; /* No volume/virtual display name. */
        if (exact && !folder) {
            /* Wine's SHGDN_INFOLDER may hide an ordinary extension using
             * HideFileExt or NeverShowExt. No registry policy is inferred:
             * only names invariant under that policy can be returned. */
            for (const WCHAR *p=name; *p; ++p) if (*p==L'.') {
                exact=FALSE;
                break;
            }
        }
        if (!exact) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        const UINT length=shell_path_length(name);
        for (UINT i=0;i<=length;++i) info->szDisplayName[i]=name[i];
    }
    if (flags & SHGFI_ATTRIBUTES) info->dwAttributes=shell_item_attributes(folder) & requested;
    SetLastError(saved);
    return TRUE;
}

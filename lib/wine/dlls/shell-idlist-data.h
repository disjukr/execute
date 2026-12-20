/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine shell32/pidl.c, with native buffer handling and description IDs
 * for the local filesystem namespace. Do not re-open a removed item. */
static void shell_item_load_time(const BYTE *p,FILETIME *time)
{
    FILETIME local;
    if (pidl_word(p) && DosDateTimeToFileTime(pidl_word(p),pidl_word(p+2),&local))
        LocalFileTimeToFileTime(&local,time);
}

static HRESULT shell_item_find_data(const BYTE *item,WIN32_FIND_DATAW *out)
{
    if (shell_pidl_my_computer(item)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    UINT chars=0;
    if (!shell_pidl_component(item,out->cFileName,&chars)) return E_FAIL;
    out->dwFileAttributes=pidl_word(item+12);
    out->nFileSizeLow=MAKELONG(pidl_word(item+4),pidl_word(item+6));
    UINT size=pidl_word(item),ext=shell_pidl_file_extension(item,size);
    /* FileStruct.szNames can also carry a second, short ANSI alias. */
    UINT limit=ext ? ext : size,first=14;
    while (first<limit && item[first]) ++first;
    UINT last=++first;
    while (last<limit && item[last]) ++last;
    if (first<last && last<limit)
        MultiByteToWideChar(CP_ACP,0,(const char *)item+first,last-first,out->cAlternateFileName,13);
    if (ext) {
        shell_item_load_time(item+ext+8,&out->ftCreationTime);
        shell_item_load_time(item+ext+12,&out->ftLastAccessTime);
        UINT offset=ext+20+2*(chars+1);
        if (offset+sizeof(struct shell_item_extra)+sizeof(WORD)==size) {
            struct shell_item_extra extra;
            for (UINT i=0;i<sizeof(extra);++i) ((BYTE *)&extra)[i]=item[offset+i];
            out->nFileSizeHigh=extra.size_high;
            out->ftLastWriteTime=extra.written;
            return S_OK;
        }
    }
    shell_item_load_time(item+8,&out->ftLastWriteTime);
    return S_OK;
}

static HRESULT shell_item_description(const BYTE *item,BYTE *out,int length)
{
    SHDESCRIPTIONID description={0};
    if (shell_pidl_my_computer(item)) {
        description.dwDescriptionId=SHDID_ROOT_REGITEM;
        description.clsid=shell_computer_class;
    } else {
        WCHAR name[MAX_PATH];
        UINT chars=0;
        if (shell_pidl_component(item,name,&chars)) {
            description.dwDescriptionId=item[2]==0x32 ? SHDID_FS_FILE : SHDID_FS_DIRECTORY;
        } else if (pidl_word(item)==25 && shell_pidl_path((PCIDLIST_ABSOLUTE)item,name,NULL)) {
            name[3]=0;
            switch (GetDriveTypeW(name)) {
            case DRIVE_REMOVABLE: description.dwDescriptionId=SHDID_COMPUTER_REMOVABLE; break;
            case DRIVE_FIXED: description.dwDescriptionId=SHDID_COMPUTER_FIXED; break;
            case DRIVE_REMOTE: description.dwDescriptionId=SHDID_COMPUTER_NETDRIVE; break;
            case DRIVE_CDROM: description.dwDescriptionId=SHDID_COMPUTER_CDROM; break;
            case DRIVE_RAMDISK: description.dwDescriptionId=SHDID_COMPUTER_RAMDISK; break;
            default: description.dwDescriptionId=SHDID_COMPUTER_OTHER; break;
            }
        } else return E_FAIL;
    }
    for (int i=0;i<length;++i) out[i]=((const BYTE *)&description)[i];
    return S_OK;
}

HRESULT WINAPI SHGetDataFromIDListW(IShellFolder *folder,PCUITEMID_CHILD child,
                                     int format,void *output,int length)
{
    if (!folder || !child || !output || length<0) return E_INVALIDARG;
    for (int i=0;i<length;++i) ((BYTE *)output)[i]=0;
    switch (format) {
    case SHGDFIL_FINDDATA:
        if (length<sizeof(WIN32_FIND_DATAW)) return DISP_E_BUFFERTOOSMALL;
        if (length>sizeof(WIN32_FIND_DATAW)) return E_FAIL;
        return shell_item_find_data((const BYTE *)child,output);
    case SHGDFIL_DESCRIPTIONID:
        if (length>sizeof(SHDESCRIPTIONID)) return E_FAIL;
        return shell_item_description((const BYTE *)child,output,length);
    case SHGDFIL_NETRESOURCE:
        return E_FAIL;
    default:
        return E_INVALIDARG;
    }
}

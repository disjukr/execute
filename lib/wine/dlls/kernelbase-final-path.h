/* Wine's DOS and volume-relative final path queries use the name of the
 * open file object. The browser owns the corresponding guest handle. */
DWORD WINAPI GetFinalPathNameByHandleW(HANDLE file,WCHAR *path,DWORD capacity,DWORD flags)
{
    const DWORD volume=flags & ~FILE_NAME_OPENED;
    if ((flags&~(FILE_NAME_OPENED|VOLUME_NAME_GUID|VOLUME_NAME_NT|VOLUME_NAME_NONE)) ||
        (volume && (volume&(volume-1))) || (capacity && !path)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (volume==VOLUME_NAME_GUID || volume==VOLUME_NAME_NT) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (!file || (ULONG_PTR)file>MAXDWORD) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    struct { WCHAR *path; DWORD capacity,flags,length; } query={path,capacity,flags,0};
    DWORD error=GuiRequest(NULL,GUI_FILE_FINAL_PATH,(ULONG_PTR)file,(unsigned *)&query);
    if (error) {
        SetLastError(error);
        return 0;
    }
    if (query.length>capacity) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return query.length;
    }
    return query.length ? query.length-1 : 0;
}

static BOOL drive_separator(WCHAR value)
{
    return value==L'\\' || value==L'/';
}

UINT WINAPI GetDriveTypeW(const WCHAR *root)
{
    WCHAR current[MAX_PATH];
    if (!root || (drive_separator(root[0]) && !root[1])) {
        UINT size=GetFullPathNameW(L"\\",ARRAY_SIZE(current),current,NULL);
        if (!size || size>=ARRAY_SIZE(current)) return DRIVE_NO_ROOT_DIR;
        root=current;
    }
    if (root[0]==L'\\' && root[1]==L'\\' && root[2]==L'?' && root[3]==L'\\') root+=4;
    if (!full_path_is_drive(root[0]) || root[1]!=L':' ||
        (root[2] && (!drive_separator(root[2]) || root[3]))) return DRIVE_NO_ROOT_DIR;
    WCHAR drive[]={full_path_ascii_lower(root[0])-L'a'+L'A',L':',L'\\',0};
    UINT type=GuiRequest(NULL,GUI_SHELL_STAT,3,(unsigned *)drive);
    return type<=DRIVE_RAMDISK ? type : DRIVE_UNKNOWN;
}

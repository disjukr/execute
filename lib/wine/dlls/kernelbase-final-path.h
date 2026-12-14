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

/* The guest has drive roots rather than a mount manager. Give each mounted
 * local drive a stable guest-only volume name, independent of host disks. */
BOOL WINAPI GetVolumeNameForVolumeMountPointW(LPCWSTR root,LPWSTR output,DWORD capacity)
{
    WCHAR name[]=L"\\\\?\\Volume{bc657ab0-7036-4f92-9dd5-e3d220240000}\\";
    static const WCHAR hex[]=L"0123456789abcdef";
    if (!root || !output) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (root[0]=='\\' && root[1]=='\\' && root[2]=='?' && root[3]=='\\') root+=4;
    unsigned n=0;
    while (root[n]) n++;
    if (!n || root[n-1]!='\\') { SetLastError(ERROR_INVALID_NAME); return FALSE; }
    if (capacity<ARRAY_SIZE(name)) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    if (n>3) { SetLastError(ERROR_NOT_A_REPARSE_POINT); return FALSE; }
    UINT type=GetDriveTypeW(root);
    if (n!=3 || !full_path_is_drive(root[0]) || root[1]!=':' || type<=DRIVE_NO_ROOT_DIR || type==DRIVE_REMOTE) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    unsigned drive=full_path_ascii_lower(root[0])-'a'+1;
    name[ARRAY_SIZE(name)-5]=hex[drive>>4];
    name[ARRAY_SIZE(name)-4]=hex[drive&15];
    memcpy(output,name,sizeof(name));
    return TRUE;
}

BOOL WINAPI GetVolumePathNamesForVolumeNameW(LPCWSTR volume,LPWSTR paths,DWORD capacity,LPDWORD needed)
{
    if (!volume || !needed || (!paths && capacity)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    unsigned length=0;
    while (length<50 && volume[length]) length++;
    if (length!=49) { SetLastError(ERROR_INVALID_NAME); return FALSE; }
    WCHAR root[]=L"A:\\";
    WCHAR name[50];
    /* Decode only our two-digit drive suffix, then validate the entire
     * name and mount against the guest drive provider in one query. */
    WCHAR low=full_path_ascii_lower(volume[46]);
    unsigned digit=low>='0' && low<='9' ? low-'0' : low>='a' && low<='f' ? low-'a'+10 : 16;
    unsigned drive=(volume[45]-'0')*16u+digit;
    if (digit>=16 || drive<1 || drive>26) goto missing;
    root[0]+=(WCHAR)(drive-1);
    if (!GetVolumeNameForVolumeMountPointW(root,name,ARRAY_SIZE(name))) goto missing;
    for (unsigned j=0;j<49;j++)
        if (full_path_ascii_lower(volume[j])!=full_path_ascii_lower(name[j])) goto missing;
    *needed=5;
    if (capacity<5) { SetLastError(ERROR_MORE_DATA); return FALSE; }
    memcpy(paths,root,sizeof(root));
    paths[4]=0;
    return TRUE;
missing:
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}

DWORD WINAPI GetLogicalDrives(void)
{
    DWORD mask=0;
    WCHAR root[]=L"A:\\";
    for (;root[0]<='Z';root[0]++)
        if (GetDriveTypeW(root)>DRIVE_NO_ROOT_DIR) mask|=1u<<(root[0]-'A');
    if (!mask) SetLastError(ERROR_NOT_READY);
    return mask;
}

/* Use the same per-drive numbering as the guest volume GUID above. */
DWORD WINAPI QueryDosDeviceW(LPCWSTR name,WCHAR *buffer,DWORD capacity)
{
    WCHAR list[26*3+1], *end=list;
    if (!name) {
        DWORD mask=GetLogicalDrives();
        if (!mask) return 0;
        for (int drive=0;drive<26;drive++) if (mask&(1u<<drive)) {
            *end++='A'+drive;
            *end++=':';
            *end++=0;
        }
    } else {
        if (!full_path_is_drive(name[0]) || name[1]!=':' || name[2] || GetDriveTypeW(name)<=DRIVE_NO_ROOT_DIR) {
            SetLastError(ERROR_FILE_NOT_FOUND);
            return 0;
        }
        unsigned drive=full_path_ascii_lower(name[0])-'a'+1;
        static const WCHAR prefix[]=L"\\Device\\HarddiskVolume";
        memcpy(list,prefix,sizeof(prefix));
        end+=ARRAY_SIZE(prefix)-1;
        if (drive>=10) *end++='0'+drive/10;
        *end++='0'+drive%10;
        *end++=0;
    }
    *end++=0;
    DWORD count=end-list;
    if (capacity<count) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    if (!buffer) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    memcpy(buffer,list,count*sizeof(WCHAR));
    return count;
}

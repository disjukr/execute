/* Wine's DOS and volume-relative final path queries use the name of the
 * open file object. The browser owns the corresponding guest handle. */
static DWORD volume_final_path(HANDLE,WCHAR *,DWORD,DWORD);

DWORD WINAPI GetFinalPathNameByHandleW(HANDLE file,WCHAR *path,DWORD capacity,DWORD flags)
{
    const DWORD volume=flags & ~FILE_NAME_OPENED;
    if ((flags&~(FILE_NAME_OPENED|VOLUME_NAME_GUID|VOLUME_NAME_NT|VOLUME_NAME_NONE)) ||
        (volume && (volume&(volume-1))) || (capacity && !path)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!file || (ULONG_PTR)file>MAXDWORD) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (volume==VOLUME_NAME_GUID || volume==VOLUME_NAME_NT)
        return volume_final_path(file,path,capacity,flags);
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

/* As in Wine kernelbase/file.c, replace just the DOS volume prefix.
 * Use the guest mount and device queries so a handle opened on another
 * drive cannot accidentally use the current drive's volume number. */
static DWORD volume_final_path(HANDLE file,WCHAR *path,DWORD capacity,DWORD flags)
{
    WCHAR local[MAX_PATH],*dos=local,prefix[64],root[4];
    DWORD count=GetFinalPathNameByHandleW(file,local,ARRAY_SIZE(local),flags&FILE_NAME_OPENED);
    if (!count) return 0;
    if (count>=ARRAY_SIZE(local)) {
        DWORD size=count;
        dos=HeapAlloc(GetProcessHeap(),0,size*sizeof(*dos));
        if (!dos) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
        count=GetFinalPathNameByHandleW(file,dos,size,flags&FILE_NAME_OPENED);
        if (!count || count>=size) {
            HeapFree(GetProcessHeap(),0,dos);
            if (count) SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
    }

    DWORD result=0;
    if (count<7 || !full_path_is_drive(dos[4]) || dos[5]!=':' || dos[6]!='\\') {
        SetLastError(ERROR_PATH_NOT_FOUND);
        goto done;
    }
    root[0]=dos[4]; root[1]=':'; root[2]=0;
    if (flags&VOLUME_NAME_GUID) {
        root[2]='\\'; root[3]=0;
        if (!GetVolumeNameForVolumeMountPointW(root,prefix,ARRAY_SIZE(prefix))) goto done;
    } else if (!QueryDosDeviceW(root,prefix,ARRAY_SIZE(prefix))) goto done;
    DWORD length=wide_length(prefix);
    if (flags&VOLUME_NAME_GUID) --length; /* retain the slash in the file path */
    result=length+count-6;
    if (capacity>result) {
        memcpy(path,prefix,length*sizeof(*path));
        memcpy(path+length,dos+6,(count-6+1)*sizeof(*path));
    } else ++result;
done:
    if (dos!=local) HeapFree(GetProcessHeap(),0,dos);
    return result;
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
static const WCHAR guest_volume_name[]=L"\\\\?\\Volume{bc657ab0-7036-4f92-9dd5-e3d220240000}\\";

static void format_volume_name(unsigned drive,WCHAR *name)
{
    static const WCHAR hex[]=L"0123456789abcdef";
    memcpy(name,guest_volume_name,sizeof(guest_volume_name));
    name[ARRAY_SIZE(guest_volume_name)-5]=hex[drive>>4];
    name[ARRAY_SIZE(guest_volume_name)-4]=hex[drive&15];
}

BOOL WINAPI GetVolumeNameForVolumeMountPointW(LPCWSTR root,LPWSTR output,DWORD capacity)
{
    if (!root || !output) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (root[0]=='\\' && root[1]=='\\' && root[2]=='?' && root[3]=='\\') root+=4;
    unsigned n=0;
    while (root[n]) n++;
    if (!n || root[n-1]!='\\') { SetLastError(ERROR_INVALID_NAME); return FALSE; }
    if (capacity<ARRAY_SIZE(guest_volume_name)) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    if (n>3) { SetLastError(ERROR_NOT_A_REPARSE_POINT); return FALSE; }
    UINT type=GetDriveTypeW(root);
    if (n!=3 || !full_path_is_drive(root[0]) || root[1]!=':' || type<=DRIVE_NO_ROOT_DIR || type==DRIVE_REMOTE) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    format_volume_name(full_path_ascii_lower(root[0])-'a'+1,output);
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

static DWORD mounted_drive_mask(BOOL local_only)
{
    DWORD mask=0;
    WCHAR root[]=L"A:\\";
    for (;root[0]<='Z';root[0]++) {
        UINT type=GetDriveTypeW(root);
        if (type>DRIVE_NO_ROOT_DIR && (!local_only || type!=DRIVE_REMOTE)) mask|=1u<<(root[0]-'A');
    }
    return mask;
}

DWORD WINAPI GetLogicalDrives(void)
{
    DWORD mask=mounted_drive_mask(FALSE);
    if (!mask) SetLastError(ERROR_NOT_READY);
    return mask;
}

/* Wine's kernelbase/volume.c keeps a snapshot of mount-manager links in
 * each search. A bit per local drive is sufficient for the guest links.
 * File searches and volume searches have separate handle lifetimes. */
struct volume_search {
    struct volume_search *next;
    DWORD remaining;
};
static struct volume_search *volume_searches;
static RTL_CRITICAL_SECTION volume_search_lock={.LockCount=-1};

static struct volume_search **volume_search_slot(HANDLE handle)
{
    struct volume_search **slot=&volume_searches;
    while (*slot && *slot!=handle) slot=&(*slot)->next;
    return slot;
}

static BOOL next_volume(HANDLE handle,void *output,DWORD capacity,BOOL wide)
{
    DWORD error=ERROR_SUCCESS;
    WCHAR name[ARRAY_SIZE(guest_volume_name)];
    EnterCriticalSection(&volume_search_lock);
    struct volume_search *search=*volume_search_slot(handle);
    if (!search) error=ERROR_INVALID_HANDLE;
    else if (!search->remaining) error=ERROR_NO_MORE_FILES;
    else if (!output) error=ERROR_INVALID_PARAMETER;
    else if (capacity<ARRAY_SIZE(name)) error=ERROR_FILENAME_EXCED_RANGE;
    else {
        format_volume_name(1+__builtin_ctz(search->remaining),name);
        search->remaining&=search->remaining-1;
    }
    LeaveCriticalSection(&volume_search_lock);
    if (error) { SetLastError(error); return FALSE; }
    if (wide) memcpy(output,name,sizeof(name));
    else { /* The volume GUID syntax is entirely ASCII. */
        for (unsigned i=0;i<ARRAY_SIZE(name);i++) ((char *)output)[i]=(char)name[i];
    }
    return TRUE;
}

BOOL WINAPI FindVolumeClose(HANDLE handle)
{
    EnterCriticalSection(&volume_search_lock);
    struct volume_search **slot=volume_search_slot(handle),*search=*slot;
    if (search) *slot=search->next;
    LeaveCriticalSection(&volume_search_lock);
    if (!search) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    return HeapFree(GetProcessHeap(),0,search);
}

static HANDLE first_volume(void *output,DWORD capacity,BOOL wide)
{
    DWORD mask=mounted_drive_mask(TRUE);
    if (!mask) { SetLastError(ERROR_NO_MORE_FILES); return INVALID_HANDLE_VALUE; }
    struct volume_search *search=HeapAlloc(GetProcessHeap(),0,sizeof(*search));
    if (!search) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return INVALID_HANDLE_VALUE; }
    search->remaining=mask;
    EnterCriticalSection(&volume_search_lock);
    search->next=volume_searches;
    volume_searches=search;
    LeaveCriticalSection(&volume_search_lock);
    if (next_volume(search,output,capacity,wide)) return search;
    DWORD error=GetLastError();
    FindVolumeClose(search);
    SetLastError(error);
    return INVALID_HANDLE_VALUE;
}

HANDLE WINAPI FindFirstVolumeW(LPWSTR name,DWORD capacity) { return first_volume(name,capacity,TRUE); }
HANDLE WINAPI FindFirstVolumeA(LPSTR name,DWORD capacity) { return first_volume(name,capacity,FALSE); }
BOOL WINAPI FindNextVolumeW(HANDLE search,LPWSTR name,DWORD capacity) { return next_volume(search,name,capacity,TRUE); }
BOOL WINAPI FindNextVolumeA(HANDLE search,LPSTR name,DWORD capacity) { return next_volume(search,name,capacity,FALSE); }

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

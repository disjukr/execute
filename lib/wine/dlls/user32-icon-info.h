/* Publish copies of the two planes retained by the compact ICO adapter.
 * User32 owns the original. The caller owns both GetIconInfo bitmaps. */
static BOOL copy_icon_planes(const BYTE *data,UINT length,ICONINFO *out)
{
    if (length<62) { SetLastError(ERROR_INVALID_CURSOR_HANDLE); return FALSE; }
    const UINT size=data[6];
    BITMAPINFO color={0};
    for (unsigned i=0;i<40;i++) ((BYTE *)&color)[i]=data[22+i];
    if (!(size==16 || size==32) || color.bmiHeader.biSize!=40 ||
        color.bmiHeader.biWidth!=(LONG)size || color.bmiHeader.biHeight!=(LONG)(2*size) ||
        color.bmiHeader.biBitCount!=32 || color.bmiHeader.biCompression!=BI_RGB ||
        length!=62+size*size*4+size*4) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    color.bmiHeader.biHeight=size;
    color.bmiHeader.biSizeImage=size*size*4;
    struct { BITMAPINFOHEADER hdr; RGBQUAD palette[2]; } mask={
        {sizeof(BITMAPINFOHEADER),size,size,1,1,BI_RGB,size*4,0,0,2,0},
        {{0,0,0,0},{255,255,255,0}}};
    BYTE *rgba,*bits;
    HBITMAP bitmap=CreateDIBSection(NULL,&color,DIB_RGB_COLORS,(void **)&rgba,NULL,0);
    if (!bitmap) return FALSE;
    HBITMAP mono=CreateDIBSection(NULL,(BITMAPINFO *)&mask,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    if (!mono) { DeleteObject(bitmap); return FALSE; }
    for (unsigned i=0;i<size*size*4;i++) rgba[i]=data[62+i];
    for (unsigned i=0;i<size*4;i++) bits[i]=data[62+size*size*4+i];
    *out=(ICONINFO){TRUE,size/2,size/2,mono,bitmap};
    return TRUE;
}

BOOL WINAPI GetIconInfo(HICON icon,ICONINFO *out)
{
    if (!out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    const UINT capacity=22+40+32*32*4+32*4;
    BYTE *data=HeapAlloc(GetProcessHeap(),0,capacity);
    if (!data) { SetLastError(ERROR_OUTOFMEMORY); return FALSE; }
    BOOL result=copy_icon_planes(data,ExecuteReadImageListIcon(icon,data,capacity),out);
    HeapFree(GetProcessHeap(),0,data);
    return result;
}

#ifdef _WIN64
__declspec(dllimport) void *WINAPI RtlImageDirectoryEntryToData(void *,BOOLEAN,USHORT,ULONG *);
#else
void *GuestImageDirectory(void *,BOOL,UINT,ULONG *);
#define RtlImageDirectoryEntryToData GuestImageDirectory
#endif
static const IMAGE_RESOURCE_DIRECTORY *icon_directory(const BYTE *base,DWORD bytes,DWORD offset)
{
    if (offset>bytes || bytes-offset<sizeof(IMAGE_RESOURCE_DIRECTORY)) return NULL;
    const IMAGE_RESOURCE_DIRECTORY *dir=(const void *)(base+offset);
    UINT count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    if (count>(bytes-offset-sizeof(*dir))/sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY)) return NULL;
    return dir;
}

/* Extract icon groups by resource ID or ordinal, using a resource image
 * mapping so no DLL entry point runs while examining the file. */
UINT WINAPI PrivateExtractIconsW(LPCWSTR path,int index,int cx,int cy,HICON *icons,UINT *ids,UINT count,UINT flags)
{
    if (!path || (icons && !count)) return 0;
    HMODULE module=LoadLibraryExW(path,NULL,LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) return UINT_MAX;
    ULONG bytes=0;
    const BYTE *base=RtlImageDirectoryEntryToData((void *)((UINT_PTR)module&~(UINT_PTR)3),
                                                 TRUE,IMAGE_DIRECTORY_ENTRY_RESOURCE,&bytes);
    const IMAGE_RESOURCE_DIRECTORY *root=base ? icon_directory(base,bytes,0) : NULL;
    UINT result=0;
    if (root) {
        const IMAGE_RESOURCE_DIRECTORY_ENTRY *entries=(const void *)(root+1);
        for (UINT i=root->NumberOfNamedEntries;i<root->NumberOfNamedEntries+root->NumberOfIdEntries;i++) {
            if (entries[i].Id!=14 || !entries[i].DataIsDirectory) continue;
            const IMAGE_RESOURCE_DIRECTORY *groups=icon_directory(base,bytes,entries[i].OffsetToDirectory);
            if (!groups) break;
            entries=(const void *)(groups+1);
            if (!icons) { result=groups->NumberOfIdEntries; break; }
            for (UINT j=0;j<groups->NumberOfIdEntries && result<count;j++) {
                const UINT id=entries[groups->NumberOfNamedEntries+j].Id;
                if (index<0 ? id!=0u-(UINT)index : j<(UINT)index) continue;
                for (unsigned large=0;large<=!!HIWORD(cx) && result<count;large++) {
                    HICON icon=LoadImageW(module,MAKEINTRESOURCEW(id),IMAGE_ICON,
                        large ? HIWORD(cx) : LOWORD(cx),large ? HIWORD(cy) : LOWORD(cy),flags&LR_DEFAULTSIZE);
                    if (!icon) break;
                    icons[result]=icon;
                    if (ids) ids[result]=id;
                    result++;
                }
                if (index<0) break;
            }
            break;
        }
    }
    FreeLibrary(module);
    return result;
}

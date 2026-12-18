/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Discover the guest's system and per-user font directories on first
 * enumeration. Read just the SFNT directory and the tables needed for
 * Wine's enumeration metrics, even for large TrueType collections. */
struct installed_face {
    WCHAR path[MAX_PATH];
    DWORD offset;
    UINT charsets;
    struct font_enum_row rows[2];
};
static struct installed_face *installed_faces;
static UINT installed_count;

static LONG installed_ready;

/* Most SFNTs keep the directory and multiple small tables on page 0.
 * Read that page once, then visit remaining tables in file order so each
 * read can use the guest file provider's current read-ahead window. */
static BOOL catalog_read(HANDLE file,struct sfnt_view first,DWORD at,BYTE *p,DWORD n)
{
    if (at>first.size || n>first.size-at) return font_read_at(file,at,p,n);
    region_memcpy(p,first.bytes+at,n);
    return TRUE;
}

static void catalog_face(HANDLE file,const WCHAR *path,DWORD size,DWORD offset,struct sfnt_view first)
{
    BYTE header[12],directory[16*128],head[54],hhea[36],os2[86],post[32];
    if (offset>size || size-offset<sizeof(header) || !catalog_read(file,first,offset,header,sizeof(header))) return;
    DWORD signature=sfnt_u32(header),count=sfnt_u16(header+4);
    if ((signature!=0x10000 && signature!=sfnt_u32((const BYTE *)"OTTO")) ||
        !count || count>sizeof(directory)/16 || count*16>size-offset-sizeof(header) ||
        !catalog_read(file,first,offset+sizeof(header),directory,count*16)) return;
    struct { DWORD tag,offset,size; BYTE *bytes; } tables[]={
        {sfnt_u32((const BYTE *)"head"),0,sizeof(head),head},
        {sfnt_u32((const BYTE *)"hhea"),0,sizeof(hhea),hhea},
        {sfnt_u32((const BYTE *)"OS/2"),0,sizeof(os2),os2},
        {sfnt_u32((const BYTE *)"post"),0,sizeof(post),post},
        {sfnt_u32((const BYTE *)"name")},
    };
    for (UINT i=0;i<count;i++) {
        const BYTE *entry=directory+16*i;
        DWORD tag=sfnt_u32(entry),at=sfnt_u32(entry+8),length=sfnt_u32(entry+12);
        if (at>size || length>size-at) return;
        for (UINT j=0;j<ARRAYSIZE(tables);j++) if (tables[j].tag==tag) {
            if (tables[j].offset || !at || length<tables[j].size) return;
            tables[j].offset=at;
            if (!tables[j].size) tables[j].size=length;
        }
    }
    UINT order[ARRAYSIZE(tables)];
    for (UINT i=0;i<ARRAYSIZE(tables);i++) {
        if (!tables[i].offset) return;
        UINT j=i;
        while (j && tables[order[j-1]].offset>tables[i].offset) {
            order[j]=order[j-1];
            j--;
        }
        order[j]=i;
    }
    if (!tables[4].size || tables[4].size>1024*1024 || !(tables[4].bytes=malloc(tables[4].size))) return;
    struct gdi_face_design face={0};
    for (UINT i=0;i<ARRAYSIZE(order);i++) {
        UINT j=order[i];
        if (!catalog_read(file,first,tables[j].offset,tables[j].bytes,tables[j].size)) goto done;
    }
#define VIEW(i) (struct sfnt_view){tables[i].bytes,tables[i].size}
    if (!sfnt_read_design(&face,VIEW(0),VIEW(1),VIEW(2),VIEW(3),VIEW(4))) goto done;
#undef VIEW
    if (installed_count==16384) goto done;
    if (!installed_count || !(installed_count&(installed_count-1))) {
        UINT capacity=installed_count ? 2*installed_count : 1;
        SIZE_T bytes=capacity*sizeof(*installed_faces);
        void *memory=installed_faces ? HeapReAlloc(GetProcessHeap(),0,installed_faces,bytes) : malloc(bytes);
        if (!memory) goto done;
        installed_faces=memory;
    }
    struct installed_face *entry=installed_faces+installed_count;
    gdi_memset(entry,0,sizeof(*entry));
    for (UINT i=0;i<2;i++)
        if ((face.charsets&(1u<<i)) && font_enum_record(&face,i ? HANGEUL_CHARSET : ANSI_CHARSET,entry->rows+i))
            entry->charsets|=1u<<i;
    if (entry->charsets) {
        entry->offset=offset;
        region_memcpy(entry->path,path,(enum_name_length(path)+1)*sizeof(WCHAR));
        installed_count++;
    }
done:
    free(tables[4].bytes);
}

#define FONT_PREFIX_SIZE 4096
static void catalog_file(const WCHAR *path,BYTE *page)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file,&size) && !size.HighPart && size.LowPart>=12) {
        struct sfnt_view first={page,size.LowPart<FONT_PREFIX_SIZE ? size.LowPart : FONT_PREFIX_SIZE};
        if (font_read_bytes(file,page,first.size)) {
            if (sfnt_u32(page)==sfnt_u32((const BYTE *)"ttcf")) {
                DWORD count=sfnt_u32(page+8);
                if (count && count<=256 && count*4<=first.size-12)
                    for (UINT i=0;i<count;i++) {
                        DWORD at=sfnt_u32(page+12+4*i);
                        if (at>=12+count*4) catalog_face(file,path,size.LowPart,at,first);
                    }
            } else catalog_face(file,path,size.LowPart,0,first);
        }
    }
    CloseHandle(file);
}

static void catalog_directory(WCHAR *path,UINT length,const WCHAR *suffix)
{
    if (!length || length>=MAX_PATH) return;
    if (path[length-1]=='\\') --length;
    for (UINT i=0;suffix[i];i++) {
        if (length>=MAX_PATH-2) return;
        path[length++]=suffix[i];
    }
    path[length]='*';
    path[length+1]=0;
    WIN32_FIND_DATAW found;
    HANDLE search=FindFirstFileW(path,&found);
    if (search==INVALID_HANDLE_VALUE) return;
    BYTE *page=malloc(FONT_PREFIX_SIZE);
    if (!page) { FindClose(search); return; }
    do {
        if (found.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        UINT n=enum_name_length(found.cFileName);
        if (n<=4 || n>=MAX_PATH-length) continue;
        WCHAR *ext=found.cFileName+n-4;
        if (!enum_name_equal(ext,L".ttf") && !enum_name_equal(ext,L".ttc") &&
            !enum_name_equal(ext,L".otf") && !enum_name_equal(ext,L".otc")) continue;
        region_memcpy(path+length,found.cFileName,(n+1)*sizeof(WCHAR));
        catalog_file(path,page);
    } while (FindNextFileW(search,&found));
    free(page);
    FindClose(search);
}
#undef FONT_PREFIX_SIZE

static BOOL CALLBACK load_installed_faces(INIT_ONCE *once,void *param,void **context)
{
    WCHAR path[MAX_PATH];
    catalog_directory(path,GetWindowsDirectoryW(path,MAX_PATH),L"\\Fonts\\");
    catalog_directory(path,GetEnvironmentVariableW(L"LOCALAPPDATA",path,MAX_PATH),L"\\Microsoft\\Windows\\Fonts\\");
    InterlockedExchange(&installed_ready,1);
    return TRUE;
}

static void ensure_installed_faces(void)
{
    static INIT_ONCE once=INIT_ONCE_STATIC_INIT;
    DWORD saved=GetLastError();
    InitOnceExecuteOnce(&once,load_installed_faces,NULL,NULL);
    RtlSetLastWin32Error(saved);
}

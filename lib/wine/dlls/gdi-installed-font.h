/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Resolve installed TrueType faces through the same guest providers as the
 * application. No host API, OS font data or font paths enter the bundle. */
static BOOL installed_font_path(const LOGFONTW *request,UINT length,WCHAR path[MAX_PATH])
{
    static const WCHAR key[]=L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";
    static const WCHAR suffix[]=L" (TrueType)";
    static const WCHAR italic[]=L" Italic";
    const WCHAR *style=request->lfWeight>=FW_HEAVY ? L" Black" : request->lfWeight>=FW_BOLD ? L" Bold" :
                       request->lfWeight>=FW_SEMIBOLD ? L" Semibold" : request->lfWeight==FW_LIGHT ? L" Light" : L"";
    WCHAR value[LF_FACESIZE+40],file[MAX_PATH]={0};
    UINT n=length;
    region_memcpy(value,request->lfFaceName,n*sizeof(WCHAR));
    for (UINT i=0;style[i];++i) value[n++]=style[i];
    if (request->lfItalic) for (UINT i=0;italic[i];++i) value[n++]=italic[i];
    region_memcpy(value+n,suffix,sizeof(suffix));

    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    LSTATUS (WINAPI *query)(HKEY,LPCWSTR,LPCWSTR,DWORD,DWORD *,PVOID,DWORD *)=
        base ? (void *)GetProcAddress(base,"RegGetValueW") : NULL;
    if (query) {
        const HKEY roots[]={HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE};
        for (UINT i=0;i<ARRAYSIZE(roots);++i) {
            DWORD size=sizeof(file);
            if (!query(roots[i],key,value,RRF_RT_REG_SZ,NULL,file,&size) &&
                size>=2*sizeof(WCHAR) && size<=sizeof(file) && !(size%sizeof(WCHAR)) &&
                !file[size/sizeof(WCHAR)-1] && file[0]) break;
            file[0]=0;
        }
    }

    /* A filesystem-only provider need not expose the Windows registry. */
    const WCHAR *name=file;
    if (!file[0]) {
        BOOL bold=request->lfWeight>=FW_SEMIBOLD;
        if (!RtlCompareUnicodeStrings(request->lfFaceName,length,L"Segoe UI",8,TRUE))
            name=request->lfItalic ? (bold ? L"segoeuiz.ttf" : L"segoeuii.ttf") :
                request->lfWeight==FW_SEMIBOLD ? L"seguisb.ttf" : request->lfWeight==FW_LIGHT ? L"segoeuil.ttf" :
                bold ? L"segoeuib.ttf" : L"segoeui.ttf";
        else if (!request->lfItalic && !RtlCompareUnicodeStrings(request->lfFaceName,length,L"Tahoma",6,TRUE))
            name=bold ? L"tahomabd.ttf" : L"tahoma.ttf";
        else if (!request->lfItalic && !RtlCompareUnicodeStrings(request->lfFaceName,length,L"Malgun Gothic",13,TRUE))
            name=bold ? L"malgunbd.ttf" : L"malgun.ttf";
        else return FALSE;
    }
    n=0;
    if (!name[0] || name[1]!=L':') {
        static const WCHAR fonts[]=L"\\Fonts\\";
        n=GetWindowsDirectoryW(path,MAX_PATH);
        if (!n || n>=MAX_PATH-ARRAYSIZE(fonts)) return FALSE;
        if (path[n-1]==L'\\') --n;
        region_memcpy(path+n,fonts,sizeof(fonts));
        n+=ARRAYSIZE(fonts)-1;
    }
    while (*name && n<MAX_PATH-1) path[n++]=*name++;
    path[n]=0;
    return !*name && private_font_path_length(path,FR_PRIVATE,NULL);
}

/* If enumeration has already discovered the files, resolve its names
 * without a registry round trip. A simple font selection must not cause
 * an initial directory scan on its own. */
static const struct installed_face *catalog_match(const LOGFONTW *request)
{
    const struct installed_face *match=NULL;
    LONG weight=request->lfWeight ? request->lfWeight : FW_NORMAL;
    UINT best=MAXDWORD;
    for (UINT i=0;i<installed_count;i++) {
        const struct installed_face *face=installed_faces+i;
        const ENUMLOGFONTEXW *row=&face->rows[!(face->charsets&1)].log;
        const LOGFONTW *lf=&row->elfLogFont;
        if (!enum_name_equal(lf->lfFaceName,request->lfFaceName) &&
            !enum_name_equal(row->elfFullName,request->lfFaceName)) continue;
        UINT score=weight<lf->lfWeight ? (UINT)lf->lfWeight-(UINT)weight : (UINT)weight-(UINT)lf->lfWeight;
        if (!!lf->lfItalic!=!!request->lfItalic && score<=MAXDWORD-1000) score+=1000;
        if (score<best) { best=score; match=face; }
        if (!score) break;
    }
    return match;
}

/* Access is serialized by gdi_lock. Keep successful faces outside the
 * removable private-registration list. Cache absent styles as well so a
 * missing font does not issue registry and file RPCs on every SelectObject. */
static struct registered_font_resource *installed_face(const LOGFONTW *request,UINT length)
{
    static struct {
        WCHAR family[LF_FACESIZE];
        UINT length;
        LONG weight;
        BOOL italic,enumerated;
        struct registered_font_resource *font;
    } cache[64];
    static UINT count,next;
    BOOL enumerated=InterlockedCompareExchange(&installed_ready,0,0)!=0;
    for (UINT i=0;i<count;++i)
        if ((cache[i].font || cache[i].enumerated==enumerated) && cache[i].weight==request->lfWeight && cache[i].italic==!!request->lfItalic &&
            !RtlCompareUnicodeStrings(request->lfFaceName,length,cache[i].family,cache[i].length,TRUE))
            return cache[i].font;
    UINT i=next;
    next=(next+1)%ARRAYSIZE(cache);
    if (count<ARRAYSIZE(cache)) ++count;
    else release_gdi_face(cache[i].font);
    cache[i].font=NULL;
    cache[i].length=length;
    cache[i].enumerated=enumerated;
    cache[i].weight=request->lfWeight;
    cache[i].italic=!!request->lfItalic;
    region_memcpy(cache[i].family,request->lfFaceName,length*sizeof(WCHAR));
    WCHAR path[MAX_PATH];
    DWORD saved=GetLastError();
    const struct installed_face *match=enumerated ? catalog_match(request) : NULL;
    if (match) cache[i].font=read_file_face_at(match->path,match->offset);
    else if (installed_font_path(request,length,path)) cache[i].font=read_file_face_at(path,0);
    RtlSetLastWin32Error(saved);
    return cache[i].font;
}

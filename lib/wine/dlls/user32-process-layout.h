/* Wine user32/win.c derives the initial layout from the selected version
 * string, while win32u/sysparams.c stores explicit process overrides. */
static LONG process_layout=-1;

static DWORD image_version_layout(void)
{
    HRSRC resource=FindResourceW(NULL,MAKEINTRESOURCEW(1),MAKEINTRESOURCEW(16));
    if (!resource) return 0;
    DWORD size=SizeofResource(NULL,resource);
    const WORD *version=LockResource(LoadResource(NULL,resource));
    if (!version || size<sizeof(*version) || *version>size) return 0;

    HMODULE dll=LoadLibraryW(L"version.dll");
    if (!dll) return 0;
    BOOL (WINAPI *query)(LPCVOID,LPCWSTR,LPVOID *,PUINT)=(void *)GetProcAddress(dll,"VerQueryValueW");
    DWORD layout=0,*languages;
    UINT length;
    if (query && query(version,L"\\VarFileInfo\\Translation",(void **)&languages,&length) && length>=sizeof(*languages)) {
        const LANGID lang=GetUserDefaultUILanguage();
        const LANGID neutral=MAKELANGID(PRIMARYLANGID(lang),SUBLANG_NEUTRAL);
        const UINT count=length/sizeof(*languages);
        UINT i;
        for (i=0;i<count;i++) if (LOWORD(languages[i])==lang) break;
        if (i==count) for (i=0;i<count;i++) if (LOWORD(languages[i])==neutral) break;
        const DWORD pair=languages[i==count ? 0 : i];
        static const WCHAR digits[]=L"0123456789abcdef";
        WCHAR key[]=L"\\StringFileInfo\\00000000\\FileDescription";
        for (UINT digit=0;digit<4;digit++) {
            key[19-digit]=digits[(pair>>(digit*4))&15];
            key[23-digit]=digits[(pair>>(16+digit*4))&15];
        }
        const WCHAR *description;
        if (query(version,key,(void **)&description,&length) &&
            length>=2 && description[0]==0x200e && description[1]==0x200e) layout=LAYOUT_RTL;
    }
    FreeLibrary(dll);
    return layout;
}

BOOL WINAPI GetProcessDefaultLayout(DWORD *layout)
{
    if (!layout) {
        SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    LONG value=InterlockedCompareExchange(&process_layout,0,0);
    if (value==-1) {
        const LONG initial=image_version_layout();
        value=InterlockedCompareExchange(&process_layout,initial,-1);
        if (value==-1) value=initial;
    }
    *layout=value;
    return TRUE;
}

BOOL WINAPI SetProcessDefaultLayout(DWORD layout)
{
    InterlockedExchange(&process_layout,layout);
    return TRUE;
}

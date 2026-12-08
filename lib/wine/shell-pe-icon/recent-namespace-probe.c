#define COBJMACROS
#include "extractor.h"

static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID icon_id={0x000214fa,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID other_id={0x0000010c,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const WCHAR recent_path[]=L"E:\\Profiles\\테스트\\Recent";
static const WCHAR source[]=L"C:\\IconFixtures\\folder-icon.dll";
static BOOL same(PCWSTR a,PCWSTR b)
{
    for (;*a && *a==*b;++a,++b) {}
    return *a==*b;
}
static HRESULT object(IShellFolder *folder,PCUITEMID_CHILD child,REFIID iid,void **out)
{ return IShellFolder_GetUIObjectOf(folder,NULL,1,&child,iid,NULL,out); }

int start(void)
{
    const WCHAR *end=GetCommandLineW();
    while (*end) ++end;
    WCHAR mode=end[-1];
    const HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!shell || GetProcAddress(shell,MAKEINTRESOURCEA(77)) || GetProcAddress(shell,MAKEINTRESOURCEA(787))) return 10;
    PIDLIST_ABSOLUTE recent=NULL;
    if (SHGetSpecialFolderLocation(NULL,CSIDL_RECENT,&recent)!=S_OK || !recent) return 11;
    WCHAR name[MAX_PATH];
    if (!SHGetPathFromIDListW(recent,name) || !same(name,recent_path)) return 12;
    IShellFolder *folder=NULL;
    PCUITEMID_CHILD child=NULL;
    if (SHBindToParent(recent,&folder_id,(void **)&folder,&child)!=S_OK || !folder ||
        child!=ILFindLastID(recent) || (const BYTE *)child<=(const BYTE *)recent)
        return 13;

    void *result=(void *)1;
    if (mode==L'0') {
        if (object(folder,child,&icon_id,&result)!=E_NOTIMPL || result ||
            IShellFolder_Release(folder)) return 14;
        ILFree(recent);
        return 42;
    }
    if (object(folder,child,&other_id,&result)!=E_NOINTERFACE || result ||
        IShellFolder_GetUIObjectOf(folder,NULL,0,&child,&icon_id,NULL,&result)!=E_NOTIMPL || result)
        return 15;
    PIDLIST_ABSOLUTE foreign=NULL;
    IShellFolder *foreign_folder=NULL;
    PCUITEMID_CHILD foreign_child=NULL;
    if (SHParseDisplayName(L"E:\\Other\\Recent",NULL,&foreign,0,NULL)!=S_OK || !foreign ||
        SHBindToParent(foreign,&folder_id,(void **)&foreign_folder,&foreign_child)!=S_OK ||
        !foreign_folder || !foreign_child ||
        object(foreign_folder,foreign_child,&icon_id,&result)!=E_NOTIMPL || result ||
        IShellFolder_Release(foreign_folder)) return 16;
    ILFree(foreign);

    HRESULT expected=S_OK;
    switch (mode) {
    case L'2': expected=E_NOTIMPL; break; /* More specific desktop.ini exists. */
    case L'3': expected=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND); break; /* No class source. */
    case L'4': expected=E_ACCESSDENIED; break; /* Cannot rule out desktop.ini. */
    case L'5': expected=E_ACCESSDENIED; break; /* Class source denied. */
    case L'6': expected=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND); break; /* Resource missing. */
    case L'7': expected=HRESULT_FROM_WIN32(ERROR_INVALID_DATA); break; /* Invalid selector text. */
    case L'8': expected=HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND); break; /* Parent no longer resolvable. */
    }
    IExtractIconW *icon=(void *)1;
    if (object(folder,child,&icon_id,(void **)&icon)!=expected || !!icon!=(mode==L'1') ||
        IShellFolder_Release(folder)) return 17;
    ILFree(recent);
    if (mode==L'1') {
        /* Own COM object must outlive the source parent and borrowed PIDL. */
        const struct execute_icon_vtable *v=icon_methods(icon);
        IUnknown *unknown=NULL;
        INT selector=0;
        UINT flags=0;
        if (v->QueryInterface(icon,&unknown_id,(void **)&unknown)!=S_OK ||
            unknown!=(void *)icon || IUnknown_Release(unknown)!=1 ||
            v->GetIconLocation(icon,0,name,MAX_PATH,&selector,&flags)!=S_OK ||
            !same(name,source) || selector!=-3 || flags!=GIL_DONTCACHE)
            return 18;
        HICON large=(HICON)1, small=(HICON)2;
        if (v->Extract(icon,name,selector,&large,&small,MAKELONG(32,16))!=S_FALSE ||
            large || small || v->Release(icon)) return 19;
    }
    return 42;
}

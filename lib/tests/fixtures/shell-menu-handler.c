/* In-process guest COM extension for a controlled sample folder. */
#define UNICODE
#define COBJMACROS
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shlobj.h>

#define REQUIRE(expr,code) do { if (!(expr)) ExitProcess(0xe1100000u+(code)); } while (0)

static const GUID fixture={0xe8a35044,0xb26f,0x4c2e,{0x9f,0x63,0x28,0x03,0xb1,0x99,0x3d,0x83}};
static IShellExtInit init;
static IContextMenu menu;
static IClassFactory factory;
static DWORD refs;
static IDataObject *selection;
static BOOL background;
static UINT files;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

static void marker(LPCWSTR name)
{
    HANDLE file=CreateFileW(name,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    REQUIRE(file!=INVALID_HANDLE_VALUE,1);
    DWORD result[]={sizeof(void *)*8,files,background};
    DWORD wrote;
    REQUIRE(WriteFile(file,result,sizeof(result),&wrote,NULL) && wrote==sizeof(result),2);
    CloseHandle(file);
}
static HRESULT query(REFIID id,void **out)
{
    *out=NULL;
    if (!id->Data1 || id->Data1==0x214e8) *out=&init;
    else if (id->Data1==0x214e4) *out=&menu;
    if (!*out) return E_NOINTERFACE;
    ++refs;
    return S_OK;
}
static ULONG release(void)
{
    REQUIRE(refs,3);
    if (!--refs) {
        if (selection) IDataObject_Release(selection);
        marker(L"C:\\Sample\\released.bin");
    }
    return refs;
}

static HRESULT WINAPI init_query(IShellExtInit *self,REFIID id,void **out) { return query(id,out); }
static ULONG WINAPI init_add(IShellExtInit *self) { return ++refs; }
static ULONG WINAPI init_release(IShellExtInit *self) { return release(); }
static HRESULT WINAPI initialize(IShellExtInit *self,PCIDLIST_ABSOLUTE folder,IDataObject *data,HKEY key)
{
    REQUIRE(key!=NULL,4);
    if (data) {
        REQUIRE(!folder,5);
        selection=data;
        IDataObject_AddRef(data);
    } else {
        WCHAR path[MAX_PATH];
        REQUIRE(folder && SHGetPathFromIDListW(folder,path) && same(path,L"C:\\Sample"),6);
        background=TRUE;
    }
    return S_OK;
}

static void verify_data(void)
{
    IEnumFORMATETC *formats;
    FORMATETC fmt[2];
    ULONG read=0;
    REQUIRE(IDataObject_EnumFormatEtc(selection,DATADIR_GET,&formats)==S_OK,7);
    REQUIRE(IEnumFORMATETC_Next(formats,2,fmt,&read)==S_OK && read==2,8);
    IEnumFORMATETC_Release(formats);
    REQUIRE(fmt[0].cfFormat==RegisterClipboardFormatW(L"Shell IDList Array") &&
        fmt[1].cfFormat==CF_HDROP,9);
    STGMEDIUM medium;
    REQUIRE(IDataObject_QueryGetData(selection,fmt+1)==S_OK &&
        IDataObject_GetData(selection,fmt+1,&medium)==S_OK,10);
    WCHAR path[MAX_PATH];
    files=DragQueryFileW(medium.hGlobal,0xffffffff,NULL,0);
    REQUIRE(files && DragQueryFileW(medium.hGlobal,0,path,MAX_PATH) && same(path,L"C:\\Sample\\Notes.txt"),11);
    if (files>1) REQUIRE(files==2 && DragQueryFileW(medium.hGlobal,1,path,MAX_PATH) &&
        same(path,L"C:\\Sample\\README.txt"),12);
    GlobalFree(medium.hGlobal);
    REQUIRE(IDataObject_GetData(selection,fmt,&medium)==S_OK,13);
    CIDA *data=GlobalLock(medium.hGlobal);
    REQUIRE(data && data->cidl==files,14);
    REQUIRE(SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)((BYTE *)data+data->aoffset[0]),path) &&
        same(path,L"C:\\Sample") && data->aoffset[1]>data->aoffset[0],15);
    GlobalUnlock(medium.hGlobal);
    GlobalFree(medium.hGlobal);
}
static HRESULT WINAPI menu_query(IContextMenu *self,REFIID id,void **out) { return query(id,out); }
static ULONG WINAPI menu_add(IContextMenu *self) { return ++refs; }
static ULONG WINAPI menu_release(IContextMenu *self) { return release(); }
static HRESULT WINAPI populate(IContextMenu *self,HMENU popup,UINT pos,UINT first,UINT last,UINT flags)
{
    if (!background) verify_data();
    REQUIRE(last>=first+2,16);
    REQUIRE(InsertMenuW(popup,pos,MF_BYPOSITION|MF_GRAYED,first,L"Unavailable"),17);
    const WCHAR *label=background ? L"Folder action" : files==1 ? L"&Inspect selection" : L"Inspect &both";
    if (flags&CMF_EXTENDEDVERBS) {
        HMENU sub=CreatePopupMenu();
        REQUIRE(sub && AppendMenuW(sub,MF_STRING,first+2,label) &&
            AppendMenuW(popup,MF_POPUP,(UINT_PTR)sub,L"Advanced"),18);
    } else REQUIRE(AppendMenuW(popup,MF_STRING,first+2,label),19);
    return MAKE_HRESULT(SEVERITY_SUCCESS,FACILITY_NULL,3);
}
static HRESULT WINAPI invoke(IContextMenu *self,CMINVOKECOMMANDINFO *command)
{
    REQUIRE(command && command->hwnd && (UINT_PTR)command->lpVerb==2 && (command->fMask&CMIC_MASK_UNICODE),20);
    CMINVOKECOMMANDINFOEX *ex=(CMINVOKECOMMANDINFOEX *)command;
    REQUIRE(ex->cbSize==sizeof(*ex) && (UINT_PTR)ex->lpVerbW==2 && same(ex->lpDirectoryW,L"C:\\Sample"),21);
    marker(L"C:\\Sample\\invoked.bin");
    return S_OK;
}
static HRESULT WINAPI get_string(IContextMenu *self,UINT_PTR id,UINT type,UINT *reserved,LPSTR name,UINT length)
{ return E_NOTIMPL; }

static HRESULT WINAPI factory_query(IClassFactory *self,REFIID id,void **out)
{
    if (id->Data1 && id->Data1!=1) return E_NOINTERFACE;
    *out=self;
    return S_OK;
}
static ULONG WINAPI factory_add(IClassFactory *self) { return 2; }
static ULONG WINAPI factory_release(IClassFactory *self) { return 1; }
static HRESULT WINAPI create(IClassFactory *self,IUnknown *outer,REFIID id,void **out)
{ return outer ? CLASS_E_NOAGGREGATION : query(id,out); }
static HRESULT WINAPI lock(IClassFactory *self,BOOL value) { return S_OK; }
static IClassFactoryVtbl factory_vtbl={factory_query,factory_add,factory_release,create,lock};
static IShellExtInitVtbl init_vtbl={init_query,init_add,init_release,initialize};
static IContextMenuVtbl menu_vtbl={menu_query,menu_add,menu_release,populate,invoke,get_string};

HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID id,void **out)
{
    for (UINT i=0;i<sizeof(fixture);i++)
        if (((BYTE *)clsid)[i]!=((BYTE *)&fixture)[i]) return CLASS_E_CLASSNOTAVAILABLE;
    init.lpVtbl=&init_vtbl;
    menu.lpVtbl=&menu_vtbl;
    factory.lpVtbl=&factory_vtbl;
    return factory_query(&factory,id,out);
}

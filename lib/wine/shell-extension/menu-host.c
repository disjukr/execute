/* A short-lived guest STA. Windows, menu handles, COM interfaces and PIDLs
 * never leave the guest. TrackPopupMenuEx is the existing menu transport. */
#define UNICODE
#define COBJMACROS
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shlobj.h>

static const IID shell_init={0x214e8,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID context_menu={0x214e4,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID data_object={0x10e,0,0,{0xc0,0,0,0,0,0,0,0x46}};

struct handler {
    IContextMenu *menu;
    UINT first, count;
};

static HRESULT selection(PCIDLIST_ABSOLUTE folder,UINT count,LPWSTR *items,IDataObject **data)
{
    PIDLIST_ABSOLUTE *ids=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*sizeof(*ids));
    PCUITEMID_CHILD *rel=HeapAlloc(GetProcessHeap(),0,count*sizeof(*rel));
    HRESULT hr=E_OUTOFMEMORY;
    if (ids && rel) {
        for (UINT i=0;i<count;i++) {
            hr=SHParseDisplayName(items[i],NULL,&ids[i],0,NULL);
            if (FAILED(hr)) goto done;
            rel[i]=ILFindLastID(ids[i]);
        }
        hr=SHCreateDataObject(folder,count,rel,NULL,&data_object,(void **)data);
    }
done:
    if (ids) {
        for (UINT i=0;i<count;i++) if (ids[i]) ILFree(ids[i]);
        HeapFree(GetProcessHeap(),0,ids);
    }
    if (rel) HeapFree(GetProcessHeap(),0,rel);
    return hr;
}

static void populate(struct handler *handler,LPCWSTR clsid,HMENU popup,UINT first,UINT flags,
                     PCIDLIST_ABSOLUTE folder,IDataObject *data,HKEY key)
{
    IShellExtInit *init=NULL;
    HRESULT hr=SHCoCreateInstance(clsid,NULL,NULL,&shell_init,(void **)&init);
    if (FAILED(hr)) return;
    hr=IShellExtInit_Initialize(init,data ? NULL : folder,data,key);
    IContextMenu *menu=NULL;
    if (SUCCEEDED(hr)) hr=IShellExtInit_QueryInterface(init,&context_menu,(void **)&menu);
    IShellExtInit_Release(init);
    if (FAILED(hr)) return;
    int start=GetMenuItemCount(popup);
    const UINT last=0xffff;
    hr=IContextMenu_QueryContextMenu(menu,popup,start,first,last,flags);
    const UINT count=HRESULT_CODE(hr);
    if (FAILED(hr) || !count || count>last-first+1) {
        while (GetMenuItemCount(popup)>start) if (!DeleteMenu(popup,start,MF_BYPOSITION)) break;
        IContextMenu_Release(menu);
        return;
    }
    handler->menu=menu;
    handler->first=first;
    handler->count=count;
}

static LRESULT CALLBACK procedure(HWND window,UINT msg,WPARAM w,LPARAM l)
{
    return DefWindowProcW(window,msg,w,l);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
        if (msg.message==WM_QUIT) return;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static HRESULT choose(HWND owner,int argc,LPWSTR *argv)
{
    /* Folder, ProgID, flags, handler CLSIDs, "--", selected absolute names. */
    int end=4;
    while (end<argc && argv[end][0]=='{') ++end;
    if (end==4 || end>=argc || argv[end][0]!='-' || argv[end][1]!='-' || argv[end][2]) return E_INVALIDARG;
    PIDLIST_ABSOLUTE folder=NULL;
    HRESULT hr=SHParseDisplayName(argv[1],NULL,&folder,0,NULL);
    if (FAILED(hr)) return hr;
    HKEY key=NULL;
    IDataObject *data=NULL;
    HMENU popup=NULL;
    struct handler *handlers=NULL;
    const UINT flags=argv[3][0]=='1' ? CMF_EXTENDEDVERBS : CMF_NORMAL;
    const UINT count=end-4;
    if (argc>end+1) {
        hr=selection(folder,argc-end-1,argv+end+1,&data);
        if (FAILED(hr)) goto done;
    }
    if (*argv[2]) RegOpenKeyExW(HKEY_CLASSES_ROOT,argv[2],0,KEY_READ,&key);
    handlers=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*sizeof(*handlers));
    popup=CreatePopupMenu();
    if (!handlers || !popup) { hr=E_OUTOFMEMORY; goto done; }
    UINT first=1;
    for (UINT i=0;i<count && first<=0xffff;i++) {
        populate(&handlers[i],argv[i+4],popup,first,flags,folder,data,key);
        first+=handlers[i].count;
    }
    hr=S_FALSE;
    if (first==1 || GetMenuItemCount(popup)<=0) goto done;
    pump();
    UINT choice=(UINT)TrackPopupMenuEx(popup,TPM_RETURNCMD|TPM_NONOTIFY,-1,-1,owner,NULL);
    if (choice) for (UINT i=0;i<count;i++) {
        struct handler *h=handlers+i;
        if (choice<h->first || choice-h->first>=h->count) continue;
        CMINVOKECOMMANDINFOEX info={0};
        info.cbSize=sizeof(info);
        info.fMask=CMIC_MASK_UNICODE;
        info.hwnd=owner;
        info.lpVerb=MAKEINTRESOURCEA(choice-h->first);
        info.lpVerbW=MAKEINTRESOURCEW(choice-h->first);
        info.lpDirectoryW=argv[1];
        info.nShow=SW_SHOWNORMAL;
        hr=IContextMenu_InvokeCommand(h->menu,(CMINVOKECOMMANDINFO *)&info);
        pump();
        break;
    }
done:
    if (popup) DestroyMenu(popup);
    if (handlers) {
        for (UINT i=0;i<count;i++) if (handlers[i].menu) IContextMenu_Release(handlers[i].menu);
        HeapFree(GetProcessHeap(),0,handlers);
    }
    if (key) RegCloseKey(key);
    if (data) IDataObject_Release(data);
    ILFree(folder);
    return hr;
}

void start(void)
{
    int argc=0;
    LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) ExitProcess(E_INVALIDARG);
    HRESULT hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        HINSTANCE instance=GetModuleHandleW(NULL);
        WNDCLASSW cls={.lpfnWndProc=procedure,.hInstance=instance,.lpszClassName=L"ExecuteShellMenu"};
        HWND owner=RegisterClassW(&cls) ? CreateWindowW(cls.lpszClassName,L"",WS_POPUP,0,0,1,1,
            NULL,NULL,instance,NULL) : NULL;
        hr=owner ? choose(owner,argc,argv) : E_FAIL;
        if (owner) DestroyWindow(owner);
        CoUninitialize();
    }
    LocalFree(argv);
    ExitProcess(hr);
}

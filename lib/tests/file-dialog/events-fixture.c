#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>

static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID events_iid={0x973510db,0x7d7f,0x452b,{0x89,0x75,0x74,0xa8,0x58,0x28,0xd3,0x54}};
static const GUID factory_iid={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID open_class={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID dialog_iid={0x42f85136,0xdb7e,0x439c,{0x85,0xf1,0xe4,0x07,0x5d,0x13,0x5f,0xc8}};
static const WCHAR first_file[]=L"C:\\Workspace\\Projects\\Blocked.txt";
static const WCHAR second_file[]=L"C:\\Workspace\\Projects\\日本어.txt";
static const HRESULT canceled=HRESULT_FROM_WIN32(ERROR_CANCELLED);

struct client {
    IFileDialogEvents iface;
    ULONG refs,calls;
    DWORD cookie;
    UINT id;
};
static struct client self,other,late;
static LONG phase;

static ULONG WINAPI retain(IFileDialogEvents *iface) { return ++((struct client *)iface)->refs; }
static ULONG WINAPI release(IFileDialogEvents *iface)
{
    struct client *sink=(struct client *)iface;
    if (!sink->refs) ExitProcess(40);
    return --sink->refs;
}
static HRESULT WINAPI query(IFileDialogEvents *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    const BYTE *key=(const BYTE *)iid,*unknown=(const BYTE *)&unknown_iid,*events=(const BYTE *)&events_iid;
    BOOL is_unknown=TRUE,is_events=TRUE;
    for (UINT i=0;i<sizeof(GUID);++i) {
        is_unknown&=key[i]==unknown[i];
        is_events&=key[i]==events[i];
    }
    if (!is_unknown && !is_events) return E_NOINTERFACE;
    *out=iface;
    retain(iface);
    return S_OK;
}
static void verify_item(IFileDialog *dlg,const WCHAR *expected,UINT code)
{
    IShellItem *item=NULL;
    LPWSTR path=NULL;
    if (IFileDialog_GetResult(dlg,&item)!=S_OK || !item ||
        IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&path)!=S_OK || !path) ExitProcess(code);
    for (UINT i=0;;i++) {
        if (path[i]!=expected[i]) ExitProcess(code);
        if (!expected[i]) break;
    }
    IShellItem_Release(item);
    if (!HeapFree(GetProcessHeap(),0,path)) ExitProcess(code);
}

static HRESULT WINAPI file_ok(IFileDialogEvents *iface,IFileDialog *dlg)
{
    struct client *sink=(struct client *)iface;
    ++sink->calls;
    if (IFileDialog_Show(dlg,NULL)!=E_UNEXPECTED) ExitProcess(38);
    if (sink->id==1) {
        if (phase!=0 || sink->refs!=3 || other.calls || late.calls) ExitProcess(30);
        verify_item(dlg,first_file,31);
        if (IFileDialog_Unadvise(dlg,sink->cookie)!=S_OK || sink->refs!=2 ||
            IFileDialog_Advise(dlg,&late.iface,&late.cookie)!=S_OK || !late.cookie) ExitProcess(32);
        phase=1;
        return S_FALSE;
    }
    if (sink->id==2) {
        if (phase==1) {
            verify_item(dlg,second_file,33);
            phase=2;
            return E_NOTIMPL; /* Allow sinks with optional handlers. */
        }
        if (phase!=3) ExitProcess(34);
        verify_item(dlg,first_file,35);
        if (IFileDialog_Close(dlg,canceled)!=S_OK) ExitProcess(36);
        phase=4;
        return S_OK;
    }
    if (phase!=2 || !other.calls) ExitProcess(37);
    verify_item(dlg,second_file,39);
    return S_OK;
}
static HRESULT WINAPI change_to(IFileDialogEvents *s,IFileDialog *d,IShellItem *item) {return E_NOTIMPL;}
static HRESULT WINAPI change(IFileDialogEvents *s,IFileDialog *d) {return E_NOTIMPL;}
static HRESULT WINAPI share(IFileDialogEvents *s,IFileDialog *d,IShellItem *i,FDE_SHAREVIOLATION_RESPONSE *x) {return E_NOTIMPL;}
static HRESULT WINAPI overwrite(IFileDialogEvents *s,IFileDialog *d,IShellItem *i,FDE_OVERWRITE_RESPONSE *x) {return E_NOTIMPL;}
static IFileDialogEventsVtbl callbacks={query,retain,release,file_ok,change_to,change,change,share,change,overwrite};
static struct client self={{&callbacks},1,0,0,1};
static struct client other={{&callbacks},1,0,0,2};
static struct client late={{&callbacks},1,0,0,3};

void start(void)
{
    IClassFactory *factory=NULL;
    IFileDialog *dlg=NULL;
    if (DllGetClassObject(&open_class,&factory_iid,(void **)&factory)!=S_OK || !factory ||
        IClassFactory_CreateInstance(factory,NULL,&dialog_iid,(void **)&dlg)!=S_OK || !dlg)
        ExitProcess(1);
    IClassFactory_Release(factory);
    DWORD invalid=123;
    if (IFileDialog_Advise(dlg,NULL,&invalid)!=E_INVALIDARG || invalid ||
        IFileDialog_Advise(dlg,&self.iface,NULL)!=E_INVALIDARG ||
        IFileDialog_Unadvise(dlg,0)!=E_INVALIDARG) ExitProcess(2);
    if (IFileDialog_Advise(dlg,&self.iface,&self.cookie)!=S_OK ||
        IFileDialog_Advise(dlg,&other.iface,&other.cookie)!=S_OK ||
        !self.cookie || self.cookie==other.cookie || self.refs!=2 || other.refs!=2)
        ExitProcess(3);
    if (IFileDialog_Show(dlg,NULL)!=S_OK || phase!=2 ||
        self.calls!=1 || other.calls!=1 || late.calls!=1 || self.refs!=1 || late.refs!=2 ||
        IFileDialog_Unadvise(dlg,self.cookie)!=E_INVALIDARG) ExitProcess(4);
    verify_item(dlg,second_file,5);
    IShellItem *item=(void *)1;
    if (IFileDialog_Show(dlg,NULL)!=canceled || phase!=2 ||
        IFileDialog_GetResult(dlg,&item)!=E_UNEXPECTED || item) ExitProcess(6);
    phase=3;
    if (IFileDialog_Show(dlg,NULL)!=canceled || phase!=4 || other.calls!=2 || late.calls!=1 ||
        IFileDialog_GetResult(dlg,&item)!=E_UNEXPECTED || item ||
        IFileDialog_Close(dlg,S_OK)!=E_UNEXPECTED) ExitProcess(7);
    if (IFileDialog_Unadvise(dlg,other.cookie)!=S_OK || other.refs!=1 ||
        IFileDialog_Release(dlg)!=0 || late.refs!=1) ExitProcess(8);
    ExitProcess(42);
}

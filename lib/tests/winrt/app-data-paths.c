#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <activation.h>
#include <roapi.h>
#include <winstring.h>

struct statics_vtable {
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *get_for_user)(IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *get_default)(IInspectable *,IInspectable **);
};
struct paths_vtable {
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *folders[9])(IInspectable *,HSTRING *);
};

static BOOL matches(HSTRING value,const WCHAR *expected)
{
    UINT32 size;
    const WCHAR *text=WindowsGetStringRawBuffer(value,&size);
    for (UINT32 i=0;i<size;++i)
        if (!expected[i] || expected[i]!=text[i]) return FALSE;
    return expected[size]==0;
}

void start(void)
{
    static const WCHAR name[]=L"Windows.Storage.AppDataPaths";
    static const IID statics_iid={0xd8eb2afe,0xa9d9,0x4b14,{0xb9,0x99,0xe3,0x92,0x13,0x79,0xd9,3}};
    static const IID paths_iid={0x7301d60a,0x79a2,0x48c9,{0x9e,0xc0,0x3f,0xda,9,0x2f,0x79,0xe1}};
    HSTRING string;
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED)) ||
        FAILED(WindowsCreateString(name,ARRAYSIZE(name)-1,&string))) ExitProcess(1);
    IInspectable *statics=NULL,*paths=NULL,*identity=NULL;
    if (FAILED(RoGetActivationFactory(string,&statics_iid,(void **)&statics)) || !statics) ExitProcess(2);
    WindowsDeleteString(string);
    const struct statics_vtable *sv=(const void *)statics->lpVtbl;
    if (FAILED(sv->get_default(statics,&paths)) || !paths) ExitProcess(3);
    if (FAILED(IInspectable_QueryInterface(paths,&paths_iid,(void **)&identity)) || identity!=paths) ExitProcess(4);
    IInspectable_Release(identity);
    const struct paths_vtable *pv=(const void *)paths->lpVtbl;
    HSTRING result=(HSTRING)1;
    const BOOL packaged=GetCommandLineW()[0]==L'P';
    HRESULT hr=pv->folders[6](paths,&result);
    if (packaged ? FAILED(hr) || !matches(result,L"D:\\Sandbox\\LocalState") : SUCCEEDED(hr) || result)
        ExitProcess(5);
    WindowsDeleteString(result);
    hr=pv->folders[8](paths,&result);
    if (packaged ? FAILED(hr) || !matches(result,L"D:\\Sandbox\\RoamingState") : SUCCEEDED(hr) || result)
        ExitProcess(6);
    WindowsDeleteString(result);
    result=(HSTRING)1;
    if (pv->folders[1](paths,&result)!=E_NOTIMPL || result) ExitProcess(7);
    identity=paths;
    if (sv->get_for_user(statics,NULL,&identity)!=E_INVALIDARG || identity) ExitProcess(8);
    IInspectable_Release(paths);
    IInspectable_Release(statics);
    RoUninitialize();
    ExitProcess(42);
}

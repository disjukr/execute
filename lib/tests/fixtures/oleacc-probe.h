#include <oleacc.h>

static IAccessible *acc_published;
static const GUID *acc_iid;
static LRESULT (WINAPI *acc_result)(REFIID,WPARAM,IUnknown *);
static LRESULT acc_last;

static void check_oleacc(HWND parent,HWND child,const WCHAR *title)
{
    HMODULE acc=LoadLibraryW(L"oleacc.dll"),base=GetModuleHandleW(L"combase.dll");
    HRESULT (WINAPI *init)(void *,DWORD)=(void *)required(base,"CoInitializeEx");
    void (WINAPI *uninit)(void)=(void *)required(base,"CoUninitialize");
    void (WINAPI *free_string)(BSTR)=(void *)required(GetModuleHandleW(L"oleaut32.dll"),"SysFreeString");
    HRESULT (WINAPI *create)(HWND,LONG,REFIID,void **)=(void *)required(acc,"CreateStdAccessibleObject");
    HRESULT (WINAPI *from)(HWND,DWORD,REFIID,void **)=(void *)required(acc,"AccessibleObjectFromWindow");
    HRESULT (WINAPI *window)(IAccessible *,HWND *)=(void *)required(acc,"WindowFromAccessibleObject");
    HRESULT (WINAPI *children)(IAccessible *,LONG,LONG,VARIANT *,LONG *)=(void *)required(acc,"AccessibleChildren");
    HRESULT (WINAPI *take)(LRESULT,REFIID,WPARAM,void **)=(void *)required(acc,"ObjectFromLresult");
    acc_result=(void *)required(acc,"LresultFromObject");
    acc_iid=(void *)required(acc,"IID_IAccessible");
    if (GetProcAddress(acc,MAKEINTRESOURCEA(11))!=(FARPROC)create ||
        GetProcAddress(acc,MAKEINTRESOURCEA(25))!=(FARPROC)acc_result ||
        GetProcAddress(acc,MAKEINTRESOURCEA(26))!=(FARPROC)take) ExitProcess(2185);
    HRESULT hr=init(NULL,COINIT_APARTMENTTHREADED);
    if (hr==RPC_E_CHANGED_MODE) hr=init(NULL,COINIT_MULTITHREADED);
    IAccessible *client,*received,*item;
    if (FAILED(hr) || create(parent,OBJID_CLIENT,acc_iid,(void **)&client)!=S_OK)
        ExitProcess(2180);
    VARIANT self={.vt=VT_I4},role,list[2];
    BSTR name=NULL;
    if (IAccessible_get_accRole(client,self,&role)!=S_OK || V_VT(&role)!=VT_I4 ||
        V_I4(&role)!=ROLE_SYSTEM_CLIENT || IAccessible_get_accName(client,self,&name)!=S_OK ||
        !name || lstrcmpW(name,title)) ExitProcess(2181);
    free_string(name);
    LONG n=0;
    HWND hwnd=NULL;
    if (children(client,0,2,list,&n)!=S_FALSE || n!=1 || V_VT(list)!=VT_DISPATCH ||
        IDispatch_QueryInterface(V_DISPATCH(list),acc_iid,(void **)&item)!=S_OK ||
        window(item,&hwnd)!=S_OK || hwnd!=child) ExitProcess(2182);
    IAccessible_Release(item);
    IDispatch_Release(V_DISPATCH(list));
    acc_published=client;
    if (from(parent,OBJID_CLIENT,acc_iid,(void **)&received)!=S_OK || received!=client ||
        acc_last<0xc000 || acc_last>0xffff) ExitProcess(2183);
    acc_published=NULL;
    IAccessible_Release(received);
    if (take(acc_last,acc_iid,0,(void **)&received)!=E_FAIL || received ||
        take(acc_last+0x10000,acc_iid,0,(void **)&received)!=E_FAIL ||
        acc_result(acc_iid,0,NULL)!=E_INVALIDARG || IAccessible_Release(client)) ExitProcess(2184);
    uninit();
    FreeLibrary(acc);
}

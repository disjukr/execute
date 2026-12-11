#include <roapi.h>

static void check_classic_core_window(HMODULE combase)
{
    static const IID statics_id={0x4d239005,0x3c2a,0x41b1,{0x90,0x22,0x53,0x6b,0xb9,0xcf,0x93,0xb1}};
    static const WCHAR name[]=L"Windows.UI.Core.CoreWindow";
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(combase,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(combase,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(combase,"WindowsGetStringRawBuffer");
    void (WINAPI *free_memory)(void *)=(void *)required(combase,"CoTaskMemFree");
    IInspectable *statics=NULL, *window=(void *)1;
    HSTRING cls, returned;
    if (make(name,ARRAYSIZE(name)-1,&cls) || activate(cls,&statics_id,(void **)&statics) || !statics)
        ExitProcess(451);
    drop(cls);
    HRESULT (WINAPI *get_window)(IInspectable *,IInspectable **)=(void *)((void **)statics->lpVtbl)[6];
    if (get_window(statics,&window) != S_OK || window || get_window(statics,NULL) != E_POINTER)
        ExitProcess(452);
    TrustLevel trust;
    IID *iids;
    ULONG count=0;
    if (statics->lpVtbl->GetIids(statics,&count,&iids) || count!=1 ||
        !InlineIsEqualGUID(iids,&statics_id) || statics->lpVtbl->GetTrustLevel(statics,&trust) ||
        trust!=BaseTrust || statics->lpVtbl->GetRuntimeClassName(statics,&returned))
        ExitProcess(453);
    UINT32 length;
    const WCHAR *text=raw(returned,&length);
    if (!text || length!=ARRAYSIZE(name)-1) ExitProcess(454);
    for (unsigned i=0;i<=length;i++) if (text[i]!=name[i]) ExitProcess(454);
    drop(returned);
    free_memory(iids);
    statics->lpVtbl->Release(statics);
}

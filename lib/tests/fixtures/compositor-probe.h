#include "composition-easing-probe.h"

static void check_compositor(HMODULE com)
{
    static const WCHAR name[]=L"Windows.UI.Composition.Compositor";
    static const IID main_id={0xb403ca50,0x7f8c,0x4e83,{0x98,0x5f,0xcc,0x45,6,0,0x36,0xd8}};
    static const IID close_id={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
    HRESULT (WINAPI *make)(const WCHAR *,UINT,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    HRESULT (WINAPI *activate)(HSTRING,IInspectable **)=(void *)required(com,"RoActivateInstance");
    void (WINAPI *free_ids)(void *)=(void *)required(com,"CoTaskMemFree");
    HSTRING classid;
    IInspectable *instance,*closable,*main,*value;
    IID *ids;
    ULONG count;
    if (FAILED(make(name,ARRAYSIZE(name)-1,&classid)) || FAILED(activate(classid,&instance)) ||
        !instance || FAILED(drop(classid))) ExitProcess(481);
    if (FAILED(instance->lpVtbl->QueryInterface(instance,&close_id,(void **)&closable)) ||
        FAILED(closable->lpVtbl->QueryInterface(closable,&main_id,(void **)&main)) ||
        FAILED(main->lpVtbl->GetIids(main,&count,&ids)) || count!=2 ||
        ids[0].Data1!=main_id.Data1 || ids[1].Data1!=close_id.Data1) ExitProcess(482);
    free_ids(ids);
    instance->lpVtbl->Release(instance);
    check_composition_easing(main);
    HRESULT (WINAPI *close)(IInspectable *)=(void *)((void **)closable->lpVtbl)[6];
    HRESULT (WINAPI *linear)(IInspectable *,IInspectable **)=(void *)((void **)main->lpVtbl)[17];
    value=main;
    if (FAILED(close(closable)) || FAILED(close(closable)) ||
        linear(main,&value)!=(HRESULT)0x80000013 || value) ExitProcess(483);
    closable->lpVtbl->Release(closable);
    if (main->lpVtbl->Release(main)) ExitProcess(484);
}

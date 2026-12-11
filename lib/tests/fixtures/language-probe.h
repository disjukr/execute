#include <roapi.h>

static void check_winrt_language(HMODULE com)
{
    static const IID factory_id={0x9b0252ac,0x0c27,0x44f8,{0xb7,0x92,0x97,0x93,0xfb,0x66,0xc6,0x3e}};
    static const IID direction_id={0x6a47e5b5,0xd94d,0x4886,{0xa4,0x04,0xa5,0xa5,0xb9,0xd5,0xb4,0x94}};
    static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const WCHAR name[]=L"Windows.Globalization.Language";
    static const struct {const WCHAR *input,*canonical,*script; UINT32 direction;} cases[]={
        {L"en-us",L"en-US",L"Latn",0},{L"ar-sa",L"ar-SA",L"Arab",1}
    };
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(com,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    HSTRING cls,tag;
    IInspectable *factory,*language;
    if (make(name,ARRAYSIZE(name)-1,&cls) || activate(cls,&factory_id,(void **)&factory) || !factory)
        ExitProcess(557);
    drop(cls);
    HRESULT (WINAPI *create)(IInspectable *,HSTRING,IInspectable **)=(void *)((void **)factory->lpVtbl)[6];
    if (make(L"test-tag",8,&tag) || create(factory,tag,&language)!=E_INVALIDARG ||
        create(factory,tag,NULL)!=E_POINTER) ExitProcess(558);
    drop(tag);
    const WCHAR embedded[]={L'e',L'n',L'-',L'U',L'S',0,L'x'};
    if (make(embedded,ARRAYSIZE(embedded),&tag) || create(factory,tag,&language)!=E_INVALIDARG)
        ExitProcess(558);
    drop(tag);

    for (unsigned i=0;i<ARRAYSIZE(cases);++i) {
        if (make(cases[i].input,5,&tag) || create(factory,tag,&language) || !language) ExitProcess(559);
        drop(tag);
        for (unsigned slot=6;slot<=9;++slot) {
            HRESULT (WINAPI *get)(IInspectable *,HSTRING *)=(void *)((void **)language->lpVtbl)[slot];
            UINT32 length;
            if (get(language,&tag)) ExitProcess(560);
            const WCHAR *text=raw(tag,&length);
            if (!text || !length) ExitProcess(560);
            const WCHAR *expected=slot==6 ? cases[i].canonical : slot==9 ? cases[i].script : NULL;
            if (expected) {
                if (length!=(slot==6 ? 5 : 4)) ExitProcess(560);
                for (unsigned j=0;j<=length;++j) if (text[j]!=expected[j]) ExitProcess(560);
            }
            drop(tag);
        }
        UINT32 direction=99;
        IInspectable *layout,*identity;
        if (language->lpVtbl->QueryInterface(language,&direction_id,(void **)&layout) || !layout ||
            layout->lpVtbl->QueryInterface(layout,&unknown_id,(void **)&identity) || identity!=language)
            ExitProcess(561);
        HRESULT (WINAPI *get_direction)(IInspectable *,UINT32 *)=(void *)((void **)layout->lpVtbl)[6];
        if (get_direction(layout,&direction) || direction!=cases[i].direction ||
            get_direction(layout,NULL)!=E_POINTER) ExitProcess(562);
        identity->lpVtbl->Release(identity);
        layout->lpVtbl->Release(layout);
        language->lpVtbl->Release(language);
    }
    factory->lpVtbl->Release(factory);
}

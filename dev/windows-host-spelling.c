/* Windows-host integration test for the installed spell-checking COM server.
 * The set of available dictionaries depends on the host language packs. */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>

struct factory;
struct factory_vtbl {
    IUnknownVtbl base;
    HRESULT (WINAPI *languages)(struct factory *,IEnumString **);
    HRESULT (WINAPI *supports)(struct factory *,LPCWSTR,BOOL *);
};
struct factory { const struct factory_vtbl *vtbl; };

void start(void)
{
    static const CLSID clsid={0x7ab36653,0x1796,0x484b,{0xbd,0xfa,0xe7,0x4f,0x1d,0xb7,0xc1,0xdc}};
    static const IID iid={0x8e018a9d,0x2415,0x4677,{0xbf,8,0x79,0x4e,0xa6,0x1f,0x94,0xbb}};
    struct factory *factory=NULL;
    IEnumString *languages=NULL;
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    if (CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)!=S_OK) ExitProcess(1);
    HRESULT hr=CoCreateInstance(&clsid,NULL,CLSCTX_INPROC_SERVER|CLSCTX_LOCAL_SERVER,&iid,(void **)&factory);
    if (FAILED(hr)) ExitProcess(hr);
    if (!factory || factory->vtbl->languages(factory,&languages)!=S_OK || !languages) ExitProcess(2);
    WCHAR *tag=NULL;
    ULONG count=0;
    hr=IEnumString_Next(languages,1,&tag,&count);
    if (!((hr==S_OK && count==1 && tag && *tag) || (hr==S_FALSE && !count))) ExitProcess(3);
    BOOL supported=2;
    hr=factory->vtbl->supports(factory,count ? tag : L"en-US",&supported);
    if (hr!=S_OK || (supported!=TRUE && supported!=FALSE) || (count && !supported)) ExitProcess(4);
    if (tag) CoTaskMemFree(tag);
    IEnumString_Release(languages);
    IUnknown_Release((IUnknown *)factory);
    if (CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MAINSTA) ExitProcess(5);
    CoUninitialize();
    ExitProcess(42);
}

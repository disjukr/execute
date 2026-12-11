#include <windows.h>
#include <dcomp.h>

static const IID visual_relative_size_iid =
    {0x2c4eef28,0x1bc0,0x4736,{0xb7,0xdd,0xb6,0x26,0x92,0xf9,0xbd,0x67}};

extern "C" void start(void)
{
    HMODULE dcomp=LoadLibraryW(L"dcomp.dll");
    auto create=(HRESULT (WINAPI *)(IUnknown *,REFIID,void **))
        GetProcAddress(dcomp,"DCompositionCreateDevice3");
    IDCompositionDesktopDevice *device=nullptr;
    if (!create || create(nullptr,__uuidof(IDCompositionDesktopDevice),(void **)&device)!=S_OK || !device)
        ExitProcess(1);
    IDCompositionVisual2 *visual=nullptr;
    if (device->CreateVisual(&visual)!=S_OK || !visual)
        ExitProcess(2);

    IUnknown *facet=nullptr,*public_identity=nullptr,*facet_identity=nullptr;
    if (visual->QueryInterface(visual_relative_size_iid,(void **)&facet)!=S_OK || !facet ||
        visual->QueryInterface(__uuidof(IUnknown),(void **)&public_identity)!=S_OK || !public_identity ||
        facet->QueryInterface(__uuidof(IUnknown),(void **)&facet_identity)!=S_OK ||
        facet_identity!=public_identity)
        ExitProcess(3);
    public_identity->Release();
    facet_identity->Release();
    visual->Release();

    using SetFactor=HRESULT (WINAPI *)(IUnknown *,float);
    /* The system's FrameworkUdk uses these absolute vtable slots. */
    auto vtable=*reinterpret_cast<const SetFactor **>(facet);
    SetFactor set_width=vtable[40], set_height=vtable[41];
    const union { DWORD bits; float value; } infinity={0x7f800000};
    if (!set_width || !set_height ||
        set_width(facet,0.5f)!=S_OK || set_height(facet,1.0f)!=S_OK ||
        set_width(facet,infinity.value)!=E_INVALIDARG ||
        set_height(facet,infinity.value)!=E_INVALIDARG ||
        set_width(facet,0.0f)!=S_OK || set_height(facet,0.0f)!=S_OK)
        ExitProcess(4);
    if (device->Commit()!=S_OK || facet->Release()!=0 || device->Release()!=0 || !FreeLibrary(dcomp))
        ExitProcess(5);
    ExitProcess(42);
}

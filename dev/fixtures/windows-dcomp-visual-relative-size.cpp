#include <windows.h>
#include <dcomp.h>

static const IID visual_relative_size_iid =
    {0x2c4eef28,0x1bc0,0x4736,{0xb7,0xdd,0xb6,0x26,0x92,0xf9,0xbd,0x67}};

static void check_batch_queries(HMODULE dcomp,IDCompositionDesktopDevice *device)
{
    const IID batch_iid={0x28d6ad3d,0xee2a,0x4bcd,{0x94,0x19,0x7d,0x54,0x80,0x04,0x35,0xb1}};
    const IID target_iid={0xeacdd04c,0x117e,0x4e17,{0x88,0xf4,0xd1,0xb1,0x2b,0x0e,0x3d,0x89}};
    IUnknown *partner=nullptr;
    if (device->QueryInterface(batch_iid,(void **)&partner)!=S_OK || !partner) ExitProcess(6);
    auto slots=*reinterpret_cast<void ***>(partner);
    using Query=HRESULT (WINAPI *)(IUnknown *,UINT *);
    auto submitted=reinterpret_cast<Query>(slots[45]),processed=reinterpret_cast<Query>(slots[46]);
    UINT first=0,last=0;
    if (submitted(partner,nullptr)!=E_INVALIDARG || processed(partner,nullptr)!=E_INVALIDARG ||
        submitted(partner,&first)!=S_OK || processed(partner,&last)!=S_OK || first!=last)
        ExitProcess(7);
    auto create_share=(HRESULT (WINAPI *)(HANDLE *))GetProcAddress(dcomp,MAKEINTRESOURCEA(1040));
    using Open=HRESULT (WINAPI *)(IUnknown *,HANDLE,REFIID,void **);
    HANDLE share=nullptr;
    IDCompositionTarget *target=nullptr;
    if (!create_share || create_share(&share)!=S_OK ||
        reinterpret_cast<Open>(slots[29])(partner,share,target_iid,(void **)&target)!=S_OK ||
        !target || !CloseHandle(share)) ExitProcess(8);
    const IID notification_iid={0x6b556968,0x2d25,0x11e2,{0x99,0xf6,0x8b,0xc3,0x60,0x88,0x70,0x9b}};
    IUnknown *notification=nullptr;
    if (device->QueryInterface(notification_iid,(void **)&notification)!=S_OK || !notification)
        ExitProcess(10);
    using SetCompletion=HRESULT (WINAPI *)(IUnknown *,HANDLE);
    auto set_completion=reinterpret_cast<SetCompletion>((*reinterpret_cast<void ***>(notification))[8]);
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr),alias=nullptr;
    if (!event || !DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&alias,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        set_completion(notification,alias)!=S_OK || !CloseHandle(alias) ||
        SUCCEEDED(set_completion(notification,alias)) || WaitForSingleObject(event,0)!=WAIT_TIMEOUT)
        ExitProcess(11);
    UINT next=0;
    if (device->Commit()!=S_OK || submitted(partner,&next)!=S_OK || next!=first+1 ||
        processed(partner,&last)!=S_OK || last!=next || WaitForSingleObject(event,0)!=WAIT_OBJECT_0)
        ExitProcess(9);
    if (!ResetEvent(event) || set_completion(notification,nullptr)!=S_OK || device->Commit()!=S_OK ||
        WaitForSingleObject(event,0)!=WAIT_TIMEOUT || !CloseHandle(event)) ExitProcess(12);
    notification->Release();
    target->Release();
    partner->Release();
}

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
    check_batch_queries(dcomp,device);
    if (device->Commit()!=S_OK || facet->Release()!=0 || device->Release()!=0 || !FreeLibrary(dcomp))
        ExitProcess(5);
    ExitProcess(42);
}

#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <dxgi1_6.h>
#include <dxcore.h>
#include <initguid.h>
#include <stddef.h>

__declspec(dllimport) HRESULT WINAPI ExecuteDxgiSetAdapter(DWORD low,LONG high,UINT kind);
static const GUID raw_data={0x8a91aace,0xef3d,0x4f74,{0x81,0x53,0x17,0x12,0x24,0x43,0xdd,0x09}};
static const GUID interface_data={0x8a91aacf,0xef3d,0x4f74,{0x81,0x53,0x17,0x12,0x24,0x43,0xdd,0x09}};
static void require(BOOL success,UINT code) { if(!success) ExitProcess(code); }

static DWORD read_word(const WCHAR *text)
{
    DWORD value=0;
    for(UINT i=0;i<8;++i)
    {
        WCHAR c=text[i];
        require((c>=L'0' && c<=L'9') || (c>=L'a' && c<=L'f'),60);
        value=(value<<4)+(DWORD)(c<=L'9' ? c-L'0' : c-L'a'+10);
    }
    return value;
}

static ULONG test_refs=1;
static ULONG WINAPI unknown_AddRef(IUnknown *object) { return ++test_refs; }
static ULONG WINAPI unknown_Release(IUnknown *object) { return --test_refs; }
static HRESULT WINAPI unknown_QI(IUnknown *object,REFIID iid,void **out)
{
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown)) return E_NOINTERFACE;
    *out=object;
    IUnknown_AddRef(object);
    return S_OK;
}
static const IUnknownVtbl unknown_vtable={unknown_QI,unknown_AddRef,unknown_Release};
static IUnknown reference={&unknown_vtable};

int memcmp(const void *a,const void *b,size_t n)
{
    const BYTE *x=a,*y=b;
    for(size_t i=0;i<n;++i) if(x[i]!=y[i]) return (int)x[i]-(int)y[i];
    return 0;
}
void *memset(void *a,int v,size_t n)
{
    BYTE *bytes=a;
    for(size_t i=0;i<n;++i) bytes[i]=(BYTE)v;
    return a;
}

static void private_store(IDXGIFactory1 *factory,IDXGIAdapter1 *adapter)
{
    DWORD data=0x81204569,read=0;
    UINT size=0;
    require(IDXGIFactory1_GetPrivateData(factory,&raw_data,&size,NULL)==DXGI_ERROR_NOT_FOUND && !size,72);
    require(IDXGIFactory1_SetPrivateData(factory,&raw_data,sizeof(data),&data)==S_OK,73);
    require(IDXGIFactory1_GetPrivateData(factory,&raw_data,&size,NULL)==S_OK && size==sizeof(data),74);
    size=1;
    require(IDXGIFactory1_GetPrivateData(factory,&raw_data,&size,&read)==DXGI_ERROR_MORE_DATA &&
            size==sizeof(data) && !read,75);
    require(IDXGIFactory1_GetPrivateData(factory,&raw_data,&size,&read)==S_OK && read==data,76);
    require(IDXGIFactory1_SetPrivateData(factory,&raw_data,0,NULL)==S_OK &&
            IDXGIFactory1_SetPrivateData(factory,&raw_data,0,NULL)==S_FALSE,77);
    require(IDXGIAdapter1_SetPrivateDataInterface(adapter,&interface_data,&reference)==S_OK && test_refs==2,78);
    IUnknown *result=NULL;
    size=sizeof(result);
    require(IDXGIAdapter1_GetPrivateData(adapter,&interface_data,&size,&result)==S_OK &&
            result==&reference && test_refs==3,79);
    IUnknown_Release(result);
    // The adapter retains the reference until its final Release.
    require(test_refs==2,80);
}

static void check_extended_adapter(IDXGIAdapter1 *adapter,const DXGI_ADAPTER_DESC1 *basic)
{
    IDXGIAdapter4 *adapter4;
    IDXGIAdapter3 *adapter3;
    IDXGIAdapter2 *adapter2;
    require(IDXGIAdapter1_QueryInterface(adapter,&IID_IDXGIAdapter4,(void **)&adapter4)==S_OK &&
            adapter4==(IDXGIAdapter4 *)adapter,100);
    require(IDXGIAdapter4_QueryInterface(adapter4,&IID_IDXGIAdapter3,(void **)&adapter3)==S_OK &&
            adapter3==(IDXGIAdapter3 *)adapter,101);
    require(IDXGIAdapter4_QueryInterface(adapter4,&IID_IDXGIAdapter2,(void **)&adapter2)==S_OK &&
            adapter2==(IDXGIAdapter2 *)adapter,102);
    DXGI_ADAPTER_DESC2 desc2;
    DXGI_ADAPTER_DESC3 desc3;
    require(IDXGIAdapter4_GetDesc3(adapter4,NULL)==E_INVALIDARG &&
            IDXGIAdapter2_GetDesc2(adapter2,NULL)==E_INVALIDARG,103);
    require(IDXGIAdapter2_GetDesc2(adapter2,&desc2)==S_OK &&
            IDXGIAdapter4_GetDesc3(adapter4,&desc3)==S_OK &&
            !memcmp(basic,&desc2,offsetof(DXGI_ADAPTER_DESC2,GraphicsPreemptionGranularity)) &&
            !memcmp(basic,&desc3,offsetof(DXGI_ADAPTER_DESC3,GraphicsPreemptionGranularity)) &&
            !desc2.GraphicsPreemptionGranularity && !desc2.ComputePreemptionGranularity &&
            !desc3.GraphicsPreemptionGranularity && !desc3.ComputePreemptionGranularity,104);
    DXGI_QUERY_VIDEO_MEMORY_INFO memory={11,12,13,14};
    DWORD cookie=1234;
    HANDLE event=(HANDLE)(UINT_PTR)1;
    require(IDXGIAdapter3_QueryVideoMemoryInfo(adapter3,0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&memory)==DXGI_ERROR_UNSUPPORTED &&
            memory.Budget==11 && memory.CurrentUsage==12 && memory.AvailableForReservation==13 &&
            memory.CurrentReservation==14 &&
            IDXGIAdapter3_SetVideoMemoryReservation(adapter3,0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,4096)==DXGI_ERROR_UNSUPPORTED,105);
    require(IDXGIAdapter3_RegisterVideoMemoryBudgetChangeNotificationEvent(adapter3,event,&cookie)==DXGI_ERROR_UNSUPPORTED &&
            cookie==1234 &&
            IDXGIAdapter3_RegisterHardwareContentProtectionTeardownStatusEvent(adapter3,event,&cookie)==DXGI_ERROR_UNSUPPORTED &&
            cookie==1234,106);
    IDXCoreAdapter *core;
    require(IDXGIAdapter1_QueryInterface(adapter,&IID_IDXCoreAdapter,(void **)&core)==S_OK &&
            IDXCoreAdapter_IsValid(core),122);
    IUnknown *identity;
    require(IDXCoreAdapter_QueryInterface(core,&IID_IUnknown,(void **)&identity)==S_OK &&
            identity==(IUnknown *)adapter,123);
    IUnknown_Release(identity);
    LUID luid;
    size_t bytes=0;
    require(IDXCoreAdapter_IsPropertySupported(core,InstanceLuid) &&
            IDXCoreAdapter_GetPropertySize(core,InstanceLuid,&bytes)==S_OK && bytes==sizeof(luid) &&
            IDXCoreAdapter_GetProperty(core,InstanceLuid,bytes-1,&luid)==E_INVALIDARG &&
            IDXCoreAdapter_GetProperty(core,InstanceLuid,bytes,&luid)==S_OK &&
            luid.LowPart==basic->AdapterLuid.LowPart && luid.HighPart==basic->AdapterLuid.HighPart,124);
    char description[64];
    require(IDXCoreAdapter_GetPropertySize(core,DriverDescription,&bytes)==S_OK && bytes<=sizeof(description) &&
            IDXCoreAdapter_GetProperty(core,DriverDescription,bytes,description)==S_OK &&
            description[bytes-1]==0,125);
    for (size_t i=0;i<bytes;++i) require(description[i]==basic->Description[i],126);
    DWORD kmd=1000;
    require(!IDXCoreAdapter_IsPropertySupported(core,KmdModelVersion) &&
            IDXCoreAdapter_GetProperty(core,KmdModelVersion,sizeof(kmd),&kmd)==DXGI_ERROR_UNSUPPORTED &&
            kmd==1000,127);
    BYTE hardware=123;
    if (basic->Flags&DXGI_ADAPTER_FLAG_SOFTWARE)
        require(IDXCoreAdapter_IsPropertySupported(core,IsHardware) &&
                IDXCoreAdapter_GetProperty(core,IsHardware,sizeof(hardware),&hardware)==S_OK && !hardware,128);
    else
        require(!IDXCoreAdapter_IsPropertySupported(core,IsHardware) &&
                IDXCoreAdapter_GetProperty(core,IsHardware,sizeof(hardware),&hardware)==DXGI_ERROR_UNSUPPORTED &&
                hardware==123,129);
    IDXCoreAdapter_Release(core);
    IDXGIAdapter2_Release(adapter2);
    IDXGIAdapter3_Release(adapter3);
    IDXGIAdapter4_Release(adapter4);
}

void start(void)
{
#ifdef TEST_DXGI_RUNTIME
    const unsigned kind=GetCommandLineW()[0]-L'0';
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter=(void *)1;
    require(CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory)==S_OK,111);
    IDXGIFactory4 *second=NULL;
    require(CreateDXGIFactory2(0,&IID_IDXGIFactory4,(void **)&second)==S_OK &&
            IDXGIFactory4_IsCurrent(second) && !IDXGIFactory4_GetCreationFlags(second) &&
            !IDXGIFactory4_IsWindowedStereoEnabled(second),117);
    IDXGIAdapter1 *by_luid=(void *)1;
    const IID native_private_adapter={0x7abb6563,0x02bc,0x47c4,{0x8e,0xf9,0xac,0xc4,0x79,0x5e,0xdb,0xcf}};
    require(IDXGIFactory4_EnumAdapterByLuid(second, ((LUID){1,1}),
            &IID_IDXGIAdapter1, (void **)&by_luid)==DXGI_ERROR_NOT_FOUND && !by_luid,118);
    if (kind)
    {
        require(IDXGIFactory4_EnumAdapterByLuid(second, ((LUID){1,0}),
                &IID_IDXGIAdapter1, (void **)&by_luid)==S_OK,119);
        IDXGIAdapter1_Release(by_luid);
        require(IDXGIFactory4_EnumAdapterByLuid(second, ((LUID){1,0}),
                &native_private_adapter, (void **)&by_luid)==E_NOINTERFACE && !by_luid,120);
    }
    require(IDXGIFactory4_EnumWarpAdapter(second,&IID_IDXGIAdapter1,(void **)&by_luid)==
            DXGI_ERROR_NOT_FOUND && !by_luid && IDXGIFactory4_Release(second)==0,121);
    if (!kind)
        require(IDXGIFactory1_EnumAdapters1(factory,0,&adapter)==DXGI_ERROR_NOT_FOUND && !adapter,112);
    else
    {
        DXGI_ADAPTER_DESC1 desc;
        require(IDXGIFactory1_EnumAdapters1(factory,0,&adapter)==S_OK,113);
        require(IDXGIAdapter1_GetDesc1(adapter,&desc)==S_OK && desc.AdapterLuid.LowPart==1 &&
                !desc.AdapterLuid.HighPart && desc.Flags==(kind==2 ? DXGI_ADAPTER_FLAG_SOFTWARE : 0),114);
        check_extended_adapter(adapter,&desc);
        require(IDXGIAdapter1_Release(adapter)==0,115);
    }
    require(IDXGIFactory1_Release(factory)==0,116);
#else
    const WCHAR *args=GetCommandLineW();
    DWORD low=read_word(args),high=read_word(args+8),kind=read_word(args+16);
    require(kind==1 || kind==2,59);
    IDXGIFactory1 *factory=(IDXGIFactory1 *)1;
    require(CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory)==DXGI_ERROR_UNSUPPORTED && !factory,61);
    require(ExecuteDxgiSetAdapter(0,0,kind)==E_INVALIDARG && ExecuteDxgiSetAdapter(low,(LONG)high,kind)==S_OK,62);
    require(CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory)==S_OK && factory &&
            IDXGIFactory1_IsCurrent(factory),63);
    IDXGIFactory *plain;
    IDXGIFactory1 *legacy_extended=(IDXGIFactory1 *)1;
    require(CreateDXGIFactory(&IID_IDXGIFactory,(void **)&plain)==S_OK &&
            IDXGIFactory_QueryInterface(plain,&IID_IDXGIFactory1,(void **)&legacy_extended)==E_NOINTERFACE &&
            !legacy_extended,64);
    require(IDXGIFactory_Release(plain)==0,65);
    IDXGIFactory7 *extended=NULL;
    require(CreateDXGIFactory1(&IID_IDXGIFactory7,(void **)&extended)==S_OK &&
            IDXGIFactory7_IsCurrent(extended),67);
    BOOL tearing=TRUE;
    require(IDXGIFactory7_CheckFeatureSupport(extended,DXGI_FEATURE_PRESENT_ALLOW_TEARING,
            &tearing,sizeof(tearing))==S_OK && !tearing,131);
    IDXGIAdapter1 *preferred=NULL;
    require(IDXGIFactory7_EnumAdapterByGpuPreference(extended,0,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            &IID_IDXGIAdapter1,(void **)&preferred)==S_OK && preferred,132);
    IDXGIAdapter1_Release(preferred);

    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE observer=NULL;
    DWORD active=0,removed=0,rejected=1;
    require(event && DuplicateHandle((HANDLE)(LONG_PTR)-1,event,(HANDLE)(LONG_PTR)-1,&observer,
            0,FALSE,DUPLICATE_SAME_ACCESS),133);
    require(IDXGIFactory7_RegisterAdaptersChangedEvent(extended,NULL,&rejected)==DXGI_ERROR_INVALID_CALL &&
            rejected==1,134);
    require(IDXGIFactory7_RegisterAdaptersChangedEvent(extended,event,&active)==S_OK && active &&
            IDXGIFactory7_RegisterAdaptersChangedEvent(extended,event,&removed)==S_OK && removed!=active,135);
    require(IDXGIFactory7_UnregisterAdaptersChangedEvent(extended,removed)==S_OK &&
            IDXGIFactory7_UnregisterAdaptersChangedEvent(extended,removed)==DXGI_ERROR_NOT_FOUND &&
            CloseHandle(event) && ExecuteDxgiSetAdapter(low,(LONG)high,kind)==S_OK &&
            IDXGIFactory7_IsCurrent(extended) && WaitForSingleObject(observer,0)==WAIT_TIMEOUT,136);
    IUnknown *unknown;
    require(IDXGIFactory1_QueryInterface(factory,&IID_IUnknown,(void **)&unknown)==S_OK &&
            unknown==(IUnknown *)factory,68);
    IUnknown_Release(unknown);
    IDXGIAdapter1 *adapter=NULL,*absent=(IDXGIAdapter1 *)1;
    require(IDXGIFactory1_EnumAdapters1(factory,0,&adapter)==S_OK && adapter &&
            IDXGIFactory1_EnumAdapters1(factory,1,&absent)==DXGI_ERROR_NOT_FOUND && !absent,69);
    IDXGIFactory1 *parent;
    require(IDXGIAdapter1_GetParent(adapter,&IID_IDXGIFactory1,(void **)&parent)==S_OK && parent==factory,70);
    IDXGIFactory1_Release(parent);
    require(IDXGIAdapter1_QueryInterface(adapter,&IID_IUnknown,(void **)&unknown)==S_OK &&
            unknown==(IUnknown *)adapter,71);
    IUnknown_Release(unknown);
    private_store(factory,adapter);
    DXGI_ADAPTER_DESC1 desc;
    require(IDXGIAdapter1_GetDesc1(adapter,&desc)==S_OK && desc.AdapterLuid.LowPart==low &&
            (DWORD)desc.AdapterLuid.HighPart==high && desc.Description[0]==L'E' &&
            desc.Flags==(kind==2 ? DXGI_ADAPTER_FLAG_SOFTWARE : 0),81);
    require(!desc.VendorId && !desc.DeviceId && !desc.SubSysId && !desc.Revision &&
            !desc.DedicatedVideoMemory && !desc.DedicatedSystemMemory && !desc.SharedSystemMemory,82);
    check_extended_adapter(adapter,&desc);
    DXGI_ADAPTER_DESC base;
    require(IDXGIAdapter1_GetDesc(adapter,&base)==S_OK && base.AdapterLuid.LowPart==low,83);
    IDXGIOutput *output=(IDXGIOutput *)1;
    require(IDXGIAdapter1_EnumOutputs(adapter,0,&output)==DXGI_ERROR_NOT_FOUND && !output,84);
    LARGE_INTEGER version={.QuadPart=123};
    require(IDXGIAdapter1_CheckInterfaceSupport(adapter,&IID_IDXGIDevice,&version)==DXGI_ERROR_UNSUPPORTED &&
            version.QuadPart==123,85);
    IDXGISwapChain *chain=(IDXGISwapChain *)1;
    require(IDXGIFactory1_CreateSwapChain(factory,NULL,NULL,&chain)==DXGI_ERROR_UNSUPPORTED && !chain,86);
    require(ExecuteDxgiSetAdapter(0,0,0)==S_OK && !IDXGIFactory1_IsCurrent(factory),87);
    require(!IDXGIFactory7_IsCurrent(extended) && WaitForSingleObject(observer,0)==WAIT_OBJECT_0 &&
            ResetEvent(observer),137);
    require(IDXGIFactory7_Release(extended)==0 &&
            ExecuteDxgiSetAdapter(low,(LONG)high,kind)==S_OK &&
            WaitForSingleObject(observer,0)==WAIT_TIMEOUT && CloseHandle(observer),138);
    require(ExecuteDxgiSetAdapter(0,0,0)==S_OK,139);
    IDXCoreAdapter *stale;
    require(IDXGIAdapter1_QueryInterface(adapter,&IID_IDXCoreAdapter,(void **)&stale)==S_OK &&
            !IDXCoreAdapter_IsValid(stale),130);
    IDXCoreAdapter_Release(stale);
    IDXGIFactory4 *factory4=NULL;
    require(IDXGIFactory1_QueryInterface(factory,&IID_IDXGIFactory4,(void **)&factory4)==S_OK,94);
    IDXGIAdapter1 *from_snapshot=NULL;
    require(IDXGIFactory4_EnumAdapterByLuid(factory4,desc.AdapterLuid,
            &IID_IDXGIAdapter1,(void **)&from_snapshot)==S_OK,95);
    IDXGIAdapter1_Release(from_snapshot);
    IDXGIFactory4_Release(factory4);
    require(IDXGIFactory1_Release(factory)==1,88); /* adapter owns the factory */
    require(IDXGIAdapter1_GetDesc1(adapter,&desc)==S_OK && desc.AdapterLuid.LowPart==low,89);
    require(IDXGIAdapter1_Release(adapter)==0 && test_refs==1,90);
    require(CreateDXGIFactory1(&IID_IDXGIFactory1,(void **)&factory)==DXGI_ERROR_UNSUPPORTED && !factory,91);
#endif
    ExitProcess(42);
}

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../../../process/warp-kmt-abi.h"

typedef LONG (WINAPI *kmt_operation)(void *);

struct adapter {
    UINT handle;
    LUID luid;
    UINT sources,precise;
};
struct adapter_list { UINT count; struct adapter *entries; };
struct device { UINT adapter,padding,flags,device; BYTE legacy[48]; };
struct context { UINT device,node,affinity,flags; void *data; UINT size,hint,context,padding; };
struct query { UINT handle,type; void *data; UINT size; };

static kmt_operation require(HMODULE module,const char *name)
{
    kmt_operation call=(void *)GetProcAddress(module,name);
    if (!call) ExitProcess(2);
    return call;
}

#include "warp-display.h"
#include "warp-fence-probe.h"
#include "warp-allocation.h"
#include "warp-submit-probe.h"

void start_warp_kmt(void)
{
    HMODULE driver=LoadLibraryW(L"d3d10warp.dll");
    if (!driver || !GetProcAddress(driver,"OpenAdapter10_2")) ExitProcess(3);
    HMODULE win32u=LoadLibraryW(L"win32u.dll");
    if (!win32u) ExitProcess(4);
    kmt_operation enumerate=require(win32u,"NtGdiDdDDIEnumAdapters2");
    kmt_operation open=require(win32u,"NtGdiDdDDIOpenAdapterFromLuid");
    kmt_operation close=require(win32u,"NtGdiDdDDICloseAdapter");
    kmt_operation query=require(win32u,"NtGdiDdDDIQueryAdapterInfo");
    kmt_operation create_device=require(win32u,"NtGdiDdDDICreateDevice");
    kmt_operation destroy_device=require(win32u,"NtGdiDdDDIDestroyDevice");
    kmt_operation create_context=require(win32u,"NtGdiDdDDICreateContextVirtual");
    kmt_operation destroy_context=require(win32u,"NtGdiDdDDIDestroyContext");

    struct adapter_list list={0};
    if (enumerate(&list) || list.count!=34) ExitProcess(5);
    struct adapter adapter={0};
    list=(struct adapter_list){1,&adapter};
    if (enumerate(&list) || list.count!=1 || !adapter.handle || adapter.sources ||
        adapter.luid.LowPart!=EXECUTE_WARP_LUID || adapter.luid.HighPart) ExitProcess(6);

    struct execute_warp_open_adapter opened={adapter.luid.LowPart,adapter.luid.HighPart,0};
    if (open(&opened) || opened.handle==adapter.handle || !opened.handle) ExitProcess(7);
    const LONG invalid_handle=(LONG)0xc0000008;
    if (close(&adapter.handle) || close(&adapter.handle)!=invalid_handle) ExitProcess(8);
    check_warp_display(opened.handle,adapter.handle);
    UINT caps[3]={0};
    struct query information={opened.handle,0,caps,sizeof(caps)};
    if (query(&information) || caps[0]!=2 || caps[1]!=0x3200 || caps[2]!=1) ExitProcess(9);
    static WCHAR description[4096];
    static const WCHAR expected[]=L"Microsoft Basic Render Driver";
    for (UINT render=0;render<2;++render) {
        UINT version=0;
        struct query q={opened.handle,render ? 56 : 13,&version,sizeof(version)};
        if (query(&q) || version!=3200) ExitProcess(81);
        q.size=8;
        if (query(&q)!=(LONG)0xc000000d || version!=3200) ExitProcess(82);
        description[0]=description[4095]=0x5555;
        q=(struct query){opened.handle,render ? 66 : 65,description,520};
        if (query(&q)!=(LONG)0xc000000d || description[0]!=0x5555) ExitProcess(83);
        q.size=sizeof(description);
        if (query(&q) || description[4095]) ExitProcess(84);
        for (UINT i=0;i<ARRAYSIZE(expected);i++)
            if (description[i]!=expected[i]) ExitProcess(85);
    }
    BOOL updating=TRUE;
    information=(struct query){opened.handle,11,&updating,sizeof(updating)};
    if (query(&information) || updating) ExitProcess(33);
    information.size--;
    if (query(&information)!=(LONG)0xc000000d || updating) ExitProcess(34);
    static const WCHAR warp_name[]=L"d3d10warp.dll";
    struct { UINT version; WCHAR path[MAX_PATH]; } umd;
    information=(struct query){opened.handle,1,&umd,sizeof(umd)};
    for (umd.version=0;umd.version<4;umd.version++) {
        umd.path[0]=0;
        if (query(&information)) ExitProcess(35);
        for (unsigned i=0;i<ARRAYSIZE(warp_name);i++)
            if (umd.path[i]!=warp_name[i]) ExitProcess(36);
    }
    if (query(&information)!=(LONG)0xc000000d) ExitProcess(37);
    information=(struct query){opened.handle,17,caps,sizeof(caps)}; /* WDDM 1.2 scheduler and display capabilities. */
    if (query(&information) || caps[0] || caps[1] || caps[2]) ExitProcess(10);
    UINT64 driver_version=0;
    information=(struct query){opened.handle,18,&driver_version,sizeof(driver_version)};
    if (query(&information) || !driver_version) ExitProcess(17);
    UINT display_caps=~0u;
    information=(struct query){opened.handle,22,&display_caps,sizeof(display_caps)};
    if (query(&information) || display_caps) ExitProcess(18);
    display_caps=~0u;
    information.type=24;
    if (query(&information) || display_caps) ExitProcess(103);
    display_caps=~0u;
    information.type=77;
    if (query(&information) || display_caps) ExitProcess(104);
    information.type=15;
    if (query(&information) || display_caps!=5) ExitProcess(105);
    display_caps=~0u;
    information.type=57;
    if (query(&information) || display_caps!=5) ExitProcess(106);
    WORD node[39]={2};
    struct query metadata={opened.handle,25,node,sizeof(node)};
    if (query(&metadata) || node[0]!=2 || node[2]!=1 || node[38]!=0x100) ExitProcess(86);
    static const WCHAR node_name[]=L"3DNode02";
    for (UINT i=0;i<ARRAYSIZE(node_name);++i)
        if (node[4+i]!=node_name[i]) ExitProcess(87);
    node[0]=18;
    if (query(&metadata) || node[10]!='1' || node[11]!='2') ExitProcess(88);
    node[0]=19;
    if (query(&metadata)!=(LONG)0xc000000d || node[0]!=19) ExitProcess(89);
    node[0]=0;
    node[1]=1;
    if (query(&metadata)!=(LONG)0xc000000d) ExitProcess(90);
    node[1]=0;
    metadata.size=80;
    if (query(&metadata)!=(LONG)0xc000000d) ExitProcess(91);
    UINT xbox=~0u;
    metadata=(struct query){opened.handle,27,&xbox,sizeof(xbox)};
    if (query(&metadata) || xbox) ExitProcess(92);
    WCHAR guid[40];
    information=(struct query){opened.handle,60,guid,sizeof(guid)};
    if (query(&information) || guid[0]!='{' || guid[37]!='}' || guid[38] || guid[39])
        ExitProcess(29);
    BYTE secure_container=0x5a;
    information=(struct query){opened.handle,68,&secure_container,sizeof(secure_container)};
    if (query(&information) || secure_container) ExitProcess(30);
    UINT cross_adapter_tier=~0u;
    information=(struct query){opened.handle,76,&cross_adapter_tier,sizeof(cross_adapter_tier)};
    if (query(&information) || cross_adapter_tier) ExitProcess(31);
    information.size--;
    if (query(&information)!=(LONG)0xc000000d) ExitProcess(32);

    static struct {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        BYTE fields[0x808-sizeof(DISPLAYCONFIG_DEVICE_INFO_HEADER)];
    } display={.header={
        .type=(DISPLAYCONFIG_DEVICE_INFO_TYPE)-21,
        .size=0x808,
        .adapterId={EXECUTE_WARP_LUID,0},
        .id=~0u,
    }};
    HMODULE user=LoadLibraryW(L"user32.dll");
    if (!user || require(user,"DisplayConfigGetDeviceInfo")(&display) ||
        display.fields[4]!=0x14 || display.fields[5]!=0x14 ||
        display.fields[8]!=0x8c || display.fields[28]!='M') ExitProcess(11);
    kmt_operation open_by_name=require(win32u,"NtGdiDdDDIOpenAdapterFromDeviceName");
    struct { const WCHAR *name; UINT handle; LUID luid; } named={
        (const WCHAR *)(display.fields+0x11c),0,{0},
    };
    if (open_by_name(&named) || named.luid.LowPart!=EXECUTE_WARP_LUID ||
        !named.handle || named.handle==opened.handle || close(&named.handle)) ExitProcess(20);
    named.name=L"\\\\?\\missing";
    if (open_by_name(&named)!=(LONG)0xc000000d) ExitProcess(21);
    struct { UINT adapter,source; void *modes; UINT count; } modes={opened.handle,0,NULL,0};
    if (require(win32u,"NtGdiDdDDIGetDisplayModeList")(&modes)!=(LONG)0xc00000bb)
        ExitProcess(22);
    UINT blank[]={opened.handle,0,~0u};
    if (require(win32u,"NtGdiDdDDIWaitForVerticalBlankEvent")(blank)!=(LONG)0xc00000bb)
        ExitProcess(23);

    struct device device={.adapter=opened.handle,.flags=2};
    if (create_device(&device) || !device.device || device.device==opened.handle) ExitProcess(12);
    check_warp_allocation(win32u,device.device,opened.handle,0x43);
    /* DComp sets NonSecure and RestrictSharedAccess on its NT resources. */
    check_warp_allocation(win32u,device.device,opened.handle,0x57);
    kmt_operation escape=require(win32u,"NtGdiDdDDIEscape");
    UINT private_data[]={3,0,0,0};
    struct { UINT adapter,device,type,flags; void *data; UINT size,context; }
        packet={opened.handle,device.device,0,0,private_data,2*sizeof(UINT),0};
    if (escape(&packet) || private_data[0]!=3 || private_data[1]!=2) ExitProcess(38);
    private_data[0]=1;
    packet.size=sizeof(private_data);
    if (escape(&packet) || private_data[0]!=1 || private_data[1] || private_data[2]!=2 || private_data[3]!=1)
        ExitProcess(39);
    packet.adapter=adapter.handle;
    if (escape(&packet)!=invalid_handle) ExitProcess(40);
    packet.adapter=opened.handle;
    private_data[0]=2;
    if (escape(&packet)!=(LONG)0xc00000bb) ExitProcess(41);
    kmt_operation get_state=require(win32u,"NtGdiDdDDIGetDeviceState");
    UINT state[]={device.device,1,0};
    if (get_state(state) || state[2]!=1) ExitProcess(24);
    state[1]=3;
    if (get_state(state) || state[2]) ExitProcess(25);
    kmt_operation queued=require(win32u,"NtGdiDdDDISetQueuedLimit");
    UINT limit[]={device.device,1,16};
    if (queued(limit)) ExitProcess(60);
    limit[1]=2;
    limit[2]=0;
    if (queued(limit) || limit[2]!=16) ExitProcess(61);
    limit[1]=3;
    if (queued(limit)!=(LONG)0xc000000d) ExitProcess(62);
    struct { UINT device; const UINT *types,*sources; UINT count; } owners={device.device,NULL,NULL,0};
    kmt_operation set_owners=require(win32u,"NtGdiDdDDISetVidPnSourceOwner");
    if (set_owners(&owners)) ExitProcess(26);
    const UINT source=0, exclusive=2;
    owners.types=&exclusive;
    owners.sources=&source;
    owners.count=1;
    if (set_owners(&owners)!=(LONG)0xc00000bb) ExitProcess(27);
    UINT no_display_request[8]={device.device};
    if (require(win32u,"NtGdiDdDDISetDisplayMode")(no_display_request)!=(LONG)0xc00000bb ||
        require(win32u,"NtGdiDdDDISetGammaRamp")(no_display_request)!=(LONG)0xc00000bb)
        ExitProcess(28);
    BYTE data[62]={0};
    struct context context={.device=device.device,.node=13,.affinity=1,.data=data,
                            .size=sizeof(data),.hint=16};
    if (create_context(&context) || !context.context || context.context==device.device) ExitProcess(13);
    if (destroy_context(&context.context) || destroy_context(&context.context)!=invalid_handle)
        ExitProcess(14);
    kmt_operation create_paging_queue=require(win32u,"NtGdiDdDDICreatePagingQueue");
    kmt_operation destroy_paging_queue=require(win32u,"NtGdiDdDDIDestroyPagingQueue");
    struct { UINT device; INT priority; UINT queue,sync; const UINT64 *value; UINT adapter; }
        paging={.device=device.device};
    MEMORY_BASIC_INFORMATION fence_info;
    if (create_paging_queue(&paging) || !paging.queue || !paging.sync || paging.queue==paging.sync ||
        !paging.value || *paging.value || !VirtualQuery(paging.value,&fence_info,sizeof(fence_info)) ||
        fence_info.State!=MEM_COMMIT || fence_info.Protect!=PAGE_READONLY) ExitProcess(60);
    DWORD old_protect;
    if (VirtualProtect((void *)paging.value,sizeof(*paging.value),PAGE_READWRITE,&old_protect) ||
        VirtualProtect((void *)paging.value,sizeof(*paging.value),PAGE_WRITECOPY,&old_protect))
        ExitProcess(61);
    if (destroy_paging_queue(&paging.sync)!=invalid_handle ||
        destroy_paging_queue(&paging.queue) || destroy_paging_queue(&paging.queue)!=invalid_handle ||
        !VirtualQuery(paging.value,&fence_info,sizeof(fence_info)) || fence_info.State!=MEM_FREE)
        ExitProcess(62);
    paging.priority=2;
    if (create_paging_queue(&paging)!=(LONG)0xc000000d) ExitProcess(63);
    paging.priority=-1;
    if (create_paging_queue(&paging) || !paging.value || *paging.value) ExitProcess(64);
    context.node=2;
    context.hint=11; /* D3DKMT_CLIENTHINT_DX11, used by native WARP. */
    UINT64 cpu_address=0,context_length=8;
    UINT64 *context_outputs[]={&cpu_address,&context_length};
    context.data=context_outputs;
    context.size=sizeof(context_outputs);
    if (create_context(&context) || !context.context || !cpu_address || context_length!=0x1000 ||
        !VirtualQuery((void *)cpu_address,&fence_info,sizeof(fence_info)) ||
        fence_info.State!=MEM_COMMIT || fence_info.Protect!=PAGE_READWRITE ||
        *(UINT64 *)cpu_address) ExitProcess(66);
    UINT64 registration[]={7,(UINT64)&context,cpu_address,context_length,0,0};
    packet.data=registration;
    packet.size=sizeof(registration);
    packet.context=context.context;
    if (escape(&packet) || registration[5]!=0x1000) ExitProcess(67);
    registration[2]=(UINT64)paging.value;
    if (escape(&packet)!=(LONG)0xc000000d) ExitProcess(68);
    registration[2]=cpu_address;
    packet.context=paging.queue;
    if (escape(&packet)!=invalid_handle) ExitProcess(69);
    UINT64 activation[]={0,(UINT64)&device,cpu_address,context_length,0,0,0};
    packet.data=activation;
    packet.size=sizeof(activation);
    packet.context=0;
    if (escape(&packet) || activation[3]!=0x100001000ULL || activation[2]!=cpu_address ||
        activation[4] || activation[5] || activation[6]) ExitProcess(101);
    activation[2]=(UINT64)paging.value;
    activation[3]=context_length;
    if (escape(&packet)!=(LONG)0xc000000d || activation[3]!=context_length) ExitProcess(102);
    check_warp_monitored_fence(win32u,device.device,context.context);
    check_warp_submit(win32u,context.context);
    if (destroy_device(&device.device) ||
        destroy_context(&context.context)!=invalid_handle || destroy_device(&device.device)!=invalid_handle)
        ExitProcess(15);
    if (destroy_paging_queue(&paging.queue)!=invalid_handle ||
        !VirtualQuery(paging.value,&fence_info,sizeof(fence_info)) || fence_info.State!=MEM_FREE)
        ExitProcess(65);
    if (!VirtualQuery((void *)cpu_address,&fence_info,sizeof(fence_info)) || fence_info.State!=MEM_FREE)
        ExitProcess(70);
    if (close(&opened.handle) || create_device(&device)!=invalid_handle) ExitProcess(16);

    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    struct {
        WCHAR name[32];
        UINT adapter;
        LUID luid;
        UINT source;
    } display_open={.name=L"\\\\.\\DISPLAY1",.adapter=0x12345678};
    if (!gdi || require(gdi,"D3DKMTOpenAdapterFromGdiDisplayName")(&display_open)!=(LONG)0xc0000001 ||
        display_open.adapter!=0x12345678) ExitProcess(19);
    ExitProcess(42);
}

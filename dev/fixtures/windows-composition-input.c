#include <windows.h>

struct sink_description {
    UINT64 size;
    struct { UINT64 kind; HWND hwnd; UINT64 reserved[5]; } route[4];
};

static void check_visual_input(HANDLE sink,HANDLE event,LONG (WINAPI *close_sink)(HANDLE))
{
    const IID desktop={0x5f4633fe,0x1e08,0x4cb8,{0x8c,0x75,0xce,0x24,0x33,0x3f,0x56,2}};
    const IID private_visual={0x2c4eef28,0x1bc0,0x4736,{0xb7,0xdd,0xb6,0x26,0x92,0xf9,0xbd,0x67}};
    HMODULE dcomp=LoadLibraryW(L"dcomp.dll");
    HRESULT (WINAPI *create)(IUnknown *,REFIID,void **)=(void *)GetProcAddress(dcomp,"DCompositionCreateDevice2");
    IUnknown *device=NULL,*visual=NULL,*facet=NULL;
    if (!create || create(NULL,&desktop,(void **)&device)!=S_OK) ExitProcess(9);
    HRESULT (WINAPI *create_visual)(IUnknown *,IUnknown **)=(void *)((void **)device->lpVtbl)[6];
    if (create_visual(device,&visual)!=S_OK ||
        visual->lpVtbl->QueryInterface(visual,&private_visual,(void **)&facet)!=S_OK) ExitProcess(10);
    HRESULT (WINAPI *bind)(IUnknown *,HANDLE)=(void *)((void **)facet->lpVtbl)[35];
    if (bind(facet,sink)!=S_OK || SUCCEEDED(bind(facet,event)) || close_sink(sink) ||
        !close_sink(sink) || bind(facet,NULL)!=S_OK) ExitProcess(11);
    facet->lpVtbl->Release(facet);
    visual->lpVtbl->Release(visual);
    device->lpVtbl->Release(device);
}

void start(void)
{
    HMODULE module=LoadLibraryW(L"win32u.dll");
    LONG (WINAPI *create)(const struct sink_description *,HANDLE *)=
        (void *)GetProcAddress(module,"NtCreateCompositionInputSink");
    LONG (WINAPI *close_sink)(HANDLE)=(void *)GetProcAddress(module,"NtCloseCompositionInputSink");
    if (!module || !create || !close_sink) ExitProcess(1);
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.hInstance=instance,.lpszClassName=L"Composition sink"};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,1,1,HWND_MESSAGE,NULL,instance,NULL);
    if (!hwnd) ExitProcess(3);
    HMODULE user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *attach)(HWND,UINT,HANDLE *)=(void *)GetProcAddress(user,"CreateDCompositionHwndTarget");
    BOOL (WINAPI *detach)(HWND,UINT)=(void *)GetProcAddress(user,"DestroyDCompositionHwndTarget");
    HANDLE lower=NULL,upper=NULL;
    if (!attach || !detach || attach(hwnd,0,NULL) || attach(hwnd,2,&lower) ||
        !attach(hwnd,0,&lower) || !lower || !attach(hwnd,1,&upper) || !upper || upper==lower)
        ExitProcess(15);
    LONG (WINAPI *channel_create)(UINT *,UINT *,UINT **)=(void *)GetProcAddress(module,"NtDCompositionCreateChannel");
    LONG (WINAPI *channel_destroy)(UINT)=(void *)GetProcAddress(module,"NtDCompositionDestroyChannel");
    LONG (WINAPI *batch)(UINT,UINT,UINT *,BYTE *)=(void *)GetProcAddress(module,"NtDCompositionProcessChannelBatchBuffer");
    UINT channel=0,size=4096,*buffer=NULL,count=0;
    BYTE retry=0;
    if (!channel_create || !channel_destroy || !batch || channel_create(&channel,&size,&buffer) ||
        !buffer || size<24) ExitProcess(18);
    buffer[0]=3; buffer[1]=1; buffer[2]=(UINT)(UINT_PTR)lower;
    buffer[3]=0; buffer[4]=0xb4; buffer[5]=0;
    if (!batch(channel,20,&count,&retry) || batch(channel,24,&count,&retry) || count!=1 ||
        !batch(channel,24,&count,&retry) || !CloseHandle(lower)) ExitProcess(19);
    buffer[1]=2;
    if (!batch(channel,24,&count,&retry)) ExitProcess(20);
    buffer[0]=4; buffer[1]=1;
    if (batch(channel,8,&count,&retry) || channel_destroy(channel)) ExitProcess(21);
    if (attach(hwnd,0,&lower) || lower ||
        !detach(hwnd,0) || detach(hwnd,0) || !attach(hwnd,0,&lower) ||
        !CloseHandle(lower) || !CloseHandle(upper) || !detach(hwnd,1)) ExitProcess(16);
    static struct sink_description desc={.size=sizeof(desc)};
    for (int i=0;i<4;++i) {
        desc.route[i].kind=2;
        desc.route[i].hwnd=hwnd;
    }
    HANDLE sink=NULL;
    if (create(&desc,&sink) || !sink) ExitProcess(4);
    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!event || !close_sink(event)) ExitProcess(5);
    LONG (WINAPI *create_surface)(void *,DWORD,HANDLE *)=
        (void *)GetProcAddress(module,"NtCreateCompositionSurfaceHandle");
    HANDLE surface=NULL,other=NULL;
    if (!create_surface || !create_surface(NULL,3,NULL) ||
        !create_surface(NULL,0x80,&surface) || surface) ExitProcess(12);
    if (create_surface(NULL,3,&surface) || !surface || !close_sink(surface) ||
        create_surface(NULL,1,&other) || !other || surface==other) ExitProcess(13);
    if (!CloseHandle(surface) || CloseHandle(surface) || !CloseHandle(other)) ExitProcess(14);
    check_visual_input(sink,event,close_sink);
    if (!SetEvent(event) || !CloseHandle(event)) ExitProcess(6);
    sink=NULL;
    desc.route[2].kind=0;
    if (!create(&desc,&sink) || sink) ExitProcess(7);
    desc.route[2].kind=2;
    if (!DestroyWindow(hwnd) || !create(&desc,&sink) || sink) ExitProcess(8);
    if (detach(hwnd,0) || attach(hwnd,1,&upper)) ExitProcess(17);
    ExitProcess(42);
}

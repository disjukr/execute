#include <windows.h>

struct sink_description {
    UINT64 size;
    struct { UINT64 kind; HWND hwnd; UINT64 reserved[5]; } route[4];
};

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
    static struct sink_description desc={.size=sizeof(desc)};
    for (int i=0;i<4;++i) {
        desc.route[i].kind=2;
        desc.route[i].hwnd=hwnd;
    }
    HANDLE sink=NULL;
    if (create(&desc,&sink) || !sink) ExitProcess(4);
    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!event || !close_sink(event) || !SetEvent(event) || !CloseHandle(event)) ExitProcess(5);
    if (close_sink(sink) || !close_sink(sink)) ExitProcess(6);
    sink=NULL;
    desc.route[2].kind=0;
    if (!create(&desc,&sink) || sink) ExitProcess(7);
    desc.route[2].kind=2;
    if (!DestroyWindow(hwnd) || !create(&desc,&sink) || sink) ExitProcess(8);
    ExitProcess(42);
}

#include <windows.h>

static int calls;
static BOOL CALLBACK visit(HMONITOR monitor,HDC dc,LPRECT rect,LPARAM stop)
{
    MONITORINFO info={.cbSize=sizeof(info)};
    if (dc || !GetMonitorInfoW(monitor,&info) || !(info.dwFlags&MONITORINFOF_PRIMARY))
        ExitProcess(1);
    if (rect->left || rect->top!=2 || rect->right!=16 || rect->bottom!=18)
        ExitProcess(2);
    ++calls;
    return !stop;
}

void start(void)
{
    RECT part={-5,2,16,18}, outside={-10,-10,0,0};
    if (!EnumDisplayMonitors(NULL,&part,visit,0) || calls!=1) ExitProcess(3);
    if (EnumDisplayMonitors(NULL,&part,visit,1) || calls!=2) ExitProcess(4);
    if (!EnumDisplayMonitors(NULL,&outside,visit,0) || calls!=2) ExitProcess(5);
    if (GetAwarenessFromDpiAwarenessContext(NULL)!=DPI_AWARENESS_INVALID ||
        GetAwarenessFromDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE)!=DPI_AWARENESS_UNAWARE ||
        GetAwarenessFromDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE)!=DPI_AWARENESS_SYSTEM_AWARE ||
        GetAwarenessFromDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)!=DPI_AWARENESS_PER_MONITOR_AWARE ||
        GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext())==DPI_AWARENESS_INVALID)
        ExitProcess(6);
    DPI_AWARENESS_CONTEXT thread=GetThreadDpiAwarenessContext();
    if (!IsValidDpiAwarenessContext(thread) || IsValidDpiAwarenessContext(NULL) ||
        !AreDpiAwarenessContextsEqual(thread,GetDpiAwarenessContextForProcess(GetCurrentProcess())) ||
        AreDpiAwarenessContextsEqual(NULL,NULL) ||
        AreDpiAwarenessContextsEqual(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE,
                                     DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ||
        GetDpiFromDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE)!=96) ExitProcess(7);
    ExitProcess(42);
}

#include <shellapi.h>

static BOOL check_appbar(const MONITORINFO *info)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!shell) shell=LoadLibraryW(L"shell32.dll");
    if (!shell) return FALSE;
    UINT_PTR (WINAPI *message)(DWORD,APPBARDATA *)=(void *)GetProcAddress(shell,"SHAppBarMessage");
    APPBARDATA data={.cbSize=sizeof(data),.uEdge=ABE_RIGHT,.rc={7,8,9,10}};
    if (!message || message(ABM_GETSTATE,&data) || message(ABM_GETAUTOHIDEBAR,&data) ||
        !message(ABM_QUERYPOS,&data) || data.uEdge!=ABE_RIGHT ||
        data.rc.left!=7 || data.rc.top!=8 || data.rc.right!=9 || data.rc.bottom!=10) return FALSE;
    UINT_PTR result=message(ABM_GETTASKBARPOS,&data);
    if (info->rcWork.bottom==info->rcMonitor.bottom)
        return !result && data.uEdge==ABE_RIGHT && data.rc.top==8;
    return result==TRUE && data.uEdge==ABE_BOTTOM &&
           data.rc.left==info->rcMonitor.left && data.rc.top==info->rcWork.bottom &&
           data.rc.right==info->rcMonitor.right && data.rc.bottom==info->rcMonitor.bottom;
}

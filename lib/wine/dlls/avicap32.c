/* Classic capture window and guest driver discovery.
 * Adapted from Wine dlls/avicap32/avicap32_main.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static const WCHAR class_name[]=L"wine_avicap_class";

static LRESULT CALLBACK capture_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    return DefWindowProcW(hwnd,msg,wp,lp);
}

HWND WINAPI capCreateCaptureWindowW(LPCWSTR title,DWORD style,int x,int y,int width,int height,HWND parent,int id)
{
    HINSTANCE instance=GetModuleHandleW(L"avicap32.dll");
    WNDCLASSW cls={.lpfnWndProc=capture_proc,.hInstance=instance,.lpszClassName=class_name,
                   .hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512)),
                   .hbrBackground=(HBRUSH)(COLOR_BTNFACE+1)};
    if (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return NULL;
    return CreateWindowExW(0,class_name,title,style,x,y,width,height,parent,
                           (style&WS_CHILD) ? (HMENU)(INT_PTR)id : NULL,instance,NULL);
}

HWND WINAPI capCreateCaptureWindowA(LPCSTR title,DWORD style,int x,int y,int width,int height,HWND parent,int id)
{
    WCHAR *name=NULL;
    if (title) {
        int n=MultiByteToWideChar(CP_ACP,0,title,-1,NULL,0);
        if (!n || !(name=HeapAlloc(GetProcessHeap(),0,(SIZE_T)n*sizeof(*name)))) return NULL;
        if (!MultiByteToWideChar(CP_ACP,0,title,-1,name,n)) {
            HeapFree(GetProcessHeap(),0,name);
            return NULL;
        }
    }
    HWND hwnd=capCreateCaptureWindowW(name,style,x,y,width,height,parent,id);
    if (name) HeapFree(GetProcessHeap(),0,name);
    return hwnd;
}

static WCHAR *driver_value(LPCWSTR key,LPCWSTR value)
{
    DWORD bytes=0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE,key,value,RRF_RT_REG_SZ,NULL,NULL,&bytes) ||
        bytes<sizeof(WCHAR)) return NULL;
    WCHAR *s=HeapAlloc(GetProcessHeap(),0,bytes);
    if (s && (RegGetValueW(HKEY_LOCAL_MACHINE,key,value,RRF_RT_REG_SZ,NULL,s,&bytes) || !*s)) {
        HeapFree(GetProcessHeap(),0,s);
        s=NULL;
    }
    return s;
}

static void copy_field(void *target,int capacity,LPCWSTR text,BOOL wide)
{
    if (!target || capacity<=0) return;
    if (wide) lstrcpynW(target,text,capacity);
    else {
        int n=lstrlenW(text),used=0;
        while (n && capacity>1 && !(used=WideCharToMultiByte(CP_ACP,0,text,n,target,capacity-1,NULL,NULL))) --n;
        ((char *)target)[used]=0;
    }
}

/* The Video for Windows aliases run from MSVideo through MSVideo9.
 * Never enumerate devices from the host. Only registered guest drivers
 * have names here, and the capture window has no live device backend. */
static BOOL describe_driver(WORD index,void *name,int name_len,void *version,int version_len,BOOL wide)
{
    if (index>9) return FALSE;
    WCHAR alias[]=L"MSVideo0";
    alias[7]=index ? L'0'+index : 0;
    WCHAR *driver=driver_value(L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32",alias);
    if (!driver) return FALSE;
    WCHAR *description=driver_value(L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers.desc",driver);
    copy_field(name,name_len,description ? description : driver,wide);
    copy_field(version,version_len,L"",wide);
    if (description) HeapFree(GetProcessHeap(),0,description);
    HeapFree(GetProcessHeap(),0,driver);
    return TRUE;
}

BOOL WINAPI capGetDriverDescriptionW(WORD index,WCHAR *name,int name_len,WCHAR *version,int version_len)
{
    return describe_driver(index,name,name_len,version,version_len,TRUE);
}

BOOL WINAPI capGetDriverDescriptionA(WORD index,char *name,int name_len,char *version,int version_len)
{
    return describe_driver(index,name,name_len,version,version_len,FALSE);
}

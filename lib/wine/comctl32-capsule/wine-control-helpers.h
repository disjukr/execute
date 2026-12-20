/* Shared allocation, string and pointer-array adapters for Wine common controls. */
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>
#include "../comctl32-arrays/arrays.h"

#define TRACE(...) ((void)0)
#define TRACE_ON(channel) 0
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define assert(x) ((void)0)
#define COMCTL32_IsReflectedMessage(m) ((m) >= WM_USER + 0x1c00)
#define DPA_Create(n) ((HDPA)execute_DPA_Create(n))
#define DPA_Destroy(a) execute_DPA_Destroy((ArrayPtr)(a))
#define DPA_GetPtr(a,i) execute_DPA_GetPtr((ArrayPtr)(a),i)
#define DPA_InsertPtr(a,i,p) execute_DPA_InsertPtr((ArrayPtr)(a),i,p)
#define DPA_DeletePtr(a,i) execute_DPA_DeletePtr((ArrayPtr)(a),i)
#define Alloc(n) LocalAlloc(LPTR,n)
#define Free(p) LocalFree(p)

BOOL WINAPI execute_Str_SetPtrW(WCHAR **,const WCHAR *);
#define Str_SetPtrW execute_Str_SetPtrW

static void Str_SetPtrAtoW(WCHAR **slot,const char *src)
{
    if (!src) return;
    int count=MultiByteToWideChar(CP_ACP,0,src,-1,NULL,0);
    if (count>0) {
        WCHAR *text=Alloc((SIZE_T)count*sizeof(*text));
        if (text && !MultiByteToWideChar(CP_ACP,0,src,-1,text,count)) {
            Free(text);
            return;
        }
        *slot=text;
    }
}

static void Str_GetPtrW(const WCHAR *src,WCHAR *dest,int count)
{
    if (count>0 && dest) lstrcpynW(dest,src ? src : L"",count);
}

static void Str_GetPtrWtoA(const WCHAR *src,char *dest,int count)
{
    if (count<=0 || !dest) return;
    dest[0]=0;
    if (!src || count==1) return;
    int len=lstrlenW(src);
    int bytes=WideCharToMultiByte(CP_ACP,0,src,len,NULL,0,NULL,NULL);
    if (!bytes) return;
    if (bytes>=count) {
        int lo=0, hi=len;
        while (lo+1<hi) {
            int mid=lo+(hi-lo)/2;
            if (WideCharToMultiByte(CP_ACP,0,src,mid,NULL,0,NULL,NULL)<count) lo=mid;
            else hi=mid;
        }
        len=lo;
    }
    if (len) dest[WideCharToMultiByte(CP_ACP,0,src,len,dest,count-1,NULL,NULL)]=0;
}

static void copy_bytes(void *dst,const void *src,SIZE_T bytes)
{
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
}
static void fill_bytes(void *dst,int value,SIZE_T bytes)
{
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=(BYTE)value;
}
#define memcpy copy_bytes
#define memset fill_bytes

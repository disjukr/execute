/* Filesystem Open/Save classes modeled on Wine comdlg32/cdlg32.c and
 * itemdlg.c; the visual picker itself is deliberately an Execute workspace
 * capability, not a native Explorer window. */
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <stddef.h>
#include "../../process/process-services.h"
#include "picker-wire.h"

unsigned GuiRequest(HWND owner, unsigned operation, unsigned arg, unsigned *exchange);

static const GUID d_iunknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID d_factory={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID d_modal={0xb4db1657,0x70d7,0x485e,{0x8e,0x3e,0x6f,0xcb,0x5a,0x5c,0x18,0x02}};
static const GUID d_dialog={0x42f85136,0xdb7e,0x439c,{0x85,0xf1,0xe4,0x07,0x5d,0x13,0x5f,0xc8}};
static const GUID d_open={0xd57c7288,0xd4ad,0x4768,{0xbe,0x02,0x9d,0x96,0x95,0x32,0xd9,0x60}};
static const GUID d_save={0x84bccd23,0x5fde,0x4cdb,{0xae,0xa4,0xaf,0x64,0xb8,0x3d,0x78,0xab}};
static const GUID d_clsopen={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID d_clssave={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const GUID d_item={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const GUID d_array={0xb63ea76d,0x1f85,0x456f,{0xa1,0x9c,0x48,0x15,0x9e,0xfa,0x85,0x8b}};

static BOOL same_guid(REFGUID a,REFGUID b)
{
    if (!a || !b) return FALSE;
    for (unsigned i=0;i<sizeof(*a);++i)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static SIZE_T wlength(LPCWSTR s)
{
    SIZE_T n=0;
    if (s) while (s[n]) ++n;
    return n;
}
static HRESULT copy_string(LPCWSTR value,WCHAR *out,SIZE_T capacity)
{
    if (!value) return E_INVALIDARG;
    SIZE_T n=0;
    do {
        if (n>=capacity) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        out[n]=value[n];
    } while (value[n++]);
    return S_OK;
}
typedef void *(WINAPI *com_alloc)(SIZE_T);
typedef void (WINAPI *com_free)(void *);
static BOOL com_allocator(com_alloc *allocate,com_free *release)
{
    HMODULE dll=GetModuleHandleW(L"combase.dll");
    if (!dll) return FALSE;
    *allocate=(com_alloc)GetProcAddress(dll,"CoTaskMemAlloc");
    *release=(com_free)GetProcAddress(dll,"CoTaskMemFree");
    return *allocate && *release;
}
static void free_com(void *ptr)
{
    if (!ptr) return;
    com_alloc allocate; com_free release;
    if (com_allocator(&allocate,&release)) release(ptr);
    else HeapFree(GetProcessHeap(),0,ptr);
}
static HRESULT result_string(LPCWSTR value,LPWSTR *result)
{
    if (!result) return E_POINTER;
    *result=NULL;
    if (!value) return E_FAIL;
    SIZE_T len=wlength(value)+1, bytes=len*sizeof(WCHAR);
    com_alloc allocate; com_free release;
    WCHAR *out=com_allocator(&allocate,&release) ? allocate(bytes) : HeapAlloc(GetProcessHeap(),0,bytes);
    if (!out) return E_OUTOFMEMORY;
    for (SIZE_T i=0;i<len;++i) out[i]=value[i];
    *result=out;
    return S_OK;
}
static WCHAR upper_ascii(WCHAR c)
{
    return c>=L'a' && c<=L'z' ? c+L'A'-L'a' : c;
}
static BOOL is_device(LPCWSTR component,SIZE_T length)
{
    WCHAR stem[8];
    SIZE_T n=0;
    while (n<length && component[n]!=L'.') {
        if (n==ARRAYSIZE(stem)-1) return FALSE;
        stem[n]=upper_ascii(component[n]);
        ++n;
    }
    while (n && stem[n-1]==L' ') --n;
    stem[n]=0;
    if (n==3 && ((stem[0]==L'C' && stem[1]==L'O' && stem[2]==L'N') ||
                 (stem[0]==L'P' && stem[1]==L'R' && stem[2]==L'N') ||
                 (stem[0]==L'A' && stem[1]==L'U' && stem[2]==L'X') ||
                 (stem[0]==L'N' && stem[1]==L'U' && stem[2]==L'L'))) return TRUE;
    if (n==4 && ((stem[0]==L'C' && stem[1]==L'O' && stem[2]==L'M') ||
                 (stem[0]==L'L' && stem[1]==L'P' && stem[2]==L'T')) &&
        ((stem[3]>=L'1' && stem[3]<=L'9') || stem[3]==0x00b9 || stem[3]==0x00b2 || stem[3]==0x00b3))
        return TRUE;
    return (n==6 || n==7) && stem[0]==L'C' && stem[1]==L'O' && stem[2]==L'N' &&
        ((n==6 && stem[3]==L'I' && stem[4]==L'N' && stem[5]==L'$') ||
         (n==7 && stem[3]==L'O' && stem[4]==L'U' && stem[5]==L'T' && stem[6]==L'$'));
}
static BOOL canonical_path(LPCWSTR s,WCHAR out[MAX_PATH])
{
    if (!s || !s[0] || !s[1] || !s[2] || s[1]!=L':' || s[2]!=L'\\') return FALSE;
    WCHAR drive=upper_ascii(s[0]);
    if (drive<L'A' || drive>L'Z') return FALSE;
    UINT n=3;
    out[0]=drive; out[1]=L':'; out[2]=L'\\';
    while (s[n]) {
        UINT start=n;
        while (s[n] && s[n]!=L'\\') {
            WCHAR c=s[n];
            if (n>=MAX_PATH-1 || c<L' ' || c==L'/' || c==L':' || c==L'*' || c==L'?' ||
                c==L'"' || c==L'<' || c==L'>' || c==L'|') return FALSE;
            out[n++]=c;
        }
        if (n==start || s[n-1]==L'.' || s[n-1]==L' ' || is_device(s+start,n-start)) return FALSE;
        if (!s[n]) break;
        if (n>=MAX_PATH-1 || !s[n+1]) return FALSE;
        out[n++]=L'\\';
    }
    out[n]=0;
    return TRUE;
}
static LPCWSTR leaf_name(LPCWSTR path)
{
    LPCWSTR leaf=path;
    for (LPCWSTR n=path;*n;++n) if (*n==L'\\' && n[1]) leaf=n+1;
    return leaf;
}
static BOOL parent_path(LPCWSTR path,WCHAR out[MAX_PATH])
{
    SIZE_T length=wlength(path);
    while (length>3 && path[length-1]!=L'\\') --length;
    if (wlength(path)==3) return FALSE;
    if (length>3) --length;
    for (SIZE_T i=0;i<length;++i) out[i]=path[i];
    out[length]=0;
    return TRUE;
}
static HRESULT stat_path(LPCWSTR path)
{
    return (HRESULT)GuiRequest(NULL,GUI_SHELL_STAT,1,(unsigned *)path); /* S_OK is directory, S_FALSE is file */
}

#include "file-selection.h"
#include "file-dialog-object.h"

HRESULT WINAPI ExecuteGetFileDialogClassObject(REFCLSID cls,REFIID iid,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (same_guid(cls,&d_clsopen)) return file_factory_query(&open_factory.iface,iid,output);
    if (same_guid(cls,&d_clssave)) return file_factory_query(&save_factory.iface,iid,output);
    return CLASS_E_CLASSNOTAVAILABLE;
}

#ifdef EXECUTE_COMDLG_LEGACY
#include "legacy-file-dialog.h"
#endif

#ifndef EXECUTE_COMDLG_COMBINED
HRESULT WINAPI DllGetClassObject(REFCLSID cls,REFIID iid,void **output)
{
    return ExecuteGetFileDialogClassObject(cls,iid,output);
}
#endif

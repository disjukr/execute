/* Values from the Windows SDK RoGetParameterizedTypeInstanceIID contract
 * on both Win32 and Win64. No metadata file or CLR is needed. */
#include <windows.h>

typedef struct builder builder;
typedef struct {
    HRESULT (WINAPI *interface_type)(builder *,GUID);
    HRESULT (WINAPI *delegate_type)(builder *,GUID);
    HRESULT (WINAPI *group)(builder *,PCWSTR,PCWSTR,const GUID *);
    HRESULT (WINAPI *group_inst)(builder *,PCWSTR,UINT32,PCWSTR *);
    HRESULT (WINAPI *class_type)(builder *,PCWSTR,PCWSTR,const GUID *);
    HRESULT (WINAPI *class_inst)(builder *,PCWSTR,UINT32,PCWSTR *);
    HRESULT (WINAPI *structure)(builder *,PCWSTR,UINT32,PCWSTR *);
    HRESULT (WINAPI *enumeration)(builder *,PCWSTR,PCWSTR);
    HRESULT (WINAPI *generic)(builder *,GUID,UINT32);
    HRESULT (WINAPI *handler)(builder *,GUID,UINT32);
} methods;
struct builder { const methods *vtbl; };
static const GUID ref={0x61c17706,0x2d65,0x11e0,{0x9a,0xe8,0xd4,0x85,0x64,0x01,0x54,0x72}};

static HRESULT WINAPI locate(void *self,PCWSTR name,builder *b)
{
    PCWSTR fields[]={L"Double",L"Single",L"Color"};
    if (!lstrcmpW(name,L"Ref")) return b->vtbl->generic(b,ref,1);
    if (!lstrcmpW(name,L"Pair")) return b->vtbl->generic(b,ref,2);
    if (!lstrcmpW(name,L"Point")) return b->vtbl->structure(b,name,3,fields);
    if (!lstrcmpW(name,L"Color")) return b->vtbl->enumeration(b,L"Test.Color",L"UInt32");
    if (!lstrcmpW(name,L"Handler")) return b->vtbl->handler(b,ref,1);
    if (!lstrcmpW(name,L"Class")) {
        PCWSTR type[]={L"Ref",L"Int32"};
        return b->vtbl->class_inst(b,L"X.Class",2,type);
    }
    return E_NOINTERFACE;
}
static BOOL equal(const GUID *a,const GUID *b)
{
    for (UINT i=0;i<sizeof(GUID);i++) if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
void start(void)
{
    HMODULE dll=LoadLibraryExW(L"api-ms-win-core-winrt-roparameterizediid-l1-1-0.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) ExitProcess(1000+GetLastError());
    HRESULT (WINAPI *get)(UINT32,PCWSTR *,const void *,GUID *,void **)=(void *)GetProcAddress(dll,"RoGetParameterizedTypeInstanceIID");
    const char *(WINAPI *signature)(void *)=(void *)GetProcAddress(dll,"RoParameterizedTypeExtraGetTypeSignature");
    void (WINAPI *release)(void *)=(void *)GetProcAddress(dll,"RoFreeParameterizedTypeExtra");
    if (!get || !signature || !release) ExitProcess(2);
    static const GUID integer={0x548cefbd,0xbc8a,0x5fa0,{0x8d,0xf2,0x95,0x74,0x40,0xfc,0x8b,0xf4}};
    static const GUID point={0x1095f552,0x6440,0x58e1,{0xa0,0xc5,0xe5,0x12,0x84,0x16,0x10,0x1a}};
    static const GUID nested={0x95a6600b,0xe077,0x5708,{0xb5,0xa8,0x08,0x7e,0xda,0x43,0x78,0x1f}};
    static const GUID runtime={0x3481255c,0xec8a,0x5897,{0xbd,0x6b,0x05,0x25,0xa7,0x1f,0xf9,0x18}};
    static const GUID nil={0};
    static HRESULT (WINAPI *const methods[])(void *,PCWSTR,builder *)={locate};
    const void *locator=methods;
    GUID id;
    void *extra=NULL;
    PCWSTR types[]={L"Ref",L"Int32",L"Ref",L"String"};
    if (get(2,types,&locator,&id,&extra)!=S_OK || !equal(&id,&integer) || !extra) ExitProcess(3);
    if (lstrcmpA(signature(extra),"pinterface({61c17706-2d65-11e0-9ae8-d48564015472};i4)")) ExitProcess(4);
    release(extra);
    types[0]=L"Handler";
    if (get(2,types,&locator,&id,NULL)!=S_OK || !equal(&id,&integer)) ExitProcess(5);
    types[0]=L"Pair";
    if (get(4,types,&locator,&id,NULL)!=S_OK || !equal(&id,&nested)) ExitProcess(6);
    if (get(3,types,&locator,&id,NULL)!=E_INVALIDARG || !equal(&id,&nil)) ExitProcess(7);
    types[0]=L"Ref";
    if (get(4,types,&locator,&id,NULL)!=E_INVALIDARG || !equal(&id,&nil)) ExitProcess(8);
    types[1]=L"Point";
    if (get(2,types,&locator,&id,NULL)!=S_OK || !equal(&id,&point)) ExitProcess(9);
    types[1]=L"Class";
    if (get(2,types,&locator,&id,NULL)!=S_OK || !equal(&id,&runtime)) ExitProcess(10);
    types[1]=L"Unknown";
    if (get(2,types,&locator,&id,NULL)!=E_NOINTERFACE || !equal(&id,&nil)) ExitProcess(11);
    ExitProcess(42);
}

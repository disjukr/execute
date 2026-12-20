/* The pinned Wine QueryAssociations class is linked into SHLWAPI so
 * association queries use the guest registry without host COM activation.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static HRESULT assoc_clsid(const WCHAR *text,CLSID *clsid)
{
    HMODULE module=GetModuleHandleW(L"combase.dll");
    if (!module) module=LoadLibraryW(L"combase.dll");
    HRESULT (WINAPI *parse)(const WCHAR *,CLSID *)=module ?
        (void *)GetProcAddress(module,"CLSIDFromString") : NULL;
    return parse ? parse(text,clsid) : CO_E_CLASSSTRING;
}

/* The only format in the Wine association slice is the version-resource
 * language/code-page pair, two four-digit hexadecimal WORDs. */
static void assoc_version_path(WCHAR *out,SIZE_T count,const WCHAR *format,WORD lang,WORD cp)
{
    static const WCHAR hex[]=L"0123456789abcdef";
    while (*format && count>1) {
        if (*format=='%' && count>4) {
            for (int shift=12;shift>=0;shift-=4) *out++=hex[(lang>>shift)&15];
            lang=cp;
            format+=4;
            count-=4;
        } else {
            *out++=*format++;
            --count;
        }
    }
    if (count) *out=0;
}

#define malloc(n) HeapAlloc(GetProcessHeap(),0,(n))
#define calloc(n,size) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(n)*(size))
#define free(p) HeapFree(GetProcessHeap(),0,(p))
#define SHAlloc malloc
#define SHFree free
#define CLSIDFromString assoc_clsid
#define swprintf assoc_version_path
#define IQueryAssociations_AddRef(p) ((p)->lpVtbl->AddRef(p))
#define IQueryAssociations_QueryInterface(p,iid,out) ((p)->lpVtbl->QueryInterface(p,iid,out))
#define IQueryAssociations_Init(p,flags,assoc,key,hwnd) ((p)->lpVtbl->Init(p,flags,assoc,key,hwnd))
#define IQueryAssociations_GetString(p,flags,str,extra,out,len) ((p)->lpVtbl->GetString(p,flags,str,extra,out,len))
#define IQueryAssociations_GetKey(p,flags,key,extra,out) ((p)->lpVtbl->GetKey(p,flags,key,extra,out))
#define IQueryAssociations_Release(p) ((p)->lpVtbl->Release(p))
#define SHLWAPI_DEF_ASSOCF (ASSOCF_INIT_BYEXENAME|ASSOCF_INIT_DEFAULTTOSTAR|ASSOCF_INIT_DEFAULTTOFOLDER)
#include "wine-query-associations.inc"
#undef SHLWAPI_DEF_ASSOCF
#undef IQueryAssociations_Release
#undef IQueryAssociations_GetKey
#undef IQueryAssociations_GetString
#undef IQueryAssociations_Init
#undef IQueryAssociations_QueryInterface
#undef IQueryAssociations_AddRef
#undef swprintf
#undef CLSIDFromString
#undef SHFree
#undef SHAlloc
#undef free
#undef calloc
#undef malloc

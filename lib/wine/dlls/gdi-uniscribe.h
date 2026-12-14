/* SPDX-License-Identifier: LGPL-2.1-or-later
 * System USP10 forwards these exports to GDI32. Reuse Wine's script
 * data and classification, and retain the string for the DC text path. */
#include <usp10.h>
static BOOL script_contains(const WCHAR *s,WCHAR c)
{
    while (*s && *s!=c) ++s;
    return *s==c;
}
static void *script_bsearch(const void *key,const void *data,size_t count,size_t width,
                            int (__cdecl *compare)(const void *,const void *))
{
    size_t low=0,high=count;
    while (low<high) {
        size_t mid=low+(high-low)/2;
        const BYTE *item=(const BYTE *)data+mid*width;
        int cmp=compare(key,item);
        if (!cmp) return (void *)item;
        if (cmp<0) high=mid;
        else low=mid+1;
    }
    return NULL;
}
#define MS_MAKE_TAG(a,b,c,d) ((a)|((b)<<8)|((c)<<16)|((DWORD)(d)<<24))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#include "wine-gdi-scripts.inc"
#undef ARRAY_SIZE
#undef MS_MAKE_TAG

struct guest_string_analysis {
    HDC hdc;
    DWORD flags;
    INT count;
    INT *advances;
    WCHAR text[];
};
HRESULT WINAPI ScriptStringAnalyse(HDC hdc,const void *string,int count,int glyphs,int charset,
                                    DWORD flags,int width,SCRIPT_CONTROL *control,SCRIPT_STATE *state,
                                    const int *dx,SCRIPT_TABDEF *tabs,const BYTE *classes,
                                    SCRIPT_STRING_ANALYSIS *result)
{
    if (charset!=-1 || count<1 || !string || !result) return E_INVALIDARG;
    if ((flags&SSA_GLYPHS) && !hdc) return E_PENDING;
    SIZE_T bytes=(SIZE_T)count*sizeof(WCHAR);
    struct guest_string_analysis *a=malloc(sizeof(*a)+bytes+(dx ? (SIZE_T)count*sizeof(INT)+3 : 0));
    if (!a) return E_OUTOFMEMORY;
    a->hdc=hdc;
    a->flags=flags;
    a->count=count;
    a->advances=NULL;
    if (flags&SSA_PASSWORD) {
        for (int i=0;i<count;++i) a->text[i]=*(const WCHAR *)string;
    } else region_memcpy(a->text,string,bytes);
    if (dx) {
        a->advances=(INT *)(((ULONG_PTR)(a->text+count)+3)&~(ULONG_PTR)3);
        region_memcpy(a->advances,dx,(SIZE_T)count*sizeof(INT));
    }
    *result=a;
    return S_OK;
}

HRESULT WINAPI ScriptStringOut(SCRIPT_STRING_ANALYSIS analysis,int x,int y,UINT flags,const RECT *clip,
                                int start,int end,BOOL disabled)
{
    struct guest_string_analysis *a=analysis;
    if (!a || !(a->flags&SSA_GLYPHS)) return E_INVALIDARG;
    if (!a->advances)
        return ExtTextOutW(a->hdc,x,y,flags,clip,a->text,a->count,NULL) ? S_OK : E_FAIL;
    for (int i=0;i<a->count;) {
        int n=i+1<a->count && IS_SURROGATE_PAIR(a->text[i],a->text[i+1]) ? 2 : 1;
        if (!ExtTextOutW(a->hdc,x,y,flags,clip,a->text+i,n,NULL)) return E_FAIL;
        flags&=~ETO_OPAQUE;
        while (n--) x+=a->advances[i++];
    }
    return S_OK;
}

HRESULT WINAPI ScriptStringFree(SCRIPT_STRING_ANALYSIS *analysis)
{
    if (!analysis || !*analysis) return E_INVALIDARG;
    free(*analysis);
    *analysis=NULL;
    return S_OK;
}

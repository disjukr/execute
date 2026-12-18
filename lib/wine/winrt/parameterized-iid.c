/* WinRT type signatures and parameterized interface IDs.
 * https://learn.microsoft.com/uwp/winrt-cref/winrt-type-system
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>

/* No CRT dependency in COMBASE. */
#undef RtlCopyMemory
#undef RtlZeroMemory
static void copy_bytes(BYTE *dst,const BYTE *src,UINT n)
{
    while (n--) *dst++=*src++;
}
static void zero_bytes(BYTE *dst,UINT n)
{
    while (n--) *dst++=0;
}
#define RtlCopyMemory copy_bytes
#define RtlZeroMemory zero_bytes
#include "wine-iid-hash.inc"

/* These two SDK interfaces have no IUnknown prefix. The metadata
 * callbacks have to run in the caller's ABI, even on a WoW64 guest. */
struct builder;
struct locator;
struct locator_vtbl {
    HRESULT (WINAPI *locate)(const struct locator *,PCWSTR,struct builder *);
};
struct locator { const struct locator_vtbl *vtbl; };
struct builder_vtbl {
    HRESULT (WINAPI *interface_type)(struct builder *,GUID);
    HRESULT (WINAPI *delegate_type)(struct builder *,GUID);
    HRESULT (WINAPI *group)(struct builder *,PCWSTR,PCWSTR,const GUID *);
    HRESULT (WINAPI *parameterized_group)(struct builder *,PCWSTR,UINT32,PCWSTR const *);
    HRESULT (WINAPI *runtime_class)(struct builder *,PCWSTR,PCWSTR,const GUID *);
    HRESULT (WINAPI *parameterized_class)(struct builder *,PCWSTR,UINT32,PCWSTR const *);
    HRESULT (WINAPI *structure)(struct builder *,PCWSTR,UINT32,PCWSTR const *);
    HRESULT (WINAPI *enumeration)(struct builder *,PCWSTR,PCWSTR);
    HRESULT (WINAPI *parameterized_interface)(struct builder *,GUID,UINT32);
    HRESULT (WINAPI *parameterized_delegate)(struct builder *,GUID,UINT32);
};

struct signature {
    const struct locator *locator;
    char *data;
    UINT size,capacity,depth;
    HRESULT status;
};

struct builder {
    const struct builder_vtbl *vtbl;
    struct signature *sig;
    BOOL defined;
    UINT args;
};

static char *reserve(struct signature *s,UINT n)
{
    if (FAILED(s->status)) return NULL;
    if (n>=INT_MAX-s->size) { s->status=E_OUTOFMEMORY; return NULL; }
    if (s->size+n+1>s->capacity) {
        UINT capacity=max(s->size+n+1,max(128u,s->capacity*2));
        char *data=s->data ? HeapReAlloc(GetProcessHeap(),0,s->data,capacity)
                           : HeapAlloc(GetProcessHeap(),0,capacity);
        if (!data) { s->status=E_OUTOFMEMORY; return NULL; }
        s->data=data;
        s->capacity=capacity;
    }
    return s->data+s->size;
}

static void append(struct signature *s,const char *text)
{
    UINT n=0;
    while (text[n]) n++;
    char *dst=reserve(s,n);
    if (dst) {
        copy_bytes((BYTE *)dst,(const BYTE *)text,n+1);
        s->size+=n;
    }
}

static void append_name(struct signature *s,PCWSTR name)
{
    if (FAILED(s->status)) return;
    if (!name) { s->status=E_INVALIDARG; return; }
    int n=WideCharToMultiByte(CP_UTF8,0,name,-1,NULL,0,NULL,NULL);
    if (!n) { s->status=HRESULT_FROM_WIN32(GetLastError()); return; }
    char *dst=reserve(s,n-1);
    if (!dst) return;
    if (!WideCharToMultiByte(CP_UTF8,0,name,-1,dst,n,NULL,NULL))
        s->status=HRESULT_FROM_WIN32(GetLastError());
    else s->size+=n-1;
}

static void append_guid(struct signature *s,const GUID *id)
{
    static const char hex[]="0123456789abcdef";
    static const BYTE order[]={3,2,1,0,5,4,7,6,8,9,10,11,12,13,14,15};
    char *dst=reserve(s,38);
    if (!dst) return;
    *dst++='{';
    for (UINT i=0;i<16;i++) {
        if (i==4 || i==6 || i==8 || i==10) *dst++='-';
        BYTE b=((const BYTE *)id)[order[i]];
        *dst++=hex[b>>4];
        *dst++=hex[b&15];
    }
    *dst++='}';
    *dst=0;
    s->size+=38;
}

static void append_type(struct signature *,UINT *,PCWSTR const **);
static void append_single(struct signature *s,UINT count,PCWSTR const *names)
{
    append_type(s,&count,&names);
    if (SUCCEEDED(s->status) && count) s->status=E_INVALIDARG;
}

static struct signature *begin_type(struct builder *b,const char *prefix)
{
    if (b->defined) b->sig->status=E_INVALIDARG;
    b->defined=TRUE;
    if (prefix) append(b->sig,prefix);
    return b->sig;
}
static HRESULT WINAPI interface_type(struct builder *b,GUID id)
{
    struct signature *s=begin_type(b,NULL);
    append_guid(s,&id);
    return s->status;
}
static HRESULT WINAPI delegate_type(struct builder *b,GUID id)
{
    struct signature *s=begin_type(b,"delegate(");
    append_guid(s,&id);
    append(s,")");
    return s->status;
}
static HRESULT WINAPI parameterized(struct builder *b,GUID id,UINT32 args)
{
    struct signature *s=begin_type(b,"pinterface(");
    append_guid(s,&id);
    b->args=args;
    if (!args) append(s,")");
    return s->status;
}
static HRESULT default_type(struct builder *b,const char *prefix,PCWSTR name,
                            const GUID *id,UINT count,PCWSTR const *names)
{
    struct signature *s=begin_type(b,prefix);
    append_name(s,name);
    append(s,";");
    if (id) append_guid(s,id);
    else append_single(s,count,names);
    append(s,")");
    return s->status;
}
static HRESULT WINAPI group(struct builder *b,PCWSTR name,PCWSTR type,const GUID *id)
{
    return default_type(b,"ig(",name,id,1,&type);
}
static HRESULT WINAPI parameterized_group(struct builder *b,PCWSTR name,UINT32 count,PCWSTR const *names)
{
    return default_type(b,"ig(",name,NULL,count,names);
}
static HRESULT WINAPI runtime_class(struct builder *b,PCWSTR name,PCWSTR type,const GUID *id)
{
    return default_type(b,"rc(",name,id,1,&type);
}
static HRESULT WINAPI parameterized_class(struct builder *b,PCWSTR name,UINT32 count,PCWSTR const *names)
{
    return default_type(b,"rc(",name,NULL,count,names);
}
static HRESULT WINAPI structure(struct builder *b,PCWSTR name,UINT32 count,PCWSTR const *fields)
{
    struct signature *s=begin_type(b,"struct(");
    append_name(s,name);
    if (count && !fields) return s->status=E_INVALIDARG;
    for (UINT i=0;i<count && SUCCEEDED(s->status);i++) {
        append(s,";");
        append_single(s,1,fields+i);
    }
    append(s,")");
    return s->status;
}
static HRESULT WINAPI enumeration(struct builder *b,PCWSTR name,PCWSTR type)
{
    return default_type(b,"enum(",name,NULL,1,&type);
}

static const struct builder_vtbl methods={
    interface_type,delegate_type,group,parameterized_group,runtime_class,parameterized_class,
    structure,enumeration,parameterized,parameterized
};

/* The flat input is in prefix order. Only parameterized metadata consumes
 * additional elements from this list. Class defaults and struct fields
 * supplied by the locator have their own lists. */
static void append_type(struct signature *s,UINT *remaining,PCWSTR const **names)
{
    static const struct { PCWSTR name; const char *code; } primitives[]={
        {L"Int32","i4"},{L"UInt32","u4"},{L"Int16","i2"},{L"UInt16","u2"},
        {L"Int64","i8"},{L"UInt64","u8"},{L"UInt8","u1"},{L"Char16","c2"},
        {L"Single","f4"},{L"Double","f8"},{L"Boolean","b1"},{L"String","string"},
        {L"Guid","g16"},{L"Object","cinterface(IInspectable)"}
    };
    if (FAILED(s->status)) return;
    if (!*remaining || !*names || !**names || s->depth>=128) { s->status=E_INVALIDARG; return; }
    PCWSTR name=*(*names)++;
    --*remaining;
    for (UINT i=0;i<ARRAYSIZE(primitives);i++) {
        PCWSTR p=primitives[i].name,q=name;
        while (*p && *p==*q) { p++; q++; }
        if (!*p && !*q) { append(s,primitives[i].code); return; }
    }
    if (!s->locator) { s->status=E_INVALIDARG; return; }
    struct builder b={&methods,s,FALSE,0};
    s->depth++;
    HRESULT hr=s->locator->vtbl->locate(s->locator,name,&b);
    if (FAILED(hr)) s->status=hr;
    if (SUCCEEDED(s->status) && (!b.defined || b.args>*remaining)) s->status=E_INVALIDARG;
    for (UINT i=0;i<b.args && SUCCEEDED(s->status);i++) {
        append(s,";");
        append_type(s,remaining,names);
    }
    if (b.args) append(s,")");
    s->depth--;
}

static void signature_id(const struct signature *s,GUID *id)
{
    static const BYTE winrt_namespace[]={
        0x11,0xf4,0x7a,0xd5,0x7b,0x73,0x42,0xc0,0xab,0xae,0x87,0x8b,0x1e,0x16,0xad,0xee
    };
    SHA_CTX ctx;
    ULONG digest[5];
    BYTE *bytes=(BYTE *)digest;
    A_SHAInit(&ctx);
    A_SHAUpdate(&ctx,winrt_namespace,sizeof(winrt_namespace));
    A_SHAUpdate(&ctx,(const BYTE *)s->data,s->size);
    A_SHAFinal(&ctx,digest);
    id->Data1=__builtin_bswap32(digest[0]);
    id->Data2=(bytes[4]<<8)|bytes[5];
    id->Data3=0x5000|((bytes[6]&15)<<8)|bytes[7];
    copy_bytes(id->Data4,bytes+8,8);
    id->Data4[0]=(id->Data4[0]&63)|0x80;
}

HRESULT WINAPI RoGetParameterizedTypeInstanceIID(UINT32 count,PCWSTR const *names,
    const struct locator *locator,GUID *id,void **extra)
{
    if (extra) *extra=NULL;
    if (!id) return E_POINTER;
    zero_bytes((BYTE *)id,sizeof(*id));
    if (!count) return E_UNEXPECTED;
    struct signature s={locator,NULL,0,0,0,S_OK};
    append_single(&s,count,names);
    if (SUCCEEDED(s.status)) signature_id(&s,id);
    if (extra) *extra=s.data;
    else if (s.data) HeapFree(GetProcessHeap(),0,s.data);
    return s.status;
}

const char *WINAPI RoParameterizedTypeExtraGetTypeSignature(void *extra)
{
    return extra;
}

void WINAPI RoFreeParameterizedTypeExtra(void *extra)
{
    if (extra) HeapFree(GetProcessHeap(),0,extra);
}

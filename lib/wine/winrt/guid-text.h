/* GUID text in the opt-in COMBASE capsule.
 * The parser is extracted from pinned Wine's dlls/combase/combase.c.
 * The formatter is its canonical fixed-width uppercase rendering, without
 * requiring a process CRT or allocation for the caller-buffer variant.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
enum { GUID_TEXT_UNITS = 39 };

static void *fill_guid_bytes(void *out,int byte,SIZE_T count)
{
    for (SIZE_T i=0;i<count;++i) ((BYTE *)out)[i]=(BYTE)byte;
    return out;
}
#define TRACE(...) ((void)0)
#define memset fill_guid_bytes
#include "wine-combase-guid.inc"
#undef memset
#undef TRACE

static WCHAR *guid_hex(WCHAR *p,ULONG value,unsigned width)
{
    static const WCHAR digits[]=L"0123456789ABCDEF";
    for (unsigned i=width;i;--i) {
        p[i-1]=digits[value&15];
        value>>=4;
    }
    return p+width;
}

INT WINAPI StringFromGUID2(REFGUID guid,LPOLESTR out,INT capacity)
{
    if (!guid || !out || capacity<GUID_TEXT_UNITS) return 0;
    GUID value=*guid;
    WCHAR *p=out;
    *p++=L'{';
    p=guid_hex(p,value.Data1,8);
    *p++=L'-';
    p=guid_hex(p,value.Data2,4);
    *p++=L'-';
    p=guid_hex(p,value.Data3,4);
    *p++=L'-';
    for (unsigned i=0;i<ARRAYSIZE(value.Data4);++i) {
        if (i==2) *p++=L'-';
        p=guid_hex(p,value.Data4[i],2);
    }
    *p++=L'}';
    *p=0;
    return GUID_TEXT_UNITS;
}

HRESULT WINAPI StringFromCLSID(REFCLSID clsid,LPOLESTR *out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!clsid) return E_INVALIDARG;
    LPOLESTR value=CoTaskMemAlloc(GUID_TEXT_UNITS*sizeof(WCHAR));
    if (!value) return E_OUTOFMEMORY;
    StringFromGUID2(clsid,value,GUID_TEXT_UNITS);
    *out=value;
    return S_OK;
}

HRESULT WINAPI CLSIDFromString(LPCOLESTR str,LPCLSID out)
{
    if (!out) return E_INVALIDARG;
    /* Preserve the parser's incremental writes on malformed literals.
     * This capsule has no ProgID registry, so a nonliteral is unregistered. */
    return guid_from_string(str,out) ? S_OK : CO_E_CLASSSTRING;
}

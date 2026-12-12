/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <appmodel.h>
#include <winstring.h>
#include <stddef.h>

static SIZE_T language_length(const WCHAR *text)
{
    const WCHAR *p=text;
    while (*p) ++p;
    return p-text;
}

static void language_copy(void *destination,const void *source,SIZE_T size)
{
    BYTE *out=destination;
    const BYTE *in=source;
    while (size--) *out++=*in++;
}

#define FIXME(...) ((void)0)
#define wcslen language_length
#define memcpy language_copy
#include "wine-bcp47-font-fallback.inc"
#undef memcpy
#undef wcslen
#undef FIXME

HRESULT WINAPI GetUserLanguages(WCHAR delimiter,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR languages[6*LOCALE_NAME_MAX_LENGTH];
    ULONG capacity=ARRAYSIZE(languages), count;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,languages,&capacity))
        return HRESULT_FROM_WIN32(GetLastError());

    for (ULONG i=0;i+2<capacity;++i)
        if (!languages[i]) languages[i]=delimiter;
    return WindowsCreateString(languages,capacity-2,out);
}

HRESULT WINAPI GetApplicationLanguages(const WCHAR *application,WCHAR delimiter,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!application) {
        UINT32 size=0;
        LONG error=GetCurrentPackageFullName(&size,NULL);
        if (error!=ERROR_INSUFFICIENT_BUFFER) return HRESULT_FROM_WIN32(APPMODEL_ERROR_NO_APPLICATION);
    }
    return GetUserLanguages(delimiter,out);
}

#include "../language-tag.h"

static BOOL language_equal(const WCHAR *a,const WCHAR *b,SIZE_T length)
{
    for (SIZE_T i=0;i<length;++i) if (language_lower(a[i])!=language_lower(b[i])) return FALSE;
    return !b[length];
}

static BOOL private_language(const WCHAR *tag)
{
    WCHAR first=language_lower(tag[0]);
    if (first==L'x' && tag[1]==L'-') return tag[2]!=0;
    if (first!=L'q' || !tag[1] || !tag[2]) return FALSE;
    WCHAR middle=language_lower(tag[1]),last=language_lower(tag[2]);
    return middle>=L'a' && middle<=L't' && last>=L'a' && last<=L'z' &&
           (!tag[3] || tag[3]==L'-');
}

static int resolve_mui_name(const WCHAR *tag,SIZE_T length,WCHAR *resolved)
{
    /* The MUI naming convention uses the region aliases for neutral Chinese scripts. */
    const WCHAR *alias=length==7 && language_equal(tag,L"zh-Hant",length) ? L"zh-TW" :
                       length==7 && language_equal(tag,L"zh-Hans",length) ? L"zh-CN" : NULL;
    if (alias) {
        language_copy(resolved,alias,6*sizeof(WCHAR));
        return 6;
    }
    return ResolveLocaleName(tag,resolved,LOCALE_NAME_MAX_LENGTH);
}

/* Wine has no distance tables for this export. Use its locale resolver
 * for aliases and likely regions, then compare primary language and script.
 * This covers exact and regional spelling dictionary matches, without
 * guessing affinities between different languages. */
HRESULT WINAPI Bcp47GetDistance(HSTRING desired,HSTRING supported,UINT32 *distance)
{
    if (!distance) return E_POINTER;
    UINT32 a_len,b_len;
    const WCHAR *a=WindowsGetStringRawBuffer(desired,&a_len);
    const WCHAR *b=WindowsGetStringRawBuffer(supported,&b_len);
    if (!a_len || !b_len || language_length(a)!=a_len || language_length(b)!=b_len)
        return E_INVALIDARG;
    if (a_len==b_len && language_equal(a,b,a_len)) {
        *distance=0;
        return S_OK;
    }
    *distance=100;
    WCHAR left[LOCALE_NAME_MAX_LENGTH],right[LOCALE_NAME_MAX_LENGTH];
    int n=resolve_mui_name(a,a_len,left);
    int m=resolve_mui_name(b,b_len,right);
    if (n<=1 || m<=1) return S_OK;
    if (n==m && language_equal(left,right,n-1)) {
        *distance=0;
        return S_OK;
    }
    WCHAR first[LOCALE_NAME_MAX_LENGTH],second[LOCALE_NAME_MAX_LENGTH];
    const LCTYPE fields[]={LOCALE_SISO639LANGNAME,LOCALE_SSCRIPTS};
    for (unsigned i=0;i<ARRAYSIZE(fields);++i) {
        n=GetLocaleInfoEx(left,fields[i],first,ARRAYSIZE(first));
        m=GetLocaleInfoEx(right,fields[i],second,ARRAYSIZE(second));
        if (n<=1 || n!=m || !language_equal(first,second,n-1)) return S_OK;
    }
    *distance=4; /* Default regional distance for the same language and script. */
    return S_OK;
}

HRESULT WINAPI LanguageListAsMuiForm(WCHAR input_separator,HSTRING input,WCHAR output_separator,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!input) return E_POINTER;
    UINT32 length;
    const WCHAR *text=WindowsGetStringRawBuffer(input,&length);
    SIZE_T entries=1;
    for (UINT32 i=0;i<length;++i) if (text[i]==input_separator) ++entries;
    if (entries>UINT_MAX/LOCALE_NAME_MAX_LENGTH) return E_OUTOFMEMORY;
    SIZE_T capacity=entries*LOCALE_NAME_MAX_LENGTH;
    WCHAR *names=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(WCHAR));
    if (!names) return E_OUTOFMEMORY;
    UINT32 start=0, used=0;
    for (UINT32 i=0;i<=length;++i) {
        if (i<length && text[i]!=input_separator) continue;
        UINT32 units=i-start;
        if (units && units<LOCALE_NAME_MAX_LENGTH) {
            WCHAR tag[LOCALE_NAME_MAX_LENGTH], resolved[LOCALE_NAME_MAX_LENGTH];
            language_copy(tag,text+start,units*sizeof(WCHAR));
            tag[units]=0;
            BOOL valid=language_length(tag)==units;
            int size=valid ? resolve_mui_name(tag,units,resolved) : 0;
            if (valid && size<=1 && private_language(tag)) {
                language_copy(resolved,tag,(units+1)*sizeof(WCHAR));
                size=units+1;
            }
            if (size>1) {
                BOOL duplicate=FALSE;
                for (UINT32 j=0;j<used;j+=(UINT32)language_length(names+j)+1) {
                    if (language_equal(resolved,names+j,size-1)) {duplicate=TRUE; break;}
                }
                if (!duplicate) {
                    language_copy(names+used,resolved,size*sizeof(WCHAR));
                    used+=size;
                }
            }
        }
        start=i+1;
    }
    HRESULT result=E_INVALIDARG;
    if (used) {
        for (UINT32 i=0;i+1<used;++i) if (!names[i]) names[i]=output_separator;
        result=WindowsCreateString(names,used-1,out);
    }
    HeapFree(GetProcessHeap(),0,names);
    return result;
}

HRESULT WINAPI Bcp47IsWellFormed(HSTRING tag,BOOL *out)
{
    if (!out) return E_POINTER;
    UINT32 length;
    const WCHAR *s=WindowsGetStringRawBuffer(tag,&length),*script=NULL;
    *out=tag_parts(s,length,&script);
    return S_OK;
}

/* Canonical subtag casing and singleton order. Keep the entire private-use
 * suffix together, regardless of the length of its components. */
static HRESULT normalized_tag(HSTRING tag,BOOL language_only,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    UINT32 length;
    const WCHAR *s=WindowsGetStringRawBuffer(tag,&length),*script=NULL;
    if (!tag_parts(s,length,&script)) return E_INVALIDARG;
    WCHAR *text=HeapAlloc(GetProcessHeap(),0,(SIZE_T)length*sizeof(WCHAR));
    if (!text) return E_OUTOFMEMORY;
    UINT32 used=0;
    struct { UINT32 start,end; } extensions[37];
    ULONGLONG present=0;
    for (UINT32 i=0;i<length;) {
        UINT32 first=i;
        while (i<length && s[i]!='-') ++i;
        if (i-first==1) {
            if (language_only) break;
            WCHAR key=language_lower(s[first]);
            unsigned slot=key=='x' ? 36 : key<='9' ? key-'0' : key-'a'+10;
            if (key=='x') i=length;
            while (i<length && !(i+2<length && s[i+2]=='-')) {
                ++i;
                while (i<length && s[i]!='-') ++i;
            }
            present|=1ull<<slot;
            extensions[slot].start=first;
            extensions[slot].end=i;
        } else {
            if (used) text[used++]='-';
            for (UINT32 j=first;j<i;++j) {
                WCHAR c=language_lower(s[j]);
                if ((first && i-first==2) || (s+j==script)) c-='a'-'A';
                text[used++]=c;
            }
            if (language_only) break;
        }
        if (i<length) ++i;
    }
    for (unsigned k=0;k<ARRAYSIZE(extensions);++k) {
        if (!(present & (1ull<<k))) continue;
        if (used) text[used++]='-';
        for (UINT32 j=extensions[k].start;j<extensions[k].end;++j) text[used++]=language_lower(s[j]);
    }
    HRESULT hr=WindowsCreateString(text,used,out);
    HeapFree(GetProcessHeap(),0,text);
    return hr;
}

HRESULT WINAPI Bcp47Normalize(HSTRING tag,HSTRING *out)
{
    return normalized_tag(tag,FALSE,out);
}

HRESULT WINAPI Bcp47GetIsoLanguageCode(HSTRING tag,HSTRING *out)
{
    return normalized_tag(tag,TRUE,out);
}

HRESULT WINAPI Bcp47GetExtensionSubstring(HSTRING tag,WCHAR key,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    UINT32 length;
    const WCHAR *s=WindowsGetStringRawBuffer(tag,&length),*script=NULL;
    if (!tag_parts(s,length,&script)) return E_INVALIDARG;
    key=language_lower(key);
    UINT32 start=0,end=length;
    for (UINT32 i=0;i<length;) {
        UINT32 first=i;
        while (i<length && s[i]!='-') ++i;
        if (i-first==1) {
            if (start) {end=first-1;break;}
            WCHAR singleton=language_lower(s[first]);
            if (singleton==key) start=i+1;
            /* Private-use subtags can contain one-character components. */
            if (singleton=='x') break;
        }
        if (i<length) ++i;
    }
    if (!start) return S_OK;
    WCHAR *part=HeapAlloc(GetProcessHeap(),0,(SIZE_T)(end-start)*sizeof(WCHAR));
    if (!part) return E_OUTOFMEMORY;
    for (UINT32 i=start;i<end;++i) part[i-start]=language_lower(s[i]);
    HRESULT hr=WindowsCreateString(part,end-start,out);
    HeapFree(GetProcessHeap(),0,part);
    return hr;
}

HRESULT WINAPI Bcp47GetIsoScriptCode(HSTRING tag,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    UINT32 length;
    const WCHAR *s=WindowsGetStringRawBuffer(tag,&length),*script=NULL;
    if (!tag_parts(s,length,&script)) return E_INVALIDARG;
    WCHAR codes[LOCALE_NAME_MAX_LENGTH],locale[LOCALE_NAME_MAX_LENGTH];
    if (!script) {
        if (resolve_mui_name(s,length,locale)<=1 ||
            GetLocaleInfoEx(locale,LOCALE_SSCRIPTS,codes,ARRAYSIZE(codes))<5) return E_INVALIDARG;
        script=codes;
    }
    WCHAR name[4];
    for (unsigned i=0;i<4;++i) name[i]=language_lower(script[i]);
    name[0]-='a'-'A';
    return WindowsCreateString(name,4,out);
}

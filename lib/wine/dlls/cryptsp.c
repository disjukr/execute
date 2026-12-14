/* CryptoAPI verification contexts backed by Wine's rsaenh CSP.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <ntsecapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define WINE_DEFAULT_DEBUG_CHANNEL(channel)
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#undef RtlGenRandom
#define RtlGenRandom(buffer,count) (BCryptGenRandom(NULL,(BYTE *)(buffer),count,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0)

void *malloc(size_t size) { return HeapAlloc(GetProcessHeap(),0,size); }
void free(void *ptr) { if (ptr) HeapFree(GetProcessHeap(),0,ptr); }
void *_aligned_malloc(size_t size,size_t alignment)
{
    if (!alignment || size>SIZE_MAX-alignment-sizeof(void *)) return NULL;
    void *base=malloc(size+alignment+sizeof(void *));
    if (!base) return NULL;
    void **p=(void **)(((uintptr_t)base+sizeof(void *)+alignment-1)&~(alignment-1));
    p[-1]=base;
    return p;
}
void _aligned_free(void *ptr) { if (ptr) free(((void **)ptr)[-1]); }

static void provider_copy(char *dst,const char *src,int size)
{
    int i=0;
    while (i+1<size && src[i]) { dst[i]=src[i]; i++; }
    dst[i]=0;
}
#include "wine-rsaenh.inc"

static BOOL fail(DWORD error) { SetLastError(error); return FALSE; }

/* The provider catalogue describes only the personalities actually linked.
 * No host CSP DLLs or private key containers are opened. */
static const struct {
    DWORD type;
    const WCHAR *wide;
    const char *ansi;
} providers[]={
    {PROV_RSA_FULL,MS_STRONG_PROV_W,MS_STRONG_PROV_A},
    {PROV_RSA_FULL,MS_ENHANCED_PROV_W,MS_ENHANCED_PROV_A},
    {PROV_RSA_FULL,MS_DEF_PROV_W,MS_DEF_PROV_A},
    {PROV_RSA_AES,MS_ENH_RSA_AES_PROV_W,MS_ENH_RSA_AES_PROV_A},
    {PROV_RSA_SCHANNEL,MS_DEF_RSA_SCHANNEL_PROV_W,MS_DEF_RSA_SCHANNEL_PROV_A},
};

static BOOL provider_name(DWORD index,WCHAR *name,DWORD *size)
{
    const WCHAR *src=providers[index].wide;
    DWORD bytes=(lstrlenW(src)+1)*sizeof(WCHAR);
    if (name && *size<bytes) {
        *size=bytes;
        return fail(ERROR_MORE_DATA);
    }
    *size=bytes;
    if (name) memcpy(name,src,bytes);
    return TRUE;
}

BOOL WINAPI guest_GetDefaultProviderW(DWORD type,DWORD *reserved,DWORD flags,WCHAR *name,DWORD *size)
{
    if (reserved || !size) return fail(ERROR_INVALID_PARAMETER);
    if (flags&~(CRYPT_USER_DEFAULT|CRYPT_MACHINE_DEFAULT)) return fail(NTE_BAD_FLAGS);
    if (type>999) return fail(NTE_BAD_PROV_TYPE);
    for (DWORD i=0;i<ARRAY_SIZE(providers);i++)
        if (providers[i].type==type) return provider_name(i,name,size);
    return fail(NTE_PROV_TYPE_NOT_DEF);
}

BOOL WINAPI guest_EnumProvidersW(DWORD i,DWORD *reserved,DWORD flags,DWORD *type,WCHAR *name,DWORD *size)
{
    if (reserved || !size || !type) return fail(ERROR_INVALID_PARAMETER);
    if (flags) return fail(NTE_BAD_FLAGS);
    if (i>=ARRAY_SIZE(providers)) return fail(ERROR_NO_MORE_ITEMS);
    *type=providers[i].type;
    return provider_name(i,name,size);
}

BOOL WINAPI guest_AcquireContextW(HCRYPTPROV *out,LPCWSTR container,LPCWSTR name,DWORD type,DWORD flags)
{
    if (!out) return fail(ERROR_INVALID_PARAMETER);
    if (!type || type>999) return fail(NTE_BAD_PROV_TYPE);
    if ((flags & CRYPT_VERIFYCONTEXT)!=CRYPT_VERIFYCONTEXT) return fail(NTE_BAD_KEYSET);
    if ((container && *container) || (flags & ~(CRYPT_VERIFYCONTEXT|CRYPT_SILENT|CRYPT_MACHINE_KEYSET)))
        return fail(NTE_BAD_FLAGS);
    if (name && !lstrcmpiW(name,MS_ENH_RSA_AES_PROV_XP_W)) name=MS_ENH_RSA_AES_PROV_W;
    for (DWORD i=0;i<ARRAY_SIZE(providers);i++) {
        if (name && *name && lstrcmpiW(name,providers[i].wide)) continue;
        if (type!=providers[i].type) {
            if (name && *name) return fail(NTE_PROV_TYPE_NO_MATCH);
            continue;
        }
        VTableProvStruc table={.Version=3,.dwProvType=type,.pszProvName=(LPSTR)providers[i].ansi};
        return RSAENH_CPAcquireContext(out,NULL,flags,&table);
    }
    return fail(name && *name ? NTE_KEYSET_NOT_DEF : NTE_PROV_TYPE_NOT_DEF);
}

BOOL WINAPI guest_AcquireContextA(HCRYPTPROV *out,LPCSTR container,LPCSTR name,DWORD type,DWORD flags)
{
    WCHAR wide[MAX_PATH];
    if (name && !MultiByteToWideChar(CP_ACP,0,name,-1,wide,ARRAY_SIZE(wide))) return FALSE;
    return guest_AcquireContextW(out,container && *container ? L"*" : NULL,name ? wide : NULL,type,flags);
}

/* A single guest CSP owns these handles. Its hash/key objects already retain
 * their provider, so calls do not need a second pointer-based handle table. */
static HCRYPTPROV provider_of(ULONG_PTR handle,DWORD magic)
{
    OBJECTHDR *obj;
    HCRYPTPROV provider=0;
    EnterCriticalSection(&handle_table.mutex);
    if (lookup_handle(&handle_table,handle,magic,&obj))
        provider=magic==RSAENH_MAGIC_HASH ? ((CRYPTHASH *)obj)->hProv : ((CRYPTKEY *)obj)->hProv;
    LeaveCriticalSection(&handle_table.mutex);
    if (!provider) SetLastError(magic==RSAENH_MAGIC_HASH ? NTE_BAD_HASH : NTE_BAD_KEY);
    return provider;
}

BOOL WINAPI guest_CreateHash(HCRYPTPROV provider,ALG_ID alg,HCRYPTKEY key,DWORD flags,HCRYPTHASH *out)
{
    if (!out) return fail(ERROR_INVALID_PARAMETER);
    return RSAENH_CPCreateHash(provider,alg,key,flags,out);
}
BOOL WINAPI guest_HashData(HCRYPTHASH hash,const BYTE *data,DWORD bytes,DWORD flags)
{
    if (!data && bytes) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(hash,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPHashData(provider,hash,data,bytes,flags);
}
BOOL WINAPI guest_HashSessionKey(HCRYPTHASH hash,HCRYPTKEY key,DWORD flags)
{
    HCRYPTPROV provider=provider_of(hash,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPHashSessionKey(provider,hash,key,flags);
}
BOOL WINAPI guest_Encrypt(HCRYPTKEY key,HCRYPTHASH hash,BOOL final,DWORD flags,BYTE *data,DWORD *size,DWORD capacity)
{
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(key,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPEncrypt(provider,key,hash,final,flags,data,size,capacity);
}
BOOL WINAPI guest_Decrypt(HCRYPTKEY key,HCRYPTHASH hash,BOOL final,DWORD flags,BYTE *data,DWORD *size)
{
    if (!data || !size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(key,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPDecrypt(provider,key,hash,final,flags,data,size);
}
BOOL WINAPI guest_ExportKey(HCRYPTKEY key,HCRYPTKEY pub,DWORD type,DWORD flags,BYTE *out,DWORD *size)
{
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(key,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPExportKey(provider,key,pub,type,flags,out,size);
}
BOOL WINAPI guest_SignHashW(HCRYPTHASH hash,DWORD spec,LPCWSTR text,DWORD flags,BYTE *out,DWORD *size)
{
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(hash,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPSignHash(provider,hash,spec,text,flags,out,size);
}
BOOL WINAPI guest_VerifySignatureW(HCRYPTHASH hash,const BYTE *sig,DWORD len,HCRYPTKEY key,LPCWSTR text,DWORD flags)
{
    if (!sig) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(hash,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPVerifySignature(provider,hash,sig,len,key,text,flags);
}
BOOL WINAPI guest_VerifySignatureA(HCRYPTHASH hash,const BYTE *sig,DWORD len,HCRYPTKEY key,LPCSTR text,DWORD flags)
{
    WCHAR *description=NULL;
    if (text) {
        int count=MultiByteToWideChar(CP_ACP,0,text,-1,NULL,0);
        if (!count) return FALSE;
        if (!(description=malloc(count*sizeof(WCHAR)))) return fail(ERROR_OUTOFMEMORY);
        if (!MultiByteToWideChar(CP_ACP,0,text,-1,description,count)) { free(description); return FALSE; }
    }
    BOOL result=guest_VerifySignatureW(hash,sig,len,key,description,flags);
    free(description);
    return result;
}

BOOL WINAPI guest_GetHashParam(HCRYPTHASH object,DWORD param,BYTE *out,DWORD *size,DWORD flags)
{
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPGetHashParam(provider,object,param,out,size,flags);
}
BOOL WINAPI guest_SetHashParam(HCRYPTHASH object,DWORD param,const BYTE *data,DWORD flags)
{
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPSetHashParam(provider,object,param,(BYTE *)data,flags);
}
BOOL WINAPI guest_DuplicateHash(HCRYPTHASH object,DWORD *reserved,DWORD flags,HCRYPTHASH *out)
{
    if (reserved || !out) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPDuplicateHash(provider,object,reserved,flags,out);
}
BOOL WINAPI guest_DestroyHash(HCRYPTHASH object)
{
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_HASH);
    return provider && RSAENH_CPDestroyHash(provider,object);
}

BOOL WINAPI guest_GetKeyParam(HCRYPTKEY object,DWORD param,BYTE *out,DWORD *size,DWORD flags)
{
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPGetKeyParam(provider,object,param,out,size,flags);
}
BOOL WINAPI guest_SetKeyParam(HCRYPTKEY object,DWORD param,const BYTE *data,DWORD flags)
{
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPSetKeyParam(provider,object,param,(BYTE *)data,flags);
}
BOOL WINAPI guest_DuplicateKey(HCRYPTKEY object,DWORD *reserved,DWORD flags,HCRYPTKEY *out)
{
    if (reserved || !out) return fail(ERROR_INVALID_PARAMETER);
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPDuplicateKey(provider,object,reserved,flags,out);
}
BOOL WINAPI guest_DestroyKey(HCRYPTKEY object)
{
    HCRYPTPROV provider=provider_of(object,RSAENH_MAGIC_KEY);
    return provider && RSAENH_CPDestroyKey(provider,object);
}

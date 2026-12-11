/* CryptoAPI verification contexts over Wine's BCrypt/SymCrypt provider.
 * Guest handles never reference a host key container or CSP. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>

__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
static RTL_CRITICAL_SECTION lock={.LockCount=-1};

struct entry {
    struct entry *next;
    ULONG_PTR id;
    DWORD provider;
    ALG_ID algorithm;
    DWORD length;
    BCRYPT_HASH_HANDLE hash;
    BOOL finished;
    BYTE digest[64];
};
static struct entry *objects;
static ULONG_PTR serial;

static BOOL fail(DWORD error)
{
    SetLastError(error);
    return FALSE;
}

static struct entry *lookup(ULONG_PTR id,BOOL hash)
{
    for (struct entry *item=objects;item;item=item->next)
        if (item->id==id && !!item->algorithm==hash) return item;
    return NULL;
}

static struct entry *insert(DWORD provider,ALG_ID algorithm)
{
    struct entry *item=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*item));
    if (!item) return NULL;
    item->provider=provider;
    item->algorithm=algorithm;
    item->id=++serial;
    item->next=objects;
    objects=item;
    return item;
}

static BOOL remove_object(ULONG_PTR id,BOOL hash)
{
    RtlEnterCriticalSection(&lock);
    struct entry **slot=&objects;
    while (*slot && ((*slot)->id!=id || !!(*slot)->algorithm!=hash)) slot=&(*slot)->next;
    struct entry *item=*slot;
    if (item) *slot=item->next;
    RtlLeaveCriticalSection(&lock);
    if (!item) return fail(ERROR_INVALID_PARAMETER);
    if (item->hash) BCryptDestroyHash(item->hash);
    HeapFree(GetProcessHeap(),0,item);
    return TRUE;
}

BOOL WINAPI guest_acquire(HCRYPTPROV *out,LPCWSTR container,LPCWSTR name,DWORD provider,DWORD flags)
{
    if (!out) return fail(ERROR_INVALID_PARAMETER);
    if (provider!=PROV_RSA_FULL && provider!=PROV_RSA_AES) return fail(NTE_PROV_TYPE_NOT_DEF);
    if (name && *name) return fail(NTE_KEYSET_NOT_DEF);
    if ((container && *container) || !(flags&CRYPT_VERIFYCONTEXT)) return fail(NTE_BAD_KEYSET);
    if ((flags&~CRYPT_SILENT)!=CRYPT_VERIFYCONTEXT) return fail(NTE_BAD_FLAGS);
    RtlEnterCriticalSection(&lock);
    struct entry *item=insert(provider,0);
    if (item) *out=item->id;
    RtlLeaveCriticalSection(&lock);
    return item ? TRUE : fail(ERROR_NOT_ENOUGH_MEMORY);
}

BOOL WINAPI guest_release(HCRYPTPROV provider,DWORD flags)
{
    if (flags) return fail(NTE_BAD_FLAGS);
    return remove_object(provider,FALSE);
}

BOOL WINAPI guest_create_hash(HCRYPTPROV provider,ALG_ID algorithm,HCRYPTKEY key,DWORD flags,HCRYPTHASH *out)
{
    if (!out) return fail(ERROR_INVALID_PARAMETER);
    if (flags) return fail(NTE_BAD_FLAGS);
    if (key) return fail(NTE_BAD_KEY);
    RtlEnterCriticalSection(&lock);
    struct entry *context=lookup(provider,FALSE);
    DWORD type=context ? context->provider : 0;
    RtlLeaveCriticalSection(&lock);
    if (!type) return fail(ERROR_INVALID_PARAMETER);
    const WCHAR *name;
    DWORD size;
    switch (algorithm) {
    case CALG_MD5: name=BCRYPT_MD5_ALGORITHM; size=16; break;
    case CALG_SHA1: name=BCRYPT_SHA1_ALGORITHM; size=20; break;
    case CALG_SHA_256: name=BCRYPT_SHA256_ALGORITHM; size=32; break;
    case CALG_SHA_384: name=BCRYPT_SHA384_ALGORITHM; size=48; break;
    case CALG_SHA_512: name=BCRYPT_SHA512_ALGORITHM; size=64; break;
    default: return fail(NTE_BAD_ALGID);
    }
    if (size>20 && type!=PROV_RSA_AES) return fail(NTE_BAD_ALGID);
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_HASH_HANDLE hash;
    if (BCryptOpenAlgorithmProvider(&alg,name,NULL,0)) return fail(NTE_BAD_ALGID);
    NTSTATUS status=BCryptCreateHash(alg,&hash,NULL,0,NULL,0,0);
    BCryptCloseAlgorithmProvider(alg,0);
    if (status) return fail(NTE_FAIL);
    RtlEnterCriticalSection(&lock);
    struct entry *item=insert(type,algorithm);
    if (item) {
        item->hash=hash;
        item->length=size;
        *out=item->id;
    }
    RtlLeaveCriticalSection(&lock);
    if (item) return TRUE;
    BCryptDestroyHash(hash);
    return fail(ERROR_NOT_ENOUGH_MEMORY);
}

BOOL WINAPI guest_destroy_hash(HCRYPTHASH hash) { return remove_object(hash,TRUE); }

BOOL WINAPI guest_hash_data(HCRYPTHASH hash,const BYTE *bytes,DWORD size,DWORD flags)
{
    if (flags) return fail(NTE_BAD_FLAGS);
    if (!bytes && size) return fail(ERROR_INVALID_PARAMETER);
    RtlEnterCriticalSection(&lock);
    struct entry *item=lookup(hash,TRUE);
    DWORD error=!item ? ERROR_INVALID_PARAMETER : item->finished ? NTE_BAD_HASH_STATE :
        size && BCryptHashData(item->hash,(BYTE *)bytes,size,0) ? NTE_FAIL : 0;
    RtlLeaveCriticalSection(&lock);
    return error ? fail(error) : TRUE;
}

BOOL WINAPI guest_hash_param(HCRYPTHASH hash,DWORD param,BYTE *out,DWORD *length,DWORD flags)
{
    if (!length) return fail(ERROR_INVALID_PARAMETER);
    if (flags) return fail(NTE_BAD_FLAGS);
    if (param!=HP_HASHVAL && param!=HP_HASHSIZE && param!=HP_ALGID) return fail(NTE_BAD_TYPE);
    RtlEnterCriticalSection(&lock);
    struct entry *item=lookup(hash,TRUE);
    DWORD error=0;
    if (!item) error=ERROR_INVALID_PARAMETER;
    else {
        DWORD needed=param==HP_HASHVAL ? item->length : sizeof(DWORD);
        if (out && *length<needed) error=ERROR_MORE_DATA;
        else if (out) {
            const BYTE *source=param==HP_ALGID ? (BYTE *)&item->algorithm : (BYTE *)&item->length;
            if (param==HP_HASHVAL) {
                if (!item->finished && BCryptFinishHash(item->hash,item->digest,needed,0)) error=NTE_FAIL;
                if (!error) item->finished=TRUE;
                source=item->digest;
            }
            if (!error) for (DWORD i=0;i<needed;i++) out[i]=source[i];
        }
        *length=needed;
    }
    RtlLeaveCriticalSection(&lock);
    return error ? fail(error) : TRUE;
}

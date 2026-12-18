#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>

static FARPROC required(HMODULE dll,const char *name)
{
    FARPROC proc=dll ? GetProcAddress(dll,name) : NULL;
    if (!proc) ExitProcess(1);
    return proc;
}

#include "cryptsp-hash-probe.h"
#include "crypt32-probe.h"

static void check_cng(void)
{
    struct { BCRYPT_ALG_HANDLE value; DWORD guard; } alg={NULL,11};
    struct { BCRYPT_HASH_HANDLE value; DWORD guard; } hash={NULL,12};
    struct { BOOLEAN enabled; BYTE guard; } policy={42,13};
    ULONG size,got;
    BYTE digest[32];
    static const BYTE expected[]={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,
        0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,
        0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    if (BCryptGetFipsAlgorithmMode(&policy.enabled) || policy.enabled || policy.guard!=13 ||
        BCryptOpenAlgorithmProvider(&alg.value,BCRYPT_SHA256_ALGORITHM,NULL,0) || !alg.value || alg.guard!=11)
        ExitProcess(21);
    if (BCryptGetProperty(alg.value,BCRYPT_HASH_LENGTH,(BYTE *)&size,sizeof(size),&got,0) ||
        got!=sizeof(size) || size!=sizeof(digest) ||
        BCryptCreateHash(alg.value,&hash.value,NULL,0,NULL,0,0) || !hash.value || hash.guard!=12 ||
        BCryptHashData(hash.value,(BYTE *)"abc",3,0) ||
        BCryptFinishHash(hash.value,digest,sizeof(digest),0) ||
        BCryptDestroyHash(hash.value) || BCryptCloseAlgorithmProvider(alg.value,0)) ExitProcess(22);
    for (unsigned i=0;i<sizeof(digest);i++) if (digest[i]!=expected[i]) ExitProcess(23);
}

void start(void)
{
    struct { HCRYPTPROV provider; DWORD guard; } p={0,43};
    struct { HCRYPTHASH hash; DWORD guard; } h={0,44};
    if (!CryptAcquireContextW(&p.provider,NULL,NULL,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) ||
        p.guard!=43 || !CryptCreateHash(p.provider,CALG_SHA_256,0,0,&h.hash) ||
        h.guard!=44 || !CryptDestroyHash(h.hash) || !CryptReleaseContext(p.provider,0))
        ExitProcess(2);
    check_compiler_hash();
    check_cng();
    check_cert_store(LoadLibraryW(L"crypt32.dll"));
    ExitProcess(42);
}

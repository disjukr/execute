#include <windows.h>
#include <wincrypt.h>

static FARPROC required(HMODULE dll,const char *name)
{
    FARPROC proc=dll ? GetProcAddress(dll,name) : NULL;
    if (!proc) ExitProcess(1);
    return proc;
}

#include "cryptsp-hash-probe.h"

void start(void)
{
    struct { HCRYPTPROV provider; DWORD guard; } p={0,43};
    struct { HCRYPTHASH hash; DWORD guard; } h={0,44};
    if (!CryptAcquireContextW(&p.provider,NULL,NULL,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) ||
        p.guard!=43 || !CryptCreateHash(p.provider,CALG_SHA_256,0,0,&h.hash) ||
        h.guard!=44 || !CryptDestroyHash(h.hash) || !CryptReleaseContext(p.provider,0))
        ExitProcess(2);
    check_compiler_hash();
    ExitProcess(42);
}

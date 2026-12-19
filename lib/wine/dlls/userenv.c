/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Execute models a local profile without roaming, mandatory or
 * temporary profile flags, matching Wine's GetProfileType. */
#include <windows.h>
#include <bcrypt.h>
#define FIXME(...) ((void)0)
#include "wine-functions.inc"

/* Package identities are independent of profile installation. The seven
 * package subauthorities are the first 28 bytes of the SHA-256 digest of
 * the lowercase UTF-16 name, without its terminator. Allocate through the
 * normal SID API so callers can release the result with FreeSid. */
HRESULT WINAPI DeriveAppContainerSidFromAppContainerName(PCWSTR name, PSID *result)
{
    SID_IDENTIFIER_AUTHORITY package_authority={SECURITY_APP_PACKAGE_AUTHORITY};
    WCHAR lower[64];
    DWORD digest[8];
    BCRYPT_HASH_HANDLE hash;
    unsigned length=0;
    if (!name || !result) return E_INVALIDARG;
    while (length<=ARRAYSIZE(lower) && name[length]) length++;
    if (!length || length>ARRAYSIZE(lower)) return E_INVALIDARG;
    int count=LCMapStringW(LOCALE_INVARIANT,LCMAP_LOWERCASE,name,length,lower,ARRAYSIZE(lower));
    if (!count) return HRESULT_FROM_WIN32(GetLastError());

    NTSTATUS status=BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&hash,NULL,0,NULL,0,0);
    if (status) return HRESULT_FROM_NT(status);
    status=BCryptHashData(hash,(BYTE *)lower,count*sizeof(WCHAR),0);
    if (!status) status=BCryptFinishHash(hash,(BYTE *)digest,sizeof(digest),0);
    BCryptDestroyHash(hash);
    if (status) return HRESULT_FROM_NT(status);
    if (!AllocateAndInitializeSid(&package_authority,8,SECURITY_APP_PACKAGE_BASE_RID,
                                 digest[0],digest[1],digest[2],digest[3],digest[4],digest[5],digest[6],result))
        return HRESULT_FROM_WIN32(GetLastError());
    return S_OK;
}

/* Serialize cooperating guest policy readers by scope. Each acquisition
 * owns a handle, even for a recursive acquisition by the same thread. */
HANDLE WINAPI EnterCriticalPolicySection(BOOL machine)
{
    HANDLE lock=CreateMutexW(NULL,FALSE,machine ? L"Global\\MachinePolicyMutex" : L"Local\\UserPolicyMutex");
    if (!lock) return NULL;
    DWORD result=WaitForSingleObject(lock,INFINITE);
    if (result==WAIT_OBJECT_0 || result==WAIT_ABANDONED) return lock;
    DWORD error=GetLastError();
    CloseHandle(lock);
    SetLastError(error);
    return NULL;
}

BOOL WINAPI LeaveCriticalPolicySection(HANDLE lock)
{
    return ReleaseMutex(lock) && CloseHandle(lock);
}

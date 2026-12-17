/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine's CSP owns the verification contexts, hashes and keys. Its handles
 * are indices but the output slots are ULONG_PTR, four bytes in PE32. */
#include <wincrypt.h>
#include <bcrypt.h>

/* Reuse the guest's Wine BCrypt provider. Hash and algorithm handles are
 * pointers into the low guest heap. Only the output slot changes width. */
#define CNG(name) \
    __typeof__(&name) fn=(void *)native_export(L"bcrypt.dll",#name); \
    if (!fn) return (NTSTATUS)0xc000007a;
#define CNG_CALL(name,...) S(name) { CNG(name) return fn(__VA_ARGS__); }
#define CNG_HANDLE(name,slot,...) S(name) { \
    CNG(name) \
    void *result=NULL; \
    NTSTATUS status=fn(__VA_ARGS__); \
    if (status>=0 && a[slot]) *(DWORD *)P(slot)=ptr32(result); \
    return status; \
}
CNG_HANDLE(BCryptOpenAlgorithmProvider,0,a[0]?&result:NULL,P(1),P(2),a[3])
CNG_HANDLE(BCryptCreateHash,1,P(0),a[1]?&result:NULL,P(2),a[3],P(4),a[5],a[6])
CNG_CALL(BCryptCloseAlgorithmProvider,P(0),a[1])
CNG_CALL(BCryptGetFipsAlgorithmMode,P(0))
CNG_CALL(BCryptGenRandom,P(0),P(1),a[2],a[3])
CNG_CALL(BCryptGetProperty,P(0),P(1),P(2),a[3],P(4),a[5])
CNG_CALL(BCryptHashData,P(0),P(1),a[2],a[3])
CNG_CALL(BCryptFinishHash,P(0),P(1),a[2],a[3])
CNG_CALL(BCryptDestroyHash,P(0))
#undef CNG_HANDLE
#undef CNG_CALL
#undef CNG

#define CSP(name) \
    __typeof__(&name) fn=(void *)native_export(L"cryptsp.dll",#name); \
    if (!fn) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
#define CSP_CALL(name,...) S(name) { CSP(name) return fn(__VA_ARGS__); }
#define CSP_HANDLE(name,slot,...) S(name) { \
    CSP(name) \
    if (!a[slot]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } \
    ULONG_PTR result; \
    if (!fn(__VA_ARGS__)) return FALSE; \
    *(DWORD *)P(slot)=ptr32((void *)result); \
    return TRUE; \
}
CSP_HANDLE(CryptAcquireContextW,0,&result,P(1),P(2),a[3],a[4])
CSP_HANDLE(CryptAcquireContextA,0,&result,P(1),P(2),a[3],a[4])
CSP_CALL(CryptReleaseContext,a[0],a[1])
CSP_CALL(CryptGetDefaultProviderW,a[0],P(1),a[2],P(3),P(4))
CSP_CALL(CryptEnumProvidersW,a[0],P(1),a[2],P(3),P(4),P(5))
CSP_CALL(CryptGetProvParam,a[0],a[1],P(2),P(3),a[4])
CSP_CALL(CryptGenRandom,a[0],a[1],P(2))
CSP_HANDLE(CryptCreateHash,4,a[0],a[1],a[2],a[3],&result)
CSP_CALL(CryptHashData,a[0],P(1),a[2],a[3])
CSP_CALL(CryptHashSessionKey,a[0],a[1],a[2])
CSP_CALL(CryptGetHashParam,a[0],a[1],P(2),P(3),a[4])
CSP_CALL(CryptDestroyHash,a[0])
CSP_HANDLE(CryptDuplicateHash,3,a[0],P(1),a[2],&result)
CSP_HANDLE(CryptGenKey,3,a[0],a[1],a[2],&result)
CSP_HANDLE(CryptGetUserKey,2,a[0],a[1],&result)
CSP_HANDLE(CryptDeriveKey,4,a[0],a[1],a[2],a[3],&result)
CSP_HANDLE(CryptImportKey,5,a[0],P(1),a[2],a[3],a[4],&result)
CSP_CALL(CryptExportKey,a[0],a[1],a[2],a[3],P(4),P(5))
CSP_CALL(CryptGetKeyParam,a[0],a[1],P(2),P(3),a[4])
CSP_CALL(CryptDestroyKey,a[0])
CSP_HANDLE(CryptDuplicateKey,3,a[0],P(1),a[2],&result)
CSP_CALL(CryptEncrypt,a[0],a[1],a[2],a[3],P(4),P(5),a[6])
CSP_CALL(CryptDecrypt,a[0],a[1],a[2],a[3],P(4),P(5))
CSP_CALL(CryptSignHashW,a[0],a[1],P(2),a[3],P(4),P(5))
CSP_CALL(CryptVerifySignatureW,a[0],P(1),a[2],a[3],P(4),a[5])
CSP_CALL(CryptVerifySignatureA,a[0],P(1),a[2],a[3],P(4),a[5])

/* Only the pointer-bearing CryptoAPI parameters need repacking. */
static CRYPT_DATA_BLOB blob32(const DWORD *words)
{
    return (CRYPT_DATA_BLOB){words[0],ULongToPtr(words[1])};
}
S(CryptSetKeyParam) {
    CSP(CryptSetKeyParam)
    const void *data=P(2);
    CRYPT_DATA_BLOB blob;
    if (data && (a[1]==KP_SALT_EX || a[1]==KP_CLIENT_RANDOM || a[1]==KP_SERVER_RANDOM)) {
        blob=blob32(data);
        data=&blob;
    }
    return fn(a[0],a[1],data,a[3]);
}
S(CryptSetHashParam) {
    CSP(CryptSetHashParam)
    const DWORD *words=P(2);
    const void *data=words;
    CRYPT_DATA_BLOB blob;
    HMAC_INFO info;
    if (words && (a[1]==HP_TLS1PRF_SEED || a[1]==HP_TLS1PRF_LABEL)) {
        blob=blob32(words);
        data=&blob;
    } else if (words && a[1]==HP_HMAC_INFO) {
        info=(HMAC_INFO){words[0],ULongToPtr(words[1]),words[2],ULongToPtr(words[3]),words[4]};
        data=&info;
    }
    return fn(a[0],a[1],data,a[3]);
}
S(CryptSetProvParam) {
    CSP(CryptSetProvParam)
    SECURITY_DESCRIPTOR sd;
    const void *data=a[1]==PP_KEYSET_SEC_DESCR ? descriptor32(&sd,P(2)) : P(2);
    return fn(a[0],a[1],data,a[3]);
}
#undef CSP_HANDLE
#undef CSP_CALL
#undef CSP

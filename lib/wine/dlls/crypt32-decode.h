/* Adapt Wine crypt32/decode.c to the guest heap and CRT.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <snmp.h>
#include <stdarg.h>

#define WINE_DEFAULT_DEBUG_CHANNEL(name)
#define WINE_DECLARE_DEBUG_CHANNEL(name)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ALIGN_DWORD_PTR(x) (((x) + sizeof(DWORD_PTR) - 1) & ~(sizeof(DWORD_PTR) - 1))
#ifdef __i386__
#include "../wow64/page-fault.h"
#else
#define __TRY __try
#define __EXCEPT_PAGE_FAULT __except(GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? \
                                     EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
#define __ENDTRY
#endif
#define assert(x) do { if (!(x)) { SetLastError(CRYPT_E_ASN1_CORRUPT); return FALSE; } } while (0)
#define CryptMemAlloc(n) HeapAlloc(GetProcessHeap(), 0, (n))
#define CryptMemRealloc(p,n) HeapReAlloc(GetProcessHeap(), 0, (p), (n))
#define CryptMemFree(p) HeapFree(GetProcessHeap(), 0, (p))
#define isdigit(c) ((c) >= '0' && (c) <= '9')

/* The only format strings used in the decoder are OID components. */
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
static int oid_format(char *buffer, size_t capacity, const char *format, ...)
{
    int count;
    va_list args;
    va_start(args, format);
    count = _vsnprintf(buffer, capacity, format, args);
    va_end(args);
    return count;
}
#define snprintf oid_format
#define sprintf(buffer,...) oid_format(buffer, 32, __VA_ARGS__)
#include "wine-cert-decode.inc"
#undef sprintf
#undef snprintf

/* Return the bounded payload of a single DER element. The caller knows
 * whether a context-specific tag denotes a bit string or a GeneralName. */
static BOOL cert_der_header(const BYTE *p, DWORD remaining, DWORD *header, DWORD *length)
{
    if (remaining<2 || !p[0] || p[1]==0x80 || !CRYPT_GetLen(p,remaining,length)) return FALSE;
    *header=1+GET_LEN_BYTES(p[1]);
    if (*header>remaining || *length>remaining-*header) return FALSE;
    return *header==2 || (*length>=128 && p[2]);
}

/* The decoder also handles indefinite BER lengths for other object types.
 * Certificate input here must be a single bounded DER sequence. Check each
 * constructed value against its parent before Wine's two allocation passes. */
static BOOL cert_der_items(const BYTE *p, DWORD remaining, unsigned depth)
{
    while (remaining)
    {
        DWORD length, header;
        BYTE tag = *p;
        if (!cert_der_header(p, remaining, &header, &length)) return FALSE;
        p += header;
        if (tag & ASN_CONSTRUCTOR)
        {
            if (!depth || !cert_der_items(p, length, depth - 1)) return FALSE;
        }
        /* Issuer and subject unique IDs are implicitly tagged bit strings. */
        else if (tag == ASN_BITSTRING || tag == (ASN_CONTEXT | 1) || tag == (ASN_CONTEXT | 2))
        {
            if (!length || *p > 7 || (length == 1 && *p)) return FALSE;
        }
        else if (tag == ASN_INTEGER && !length) return FALSE;
        else if (tag == ASN_OBJECTIDENTIFIER && (!length || (p[length - 1] & 0x80))) return FALSE;
        p += length;
        remaining -= header + length;
    }
    return TRUE;
}

static BOOL cert_der_valid(const BYTE *p, DWORD size)
{
    DWORD length;
    if (*p == ASN_SEQUENCE && CRYPT_GetLen(p, size, &length) &&
        length == size - 1 - GET_LEN_BYTES(p[1]) && cert_der_items(p, size, 32)) return TRUE;
    SetLastError(CRYPT_E_ASN1_CORRUPT);
    return FALSE;
}

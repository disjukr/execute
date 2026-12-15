/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <rpcndr.h>

static unsigned char *align_output(unsigned char *p, unsigned int mask)
{
    while ((ULONG_PTR)p & mask) *p++ = 0;
    return p;
}

#define ALIGN_LENGTH(n, mask) ((n) = ((n) + (mask)) & ~(mask))
#define ALIGN_POINTER(p, mask) ((p) = align_output(p, mask))
#include "wine-bstr-rpc.inc"
#undef ALIGN_POINTER
#undef ALIGN_LENGTH

/* NDR64 widens only the conformant count. The BSTR length is still in
 * bytes, and the trailing data is padded to a whole number of WCHARs. */
typedef struct {
    ULONGLONG count;
    DWORD bytes, chars;
} bstr_wire64;

ULONG WINAPI BSTR_UserSize64(ULONG *flags, ULONG start, BSTR *value)
{
    return ((start + 7) & ~7u) + sizeof(bstr_wire64) + ((SysStringByteLen(*value) + 1) & ~1u);
}

unsigned char *WINAPI BSTR_UserMarshal64(ULONG *flags, unsigned char *buffer, BSTR *value)
{
    bstr_wire64 *header = (void *)align_output(buffer, 7);
    DWORD bytes = SysStringByteLen(*value);
    header->count = header->chars = (bytes + 1) / 2;
    header->bytes = *value ? bytes : MAXDWORD;
    if (*value) memcpy(header + 1, *value, header->chars * sizeof(WCHAR));
    return (unsigned char *)(header + 1) + header->chars * sizeof(WCHAR);
}

static void check_wire_bytes(ULONG *flags, const unsigned char *p, SIZE_T size)
{
    const USER_MARSHAL_CB *cb = (const USER_MARSHAL_CB *)flags;
    if (cb->Signature != USER_MARSHAL_CB_SIGNATURE || !cb->pStubMsg) return;
    const MIDL_STUB_MESSAGE *stub = cb->pStubMsg;
    const unsigned char *end = stub->BufferEnd;
    if (!end && stub->RpcMsg && stub->RpcMsg->Buffer)
        end = (const unsigned char *)stub->RpcMsg->Buffer + stub->RpcMsg->BufferLength;
    if (end && (p > end || (SIZE_T)(end - p) < size))
        RaiseException(RPC_X_BAD_STUB_DATA, EXCEPTION_NONCONTINUABLE, 0, NULL);
}

static unsigned char *read_bstr(ULONG *flags, unsigned char *p, BSTR *value,
                                ULONGLONG count, DWORD bytes, DWORD chars)
{
    if (count != chars || chars != (bytes == MAXDWORD ? 0 : (bytes + 1) / 2))
        RaiseException(RPC_X_BAD_STUB_DATA, EXCEPTION_NONCONTINUABLE, 0, NULL);
    check_wire_bytes(flags, p, (SIZE_T)chars * sizeof(WCHAR));
    BSTR result = NULL;
    if (bytes != MAXDWORD && !(result = SysAllocStringByteLen((const char *)p, bytes)))
        RaiseException(E_OUTOFMEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
    SysFreeString(*value);
    *value = result;
    return p + (SIZE_T)chars * sizeof(WCHAR);
}

unsigned char *WINAPI BSTR_UserUnmarshal(ULONG *flags, unsigned char *p, BSTR *value)
{
    p = (void *)(((ULONG_PTR)p + 3) & ~(ULONG_PTR)3);
    check_wire_bytes(flags, p, sizeof(bstr_wire_t));
    const bstr_wire_t *header = (const void *)p;
    return read_bstr(flags, p + sizeof(*header), value, header->len, header->byte_len, header->len2);
}

unsigned char *WINAPI BSTR_UserUnmarshal64(ULONG *flags, unsigned char *p, BSTR *value)
{
    p = (void *)(((ULONG_PTR)p + 7) & ~(ULONG_PTR)7);
    check_wire_bytes(flags, p, sizeof(bstr_wire64));
    const bstr_wire64 *header = (const void *)p;
    return read_bstr(flags, p + sizeof(*header), value, header->count, header->bytes, header->chars);
}

void WINAPI BSTR_UserFree64(ULONG *flags, BSTR *value)
{
    BSTR_UserFree(flags, value);
}

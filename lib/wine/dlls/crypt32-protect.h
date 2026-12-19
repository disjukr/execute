/* Scoped data protection for Execute profiles, using the broker's Web Crypto
 * key. Native Windows DPAPI blobs have a different format.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../process/process-services.h"
#include <dpapi.h>
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

static BOOL protection_error(DWORD error)
{
    SetLastError(error);
    return FALSE;
}

/* Both guest architectures use the same wire format. */
struct protection_request { DWORD length,extra; uint64_t input,entropy,output; };

static BOOL protect_memory(void *data,DWORD length,DWORD flags,BOOL decrypt)
{
    if (!data || !length || length%CRYPTPROTECTMEMORY_BLOCK_SIZE || length>DATA_PROTECTION_LIMIT)
        return protection_error(ERROR_INVALID_PARAMETER);
    if (flags!=CRYPTPROTECTMEMORY_SAME_PROCESS) return protection_error(ERROR_NOT_SUPPORTED);
    struct protection_request request={length,0,(uintptr_t)data,0,(uintptr_t)data};
    DWORD status=GuiRequest(NULL,GUI_DATA_PROTECTION,2|decrypt,(unsigned *)&request);
    return status ? protection_error(status) : TRUE;
}

BOOL WINAPI CryptProtectMemory(void *data,DWORD length,DWORD flags)
{
    return protect_memory(data,length,flags,FALSE);
}

BOOL WINAPI CryptUnprotectMemory(void *data,DWORD length,DWORD flags)
{
    return protect_memory(data,length,flags,TRUE);
}

static BOOL protect_blob(DATA_BLOB *source,LPCWSTR description,LPWSTR *description_out,
                         DATA_BLOB *entropy,void *reserved,CRYPTPROTECT_PROMPTSTRUCT *prompt,
                         DWORD flags,DATA_BLOB *out,BOOL decrypt)
{
    if (!out || !source || (source->cbData && !source->pbData) ||
        (entropy && entropy->cbData && !entropy->pbData) || reserved)
        return protection_error(ERROR_INVALID_PARAMETER);
    DWORD size=source->cbData, extra=entropy ? entropy->cbData : 0;
    BYTE *input=source->pbData;
    *out=(DATA_BLOB){0};
    if (description_out) *description_out=NULL;
    if (prompt || (flags&~(CRYPTPROTECT_UI_FORBIDDEN|CRYPTPROTECT_AUDIT)))
        return protection_error(ERROR_NOT_SUPPORTED);
    if (size>DATA_PROTECTION_LIMIT || extra>DATA_PROTECTION_LIMIT)
        return protection_error(ERROR_INVALID_PARAMETER);

    /* The encrypted payload stores an exact UTF-16 byte count, followed
     * by the description and the arbitrary binary data. */
    if (!decrypt) {
        SIZE_T chars=description ? wcslen(description) : 0;
        if (chars>32767 || size+4+2*chars+DATA_PROTECTION_OVERHEAD>DATA_PROTECTION_LIMIT)
            return protection_error(ERROR_INVALID_PARAMETER);
        DWORD bytes=2*chars;
        BYTE *packed=LocalAlloc(0,4+bytes+size);
        if (!packed) return protection_error(ERROR_NOT_ENOUGH_MEMORY);
        memcpy(packed,&bytes,4);
        if (bytes) memcpy(packed+4,description,bytes);
        if (size) memcpy(packed+4+bytes,input,size);
        input=packed;
        size+=4+bytes;
    } else if (size<DATA_PROTECTION_OVERHEAD+4) return protection_error(ERROR_INVALID_DATA);
    DWORD capacity=decrypt ? size-DATA_PROTECTION_OVERHEAD : size+DATA_PROTECTION_OVERHEAD;
    BYTE *output=LocalAlloc(0,capacity);
    struct protection_request request={
        size,extra,(uintptr_t)input,extra ? (uintptr_t)entropy->pbData : 0,(uintptr_t)output
    };
    DWORD status=output ? GuiRequest((HWND)(ULONG_PTR)(flags&CRYPTPROTECT_AUDIT),
                                     GUI_DATA_PROTECTION,decrypt,(unsigned *)&request) :
                          ERROR_NOT_ENOUGH_MEMORY;
    if (!decrypt) {
        SecureZeroMemory(input,size);
        LocalFree(input);
    }
    if (status) {
        if (output) LocalFree(output);
        return protection_error(status);
    }
    if (decrypt) {
        DWORD bytes;
        memcpy(&bytes,output,4);
        if ((bytes&1) || bytes>capacity-4) status=ERROR_INVALID_DATA;
        else if (description_out) {
            *description_out=LocalAlloc(LMEM_ZEROINIT,bytes+sizeof(WCHAR));
            if (!*description_out) status=ERROR_NOT_ENOUGH_MEMORY;
            else if (bytes) memcpy(*description_out,output+4,bytes);
        }
        if (status) {
            SecureZeroMemory(output,capacity);
            LocalFree(output);
            return protection_error(status);
        }
        capacity-=4+bytes;
        for (DWORD i=0;i<capacity;i++) output[i]=output[4+bytes+i];
        SecureZeroMemory(output+capacity,4+bytes);
    }
    out->pbData=output;
    out->cbData=capacity;
    return TRUE;
}

BOOL WINAPI CryptProtectData(DATA_BLOB *in,LPCWSTR description,DATA_BLOB *entropy,void *reserved,
                             CRYPTPROTECT_PROMPTSTRUCT *prompt,DWORD flags,DATA_BLOB *out)
{
    return protect_blob(in,description,NULL,entropy,reserved,prompt,flags,out,FALSE);
}
BOOL WINAPI CryptUnprotectData(DATA_BLOB *in,LPWSTR *description,DATA_BLOB *entropy,void *reserved,
                               CRYPTPROTECT_PROMPTSTRUCT *prompt,DWORD flags,DATA_BLOB *out)
{
    return protect_blob(in,NULL,description,entropy,reserved,prompt,flags,out,TRUE);
}

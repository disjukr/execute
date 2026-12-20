/* File policy dispatch follows Wine dlls/wintrust/wintrust_main.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include "pe-certificate.h"

#define TRACE(...) ((void)0)
#include "wine-wintrust.inc"

static LONG verify_file(const GUID *action,WINTRUST_DATA *data)
{
    static const GUID generic=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    DWORD state=WTD_STATEACTION_IGNORE;
    if (!action || !data || data->cbStruct<FIELD_OFFSET(WINTRUST_DATA,dwStateAction))
        return E_INVALIDARG;
    for (unsigned i=0;i<sizeof(generic);i++)
        if (((const BYTE *)action)[i]!=((const BYTE *)&generic)[i]) return TRUST_E_ACTION_UNKNOWN;
    if (data->cbStruct>=FIELD_OFFSET(WINTRUST_DATA,dwStateAction)+sizeof(data->dwStateAction))
        state=data->dwStateAction;
    if (state==WTD_STATEACTION_CLOSE) {
        if (data->cbStruct<FIELD_OFFSET(WINTRUST_DATA,hWVTStateData)+sizeof(HANDLE)) return E_INVALIDARG;
        return data->hWVTStateData ? ERROR_INVALID_HANDLE : ERROR_SUCCESS;
    }
    if (state!=WTD_STATEACTION_VERIFY && state!=WTD_STATEACTION_IGNORE) return E_INVALIDARG;
    if (data->dwUnionChoice!=WTD_CHOICE_FILE) return TRUST_E_SUBJECT_FORM_UNKNOWN;
    WINTRUST_FILE_INFO *file=data->pFile;
    if (!file || file->cbStruct<FIELD_OFFSET(WINTRUST_FILE_INFO,hFile)+sizeof(HANDLE)) return E_INVALIDARG;
    if (file->hFile && file->hFile!=INVALID_HANDLE_VALUE) return TRUST_E_PROVIDER_UNKNOWN;
    if (!file->pcwszFilePath) return E_INVALIDARG;
    /* A certificate directory does not prove authenticity. Only a trust
     * provider which verifies the file and the chain may return success. */
    DWORD status=embedded_certificate_status(file->pcwszFilePath);
    if (status==CRYPT_E_NO_MATCH) return TRUST_E_NOSIGNATURE;
    if (!status || status==ERROR_NOT_SUPPORTED) return TRUST_E_PROVIDER_UNKNOWN;
    return HRESULT_FROM_WIN32(status);
}

LONG WINAPI WinVerifyTrust(HWND hwnd,GUID *action,void *data)
{
    LONG result=verify_file(action,data);
    if (result) SetLastError(result);
    return result;
}

HRESULT WINAPI WinVerifyTrustEx(HWND hwnd,GUID *action,WINTRUST_DATA *data)
{
    return WinVerifyTrust(hwnd,action,data);
}

/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "pe-certificate.h"

BOOL WINAPI CryptQueryObject(DWORD type, const void *object, DWORD content_flags, DWORD format_flags,
                             DWORD flags, DWORD *encoding, DWORD *content, DWORD *format,
                             HCERTSTORE *store, HCRYPTMSG *message, const void **context)
{
    DWORD status = ERROR_NOT_SUPPORTED;

    if (!object || (type != CERT_QUERY_OBJECT_FILE && type != CERT_QUERY_OBJECT_BLOB))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (store) *store = NULL;
    if (message) *message = NULL;
    if (context) *context = NULL;
    if (format) *format = CERT_QUERY_FORMAT_BINARY;

    /* Wine accepts more object types via SIP and other providers. A missing
     * PE certificate does not establish the absence of a catalog signature. */
    if (type == CERT_QUERY_OBJECT_FILE && content_flags == CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED &&
        (format_flags & CERT_QUERY_FORMAT_FLAG_BINARY) && !flags)
        status = embedded_certificate_status(object);
    SetLastError(status);
    return FALSE;
}

/* Message and chain handles are not created by this provider. */
static BOOL close_absent_object(const void *object)
{
    if (!object) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

void WINAPI CertFreeCertificateChain(PCCERT_CHAIN_CONTEXT context)
{
    close_absent_object(context);
}

BOOL WINAPI CryptMsgClose(HCRYPTMSG message)
{
    return close_absent_object(message);
}

BOOL WINAPI CryptMsgGetParam(HCRYPTMSG message, DWORD type, DWORD index, void *data, DWORD *size)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

PCCERT_CONTEXT WINAPI CertFindCertificateInStore(HCERTSTORE store, DWORD encoding, DWORD flags,
                                                DWORD type, const void *parameter, PCCERT_CONTEXT previous)
{
    if (type == CERT_FIND_ANY) return CertEnumCertificatesInStore(store, previous);
    CertFreeCertificateContext(previous);
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}

BOOL WINAPI CertGetCertificateChain(HCERTCHAINENGINE engine, PCCERT_CONTEXT cert, LPFILETIME time,
                                    HCERTSTORE store, PCERT_CHAIN_PARA params, DWORD flags,
                                    void *reserved, PCCERT_CHAIN_CONTEXT *chain)
{
    if (chain) *chain = NULL;
    SetLastError(cert && params && chain ? ERROR_NOT_SUPPORTED : E_INVALIDARG);
    return FALSE;
}

BOOL WINAPI CertVerifyCertificateChainPolicy(LPCSTR policy, PCCERT_CHAIN_CONTEXT chain,
                                           PCERT_CHAIN_POLICY_PARA params, PCERT_CHAIN_POLICY_STATUS status)
{
    if (status && status->cbSize >= sizeof(*status))
    {
        status->dwError = TRUST_E_SUBJECT_NOT_TRUSTED;
        status->lChainIndex = -1;
        status->lElementIndex = -1;
    }
    SetLastError(chain && params && status ? ERROR_NOT_SUPPORTED : E_INVALIDARG);
    return FALSE;
}

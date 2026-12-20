/* Read implicit properties of guest certificates. These are identifiers
 * and metadata. No hash comparison here establishes certificate trust.
 * SPDX-License-Identifier: LGPL-2.1-or-later */

/* Internal store entries reserved by Wine's crypt32_private.h. */
#define CERT_CERT_PROP_ID 32
#define CERT_CRL_PROP_ID  33
#define CERT_CTL_PROP_ID  34
#ifndef CERT_SHA256_HASH_PROP_ID
#define CERT_SHA256_HASH_PROP_ID 107
#endif

static BOOL cert_property_hash(LPCWSTR algorithm, const BYTE *input, DWORD length,
                               void *output, DWORD *size)
{
    BYTE digest[64];
    DWORD used=sizeof(digest);
    if (!CryptHashCertificate2(algorithm,0,NULL,input,length,digest,&used)) return FALSE;
    return CertContext_CopyParam(output,size,digest,used);
}

/* Keep the exact DER bytes of TBSCertificate and SubjectPublicKeyInfo.
 * Re-encoding the decoded fields can change optional parameters. */
static BOOL cert_encoded_field(PCCERT_CONTEXT cert, BOOL public_key, const BYTE **data, DWORD *size)
{
    const BYTE *p=cert->pbCertEncoded;
    DWORD header,remaining,length;

    if (!p || cert->cbCertEncoded>MAX_ENCODED_LEN ||
        !cert_der_header(p,cert->cbCertEncoded,&header,&remaining) || *p!=ASN_SEQUENCE ||
        remaining!=cert->cbCertEncoded-header) goto corrupt;
    p+=header;
    if (!cert_der_header(p,remaining,&header,&length) || *p!=ASN_SEQUENCE) goto corrupt;
    if (public_key)
    {
        /* Skip the optional version, serial, algorithm, issuer, validity
         * and subject within the signed part only. */
        static const BYTE fields[]={ASN_INTEGER,ASN_SEQUENCE,ASN_SEQUENCE,ASN_SEQUENCE,ASN_SEQUENCE};
        p+=header;
        remaining=length;
        if (remaining && *p==(ASN_CONTEXT|ASN_CONSTRUCTOR))
        {
            if (!cert_der_header(p,remaining,&header,&length)) goto corrupt;
            p+=header+length;
            remaining-=header+length;
        }
        for (unsigned i=0;i<ARRAY_SIZE(fields);i++)
        {
            if (!cert_der_header(p,remaining,&header,&length) || *p!=fields[i]) goto corrupt;
            p+=header+length;
            remaining-=header+length;
        }
        if (!cert_der_header(p,remaining,&header,&length) || *p!=ASN_SEQUENCE) goto corrupt;
    }
    *data=p;
    *size=header+length;
    return TRUE;
corrupt:
    SetLastError(CRYPT_E_ASN1_CORRUPT);
    return FALSE;
}

static BOOL cert_read_property(PCCERT_CONTEXT cert, DWORD id, void *output, DWORD *size)
{
    const CERT_INFO *info=cert->pCertInfo;
    const BYTE *encoded;
    DWORD length;

    switch (id)
    {
    case 0:
    case CERT_CERT_PROP_ID:
    case CERT_CRL_PROP_ID:
    case CERT_CTL_PROP_ID:
        SetLastError(E_INVALIDARG);
        return FALSE;
    case CERT_ACCESS_STATE_PROP_ID:
    {
        DWORD state=0; /* Neither a standalone context nor a memory store persists writes. */
        return CertContext_CopyParam(output,size,&state,sizeof(state));
    }
    case CERT_SHA1_HASH_PROP_ID:
    case CERT_SHA256_HASH_PROP_ID:
    case CERT_MD5_HASH_PROP_ID:
        return cert_property_hash(id==CERT_MD5_HASH_PROP_ID ? BCRYPT_MD5_ALGORITHM :
            id==CERT_SHA1_HASH_PROP_ID ? BCRYPT_SHA1_ALGORITHM : BCRYPT_SHA256_ALGORITHM,
            cert->pbCertEncoded,cert->cbCertEncoded,output,size);
    case CERT_SUBJECT_NAME_MD5_HASH_PROP_ID:
        return cert_property_hash(BCRYPT_MD5_ALGORITHM,info->Subject.pbData,info->Subject.cbData,output,size);
    case CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID:
        return cert_property_hash(BCRYPT_MD5_ALGORITHM,info->SubjectPublicKeyInfo.PublicKey.pbData,
            info->SubjectPublicKeyInfo.PublicKey.cbData,output,size);
    case CERT_ISSUER_SERIAL_NUMBER_MD5_HASH_PROP_ID:
    {
        const CERT_NAME_BLOB *issuer=&info->Issuer;
        const CRYPT_INTEGER_BLOB *serial=&info->SerialNumber;
        BYTE *both;
        BOOL ok;
        /* Windows uses the encoded issuer followed by the serial in
         * CERT_INFO byte order. */
        if (issuer->cbData>MAX_ENCODED_LEN || serial->cbData>MAX_ENCODED_LEN-issuer->cbData)
        {
            SetLastError(CRYPT_E_ASN1_CORRUPT);
            return FALSE;
        }
        length=issuer->cbData+serial->cbData;
        if (!(both=CryptMemAlloc(length)))
        {
            SetLastError(ERROR_OUTOFMEMORY);
            return FALSE;
        }
        memcpy(both,issuer->pbData,issuer->cbData);
        memcpy(both+issuer->cbData,serial->pbData,serial->cbData);
        ok=cert_property_hash(BCRYPT_MD5_ALGORITHM,both,length,output,size);
        CryptMemFree(both);
        return ok;
    }
    case CERT_KEY_IDENTIFIER_PROP_ID:
    {
        const CERT_EXTENSION *ext=CertFindExtension(szOID_SUBJECT_KEY_IDENTIFIER,info->cExtension,info->rgExtension);
        if (ext)
        {
            DWORD header;
            encoded=ext->Value.pbData;
            if (!encoded || !cert_der_header(encoded,ext->Value.cbData,&header,&length) ||
                *encoded!=ASN_OCTETSTRING || length!=ext->Value.cbData-header)
            {
                SetLastError(CRYPT_E_ASN1_CORRUPT);
                return FALSE;
            }
            return CertContext_CopyParam(output,size,encoded+header,length);
        }
        if (!cert_encoded_field(cert,TRUE,&encoded,&length)) return FALSE;
        return cert_property_hash(BCRYPT_SHA1_ALGORITHM,encoded,length,output,size);
    }
    case CERT_SIGN_HASH_CNG_ALG_PROP_ID:
    case CERT_SIGNATURE_HASH_PROP_ID:
    {
        const char *oid=info->SignatureAlgorithm.pszObjId;
        const WCHAR *name=oid ? get_cng_sign_alg(oid) : NULL;
        if (!name) break;
        if (id==CERT_SIGN_HASH_CNG_ALG_PROP_ID)
            return CertContext_CopyParam(output,size,name,(wcslen(name)+1)*sizeof(WCHAR));
        while (*name && *name!='/') ++name;
        if (!*name || !name[1]) break;
        if (!cert_encoded_field(cert,FALSE,&encoded,&length)) return FALSE;
        return cert_property_hash(name+1,encoded,length,output,size);
    }
    }
    SetLastError(CRYPT_E_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI CertGetCertificateContextProperty(PCCERT_CONTEXT cert, DWORD id, void *output, DWORD *size)
{
    BOOL result;
    DWORD error;
    if (!cert || !size)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* Keep the context alive without holding the store lock in BCrypt. */
    if (!CertDuplicateCertificateContext(cert)) return FALSE;
    result=cert_read_property(cert,id,output,size);
    error=GetLastError();
    CertFreeCertificateContext(cert);
    SetLastError(error);
    return result;
}

/* Certificate extension queries for the guest memory store.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
BOOL WINAPI CertGetIntendedKeyUsage(DWORD encoding, PCERT_INFO info, BYTE *output, DWORD capacity)
{
    CRYPT_BIT_BLOB bits;
    DWORD size=sizeof(bits), consumed;
    CERT_EXTENSION *ext;
    const CRYPT_OBJID_BLOB *value;

    if (!info || (!output && capacity))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ext=CertFindExtension(szOID_KEY_USAGE,info->cExtension,info->rgExtension);
    if (!ext)
    {
        if (capacity) memset(output,0,capacity);
        SetLastError(ERROR_SUCCESS);
        return FALSE;
    }
    if ((encoding & CERT_ENCODING_TYPE_MASK)!=X509_ASN_ENCODING)
    {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    value=&ext->Value;
    if (!value->pbData || value->cbData<3 || value->cbData>MAX_ENCODED_LEN ||
        value->pbData[0]!=ASN_BITSTRING || !cert_der_items(value->pbData,value->cbData,0) ||
        !CRYPT_AsnDecodeBitsInternal(value->pbData,value->cbData,CRYPT_DECODE_NOCOPY_FLAG,
            &bits,&size,&consumed) || consumed!=value->cbData)
    {
        SetLastError(CRYPT_E_ASN1_CORRUPT);
        return FALSE;
    }
    if (!capacity) return FALSE;
    const DWORD count=capacity<bits.cbData ? capacity : bits.cbData;
    if (count) memcpy(output,bits.pbData,count);
    if (bits.cbData && count==bits.cbData) output[count-1]&=0xffu<<bits.cUnusedBits;
    if (count<capacity) memset(output+count,0,capacity-count);
    return count!=0;
}

/* The memory provider has no attached usage properties. Distinguish
 * absent restrictions from an explicitly empty list of allowed uses. */
BOOL WINAPI CertGetEnhancedKeyUsage(PCCERT_CONTEXT cert, DWORD flags, PCERT_ENHKEY_USAGE usage, DWORD *size)
{
    DWORD needed=sizeof(*usage), error=CRYPT_E_NOT_FOUND;
    CERT_EXTENSION *ext;
    BYTE *data=NULL;
    DWORD length=0;

    if (!cert || !cert->pCertInfo || !size ||
        (flags && flags!=CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG && flags!=CERT_FIND_PROP_ONLY_ENHKEY_USAGE_FLAG))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ext=CertFindExtension(szOID_ENHANCED_KEY_USAGE,cert->pCertInfo->cExtension,cert->pCertInfo->rgExtension);
    if (flags==CERT_FIND_PROP_ONLY_ENHKEY_USAGE_FLAG || (!ext && flags))
    {
        SetLastError(CRYPT_E_NOT_FOUND);
        return FALSE;
    }
    if (ext)
    {
        /* Decode the same bytes in both passes. Never let the decoder
         * install the pointer array before checking the caller's size. */
        length=ext->Value.cbData;
        if (!ext->Value.pbData || length<2 || length>MAX_ENCODED_LEN)
        {
            SetLastError(CRYPT_E_ASN1_CORRUPT);
            return FALSE;
        }
        if (!(data=CryptMemAlloc(length)))
        {
            SetLastError(ERROR_OUTOFMEMORY);
            return FALSE;
        }
        memcpy(data,ext->Value.pbData,length);
        if (!cert_der_valid(data,length) ||
            !CRYPT_AsnDecodeEnhancedKeyUsage(cert->dwCertEncodingType,X509_ENHANCED_KEY_USAGE,
                data,length,0,NULL,NULL,&needed))
        {
            CryptMemFree(data);
            SetLastError(CRYPT_E_ASN1_CORRUPT);
            return FALSE;
        }
        error=ERROR_SUCCESS;
    }
    BOOL success=TRUE;
    if (usage)
    {
        if (*size<needed)
        {
            error=ERROR_MORE_DATA;
            success=FALSE;
        }
        else if (!ext) *usage=(CERT_ENHKEY_USAGE){0};
        else if (!CRYPT_AsnDecodeEnhancedKeyUsage(cert->dwCertEncodingType,X509_ENHANCED_KEY_USAGE,
                data,length,0,NULL,usage,&needed))
        {
            error=GetLastError();
            success=FALSE;
        }
    }
    if (data) CryptMemFree(data);
    *size=needed;
    SetLastError(error);
    return success;
}

/* Display names from the guest's decoded X.509 certificates.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define isspace(c) ((c)==' ' || ((c)>='\t' && (c)<='\r'))
#include "wine-cert-rdn.inc"
#undef isspace

static CERT_NAME_INFO *decode_rdn_name(DWORD encoding, const CERT_NAME_BLOB *blob)
{
    CERT_NAME_INFO *info=NULL;
    DWORD size=0, length;
    BYTE *data;
    if ((encoding & CERT_ENCODING_TYPE_MASK)!=X509_ASN_ENCODING || !blob || !blob->pbData ||
        blob->cbData<2 || blob->cbData>MAX_ENCODED_LEN)
    {
        SetLastError(CRYPT_E_ASN1_CORRUPT);
        return NULL;
    }
    length=blob->cbData;
    if (!(data=CryptMemAlloc(length)))
    {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    /* The public entry point can also receive a caller-owned name. Keep a
     * stable input for the decoder's sizing and fill passes. */
    memcpy(data,blob->pbData,length);
    if (!cert_der_valid(data,length) ||
        !CRYPT_AsnDecodeName(encoding,X509_NAME,data,length,CRYPT_DECODE_ALLOC_FLAG,NULL,&info,&size))
        info=NULL;
    CryptMemFree(data);
    return info;
}

/* Reserve one character for the terminator, including when the caller
 * truncates the middle of an attribute prefix, '=' or separator. */
struct cert_text
{
    WCHAR *dest;
    DWORD limit, used;
};

static void append_name_char(struct cert_text *text, WCHAR ch)
{
    if (text->used==text->limit) return;
    if (text->dest) text->dest[text->used]=ch;
    text->used++;
}

static void append_name_text(struct cert_text *text, LPCWSTR str)
{
    while (*str && text->used<text->limit) append_name_char(text,*str++);
}

static void append_rdn_prefix(struct cert_text *text, LPCSTR oid, DWORD format)
{
    LPCWSTR name=NULL;
    if (format!=CERT_X500_NAME_STR && format!=CERT_OID_NAME_STR) return;
    if (format==CERT_X500_NAME_STR)
        for (DWORD i=0;i<ARRAY_SIZE(rdn_names);i++)
            if (!strcmp(oid,rdn_names[i].oid)) { name=rdn_names[i].name; break; }
    if (name) append_name_text(text,name);
    else while (*oid && text->used<text->limit) append_name_char(text,*oid++);
    append_name_char(text,'=');
}

DWORD WINAPI CertNameToStrW(DWORD encoding, PCERT_NAME_BLOB blob, DWORD flags, LPWSTR dest, DWORD capacity)
{
    CERT_NAME_INFO *info=decode_rdn_name(encoding,blob);
    struct cert_text text={capacity ? dest : NULL,dest && capacity ? capacity-1 : MAXDWORD,0};
    LPCWSTR separator=flags & CERT_NAME_STR_SEMICOLON_FLAG ? L"; " :
                      flags & CERT_NAME_STR_CRLF_FLAG ? L"\r\n" : L", ";
    if (info)
    {
        for (DWORD i=0;i<info->cRDN && text.used<text.limit;i++)
        {
            DWORD index=flags & CERT_NAME_STR_REVERSE_FLAG ? info->cRDN-1-i : i;
            CERT_RDN *rdn=&info->rgRDN[index];
            if (i) append_name_text(&text,separator);
            for (DWORD j=0;j<rdn->cRDNAttr && text.used<text.limit;j++)
            {
                CERT_RDN_ATTR *attr=&rdn->rgRDNAttr[j];
                if (j) append_name_text(&text,flags & CERT_NAME_STR_NO_PLUS_FLAG ? L" " : L" + ");
                append_rdn_prefix(&text,attr->pszObjId,flags & 0xff);
                if (text.used<text.limit)
                    text.used+=quote_rdn_value_to_str_w(attr->dwValueType,&attr->Value,flags,
                        text.dest ? text.dest+text.used : NULL,text.limit-text.used);
            }
        }
        LocalFree(info);
    }
    if (text.dest) text.dest[text.used]=0;
    return text.used+1;
}

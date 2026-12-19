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

/* Search the name attributes in display order. A friendly name can only
 * come from a stored property. Our memory stores have no such override. */
static BOOL read_name_attribute(DWORD encoding, const CERT_NAME_BLOB *name, DWORD type,
                                LPCSTR oid, struct cert_text *text, BOOL first)
{
    static const LPCSTR display[]={szOID_COMMON_NAME,szOID_ORGANIZATIONAL_UNIT_NAME,
                                  szOID_ORGANIZATION_NAME,szOID_RSA_emailAddr};
    CERT_NAME_INFO *info=decode_rdn_name(encoding,name);
    CERT_RDN_ATTR *attr=NULL;
    if (!info) return FALSE;
    if (first)
    {
        for (DWORD i=0;!attr && i<info->cRDN;i++)
            if (info->rgRDN[i].cRDNAttr) attr=info->rgRDN[i].rgRDNAttr;
    }
    else if (oid) attr=CertFindRDNAttr(oid,info);
    else
    {
        if (type==CERT_NAME_ATTR_TYPE) attr=CertFindRDNAttr(szOID_RSA_emailAddr,info);
        for (DWORD i=0;!attr && i<ARRAY_SIZE(display);i++) attr=CertFindRDNAttr(display[i],info);
    }
    if (attr)
        text->used=rdn_value_to_strW(attr->dwValueType,&attr->Value,text->dest,
                                     text->dest ? text->limit+1 : 0,TRUE)-1;
    BOOL found=attr!=NULL;
    LocalFree(info);
    return found;
}

/* GeneralName.otherName containing szOID_NT_PRINCIPAL_NAME and an
 * explicitly tagged UTF8String. Ignore other naming schemes. */
static BOOL append_principal_name(struct cert_text *text, const BYTE *data, DWORD size)
{
    static const BYTE oid[]={6,10,0x2b,6,1,4,1,0x82,0x37,20,2,3};
    DWORD n,h;
    WCHAR *wide;
    int count;
    if (size<=sizeof(oid) || memcmp(data,oid,sizeof(oid))) return FALSE;
    data+=sizeof(oid);
    size-=sizeof(oid);
    if (!cert_der_header(data,size,&h,&n) || data[0]!=0xa0 || h+n!=size) return FALSE;
    data+=h;
    size=n;
    if (!cert_der_header(data,size,&h,&n) || data[0]!=ASN_UTF8STRING || h+n!=size || !n) return FALSE;
    data+=h;
    for (DWORD i=0;i<n;i++) if (!data[i]) return FALSE;
    if (!(wide=CryptMemAlloc(n*sizeof(*wide)))) return FALSE;
    count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(const char *)data,n,wide,n);
    for (int i=0;i<count && text->used<text->limit;i++) append_name_char(text,wide[i]);
    CryptMemFree(wide);
    return count>0;
}

/* GeneralNames uses tags [1] and [2] for email and DNS, unlike the
 * implicit unique IDs in the certificate itself. Skip unrelated choices
 * by their DER length and never expose an embedded NUL as a shorter name. */
static BOOL read_alternate_names(CERT_INFO *info, BOOL issuer, DWORD type, BOOL all,
                                 struct cert_text *text, CERT_NAME_BLOB *directory)
{
    static const LPCSTR oids[][2]={
        {szOID_SUBJECT_ALT_NAME2,szOID_SUBJECT_ALT_NAME},
        {szOID_ISSUER_ALT_NAME2,szOID_ISSUER_ALT_NAME},
    };
    CERT_EXTENSION *ext=NULL;
    DWORD h,len,size;
    BYTE *p;
    BOOL found=FALSE;
    CERT_NAME_BLOB alternate={0};
    for (DWORD i=0;!ext && i<2;i++) ext=CertFindExtension(oids[!!issuer][i],info->cExtension,info->rgExtension);
    if (!ext || !(p=ext->Value.pbData) || ext->Value.cbData>MAX_ENCODED_LEN ||
        !cert_der_header(p,ext->Value.cbData,&h,&size) || *p!=ASN_SEQUENCE || h+size!=ext->Value.cbData)
        return FALSE;
    p+=h;
    while (size)
    {
        BYTE tag=*p;
        if (!cert_der_header(p,size,&h,&len)) return FALSE;
        size-=h+len;
        p+=h;
        if (tag==0xa4 && !alternate.pbData) alternate=(CERT_NAME_BLOB){len,p};
        if (type==CERT_NAME_UPN_TYPE && tag==0xa0 && !found)
            found=append_principal_name(text,p,len);
        if ((tag==0x82 && type==CERT_NAME_DNS_TYPE) ||
            (tag==0x86 && type==CERT_NAME_URL_TYPE) ||
            (tag==0x81 && (type==CERT_NAME_EMAIL_TYPE || type==CERT_NAME_SIMPLE_DISPLAY_TYPE)))
        {
            if (!len) return FALSE;
            for (DWORD i=0;i<len;i++) if (!p[i] || p[i]>127) return FALSE;
            if (!found || all)
            {
                for (DWORD i=0;i<len && text->used<text->limit;i++) append_name_char(text,p[i]);
                if (all) append_name_char(text,0);
                found=TRUE;
            }
        }
        p+=len;
    }
    *directory=alternate;
    return found;
}

DWORD WINAPI CertGetNameStringW(PCCERT_CONTEXT cert, DWORD type, DWORD flags, void *parameter,
                                 LPWSTR dest, DWORD capacity)
{
    struct cert_text text={capacity ? dest : NULL,dest && capacity ? capacity-1 : MAXDWORD,0};
    BOOL issuer=!!(flags & CERT_NAME_ISSUER_FLAG),all=!!(flags & CERT_NAME_SEARCH_ALL_NAMES_FLAG);
    CERT_NAME_BLOB *name,directory={0};
    CERT_INFO *info;
    DWORD encoding;
    if (!cert || !(info=cert->pCertInfo) || (all && type!=CERT_NAME_DNS_TYPE)) goto done;
    name=issuer ? &info->Issuer : &info->Subject;
    encoding=cert->dwCertEncodingType;
    if (type==CERT_NAME_FRIENDLY_DISPLAY_TYPE) type=CERT_NAME_SIMPLE_DISPLAY_TYPE;
    if (type==CERT_NAME_ATTR_TYPE || type==CERT_NAME_SIMPLE_DISPLAY_TYPE)
    {
        LPCSTR oid=type==CERT_NAME_ATTR_TYPE ? parameter : NULL;
        if (read_name_attribute(encoding,name,type,oid,&text,FALSE)) goto done;
        if (read_alternate_names(info,issuer,type,all,&text,&directory)) goto done;
        text.used=0;
        if (directory.pbData && read_name_attribute(encoding,&directory,type,oid,&text,FALSE)) goto done;
        if (type==CERT_NAME_SIMPLE_DISPLAY_TYPE) read_name_attribute(encoding,name,type,NULL,&text,TRUE);
    }
    else if (type==CERT_NAME_RDN_TYPE)
    {
        if (name->cbData<=2)
        {
            read_alternate_names(info,issuer,type,all,&text,&directory);
            if (directory.pbData) name=&directory;
        }
        return CertNameToStrW(encoding,name,parameter ? *(DWORD *)parameter : 0,dest,capacity);
    }
    else if (type==CERT_NAME_DNS_TYPE || type==CERT_NAME_EMAIL_TYPE ||
             type==CERT_NAME_URL_TYPE || type==CERT_NAME_UPN_TYPE)
    {
        if (!read_alternate_names(info,issuer,type,all,&text,&directory))
        {
            text.used=0;
            if (type==CERT_NAME_DNS_TYPE || type==CERT_NAME_EMAIL_TYPE)
            {
                LPCSTR oid=type==CERT_NAME_DNS_TYPE ? szOID_COMMON_NAME : szOID_RSA_emailAddr;
                if (read_name_attribute(encoding,name,type,oid,&text,FALSE) && all)
                    append_name_char(&text,0);
            }
        }
    }
done:
    if (text.dest)
    {
        if (all && text.used) text.dest[text.used-1]=0;
        text.dest[text.used]=0;
    }
    return text.used+1;
}

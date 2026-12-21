/* Exercise a TLS client's temporary certificate store without a network,
 * machine roots or private keys. The expired self-signed P-256 certificate
 * (CN=Execute Test, serial 01020304) is only a decoding fixture. */
#ifndef CERT_SHA256_HASH_PROP_ID
#define CERT_SHA256_HASH_PROP_ID 107
#endif
static __attribute__((noinline)) void check_cert_store(HMODULE crypt)
{
    static const WCHAR base64[] =
        L"MIIBLjCB1qADAgECAgQBAgMEMAoGCCqGSM49BAMCMBcxFTATBgNVBAMTDEV4ZWN1dGUgVGVz"
        L"dDAeFw0yNDAxMDEwMDAwMDBaFw0yNTAxMDEwMDAwMDBaMBcxFTATBgNVBAMTDEV4ZWN1dGUg"
        L"VGVzdDBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABPpXINODVDyT46wG48EyadNUGPxYZS23"
        L"T2F1WKMQEnMCvqs7uSi46XIiqJhDJS4VBUe60cZqcB4GfBBhyG3f/8ijEDAOMAwGA1UdEwEB"
        L"/wQCMAAwCgYIKoZIzj0EAwIDRwAwRAIgQ7XT8R7oIIrCJ9keA6p6uas5lpMBgczDHx0Ek79o"
        L"C0kCICfaJJ5qifH5a3XLb0qyLvWq+cx7urd2TG3uuYkEl78c";
    static const BYTE malformed[] = {0x30,0x05,0x03,0x00,0x02,0x01,0x01};
    static const BYTE overflow[] = {0x30,0x84,0xff,0xff,0xff,0xff,0x00};
    BYTE der[512];
    DWORD size=sizeof(der);
    HCERTSTORE store,copy;
    PCCERT_CONTEXT cert=NULL,other=NULL;
    PCCERT_CHAIN_CONTEXT chain=(void *)1;
    CERT_CHAIN_PARA params={sizeof(params)};

#define CERT_IMPORT(name) __typeof__(&name) p##name=(void *)required(crypt,#name)
    CERT_IMPORT(CryptStringToBinaryW);
    CERT_IMPORT(CertOpenStore);
    CERT_IMPORT(CertOpenSystemStoreA);
    CERT_IMPORT(CertOpenSystemStoreW);
    CERT_IMPORT(CertCreateCertificateContext);
    CERT_IMPORT(CertGetCertificateContextProperty);
    CERT_IMPORT(CryptHashCertificate2);
    CERT_IMPORT(CertDuplicateStore);
    CERT_IMPORT(CertAddEncodedCertificateToStore);
    CERT_IMPORT(CertAddCertificateContextToStore);
    CERT_IMPORT(CertDuplicateCertificateContext);
    CERT_IMPORT(CertEnumCertificatesInStore);
    CERT_IMPORT(CertFreeCertificateContext);
    CERT_IMPORT(CertCloseStore);
    CERT_IMPORT(CertCompareCertificateName);
    CERT_IMPORT(CertCompareIntegerBlob);
    CERT_IMPORT(CertCompareCertificate);
    CERT_IMPORT(CertVerifyTimeValidity);
    CERT_IMPORT(CertVerifyValidityNesting);
    CERT_IMPORT(CertFindExtension);
    CERT_IMPORT(CertFindRDNAttr);
    CERT_IMPORT(CertNameToStrW);
    CERT_IMPORT(CertGetNameStringW);
    CERT_IMPORT(CertGetNameStringA);
    CERT_IMPORT(CertNameToStrA);
    CERT_IMPORT(CertRDNValueToStrW);
    CERT_IMPORT(CertRDNValueToStrA);
    CERT_IMPORT(CertGetIntendedKeyUsage);
    CERT_IMPORT(CertGetEnhancedKeyUsage);
    CERT_IMPORT(CertGetCertificateChain);
    CERT_IMPORT(CertFreeCertificateChain);
#undef CERT_IMPORT

    if (!pCryptStringToBinaryW(base64,0,CRYPT_STRING_BASE64,der,&size,NULL,NULL)) ExitProcess(1500);
    if (pCertOpenSystemStoreA(0,NULL) || GetLastError()!=E_INVALIDARG) ExitProcess(1584);
    store=pCertOpenSystemStoreA(0,"ExecuteFixture");
    if (!store || !pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING,der,size,
        CERT_STORE_ADD_ALWAYS,NULL) || !pCertCloseStore(store,CERT_CLOSE_STORE_CHECK_FLAG)) ExitProcess(1585);
    store=pCertOpenSystemStoreW(0,L"executefixture");
    copy=pCertOpenSystemStoreA(0,"ExecuteOther");
    if (!store || !copy || !(other=pCertEnumCertificatesInStore(store,NULL)) ||
        pCertEnumCertificatesInStore(store,other) || pCertEnumCertificatesInStore(copy,NULL) ||
        !pCertCloseStore(store,CERT_CLOSE_STORE_CHECK_FLAG) || !pCertCloseStore(copy,0)) ExitProcess(1586);
    store=pCertOpenStore(CERT_STORE_PROV_MEMORY,0,0,CERT_STORE_CREATE_NEW_FLAG,NULL);
    if (!store || pCertEnumCertificatesInStore(store,NULL) || GetLastError()!=CRYPT_E_NOT_FOUND) ExitProcess(1500);
    if (pCertAddEncodedCertificateToStore(store,0,der,size,CERT_STORE_ADD_ALWAYS,NULL) ||
        pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING,der,size-1,CERT_STORE_ADD_ALWAYS,NULL) ||
        pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING,malformed,sizeof(malformed),CERT_STORE_ADD_ALWAYS,NULL) ||
        pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING,overflow,sizeof(overflow),CERT_STORE_ADD_ALWAYS,NULL) ||
        pCertEnumCertificatesInStore(store,NULL)) ExitProcess(1501);

    if (!pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING|PKCS_7_ASN_ENCODING,
        der,size,CERT_STORE_ADD_ALWAYS,&cert) || !cert) ExitProcess(1502);
    der[0]=0;
    if (cert->hCertStore!=store || cert->cbCertEncoded!=size || cert->pbCertEncoded[0]!=0x30 ||
        !cert->pCertInfo || cert->pCertInfo->dwVersion!=CERT_V3 ||
        cert->pCertInfo->SerialNumber.cbData!=4 || cert->pCertInfo->SerialNumber.pbData[0]!=4 ||
        !cert->pCertInfo->SignatureAlgorithm.pszObjId ||
        lstrcmpA(cert->pCertInfo->SignatureAlgorithm.pszObjId,"1.2.840.10045.4.3.2") ||
        cert->pCertInfo->cExtension!=1 ||
        lstrcmpA(cert->pCertInfo->rgExtension[0].pszObjId,"2.5.29.19") ||
        !cert->pCertInfo->rgExtension[0].fCritical) ExitProcess(1503);
    {
        /* Windows Crypt32 values for this exact certificate. */
        static const struct { DWORD id, count; BYTE bytes[32]; } expected[]={
            {CERT_SHA1_HASH_PROP_ID,20,
                {0xde,0x9b,0xc9,0x54,0x04,0xd6,0xfe,0xa6,0x7f,0x81,0x04,0xb8,0x20,0x92,0xbf,0x87,
                 0xef,0x74,0x85,0x9c}},
            {CERT_MD5_HASH_PROP_ID,16,
                {0x9a,0xc8,0x63,0xd0,0xa5,0xfc,0x47,0xca,0x23,0x2e,0xdf,0xb3,0xda,0x76,0x05,0x97}},
            {CERT_ACCESS_STATE_PROP_ID,4,
                {0x00,0x00,0x00,0x00}},
            {CERT_SIGNATURE_HASH_PROP_ID,32,
                {0x12,0xc7,0xfe,0x90,0x6b,0x21,0x7e,0x3e,0xf0,0x25,0x75,0x08,0xcc,0x6c,0xa4,0x6c,
                 0x14,0xd3,0xa0,0xac,0x1a,0xa6,0xe2,0x18,0x35,0x4f,0x5a,0x6d,0xa2,0x9e,0xe3,0x10}},
            {CERT_KEY_IDENTIFIER_PROP_ID,20,
                {0xbc,0x50,0x9e,0xbc,0xa3,0xbb,0x79,0x64,0xaf,0x0a,0xb4,0xf8,0x98,0xf0,0x00,0xcc,
                 0x60,0x2e,0xac,0xa6}},
            {CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID,16,
                {0xce,0x24,0xe6,0x0d,0x6d,0x49,0x50,0x3b,0x78,0xb5,0x12,0xcb,0x56,0xca,0x7c,0xc4}},
            {CERT_ISSUER_SERIAL_NUMBER_MD5_HASH_PROP_ID,16,
                {0x72,0xbf,0x8f,0xb4,0xcd,0x0e,0x46,0x4b,0x0d,0xa2,0xf7,0x50,0xa5,0x00,0x5f,0xc7}},
            {CERT_SUBJECT_NAME_MD5_HASH_PROP_ID,16,
                {0x6b,0x75,0x6a,0x3b,0xc9,0x85,0xc8,0x50,0xd3,0x61,0x80,0x15,0x33,0x48,0x90,0x54}},
            {CERT_SIGN_HASH_CNG_ALG_PROP_ID,26,
                {0x45,0x00,0x43,0x00,0x44,0x00,0x53,0x00,0x41,0x00,0x2f,0x00,0x53,0x00,0x48,0x00,
                 0x41,0x00,0x32,0x00,0x35,0x00,0x36,0x00,0x00,0x00}},
            {CERT_SHA256_HASH_PROP_ID,32,
                {0xdc,0xad,0x3c,0x37,0x86,0x68,0xe8,0xc0,0x0c,0xab,0x63,0x7c,0xd0,0x74,0x78,0xbd,
                 0x33,0xb4,0x2c,0x21,0x1d,0x3b,0xa6,0x06,0xbb,0xb1,0xe5,0x46,0x7b,0x8d,0x0b,0x47}},
        };
        BYTE data[36];
        DWORD n;
        for (DWORD i=0;i<sizeof(expected)/sizeof(*expected);i++)
        {
            DWORD id=expected[i].id;
            n=0;
            if (!pCertGetCertificateContextProperty(cert,id,NULL,&n) || n!=expected[i].count)
                ExitProcess(1550+i);
            data[0]=data[n]=0xaf;
            n--;
            if (pCertGetCertificateContextProperty(cert,id,data,&n) || GetLastError()!=ERROR_MORE_DATA ||
                n!=expected[i].count || data[0]!=0xaf ||
                !pCertGetCertificateContextProperty(cert,id,data,&n) || n!=expected[i].count || data[n]!=0xaf)
                ExitProcess(1560+i);
            for (DWORD j=0;j<n;j++) if (data[j]!=expected[i].bytes[j]) ExitProcess(1570+i);
        }
        if (pCertGetCertificateContextProperty(cert,0,NULL,&n) || GetLastError()!=E_INVALIDARG ||
            pCertGetCertificateContextProperty(cert,CERT_FRIENDLY_NAME_PROP_ID,NULL,&n) ||
            GetLastError()!=CRYPT_E_NOT_FOUND ||
            pCertGetCertificateContextProperty(cert,CERT_SHA1_HASH_PROP_ID,NULL,NULL) ||
            GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(1580);
        n=0;
        if (!pCryptHashCertificate2(L"SHA256",0,NULL,cert->pbCertEncoded,size,NULL,&n) || n!=32)
            ExitProcess(1581);
        n--;
        data[0]=data[32]=0xfd;
        if (pCryptHashCertificate2(L"SHA256",0,NULL,cert->pbCertEncoded,size,data,&n) ||
            GetLastError()!=ERROR_MORE_DATA || n!=32 || data[0]!=0xfd ||
            !pCryptHashCertificate2(L"SHA256",0,NULL,cert->pbCertEncoded,size,data,&n) ||
            n!=32 || data[32]!=0xfd) ExitProcess(1582);
        for (DWORD i=0;i<n;i++) if (data[i]!=expected[9].bytes[i]) ExitProcess(1583);
    }
    {
        /* A supplied Subject Key Identifier takes precedence over the
         * value computed from the encoded public key. */
        static const BYTE ski[]={6,3,0x55,0x1d,14,4,5,4,3,0x11,0x22,0x33};
        const CERT_EXTENSION *ext=cert->pCertInfo->rgExtension;
        BYTE encoded[sizeof(der)], id[4]={0,0,0,0xaa};
        DWORD offset=0,n=sizeof(id);
        for (DWORD i=0;i<size;i++) encoded[i]=cert->pbCertEncoded[i];
        while (offset+sizeof(ski)<=size && !(encoded[offset]==6 && encoded[offset+1]==3 &&
            encoded[offset+2]==0x55 && encoded[offset+3]==0x1d && encoded[offset+4]==19)) ++offset;
        if (offset+sizeof(ski)>size || ext->Value.cbData!=2) ExitProcess(1584);
        for (DWORD i=0;i<sizeof(ski);i++) encoded[offset+i]=ski[i];
        PCCERT_CONTEXT local=pCertCreateCertificateContext(X509_ASN_ENCODING,encoded,size);
        if (!local || !pCertGetCertificateContextProperty(local,CERT_KEY_IDENTIFIER_PROP_ID,id,&n) ||
            n!=3 || id[0]!=0x11 || id[1]!=0x22 || id[2]!=0x33 || id[3]!=0xaa ||
            !pCertFreeCertificateContext(local)) ExitProcess(1585);
        encoded[offset+8]=4; /* Inner OCTET STRING exceeds the extension value. */
        local=pCertCreateCertificateContext(X509_ASN_ENCODING,encoded,size);
        if (!local || pCertGetCertificateContextProperty(local,CERT_KEY_IDENTIFIER_PROP_ID,id,&n) ||
            GetLastError()!=CRYPT_E_ASN1_CORRUPT || !pCertFreeCertificateContext(local)) ExitProcess(1586);
    }

    {
        CERT_INFO *info=cert->pCertInfo, second=*info;
        BYTE serial[]={4,3,2,1,0}, positive[]={0x80,0}, negative[]={0x80,0xff};
        CRYPT_INTEGER_BLOB a={1,negative}, b={sizeof(negative),negative};
        CERT_NAME_BLOB empty={0};
        if (!pCertCompareCertificateName(X509_ASN_ENCODING,&info->Issuer,&info->Subject) ||
            !pCertCompareCertificateName(X509_ASN_ENCODING,&empty,&empty) ||
            pCertCompareCertificateName(X509_ASN_ENCODING,&info->Issuer,&empty) ||
            !pCertCompareIntegerBlob(&a,&b)) ExitProcess(1512);
        b.pbData=positive;
        if (pCertCompareIntegerBlob(&a,&b)) ExitProcess(1513);
        second.SerialNumber=(CRYPT_INTEGER_BLOB){sizeof(serial),serial};
        if (!pCertCompareCertificate(X509_ASN_ENCODING,info,&second)) ExitProcess(1514);
        serial[0]++;
        if (pCertCompareCertificate(X509_ASN_ENCODING,info,&second)) ExitProcess(1515);
        serial[0]--;
        second.Issuer=empty;
        if (pCertCompareCertificate(X509_ASN_ENCODING,info,&second)) ExitProcess(1516);

        FILETIME early={0}, late={0,0x04000000};
        if (pCertVerifyTimeValidity(&info->NotBefore,info) ||
            pCertVerifyTimeValidity(&info->NotAfter,info) ||
            pCertVerifyTimeValidity(&early,info)!=-1 ||
            pCertVerifyTimeValidity(&late,info)!=1) ExitProcess(1517);
        second.NotBefore=early;
        second.NotAfter=late;
        if (!pCertVerifyValidityNesting(info,&second) || pCertVerifyValidityNesting(&second,info) ||
            pCertVerifyTimeValidity(NULL,&second)) ExitProcess(1518);

        if (pCertFindExtension(szOID_BASIC_CONSTRAINTS2,info->cExtension,info->rgExtension)!=info->rgExtension ||
            pCertFindExtension(szOID_KEY_USAGE,info->cExtension,info->rgExtension) ||
            pCertFindExtension(szOID_KEY_USAGE,0,NULL)) ExitProcess(1519);
    }
    {
        WCHAR name[40], short_name[40];
        char ansi[40];
        /* O=A,B and a Korean common name, encoded as UTF-8. */
        BYTE data[]={
            0x30,0x1f,0x31,0x0c,0x30,0x0a,0x06,0x03,0x55,0x04,0x0a,0x13,3,'A',',','B',
            0x31,0x0f,0x30,0x0d,0x06,0x03,0x55,0x04,0x03,0x0c,6,0xed,0x95,0x9c,0xea,0xb8,0x80,
        };
        CERT_NAME_BLOB blob={sizeof(data),data};
        if (pCertNameToStrW(X509_ASN_ENCODING,&cert->pCertInfo->Subject,CERT_X500_NAME_STR,NULL,0)!=16 ||
            pCertNameToStrW(X509_ASN_ENCODING,&cert->pCertInfo->Subject,CERT_X500_NAME_STR,name,40)!=16 ||
            lstrcmpW(name,L"CN=Execute Test") ||
            pCertNameToStrA(X509_ASN_ENCODING,&cert->pCertInfo->Issuer,CERT_OID_NAME_STR,ansi,40)!=21 ||
            lstrcmpA(ansi,"2.5.4.3=Execute Test")) ExitProcess(1530);
        DWORD flags=CERT_X500_NAME_STR|CERT_NAME_STR_REVERSE_FLAG|CERT_NAME_STR_SEMICOLON_FLAG;
        DWORD count=pCertNameToStrW(X509_ASN_ENCODING,&blob,flags,name,40);
        if (count!=15 || lstrcmpW(name,L"CN=\xd55c\xae00; O=\"A,B\"") ||
            pCertNameToStrW(X509_ASN_ENCODING,&blob,flags,NULL,0)!=count) ExitProcess(1531);
        for (DWORD n=1;n<=count;n++)
        {
            short_name[n-1]=short_name[n]=0x5555;
            if (pCertNameToStrW(X509_ASN_ENCODING,&blob,flags,short_name,n)!=n ||
                short_name[n-1] || short_name[n]!=0x5555) ExitProcess(1532);
            for (DWORD i=0;i<n-1;i++) if (short_name[i]!=name[i]) ExitProcess(1533);
        }
        blob.cbData--;
        if (pCertNameToStrW(X509_ASN_ENCODING,&blob,flags,name,40)!=1 || name[0]) ExitProcess(1534);
        CERT_RDN_ATTR attr={szOID_COMMON_NAME,CERT_RDN_PRINTABLE_STRING,{3,data+13}};
        CERT_RDN rdn={1,&attr};
        CERT_NAME_INFO info={1,&rdn};
        if (pCertFindRDNAttr(szOID_COMMON_NAME,&info)!=&attr || pCertFindRDNAttr(szOID_ORGANIZATION_NAME,&info) ||
            pCertRDNValueToStrW(attr.dwValueType,&attr.Value,name,40)!=4 || lstrcmpW(name,L"A,B") ||
            pCertRDNValueToStrA(attr.dwValueType,&attr.Value,ansi,40)!=4 || lstrcmpA(ansi,"A,B") ||
            pCertRDNValueToStrW(attr.dwValueType,&attr.Value,name,3)!=1 || name[0]) ExitProcess(1535);
    }
    {
        CERT_CONTEXT context=*cert;
        CERT_INFO local=*cert->pCertInfo;
        WCHAR name[42];
        char ansi[42];
        DWORD all=CERT_NAME_SEARCH_ALL_NAMES_FLAG, format=CERT_X500_NAME_STR;
        BYTE names[]={
            0x30,0x39,
            0x82,3,'a','.','b',0x87,4,127,0,0,1,0x82,3,'c','.','d',
            0x81,3,'a','@','b',0x86,9,'h','t','t','p','s',':','/','/','b',
            0xa0,23,6,10,0x2b,6,1,4,1,0x82,0x37,20,2,3,0xa0,9,0x0c,7,0xed,0x95,0x9c,'@','b','.','c',
        };
        BYTE issuer[]={0x30,5,0x82,3,'e','.','f'};
        BYTE other[]={0x30,18,0xa4,16,0x30,14,0x31,12,0x30,10,6,3,0x55,4,3,0x13,3,'G','H','I'};
        CERT_EXTENSION ext[]={
            {szOID_SUBJECT_ALT_NAME2,FALSE,{sizeof(names),names}},
            {szOID_ISSUER_ALT_NAME2,FALSE,{sizeof(issuer),issuer}},
        };
        if (pCertGetNameStringW(cert,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,NULL,NULL,0)!=13 ||
            pCertGetNameStringW(cert,CERT_NAME_FRIENDLY_DISPLAY_TYPE,0,NULL,name,42)!=13 ||
            lstrcmpW(name,L"Execute Test") ||
            pCertGetNameStringA(cert,CERT_NAME_ATTR_TYPE,0,szOID_COMMON_NAME,ansi,42)!=13 ||
            lstrcmpA(ansi,"Execute Test") ||
            pCertGetNameStringW(cert,CERT_NAME_RDN_TYPE,0,&format,name,42)!=16 ||
            lstrcmpW(name,L"CN=Execute Test")) ExitProcess(1540);
        name[13]=1;
        if (pCertGetNameStringW(cert,CERT_NAME_DNS_TYPE,all,NULL,name,42)!=14 ||
            lstrcmpW(name,L"Execute Test") || name[13] ||
            pCertGetNameStringW(cert,CERT_NAME_DNS_TYPE,0,NULL,name,4)!=4 ||
            lstrcmpW(name,L"Exe") ||
            pCertGetNameStringW(cert,CERT_NAME_EMAIL_TYPE,0,NULL,name,42)!=1 || name[0]) ExitProcess(1541);
        context.pCertInfo=&local;
        local.cExtension=2;
        local.rgExtension=ext;
        name[8]=1;
        if (pCertGetNameStringW(&context,CERT_NAME_DNS_TYPE,all,NULL,NULL,0)!=9 ||
            pCertGetNameStringW(&context,CERT_NAME_DNS_TYPE,all,NULL,name,42)!=9 ||
            lstrcmpW(name,L"a.b") || lstrcmpW(name+4,L"c.d") || name[8] ||
            pCertGetNameStringW(&context,CERT_NAME_DNS_TYPE,CERT_NAME_ISSUER_FLAG,NULL,name,42)!=4 ||
            lstrcmpW(name,L"e.f")) ExitProcess(1542);
        for (DWORD n=1;n<=9;n++)
        {
            name[n-1]=name[n]=0x5555;
            if (pCertGetNameStringW(&context,CERT_NAME_DNS_TYPE,all,NULL,name,n)!=n ||
                name[n-1] || (n>1 && name[n-2]) || name[n]!=0x5555) ExitProcess(1543);
        }
        if (pCertGetNameStringW(&context,CERT_NAME_EMAIL_TYPE,0,NULL,name,42)!=4 ||
            lstrcmpW(name,L"a@b") || pCertGetNameStringW(&context,CERT_NAME_URL_TYPE,0,NULL,name,42)!=10 ||
            lstrcmpW(name,L"https://b") || pCertGetNameStringW(&context,CERT_NAME_UPN_TYPE,0,NULL,name,42)!=6 ||
            lstrcmpW(name,L"\xd55c@b.c") ||
            pCertGetNameStringW(&context,CERT_NAME_URL_TYPE,all,NULL,name,42)!=1 || name[0]) ExitProcess(1544);
        local.Subject=(CERT_NAME_BLOB){0};
        names[5]=0;
        if (pCertGetNameStringW(&context,CERT_NAME_DNS_TYPE,all,NULL,name,42)!=1 || name[0]) ExitProcess(1545);
        ext[0].Value=(CRYPT_OBJID_BLOB){sizeof(other),other};
        if (pCertGetNameStringW(&context,CERT_NAME_RDN_TYPE,0,&format,name,42)!=7 || lstrcmpW(name,L"CN=GHI") ||
            pCertGetNameStringW(&context,CERT_NAME_ATTR_TYPE,0,szOID_COMMON_NAME,name,42)!=4 ||
            lstrcmpW(name,L"GHI")) ExitProcess(1546);
        ext[0].Value.cbData--;
        if (pCertGetNameStringW(&context,CERT_NAME_RDN_TYPE,0,&format,name,42)!=1 || name[0]) ExitProcess(1547);
    }
    {
        BYTE raw[]={0x03,0x03,0x07,0xa0,0x80};
        BYTE ids[]={0x30,0x14,0x06,0x08,0x2b,6,1,5,5,7,3,1,0x06,0x08,0x2b,6,1,5,5,7,3,2};
        BYTE none[]={0x30,0}, bits[4]={1,2,3,4};
        CERT_EXTENSION ext[]={
            {szOID_KEY_USAGE,TRUE,{sizeof(raw),raw}},
            {szOID_ENHANCED_KEY_USAGE,FALSE,{sizeof(ids),ids}},
        };
        CERT_INFO local=*cert->pCertInfo;
        CERT_CONTEXT context=*cert;
        context.pCertInfo=&local;
        union { CERT_ENHKEY_USAGE usage; BYTE data[180]; } buffer;
        DWORD n=sizeof(buffer);

        if (pCertGetIntendedKeyUsage(X509_ASN_ENCODING,&local,bits,sizeof(bits)) ||
            bits[0] || bits[1] || bits[2] || bits[3]) ExitProcess(1520);
        if (!pCertGetEnhancedKeyUsage(cert,0,&buffer.usage,&n) || GetLastError()!=CRYPT_E_NOT_FOUND ||
            n!=sizeof(buffer.usage) || buffer.usage.cUsageIdentifier ||
            pCertGetEnhancedKeyUsage(cert,CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG,NULL,&n) ||
            GetLastError()!=CRYPT_E_NOT_FOUND) ExitProcess(1521);
        local.cExtension=2;
        local.rgExtension=ext;
        if (!pCertGetIntendedKeyUsage(X509_ASN_ENCODING,&local,bits,sizeof(bits)) ||
            bits[0]!=0xa0 || bits[1]!=0x80 || bits[2] || bits[3]) ExitProcess(1522);
        bits[1]=1;
        if (!pCertGetIntendedKeyUsage(X509_ASN_ENCODING,&local,bits,1) ||
            bits[0]!=0xa0 || bits[1]!=1 ||
            pCertGetIntendedKeyUsage(X509_ASN_ENCODING,&local,NULL,0)) ExitProcess(1523);

        n=0;
        if (!pCertGetEnhancedKeyUsage(&context,0,NULL,&n) || GetLastError() ||
            n<=sizeof(buffer.usage) || n>sizeof(buffer)) ExitProcess(1524);
        DWORD expected=n--;
        buffer.usage.cUsageIdentifier=42;
        if (pCertGetEnhancedKeyUsage(&context,0,&buffer.usage,&n) || GetLastError()!=ERROR_MORE_DATA ||
            n!=expected || buffer.usage.cUsageIdentifier!=42) ExitProcess(1525);
        if (!pCertGetEnhancedKeyUsage(&context,CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG,&buffer.usage,&n) ||
            GetLastError() || n!=expected || buffer.usage.cUsageIdentifier!=2 ||
            lstrcmpA(buffer.usage.rgpszUsageIdentifier[0],szOID_PKIX_KP_SERVER_AUTH) ||
            lstrcmpA(buffer.usage.rgpszUsageIdentifier[1],szOID_PKIX_KP_CLIENT_AUTH)) ExitProcess(1526);
        if (pCertGetEnhancedKeyUsage(&context,CERT_FIND_PROP_ONLY_ENHKEY_USAGE_FLAG,NULL,&n) ||
            GetLastError()!=CRYPT_E_NOT_FOUND) ExitProcess(1527);

        ext[1].Value=(CRYPT_OBJID_BLOB){sizeof(none),none};
        if (!pCertGetEnhancedKeyUsage(&context,0,&buffer.usage,&n) || GetLastError() ||
            buffer.usage.cUsageIdentifier || n!=sizeof(buffer.usage)) ExitProcess(1528);
        raw[2]=8;
        ext[1].Value=(CRYPT_OBJID_BLOB){sizeof(ids)-1,ids};
        if (pCertGetIntendedKeyUsage(X509_ASN_ENCODING,&local,bits,sizeof(bits)) ||
            pCertGetEnhancedKeyUsage(&context,0,NULL,&n) || GetLastError()!=CRYPT_E_ASN1_CORRUPT)
            ExitProcess(1529);
    }
    if (pCertAddCertificateContextToStore(store,cert,CERT_STORE_ADD_NEW,NULL) ||
        GetLastError()!=CRYPT_E_EXISTS ||
        !pCertAddCertificateContextToStore(store,cert,CERT_STORE_ADD_USE_EXISTING,&other) ||
        !other || !pCertFreeCertificateContext(other)) ExitProcess(1504);
    other=pCertEnumCertificatesInStore(store,NULL);
    if (!other || pCertEnumCertificatesInStore(store,other) ||
        GetLastError()!=CRYPT_E_NOT_FOUND) ExitProcess(1505);

    /* Being present in a supplied store is not evidence of trust. */
    if (pCertGetCertificateChain(NULL,cert,NULL,store,&params,0,NULL,&chain))
    {
        if (!chain || !chain->TrustStatus.dwErrorStatus) ExitProcess(1506);
        pCertFreeCertificateChain(chain);
    }
    else if (chain) ExitProcess(1507);

    copy=pCertDuplicateStore(store);
    if (!copy || !pCertCloseStore(store,0) || pCertDuplicateCertificateContext(cert)!=cert ||
        pCertCloseStore(copy,CERT_CLOSE_STORE_CHECK_FLAG) || GetLastError()!=CRYPT_E_PENDING_CLOSE ||
        !pCertFreeCertificateContext(cert) || cert->pbCertEncoded[0]!=0x30 ||
        !pCertFreeCertificateContext(cert)) ExitProcess(1508);
    /* Closing the source store cannot invalidate a copy in a second store. */
    store=pCertOpenStore("Memory",0,0,0,NULL);
    copy=pCertOpenStore(CERT_STORE_PROV_MEMORY,0,0,0,NULL);
    der[0]=0x30;
    if (!store || !copy ||
        !pCertAddEncodedCertificateToStore(store,X509_ASN_ENCODING,der,size,CERT_STORE_ADD_NEW,&cert) ||
        !pCertAddCertificateContextToStore(copy,cert,CERT_STORE_ADD_ALWAYS,NULL) ||
        !pCertAddCertificateContextToStore(copy,cert,CERT_STORE_ADD_ALWAYS,NULL) ||
        !pCertFreeCertificateContext(cert) || !pCertCloseStore(store,CERT_CLOSE_STORE_CHECK_FLAG))
        ExitProcess(1509);
    unsigned count=0;
    for (other=NULL;(other=pCertEnumCertificatesInStore(copy,other));)
        if (++count>2 || other->hCertStore!=copy || other->pCertInfo->SerialNumber.pbData[3]!=1)
            ExitProcess(1510);
    if (count!=2 || !pCertCloseStore(copy,CERT_CLOSE_STORE_CHECK_FLAG) || !pCertCloseStore(NULL,0) ||
        !pCertFreeCertificateContext(NULL)) ExitProcess(1511);
}

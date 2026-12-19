/* Exercise a TLS client's temporary certificate store without a network,
 * machine roots or private keys. The expired self-signed P-256 certificate
 * (CN=Execute Test, serial 01020304) is only a decoding fixture. */
static void check_cert_store(HMODULE crypt)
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
    CERT_IMPORT(CertGetCertificateChain);
    CERT_IMPORT(CertFreeCertificateChain);
#undef CERT_IMPORT

    store=pCertOpenStore(CERT_STORE_PROV_MEMORY,0,0,CERT_STORE_CREATE_NEW_FLAG,NULL);
    if (!store || pCertEnumCertificatesInStore(store,NULL) || GetLastError()!=CRYPT_E_NOT_FOUND ||
        !pCryptStringToBinaryW(base64,0,CRYPT_STRING_BASE64,der,&size,NULL,NULL)) ExitProcess(1500);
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

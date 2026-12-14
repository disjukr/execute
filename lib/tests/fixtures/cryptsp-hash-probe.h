static void check_crypto_provider(void)
{
    HMODULE dll=LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *acquire)(HCRYPTPROV *,LPCSTR,LPCSTR,DWORD,DWORD)=(void *)required(dll,"CryptAcquireContextA");
    BOOL (WINAPI *release)(HCRYPTPROV,DWORD)=(void *)required(dll,"CryptReleaseContext");
    BOOL (WINAPI *provider)(DWORD,DWORD *,DWORD,WCHAR *,DWORD *)=(void *)required(dll,"CryptGetDefaultProviderW");
    BOOL (WINAPI *enumerate)(DWORD,DWORD *,DWORD,DWORD *,WCHAR *,DWORD *)=(void *)required(dll,"CryptEnumProvidersW");
    BOOL (WINAPI *prop)(HCRYPTPROV,DWORD,BYTE *,DWORD *,DWORD)=(void *)required(dll,"CryptGetProvParam");
    BOOL (WINAPI *random)(HCRYPTPROV,DWORD,BYTE *)=(void *)required(dll,"CryptGenRandom");
    BOOL (WINAPI *load)(HCRYPTPROV,const BYTE *,DWORD,HCRYPTKEY,DWORD,HCRYPTKEY *)=(void *)required(dll,"CryptImportKey");
    BOOL (WINAPI *save)(HCRYPTKEY,HCRYPTKEY,DWORD,DWORD,BYTE *,DWORD *)=(void *)required(dll,"CryptExportKey");
    BOOL (WINAPI *duplicate)(HCRYPTKEY,DWORD *,DWORD,HCRYPTKEY *)=(void *)required(dll,"CryptDuplicateKey");
    BOOL (WINAPI *destroy)(HCRYPTKEY)=(void *)required(dll,"CryptDestroyKey");
    BOOL (WINAPI *encrypt)(HCRYPTKEY,HCRYPTHASH,BOOL,DWORD,BYTE *,DWORD *,DWORD)=(void *)required(dll,"CryptEncrypt");
    BOOL (WINAPI *decrypt)(HCRYPTKEY,HCRYPTHASH,BOOL,DWORD,BYTE *,DWORD *)=(void *)required(dll,"CryptDecrypt");
    HCRYPTPROV ctx;
    WCHAR name[128];
    DWORD type=0,bytes=sizeof(name);
    if (!provider(PROV_RSA_AES,NULL,0,name,&bytes) || bytes!=sizeof(MS_ENH_RSA_AES_PROV_W) ||
        lstrcmpW(name,MS_ENH_RSA_AES_PROV_W) || !acquire(&ctx,NULL,MS_ENH_RSA_AES_PROV_A,PROV_RSA_AES,CRYPT_VERIFYCONTEXT))
        ExitProcess(2184);
    bytes=sizeof(name);
    if (!enumerate(0,NULL,0,&type,name,&bytes) || !type || !name[0]) ExitProcess(2185);
    BYTE buffer[64];
    static BYTE large[65537];
    bytes=sizeof(type);
    if (!prop(ctx,PP_PROVTYPE,(BYTE *)&type,&bytes,0) || type!=PROV_RSA_AES ||
        !random(ctx,sizeof(large),large)) ExitProcess(2186);

    /* FIPS 197 AES-128 example, first CBC block with the default zero IV. */
    struct { BLOBHEADER header; DWORD length; BYTE key[16]; } blob={
        {PLAINTEXTKEYBLOB,CUR_BLOB_VERSION,0,CALG_AES_128},16,
        {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}
    };
    static const BYTE expected[]={0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    HCRYPTKEY key,copy;
    bytes=sizeof(buffer);
    if (!load(ctx,(BYTE *)&blob,sizeof(blob),0,CRYPT_EXPORTABLE,&key) ||
        !save(key,0,PLAINTEXTKEYBLOB,0,buffer,&bytes) || bytes!=sizeof(blob) ||
        !duplicate(key,NULL,0,&copy)) ExitProcess(2187);
    for (DWORD i=0;i<16;i++) {
        if (buffer[sizeof(blob)-16+i]!=i) ExitProcess(2188);
        buffer[i]=i*17;
    }
    bytes=16;
    if (!encrypt(key,0,TRUE,0,buffer,&bytes,sizeof(buffer)) || bytes!=32) ExitProcess(2189);
    for (DWORD i=0;i<16;i++) if (buffer[i]!=expected[i]) ExitProcess(2190);
    if (!decrypt(copy,0,TRUE,0,buffer,&bytes) || bytes!=16) ExitProcess(2191);
    for (DWORD i=0;i<16;i++) if (buffer[i]!=i*17) ExitProcess(2192);
    if (!destroy(copy) || !destroy(key)) ExitProcess(2193);
    BOOL (WINAPI *create)(HCRYPTPROV,ALG_ID,HCRYPTKEY,DWORD,HCRYPTHASH *)=(void *)required(dll,"CryptCreateHash");
    BOOL (WINAPI *append)(HCRYPTHASH,const BYTE *,DWORD,DWORD)=(void *)required(dll,"CryptHashData");
    BOOL (WINAPI *cleanup)(HCRYPTHASH)=(void *)required(dll,"CryptDestroyHash");
    BOOL (WINAPI *verify)(HCRYPTHASH,const BYTE *,DWORD,HCRYPTKEY,LPCWSTR,DWORD)=
        (void *)required(dll,"CryptVerifySignatureW");
    HCRYPTHASH hash;
    /* RSA public test fixture and PKCS#1 v1.5 signature of "guest", in CryptoAPI byte order. */
    static const struct { BLOBHEADER header; RSAPUBKEY rsa; BYTE modulus[128]; } public_key={
        {PUBLICKEYBLOB,CUR_BLOB_VERSION,0,CALG_RSA_SIGN},{0x31415352,1024,65537},{
        0xc7,0xaf,0xb2,0xb4,0x8e,0x44,0xab,0xf6,0x2b,0x34,0xa3,0xa7,0x71,0xc2,0x79,0xdc,
        0x02,0x31,0x45,0xd9,0x2c,0x2e,0x7d,0x48,0x2a,0x07,0xe0,0x86,0x31,0xac,0xc4,0x8c,
        0xf6,0x3d,0xf0,0x0a,0xb3,0x1c,0x03,0x95,0x84,0x7d,0x43,0xe6,0x13,0xa5,0x5b,0x09,
        0x3c,0xa8,0x94,0x99,0x14,0x43,0xb1,0x65,0x33,0x0d,0xe5,0xc2,0x08,0xc3,0x26,0x6d,
        0x88,0x26,0x30,0x61,0x75,0x2b,0xb3,0x48,0x43,0x74,0x92,0xfb,0x32,0xd9,0x73,0x51,
        0xa3,0xb5,0x7d,0x7a,0x8b,0x47,0x4b,0xd7,0xce,0x25,0x1f,0xc1,0xda,0x05,0xb3,0x0c,
        0xb5,0x2a,0x3c,0xfa,0xf8,0xed,0xe5,0x97,0x33,0xe1,0xe0,0xad,0xa8,0x22,0x97,0xea,
        0xc0,0x9a,0xe5,0xf2,0x3b,0xdd,0x74,0x9e,0x55,0xb2,0xc5,0x2e,0x1a,0xa6,0xf6,0xba}
    };
    BYTE signature[]={
        0x2f,0x5b,0x83,0xf1,0x76,0xd3,0x23,0xf9,0x2f,0x27,0x0e,0x88,0x99,0x95,0x8f,0xf2,
        0xfe,0x4d,0x19,0x51,0x41,0x78,0x42,0x5c,0x9c,0x6e,0x5f,0xf6,0x5c,0x93,0x62,0xe3,
        0x8d,0x9d,0x4d,0xab,0xb4,0x9f,0x0b,0xc4,0xe6,0x0e,0xf0,0x1e,0x1d,0xa6,0x65,0x94,
        0x9c,0x16,0x8b,0x5d,0xd8,0x50,0xa2,0x5b,0xb9,0x07,0x35,0x17,0x8e,0x71,0x3e,0x14,
        0xa2,0xf0,0x8f,0x0b,0x07,0xd3,0xa9,0x76,0x01,0x2d,0x26,0xaf,0x44,0x51,0xbf,0x13,
        0x4d,0x54,0x7b,0x35,0x78,0x65,0xeb,0x60,0x77,0x0b,0x1a,0x5c,0xde,0xf4,0x71,0x21,
        0x0e,0x6c,0x5f,0x5c,0xb2,0xc4,0xc0,0x77,0x56,0xa9,0x2e,0xc4,0x5b,0x97,0x15,0x4b,
        0x78,0xf6,0x1c,0xe2,0x9f,0x6c,0xcb,0xaf,0x0f,0x57,0xa2,0x39,0xaa,0x54,0x33,0x9d};
    bytes=sizeof(signature);
    if (!load(ctx,(const BYTE *)&public_key,sizeof(public_key),0,0,&key)) ExitProcess(2194);
    if (!create(ctx,CALG_SHA_256,0,0,&hash) || !append(hash,(const BYTE *)"guest",5,0) ||
        !verify(hash,signature,bytes,key,NULL,0)) ExitProcess(2195);
    signature[3]^=1;
    if (verify(hash,signature,bytes,key,NULL,0) || GetLastError()!=NTE_BAD_SIGNATURE ||
        !cleanup(hash) || !destroy(key) || !release(ctx,0)) ExitProcess(2196);
}

static void check_compiler_hash(void)
{
    check_crypto_provider();
    HMODULE dll=LoadLibraryW(L"cryptsp.dll");
    BOOL (WINAPI *acquire)(HCRYPTPROV *,LPCWSTR,LPCWSTR,DWORD,DWORD)=(void *)required(dll,"CryptAcquireContextW");
    BOOL (WINAPI *release)(HCRYPTPROV,DWORD)=(void *)required(dll,"CryptReleaseContext");
    BOOL (WINAPI *create)(HCRYPTPROV,ALG_ID,HCRYPTKEY,DWORD,HCRYPTHASH *)=(void *)required(dll,"CryptCreateHash");
    BOOL (WINAPI *destroy)(HCRYPTHASH)=(void *)required(dll,"CryptDestroyHash");
    BOOL (WINAPI *append)(HCRYPTHASH,const BYTE *,DWORD,DWORD)=(void *)required(dll,"CryptHashData");
    BOOL (WINAPI *get)(HCRYPTHASH,DWORD,BYTE *,DWORD *,DWORD)=(void *)required(dll,"CryptGetHashParam");
    static const BYTE expected[]={0xa9,0x99,0x3e,0x36,0x47,0x06,0x81,0x6a,0xba,0x3e,
        0x25,0x71,0x78,0x50,0xc2,0x6c,0x9c,0xd0,0xd8,0x9d};
    HCRYPTPROV context;
    HCRYPTHASH hash;
    BYTE digest[20];
    DWORD length=sizeof(DWORD),size;
    if (!acquire(&context,NULL,NULL,PROV_RSA_FULL,CRYPT_VERIFYCONTEXT) ||
        !create(context,CALG_SHA1,0,0,&hash) || !append(hash,(const BYTE *)"a",1,0) ||
        !append(hash,(const BYTE *)"bc",2,0) || !get(hash,HP_HASHSIZE,(BYTE *)&size,&length,0) ||
        size!=20 || get(hash,HP_HASHVAL,digest,&length,0) || length!=20 ||
        GetLastError()!=ERROR_MORE_DATA) ExitProcess(615);
    for (int pass=0;pass<2;pass++) {
        if (!get(hash,HP_HASHVAL,digest,&length,0)) ExitProcess(616);
        for (unsigned i=0;i<20;i++) if (digest[i]!=expected[i]) ExitProcess(617);
    }
    if (append(hash,digest,1,0) || GetLastError()!=NTE_BAD_HASH_STATE ||
        !destroy(hash) || !release(context,0)) ExitProcess(618);
}

static void check_compiler_hash(void)
{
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

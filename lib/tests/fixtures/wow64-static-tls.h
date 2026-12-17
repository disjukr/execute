/* A freestanding PE32 TLS directory. The directory, template and callback
 * pointers all relocate when two DLLs have the same preferred base. */
static DWORD static_index=MAXDWORD;
static const DWORD tls_template=0x4c535431;
static volatile LONG tls_attach,tls_detach;
static DWORD *static_data(void)
{
    if (static_index>=1024 || !__readfsdword(0x2c)) return NULL;
    return ((DWORD **)__readfsdword(0x2c))[static_index];
}
static void NTAPI check_tls(void *image,DWORD reason,void *reserved)
{
    DWORD *data=static_data();
    if (!data || ((DWORD)data&31)) ExitProcess(81);
    if (reason==DLL_PROCESS_ATTACH || reason==DLL_THREAD_ATTACH) {
        if (data[0]!=tls_template || data[1] || data[2]) ExitProcess(82);
        data[1]=GetCurrentThreadId();
        InterlockedIncrement(&tls_attach);
    } else {
        if (data[1]!=GetCurrentThreadId()) ExitProcess(83);
        InterlockedIncrement(&tls_detach);
    }
}
static const PIMAGE_TLS_CALLBACK callbacks[]={check_tls,NULL};
__attribute__((used)) const IMAGE_TLS_DIRECTORY32 _tls_used={
    (DWORD)&tls_template,(DWORD)(&tls_template+1),(DWORD)&static_index,(DWORD)callbacks,8,IMAGE_SCN_ALIGN_32BYTES
};

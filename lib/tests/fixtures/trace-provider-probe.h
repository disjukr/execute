static void check_trace_provider(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"), adv=LoadLibraryW(L"advapi32.dll");
    ULONG (WINAPI *reg)(const GUID *,void *,void *,ULONGLONG *)=(void *)required(base,"EventRegister");
    ULONG (WINAPI *drop)(ULONGLONG)=(void *)required(base,"EventUnregister");
    ULONG (WINAPI *set)(ULONGLONG,ULONG,void *,ULONG)=(void *)required(adv,"EventSetInformation");
    ULONG (WINAPI *write)(ULONGLONG,const void *,const GUID *,const GUID *,ULONG,void *)=
        (void *)required(adv,"EventWriteTransfer");
    GUID id={0x2591a730,0x8119,0x4007,{0x98,0xbb,1,2,3,4,5,6}};
    ULONGLONG a=0,b=0;
    BYTE traits[]={5,0,'p','1',0}, descriptor[16]={0};
    if (reg(&id,NULL,NULL,&a) || reg(&id,NULL,NULL,&b) || !a || !b || a==b ||
        set(a,2,traits,sizeof(traits)) || write(a,descriptor,NULL,NULL,0,NULL) ||
        drop(a) || write(a,descriptor,NULL,NULL,0,NULL)!=ERROR_INVALID_HANDLE ||
        drop(a)!=ERROR_INVALID_HANDLE || write(b,descriptor,NULL,NULL,0,NULL) || drop(b))
        ExitProcess(77);
}

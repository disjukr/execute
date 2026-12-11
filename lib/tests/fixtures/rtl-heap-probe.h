static void check_rtl_heap_lifecycle(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    HANDLE (WINAPI *create)(ULONG,void *,SIZE_T,SIZE_T,void *,void *)=
        (void *)GetProcAddress(ntdll,"RtlCreateHeap");
    HANDLE (WINAPI *destroy)(HANDLE)=(void *)GetProcAddress(ntdll,"RtlDestroyHeap");
    PVOID (WINAPI *allocate)(HANDLE,ULONG,SIZE_T)=(void *)GetProcAddress(ntdll,"RtlAllocateHeap");
    SIZE_T (WINAPI *size)(HANDLE,ULONG,void *)=(void *)GetProcAddress(ntdll,"RtlSizeHeap");
    ULONG (WINAPI *get_heaps)(ULONG,HANDLE *)=(void *)GetProcAddress(ntdll,"RtlGetProcessHeaps");
    if (!create || !destroy || !allocate || !size || !get_heaps) ExitProcess(511);

    HANDLE main=GetProcessHeap(), heaps[16];
    ULONG initial=get_heaps(ARRAYSIZE(heaps),heaps);
    if (!initial || initial>=ARRAYSIZE(heaps) || destroy(main)!=main ||
        destroy((HANDLE)(ULONG_PTR)1)!=(HANDLE)(ULONG_PTR)1) ExitProcess(512);

    HANDLE heap=create(HEAP_GROWABLE,NULL,0,0x10000,NULL,NULL);
    if (!heap || heap==main || get_heaps(ARRAYSIZE(heaps),heaps)!=initial+1) ExitProcess(513);
    ULONG i=0;
    while (i<initial+1 && heaps[i]!=heap) ++i;
    if (i==initial+1) ExitProcess(514);

    BYTE *data=allocate(heap,HEAP_ZERO_MEMORY,512);
    if (!data || size(heap,0,data)!=512) ExitProcess(515);
    for (i=0;i<512;i++)
        if (data[i]) ExitProcess(516);
    data[511]=0xa5;
    if (destroy(heap) || get_heaps(ARRAYSIZE(heaps),heaps)!=initial ||
        destroy(heap)!=heap) ExitProcess(517);
}

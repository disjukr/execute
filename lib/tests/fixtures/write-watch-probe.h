/* SPDX-License-Identifier: GPL-2.0-or-later */

static void check_write_watch(void)
{
    enum { page=4096, pages=20 };
    const SIZE_T size=pages*page;
    volatile BYTE *data=VirtualAlloc(NULL,size,MEM_RESERVE|MEM_WRITE_WATCH,PAGE_READWRITE);
    if (!data) ExitProcess(570);
    void *addresses[pages];
    ULONG_PTR count=pages;
    ULONG granularity=0;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count || granularity!=page ||
        VirtualAlloc((void *)data,size,MEM_COMMIT,PAGE_READWRITE)!=(void *)data) ExitProcess(571);
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count || data[page] ||
        ResetWriteWatch((void *)data,size) || data[page]) ExitProcess(572);
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count) ExitProcess(573);

    /* A single interpreted or translated instruction writes into both pages. */
    __asm__ volatile ("movl $0x44332211,(%0)" : : "r"(data+page-2) : "memory");
    LONG (WINAPI *query_time)(LARGE_INTEGER *)=(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemTime");
    if (!query_time || query_time((LARGE_INTEGER *)(data+2*page))) ExitProcess(574);
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) ||
        count!=3 || addresses[0]!=(void *)data || addresses[1]!=(void *)(data+page) ||
        addresses[2]!=(void *)(data+2*page) || data[page-2]!=0x11 || data[page+1]!=0x44) ExitProcess(574);

    count=1;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET,(void *)data,size,addresses,&count,&granularity) ||
        count!=1 || addresses[0]!=(void *)data) ExitProcess(575);
    DWORD old;
    if (!VirtualProtect((void *)(data+page),page,PAGE_NOACCESS,&old) || old!=PAGE_READWRITE)
        ExitProcess(576);
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) ||
        count!=2 || addresses[0]!=(void *)(data+page) || addresses[1]!=(void *)(data+2*page))
        ExitProcess(577);
    if (ResetWriteWatch((void *)(data+page+11),1) ||
        !VirtualFree((void *)(data+2*page),page,MEM_DECOMMIT) ||
        VirtualAlloc((void *)(data+2*page),page,MEM_COMMIT,PAGE_READWRITE)!=(void *)(data+2*page) ||
        !VirtualProtect((void *)(data+page),page,PAGE_READWRITE,&old)) ExitProcess(578);
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count) ExitProcess(579);

    /* Reset a single hot page, including both ends of the range. Its
     * next write must be observed, with every other dirty bit preserved. */
    for (unsigned i=0;i<pages;++i) data[i*page]=1;
    for (unsigned i=0;i<pages;++i) {
        if (ResetWriteWatch((void *)(data+i*page),page)) ExitProcess(2318);
        count=pages;
        if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count!=pages-1)
            ExitProcess(2318);
        for (unsigned j=0;j<count;++j)
            if (addresses[j]!=(void *)(data+(j+(j>=i))*page)) ExitProcess(2318);
        ++data[i*page];
    }
    count=pages;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET,(void *)data,size,addresses,&count,&granularity) ||
        count!=pages) ExitProcess(2318);

    for (unsigned round=0;round<30;++round) {
        for (unsigned index=0;index<pages;++index) data[index*page]=(BYTE)round;
        count=pages;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET,(void *)data,size,addresses,&count,&granularity) || count!=pages)
            ExitProcess(580);
        for (unsigned index=0;index<pages;++index)
            if (addresses[index]!=(void *)(data+index*page)) ExitProcess(581);
    }
    count=pages;
    if (GetWriteWatch(0,(void *)data,size,addresses,&count,&granularity) || count ||
        ResetWriteWatch((void *)data,size+page)!=~0u || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !VirtualFree((void *)data,0,MEM_RELEASE)) ExitProcess(582);
}

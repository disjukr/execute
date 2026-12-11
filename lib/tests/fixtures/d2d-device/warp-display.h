static void check_warp_display(UINT live,UINT closed)
{
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    if (!gdi) ExitProcess(60);
    kmt_operation memory=require(gdi,"D3DKMTQueryVideoMemoryInfo");
    kmt_operation ownership=require(gdi,"D3DKMTCheckVidPnExclusiveOwnership");
    kmt_operation duplicate=require(gdi,"D3DKMTCreateOutputDupl");
    struct {
        HANDLE process;
        UINT adapter,group;
        UINT64 budget,usage,reservation,available;
        UINT index;
    } query={NULL,live,0,1,2,3,4,0};
    const LONG invalid=(LONG)0xc000000d;
    if (memory(&query) || query.budget || query.usage || query.reservation || query.available)
        ExitProcess(61);
    query.group=1;
    query.process=(HANDLE)(LONG_PTR)-1;
    if (memory(&query)) ExitProcess(62);
    query.budget=5;
    query.group=2;
    if (memory(&query)!=invalid || query.budget!=5) ExitProcess(63);
    query.group=0;
    query.index=1;
    if (memory(&query)!=invalid || query.budget!=5) ExitProcess(64);
    query.index=0;
    query.adapter=closed;
    if (memory(&query)!=invalid || query.budget!=5 || memory(NULL)!=invalid) ExitProcess(65);
    UINT source[]={live,0};
    if (ownership(source) || duplicate(source)!=(LONG)0xc00000bb) ExitProcess(66);
    source[0]=closed;
    if (ownership(source)!=invalid) ExitProcess(67);
}

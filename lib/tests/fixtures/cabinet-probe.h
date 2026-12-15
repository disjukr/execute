#include <fdi.h>

// A single file "x" containing an MSZIP stream with a repeated string.
static const BYTE cab_data[]={
    'M','S','C','F',0,0,0,0,83,0,0,0,0,0,0,0,44,0,0,0,0,0,0,0,
    3,1,1,0,1,0,0,0,0,0,0,0,
    62,0,0,0,1,0,1,0,
    18,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,'x',0,
    0,0,0,0,13,0,18,0,'C','K',203,72,205,201,201,87,200,64,144,138,0
};
static UINT cab_position,cab_written;
static char cab_output[19];

static FNALLOC(cab_alloc) { return HeapAlloc(GetProcessHeap(),0,cb); }
static FNFREE(cab_free) { HeapFree(GetProcessHeap(),0,pv); }
static FNOPEN(cab_open) { cab_position=0; return 1; }
static FNCLOSE(cab_close) { return 0; }
static FNSEEK(cab_seek)
{
    LONG pos=(seektype==2 ? (LONG)sizeof(cab_data) : seektype==1 ? (LONG)cab_position : 0)+dist;
    if (pos<0 || pos>sizeof(cab_data)) return -1;
    return cab_position=pos;
}
static FNREAD(cab_read)
{
    if (cb>sizeof(cab_data)-cab_position) cb=sizeof(cab_data)-cab_position;
    for (UINT i=0;i<cb;++i) ((BYTE *)pv)[i]=cab_data[cab_position++];
    return cb;
}
static FNWRITE(cab_write)
{
    if (hf!=2 || cb>=sizeof(cab_output)-cab_written) return -1;
    for (UINT i=0;i<cb;++i) cab_output[cab_written++]=((char *)pv)[i];
    return cb;
}
static FNFDINOTIFY(cab_notify)
{
    if (fdint==fdintCOPY_FILE)
        return pfdin->cb==18 && pfdin->psz1[0]=='x' && !pfdin->psz1[1] ? 2 : -1;
    if (fdint==fdintCLOSE_FILE_INFO) *(BOOL *)pfdin->pv=pfdin->hf==2;
    return TRUE;
}

static void check_cabinet(void)
{
    HMODULE module=LoadLibraryW(L"CABINET");
    __typeof__(&FDICreate) create=(void *)required(module,"FDICreate");
    __typeof__(&FDIIsCabinet) inspect=(void *)required(module,"FDIIsCabinet");
    __typeof__(&FDICopy) copy=(void *)required(module,"FDICopy");
    __typeof__(&FDIDestroy) destroy=(void *)required(module,"FDIDestroy");
    ERF error={0};
    FDICABINETINFO info;
    BOOL closed=FALSE;
    HFDI handle=create(cab_alloc,cab_free,cab_open,cab_read,cab_write,cab_close,cab_seek,cpuUNKNOWN,&error);
    if (!handle || !inspect(handle,1,&info) || info.cFiles!=1 || info.cbCabinet!=sizeof(cab_data))
        ExitProcess(956);
    if (!copy(handle,"demo.cab","",0,cab_notify,NULL,&closed) || !closed || cab_written!=18 ||
        !destroy(handle) || !FreeLibrary(module)) ExitProcess(957);
    for (UINT i=0;i<sizeof(cab_output);++i)
        if (cab_output[i]!="hello hello hello!"[i]) ExitProcess(958);
}

/* The AMD64 RTL_GENERIC_TABLE layout from Wine ddk/ntddk.h. */
struct generic_probe_table {
    void *root;
    LIST_ENTRY order,*cursor;
    ULONG index,count;
    int (WINAPI *compare)(struct generic_probe_table *,int *,int *);
    void *(WINAPI *allocate)(struct generic_probe_table *,LONG);
    void (WINAPI *release)(struct generic_probe_table *,void *);
    void *context;
};
static int WINAPI generic_probe_compare(struct generic_probe_table *table,int *a,int *b)
{
    return *a<*b ? 0 : *a>*b ? 1 : 2;
}
static void *WINAPI generic_probe_allocate(struct generic_probe_table *table,LONG size)
{
    if (!table->context) return NULL;
    return HeapAlloc(GetProcessHeap(),0,size);
}
static void WINAPI generic_probe_release(struct generic_probe_table *table,void *node)
{
    ++*(unsigned *)table->context;
    HeapFree(GetProcessHeap(),0,node);
}
static void check_generic_table(void)
{
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    typedef struct generic_probe_table Table;
    Table table;
    void (WINAPI *init)(Table *,__typeof__(table.compare),__typeof__(table.allocate),__typeof__(table.release),void *)=
        (void *)required(nt,"RtlInitializeGenericTable");
    int *(WINAPI *insert)(Table *,int *,LONG,BOOLEAN *)=(void *)required(nt,"RtlInsertElementGenericTable");
    int *(WINAPI *find)(Table *,int *)=(void *)required(nt,"RtlLookupElementGenericTable");
    int *(WINAPI *get)(Table *,ULONG)=(void *)required(nt,"RtlGetElementGenericTable");
    int *(WINAPI *next)(Table *,void **)=(void *)required(nt,"RtlEnumerateGenericTableWithoutSplaying");
    BOOLEAN (WINAPI *erase)(Table *,int *)=(void *)required(nt,"RtlDeleteElementGenericTable");
    int keys[]={4,0,2,1,3},*entries[5];
    unsigned freed=0;
    BOOLEAN added;
    init(&table,generic_probe_compare,generic_probe_allocate,generic_probe_release,&freed);
    for (unsigned i=0;i<5;i++) {
        entries[i]=insert(&table,&keys[i],sizeof(int),&added);
        if (!entries[i] || !added || *entries[i]!=keys[i] || entries[i]==&keys[i]) ExitProcess(571);
    }
    if (insert(&table,keys,sizeof(int),&added)!=entries[0] || added || table.count!=5) ExitProcess(572);
    void *cursor=NULL;
    for (int i=0;i<5;i++) {
        int *item=next(&table,&cursor);
        if (!item || *item!=i || get(&table,i)!=entries[i]) ExitProcess(573);
    }
    int absent=9;
    table.context=NULL;
    if (insert(&table,&absent,sizeof(int),NULL) || table.count!=5 || find(&table,&absent)) ExitProcess(574);
    table.context=&freed;
    for (unsigned i=0;i<5;i++)
        if (find(&table,&keys[i])!=entries[i] || !erase(&table,&keys[i]) || erase(&table,&keys[i])) ExitProcess(575);
    if (freed!=5 || table.count || table.root) ExitProcess(576);
}

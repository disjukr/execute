/* Compact USER accelerator objects.
 * The API behavior follows Wine win32u/menu.c's NtUser{Create,Copy,Destroy}AcceleratorTable.
 * Use a process-private table instead of exporting a Wine USER handle service.
 * No menu or message dispatch is supplied here. */
enum { ACCELERATOR_COUNT_MAX=32767 }; /* Win32 CreateAcceleratorTableW */
#define ACCELERATOR_HANDLE_FLAG (UINT64_C(1)<<63)
#define ACCELERATOR_SERIAL_MAX (UINT32_MAX>>1)

struct accelerator_table {
    struct accelerator_table *next;
    UINT_PTR handle;
    SIZE_T refs;
    INT count;
    ACCEL items[];
};

static struct accelerator_table *accelerator_tables;
static unsigned accelerator_serial;
static unsigned accelerator_table_lock;

static void lock_accelerator_tables(void)
{
    /* No guest callbacks, allocations, or caller memory accesses inside this lock. */
    while (__atomic_exchange_n(&accelerator_table_lock,1,__ATOMIC_ACQUIRE))
        __builtin_ia32_pause();
}

static void unlock_accelerator_tables(void)
{
    __atomic_store_n(&accelerator_table_lock,0,__ATOMIC_RELEASE);
}

static UINT_PTR accelerator_namespace(void)
{
    /* Cookies are scalar, not guest addresses or HWNDs. A child cannot
     * look up this parent's cookie even if it creates the same table first. */
    return ACCELERATOR_HANDLE_FLAG | ((UINT_PTR)GetCurrentProcessId()<<31);
}

static struct accelerator_table **find_accelerator(UINT_PTR handle)
{
    struct accelerator_table **link=&accelerator_tables;
    while (*link && (*link)->handle!=handle) link=&(*link)->next;
    return link;
}

static void free_accelerator(struct accelerator_table *table)
{
    if (table) HeapFree(GetProcessHeap(),0,table);
}

static void release_accelerator(struct accelerator_table *table)
{
    lock_accelerator_tables();
    BOOL free_table=!--table->refs;
    unlock_accelerator_tables();
    if (free_table) free_accelerator(table);
}

HACCEL WINAPI CreateAcceleratorTableW(LPACCEL input,INT count)
{
    if (!input || count<1 || count>ACCELERATOR_COUNT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    struct accelerator_table *table=HeapAlloc(GetProcessHeap(),0,sizeof(*table)+count*sizeof(ACCEL));
    if (!table) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    table->count=count;
    table->refs=1; /* the table list owns a reference until Destroy */
    for (INT i=0;i<count;++i) {
        table->items[i].fVirt=input[i].fVirt;
        table->items[i].key=input[i].key;
        table->items[i].cmd=input[i].cmd;
    }

    UINT_PTR handle=accelerator_namespace();
    lock_accelerator_tables();
    if (accelerator_serial<ACCELERATOR_SERIAL_MAX) {
        handle|=++accelerator_serial;
        table->handle=handle;
        table->next=accelerator_tables;
        accelerator_tables=table;
    } else handle=0; /* do not recycle a destroyed handle */
    unlock_accelerator_tables();

    if (!handle) {
        free_accelerator(table);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    }
    return (HACCEL)handle;
}

INT WINAPI CopyAcceleratorTableW(HACCEL source,LPACCEL output,INT count)
{
    if (((UINT_PTR)source & ~(UINT_PTR)ACCELERATOR_SERIAL_MAX)!=accelerator_namespace()) return 0;
    if (output && count<=0) return 0;

    lock_accelerator_tables();
    struct accelerator_table *table=*find_accelerator((UINT_PTR)source);
    if (table) ++table->refs;
    unlock_accelerator_tables();
    if (!table) return 0;

    if (!output || count>table->count) count=table->count;
    if (output) {
        /* Like Wine, only write these three fields, preserve struct padding
         * and the destination tail, and clear the resource terminator bit. */
        for (INT i=0;i<count;++i) {
            output[i].fVirt=table->items[i].fVirt & 0x7f;
            output[i].key=table->items[i].key;
            output[i].cmd=table->items[i].cmd;
        }
    }
    release_accelerator(table);
    return count;
}

BOOL WINAPI DestroyAcceleratorTable(HACCEL handle)
{
    if (((UINT_PTR)handle & ~(UINT_PTR)ACCELERATOR_SERIAL_MAX)!=accelerator_namespace()) return FALSE;

    lock_accelerator_tables();
    struct accelerator_table **link=find_accelerator((UINT_PTR)handle);
    struct accelerator_table *table=*link;
    if (table) *link=table->next;
    unlock_accelerator_tables();
    if (!table) return FALSE;
    release_accelerator(table);
    return TRUE;
}

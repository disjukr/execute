/* Host primitives for Wine's futex-backed thread alerts. */
#include "ntstatus.h"
#include <time.h>
#include "../../process/memory.h"
#define USE_FUTEX
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_FAILED ((void *)-1)
#define TICKSPERSEC 10000000
#define TIMEOUT_INFINITE 0x7fffffffffffffffLL
#define wine_server_obj_handle(h) HandleToULong(h)
extern unsigned worker_tid(void);
struct worker_thread_data { DWORD tid; };
#define get_thread_data() (&(struct worker_thread_data){worker_tid()})
__attribute__((import_module("browser"),import_name("systemTime"))) extern LONGLONG system_time(void);
/* Guest API output is a guest VA, unlike Wine's local alert timeout. */
uint32_t query_guest_utc_time(uintptr_t output)
{
    if (!guest_can_access(output,sizeof(LONGLONG),WRITE)) return STATUS_ACCESS_VIOLATION;
    const LONGLONG utc=system_time(); /* browser UTC FILETIME, not the monotonic QPC clock */
    if (utc<0) return STATUS_UNSUCCESSFUL;
    guest_write(output,&utc,sizeof(utc));
    return STATUS_SUCCESS;
}
#define NtQuerySystemTime(out) ((out)->QuadPart = system_time())
static void *anon_mmap_alloc(size_t len,int prot)
{
    size_t page = __builtin_wasm_memory_grow(0,len / 65536);
    return page == (size_t)-1 ? MAP_FAILED : (void *)(page*65536);
}
/* The first lookup in each block publishes its slab under init_lock. */
#define munmap(p,n) __builtin_trap()
__attribute__((import_module("browser"),import_name("futexWake"))) extern void futex_wake_one(LONG *);
__attribute__((import_module("browser"),import_name("futexWait"))) extern int host_wait(LONG *, double);
static int futex_wait(LONG *word,int zero,const struct timespec *timeout)
{
    return host_wait(word,timeout ? timeout->tv_sec*1000.0 + timeout->tv_nsec/1000000.0 : __builtin_inf());
}
#define ETIMEDOUT 110
#define errno ETIMEDOUT /* host_wait returns -1 only on timeout */
#define NtWaitForAlertByThreadId wine_wait_alert
#define NtAlertThreadByThreadId wine_alert
#include "wine-alert.inc"
static int ensure_alert_block(HANDLE tid)
{
    static int init_lock;
    unsigned block;
    handle_to_index(tid,&block);
    if (block >= ARRAY_SIZE(tid_alert_blocks)) return 0;
    if (__atomic_load_n(&tid_alert_blocks[block],__ATOMIC_ACQUIRE)) return 1;
    while (__atomic_exchange_n(&init_lock,1,__ATOMIC_ACQUIRE)) {}
    int ok = get_tid_alert_entry(tid) != NULL;
    __atomic_store_n(&init_lock,0,__ATOMIC_RELEASE);
    return ok;
}
__attribute__((export_name("NtAlertThreadByThreadId"))) NTSTATUS alert_tid(HANDLE tid)
{
    if (!ensure_alert_block(tid)) return STATUS_INVALID_CID;
    return wine_alert(tid);
}
__attribute__((export_name("NtAlertMultipleThreadByThreadId")))
NTSTATUS alert_tids(uintptr_t tids, ULONG count, uintptr_t unknown1, uintptr_t unknown2)
{
    if (count && !guest_can_access(tids,(size_t)count*sizeof(HANDLE),READ)) return STATUS_ACCESS_VIOLATION;
    for (ULONG i=0;i<count;++i) {
        HANDLE tid;
        guest_read(&tid,tids+i*sizeof(tid),sizeof(tid));
        if (!ensure_alert_block(tid)) return STATUS_INVALID_CID;
    }
    for (ULONG i=0;i<count;++i) {
        HANDLE tid;
        guest_read(&tid,tids+i*sizeof(tid),sizeof(tid));
        NTSTATUS status=alert_tid(tid);
        if (status) return status;
    }
    return STATUS_SUCCESS;
}
__attribute__((export_name("NtWaitForAlertByThreadId"))) NTSTATUS wait_alert(uintptr_t addr, uintptr_t timeout)
{
    LARGE_INTEGER copy;
    if (timeout) guest_read(&copy,timeout,sizeof(copy));
    if (!ensure_alert_block(ULongToHandle(worker_tid()))) return STATUS_INVALID_CID;
    return wine_wait_alert(NULL, timeout ? &copy : NULL);
}

/* Guest-local Shell change notifications. Registration and filtering follow
 * Wine shell32/changenotify.c. This port supports explicit Shell publications
 * to windows on the publishing guest thread; it does not monitor host paths or
 * emulate Explorer's cross-process notification server. */
__declspec(dllimport) LONG WINAPI RtlFlsAlloc(PFLS_CALLBACK_FUNCTION,ULONG *);
__declspec(dllimport) LONG WINAPI RtlFlsGetValue(ULONG,void **);
__declspec(dllimport) LONG WINAPI RtlFlsSetValue(ULONG,void *);
DWORD WindowQuery(HWND,UINT,ULONG_PTR);

enum { shell_sub_staged, shell_sub_live, shell_sub_cancelled };
enum {
    shell_notify_scope=SHCNE_CREATE|SHCNE_DELETE|SHCNE_MKDIR|SHCNE_RMDIR|
        SHCNE_UPDATEDIR|SHCNE_UPDATEITEM|SHCNE_ATTRIBUTES|SHCNE_RENAMEITEM|SHCNE_RENAMEFOLDER,
    shell_notify_rename=SHCNE_RENAMEITEM|SHCNE_RENAMEFOLDER,
};
struct shell_notify_subscription {
    struct shell_notify_subscription *next;
    HWND window;
    DWORD tid;
    ULONG id, watch;
    UINT message;
    LONG events;
    BOOL recursive, new_delivery, shell_level;
    unsigned state;
    WCHAR path[MAX_PATH];
};
struct shell_notify_thread {
    LONG references;
    DWORD tid;
    unsigned depth;
    BOOL running;
    HANDLE worker;
};
struct shell_notify_packet {
    struct shell_notify_packet *next;
    ULONG_PTR cookie;
    DWORD tid;
    LONG event;
    PIDLIST_ABSOLUTE pidls[2];
    BOOL locked;
};
struct shell_watch_open {
    DWORD message, mask, recursive, token;
    WCHAR path[MAX_PATH];
};
struct shell_watch_event {
    DWORD cookie, token, event, folder;
    WCHAR paths[2][MAX_PATH];
};
struct shell_watch_lease {
    struct shell_watch_lease *next;
    DWORD cookie, tid;
    PIDLIST_ABSOLUTE pidls[2];
};
_Static_assert(sizeof(struct shell_watch_open)==536 && offsetof(struct shell_watch_open,path)==16,
               "Shell watch open ABI");
_Static_assert(sizeof(struct shell_watch_event)==1056 && offsetof(struct shell_watch_event,paths)==16,
               "Shell watch event ABI");
static RTL_CRITICAL_SECTION shell_notify_section={.LockCount=-1};
static ULONG shell_notify_index=FLS_OUT_OF_INDEXES, shell_notify_next;
static ULONG_PTR shell_notify_next_packet;
static struct shell_notify_subscription *shell_notify_subscriptions;
static struct shell_notify_packet *shell_notify_packets;
static struct shell_watch_lease *shell_watch_leases;
static unsigned shell_watch_lease_count;

static DWORD shell_watch_status(UINT operation,unsigned token)
{
    return GuiRequest(NULL,GUI_SHELL_WATCH,operation,&token);
}

static void shell_notify_lock(void) { RtlEnterCriticalSection(&shell_notify_section); }
static void shell_notify_unlock(void) { RtlLeaveCriticalSection(&shell_notify_section); }

static void shell_notify_release_thread(struct shell_notify_thread *thread)
{
    if (!InterlockedDecrement(&thread->references)) HeapFree(GetProcessHeap(),0,thread);
}

static void shell_notify_update(DWORD tid,BOOL departing)
{
    struct shell_notify_subscription **cursor=&shell_notify_subscriptions;
    while (*cursor) {
        struct shell_notify_subscription *entry=*cursor;
        if (entry->tid==tid && (departing || entry->state==shell_sub_cancelled)) {
            *cursor=entry->next;
            HeapFree(GetProcessHeap(),0,entry);
            continue;
        }
        if (entry->tid==tid && !entry->watch) entry->state=shell_sub_live;
        cursor=&entry->next;
    }
}

static void WINAPI shell_notify_thread_exit(void *value)
{
    struct shell_notify_thread *thread=value;
    shell_notify_lock();
    shell_notify_update(thread->tid,TRUE);
    struct shell_watch_lease *released=NULL, **lease=&shell_watch_leases;
    while (*lease) {
        struct shell_watch_lease *item=*lease;
        if (item->tid!=thread->tid) { lease=&item->next; continue; }
        *lease=item->next;
        item->next=released;
        released=item;
        --shell_watch_lease_count;
    }
    shell_notify_unlock();
    while (released) {
        struct shell_watch_lease *item=released;
        released=item->next;
        ILFree(item->pidls[0]);
        ILFree(item->pidls[1]);
        HeapFree(GetProcessHeap(),0,item);
    }
    if (thread->worker) CloseHandle(thread->worker);
    shell_notify_release_thread(thread);
}

static struct shell_notify_thread *shell_notify_current(BOOL create)
{
    void *value=NULL;
    shell_notify_lock();
    if (create && shell_notify_index==FLS_OUT_OF_INDEXES) {
        ULONG index;
        if (!RtlFlsAlloc(shell_notify_thread_exit,&index)) shell_notify_index=index;
    }
    ULONG index=shell_notify_index;
    shell_notify_unlock();
    if (index==FLS_OUT_OF_INDEXES) return NULL;
    if (RtlFlsGetValue(index,&value)) value=NULL; /* no FLS block on a new thread */
    if (value || !create) return value;
    struct shell_notify_thread *thread=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*thread));
    if (!thread) return NULL;
    thread->references=1;
    thread->tid=GetCurrentThreadId();
    if (RtlFlsSetValue(index,thread)) {
        shell_notify_release_thread(thread);
        return NULL;
    }
    return thread;
}

/* Release quiet per-thread state even in runtimes that stop a guest without
 * issuing all Windows DLL detach callbacks. Active rows are additionally
 * pruned when their HWND is no longer valid. */
static void shell_notify_forget_unused(struct shell_notify_thread *thread)
{
    if (thread->depth || thread->worker) return;
    shell_notify_lock();
    BOOL empty=TRUE;
    for (struct shell_notify_subscription *entry=shell_notify_subscriptions;entry;entry=entry->next) {
        if (entry->tid!=thread->tid) continue;
        empty=FALSE;
        break;
    }
    shell_notify_unlock();
    if (empty && !RtlFlsSetValue(shell_notify_index,NULL)) shell_notify_release_thread(thread);
}

static void shell_notify_apply(struct shell_notify_thread *thread)
{
    for (;;) {
        DWORD watch=0;
        ULONG id=0;
        shell_notify_lock();
        shell_notify_update(thread->tid,FALSE);
        for (const struct shell_notify_subscription *p=shell_notify_subscriptions;p;p=p->next) {
            if (p->tid!=thread->tid || !p->watch || p->state!=shell_sub_staged ||
                (id && p->id>=id)) continue;
            id=p->id;
            watch=p->watch;
        }
        if (!watch) thread->running=FALSE;
        shell_notify_unlock();
        if (!watch) return;
        // Adapter readiness may be pending; a neighboring thread/worker can
        // service teardown and no Shell lock is held during this RPC.
        DWORD status=shell_watch_status(SHELL_WATCH_READY,watch);
        shell_notify_lock();
        for (struct shell_notify_subscription *p=shell_notify_subscriptions;p;p=p->next) {
            if (p->id==id && p->tid==thread->tid && p->state==shell_sub_staged) {
                p->state=status?shell_sub_cancelled:shell_sub_live;
                break;
            }
        }
        shell_notify_unlock();
    }
}

static DWORD WINAPI shell_notify_worker(void *value)
{
    struct shell_notify_thread *thread=value;
    shell_notify_apply(thread);
    shell_notify_release_thread(thread);
    return 0;
}

/* The outermost Disable joins the committed registration batch. If a guest
 * worker cannot be started the caller finishes it synchronously, outside the
 * lock, rather than leaving phantom async registrations. */
static BOOL shell_notify_schedule(struct shell_notify_thread *thread)
{
    if (!thread->depth) {
        shell_notify_update(thread->tid,FALSE);
        return TRUE;
    }
    if (thread->running) return TRUE;
    if (thread->worker) CloseHandle(thread->worker);
    thread->running=TRUE;
    InterlockedIncrement(&thread->references);
    thread->worker=CreateThread(NULL,0,shell_notify_worker,thread,0,NULL);
    if (!thread->worker) {
        shell_notify_release_thread(thread);
        return FALSE;
    }
    return TRUE;
}

void WINAPI SHChangeNotifyRegisterThread(SCNRT_STATUS status)
{
    DWORD error=GetLastError();
    struct shell_notify_thread *thread=shell_notify_current(status==SCNRT_ENABLE);
    if (status==SCNRT_ENABLE && thread && thread->depth!=UINT_MAX) {
        ++thread->depth;
    } else if (status==SCNRT_DISABLE && thread && thread->depth && !--thread->depth) {
        if (thread->worker) {
            WaitForSingleObject(thread->worker,INFINITE);
            CloseHandle(thread->worker);
            thread->worker=NULL;
        }
        shell_notify_forget_unused(thread);
    }
    SetLastError(error);
}

static BOOL shell_notify_owned_window(HWND window)
{
    DWORD pid=0, tid=WindowQuery(window,GUI_QUERY_WINDOW_THREAD,(ULONG_PTR)&pid);
    return tid && tid==GetCurrentThreadId() && pid==GetCurrentProcessId();
}

ULONG WINAPI SHChangeNotifyRegister(HWND window,int sources,LONG events,UINT message,int count,
                                    const SHChangeNotifyEntry *items)
{
    const BOOL watch=!!(sources&SHCNRF_InterruptLevel);
    const int allowed=SHCNRF_NewDelivery|SHCNRF_ShellLevel|SHCNRF_InterruptLevel|SHCNRF_RecursiveInterrupt;
    if ((sources&~allowed) || !(sources&(SHCNRF_ShellLevel|SHCNRF_InterruptLevel)) ||
        (watch && !(sources&SHCNRF_NewDelivery)) || (!watch && (sources&SHCNRF_RecursiveInterrupt))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (count!=1 || !items || !items[0].pidl || !(events&shell_notify_scope) ||
        message<WM_USER || message>0xffff) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!shell_notify_owned_window(window)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    WCHAR parsed[MAX_PATH], path[MAX_PATH];
    BOOL folder;
    if (FAILED(shell_resolve_pidl_path(items[0].pidl,parsed)) ||
        FAILED(shell_item_resolve_path(parsed,path,&folder))) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return 0;
    }

    struct shell_notify_thread *thread=shell_notify_current(TRUE);
    struct shell_notify_subscription *entry=thread?HeapAlloc(GetProcessHeap(),0,sizeof(*entry)):NULL;
    if (!entry) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    DWORD watch_id=0;
    if (watch) {
        // Only an actual directory may be watched. Do not broaden a single
        // file watch to an entire parent directory behind the caller's back.
        if (!folder) {
            HeapFree(GetProcessHeap(),0,entry);
            shell_notify_forget_unused(thread);
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0;
        }
        struct shell_watch_open exchange;
        exchange.message=message;
        exchange.mask=events&shell_notify_scope;
        exchange.recursive=!!(sources&SHCNRF_RecursiveInterrupt) && items[0].fRecursive;
        exchange.token=0;
        for (UINT i=0;;++i) { exchange.path[i]=path[i]; if (!path[i]) break; }
        DWORD status=GuiRequest(window,GUI_SHELL_WATCH,SHELL_WATCH_OPEN,(unsigned *)&exchange);
        watch_id=exchange.token;
        if (!status && !thread->depth) status=shell_watch_status(SHELL_WATCH_READY,watch_id);
        if (status || !watch_id) {
            if (watch_id) shell_watch_status(SHELL_WATCH_CLOSE,watch_id);
            HeapFree(GetProcessHeap(),0,entry);
            shell_notify_forget_unused(thread);
            SetLastError(status ? status : ERROR_INVALID_HANDLE);
            return 0;
        }
    }
    entry->window=window;
    entry->watch=watch_id;
    entry->tid=thread->tid;
    entry->message=message;
    entry->events=events&shell_notify_scope;
    entry->recursive=folder && items[0].fRecursive;
    entry->new_delivery=!!(sources&SHCNRF_NewDelivery);
    entry->shell_level=!!(sources&SHCNRF_ShellLevel);
    entry->state=watch_id && !thread->depth ? shell_sub_live : shell_sub_staged;
    for (UINT i=0;;++i) { entry->path[i]=path[i]; if (!path[i]) break; }
    shell_notify_lock();
    if (shell_notify_next==ULONG_MAX) {
        shell_notify_unlock();
        if (watch_id) shell_watch_status(SHELL_WATCH_CLOSE,watch_id);
        HeapFree(GetProcessHeap(),0,entry);
        shell_notify_forget_unused(thread);
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return 0;
    }
    ULONG id=entry->id=++shell_notify_next;
    entry->next=shell_notify_subscriptions;
    shell_notify_subscriptions=entry;
    BOOL scheduled=shell_notify_schedule(thread);
    shell_notify_unlock();
    if (!scheduled) {
        shell_notify_apply(thread);
        BOOL committed=FALSE;
        shell_notify_lock();
        for (const struct shell_notify_subscription *p=shell_notify_subscriptions;p;p=p->next)
            if (p->id==id && p->tid==thread->tid && p->state==shell_sub_live) { committed=TRUE; break; }
        shell_notify_unlock();
        if (!committed) { SetLastError(ERROR_OPERATION_ABORTED);return 0; }
    }
    return id;
}

BOOL WINAPI SHChangeNotifyDeregister(ULONG id)
{
    struct shell_notify_thread *thread=shell_notify_current(FALSE);
    if (!thread || !id) return FALSE;
    BOOL found=FALSE, scheduled=TRUE;
    DWORD watch=0;
    shell_notify_lock();
    for (struct shell_notify_subscription *entry=shell_notify_subscriptions;entry;entry=entry->next) {
        if (entry->id==id && entry->tid==thread->tid && entry->state!=shell_sub_cancelled) {
            entry->state=shell_sub_cancelled;
            watch=entry->watch;
            scheduled=shell_notify_schedule(thread);
            found=TRUE;
            break;
        }
    }
    shell_notify_unlock();
    if (watch) shell_watch_status(SHELL_WATCH_CLOSE,watch);
    if (!scheduled) shell_notify_apply(thread);
    if (found) shell_notify_forget_unused(thread);
    return found;
}

static BOOL shell_notify_match(const struct shell_notify_subscription *entry,LPCWSTR path)
{
    if (!*path) return FALSE;
    UINT base=shell_path_length(entry->path), length=shell_path_length(path);
    if (base>length || RtlCompareUnicodeStrings(entry->path,base,path,base,TRUE)) return FALSE;
    return base==length || (entry->recursive && (entry->path[base-1]==L'\\' || path[base]==L'\\'));
}

static PIDLIST_ABSOLUTE shell_notify_item(UINT form,LPCVOID input,BOOL folder,WCHAR path[MAX_PATH])
{
    if (!input) return NULL;
    if (form==SHCNF_IDLIST) {
        if (FAILED(shell_resolve_pidl_path(input,path))) return NULL;
        // Rebuild a canonical guest filesystem PIDL; keep no caller pointer.
    } else if (!shell_exec_path(input,path,FALSE)) return NULL;
    UINT length=shell_path_length(path);
    if (length>3 && path[length-1]==L'\\') path[length-1]=0;
    return shell_item_path_pidl(path,folder);
}

void WINAPI SHChangeNotify(LONG event,UINT flags,LPCVOID first,LPCVOID second)
{
    const UINT form=flags&SHCNF_TYPE;
    if (flags&~(SHCNF_TYPE|SHCNF_FLUSH) || (form!=SHCNF_IDLIST && form!=SHCNF_PATHW) ||
        !(event&shell_notify_scope) || (event&~shell_notify_scope) ||
        (event&(event-1)) || !first || (!!second!=!!(event&shell_notify_rename))) return;
    DWORD tid=GetCurrentThreadId();
    BOOL folder=!!(event&(SHCNE_RENAMEFOLDER|SHCNE_MKDIR|SHCNE_RMDIR|SHCNE_UPDATEDIR));
    WCHAR paths[2][MAX_PATH];
    paths[0][0]=paths[1][0]=0;
    struct shell_notify_packet packet={.tid=tid,.event=event};
    packet.pidls[0]=shell_notify_item(form,first,folder,paths[0]);
    if (second) packet.pidls[1]=shell_notify_item(form,second,folder,paths[1]);
    if (!packet.pidls[0] || (second && !packet.pidls[1])) goto done;

    shell_notify_lock();
    // Registration IDs are monotonic, so reentrant new registrations cannot
    // join an already-issued publication and cancellations take effect.
    ULONG watermark=shell_notify_next, previous=0;
    shell_notify_unlock();

    for (;;) {
        ULONG selected=0;
        HWND window=NULL;
        UINT message=0;
        BOOL new_delivery=FALSE;
        shell_notify_lock();
        for (struct shell_notify_subscription *entry=shell_notify_subscriptions;entry;entry=entry->next) {
            if (entry->id>previous && entry->id<=watermark && (!selected || entry->id<selected) &&
                entry->tid==tid && entry->state==shell_sub_live && entry->shell_level && (entry->events&event) &&
                (shell_notify_match(entry,paths[0]) || shell_notify_match(entry,paths[1]))) {
                selected=entry->id;
                window=entry->window;
                message=entry->message;
                new_delivery=entry->new_delivery;
            }
        }
        shell_notify_unlock();
        if (!selected) break;
        previous=selected;
        if (!shell_notify_owned_window(window)) { SHChangeNotifyDeregister(selected); continue; }
        unsigned address[4];
        if (GuiRequest(window,GUI_GET_WNDPROC,0,address)) {
            WNDPROC proc=(WNDPROC)(UINT_PTR)(((UINT64)address[1]<<32)|address[0]);
            if (!proc) continue;
            if (!new_delivery) {
                proc(window,message,(WPARAM)packet.pidls,event);
                continue;
            }
            shell_notify_lock();
            if (shell_notify_next_packet==0x7fffffff) { shell_notify_unlock(); break; }
            packet.cookie=++shell_notify_next_packet;
            packet.next=shell_notify_packets;
            packet.locked=FALSE;
            shell_notify_packets=&packet;
            shell_notify_unlock();
            proc(window,message,packet.cookie,GetCurrentProcessId());
            shell_notify_lock();
            struct shell_notify_packet **cursor=&shell_notify_packets;
            while (*cursor!=&packet) cursor=&(*cursor)->next;
            *cursor=packet.next;
            shell_notify_unlock();
        }
    }
done:
    ILFree(packet.pidls[0]);
    ILFree(packet.pidls[1]);
}

static HANDLE shell_watch_lock(DWORD cookie,DWORD tid,PIDLIST_ABSOLUTE **items,LONG *event)
{
    struct shell_watch_event packet;
    packet.cookie=cookie;
    if (GuiRequest(NULL,GUI_SHELL_WATCH,SHELL_WATCH_READ,(unsigned *)&packet)) return NULL;
    if (!packet.token || !packet.event || (packet.event&~shell_notify_scope) ||
        (packet.event&(packet.event-1)) || packet.folder>1) return NULL;
    shell_notify_lock();
    BOOL registered=FALSE;
    for (const struct shell_notify_subscription *p=shell_notify_subscriptions;p;p=p->next)
        if (p->watch==packet.token && p->tid==tid && p->state!=shell_sub_cancelled &&
            (p->events&packet.event)) { registered=TRUE; break; }
    if (!registered || shell_watch_lease_count>=64) { shell_notify_unlock();return NULL; }
    ++shell_watch_lease_count;
    shell_notify_unlock();

    struct shell_watch_lease *lease=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*lease));
    if (lease) {
        WCHAR checked[MAX_PATH];
        if (shell_exec_path(packet.paths[0],checked,FALSE))
            lease->pidls[0]=shell_item_path_pidl(checked,packet.folder);
        if ((packet.event&shell_notify_rename) && shell_exec_path(packet.paths[1],checked,FALSE))
            lease->pidls[1]=shell_item_path_pidl(checked,packet.folder);
        if (lease->pidls[0] && (!(packet.event&shell_notify_rename) || lease->pidls[1])) {
            lease->tid=tid;
            lease->cookie=cookie;
            shell_notify_lock();
            lease->next=shell_watch_leases;
            shell_watch_leases=lease;
            shell_notify_unlock();
            if (items) *items=lease->pidls;
            if (event) *event=packet.event;
            return (HANDLE)(ULONG_PTR)cookie;
        }
        ILFree(lease->pidls[0]);
        ILFree(lease->pidls[1]);
        HeapFree(GetProcessHeap(),0,lease);
    }
    shell_notify_lock();
    --shell_watch_lease_count;
    shell_notify_unlock();
    return NULL;
}

HANDLE WINAPI SHChangeNotification_Lock(HANDLE change,DWORD pid,PIDLIST_ABSOLUTE **items,LONG *event)
{
    if (items) *items=NULL;
    if (event) *event=0;
    if (!change || pid!=GetCurrentProcessId()) return NULL;
    DWORD tid=GetCurrentThreadId();
    ULONG_PTR cookie=(ULONG_PTR)change;
    if (cookie>=0x80000000 && cookie<=0xffffffff)
        return shell_watch_lock((DWORD)cookie,tid,items,event);
    HANDLE result=NULL;
    shell_notify_lock();
    for (struct shell_notify_packet *p=shell_notify_packets;p;p=p->next) {
        if ((ULONG_PTR)change==p->cookie && tid==p->tid && !p->locked) {
            if (items) *items=p->pidls;
            if (event) *event=p->event;
            p->locked=TRUE;
            result=change;
            break;
        }
    }
    shell_notify_unlock();
    return result;
}

BOOL WINAPI SHChangeNotification_Unlock(HANDLE lock)
{
    DWORD tid=GetCurrentThreadId();
    ULONG_PTR cookie=(ULONG_PTR)lock;
    if (cookie>=0x80000000 && cookie<=0xffffffff) {
        shell_notify_lock();
        struct shell_watch_lease **cursor=&shell_watch_leases;
        while (*cursor && ((*cursor)->cookie!=cookie || (*cursor)->tid!=tid)) cursor=&(*cursor)->next;
        struct shell_watch_lease *lease=*cursor;
        if (lease) { *cursor=lease->next; --shell_watch_lease_count; }
        shell_notify_unlock();
        if (!lease) return FALSE;
        ILFree(lease->pidls[0]);
        ILFree(lease->pidls[1]);
        HeapFree(GetProcessHeap(),0,lease);
        return TRUE;
    }
    BOOL result=FALSE;
    shell_notify_lock();
    for (struct shell_notify_packet *p=shell_notify_packets;p;p=p->next) {
        if ((ULONG_PTR)lock==p->cookie && tid==p->tid && p->locked) {
            p->locked=FALSE;
            result=TRUE;
            break;
        }
    }
    shell_notify_unlock();
    return result;
}

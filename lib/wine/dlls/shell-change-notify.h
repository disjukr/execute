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
    ULONG id;
    UINT message;
    LONG events;
    BOOL recursive, new_delivery;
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
static RTL_CRITICAL_SECTION shell_notify_section={.LockCount=-1};
static ULONG shell_notify_index=FLS_OUT_OF_INDEXES, shell_notify_next;
static ULONG_PTR shell_notify_next_packet;
static struct shell_notify_subscription *shell_notify_subscriptions;
static struct shell_notify_packet *shell_notify_packets;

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
        if (entry->tid==tid) entry->state=shell_sub_live;
        cursor=&entry->next;
    }
}

static void WINAPI shell_notify_thread_exit(void *value)
{
    struct shell_notify_thread *thread=value;
    shell_notify_lock();
    shell_notify_update(thread->tid,TRUE);
    shell_notify_unlock();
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

static DWORD WINAPI shell_notify_worker(void *value)
{
    struct shell_notify_thread *thread=value;
    shell_notify_lock();
    shell_notify_update(thread->tid,FALSE);
    thread->running=FALSE;
    shell_notify_unlock();
    shell_notify_release_thread(thread);
    return 0;
}

/* A background guest thread commits pending registrations and cancellations.
 * Pending rows can be coalesced (register then cancel) without ever becoming
 * visible. The outermost disable joins the last scheduled batch. */
static void shell_notify_schedule(struct shell_notify_thread *thread)
{
    if (!thread->depth) {
        shell_notify_update(thread->tid,FALSE);
        return;
    }
    if (thread->running) return;
    if (thread->worker) CloseHandle(thread->worker);
    thread->running=TRUE;
    InterlockedIncrement(&thread->references);
    thread->worker=CreateThread(NULL,0,shell_notify_worker,thread,0,NULL);
    if (!thread->worker) {
        thread->running=FALSE;
        shell_notify_release_thread(thread);
        shell_notify_update(thread->tid,FALSE);
    }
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
    if ((sources&~SHCNRF_NewDelivery)!=SHCNRF_ShellLevel) {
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
    entry->window=window;
    entry->tid=thread->tid;
    entry->message=message;
    entry->events=events&shell_notify_scope;
    entry->recursive=folder && items[0].fRecursive;
    entry->new_delivery=!!(sources&SHCNRF_NewDelivery);
    entry->state=shell_sub_staged;
    for (UINT i=0;;++i) { entry->path[i]=path[i]; if (!path[i]) break; }
    shell_notify_lock();
    if (shell_notify_next==ULONG_MAX) {
        shell_notify_unlock();
        HeapFree(GetProcessHeap(),0,entry);
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return 0;
    }
    ULONG id=entry->id=++shell_notify_next;
    entry->next=shell_notify_subscriptions;
    shell_notify_subscriptions=entry;
    shell_notify_schedule(thread);
    shell_notify_unlock();
    return id;
}

BOOL WINAPI SHChangeNotifyDeregister(ULONG id)
{
    struct shell_notify_thread *thread=shell_notify_current(FALSE);
    if (!thread || !id) return FALSE;
    BOOL found=FALSE;
    shell_notify_lock();
    for (struct shell_notify_subscription *entry=shell_notify_subscriptions;entry;entry=entry->next) {
        if (entry->id==id && entry->tid==thread->tid && entry->state!=shell_sub_cancelled) {
            entry->state=shell_sub_cancelled;
            shell_notify_schedule(thread);
            found=TRUE;
            break;
        }
    }
    shell_notify_unlock();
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
                entry->tid==tid && entry->state==shell_sub_live && (entry->events&event) &&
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
            if (shell_notify_next_packet==(ULONG_PTR)-1) { shell_notify_unlock(); break; }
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

HANDLE WINAPI SHChangeNotification_Lock(HANDLE change,DWORD pid,PIDLIST_ABSOLUTE **items,LONG *event)
{
    if (items) *items=NULL;
    if (event) *event=0;
    if (!change || pid!=GetCurrentProcessId()) return NULL;
    DWORD tid=GetCurrentThreadId();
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

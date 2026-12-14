/* Wine server/hook.c range matching and out-of-context queue dispatch. The
 * compact desktop keeps this hook class separate from injected hook chains. */
struct guest_win_event {
    struct list entry;
    struct thread *owner;
    user_handle_t handle;
    client_ptr_t proc;
    unsigned first,last,pid,tid,flags;
};
static struct list guest_win_events=LIST_INIT(guest_win_events);

static void destroy_guest_win_event(struct guest_win_event *hook)
{
    list_remove(&hook->entry);
    free_user_handle(hook->handle);
    free(hook);
}

static void release_thread_win_events(struct thread *thread)
{
    struct guest_win_event *hook,*next;
    LIST_FOR_EACH_ENTRY_SAFE(hook,next,&guest_win_events,struct guest_win_event,entry)
        if (hook->owner==thread) destroy_guest_win_event(hook);
}

EXPORT("registerGuestWinEvent") unsigned register_guest_win_event(unsigned owner,unsigned first,unsigned last,
    unsigned pid,unsigned tid,unsigned flags,uint64_t proc)
{
    struct thread *thread=get_ptid_entry(owner);
    if (!thread || !init_thread_queue(thread)) return ERROR_INVALID_THREAD_ID;
    if (!proc || first>last || flags&~(WINEVENT_SKIPOWNPROCESS|WINEVENT_SKIPOWNTHREAD))
        return ERROR_INVALID_PARAMETER;
    struct guest_win_event *hook=mem_alloc(sizeof(*hook));
    if (!hook) return ERROR_NOT_ENOUGH_MEMORY;
    hook->handle=alloc_user_handle(hook,NULL,NTUSER_OBJ_HOOK);
    if (!hook->handle) { free(hook); return ERROR_NOT_ENOUGH_MEMORY; }
    hook->owner=thread;
    hook->first=first;
    hook->last=last;
    hook->pid=pid;
    hook->tid=tid;
    hook->flags=flags;
    hook->proc=proc;
    list_add_head(&guest_win_events,&hook->entry);
    result[0]=hook->handle;
    return ERROR_SUCCESS;
}

EXPORT("unregisterGuestWinEvent") unsigned unregister_guest_win_event(unsigned tid,unsigned handle)
{
    struct guest_win_event *hook=get_user_object(handle,NTUSER_OBJ_HOOK);
    if (!hook || hook->owner!=get_ptid_entry(tid)) return ERROR_INVALID_HOOK_HANDLE;
    destroy_guest_win_event(hook);
    return ERROR_SUCCESS;
}

static void queue_win_event(unsigned hwnd,unsigned event,unsigned object,unsigned child)
{
    const unsigned tid=current->id;
    const unsigned pid=current->process->id;
    struct guest_win_event *hook;
    LIST_FOR_EACH_ENTRY(hook,&guest_win_events,struct guest_win_event,entry) {
        if (event<hook->first || event>hook->last || (hook->pid && hook->pid!=pid) ||
            (hook->tid && hook->tid!=tid) || (hook->owner==current && (hook->flags&WINEVENT_SKIPOWNTHREAD)) ||
            (hook->owner->process==current->process && (hook->flags&WINEVENT_SKIPOWNPROCESS))) continue;
        const WCHAR unused_module=0;
        post_win_event(hook->owner,event,hwnd,object,child,hook->proc,&unused_module,0,hook->handle);
    }
}

EXPORT("guestWinEventInstalled") unsigned guest_win_event_installed(unsigned event)
{
    struct guest_win_event *hook;
    LIST_FOR_EACH_ENTRY(hook,&guest_win_events,struct guest_win_event,entry)
        if (hook->first<=event && event<=hook->last) return 1;
    return 0;
}

EXPORT("notifyGuestWinEvent") unsigned notify_guest_win_event(unsigned tid,unsigned hwnd,
    unsigned event,unsigned object,unsigned child)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_THREAD_ID;
    struct window *window=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!window || !window->thread || window->thread->process!=current->process)
        return ERROR_INVALID_WINDOW_HANDLE;
    queue_win_event(hwnd,event,object,child);
    return ERROR_SUCCESS;
}

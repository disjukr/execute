/* Wine runs local hooks in reverse registration order. CallNextHookEx
 * continues from the active callback, ignoring its legacy HHOOK parameter. */
struct guest_hook {
    struct guest_hook *next;
    HOOKPROC callback;
    HHOOK handle;
    INT type;
    BOOL removed;
};

struct guest_user_thread {
    struct guest_hook *head,*active;
    struct wm_char_mapping_data wmchar;
    HRAWINPUT raw_handle;
    RAWINPUT raw;
};

static LONG guest_user_thread_slot=-1, guest_hook_id;

static void CALLBACK release_guest_user_thread(void *memory)
{
    struct guest_user_thread *hooks=memory;
    struct guest_hook *hook=hooks->head;
    while (hook) {
        struct guest_hook *next=hook->next;
        HeapFree(GetProcessHeap(),0,hook);
        hook=next;
    }
    HeapFree(GetProcessHeap(),0,hooks);
}

static struct guest_user_thread *get_guest_user_thread(BOOL create)
{
    LONG slot=InterlockedCompareExchange(&guest_user_thread_slot,0,0);
    if (slot==-1) {
        if (!create) return NULL;
        const DWORD candidate=FlsAlloc(release_guest_user_thread);
        if (candidate==FLS_OUT_OF_INDEXES) return NULL;
        slot=InterlockedCompareExchange(&guest_user_thread_slot,candidate,-1);
        if (slot==-1) slot=candidate;
        else FlsFree(candidate);
    }
    const DWORD last_error=GetLastError();
    struct guest_user_thread *hooks=FlsGetValue(slot);
    SetLastError(last_error);
    if (hooks || !create) return hooks;
    hooks=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*hooks));
    if (hooks && !FlsSetValue(slot,hooks)) {
        HeapFree(GetProcessHeap(),0,hooks);
        return NULL;
    }
    return hooks;
}

static void prune_guest_hooks(struct guest_user_thread *hooks)
{
    struct guest_hook **link=&hooks->head;
    while (*link) {
        struct guest_hook *hook=*link;
        if (hook->removed) {
            *link=hook->next;
            HeapFree(GetProcessHeap(),0,hook);
        } else link=&hook->next;
    }
}

static LRESULT invoke_guest_hooks(struct guest_user_thread *hooks,struct guest_hook *first,INT type,INT code,
                                  WPARAM wparam,LPARAM lparam)
{
    for (struct guest_hook *hook=first;hook;hook=hook->next) {
        if (hook->removed || hook->type!=type) continue;
        struct guest_hook *saved=hooks->active;
        hooks->active=hook;
        const LRESULT result=hook->callback(code,wparam,lparam);
        hooks->active=saved;
        if (!saved) prune_guest_hooks(hooks);
        return result;
    }
    return 0;
}

static LRESULT invoke_guest_hook_type(INT type,INT code,WPARAM wparam,LPARAM lparam)
{
    struct guest_user_thread *hooks=get_guest_user_thread(FALSE);
    return hooks ? invoke_guest_hooks(hooks,hooks->head,type,code,wparam,lparam) : 0;
}

HHOOK WINAPI SetWindowsHookExW(INT type,HOOKPROC callback,HINSTANCE module,DWORD tid)
{
    if (type<WH_MIN || type>WH_MAX) {
        SetLastError(ERROR_INVALID_HOOK_FILTER);
        return NULL;
    }
    if (!callback) {
        SetLastError(ERROR_INVALID_FILTER_PROC);
        return NULL;
    }
    if (module) {
        WCHAR image[MAX_PATH];
        const DWORD length=GetModuleFileNameW(module,image,ARRAY_SIZE(image));
        if (!length || length>=ARRAY_SIZE(image)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return NULL;
        }
    }
    if (!tid || tid!=GetCurrentThreadId() ||
        (type!=WH_GETMESSAGE && type!=WH_CALLWNDPROC && type!=WH_CALLWNDPROCRET)) {
        SetLastError(!tid && !module ? ERROR_HOOK_NEEDS_HMOD : ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct guest_user_thread *hooks=get_guest_user_thread(TRUE);
    struct guest_hook *hook=hooks ? HeapAlloc(GetProcessHeap(),0,sizeof(*hook)) : NULL;
    if (!hook) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    const DWORD id=InterlockedIncrement(&guest_hook_id);
    hook->handle=(HHOOK)(UINT_PTR)(0x100000000ULL+id);
    hook->callback=callback;
    hook->type=type;
    hook->removed=FALSE;
    hook->next=hooks->head;
    hooks->head=hook;
    return hook->handle;
}

/* Wine's ANSI/Unicode hook conversion applies to HCBT_CREATEWND. The
 * supported message hooks share the same payload and per-thread chain. */
HHOOK WINAPI SetWindowsHookExA(INT type,HOOKPROC callback,HINSTANCE module,DWORD tid)
{
    return SetWindowsHookExW(type,callback,module,tid);
}

LRESULT WINAPI CallNextHookEx(HHOOK handle,INT code,WPARAM wparam,LPARAM lparam)
{
    (void)handle;
    struct guest_user_thread *hooks=get_guest_user_thread(FALSE);
    if (!hooks || !hooks->active) return 0;
    struct guest_hook *hook=hooks->active;
    return invoke_guest_hooks(hooks,hook->next,hook->type,code,wparam,lparam);
}

BOOL WINAPI UnhookWindowsHookEx(HHOOK handle)
{
    struct guest_user_thread *hooks=get_guest_user_thread(FALSE);
    if (hooks) for (struct guest_hook *hook=hooks->head;hook;hook=hook->next) {
        if (hook->handle!=handle || hook->removed) continue;
        hook->removed=TRUE;
        if (!hooks->active) prune_guest_hooks(hooks);
        return TRUE;
    }
    SetLastError(ERROR_INVALID_HOOK_HANDLE);
    return FALSE;
}

static LRESULT send_hooked_window_message(WNDPROC proc,HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    struct guest_user_thread *hooks=get_guest_user_thread(FALSE);
    if (!hooks || !hooks->head) return CallWindowProcW(proc,hwnd,msg,wp,lp);
    CWPSTRUCT sent={.lParam=lp,.wParam=wp,.message=msg,.hwnd=hwnd};
    invoke_guest_hooks(hooks,hooks->head,WH_CALLWNDPROC,HC_ACTION,TRUE,(LPARAM)&sent);
    proc=window_procedure(hwnd);
    if (!proc) return 0;
    const LRESULT result=CallWindowProcW(proc,hwnd,msg,wp,lp);
    CWPRETSTRUCT returned={.lResult=result,.lParam=lp,.wParam=wp,.message=msg,.hwnd=hwnd};
    invoke_guest_hooks(hooks,hooks->head,WH_CALLWNDPROCRET,HC_ACTION,TRUE,(LPARAM)&returned);
    return result;
}

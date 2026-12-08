/* Private fixture, compiled only in the owned image-list producer.
 * Real AMD64 suspended guest thread gives the fixture an explicit pulse:
 * no result callback runs before queueing returned or after a won cancel.
 * No caller output pointer, browser authority, cache lookup or fake index. */
#include <unknwn.h>
typedef void (WINAPI *icon_done)(IUnknown *,void *,INT,INT);
typedef DWORD (WINAPI *window_thread)(HWND,DWORD *);
typedef BOOL (WINAPI *window_live)(HWND);

enum { COMPLETION_LIMIT=8, DELIVERY_OK=42, DELIVERY_REVOKED=43 };
struct completion {
    UINT_PTR token;
    HANDLE thread;
    HWND hwnd;
    DWORD tid,pid;
    window_thread get_window_thread;
    window_live is_window;
    INT normal,open;
    icon_done done;
    IUnknown *context;
    void *tag;
    volatile LONG canceled;
    BOOL started;
};
static struct completion completions[COMPLETION_LIMIT];
static UINT_PTR next_completion_token=1;

static BOOL owns_window(const struct completion *entry)
{
    DWORD pid=0;
    return entry->is_window(entry->hwnd) &&
        entry->get_window_thread(entry->hwnd,&pid)==entry->tid && pid==entry->pid;
}
static DWORD WINAPI run_icon_completion(void *data)
{
    struct completion *entry=data;
    DWORD result=DELIVERY_REVOKED;
    if (!InterlockedCompareExchange(&entry->canceled,0,0) && owns_window(entry)) {
        entry->done(entry->context,entry->tag,entry->normal,entry->open);
        result=DELIVERY_OK;
    }
    entry->context->lpVtbl->Release(entry->context);
    return result;
}

HRESULT WINAPI ExecuteTestQueueIconCompletion(HWND hwnd,INT normal,INT open,icon_done done,
                                               IUnknown *context,void *tag,UINT_PTR *token)
{
    if (!token) return E_POINTER;
    *token=0;
    if (!hwnd || !done || !context || normal<ALIAS_COUNT || open<ALIAS_COUNT || normal==open)
        return E_INVALIDARG;
    const DWORD tid=GetCurrentThreadId();
    if (InterlockedCompareExchange(&state,LIVE,LIVE)!=LIVE || tid!=builder_tid)
        return E_ACCESSDENIED;
    const INT small_count=backend.count(small_list),large_count=backend.count(large_list);
    if (small_count!=large_count || normal>=small_count || open>=small_count)
        return E_INVALIDARG;
    const HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) return E_NOTIMPL;
    const window_thread get_window_thread=(window_thread)GetProcAddress(user,"GetWindowThreadProcessId");
    const window_live is_window=(window_live)GetProcAddress(user,"IsWindow");
    if (!get_window_thread || !is_window) return E_NOTIMPL;
    struct completion pending={
        .hwnd=hwnd,.tid=tid,.pid=GetCurrentProcessId(),
        .get_window_thread=get_window_thread,.is_window=is_window,
        .normal=normal,.open=open,.done=done,.context=context,.tag=tag,
    };
    if (!owns_window(&pending)) return E_ACCESSDENIED;
    struct completion *entry=NULL;
    for (UINT i=0;i<COMPLETION_LIMIT;i++)
        if (!completions[i].token) { entry=&completions[i]; break; }
    if (!entry || !next_completion_token) return HRESULT_FROM_WIN32(ERROR_BUSY);
    pending.token=next_completion_token++;
    *entry=pending;
    /* Reserve slot and prevent diagnostic list retirement before calling
     * into guest COM and scheduling a concurrent guest thread. */
    InterlockedIncrement(&icon_completion_leases);
    context->lpVtbl->AddRef(context);
    entry->thread=CreateThread(NULL,0,run_icon_completion,entry,CREATE_SUSPENDED,NULL);
    if (!entry->thread) {
        const DWORD error=GetLastError();
        context->lpVtbl->Release(context);
        entry->token=0;
        InterlockedDecrement(&icon_completion_leases);
        return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    *token=entry->token;
    return E_PENDING;
}

/* Fixture scheduler pulse plus join. Cancellation wins only before
 * starting; worker still reaps its real context reference. A failed wait
 * leaves the live slot joinable and cannot retire the image pair early. */
HRESULT WINAPI ExecuteTestPumpIconCompletion(UINT_PTR token,BOOL cancel,DWORD *status)
{
    if (!status) return E_POINTER;
    *status=0;
    if (!token || GetCurrentThreadId()!=builder_tid) return E_ACCESSDENIED;
    struct completion *entry=NULL;
    for (UINT i=0;i<COMPLETION_LIMIT;i++)
        if (completions[i].token==token) { entry=&completions[i]; break; }
    if (!entry || !entry->thread) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (entry->started && cancel) return HRESULT_FROM_WIN32(ERROR_BUSY);
    if (!entry->started) {
        InterlockedExchange(&entry->canceled,cancel);
        if (ResumeThread(entry->thread)!=1) return E_FAIL;
        entry->started=TRUE;
    }
    const DWORD wait=WaitForSingleObject(entry->thread,10000);
    if (wait!=WAIT_OBJECT_0)
        return wait==WAIT_TIMEOUT ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : E_FAIL;
    if (!GetExitCodeThread(entry->thread,status) || !CloseHandle(entry->thread))
        return E_FAIL;
    entry->token=0;
    InterlockedDecrement(&icon_completion_leases);
    return S_OK;
}

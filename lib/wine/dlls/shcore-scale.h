/* SHCORE scale-change registrations for the fixed-DPI guest desktop. */
static const IID scale_agile_object={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
static const IID scale_change_sink={0xabadfe7f,0x04c1,0x4a9f,{0x9b,0x3c,0xa3,0x23,0xf1,0xc8,0x01,0x78}};

struct scale_subscription {
    struct scale_subscription *next;
    DWORD cookie;
    BOOL monitor;
    IUnknown *sink;
    IAgileReference *reference;
};

struct scale_source {
    struct scale_source *next;
    HWND window;
    struct scale_subscription *subscriptions;
};

static SRWLOCK scale_lock=SRWLOCK_INIT;
static struct scale_source desktop_scale_source;
static struct scale_source *scale_sources=&desktop_scale_source;
static DWORD scale_cookie;

BOOL WINAPI IsWindowInDestroy(HWND);
__declspec(dllimport) void WINAPI ExecuteSetWindowScaleCleanup(void (WINAPI *)(HWND));

static struct scale_source **find_scale_source(HWND window)
{
    struct scale_source **link=&scale_sources;
    while (*link && (*link)->window!=window) link=&(*link)->next;
    return link;
}

static void free_scale_subscription(struct scale_subscription *entry)
{
    if (entry->sink) IUnknown_Release(entry->sink);
    if (entry->reference) IAgileReference_Release(entry->reference);
    stream_free(entry);
}

static void WINAPI retire_window_scale_source(HWND window)
{
    AcquireSRWLockExclusive(&scale_lock);
    struct scale_source **link=find_scale_source(window);
    struct scale_source *source=*link;
    if (source) *link=source->next;
    ReleaseSRWLockExclusive(&scale_lock);
    if (!source) return;

    while (source->subscriptions) {
        struct scale_subscription *entry=source->subscriptions;
        source->subscriptions=entry->next;
        free_scale_subscription(entry);
    }
    stream_free(source);
}

static HRESULT register_window_sink(HWND window,IUnknown *sink,DWORD *cookie,BOOL monitor)
{
    if (!cookie) return E_INVALIDARG;
    *cookie=0;
    DWORD pid=0;
    if (!sink || (window && (!GetWindowThreadProcessId(window,&pid) || pid!=GetCurrentProcessId())))
        return E_INVALIDARG;

    struct scale_subscription *entry=stream_alloc(sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    HRESULT hr=S_OK;
    entry->monitor=monitor;
    if (monitor) {
        IUnknown_AddRef(sink);
        entry->sink=sink;
    } else hr=IUnknown_QueryInterface(sink,&scale_agile_object,(void **)&entry->sink);
    if (FAILED(hr))
        hr=RoGetAgileReference(AGILEREFERENCE_DEFAULT,&scale_change_sink,sink,&entry->reference);
    if (FAILED(hr)) {
        free_scale_subscription(entry);
        return hr;
    }

    if (window) {
        /* USER32 may outlive a caller's LoadLibrary reference to SHCORE. */
        HMODULE self;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                (const WCHAR *)retire_window_scale_source,&self)) {
            hr=HRESULT_FROM_WIN32(GetLastError());
            free_scale_subscription(entry);
            return hr;
        }
        ExecuteSetWindowScaleCleanup(retire_window_scale_source);
    }

    /* NULL subscribes to the desktop. The guest has one monitor with constant
     * effective DPI, so there is no initial or synthetic scale change. */
    AcquireSRWLockExclusive(&scale_lock);
    if (window && (!IsWindow(window) || IsWindowInDestroy(window))) hr=E_INVALIDARG;
    else if (scale_cookie==MAXDWORD) hr=E_OUTOFMEMORY;
    else {
        struct scale_source **link=find_scale_source(window);
        if (!*link) {
            *link=stream_alloc(sizeof(**link));
            if (*link) (*link)->window=window;
        }
        struct scale_source *source=*link;
        if (source) {
            entry->cookie=++scale_cookie;
            entry->next=source->subscriptions;
            source->subscriptions=entry;
            *cookie=entry->cookie;
        } else hr=E_OUTOFMEMORY;
    }
    ReleaseSRWLockExclusive(&scale_lock);
    if (FAILED(hr)) free_scale_subscription(entry);
    return hr;
}

static HRESULT revoke_window_sink(HWND window,DWORD cookie,BOOL monitor)
{
    AcquireSRWLockExclusive(&scale_lock);
    struct scale_source *source=*find_scale_source(window);
    if (!source) {
        ReleaseSRWLockExclusive(&scale_lock);
        return S_OK;
    }
    struct scale_subscription **link=&source->subscriptions;
    while (*link && ((*link)->cookie!=cookie || (*link)->monitor!=monitor)) link=&(*link)->next;
    struct scale_subscription *entry=*link;
    if (entry) *link=entry->next;
    ReleaseSRWLockExclusive(&scale_lock);
    if (!entry) return E_INVALIDARG;
    free_scale_subscription(entry);
    return S_OK;
}

HRESULT WINAPI RegisterScaleChangeSinkForWindow(HWND window,IUnknown *sink,DWORD *cookie)
{
    return register_window_sink(window,sink,cookie,FALSE);
}

HRESULT WINAPI RevokeScaleChangeNotificationsForWindow(HWND window,DWORD cookie)
{
    return revoke_window_sink(window,cookie,FALSE);
}

/* The single-monitor desktop never changes a window's monitor. Keep the
 * listener alive until unregistration or HWND teardown, with a 64-bit token. */
HRESULT WINAPI RegisterWindowMonitorChangeListener(HWND window,IUnknown *listener,UINT64 *token)
{
    if (!token) return E_INVALIDARG;
    *token=0;
    if (!window) return E_INVALIDARG;
    DWORD cookie;
    HRESULT hr=register_window_sink(window,listener,&cookie,TRUE);
    if (SUCCEEDED(hr)) *token=cookie;
    return hr;
}

HRESULT WINAPI UnregisterWindowMonitorChangeListener(HWND window,UINT64 token)
{
    if (!window || token>MAXDWORD) return E_INVALIDARG;
    return revoke_window_sink(window,(DWORD)token,TRUE);
}

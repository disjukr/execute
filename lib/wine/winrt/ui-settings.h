/* Guest desktop bindings for Wine UISettings. Queries read preferences on
 * demand. The event table owns subscriptions for the lifetime of their tokens. */
struct ui_settings_event {
    struct ui_settings_event *next;
    IUnknown *handler;
    INT64 token;
    unsigned kind;
};

static SRWLOCK ui_settings_event_lock=SRWLOCK_INIT;
static INT64 ui_settings_token;

static void free_ui_settings_events(struct ui_settings_event *entry)
{
    while (entry) {
        struct ui_settings_event *next=entry->next;
        IUnknown_Release(entry->handler);
        string_free(entry);
        entry=next;
    }
}

static HRESULT add_ui_settings_event(struct ui_settings_event **events,unsigned kind,
                                     IUnknown *handler,EventRegistrationToken *cookie)
{
    if (!handler || !cookie) return E_POINTER;
    cookie->value=0;
    struct ui_settings_event *entry=string_alloc(sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    entry->handler=handler;
    entry->kind=kind;
    entry->next=NULL;
    IUnknown_AddRef(handler);

    AcquireSRWLockExclusive(&ui_settings_event_lock);
    if (ui_settings_token==INT64_MAX) {
        ReleaseSRWLockExclusive(&ui_settings_event_lock);
        free_ui_settings_events(entry);
        return E_OUTOFMEMORY;
    }
    entry->token=++ui_settings_token;
    entry->next=*events;
    *events=entry;
    cookie->value=entry->token;
    ReleaseSRWLockExclusive(&ui_settings_event_lock);
    return S_OK;
}

static HRESULT remove_ui_settings_event(struct ui_settings_event **events,unsigned kind,
                                        EventRegistrationToken cookie)
{
    AcquireSRWLockExclusive(&ui_settings_event_lock);
    while (*events && ((*events)->token!=cookie.value || (*events)->kind!=kind))
        events=&(*events)->next;
    struct ui_settings_event *entry=*events;
    if (entry) *events=entry->next;
    ReleaseSRWLockExclusive(&ui_settings_event_lock);
    if (entry) {
        entry->next=NULL;
        free_ui_settings_events(entry);
    }
    return S_OK;
}

static DWORD ui_preference(const WCHAR *key,const WCHAR *name,DWORD fallback)
{
    DWORD value,size=sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,key,name,RRF_RT_REG_DWORD,NULL,&value,&size) || size!=sizeof(value))
        return fallback;
    return value;
}

static FARPROC ui_user32(const char *name)
{
    HMODULE user32=GetModuleHandleW(L"user32.dll");
    if (!user32) user32=LoadLibraryW(L"user32.dll");
    return user32 ? GetProcAddress(user32,name) : NULL;
}

static HRESULT ui_get_cursor_size(Size *size)
{
    if (!size) return E_POINTER;
    UINT (WINAPI *get_dpi)(void)=(void *)ui_user32("GetDpiForSystem");
    INT (WINAPI *get_metric)(INT,UINT)=(void *)ui_user32("GetSystemMetricsForDpi");
    if (!get_metric || !get_dpi) return E_NOTIMPL;
    const UINT dpi=get_dpi();
    size->Width=get_metric(SM_CXCURSOR,dpi);
    size->Height=get_metric(SM_CYCURSOR,dpi);
    return S_OK;
}

static HRESULT ui_get_scrollbar_size(Size *size)
{
    if (!size) return E_POINTER;
    BOOL (WINAPI *get_parameters)(UINT,UINT,void *,UINT)=(void *)ui_user32("SystemParametersInfoW");
    if (!get_parameters) return E_NOTIMPL;
    NONCLIENTMETRICSW metrics;
    metrics.cbSize=sizeof(metrics);
    if (!get_parameters(SPI_GETNONCLIENTMETRICS,0,&metrics,0)) return E_FAIL;
    size->Width=metrics.iScrollWidth;
    size->Height=metrics.iScrollHeight;
    return S_OK;
}

static HRESULT ui_get_caret_rate(UINT32 *value)
{
    if (!value) return E_POINTER;
    UINT (WINAPI *get_blink_time)(void)=(void *)ui_user32("GetCaretBlinkTime");
    if (!get_blink_time) return E_NOTIMPL;
    *value=get_blink_time();
    return S_OK;
}

/* Typed, in-process proxies for the non-agile spelling factory and its
 * language enumerators. All server calls, including Release, run in the
 * process MTA. Only the proxy supports IAgileObject. */
static const IID spell_factory_iid={0x8e018a9d,0x2415,0x4677,{0xbf,8,0x79,0x4e,0xa6,0x1f,0x94,0xbb}};
static const IID spell_enum_iid={0x101,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID spell_checker_iid={0xb6fd0b71,0xe2bc,0x4653,{0x8d,5,0xf1,0x97,0xe4,0x12,0x77,0x0b}};

struct spelling_proxy {
    const void *vtbl;
    LONG refs;
    const IID *iid;
    IUnknown *server;
};

struct spelling_factory_vtbl {
    IUnknownVtbl base;
    HRESULT (WINAPI *languages)(IUnknown *,IEnumString **);
    HRESULT (WINAPI *supports)(IUnknown *,LPCWSTR,BOOL *);
    HRESULT (WINAPI *create)(IUnknown *,LPCWSTR,IUnknown **);
};

enum spelling_op { SPELL_RELEASE, SPELL_LANGUAGES, SPELL_SUPPORTS, SPELL_CREATE,
                   SPELL_NEXT, SPELL_SKIP, SPELL_RESET, SPELL_CLONE };
struct spelling_call {
    enum spelling_op op;
    IUnknown *server;
    LPCWSTR tag;
    void *output;
    ULONG count,*fetched;
    IStream *stream;
    HRESULT status;
};

static HRESULT wrap_spelling_enum(IEnumString *server,void *out);

static HRESULT dispatch_spelling_call(struct spelling_call *call)
{
    IUnknown *server=call->server;
    const struct spelling_factory_vtbl *factory=(const void *)server->lpVtbl;
    IEnumString *enumerator=(IEnumString *)server,*result=NULL;
    HRESULT hr;
    switch (call->op) {
    case SPELL_RELEASE:
        IUnknown_Release(server);
        return S_OK;
    case SPELL_SUPPORTS:
        return factory->supports(server,call->tag,call->output);
    case SPELL_CREATE: {
        IUnknown *checker=NULL;
        hr=factory->create(server,call->tag,&checker);
        if (FAILED(hr)) return hr;
        if (!checker) return E_UNEXPECTED;
        hr=CoMarshalInterThreadInterfaceInStream(&spell_checker_iid,checker,&call->stream);
        IUnknown_Release(checker);
        return hr;
    }
    case SPELL_NEXT:
        return IEnumString_Next(enumerator,call->count,call->output,call->fetched);
    case SPELL_SKIP:
        return IEnumString_Skip(enumerator,call->count);
    case SPELL_RESET:
        return IEnumString_Reset(enumerator);
    case SPELL_CLONE:
        hr=IEnumString_Clone(enumerator,&result);
        break;
    case SPELL_LANGUAGES:
        hr=factory->languages(server,&result);
        break;
    default: return E_INVALIDARG;
    }
    return FAILED(hr) ? hr : wrap_spelling_enum(result,call->output);
}

static DWORD WINAPI spelling_worker(void *arg)
{
    struct spelling_call *call=arg;
    call->status=CoInitializeEx(NULL,COINIT_MULTITHREADED);
    if (SUCCEEDED(call->status)) {
        call->status=dispatch_spelling_call(call);
        CoUninitialize();
    }
    return 0;
}

static HRESULT call_spelling(void *self,struct spelling_call *call)
{
    call->server=((struct spelling_proxy *)self)->server;
    if (effective_apartment_state()&1) return dispatch_spelling_call(call);
    call->status=E_UNEXPECTED;
    HANDLE thread=CreateThread(NULL,0,spelling_worker,call,0,NULL);
    if (!thread) return HRESULT_FROM_WIN32(GetLastError());
    /* The synchronous call borrows the caller's argument buffers. */
    DWORD wait=WaitForSingleObject(thread,INFINITE);
    CloseHandle(thread);
    return wait==WAIT_OBJECT_0 ? call->status : E_UNEXPECTED;
}

static HRESULT WINAPI spelling_query(IUnknown *self,REFIID iid,void **out)
{
    struct spelling_proxy *proxy=(void *)self;
    if (!out) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,proxy->iid) && !agile_same_guid(iid,&agile_unknown) &&
        !agile_same_guid(iid,&agile_marker)) return E_NOINTERFACE;
    InterlockedIncrement(&proxy->refs);
    *out=self;
    return S_OK;
}
static ULONG WINAPI spelling_addref(IUnknown *self)
{
    return InterlockedIncrement(&((struct spelling_proxy *)self)->refs);
}
static ULONG WINAPI spelling_release(IUnknown *self)
{
    struct spelling_proxy *proxy=(void *)self;
    LONG refs=InterlockedDecrement(&proxy->refs);
    if (!refs) {
        call_spelling(self,&(struct spelling_call){.op=SPELL_RELEASE});
        HeapFree(GetProcessHeap(),0,proxy);
    }
    return refs;
}
static HRESULT WINAPI spelling_languages(IUnknown *self,IEnumString **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return call_spelling(self,&(struct spelling_call){.op=SPELL_LANGUAGES,.output=out});
}
static HRESULT WINAPI spelling_supports(IUnknown *self,LPCWSTR tag,BOOL *out)
{
    if (!out || !tag) return E_INVALIDARG;
    return call_spelling(self,&(struct spelling_call){.op=SPELL_SUPPORTS,.tag=tag,.output=out});
}
static HRESULT WINAPI spelling_create(IUnknown *self,LPCWSTR tag,IUnknown **out)
{
    if (!out || !tag) return E_INVALIDARG;
    *out=NULL;
    struct spelling_call call={.op=SPELL_CREATE,.tag=tag};
    HRESULT hr=call_spelling(self,&call);
    return FAILED(hr) ? hr : CoGetInterfaceAndReleaseStream(call.stream,&spell_checker_iid,(void **)out);
}

static HRESULT WINAPI spelling_enum_query(IEnumString *self,REFIID iid,void **out)
{ return spelling_query((IUnknown *)self,iid,out); }
static ULONG WINAPI spelling_enum_addref(IEnumString *self)
{ return spelling_addref((IUnknown *)self); }
static ULONG WINAPI spelling_enum_release(IEnumString *self)
{ return spelling_release((IUnknown *)self); }
static HRESULT WINAPI spelling_next(IEnumString *self,ULONG count,LPOLESTR *out,ULONG *fetched)
{
    return call_spelling(self,&(struct spelling_call){.op=SPELL_NEXT,.count=count,.output=out,.fetched=fetched});
}
static HRESULT WINAPI spelling_skip(IEnumString *self,ULONG count)
{ return call_spelling(self,&(struct spelling_call){.op=SPELL_SKIP,.count=count}); }
static HRESULT WINAPI spelling_reset(IEnumString *self)
{ return call_spelling(self,&(struct spelling_call){.op=SPELL_RESET}); }
static HRESULT WINAPI spelling_clone(IEnumString *self,IEnumString **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return call_spelling(self,&(struct spelling_call){.op=SPELL_CLONE,.output=out});
}
static HRESULT wrap_spelling_enum(IEnumString *server,void *out)
{
    static const IEnumStringVtbl vtbl={spelling_enum_query,spelling_enum_addref,spelling_enum_release,
        spelling_next,spelling_skip,spelling_reset,spelling_clone};
    if (!server) return E_UNEXPECTED;
    struct spelling_proxy *proxy=HeapAlloc(GetProcessHeap(),0,sizeof(*proxy));
    if (!proxy) { IEnumString_Release(server); return E_OUTOFMEMORY; }
    *proxy=(struct spelling_proxy){&vtbl,1,&spell_enum_iid,(IUnknown *)server};
    *(IEnumString **)out=(IEnumString *)proxy;
    return S_OK;
}

static HRESULT marshal_spell_factory(IUnknown *server,IStream **stream)
{
    static const struct spelling_factory_vtbl vtbl={{spelling_query,spelling_addref,spelling_release},
        spelling_languages,spelling_supports,spelling_create};
    struct spelling_proxy *proxy=HeapAlloc(GetProcessHeap(),0,sizeof(*proxy));
    if (!proxy) return E_OUTOFMEMORY;
    IUnknown_AddRef(server);
    *proxy=(struct spelling_proxy){&vtbl,1,&spell_factory_iid,server};
    HRESULT hr=CoMarshalInterThreadInterfaceInStream(&spell_factory_iid,(IUnknown *)proxy,stream);
    spelling_release((IUnknown *)proxy);
    return hr;
}

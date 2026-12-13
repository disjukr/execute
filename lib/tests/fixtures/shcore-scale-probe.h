/* Scale callbacks should acquire one COM reference per registration and
 * scope each cookie to the desktop or window that issued it. */
typedef HRESULT (WINAPI *register_scale_sink_fn)(HWND,IUnknown *,DWORD *);
typedef HRESULT (WINAPI *revoke_scale_sink_fn)(HWND,DWORD);

struct scale_probe_sink {
    IUnknown iface;
    ULONG refs;
};

static HRESULT WINAPI scale_probe_query(IUnknown *self,REFIID iid,void **out)
{
    static const IID agile={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
    for (SIZE_T i=0;i<sizeof(agile);++i) {
        if (((const BYTE *)iid)[i]!=((const BYTE *)&agile)[i]) {
            *out=NULL;
            return E_NOINTERFACE;
        }
    }
    *out=self;
    IUnknown_AddRef(self);
    return S_OK;
}

static ULONG WINAPI scale_probe_addref(IUnknown *self)
{
    return ++((struct scale_probe_sink *)self)->refs;
}

static ULONG WINAPI scale_probe_release(IUnknown *self)
{
    return --((struct scale_probe_sink *)self)->refs;
}

static void check_shcore_scale(void)
{
    static IUnknownVtbl vtbl={scale_probe_query,scale_probe_addref,scale_probe_release};
    struct scale_probe_sink sink={{&vtbl},1};
    HMODULE shcore=LoadLibraryW(L"shcore.dll");
    if (!shcore) ExitProcess(2083);
    LONG (WINAPI *get_counter)(UINT)=(void *)GetProcAddress(shcore,(LPCSTR)130);
    LONG (WINAPI *increment)(UINT)=(void *)GetProcAddress(shcore,(LPCSTR)131);
    LONG (WINAPI *decrement)(UINT)=(void *)GetProcAddress(shcore,(LPCSTR)132);
    void (WINAPI *set_counter)(UINT,LONG)=(void *)GetProcAddress(shcore,(LPCSTR)133);
    if (!get_counter || !increment || !decrement || !set_counter) ExitProcess(2091);
    LONG original=get_counter(58),other=get_counter(57);
    set_counter(58,-2);
    if (increment(58)!=-1 || get_counter(58)!=-1 || decrement(58)!=-2 ||
        get_counter(57)!=other) ExitProcess(2092);
    set_counter(58,original);
    register_scale_sink_fn reg=(register_scale_sink_fn)GetProcAddress(shcore,(LPCSTR)240);
    revoke_scale_sink_fn revoke=(revoke_scale_sink_fn)GetProcAddress(shcore,(LPCSTR)246);
    if (!reg || !revoke || GetProcAddress(shcore,"RegisterScaleChangeSinkForWindow") ||
        GetProcAddress(shcore,"RevokeScaleChangeNotificationsForWindow"))
        ExitProcess(2084);

    DWORD first=0,second=0,bad=71;
    if (reg((HWND)(ULONG_PTR)7,&sink.iface,&bad)!=E_INVALIDARG || bad || sink.refs!=1 ||
        reg(NULL,&sink.iface,&first) || !first || sink.refs!=2 ||
        reg(NULL,&sink.iface,&second) || !second || first==second || sink.refs!=3)
        ExitProcess(2085);
    if (revoke(NULL,first) || sink.refs!=2 ||
        revoke(NULL,first)!=E_INVALIDARG || sink.refs!=2 ||
        revoke(NULL,second) || sink.refs!=1)
        ExitProcess(2086);

    WNDCLASSW cls={0};
    cls.lpfnWndProc=DefWindowProcW;
    cls.hInstance=GetModuleHandleW(NULL);
    cls.lpszClassName=L"ExecuteScaleProbe";
    if (!RegisterClassW(&cls)) ExitProcess(2087);
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,1,1,NULL,NULL,cls.hInstance,NULL);
    if (!window) ExitProcess(2088);
    HRESULT (WINAPI *scale)(HWND,int *)=(void *)GetProcAddress(shcore,(LPCSTR)244);
    int percent=0;
    if (!scale || scale(window,NULL)!=E_POINTER || scale(window,&percent) ||
        percent!=(int)((GetDpiForWindow(window)*100+48)/96)) ExitProcess(2094);
    if (revoke(window,91) || reg(window,&sink.iface,&first) || !first || sink.refs!=2 ||
        revoke(NULL,first)!=E_INVALIDARG || revoke(window,0)!=E_INVALIDARG || sink.refs!=2)
        ExitProcess(2089);
    HRESULT (WINAPI *watch)(HWND,IUnknown *,UINT64 *)=(void *)GetProcAddress(shcore,(LPCSTR)251);
    HRESULT (WINAPI *unwatch)(HWND,UINT64)=(void *)GetProcAddress(shcore,(LPCSTR)253);
    UINT64 token=~(UINT64)0;
    if (!watch || !unwatch || watch(window,&sink.iface,&token) || !token || sink.refs!=3 ||
        unwatch(window,first)!=E_INVALIDARG || revoke(window,(DWORD)token)!=E_INVALIDARG ||
        unwatch(window,token | ((UINT64)1<<32))!=E_INVALIDARG || sink.refs!=3 ||
        unwatch(window,token) || sink.refs!=2 ||
        watch(window,&sink.iface,&token) || sink.refs!=3) ExitProcess(2093);
    if (!DestroyWindow(window) || sink.refs!=1 || revoke(window,first))
        ExitProcess(2090);
    FreeLibrary(shcore);
}

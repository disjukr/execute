/* ABI probe for a monitor over an empty guest account collection. */
struct monitor_test_factory {
    IInspectableVtbl base;
    HRESULT (WINAPI *create)(IInspectable *,IInspectable *,IInspectable **);
};
struct monitor_test_vtbl {
    IInspectableVtbl base;
    struct {
        HRESULT (WINAPI *add)(IInspectable *,IInspectable *,INT64 *);
        HRESULT (WINAPI *remove)(IInspectable *,INT64);
    } events[3];
};
static LONG monitor_test_refs=1;
static BYTE monitor_test_present;
static ULONG WINAPI monitor_test_add(IInspectable *self) { return ++monitor_test_refs; }
static ULONG WINAPI monitor_test_release(IInspectable *self) { return --monitor_test_refs; }
static HRESULT WINAPI monitor_test_current(IInspectable *self,BYTE *present)
{
    *present=monitor_test_present;
    return S_OK;
}
static HRESULT WINAPI monitor_test_first(IInspectable *self,IInspectable **out)
{
    static struct {
        IInspectableVtbl base;
        HRESULT (WINAPI *current)(IInspectable *,IInspectable **);
        HRESULT (WINAPI *has_current)(IInspectable *,BYTE *);
    } vtbl={{NULL,monitor_test_add,monitor_test_release},NULL,monitor_test_current};
    static IInspectable iterator={&vtbl.base};
    monitor_test_add(&iterator);
    *out=&iterator;
    return S_OK;
}
static void check_web_monitor(IInspectable *statics)
{
    static const IID iid={0x2404eeb2,0x8924,0x4d93,{0xab,0x3a,0x99,0x68,0x8b,0x41,0x9d,0x56}};
    static struct {
        IInspectableVtbl base;
        HRESULT (WINAPI *first)(IInspectable *,IInspectable **);
    } vtbl={{NULL,monitor_test_add,monitor_test_release},monitor_test_first};
    static IInspectable collection={&vtbl.base};
    IInspectable *factory=NULL,*monitor=NULL;
    if (statics->lpVtbl->QueryInterface(statics,&iid,(void **)&factory)!=S_OK || !factory) ExitProcess(70);
    const struct monitor_test_factory *f=(const void *)factory->lpVtbl;
    if (f->create(factory,NULL,&monitor)!=E_INVALIDARG || monitor) ExitProcess(71);
    monitor_test_present=1;
    if (f->create(factory,&collection,&monitor)!=E_NOTIMPL || monitor || monitor_test_refs!=1) ExitProcess(72);
    monitor_test_present=0;
    if (f->create(factory,&collection,&monitor)!=S_OK || !monitor || monitor_test_refs!=1) ExitProcess(73);
    factory->lpVtbl->Release(factory);
    const struct monitor_test_vtbl *m=(const void *)monitor->lpVtbl;
    INT64 tokens[3];
    for (unsigned i=0;i<3;i++)
        if (m->events[i].add(monitor,&collection,tokens+i)!=S_OK) ExitProcess(74);
    if (monitor_test_refs!=4 || tokens[0]==tokens[1] || tokens[1]==tokens[2]) ExitProcess(75);
    if (m->events[1].remove(monitor,tokens[0])!=S_OK || monitor_test_refs!=4) ExitProcess(76);
    if (m->events[0].remove(monitor,tokens[0])!=S_OK || monitor_test_refs!=3) ExitProcess(77);
    if (monitor->lpVtbl->Release(monitor) || monitor_test_refs!=1) ExitProcess(78);
}

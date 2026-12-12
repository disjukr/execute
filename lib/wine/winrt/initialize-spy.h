/* Local COM apartment notifications. Registration and revocation use
 * Wine combase's per-thread cookie and deferred deletion rules. */
static const IID guest_spy_iid={0x34,0,0,{0xc0,0,0,0,0,0,0,0x46}};
struct init_spy {
    struct list entry;
    unsigned id;
    IInitializeSpy *spy;
};
struct spy_state {
    struct list spies;
    unsigned spies_lock;
};
static LONG spy_slot=-1;

static struct spy_state *current_spies(void)
{
    LONG slot=InterlockedCompareExchange(&spy_slot,-1,-1);
    return slot<0 ? NULL : TlsGetValue(slot);
}

static HRESULT get_spy_state(struct spy_state **out)
{
    LONG slot=InterlockedCompareExchange(&spy_slot,-1,-1);
    if (slot<0) {
        DWORD index=TlsAlloc();
        if (index==TLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        slot=InterlockedCompareExchange(&spy_slot,(LONG)index,-1);
        if (slot<0) slot=(LONG)index;
        else TlsFree(index);
    }
    struct spy_state *state=TlsGetValue(slot);
    if (!state) {
        state=string_alloc(sizeof(*state));
        if (!state) return E_OUTOFMEMORY;
        list_init(&state->spies);
        state->spies_lock=0;
        if (!TlsSetValue(slot,state)) {
            string_free(state);
            return E_OUTOFMEMORY;
        }
    }
    *out=state;
    return S_OK;
}

static void discard_empty_spies(struct spy_state *state)
{
    if (!state->spies_lock && list_empty(&state->spies) && TlsSetValue(spy_slot,NULL))
        string_free(state);
}

#define TRACE(...) ((void)0)
#define malloc string_alloc
#define free string_free
#include "wine-initialize-spy.inc"
#undef free
#undef malloc
#undef TRACE

enum spy_event { before_init, after_init, before_uninit, after_uninit };
static HRESULT notify_spies(enum spy_event event,DWORD model,HRESULT result)
{
    struct spy_state *state=current_spies();
    if (!state) return result;
    struct init_spy *entry,*next;
    ++state->spies_lock;
    LIST_FOR_EACH_ENTRY(entry,&state->spies,struct init_spy,entry) {
        IInitializeSpy *spy=entry->spy;
        if (!spy) continue;
        IInitializeSpy_AddRef(spy);
        ULONG count=explicit_apartment_state()>>1;
        switch (event) {
        case before_init: IInitializeSpy_PreInitialize(spy,model,count); break;
        case after_init: result=IInitializeSpy_PostInitialize(spy,result,model,count); break;
        case before_uninit: IInitializeSpy_PreUninitialize(spy,count); break;
        case after_uninit: IInitializeSpy_PostUninitialize(spy,count); break;
        }
        IInitializeSpy_Release(spy);
    }
    if (!--state->spies_lock) {
        LIST_FOR_EACH_ENTRY_SAFE(entry,next,&state->spies,struct init_spy,entry) {
            if (entry->spy) continue;
            list_remove(&entry->entry);
            string_free(entry);
        }
        discard_empty_spies(state);
    }
    return result;
}

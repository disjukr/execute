/* SPDX-License-Identifier: LGPL-2.1-or-later */

struct dragdrop_event_state
{
    struct list handlers;
    LONG concurrent_operations;
};

static void dragdrop_events_init(struct dragdrop_event_state *state)
{
    list_init(&state->handlers);
}

static HRESULT dragdrop_add_handler(struct dragdrop_event_state *state,IUnknown *handler,
                                    EventRegistrationToken *cookie)
{
    struct lifetime_token token={0};
    if (!cookie) return E_POINTER;
    cookie->value=0;
    if (!handler) return E_INVALIDARG;
    HRESULT hr=typed_event_handlers_append(&state->handlers,handler,&token);
    cookie->value=token.value;
    return hr;
}

static HRESULT dragdrop_remove_handler(struct dragdrop_event_state *state,EventRegistrationToken cookie)
{
    struct lifetime_token token={cookie.value};
    return typed_event_handlers_remove(&state->handlers,&token);
}

static HRESULT dragdrop_get_concurrency(struct dragdrop_event_state *state,boolean *value)
{
    if (!value) return E_POINTER;
    *value=(boolean)InterlockedCompareExchange(&state->concurrent_operations,0,0);
    return S_OK;
}

static HRESULT dragdrop_set_concurrency(struct dragdrop_event_state *state,boolean value)
{
    InterlockedExchange(&state->concurrent_operations,value);
    return S_OK;
}

static void release_typed_handlers(struct list *handlers)
{
    struct list entries=LIST_INIT(entries);
    struct typed_event_handler_entry *entry,*next;

    AcquireSRWLockExclusive(&handlers_cs);
    list_move_tail(&entries,handlers);
    ReleaseSRWLockExclusive(&handlers_cs);

    /* Delegates can call guest code while releasing their last reference. */
    LIST_FOR_EACH_ENTRY_SAFE(entry,next,&entries,struct typed_event_handler_entry,entry)
    {
        list_remove(&entry->entry);
        IUnknown_Release(entry->handler);
        string_free(entry);
    }
}

static void dragdrop_events_cleanup(struct dragdrop_event_state *state)
{
    release_typed_handlers(&state->handlers);
}

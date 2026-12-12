/* Process-local first-chance callbacks for software RaiseException. Keep
 * callbacks outside the lock so a handler may remove itself or raise again. */
struct guest_handler {
    PVECTORED_EXCEPTION_HANDLER callback;
    ULONG_PTR token;
};
static SRWLOCK handler_lock = SRWLOCK_INIT;
static struct guest_handler handlers[64];
static unsigned handler_count;
static ULONG_PTR last_handler;

void *WINAPI AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER callback)
{
    ULONG_PTR token = 0;
    AcquireSRWLockExclusive(&handler_lock);
    if (callback && handler_count < ARRAY_SIZE(handlers)) {
        if (first)
            for (unsigned i = handler_count; i; --i) handlers[i] = handlers[i-1];
        token = ++last_handler;
        handlers[first ? 0 : handler_count] = (struct guest_handler){ callback, token };
        ++handler_count;
    }
    ReleaseSRWLockExclusive(&handler_lock);
    return (void *)token;
}

ULONG WINAPI RemoveVectoredExceptionHandler(void *token)
{
    ULONG removed = 0;
    AcquireSRWLockExclusive(&handler_lock);
    for (unsigned i = 0; i < handler_count; ++i) {
        if (handlers[i].token != (ULONG_PTR)token) continue;
        --handler_count;
        for (; i < handler_count; ++i) handlers[i] = handlers[i+1];
        removed = 1;
        break;
    }
    ReleaseSRWLockExclusive(&handler_lock);
    return removed;
}

BOOL guest_vectored_raise(EXCEPTION_RECORD *record)
{
    ULONG_PTR tokens[ARRAY_SIZE(handlers)];
    AcquireSRWLockShared(&handler_lock);
    unsigned count = handler_count;
    for (unsigned i = 0; i < count; ++i) tokens[i] = handlers[i].token;
    ReleaseSRWLockShared(&handler_lock);
    if (!count) return FALSE;
    CONTEXT context;
    RtlCaptureContext(&context);
    context.Rip = (ULONG_PTR)record->ExceptionAddress;
    EXCEPTION_POINTERS pointers = { record, &context };
    for (unsigned i = 0; i < count; ++i) {
        PVECTORED_EXCEPTION_HANDLER callback = NULL;
        AcquireSRWLockShared(&handler_lock);
        for (unsigned j = 0; j < handler_count; ++j)
            if (handlers[j].token == tokens[i]) callback = handlers[j].callback;
        ReleaseSRWLockShared(&handler_lock);
        if (callback && callback(&pointers) == EXCEPTION_CONTINUE_EXECUTION)
            return !(record->ExceptionFlags & EXCEPTION_NONCONTINUABLE);
    }
    return FALSE;
}

/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned long DWORD;
typedef struct Events {
    volatile long count;
    volatile long event[2];
    volatile long shutdown;
} Events;

static Events *observed;
static int attached;

#ifdef ROOT_MODULE
#define MARKER 1
__declspec(dllimport) int DependencyValue(void);
__declspec(dllexport) int RootValue(void)
{
    return attached && DependencyValue() == 37 ? 73 : 0;
}
#else
#define MARKER 2
__declspec(dllexport) int DependencyValue(void)
{
    return attached ? 37 : 0;
}
#endif

__declspec(dllexport) void ObserveEvents(Events *events)
{
    observed = events;
}

int Entry(void *instance, DWORD reason, void *reserved)
{
    (void)instance;
    if (reason == 1) {
#ifdef ROOT_MODULE
        /* The loader must attach B before running A's process attach. */
        if (DependencyValue() != 37) return 0;
#endif
        attached = 1;
    } else if (reason == 0) {
        if (observed) {
            if (reserved) __atomic_add_fetch(&observed->shutdown, 1, __ATOMIC_SEQ_CST);
            else {
                long slot = __atomic_fetch_add(&observed->count, 1, __ATOMIC_SEQ_CST);
                if (slot < 2) __atomic_store_n(&observed->event[slot], MARKER, __ATOMIC_SEQ_CST);
            }
        }
        attached = 0;
    }
    return 1;
}

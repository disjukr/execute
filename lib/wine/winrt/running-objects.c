/* Guest-local Running Object Table. The RPC service and its marshaled
 * pointers cannot be shared with a browser guest. Keep the Wine name
 * reduction, comparison and enumeration algorithms on the guest side.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define ROT_DEFINE_GUIDS
#include "guest-moniker.h"

typedef struct { ULONG ulCntData; BYTE abData[1]; } MonikerComparisonData;
typedef struct { IRunningObjectTable IRunningObjectTable_iface; } RunningObjectTableImpl;

static inline RunningObjectTableImpl *impl_from_IRunningObjectTable(IRunningObjectTable *iface)
{
    return CONTAINING_RECORD(iface, RunningObjectTableImpl, IRunningObjectTable_iface);
}
#include "wine-rot.inc"

struct registration
{
    struct registration *next;
    LONG refs;
    DWORD cookie;
    BOOL strong;
    IUnknown *object;
    IMoniker *name;
    MonikerComparisonData *key;
    FILETIME modified;
};
static struct registration *active;
static SRWLOCK table_lock = SRWLOCK_INIT;
static DWORD next_cookie;

static void release_entry(struct registration *entry)
{
    if (InterlockedDecrement(&entry->refs)) return;
    if (entry->strong) IUnknown_Release(entry->object);
    IMoniker_Release(entry->name);
    free(entry->key);
    free(entry);
}

static struct registration *find_entry(const MonikerComparisonData *key)
{
    struct registration *entry;
    for (entry = active; entry; entry = entry->next)
        if (entry->key->ulCntData == key->ulCntData &&
            !memcmp(entry->key->abData, key->abData, key->ulCntData)) break;
    return entry;
}

static struct registration **cookie_slot(DWORD cookie)
{
    struct registration **slot = &active;
    while (*slot && (*slot)->cookie != cookie) slot = &(*slot)->next;
    return slot;
}

static HRESULT WINAPI register_object(IRunningObjectTable *iface, DWORD flags,
        IUnknown *object, IMoniker *name, DWORD *cookie)
{
    struct registration *entry;
    HRESULT hr;
    if (!name || !object || !cookie ||
        (flags & ~(ROTFLAGS_REGISTRATIONKEEPSALIVE | ROTFLAGS_ALLOWANYCLIENT))) return E_INVALIDARG;
    if (!(entry = calloc(1, sizeof(*entry)))) return E_OUTOFMEMORY;
    hr = reduce_moniker(name, NULL, &entry->name);
    if (FAILED(hr)) { free(entry); return hr; }
    entry->refs = 1;
    hr = get_moniker_comparison_data(entry->name, &entry->key);
    if (hr != S_OK) { release_entry(entry); return hr; }
    entry->object = object;
    /* Weak registrations must be revoked by the server before destruction. */
    if ((entry->strong = (flags & ROTFLAGS_REGISTRATIONKEEPSALIVE)))
        IUnknown_AddRef(object);
    GetSystemTimeAsFileTime(&entry->modified);

    AcquireSRWLockExclusive(&table_lock);
    if (find_entry(entry->key)) hr = MK_S_MONIKERALREADYREGISTERED;
    do ++next_cookie; while (!next_cookie || *cookie_slot(next_cookie));
    *cookie = entry->cookie = next_cookie;
    entry->next = active;
    active = entry;
    ReleaseSRWLockExclusive(&table_lock);
    return hr;
}

static HRESULT WINAPI revoke_object(IRunningObjectTable *iface, DWORD cookie)
{
    struct registration **slot, *entry;
    AcquireSRWLockExclusive(&table_lock);
    slot = cookie_slot(cookie);
    if ((entry = *slot)) *slot = entry->next;
    ReleaseSRWLockExclusive(&table_lock);
    if (!entry) return E_INVALIDARG;
    release_entry(entry);
    return S_OK;
}

/* Never call a guest COM method while holding the table lock. */
static HRESULT lookup(IMoniker *name, IUnknown **object, FILETIME *modified)
{
    MonikerComparisonData *key;
    struct registration *entry;
    IMoniker *reduced;
    HRESULT hr;
    if (!name) return E_INVALIDARG;
    hr = reduce_moniker(name, NULL, &reduced);
    if (FAILED(hr)) return hr;
    hr = get_moniker_comparison_data(reduced, &key);
    IMoniker_Release(reduced);
    if (hr != S_OK) return hr;
    AcquireSRWLockExclusive(&table_lock);
    if ((entry = find_entry(key))) {
        if (modified) *modified = entry->modified;
        if (object) InterlockedIncrement(&entry->refs);
    }
    ReleaseSRWLockExclusive(&table_lock);
    free(key);
    if (!entry) return MK_E_UNAVAILABLE;
    if (object) {
        *object = entry->object;
        IUnknown_AddRef(entry->object);
        release_entry(entry);
    }
    return S_OK;
}

static HRESULT WINAPI is_running(IRunningObjectTable *iface, IMoniker *name)
{
    HRESULT hr = lookup(name, NULL, NULL);
    return hr == MK_E_UNAVAILABLE ? S_FALSE : hr;
}

static HRESULT WINAPI get_object(IRunningObjectTable *iface, IMoniker *name, IUnknown **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    return lookup(name, out, NULL);
}

static HRESULT WINAPI note_change(IRunningObjectTable *iface, DWORD cookie, FILETIME *time)
{
    struct registration *entry;
    if (!time) return E_INVALIDARG;
    AcquireSRWLockExclusive(&table_lock);
    if ((entry = *cookie_slot(cookie))) entry->modified = *time;
    ReleaseSRWLockExclusive(&table_lock);
    return entry ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI get_change(IRunningObjectTable *iface, IMoniker *name, FILETIME *out)
{
    if (!out) return E_INVALIDARG;
    return lookup(name, NULL, out);
}

static HRESULT WINAPI enum_running(IRunningObjectTable *iface, IEnumMoniker **out)
{
    struct registration *entry, **entries;
    IMoniker **names;
    unsigned int i = 0, count = 0;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    AcquireSRWLockExclusive(&table_lock);
    for (entry = active; entry; entry = entry->next) count++;
    entries = calloc(count + 1, sizeof(*entries) + sizeof(*names));
    if (!entries) {
        ReleaseSRWLockExclusive(&table_lock);
        return E_OUTOFMEMORY;
    }
    names = (IMoniker **)(entries + count);
    for (entry = active; entry; entry = entry->next) {
        InterlockedIncrement(&entry->refs);
        entries[i] = entry;
        names[i++] = entry->name;
    }
    ReleaseSRWLockExclusive(&table_lock);
    hr = enumerate_monikers(names, count, out);
    while (i) release_entry(entries[--i]);
    free(entries);
    return hr;
}

static const IRunningObjectTableVtbl rot_methods = {
    RunningObjectTableImpl_QueryInterface, RunningObjectTableImpl_AddRef, RunningObjectTableImpl_Release,
    register_object, revoke_object, is_running, get_object, note_change, get_change, enum_running
};
static RunningObjectTableImpl rot = { { &rot_methods } };

HRESULT WINAPI GetRunningObjectTable(DWORD reserved, IRunningObjectTable **out)
{
    APTTYPE apt;
    APTTYPEQUALIFIER qualifier;
    HRESULT hr;
    if (reserved) return E_UNEXPECTED;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = CoGetApartmentType(&apt, &qualifier);
    if (FAILED(hr)) return hr;
    *out = &rot.IRunningObjectTable_iface;
    IRunningObjectTable_AddRef(*out);
    return S_OK;
}

static HRESULT activate_persisted_object(REFCLSID clsid, IUnknown *outer, DWORD context, REFIID iid, void **out)
{
    if (IsEqualCLSID(clsid, &CLSID_ItemMoniker))
        return ItemMoniker_CreateInstance(NULL, outer, iid, out);
    if (IsEqualCLSID(clsid, &CLSID_AntiMoniker))
        return AntiMoniker_CreateInstance(NULL, outer, iid, out);
    if (IsEqualCLSID(clsid, &CLSID_CompositeMoniker))
        return CompositeMoniker_CreateInstance(NULL, outer, iid, out);
    return CoCreateInstance(clsid, outer, context, iid, out);
}
const GUID GUID_NULL = {0};
#include "wine-class-storage.inc"

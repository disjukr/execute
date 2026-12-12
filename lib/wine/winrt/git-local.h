/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Non-agile GIT entries without an in-process proxy stay apartment-bound.
 * Called with git_section held. Pin the entry during QueryInterface so
 * guest code can reenter the table and revoke the same cookie. */
static HRESULT git_access_local(StdGITEntry *entry,BOOL revoke,REFIID iid,void **out)
{
    UINT64 current;
    HRESULT hr=RoGetApartmentIdentifier(&current);
    if (out) *out=NULL;
    if (SUCCEEDED(hr) && current!=entry->apartment) hr=RPC_E_WRONG_THREAD;
    if (SUCCEEDED(hr) && !revoke && (!out || !iid)) hr=E_INVALIDARG;
    if (FAILED(hr)) {
        ReleaseSRWLockExclusive(&git_section);
        return hr;
    }
    if (revoke) list_remove(&entry->entry);
    else InterlockedIncrement(&entry->refs);
    ReleaseSRWLockExclusive(&git_section);
    if (!revoke) hr=IUnknown_QueryInterface(entry->local,iid,out);
    if (!InterlockedDecrement(&entry->refs)) {
        IUnknown_Release(entry->local);
        free(entry);
    }
    return hr;
}

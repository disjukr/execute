/* SPDX-License-Identifier: LGPL-2.1-or-later
 * GUID atoms have process lifetime, independent of the thread and of
 * any registration cookies returned by ITfSource. */
static SRWLOCK atom_lock=SRWLOCK_INIT;
static GUID *atoms;
static DWORD atom_count,atom_capacity;

static HRESULT WINAPI CategoryMgr_RegisterGUID(ITfCategoryMgr *iface,REFGUID guid,TfGuidAtom *out)
{
    DWORD i;
    if (!guid || !out) return E_INVALIDARG;
    AcquireSRWLockExclusive(&atom_lock);
    for (i=0;i<atom_count;i++) if (IsEqualGUID(guid,&atoms[i])) break;
    if (i==atom_count) {
        if (i==atom_capacity) {
            DWORD size=i ? i*2 : 16;
            GUID *next=size<=i ? NULL : atoms ?
                HeapReAlloc(GetProcessHeap(),0,atoms,size*sizeof(*atoms)) : malloc(size*sizeof(*atoms));
            if (!next) {
                ReleaseSRWLockExclusive(&atom_lock);
                return E_OUTOFMEMORY;
            }
            atoms=next;
            atom_capacity=size;
        }
        atoms[atom_count++]=*guid;
    }
    *out=i+1;
    ReleaseSRWLockExclusive(&atom_lock);
    return S_OK;
}

static HRESULT WINAPI CategoryMgr_GetGUID(ITfCategoryMgr *iface,TfGuidAtom atom,GUID *out)
{
    if (!out) return E_INVALIDARG;
    AcquireSRWLockShared(&atom_lock);
    *out=atom && atom<=atom_count ? atoms[atom-1] : GUID_NULL;
    ReleaseSRWLockShared(&atom_lock);
    return S_OK;
}

static HRESULT WINAPI CategoryMgr_IsEqualTfGuidAtom(ITfCategoryMgr *iface,TfGuidAtom atom,REFGUID guid,BOOL *out)
{
    if (!guid || !out) return E_INVALIDARG;
    AcquireSRWLockShared(&atom_lock);
    *out=atom && atom<=atom_count && IsEqualGUID(guid,&atoms[atom-1]);
    ReleaseSRWLockShared(&atom_lock);
    return S_OK;
}

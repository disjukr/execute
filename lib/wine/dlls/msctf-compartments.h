/* SPDX-License-Identifier: LGPL-2.1-or-later */
static void notify_compartment(struct list *list,const GUID *id)
{
    References *sinks=snapshot_sinks(list);
    if (!sinks) return;
    const GUID key=*id;
    for (ULONG i=0;i<sinks->count;i++) {
        ITfCompartmentEventSink *sink=(ITfCompartmentEventSink *)sinks->values[i];
        ITfCompartmentEventSink_OnChange(sink,&key);
    }
    release_refs(sinks);
}

#include "wine-msctf-compartments.inc"

static HRESULT attach_compartments(void *owner,ITfCompartmentMgr **out)
{
    return CompartmentMgr_Constructor((IUnknown *)owner,&IID_IUnknown,(IUnknown **)out);
}

static ITfCompartmentMgr *global_compartments;
static HRESULT WINAPI get_compartment(ITfThreadMgrEx *iface,ITfCompartmentMgr **out)
{
    if (!out) return E_INVALIDARG;
    ITfCompartmentMgr *manager=InterlockedCompareExchangePointer((void **)&global_compartments,NULL,NULL);
    if (!manager) {
        ITfCompartmentMgr *created;
        HRESULT hr=CompartmentMgr_Constructor(NULL,&IID_ITfCompartmentMgr,(IUnknown **)&created);
        if (FAILED(hr)) return hr;
        manager=InterlockedCompareExchangePointer((void **)&global_compartments,created,NULL);
        if (manager) ITfCompartmentMgr_Release(created);
        else manager=created;
    }
    ITfCompartmentMgr_AddRef(manager);
    *out=manager;
    return S_OK;
}

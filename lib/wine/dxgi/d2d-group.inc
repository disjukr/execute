/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct group {
    ID2D1GeometryGroup iface;
    LONG refs;
    ID2D1Factory *owner;
    UINT count;
    D2D1_FILL_MODE mode;
    ID2D1Geometry *children[];
};
static const ID2D1GeometryGroupVtbl group_vt;
static HRESULT WINAPI group_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
        !equal(iid,&IID_ID2D1Geometry) && !equal(iid,&IID_ID2D1GeometryGroup)) return E_NOINTERFACE;
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI group_release(IUnknown *i)
{
    struct group *g=(void *)i;
    ULONG n=InterlockedDecrement(&g->refs);
    if (!n) {
        for (UINT j=0;j<g->count;j++) IUnknown_Release((IUnknown *)g->children[j]);
        IUnknown_Release((IUnknown *)g->owner);
        dispose(g);
    }
    return n;
}
static D2D1_FILL_MODE WINAPI group_mode(ID2D1GeometryGroup *i) {return ((struct group *)i)->mode;}
static UINT WINAPI group_count(ID2D1GeometryGroup *i) {return ((struct group *)i)->count;}
static void WINAPI group_sources(ID2D1GeometryGroup *i,ID2D1Geometry **out,UINT count)
{
    struct group *g=(void *)i;
    for (UINT j=0;j<min(count,g->count);j++) {
        out[j]=g->children[j];
        IUnknown_AddRef((IUnknown *)out[j]);
    }
}
static HRESULT WINAPI make_group(ID2D1Factory *i,D2D1_FILL_MODE mode,ID2D1Geometry **items,UINT count,ID2D1GeometryGroup **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((!items && count) || count>65536) return E_INVALIDARG;
    for (UINT j=0;j<count;j++) if (!items[j]) return E_INVALIDARG;
    struct group *g=allocate(sizeof(*g)+count*sizeof(*items));
    if (!g) return E_OUTOFMEMORY;
    g->iface.lpVtbl=&group_vt;
    g->refs=1;
    g->owner=i;
    IUnknown_AddRef((IUnknown *)i);
    g->count=count;
    g->mode=mode;
    for (UINT j=0;j<count;j++) {g->children[j]=items[j];IUnknown_AddRef((IUnknown *)items[j]);}
    *out=&g->iface;
    return S_OK;
}

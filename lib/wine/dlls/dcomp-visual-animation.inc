/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ConnectAnimation captures the target and property name. Starting it later
 * shares the binding used by ICompositionObject::StartAnimation. */
struct visual_animator {
    vtbl methods;
    LONG refs;
    visual_private *target;
    void *key;
    IUnknown *animation;
};
static ULONG WINAPI animator_add(struct visual_animator *a)
{ return InterlockedIncrement(&a->refs); }
static ULONG WINAPI animator_drop(struct visual_animator *a)
{
    LONG refs=InterlockedDecrement(&a->refs);
    if (!refs) {
        private_release(a->target);
        IUnknown_Release(a->animation);
        free_visual_comment(a->key);
        dispose(a);
    }
    return refs;
}
static HRESULT WINAPI animator_query(struct visual_animator *a,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid)) return E_NOINTERFACE;
    *out=a;
    animator_add(a);
    return S_OK;
}
static HRESULT WINAPI animator_start(struct visual_animator *a)
{ return projected_start(a->target,a->key,a->animation); }
static HRESULT WINAPI animator_stop(struct visual_animator *a)
{ return projected_stop(a->target,a->key); }
static const void *const animator_methods[]={animator_query,animator_add,animator_drop,
    [3 ... 13]=not_implemented,animator_start,animator_stop};
static HRESULT visual_string(const WCHAR *name,void **key)
{
    HRESULT (WINAPI *create)(const WCHAR *,UINT,void **)=(void *)GetProcAddress(GetModuleHandleW(L"combase.dll"),"WindowsCreateString");
    if (!create) return E_NOTIMPL;
    UINT length=0;
    while (name[length]) length++;
    return create(name,length,key);
}
static HRESULT WINAPI connect_animation(visual_private *self,const WCHAR *name,IUnknown *animation,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!name || !*name || !animation) return E_INVALIDARG;
    struct visual_animator *a=allocate(sizeof(*a));
    if (!a) return E_OUTOFMEMORY;
    HRESULT hr=visual_string(name,&a->key);
    if (FAILED(hr)) { dispose(a); return hr; }
    a->methods=animator_methods;
    a->refs=1;
    a->target=self;
    a->animation=animation;
    private_addref(self);
    IUnknown_AddRef(animation);
    *out=a;
    return S_OK;
}
static HRESULT WINAPI enable_implicit(visual_private *self,BOOL enabled)
{
    self->owner->projection->suppress_implicit=!enabled;
    return S_OK;
}
static const void *const animation_partner_methods[]={private_query,private_addref,private_release,
    connect_animation,not_implemented,enable_implicit};
static HRESULT visual_implicit_change(visual_private *self,const WCHAR *name)
{
    static const IID map_id={0x4ba9aa1d,0x57ac,0x54de,{0xa8,7,0xb5,0x2e,0x68,0x9b,0xfc,4}};
    static const IID animation_id={0x464c4c2c,0x1caa,0x4061,{0x9b,0x40,0xe1,0x3f,0xde,0x15,3,0xca}};
    struct projected_visual *p=self->owner->projection;
    if (p->suppress_implicit || !p->implicit) return S_OK;
    IUnknown *map,*base,*animation;
    HRESULT hr=IUnknown_QueryInterface(p->implicit,&map_id,(void **)&map);
    if (FAILED(hr)) return hr;
    void *key=NULL;
    hr=visual_string(name,&key);
    if (SUCCEEDED(hr)) {
        HRESULT (WINAPI *lookup)(IUnknown *,void *,IUnknown **)=(void *)((vtbl)map->lpVtbl)[6];
        hr=lookup(map,key,&base);
        if (SUCCEEDED(hr)) {
            hr=IUnknown_QueryInterface(base,&animation_id,(void **)&animation);
            if (SUCCEEDED(hr)) {
                hr=projected_start(self,key,animation);
                IUnknown_Release(animation);
            }
            IUnknown_Release(base);
        } else if (hr==(HRESULT)0x8000000b) hr=S_OK; /* E_BOUNDS, no animation for this property */
        free_visual_comment(key);
    }
    IUnknown_Release(map);
    return hr;
}

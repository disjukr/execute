/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Desktop XAML's root binds a composition island and its input site to
 * one UIContext, which remains stable across calls and window resizes. */
static const WCHAR content_root_name[]=L"Windows.UI.UIContentRoot";
static const IID content_root_factory_id={0x8621b105,0x3f5a,0x5cda,{0xbd,0x79,0x6b,0x98,0x5c,0xff,0xf2,0xb4}};
static const IID content_root_id={0x1dfcbac6,0xb36b,0x5cb9,{0x9b,0xc5,0x2b,0x7a,0x0e,0xdd,0xc3,0x78}};
static const IID content_root_partner_id={0x603381cb,0x2327,0x5454,{0x91,0x9d,0xa6,0x1c,0x5d,0xc4,0xa7,0xd9}};
struct content_root {
    composition_value value;
    composition_member closable;
    IInspectable *island,*site,*context;
};
static void content_root_clear(composition_value *value)
{
    struct content_root *obj=(void *)value;
    if (!obj->context) return;
    IInspectable *context=obj->context;
    obj->context=NULL;
    IInspectable_Release(obj->site);
    IInspectable_Release(obj->island);
    IInspectable_Release(context);
}
static HRESULT WINAPI content_root_close(composition_member *part)
{
    content_root_clear(part->owner);
    return S_OK;
}
#define CONTENT_ROOT_GET(field) \
static HRESULT WINAPI content_root_##field(composition_member *part,IInspectable **out) \
{ \
    struct content_root *obj=(void *)part->owner; \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!obj->context) return RO_E_CLOSED; \
    IInspectable_AddRef(obj->field); \
    *out=obj->field; \
    return S_OK; \
}
CONTENT_ROOT_GET(context)
CONTENT_ROOT_GET(site)
CONTENT_ROOT_GET(island)
#undef CONTENT_ROOT_GET
static const void *const content_root_methods[]={COMPOSITION_VALUE_METHODS,content_root_context};
static HRESULT WINAPI ui_context_for_content(IInspectable *self,IInspectable *root,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!root) return E_INVALIDARG;
    /* IUIContentRoot already owns a context. Invoke the interface rather
     * than assuming that the caller passed our private layout. */
    typedef HRESULT (WINAPI *get_context)(IInspectable *,IInspectable **);
    return ((get_context *)root->lpVtbl)[6](root,out);
}
static const void *const content_root_partner_methods[]={COMPOSITION_VALUE_METHODS,content_root_site,
    content_root_island,value_no_activation};
static const void *const content_root_close_methods[]={COMPOSITION_VALUE_METHODS,content_root_close};
static HRESULT WINAPI content_root_create(composition_member *factory,IInspectable *island,IInspectable *site,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!island || !site) return E_INVALIDARG;
    struct content_root *root=composition_new(sizeof(*root),content_root_name,&content_root_id,
                                              content_root_methods,content_root_clear);
    if (!root) return E_OUTOFMEMORY;
    HRESULT hr=ui_context_for_window(&ui_context_statics,(IUnknown *)island,0,&root->context);
    if (FAILED(hr)) { value_drop(&root->value.primary); return hr; }
    IInspectable_AddRef(island);
    IInspectable_AddRef(site);
    root->island=island;
    root->site=site;
    root->value.secondary=(composition_member){content_root_partner_methods,&root->value,&content_root_partner_id};
    root->closable=(composition_member){content_root_close_methods,&root->value,&compositor_close_iid};
    root->value.extra=&root->closable;
    root->value.extra_count=1;
    *out=(IInspectable *)root;
    return S_OK;
}
static const void *const content_root_factory_methods[]={COMPOSITION_VALUE_METHODS,content_root_create};

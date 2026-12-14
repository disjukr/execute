/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The visual site belongs to the host HWND, the island to the XAML tree.
 * A connection retains the island and parents its visual in that order. */
static const IID visual_site_id={0x384042b0,0xaf7b,0x5f78,{0xb3,0x91,0xcc,0x5d,0x30,0xa3,0x5b,0x36}};
static const IID composition_site_id={0x53ceb831,0x5efc,0x5d85,{0xa4,0x0a,0xd2,0x03,0xa2,0x2d,0xcd,0xc5}};
static const IID island_statics_id={0x77fcc60e,0x69bd,0x4d67,{0x8f,0xab,0xe9,0x78,0x72,0x19,0xb1,0x84}};
static const WCHAR island_name[]=L"Windows.UI.Composition.CompositionIsland";

static HRESULT island_notify(struct composition_island *obj,UINT event)
{
    if (obj->closed) return RO_E_CLOSED;
    /* Subscribers may close the island or mutate their subscriptions. */
    INT64 end=obj->token,last=0;
    value_retain(&obj->value.primary);
    HRESULT hr=S_OK;
    while (!obj->closed) {
        struct batch_listener *found=NULL;
        for (struct batch_listener *p=obj->handlers[event];p;p=p->next)
            if (p->token>last && p->token<=end && (!found || p->token<found->token)) found=p;
        if (!found) break;
        last=found->token;
        IUnknown *handler=found->handler;
        IUnknown_AddRef(handler);
        HRESULT (WINAPI *invoke)(IUnknown *,composition_member *,IInspectable **)=(void *)((const void *const *)handler->lpVtbl)[3];
        hr=invoke(handler,&obj->value.secondary,NULL);
        IUnknown_Release(handler);
        if (FAILED(hr)) break;
    }
    value_drop(&obj->value.primary);
    return hr;
}
static HRESULT site_update_content(struct composition_island *site)
{
    struct composition_island *obj=site->content;
    if (!obj || obj->closed) return S_OK;
    if (obj->size.x==site->size.x && obj->size.y==site->size.y &&
        obj->site_visible==site->site_visible && obj->scale==site->scale) return S_OK;
    obj->size=site->size;
    obj->site_visible=site->site_visible;
    obj->scale=site->scale;
    return island_notify(obj,3);
}
static HRESULT WINAPI island_site_size(composition_member *part,composition_point size)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    if (!(size.x>=0 && size.y>=0 && size.x<=FLT_MAX && size.y<=FLT_MAX)) return E_INVALIDARG;
    obj->size=size;
    return site_update_content(obj);
}
static HRESULT WINAPI island_site_visible(composition_member *part,BOOLEAN visible)
{
    struct composition_island *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    obj->site_visible=!!visible;
    return site_update_content(obj);
}
static HRESULT WINAPI island_site_requested(composition_member *part,composition_point *out)
{
    struct composition_island *site=(void *)part->owner;
    if (!out) return E_POINTER;
    if (site->closed) return RO_E_CLOSED;
    *out=site->content ? site->content->requested : (composition_point){0};
    return S_OK;
}
static const void *const visual_site_methods[]={COMPOSITION_VALUE_METHODS,island_get_size,island_site_size,
    island_get_site_visible,island_site_visible,island_site_requested,island_content,island_add_changed,island_remove_changed};
static const void *const composition_site_methods[]={COMPOSITION_VALUE_METHODS,value_no_activation};
static HRESULT WINAPI new_island_site(compositor_part *part,IInspectable **out)
{
    HRESULT hr=new_tree_island(part,out);
    if (FAILED(hr)) return hr;
    struct composition_island *obj=(void *)*out;
    obj->value.name=L"Windows.UI.Composition.VisualIslandSite";
    obj->value.primary=(composition_member){visual_site_methods,&obj->value,&visual_site_id};
    obj->value.secondary=(composition_member){composition_site_methods,&obj->value,&composition_site_id};
    obj->value.extra=obj->interfaces+3; /* IClosable and ICompositionObject */
    obj->value.extra_count=2;
    obj->next=part->owner->sites;
    part->owner->sites=obj;
    return S_OK;
}
static HRESULT change_island(composition_member *site_part,composition_member *island_part,BOOL connect)
{
    if (!site_part || !island_part || site_part->methods!=composition_site_methods ||
        island_part->methods!=island_methods) return E_INVALIDARG;
    struct composition_island *site=(void *)site_part->owner,*obj=(void *)island_part->owner;
    if (site->closed || obj->closed) return RO_E_CLOSED;
    if (site->compositor!=obj->compositor) return E_INVALIDARG;
    if (connect && (site->content || obj->site)) return site->content==obj ? S_OK : E_INVALIDARG;
    if (!connect && site->content!=obj) return E_INVALIDARG;
    IInspectable *children,*visual;
    HRESULT hr=island_children(site_part,&children);
    if (FAILED(hr)) return hr;
    if (SUCCEEDED(hr=island_content(island_part,&visual))) {
        HRESULT (WINAPI *modify)(IInspectable *,IInspectable *)=(void *)((const void *const *)children->lpVtbl)[connect ? 9 : 11];
        hr=modify(children,visual);
        IInspectable_Release(visual);
    }
    IInspectable_Release(children);
    if (FAILED(hr)) return hr;
    if (connect) {
        value_retain(island_part);
        site->content=obj;
        obj->site=site;
        hr=island_notify(obj,2);
        if (SUCCEEDED(hr)) hr=site_update_content(site);
    } else {
        site->content=NULL;
        obj->site=NULL;
        obj->site_visible=FALSE;
        obj->size=(composition_point){0};
        hr=island_notify(obj,3);
        value_drop(island_part);
    }
    return hr;
}
static HRESULT WINAPI connect_island(composition_member *factory,composition_member *site,composition_member *island)
{ return change_island(site,island,TRUE); }
static HRESULT WINAPI disconnect_island(composition_member *factory,composition_member *site,composition_member *island)
{ return change_island(site,island,FALSE); }
static const void *const island_statics_methods[]={COMPOSITION_VALUE_METHODS,connect_island,disconnect_island,
                                                  island_unavailable,island_unavailable};

static const WCHAR island_environment_name[]=L"Windows.UI.Composition.CompositionIslandEnvironment";
static const IID environment_statics_id={0x132e54b7,0xbd29,0x5cf0,{0xb1,0x31,0xc1,0xde,0xa4,0x72,0x35,0xec}};
static const IID environment_id={0xc739aefe,0xf1fe,0x58c2,{0x84,0x2d,0xd9,0xfa,0x0b,0x39,0x42,0x05}};
static const IID environment_partner_id={0x17e461da,0x2b3a,0x5a16,{0xb9,0x30,0x43,0xfd,0x81,0xfa,0xc8,0x91}};
struct island_environment {
    composition_value value;
    IInspectable *context;
    FLOAT display,scale,orientation[3];
};
static void environment_destroy(composition_value *value)
{
    struct island_environment *obj=(void *)value;
    if (obj->context) IInspectable_Release(obj->context);
}
static HRESULT WINAPI environment_get_context(composition_member *part,IInspectable **out)
{
    struct island_environment *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if ((*out=obj->context)) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI environment_set_context(composition_member *part,IInspectable *value)
{
    struct island_environment *obj=(void *)part->owner;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=obj->context;
    obj->context=value;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI environment_orientation(composition_member *part,FLOAT *out)
{
    struct island_environment *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    for (UINT i=0;i<3;i++) out[i]=obj->orientation[i];
    return S_OK;
}
static HRESULT WINAPI environment_scale(composition_member *part,FLOAT *out)
{
    if (!out) return E_POINTER;
    *out=((struct island_environment *)part->owner)->scale;
    return S_OK;
}
static HRESULT WINAPI environment_display(composition_member *part,FLOAT *out)
{
    if (!out) return E_POINTER;
    *out=((struct island_environment *)part->owner)->display;
    return S_OK;
}
static HRESULT WINAPI environment_change(composition_member *part,const FLOAT *orientation,FLOAT scale,FLOAT display)
{
    struct island_environment *obj=(void *)part->owner;
    if (!orientation || !(scale>0 && display>0 && scale<=FLT_MAX && display<=FLT_MAX)) return E_INVALIDARG;
    for (UINT i=0;i<3;i++) obj->orientation[i]=orientation[i];
    obj->scale=scale;
    obj->display=display;
    return S_OK;
}
static const void *const environment_methods[]={COMPOSITION_VALUE_METHODS,environment_orientation,
    environment_scale,environment_display,environment_change};
static const void *const environment_partner_methods[]={COMPOSITION_VALUE_METHODS,environment_get_context,environment_set_context};
static HRESULT WINAPI create_environment(composition_member *factory,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct island_environment *obj=composition_new(sizeof(*obj),island_environment_name,&environment_id,environment_methods,environment_destroy);
    if (!obj) return E_OUTOFMEMORY;
    obj->scale=obj->display=1;
    obj->value.secondary=(composition_member){environment_partner_methods,&obj->value,&environment_partner_id};
    *out=(IInspectable *)obj;
    return S_OK;
}
static const void *const environment_statics_methods[]={COMPOSITION_VALUE_METHODS,create_environment};

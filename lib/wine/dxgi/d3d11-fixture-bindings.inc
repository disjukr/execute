/*
 * Private immediate-context shader state. Separate internal resource pins
 * mirror the native frontend/backend lifetime split in Wine's context.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
static struct fixture_shader_child *find_shader_locked(struct fixture_context *context,
        const void *candidate,enum shader_binding kind)
{
    for (struct fixture_shader_child *child=context->device->shader_children;child;child=child->next)
        if (candidate==&child->iface && child->kind==kind && child->refs)
            return child;
    return NULL;
}

static void shader_set_binding(ID3D11DeviceContext *iface,enum shader_binding kind,const void *candidate)
{
    struct fixture_context *context=d3d_context_impl(iface);
    struct fixture_shader_child *next=NULL,*old=NULL;
    BOOL destroy=FALSE;
    UINT admitted_token=0;

    // Do not dereference or retain an invalid/foreign candidate; no GPU work
    // or state mutation is necessary for rejecting a void SDK setter.
    if (candidate)
    {
        wined3d_mutex_lock();
        struct fixture_shader_child *admitted=find_shader_locked(context,candidate,kind);
        if (admitted) admitted_token=admitted->resource;
        wined3d_mutex_unlock();
        if (!admitted_token) return;
    }
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;

    wined3d_mutex_lock();
    if (candidate && (!(next=find_shader_locked(context,candidate,kind)) || next->resource!=admitted_token))
    {
        wined3d_mutex_unlock();
        return;
    }
    old=context->bound_shaders[kind];
    if (old!=next)
    {
        if (next) next->pins++;
        context->bound_shaders[kind]=next;
        if (old)
        {
            old->pins--;
            destroy=shader_can_retire_locked(old);
        }
    }
    wined3d_mutex_unlock();
    if (destroy) shader_destroy(old);
}

static struct fixture_shader_child *shader_get_binding(ID3D11DeviceContext *iface,enum shader_binding kind)
{
    wined3d_mutex_lock();
    struct fixture_shader_child *child=d3d_context_impl(iface)->bound_shaders[kind];
    if (child) shader_retain_locked(child);
    wined3d_mutex_unlock();
    return child;
}

static void WINAPI d3d_context_IASetInputLayout(ID3D11DeviceContext *iface,ID3D11InputLayout *layout)
{
    shader_set_binding(iface,BIND_LAYOUT,layout);
}
static void WINAPI d3d_context_IAGetInputLayout(ID3D11DeviceContext *iface,ID3D11InputLayout **out)
{
    if (!out) return;
    struct fixture_shader_child *child=shader_get_binding(iface,BIND_LAYOUT);
    *out=child ? &child->iface.layout : NULL;
}

#define STAGE_BINDINGS(stagename,iface_type,kind,member) \
static void WINAPI d3d_context_##stagename##SetShader(ID3D11DeviceContext *iface,iface_type *shader, \
        ID3D11ClassInstance *const *instances,UINT count) \
{ \
    if (!count) shader_set_binding(iface,kind,shader); \
} \
static void WINAPI d3d_context_##stagename##GetShader(ID3D11DeviceContext *iface,iface_type **out, \
        ID3D11ClassInstance **instances,UINT *count) \
{ \
    if (count) *count=0; \
    if (!out) return; \
    struct fixture_shader_child *child=shader_get_binding(iface,kind); \
    *out=child ? &child->iface.member : NULL; \
}

STAGE_BINDINGS(VS,ID3D11VertexShader,BIND_VS,vs)
STAGE_BINDINGS(PS,ID3D11PixelShader,BIND_PS,ps)
#undef STAGE_BINDINGS

static void clear_bound_shaders(struct fixture_context *context)
{
    struct fixture_shader_child *retire[BIND_COUNT];
    UINT count=0;
    wined3d_mutex_lock();
    for (UINT i=0;i<BIND_COUNT;i++)
    {
        struct fixture_shader_child *child=context->bound_shaders[i];
        if (!child) continue;
        context->bound_shaders[i]=NULL;
        child->pins--;
        if (shader_can_retire_locked(child)) retire[count++]=child;
    }
    wined3d_mutex_unlock();
    for (UINT i=0;i<count;i++) shader_destroy(retire[i]);
}

static void WINAPI d3d_context_ClearState(ID3D11DeviceContext *iface)
{
    clear_bound_shaders(d3d_context_impl(iface));
}

/* Diagnostics only: snapshot real native binding state and ask the same
 * renderer to validate its pipeline. Pins/temporary refs hold the tuple
 * through asynchronous browser validation. No D3D Draw is called. */
HRESULT WINAPI ExecuteDxgiValidateBoundShadersFixture(ID3D11DeviceContext *iface)
{
    if (!iface || iface->lpVtbl!=&d3d_context_vtbl) return E_INVALIDARG;
    struct fixture_context *context=d3d_context_impl(iface);
    struct fixture_shader_child *children[BIND_COUNT];
    UINT tokens[BIND_COUNT];
    _Static_assert(sizeof(tokens)==12,"shader binding fixture tokens");
    wined3d_mutex_lock();
    for (UINT i=0;i<BIND_COUNT;i++)
    {
        children[i]=context->bound_shaders[i];
        if (!children[i])
        {
            wined3d_mutex_unlock();
            return E_INVALIDARG;
        }
    }
    for (UINT i=0;i<BIND_COUNT;i++)
    {
        shader_retain_locked(children[i]);
        tokens[i]=children[i]->resource;
    }
    wined3d_mutex_unlock();
    const UINT status=gfx_call((struct gfx_request){.command=GFX_VALIDATE_BOUND_SHADERS,
        .bytes=sizeof(tokens),.address=(UINT64)(UINT_PTR)tokens});
    for (UINT i=0;i<BIND_COUNT;i++) shader_release(children[i]);
    return status==0xc000000d ? E_INVALIDARG : bridge_status(status);
}

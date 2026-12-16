/* SPDX-License-Identifier: LGPL-2.1-or-later
 * D3D9 fixed-function draws. Buffer and texture names are scoped to
 * the live swap chain. On Reset a managed resource gets a fresh name and
 * publishes its guest copy again, without holding a COM reference here. */
#define FIXED_STAGES 4
#define FIXED_LIGHTS 8
struct fixed_stage {
    DWORD texture,u,v,mag,min,mip,anisotropy;
    DWORD color_op,color1,color2,alpha_op,alpha1,alpha2,color0,alpha0;
    DWORD coord,transform,constant,result,reserved;
    D3DMATRIX matrix;
};
struct fixed_attribute { DWORD vertex,offset,stride; };
struct fixed_draw {
    DWORD vertex,index,fvf,stride,offset,kind,first,elements,min,count;
    DWORD depth,write,cull,lighting,normalize,vertex_color;
    DWORD diffuse_source,ambient_source,specular_source,emissive_source;
    DWORD specular,ambient,factor,alpha_func,alpha_ref,num_lights,reserved[6];
    D3DMATRIX matrix[3];
    D3DMATERIAL9 material;
    DWORD pad[3];
    D3DLIGHT9 lights[FIXED_LIGHTS];
    struct fixed_stage stages[FIXED_STAGES];
    struct fixed_attribute attributes[8];
};
_Static_assert(offsetof(struct fixed_draw,matrix)==32*4 &&
    offsetof(struct fixed_draw,lights)==100*4 && offsetof(struct fixed_draw,stages)==308*4 &&
    offsetof(struct fixed_draw,attributes)==452*4 && sizeof(struct fixed_draw)==476*4,"D3D9 fixed-function draw ABI");

static UINT fixed_stride(DWORD fvf)
{
    DWORD pos=fvf&D3DFVF_POSITION_MASK;
    UINT coord_count=(fvf&D3DFVF_TEXCOUNT_MASK)>>D3DFVF_TEXCOUNT_SHIFT,tex_size=0;
    if ((pos!=D3DFVF_XYZ && pos!=D3DFVF_XYZRHW) ||
        (pos==D3DFVF_XYZRHW && (fvf&D3DFVF_NORMAL)) ||
        (fvf&0xffff&~(D3DFVF_POSITION_MASK|D3DFVF_NORMAL|D3DFVF_PSIZE|D3DFVF_DIFFUSE|D3DFVF_SPECULAR|D3DFVF_TEXCOUNT_MASK)) ||
        coord_count>FIXED_STAGES || (fvf>>(16+2*coord_count))) return 0;
    for (UINT i=0;i<coord_count;++i)
        tex_size+=(((1+(fvf>>(16+2*i)))&3)+1)*4;
    return (pos==D3DFVF_XYZ ? 12 : 16)+(fvf&D3DFVF_NORMAL ? 12 : 0)+
        (fvf&D3DFVF_PSIZE ? 4 : 0)+(fvf&D3DFVF_DIFFUSE ? 4 : 0)+(fvf&D3DFVF_SPECULAR ? 4 : 0)+
        tex_size;
}
static HRESULT publish_fixed(struct fixture_device *dev,struct fixed_binding *binding,
        UINT kind,UINT size,DWORD dimensions,const void *bytes)
{
    if (!binding->name || binding->target!=dev->target) {
        if (dev->next_name==0x7fffffff) return D3DERR_OUTOFVIDEOMEMORY;
        binding->name=++dev->next_name;
        binding->target=dev->target;
        binding->dirty=TRUE;
    }
    if (!binding->dirty) return D3D_OK;
    HRESULT hr=legacy_status(legacy_send(dev->hwnd,(struct legacy_request){
        .command=LEGACY_FIXED_UPLOAD,.resource=dev->target,.width=binding->name,.height=kind,
        .color=dimensions,.bytes=size,.address=(UINT_PTR)bytes}));
    if (SUCCEEDED(hr)) binding->dirty=FALSE;
    return hr;
}
static HRESULT publish_fixed_buffer(struct fixture_device *dev,struct fixture_buffer *b)
{
    UINT kind=b->kind==VERTEX_BUFFER ? 1 : b->index_format==D3DFMT_INDEX16 ? 2 : 3;
    /* The first publication and a new device need the complete image.
     * Align partial updates outwards so the index mirror never sees half
     * an element. The staging buffer also holds the untouched bytes. */
    UINT mask=kind==2 ? 1 : 3;
    UINT start=b->dirty_start&~mask, end=(b->dirty_end+mask)&~mask;
    HRESULT hr;
    if (b->binding.dirty && b->binding.name && b->binding.target==dev->target &&
        end>start && end<=b->size && end-start<b->size) {
        hr=legacy_status(legacy_send(dev->hwnd,(struct legacy_request){
            .command=LEGACY_FIXED_UPDATE,.resource=dev->target,.width=b->binding.name,.height=kind,
            .color=start,.bytes=end-start,.address=(UINT_PTR)(b->staging+start)}));
        if (SUCCEEDED(hr)) b->binding.dirty=FALSE;
    } else hr=publish_fixed(dev,&b->binding,kind,b->size,0,b->staging);
    if (SUCCEEDED(hr)) b->dirty_end=0;
    return hr;
}
static HRESULT publish_texture(struct fixture_texture *t)
{
    struct fixture_device *dev=t->device;
    struct texture_level *level=t->mip+t->lod;
    const D3DSURFACE_DESC *d=&level->surface.desc;
    UINT end=texture_block_bytes(d->Format) ? t->levels : t->lod+1;
    UINT size=0;
    t->binding.dirty|=t->uploaded!=t->lod;
    for (UINT n=t->lod;n<end;n++) {
        if (t->mip[n].locked) return D3DERR_INVALIDCALL;
        size+=t->mip[n].size;
        t->binding.dirty|=t->mip[n].dirty;
    }
    if (d->Pool==D3DPOOL_MANAGED) t->used=++dev->texture_use;
    if (!t->binding.dirty && t->binding.name && t->binding.target==dev->target) return D3D_OK;
    if (!allocate_level(level)) return D3DERR_OUTOFVIDEOMEMORY;
    UINT resident=0;
    if (d->Pool==D3DPOOL_MANAGED) {
        resident=t->allocation;
        for (UINT n=0;n<t->lod;n++) resident-=t->mip[n].size;
        if (!make_texture_room(dev,t,resident)) return D3DERR_OUTOFVIDEOMEMORY;
    }
    HRESULT hr=publish_fixed(dev,&t->binding,d->Format,size,
            d->Width|(d->Height<<16),level->pixels);
    if (FAILED(hr)) return hr;
    if (resident) commit_residency(t,resident);
    for (UINT n=t->lod;n<end;n++) t->mip[n].dirty=FALSE;
    t->uploaded=t->lod;
    return D3D_OK;
}

static void WINAPI texture_PreLoad(IDirect3DTexture9 *iface)
{
    struct fixture_texture *t=texture_impl(iface);
    if (t->mip[0].surface.desc.Pool==D3DPOOL_MANAGED) publish_texture(t);
}
static HRESULT fixed_stages(struct fixture_device *dev,struct fixed_draw *draw)
{
    for (UINT i=0;i<FIXED_STAGES;++i) {
        struct fixture_texture *t=dev->textures[i];
        const uint32_t *s=dev->state.stage[i],*p=dev->state.sampler[i];
        struct fixed_stage *stage=draw->stages+i;
        if (s[D3DTSS_COLOROP]==D3DTOP_DISABLE) break;
        if (t && t==dev->render_texture) return D3DERR_INVALIDCALL;
        if (t && (t->mip[0].surface.desc.Usage&D3DUSAGE_RENDERTARGET) &&
            t->binding.name && t->binding.target==dev->target) stage->texture=t->binding.name;
        else if (t) {
            HRESULT hr=publish_texture(t);
            if (FAILED(hr)) return hr;
            stage->texture=t->binding.name;
        }
        stage->u=p[D3DSAMP_ADDRESSU]; stage->v=p[D3DSAMP_ADDRESSV];
        stage->mag=p[D3DSAMP_MAGFILTER]; stage->min=p[D3DSAMP_MINFILTER];
        stage->mip=p[D3DSAMP_MIPFILTER]; stage->anisotropy=p[D3DSAMP_MAXANISOTROPY];
        stage->color_op=s[D3DTSS_COLOROP]; stage->color1=s[D3DTSS_COLORARG1];
        stage->color2=s[D3DTSS_COLORARG2]; stage->color0=s[D3DTSS_COLORARG0];
        stage->alpha_op=s[D3DTSS_ALPHAOP]; stage->alpha1=s[D3DTSS_ALPHAARG1];
        stage->alpha2=s[D3DTSS_ALPHAARG2]; stage->alpha0=s[D3DTSS_ALPHAARG0];
        stage->coord=s[D3DTSS_TEXCOORDINDEX]; stage->transform=s[D3DTSS_TEXTURETRANSFORMFLAGS];
        stage->constant=s[D3DTSS_CONSTANT]; stage->result=s[D3DTSS_RESULTARG];
        stage->matrix=dev->state.texture_matrix[i];
    }
    return D3D_OK;
}

static UINT primitive_elements(D3DPRIMITIVETYPE kind,UINT primitives)
{
    if (!primitives || primitives>1048576) return 0;
    UINT elements;
    switch (kind) {
    case D3DPT_TRIANGLELIST: elements=primitives*3; break;
    case D3DPT_TRIANGLESTRIP: case D3DPT_TRIANGLEFAN: elements=primitives+2; break;
    case D3DPT_LINELIST: elements=primitives*2; break;
    case D3DPT_LINESTRIP: elements=primitives+1; break;
    case D3DPT_POINTLIST: elements=primitives; break;
    default: return 0;
    }
    return elements;
}
static HRESULT draw_attributes(struct fixture_device *dev,struct fixed_draw *draw,
        const struct vertex_stream *streams,UINT limit,INT base,UINT min,UINT count)
{
    const struct fixture_declaration *decl=dev->declaration;
    for (UINT slot=0;slot<ARRAYSIZE(decl->attributes);++slot) {
        if (!decl->attributes[slot]) continue;
        const D3DVERTEXELEMENT9 *e=decl->elements+decl->attributes[slot]-1;
        if (e->Stream>=limit) return D3DERR_INVALIDCALL;
        const struct vertex_stream *s=&streams[e->Stream];
        struct fixture_buffer *vb=s->buffer;
        UINT size=d3d_dtype_lookup[e->Type].component_count*d3d_dtype_lookup[e->Type].component_size;
        INT64 offset=(INT64)s->offset+e->Offset+(INT64)base*s->stride;
        if (!vb || vb->locked || !vb->staging || s->stride<size || (s->stride&3) ||
            offset<0 || offset+((INT64)min+count-1)*s->stride+size>vb->size)
            return D3DERR_INVALIDCALL;
        HRESULT hr=publish_fixed_buffer(dev,vb);
        if (FAILED(hr)) return hr;
        draw->attributes[slot]=(struct fixed_attribute){vb->binding.name,offset,s->stride};
    }
    draw->vertex=draw->attributes[0].vertex;
    return D3D_OK;
}
static HRESULT draw_stream(struct fixture_device *dev,D3DPRIMITIVETYPE kind,INT base,UINT min,
        UINT count,UINT start,UINT primitives,const struct vertex_stream *streams,UINT limit,struct fixture_buffer *ib)
{
    DWORD fvf=draw_layout(dev);
    UINT size=fixed_stride(fvf),elements=primitive_elements(kind,primitives);
    if (!dev->scene || (!dev->initialized && !dev->render_texture) ||
        (ib && (ib->locked || !ib->staging)) || !size || !elements) return D3DERR_INVALIDCALL;
    if (!ib) { min=start; count=elements; }
    else {
        UINT max=ib->size/(ib->index_format==D3DFMT_INDEX16 ? 2 : 4);
        if (start>max || elements>max-start) return D3DERR_INVALIDCALL;
    }
    if (!count) return D3DERR_INVALIDCALL;
    struct fixed_draw draw;
    UINT bytes=separate_streams(dev) ? sizeof(draw) : offsetof(struct fixed_draw,attributes);
    __stosb((BYTE *)&draw,0,bytes);
    HRESULT hr;
    if (separate_streams(dev)) {
        if (FAILED(hr=draw_attributes(dev,&draw,streams,limit,base,min,count))) return hr;
    } else {
        struct fixture_buffer *vb=streams->buffer;
        UINT stride=streams->stride;
        INT64 offset=streams->offset+(INT64)base*stride;
        if (!vb || vb->locked || !vb->staging || stride<size || (stride&3) ||
            offset<0 || offset+((INT64)min+count-1)*stride+size>vb->size) return D3DERR_INVALIDCALL;
        if (FAILED(hr=publish_fixed_buffer(dev,vb))) return hr;
        draw.vertex=vb->binding.name;
        draw.stride=stride;
        draw.offset=offset;
    }
    if (ib && FAILED(hr=publish_fixed_buffer(dev,ib))) return hr;
    draw.index=ib ? ib->binding.name : 0;
    draw.fvf=fvf;
    draw.kind=kind; draw.first=start; draw.elements=elements; draw.min=min; draw.count=count;
    const unsigned int *rs=dev->state.rs;
    draw.depth=dev->depth_bound && rs[D3DRS_ZENABLE] ? rs[D3DRS_ZFUNC] : 0;
    draw.write=rs[D3DRS_ZWRITEENABLE]; draw.cull=rs[D3DRS_CULLMODE];
    draw.lighting=rs[D3DRS_LIGHTING] && (fvf&D3DFVF_POSITION_MASK)==D3DFVF_XYZ;
    draw.normalize=rs[D3DRS_NORMALIZENORMALS]; draw.vertex_color=rs[D3DRS_COLORVERTEX];
    draw.diffuse_source=rs[D3DRS_DIFFUSEMATERIALSOURCE]; draw.ambient_source=rs[D3DRS_AMBIENTMATERIALSOURCE];
    draw.specular_source=rs[D3DRS_SPECULARMATERIALSOURCE]; draw.emissive_source=rs[D3DRS_EMISSIVEMATERIALSOURCE];
    draw.specular=rs[D3DRS_SPECULARENABLE]; draw.ambient=rs[D3DRS_AMBIENT];
    draw.factor=rs[D3DRS_TEXTUREFACTOR];
    draw.alpha_func=rs[D3DRS_ALPHATESTENABLE] ? rs[D3DRS_ALPHAFUNC] : 0;
    draw.alpha_ref=rs[D3DRS_ALPHAREF]&0xff;
    __movsb((BYTE *)draw.matrix,(const BYTE *)dev->xyz.matrix,sizeof(draw.matrix));
    draw.material=dev->state.material;
    if (draw.lighting) for (UINT i=0;i<ARRAYSIZE(dev->state.lights) && draw.num_lights<FIXED_LIGHTS;++i)
        if (dev->state.lights[i].enabled) draw.lights[draw.num_lights++]=dev->state.lights[i].value;
    if (FAILED(hr=fixed_stages(dev,&draw))) return hr;
    return legacy_status(legacy_send(dev->hwnd,(struct legacy_request){
        .command=LEGACY_FIXED_DRAW,.resource=dev->target,.bytes=bytes,.address=(UINT_PTR)&draw}));
}

static HRESULT draw_fixed(struct fixture_device *dev,D3DPRIMITIVETYPE kind,INT base,UINT min,
        UINT count,UINT start,UINT primitives,BOOL indexed)
{
    if (indexed && !dev->indices) return D3DERR_INVALIDCALL;
    return draw_stream(dev,kind,base,min,count,start,primitives,dev->streams,MAX_STREAMS,indexed ? dev->indices : NULL);
}

/* UP draws use transient stream data. Keep only reusable WebGL names and
 * never a pointer to caller memory past the synchronous upload. */
static HRESULT draw_user(struct fixture_device *dev,D3DPRIMITIVETYPE kind,UINT min,UINT count,
        UINT primitives,const void *indices,D3DFORMAT format,const void *vertices,UINT stride)
{
    UINT elements=primitive_elements(kind,primitives),size=fixed_stride(draw_layout(dev));
    if (separate_streams(dev) && size) {
        size=0;
        const struct fixture_declaration *decl=dev->declaration;
        for (UINT i=0;i+1<decl->count;++i) {
            const D3DVERTEXELEMENT9 *e=decl->elements+i;
            if (e->Stream) return D3DERR_INVALIDCALL;
            UINT end=e->Offset+d3d_dtype_lookup[e->Type].component_count*d3d_dtype_lookup[e->Type].component_size;
            if (size<end) size=end;
        }
    }
    if (!vertices || !elements || !size || stride<size || stride>256 || (stride&3)) return D3DERR_INVALIDCALL;
    UINT64 n=indices ? (UINT64)min+count : elements;
    if (!n || (n-1)*stride+size>67108864) return D3DERR_INVALIDCALL;
    struct fixture_buffer vb={0},ib={0};
    vb.binding=dev->user_vertex;
    vb.binding.dirty=TRUE;
    vb.size=(n-1)*stride+size;
    vb.staging=(BYTE *)vertices;
    vb.kind=VERTEX_BUFFER;
    vb.locked=0;
    UINT wide=format==D3DFMT_INDEX32;
    if (indices) {
        ib.binding=dev->user_index[wide];
        ib.binding.dirty=TRUE;
        ib.size=elements*(wide ? 4 : 2);
        ib.staging=(BYTE *)indices;
        ib.kind=INDEX_BUFFER;
        ib.index_format=format;
        ib.locked=0;
    }
    const struct vertex_stream src={&vb,0,stride};
    HRESULT hr=draw_stream(dev,kind,0,min,count,0,primitives,&src,1,indices ? &ib : NULL);
    dev->user_vertex=vb.binding;
    if (indices) dev->user_index[wide]=ib.binding;
    if (SUCCEEDED(hr)) {
        bind_buffer(&dev->streams[0].buffer,NULL);
        dev->streams[0].offset=dev->streams[0].stride=0;
        if (indices) bind_buffer(&dev->indices,NULL);
    }
    return hr;
}

static HRESULT WINAPI device_DrawIndexedPrimitiveUP(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,
        UINT min,UINT count,UINT primitives,const void *indices,D3DFORMAT format,const void *vertices,UINT stride)
{
    if (!D3D9_RUNTIME) return D3DERR_NOTAVAILABLE;
    if (!indices || !count || (format!=D3DFMT_INDEX16 && format!=D3DFMT_INDEX32)) return D3DERR_INVALIDCALL;
    return draw_user(device_impl(iface),kind,min,count,primitives,indices,format,vertices,stride);
}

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
};
_Static_assert(offsetof(struct fixed_draw,matrix)==32*4 &&
    offsetof(struct fixed_draw,lights)==100*4 && offsetof(struct fixed_draw,stages)==308*4 &&
    sizeof(struct fixed_draw)==452*4,"D3D9 fixed-function draw ABI");

static UINT fixed_stride(DWORD fvf)
{
    DWORD pos=fvf&D3DFVF_POSITION_MASK;
    UINT coord_count=(fvf&D3DFVF_TEXCOUNT_MASK)>>D3DFVF_TEXCOUNT_SHIFT,tex_size=0;
    if ((pos!=D3DFVF_XYZ && pos!=D3DFVF_XYZRHW) ||
        (pos==D3DFVF_XYZRHW && (fvf&D3DFVF_NORMAL)) ||
        (fvf&0xffff&~(D3DFVF_POSITION_MASK|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_SPECULAR|D3DFVF_TEXCOUNT_MASK)) ||
        coord_count>FIXED_STAGES || (fvf>>(16+2*coord_count))) return 0;
    for (UINT i=0;i<coord_count;++i)
        tex_size+=(((1+(fvf>>(16+2*i)))&3)+1)*4;
    return (pos==D3DFVF_XYZ ? 12 : 16)+(fvf&D3DFVF_NORMAL ? 12 : 0)+
        (fvf&D3DFVF_DIFFUSE ? 4 : 0)+(fvf&D3DFVF_SPECULAR ? 4 : 0)+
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
    return publish_fixed(dev,&b->binding,kind,b->size,0,b->staging);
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
            struct texture_level *level=t->mip+t->lod;
            const D3DSURFACE_DESC *d=&level->surface.desc;
            if (level->locked) return D3DERR_INVALIDCALL;
            if (!allocate_level(level)) return D3DERR_OUTOFVIDEOMEMORY;
            t->binding.dirty|=level->dirty || t->uploaded!=t->lod;
            HRESULT hr=publish_fixed(dev,&t->binding,d->Format,level->pitch*d->Height,
                    d->Width|(d->Height<<16),level->pixels);
            if (FAILED(hr)) return hr;
            level->dirty=FALSE;
            t->uploaded=t->lod;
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

static HRESULT draw_fixed(struct fixture_device *dev,D3DPRIMITIVETYPE kind,INT base,UINT min,
        UINT count,UINT start,UINT primitives,BOOL indexed)
{
    struct fixture_buffer *vb=dev->stream,*ib=indexed ? dev->indices : NULL;
    DWORD fvf=draw_layout(dev);
    UINT stride=dev->stream_stride,size=fixed_stride(fvf);
    if (!dev->scene || (!dev->initialized && !dev->render_texture) || !vb || vb->locked || !vb->staging ||
        (indexed && (!ib || ib->locked || !ib->staging)) || !size || stride<size || (stride&3) ||
        !primitives || primitives>1048576) return D3DERR_INVALIDCALL;
    UINT elements;
    switch (kind) {
    case D3DPT_TRIANGLELIST: elements=primitives*3; break;
    case D3DPT_TRIANGLESTRIP: case D3DPT_TRIANGLEFAN: elements=primitives+2; break;
    case D3DPT_LINELIST: elements=primitives*2; break;
    case D3DPT_LINESTRIP: elements=primitives+1; break;
    case D3DPT_POINTLIST: elements=primitives; break;
    default: return D3DERR_INVALIDCALL;
    }
    if (!indexed) { min=start; count=elements; }
    else {
        UINT limit=ib->size/(ib->index_format==D3DFMT_INDEX16 ? 2 : 4);
        if (start>limit || elements>limit-start) return D3DERR_INVALIDCALL;
    }
    INT64 offset=dev->stream_offset+(INT64)base*stride;
    if (!count || offset<0 || offset+((INT64)min+count-1)*stride+size>vb->size)
        return D3DERR_INVALIDCALL;
    HRESULT hr=publish_fixed_buffer(dev,vb);
    if (FAILED(hr)) return hr;
    if (ib && FAILED(hr=publish_fixed_buffer(dev,ib))) return hr;
    struct fixed_draw draw;
    __stosb((BYTE *)&draw,0,sizeof(draw));
    draw.vertex=vb->binding.name; draw.index=ib ? ib->binding.name : 0;
    draw.fvf=fvf; draw.stride=stride; draw.offset=offset;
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
        .command=LEGACY_FIXED_DRAW,.resource=dev->target,.bytes=sizeof(draw),.address=(UINT_PTR)&draw}));
}

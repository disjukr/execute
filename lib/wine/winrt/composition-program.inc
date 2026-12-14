/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Compile the public IGraphicsEffectD2D1Interop graph into one pass in
 * the packed format consumed by decodeCompositionEffect. */
struct effect_writer {
    struct composition_program *out;
    composition_brush *brush;
    UINT count,visited;
};
typedef HRESULT (WINAPI *effect_read)(IUnknown *,void *);
typedef HRESULT (WINAPI *effect_item)(IUnknown *,UINT,IInspectable **);
static void program_word(struct effect_writer *w,UINT word)
{
    __builtin_memcpy(w->out->data+w->out->length,&word,4);
    w->out->length+=4;
}
static BOOL program_property(IUnknown *fx,UINT index,UINT type,void *out)
{
    IInspectable *property=NULL;
    const void *const *methods=(void *)fx->lpVtbl;
    HRESULT hr=((effect_item)methods[6])(fx,index,&property);
    if (FAILED(hr) || !property) return FALSE;
    methods=(void *)property->lpVtbl;
    UINT actual;
    hr=((effect_read)methods[6])((IUnknown *)property,&actual);
    if (SUCCEEDED(hr) && actual!=type) hr=E_INVALIDARG;
    if (SUCCEEDED(hr) && type==0x408) {
        UINT count=0;
        FLOAT *values=NULL;
        HRESULT (WINAPI *get)(IInspectable *,UINT *,FLOAT **)=(void *)methods[33];
        hr=get(property,&count,&values);
        if (SUCCEEDED(hr) && values && count==4) __builtin_memcpy(out,values,16);
        else hr=E_INVALIDARG;
        CoTaskMemFree(values);
    } else if (SUCCEEDED(hr)) {
        UINT value;
        hr=((effect_read)methods[type==5?12:15])((IUnknown *)property,&value);
        if (SUCCEEDED(hr)) __builtin_memcpy(out,&value,4);
    }
    IInspectable_Release(property);
    return SUCCEEDED(hr);
}
static void program_flood_color(struct effect_writer *w,IUnknown *fx,BYTE *out)
{
    static const IID graphics_id={0xcb51c0ce,0x8fe6,0x4636,{0xb2,0x02,0x86,0x1f,0xaa,7,0xd8,0xf3}};
    if (!w->brush->properties) return;
    IInspectable *effect;
    if (FAILED(IUnknown_QueryInterface(fx,&graphics_id,(void **)&effect))) return;
    HSTRING name=NULL;
    HRESULT (WINAPI *get)(IInspectable *,HSTRING *)=(void *)((const void *const *)effect->lpVtbl)[6];
    HRESULT hr=get(effect,&name);
    IInspectable_Release(effect);
    if (FAILED(hr) || !name) return;
    struct composition_properties *properties=(void *)w->brush->properties;
    for (struct composition_entry *e=properties->head;e;e=e->next) {
        if (e->type!=1) continue;
        const WCHAR *ptr=WindowsGetStringRawBuffer(e->name,NULL);
        if (!paint_token(&ptr,WindowsGetStringRawBuffer(name,NULL)) || !paint_token(&ptr,L".Color") || *ptr) continue;
        float color[4];
        for (UINT i=0;i<4;i++) color[i]=((e->data.color>>(((i+1)%4)*8))&255)/255.0f;
        __builtin_memcpy(out,color,16);
        break;
    }
    WindowsDeleteString(name);
}
struct effect_ref { UINT kind,index; };
/* XAML LoadedImageSurface provides its drawing surface once loading
 * completes. Keep a reference while the layer records are being packed. */
static IUnknown *effect_surface(composition_brush *input)
{
    static const IID provider={0xe01622c8,0x2332,0x55c7,{0x88,0x68,0xa7,0x31,0x2c,0x5c,0x22,0x9d}};
    IInspectable *surface=input->source;
    if (!input->surface || !surface) return NULL;
    if (surface->lpVtbl!=&winrt_surface_methods) {
        if (!input->real_surface) {
            IInspectable *source;
            if (FAILED(IInspectable_QueryInterface(surface,&provider,(void **)&source))) return NULL;
            HRESULT (WINAPI *get)(IInspectable *,IInspectable **)=(void *)((const void *const *)source->lpVtbl)[6];
            HRESULT hr=get(source,&input->real_surface);
            IInspectable_Release(source);
            if (FAILED(hr)) return NULL;
        }
        surface=input->real_surface;
        if (!surface || surface->lpVtbl!=&winrt_surface_methods) return NULL;
    }
    return ((struct winrt_surface *)surface)->native;
}
static BOOL program_node(struct effect_writer *,IInspectable *,struct effect_ref *);
static BOOL program_operation(struct effect_writer *w,IUnknown *fx,struct effect_ref *ref)
{
    const void *const *methods=(void *)fx->lpVtbl;
    GUID id;
    UINT n;
    if (FAILED(((effect_read)methods[3])(fx,&id)) ||
        FAILED(((effect_read)methods[8])(fx,&n)) || n>8) return FALSE;
    struct effect_ref children[8];
    for (UINT i=0;i<n;i++) {
        IInspectable *child=NULL;
        if (FAILED(((effect_item)methods[7])(fx,i,&child)) || !child) return FALSE;
        BOOL ok=program_node(w,child,children+i);
        IInspectable_Release(child);
        if (!ok) return FALSE;
    }
    if (w->count>=32 || w->out->length+108>sizeof(w->out->data)) return FALSE;
    *ref=(struct effect_ref){1,w->count++};
    __builtin_memcpy(w->out->data+w->out->length,&id,16);
    w->out->length+=16;
    program_word(w,0);
    program_word(w,n);
    for (UINT i=0;i<n;i++) {
        program_word(w,children[i].kind);
        program_word(w,children[i].index);
    }
    w->out->length+=2;
    UINT *offset=&w->out->length;
    BYTE *data=w->out->data;
    switch (id.Data1) {
    case 0x61c23c20: /* flood */
        if (!program_property(fx,0,0x408,data+*offset)) return FALSE;
        program_flood_color(w,fx,data+*offset);
        *offset+=16;
        return TRUE;
    case 0x1feb6d69: /* Gaussian blur */
        program_word(w,0);
        if (!program_property(fx,0,8,data+*offset) || !program_property(fx,1,5,data+*offset+4) ||
            !program_property(fx,2,5,data+*offset+8)) return FALSE;
        *offset+=12;
        return TRUE;
    case 0x2a2d49c0: /* border */
        *offset+=2;
        if (!program_property(fx,0,5,data+*offset) || !program_property(fx,1,5,data+*offset+4)) return FALSE;
        *offset+=8;
        return TRUE;
    case 0x811d79a4: /* opacity */
        if (!program_property(fx,0,8,data+*offset)) return FALSE;
        *offset+=8;
        return TRUE;
    case 0x48fc9f51: /* composite */
    case 0x81c5b77b: /* blend */
        if (!program_property(fx,0,5,data+*offset)) return FALSE;
        *offset+=4;
        return TRUE;
    default: return FALSE;
    }
}
static BOOL program_node(struct effect_writer *w,IInspectable *item,struct effect_ref *ref)
{
    static const IID id={0x2fc57384,0xa068,0x44d7,{0xa3,0x31,0x30,0x98,0x2f,0xcf,0x71,0x77}};
    if (++w->visited>40) return FALSE;
    composition_member *m=(void *)item;
    if (m->methods==source_methods || m->methods==parameter_methods) {
        struct source_parameter *param=(void *)m->owner;
        struct brush_input *entry=*brush_input_slot(w->brush,param->name);
        composition_brush *input=entry ? paint_brush(entry->brush) : NULL;
        if (!input || w->out->inputs>=8) return FALSE;
        *ref=(struct effect_ref){2,w->out->inputs++};
        if (input->special==&backdrop_id) return TRUE;
        w->out->surfaces[ref->index]=effect_surface(input);
        return w->out->surfaces[ref->index]!=NULL;
    }
    IUnknown *fx;
    if (FAILED(IInspectable_QueryInterface(item,&id,(void **)&fx))) return FALSE;
    BOOL ok=program_operation(w,fx,ref);
    IUnknown_Release(fx);
    return ok;
}
static BOOL WINAPI compile_effect(IUnknown *input,struct composition_program *out)
{
    composition_brush *brush=paint_brush((IInspectable *)input);
    if (!brush || brush->special!=&effect_brush_id) return FALSE;
    struct composition_effect *obj=(void *)((composition_member *)brush->source)->owner;
    struct effect_writer w={out,brush};
    struct effect_ref root;
    /* Reserve space for the input directory and pass, then compact it. */
    out->length=192;
    if (!program_node(&w,obj->graph,&root) || !out->inputs || root.kind!=1) return FALSE;
    program_word(&w,0);
    UINT end=out->length;
    out->length=0;
    program_word(&w,out->inputs);
    out->length+=out->inputs*5;
    program_word(&w,1);
    program_word(&w,w.count);
    for (UINT i=0;i<w.count;i++) program_word(&w,i);
    program_word(&w,0);
    out->length++;
    program_word(&w,w.count);
    for (UINT i=192;i<end;i++) out->data[out->length++]=out->data[i];
    return TRUE;
}

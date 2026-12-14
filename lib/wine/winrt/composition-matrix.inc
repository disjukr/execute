/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Project planar components of a Matrix4x4 composition expression. Bindings
 * can reference other property sets. Bound recursion also rejects cycles. */
static BOOL matrix_value(struct composition_properties *,const WCHAR *,composition_matrix44 *,UINT);
static BOOL expression_name(const WCHAR **ptr,WCHAR *word)
{
    UINT i=0;
    while (**ptr==' ') ++*ptr;
    while ((**ptr>='A' && **ptr<='Z') || (**ptr>='a' && **ptr<='z') ||
           (**ptr>='0' && **ptr<='9') || **ptr=='_') {
        if (i==63) return FALSE;
        word[i++]=*(*ptr)++;
    }
    word[i]=0;
    return i!=0;
}
static BOOL expression_key(const WCHAR *name,HSTRING key)
{
    const WCHAR *p=WindowsGetStringRawBuffer(key,NULL);
    return paint_token(&p,name) && !*p;
}
static const composition_matrix44 unit_matrix={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
static BOOL matrix_term(struct retained_animation *animation,const WCHAR **ptr,composition_matrix44 *out,UINT depth)
{
    if (paint_token(ptr,L"Matrix4x4.CreateFromTranslation(")) {
        BOOL negative=paint_token(ptr,L"-");
        struct composition_entry *e=paint_member(&animation->parameters,ptr);
        if (!e || !e->reference || !paint_token(ptr,L"Offset)")) return FALSE;
        static const IID visual_id={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
        IUnknown *visual;
        if (FAILED(IInspectable_QueryInterface(e->reference,&visual_id,(void **)&visual))) return FALSE;
        composition_vector3 offset;
        HRESULT (WINAPI *get)(IUnknown *,composition_vector3 *)=(void *)((const void *const *)visual->lpVtbl)[20];
        HRESULT hr=get(visual,&offset);
        IUnknown_Release(visual);
        if (FAILED(hr)) return FALSE;
        *out=unit_matrix;
        out->v[12]=negative ? -offset.x : offset.x;
        out->v[13]=negative ? -offset.y : offset.y;
        out->v[14]=negative ? -offset.z : offset.z;
        return TRUE;
    }
    WCHAR name[64];
    if (!expression_name(ptr,name)) return FALSE;
    for (struct composition_entry *e=animation->parameters.head;e;e=e->next) {
        if (!expression_key(name,e->name)) continue;
        if (e->type==3) { *out=e->data.matrix44; return TRUE; }
        if (!e->reference || !paint_token(ptr,L".") || !expression_name(ptr,name)) return FALSE;
        composition_member *ref=(void *)e->reference;
        if (ref->methods!=property_object_methods && ref->methods!=property_set_methods) return FALSE;
        return matrix_value((void *)ref->owner,name,out,depth+1);
    }
    return FALSE;
}
static BOOL matrix_value(struct composition_properties *properties,const WCHAR *name,composition_matrix44 *out,UINT depth)
{
    if (depth>=8) return FALSE;
    for (struct animation_binding *b=properties->bindings;b;b=b->next) {
        if (!expression_key(name,b->key)) continue;
        struct retained_animation *animation=b->controller->animation;
        if (!animation->expression) break;
        const WCHAR *ptr=WindowsGetStringRawBuffer(animation->expression,NULL);
        composition_matrix44 product=unit_matrix;
        do {
            composition_matrix44 term,next={{0}};
            if (!matrix_term(animation,&ptr,&term,depth)) return FALSE;
            for (UINT i=0;i<4;i++) for (UINT j=0;j<4;j++) for (UINT k=0;k<4;k++)
                next.v[4*i+j]+=product.v[4*i+k]*term.v[4*k+j];
            product=next;
        } while (paint_token(&ptr,L"*"));
        if (*ptr) return FALSE;
        *out=product;
        return TRUE;
    }
    for (struct composition_entry *e=properties->head;e;e=e->next)
        if (e->type==3 && expression_key(name,e->name)) { *out=e->data.matrix44; return TRUE; }
    return FALSE;
}
static BOOL WINAPI resolve_transform(IUnknown *properties,float *out)
{
    composition_matrix44 m;
    if (!matrix_value((void *)properties,L"TransformMatrix",&m,0)) return FALSE;
    out[0]=m.v[0]; out[1]=m.v[1]; out[2]=m.v[4]; out[3]=m.v[5]; out[4]=m.v[12]; out[5]=m.v[13];
    return TRUE;
}

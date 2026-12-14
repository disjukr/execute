/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Translate the installed compositor's sprite tree into the same records
 * used by the Wine frontend. The browser only sees a private snapshot. */
struct scene_record { uint32_t id; float x,y; uint32_t kind; };
struct composition_scene {
    struct scene_record *records;
    unsigned used,capacity,visited;
};

static struct scene_record *scene_reserve(struct composition_scene *s,unsigned n)
{
    if (n>DCOMP_MAX_RECORDS+DCOMP_MAX_PIXEL_SLOTS-s->used) return NULL;
    if (s->used+n>s->capacity) {
        unsigned capacity=s->capacity ? s->capacity : PAGE/16;
        while (capacity<s->used+n) capacity*=2;
        if (capacity>DCOMP_MAX_RECORDS+DCOMP_MAX_PIXEL_SLOTS)
            capacity=DCOMP_MAX_RECORDS+DCOMP_MAX_PIXEL_SLOTS;
        struct scene_record *records=vm_frames(capacity*16);
        if (!records) return NULL;
        if (s->records) {
            __builtin_memcpy(records,s->records,s->used*16);
            vm_release_frames(s->records,s->capacity*16);
        }
        s->capacity=capacity;
        s->records=records;
    }
    unsigned start=s->used;
    s->used+=n;
    return s->records+start;
}

static const uint32_t *scene_property(const struct composition_resource *r,unsigned op,
                                      unsigned key,unsigned bytes)
{
    if (!r) return NULL;
    const uint32_t *p=r->properties;
    for (unsigned i=0;i<r->property_words;i+=p[i])
        if (p[i+1]==op && p[i+2]==key && p[i]*4>=bytes+(op==15 ? 16 : 12) &&
            (op!=15 || p[i+3]>=bytes)) return p+i+(op==15 ? 4 : 3);
    return NULL;
}

static struct composition_resource *scene_ref(struct composition_resources *state,
                                               struct composition_resource *r,unsigned key)
{
    const uint32_t *id=scene_property(r,0x10,key,4);
    return id ? composition_find(state,*id) : NULL;
}

static float scene_float(struct composition_resource *r,unsigned key,float fallback)
{
    const uint32_t *v=scene_property(r,12,key,4);
    if (v) __builtin_memcpy(&fallback,v,4);
    return fallback;
}

/* Nine-grid masks keep the four corners intact when a control stretches. */
static unsigned scene_axis(unsigned i,unsigned extent,unsigned src,unsigned start,unsigned end)
{
    if (i<start) return i;
    if (i>=extent-end) return src-(extent-i);
    return start+(i-start)*(src-start-end)/(extent-start-end);
}

/* All surface reads, including effect inputs, use the same published WARP
 * allocation. Never forward mapped addresses or the unused part of an atlas. */
struct scene_texture { uintptr_t source; unsigned stride,format,w,h; };

static int scene_texture_view(struct composition_resources *state,struct composition_resource *image,
                              struct scene_texture *view)
{
    if (!image || image->type!=0xa7) return 0;
    struct composition_resource *surface=scene_ref(state,image,0);
    const uint32_t *rect=scene_property(image,15,1,16);
    if (!surface || !surface->binding || !rect) return 0;
    if (surface->backing&0x80000000u) {
        struct browser_atlas *a=browser_atlas_for(surface->backing);
        if (!a || a->binding!=surface->binding || rect[0]>=rect[2] || rect[1]>=rect[3] ||
            rect[2]>a->width || rect[3]>a->height) return 0;
        unsigned pixel=a->format==65?1:4;
        *view=(struct scene_texture){a->address+(rect[1]*a->width+rect[0])*pixel,
            a->width*pixel,a->format,rect[2]-rect[0],rect[3]-rect[1]};
        return 1;
    }
    struct warp_kmt_handle *b=find_warp_kmt_handle(surface->backing,WARP_BACKING);
    if (!b || b->presented_binding!=surface->binding) return 0;
    uint32_t desc[7];
    __builtin_memcpy(desc,b->allocation_data,sizeof(desc));
    unsigned format=desc[4],stride=desc[5],pixel=format==65 ? 1 : 4;
    if ((format!=65 && format!=87 && format!=28) || rect[0]>=rect[2] || rect[1]>=rect[3] ||
        rect[2]>stride/pixel || rect[3]>desc[2]) return 0;
    uintptr_t offset=(uintptr_t)rect[1]*stride+rect[0]*pixel;
    if (offset>UINTPTR_MAX-b->view_address) return 0;
    *view=(struct scene_texture){b->view_address+offset,stride,format,rect[2]-rect[0],rect[3]-rect[1]};
    return 1;
}

/* The effect descriptor lives in a shared section. Snapshot it, its dynamic
 * color bindings and its ordered source brushes while the mapping is pinned.
 * A failed snapshot leaves the original tinted raster as the fallback. */
static int scene_effect(struct composition_scene *s,struct composition_resources *state,
                        struct composition_resource *effect)
{
    struct composition_resource *factory=scene_ref(state,effect,0);
    if (!factory || factory->type!=0x1c) return 0;
    struct composition_resource *section=scene_ref(state,factory,0);
    const uint32_t *offset=scene_property(factory,11,1,12),*length=scene_property(factory,11,2,12);
    const uint32_t *inputs=scene_property(factory,11,3,12);
    if (!section || !offset || !length || !inputs || offset[2] || length[2] || !length[1] ||
        length[1]>65536 || !inputs[1] || inputs[1]>8) return 0;
    const void *bytes=composition_section_range(section->section,offset[1],length[1]);
    if (!bytes) return 0;
    unsigned start=s->used,slots=(length[1]+15)/16;
    struct scene_record *out=scene_reserve(s,slots+1);
    if (!out) return 0;
    out[0]=(struct scene_record){length[1],inputs[1],0,0};
    out[slots]=(struct scene_record){0};
    __builtin_memcpy(out+1,bytes,length[1]);
    struct composition_resource *props=scene_ref(state,effect,1);
    if (props) for (unsigned i=0;i<props->property_words;i+=props->properties[i]) {
        const uint32_t *p=props->properties+i;
        if (p[1]!=15 || p[0]<11 || p[3]<28 || p[6]!=70 || p[4]>=32) continue;
        if (s->records[start].y>=64) return 0;
        out=scene_reserve(s,2);
        if (!out) return 0;
        out[0]=(struct scene_record){p[4],0,0,0};
        __builtin_memcpy(out+1,p+7,16);
        s->records[start].y++;
    }
    for (unsigned i=0;i<inputs[1];i++) {
        struct composition_resource *input=scene_ref(state,effect,0x80000000u+i);
        if (!input) return 0;
        if (input->type==9) {
            out=scene_reserve(s,1);
            if (!out) return 0;
            *out=(struct scene_record){0,0,0,9};
            continue;
        }
        struct scene_texture src;
        if (!scene_texture_view(state,input,&src) || src.format==65 ||
            src.w>DCOMP_INLINE_RASTER_MAX_EDGE || src.h>DCOMP_INLINE_RASTER_MAX_EDGE ||
            !guest_can_access(src.source,(uintptr_t)(src.h-1)*src.stride+src.w*4,READ)) return 0;
        slots=(src.w*src.h+3)/4;
        out=scene_reserve(s,slots+1);
        if (!out) return 0;
        out[0]=(struct scene_record){src.w,src.h,0,src.format};
        out[slots]=(struct scene_record){0};
        uint8_t *dst=(uint8_t *)(out+1);
        for (unsigned row=0;row<src.h;row++,dst+=src.w*4) {
            guest_read(dst,src.source+(uintptr_t)row*src.stride,src.w*4);
            if (src.format==28) for (unsigned j=0;j<src.w*4;j+=4) {
                uint8_t t=dst[j]; dst[j]=dst[j+2]; dst[j+2]=t;
            }
        }
    }
    return 1;
}

static int scene_sprite(struct composition_scene *s,struct composition_resources *state,
                        struct composition_resource *r,float x,float y)
{
    struct composition_resource *brush=scene_ref(state,r,0x34);
    const uint32_t *size=scene_property(r,15,0x1d,8);
    if (!size || !brush) return 1;
    float dims[2],color[4]={1,1,1,1};
    __builtin_memcpy(dims,size,8);
    if (!(dims[0]>0 && dims[1]>0 && dims[0]<=DCOMP_INLINE_RASTER_MAX_EDGE &&
          dims[1]<=DCOMP_INLINE_RASTER_MAX_EDGE)) return 1;
    unsigned w=dims[0]+0.5f,h=dims[1]+0.5f;
    if (!w || !h) return 1;
    struct composition_resource *image=brush,*fill=brush,*effect=NULL;
    if (brush->type==0x69) {
        image=scene_ref(state,brush,1);
        fill=scene_ref(state,brush,0);
    }
    if (!fill) return 1;
    const uint32_t *rgba=scene_property(fill,15,0,16);
    if (fill->type==0x37) {
        effect=fill;
        const uint32_t *tint=scene_property(scene_ref(state,fill,1),15,1,28);
        struct composition_resource *backdrop=scene_ref(state,fill,0x80000000);
        if (!backdrop || backdrop->type!=9 || !tint || tint[2]!=70) return 1;
        __builtin_memcpy(color,tint+3,12);
        rgba=NULL;
    } else if (brush->type==0x69 && !rgba) return 1;
    if (rgba) __builtin_memcpy(color,rgba,16);
    color[3]*=scene_float(r,0x1a,1);
    for (unsigned i=0;i<4;i++) if (!(color[i]>=0 && color[i]<=1)) return 1;
    if (!color[3]) return 1;
    uintptr_t source=0;
    unsigned stride=0,format=0,sw=0,sh=0,insets[4]={0};
    struct composition_resource *grid=image && image->type==0x6f ? image : NULL;
    if (grid) image=scene_ref(state,grid,7);
    if (image && image->type==0xa7) {
        struct scene_texture src;
        if (!scene_texture_view(state,image,&src)) return 1;
        format=src.format; stride=src.stride; sw=src.w; sh=src.h;
        unsigned pixel=format==65 ? 1 : 4;
        if (grid) {
            static const unsigned keys[]={3,8,5,0}; /* left, top, right, bottom */
            if (format!=65 || sw>w || sh>h) return 1;
            for (unsigned i=0;i<4;i++) {
                float v=scene_float(grid,keys[i],0);
                if (!(v>=0 && v<=DCOMP_INLINE_RASTER_MAX_EDGE)) return 1;
                insets[i]=v+0.5f;
            }
            if (insets[0]+insets[2]>=sw || insets[1]+insets[3]>=sh) return 1;
        } else {
            if (w>sw) w=sw;
            if (h>sh) h=sh;
            sw=w; sh=h;
        }
        source=src.source;
        if (!guest_can_access(source,(sh-1)*stride+sw*pixel,READ)) return 1;
    } else if (brush->type==0x69 || (!effect && (brush->type!=0x16 || !rgba))) return 1;
    /* Keep coverage in its native atlas size. A solid brush is a single
     * opaque texel. Consumers apply tint, opacity and nine-grid scaling. */
    if (!effect && (format==65 || !source)) {
        if (!source) sw=sh=1;
        unsigned n=(sw*sh+15)/16;
        struct scene_record *records=scene_reserve(s,n+5);
        if (!records) return 0;
        records[0]=(struct scene_record){0,x,y,DCOMP_BEGIN_TRANSLATION};
        records[1]=(struct scene_record){w,h,0,DCOMP_SOURCE_COVERAGE};
        __builtin_memcpy(records+2,color,16);
        uint32_t meta[4]={sw,sh,insets[0]|(insets[1]<<16),insets[2]|(insets[3]<<16)};
        __builtin_memcpy(records+3,meta,16);
        records[3+n]=(struct scene_record){0};
        uint8_t *coverage=(uint8_t *)(records+4);
        if (!source) *coverage=255;
        else for (unsigned j=0;j<sh;j++)
            guest_read(coverage+j*sw,source+(uintptr_t)j*stride,sw);
        records[4+n]=(struct scene_record){0,0,0,DCOMP_END_TRANSFORM};
        return 1;
    }
    unsigned slots=(w*h+3)/4;
    struct scene_record *out=scene_reserve(s,slots+3);
    if (!out) return 0;
    out[0]=(struct scene_record){0,x,y,DCOMP_BEGIN_TRANSLATION};
    out[1]=(struct scene_record){w,h,0,DCOMP_SOURCE_RASTER};
    uint8_t *dst=(uint8_t *)(out+2);
    for (unsigned j=0;j<h;j++,dst+=w*4) {
        unsigned row=grid ? scene_axis(j,h,sh,insets[1],insets[3]) : j;
        if (source) guest_read(dst,source+row*stride,sw*(format==65 ? 1 : 4));
        if (format==87) continue;
        for (unsigned k=w;k--;) {
            uint8_t *p=dst+4*k;
            if (format==28) {
                uint8_t tmp=p[0]; p[0]=p[2]; p[2]=tmp;
            } else {
                unsigned col=grid ? scene_axis(k,w,sw,insets[0],insets[2]) : k;
                float alpha=color[3]*(source ? dst[col] : 255);
                for (unsigned c=0;c<3;c++) p[c]=color[2-c]*alpha+0.5f;
                p[3]=alpha+0.5f;
            }
        }
    }
    out[slots+2]=(struct scene_record){0,0,0,DCOMP_END_TRANSFORM};
    if (effect) {
        unsigned end=s->used-1;
        s->used=end;
        if (scene_effect(s,state,effect) && scene_reserve(s,1)) {
            s->records[end-slots-1].kind=DCOMP_SOURCE_EFFECT;
        } else s->used=end+1;
        s->records[s->used-1]=(struct scene_record){0,0,0,DCOMP_END_TRANSFORM};
    }
    return 1;
}

/* A manipulation channel exports its transform (0x68) to the visual
 * channel. XAML binds it through matrix expression properties (0x7a)
 * to the visual's matrix. Only follow the translation chain. */
static void scene_manipulation(struct composition_resources *state,
                               struct composition_resource *matrix,float *x,float *y)
{
    for (unsigned depth=0;depth<3;depth++) {
        struct composition_resource *input=NULL;
        for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
            struct composition_resource *expr=composition_find(state,i);
            if (!expr || expr->type!=0x3a || scene_ref(state,expr,2)!=matrix) continue;
            /* A replaced binding can remain in the batch beside its
             * successor until the previous input is released. */
            const uint32_t *disabled=scene_property(expr,11,6,8);
            if (disabled && disabled[1]) continue;
            const uint32_t *refs=scene_property(expr,0x11,0xd,8);
            if (!refs || !refs[0] || refs[0]>2 ||
                !scene_property(expr,0x11,0xd,(refs[0]+1)*4)) return;
            const uint32_t *code=scene_property(expr,15,0xe,20);
            if (!code || (refs[0]==2 ? code[0]!=0x1c : code[0]!=0 && code[0]!=5)) return;
            input=composition_find(state,refs[refs[0]]);
            break;
        }
        if (!input) return;
        if (input->type==0x7a) { matrix=input; continue; }
        if (input->type!=0x68 || !input->share_key) return;
        for (unsigned j=0;j<COMPOSITION_CHANNEL_LIMIT;j++) {
            struct composition_resources *other=composition_channels[j].resources;
            if (!other || other==state) continue;
            for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
                struct composition_resource *source=composition_find(other,i);
                if (!source || !source->shareable || source->type!=input->type ||
                    source->share_key!=input->share_key) continue;
                const uint32_t *translation=scene_property(source,15,1,12);
                if (translation) {
                    float pos[2];
                    __builtin_memcpy(pos,translation,8);
                    *x+=pos[0]; *y+=pos[1];
                }
                return;
            }
        }
        return;
    }
}

/* ShapeVisual holds a list of SpriteShape references. Static paths use a
 * shared section and a 3x2 affine transform. Copy path data into the scene,
 * never pass a section address through the browser transport. */
static int scene_path_color(struct composition_resources *state,struct composition_resource *brush,float color[4])
{
    if (!brush || brush->type!=0x16) return 0;
    const uint32_t *rgba=scene_property(brush,15,0,16);
    if (rgba) __builtin_memcpy(color,rgba,16);
    else {
        /* A ColorBrush may be bound to a Color property set (byte RGBA). */
        for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
            struct composition_resource *expr=composition_find(state,i);
            if (!expr || expr->type!=0x3a || scene_ref(state,expr,2)!=brush) continue;
            const uint32_t *refs=scene_property(expr,17,13,8);
            const uint32_t *disabled=scene_property(expr,11,6,8);
            if (!refs || refs[0]!=1 || (disabled && disabled[1])) continue;
            const uint32_t *value=scene_property(composition_find(state,refs[1]),15,1,28);
            if (!value || value[2]!=69) continue;
            __builtin_memcpy(color,value+3,16);
            for (unsigned j=0;j<4;j++) color[j]/=255;
            rgba=value;
            break;
        }
        if (!rgba) return 0;
    }
    for (unsigned j=0;j<4;j++) if (!(color[j]>=0 && color[j]<=1)) return 0;
    return color[3]>0;
}

static int scene_shapes(struct composition_scene *s,struct composition_resources *state,
                        struct composition_resource *visual,float x,float y,float sx,float sy)
{
    const uint32_t *size=scene_property(visual,15,29,8),*list=scene_property(visual,17,52,4);
    if (!size || !list || list[0]>512 || !scene_property(visual,17,52,(list[0]+1)*4)) return 1;
    float dims[2];
    __builtin_memcpy(dims,size,8);
    float width=dims[0]*sx,height=dims[1]*sy;
    if (!(width>0 && height>0 && width<=DCOMP_INLINE_RASTER_MAX_EDGE && height<=DCOMP_INLINE_RASTER_MAX_EDGE)) return 1;
    struct composition_resource *last_brush=NULL;
    float color[4];
    for (unsigned i=1;i<=list[0];i++) {
        struct composition_resource *shape=composition_find(state,list[i]);
        if (!shape || shape->type!=0xa3) continue;
        struct composition_resource *path=scene_ref(state,shape,3);
        if (!path || path->type!=0x71) continue;
        struct composition_resource *section=scene_ref(state,path,5);
        const uint32_t *offset=scene_property(path,11,6,12),*length=scene_property(path,11,7,12);
        if (!section || !offset || !length || offset[2] || length[2] || !length[1] ||
            length[1]>65536 || length[1]%8) continue;
        const void *data=composition_section_range(section->section,offset[1],length[1]);
        float m[8]={1,0,0,1,0,0,0,0};
        struct composition_resource *brush=scene_ref(state,shape,1);
        if (!data || !brush) continue;
        if (brush!=last_brush) {
            last_brush=NULL;
            if (!scene_path_color(state,brush,color)) continue;
            last_brush=brush;
        }
        struct composition_resource *transform=scene_ref(state,shape,0);
        if (transform) {
            const uint32_t *matrix=scene_property(transform,15,7,24);
            if (matrix) __builtin_memcpy(m,matrix,24);
            else {
                /* Component transforms scale around CenterPoint, then translate. */
                float center[2]={0},offset_xy[2]={0},scale[2]={1,1};
                const uint32_t *pivot=scene_property(transform,15,2,8);
                const uint32_t *offset_xy_prop=scene_property(transform,15,3,8);
                const uint32_t *factors=scene_property(transform,15,6,8);
                if (pivot) __builtin_memcpy(center,pivot,8);
                if (offset_xy_prop) __builtin_memcpy(offset_xy,offset_xy_prop,8);
                if (factors) __builtin_memcpy(scale,factors,8);
                m[0]=scale[0]; m[3]=scale[1];
                for (unsigned j=0;j<2;j++) m[4+j]=offset_xy[j]+center[j]*(1-scale[j]);
            }
        }
        for (unsigned j=0;j<6;j++) m[j]*=(j&1) ? sy : sx;
        unsigned slots=(length[1]+15)/16;
        struct scene_record *out=scene_reserve(s,slots+6);
        if (!out) return 0;
        out[0]=(struct scene_record){0,x,y,DCOMP_BEGIN_TRANSLATION};
        out[1]=(struct scene_record){length[1],width,height,DCOMP_SOURCE_PATH};
        __builtin_memcpy(out+2,color,16);
        __builtin_memcpy(out+3,m,32);
        out[4+slots]=(struct scene_record){0};
        __builtin_memcpy(out+5,data,length[1]);
        out[5+slots]=(struct scene_record){0,0,0,DCOMP_END_TRANSFORM};
    }
    return 1;
}

/* The desktop channel can host visuals rendered by a separate local
 * compositor. A shared visual has a distinct resource ID in each channel. */
static struct composition_resource *scene_shared_root(struct composition_resources **state,
                                                       struct composition_resource *visual)
{
    if (!visual->share_key) return NULL;
    for (unsigned i=0;i<COMPOSITION_CHANNEL_LIMIT;i++) {
        struct composition_resources *other=composition_channels[i].resources;
        if (!other) continue;
        for (unsigned j=1;j<COMPOSITION_RESOURCE_LIMIT;j++) {
            struct composition_resource *alias=composition_find(other,j);
            if (!alias || alias==visual || alias->type!=visual->type || alias->share_key!=visual->share_key) continue;
            struct composition_resource *root=scene_ref(other,alias,0x34);
            if (root) { *state=other; return root; }
        }
    }
    return NULL;
}

/* The local compositor publishes a front buffer and its logical bounds.
 * Copy just the visible BGRA rectangle, excluding allocation padding. */
static int scene_front_buffer(struct composition_scene *s,struct composition_resources *state,
                              struct composition_resource *content,float x,float y)
{
    if (!content || content->type!=0x74) return 1;
    const uint32_t *buffers=scene_property(content,0x11,0,8);
    const uint32_t *bounds=scene_property(content,0xf,6,16);
    /* Initial presents supply paired source and destination rectangles. */
    if (!bounds) bounds=scene_property(content,0xf,5,32);
    if (!buffers || buffers[0]!=1 || !bounds) return 1;
    struct composition_resource *surface=composition_find(state,buffers[1]);
    if (!surface || surface->type!=0x29 || !surface->binding) return 1;
    struct browser_atlas *a=browser_atlas_for(surface->backing);
    if (!a || a->binding!=surface->binding || (a->format!=87 && a->format!=28)) return 1;
    float rect[4];
    __builtin_memcpy(rect,bounds,sizeof(rect));
    if (rect[0] || rect[1] || !(rect[2]>=1 && rect[2]<=a->width && rect[3]>=1 && rect[3]<=a->height)) return 1;
    unsigned w=rect[2],h=rect[3],slots=(w*h+3)/4;
    /* WinUI rotates padded front buffers within a shared atlas. The
     * submitted allocation includes a one-texel sampling border. */
    unsigned left=a->origin&65535,top=a->origin>>16;
    if (left+w>a->width || top+h>a->height) return 1;
    if (left+w+2<=a->width && top+h+2<=a->height) {
        ++left;
        ++top;
    }
    uint64_t start=a->address+(top*a->width+left)*4;
    if (!guest_can_access(start,((h-1)*a->width+w)*4,READ)) return 1;
    struct scene_record *out=scene_reserve(s,slots+3);
    if (!out) return 0;
    out[0]=(struct scene_record){0,x,y,DCOMP_BEGIN_TRANSLATION};
    out[1]=(struct scene_record){w,h,0,DCOMP_SOURCE_RASTER};
    out[slots+1]=(struct scene_record){0};
    for (unsigned j=0;j<h;j++) {
        uint8_t *row=(uint8_t *)(out+2)+j*w*4;
        guest_read(row,start+j*a->width*4,w*4);
        if (a->format==28) for (unsigned i=0;i<w*4;i+=4) {
            uint8_t red=row[i]; row[i]=row[i+2]; row[i+2]=red;
        }
    }
    out[slots+2]=(struct scene_record){0,0,0,DCOMP_END_TRANSFORM};
    return 1;
}

static int scene_walk(struct composition_scene *s,struct composition_resources *state,
                      struct composition_resource *r,float x,float y,float sx,float sy,unsigned depth)
{
    if (!r || !r->type) return 1;
    if (depth>128 || ++s->visited>COMPOSITION_RESOURCE_LIMIT) return 0;
    const uint32_t *offset=scene_property(r,15,0x1c,8);
    if (offset) {
        float pos[2];
        __builtin_memcpy(pos,offset,8);
        x+=pos[0]; y+=pos[1];
    }
    struct composition_resource *transform=scene_ref(state,r,4);
    if (transform && transform->type==0x1e) {
        const uint32_t *matrix=scene_property(transform,15,9,64);
        if (matrix) {
            float translation[2];
            __builtin_memcpy(translation,matrix+12,8);
            x+=translation[0]; y+=translation[1];
            /* XAML can fold a ShapeVisual's scale into its ancestor's matrix
             * instead of setting the separate Scale property. */
            if (!matrix[1] && !matrix[4]) {
                float diagonal[2];
                __builtin_memcpy(diagonal,matrix,4);
                __builtin_memcpy(diagonal+1,matrix+5,4);
                sx*=diagonal[0]; sy*=diagonal[1];
            }
        } else scene_manipulation(state,transform,&x,&y);
        const uint32_t *scale=scene_property(transform,15,8,8);
        if (scale) {
            float factors[2];
            __builtin_memcpy(factors,scale,8);
            sx*=factors[0]; sy*=factors[1];
        }
    }
    if (r->type==0x9a && !scene_shapes(s,state,r,x,y,sx,sy)) return 0;
    struct composition_resource *clip=scene_ref(state,r,7);
    const uint32_t *size=scene_property(r,15,29,8);
    /* Inset clips on scrolling lists exclude the content below the viewport. */
    float bottom=scene_float(clip,8,0);
    const uint32_t *inset=scene_property(clip,11,21,8);
    int clipped=clip && clip->type==0x7d && inset && inset[1] && size && bottom>0;
    if (clipped) {
        float dims[2];
        __builtin_memcpy(dims,size,8);
        if (!(dims[0]>0 && dims[1]>bottom)) return 1;
        struct scene_record *out=scene_reserve(s,2);
        if (!out) return 0;
        out[0]=(struct scene_record){0,x,y,DCOMP_BEGIN_CLIP};
        out[1]=(struct scene_record){0,x+dims[0],y+dims[1]-bottom,DCOMP_CLIP_BOUNDS};
    }
    if (r->type==0xb4) {
        struct composition_resources *owner=state;
        struct composition_resource *root=scene_shared_root(&owner,r);
        if (root && !scene_walk(s,owner,root,x,y,sx,sy,depth+1)) return 0;
        if (!scene_front_buffer(s,state,scene_ref(state,r,0xb),x,y)) return 0;
    }
    if (r->type==0xa4 && !scene_sprite(s,state,r,x,y)) return 0;
    for (unsigned i=0;i<r->child_count;i++)
        if (!scene_walk(s,state,composition_find(state,r->children[i]),x,y,sx,sy,depth+1)) return 0;
    if (clipped) {
        struct scene_record *end=scene_reserve(s,1);
        if (!end) return 0;
        *end=(struct scene_record){0,0,0,DCOMP_END_CLIP};
    }
    return 1;
}

static int scene_targets(struct composition_scene *s,struct composition_resources *state,
                         struct composition_resources *updated)
{
    if (!state) return 1;
    for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
        struct composition_resource *r=composition_find(state,i);
        if (!r || !r->hwnd) continue;
        struct composition_resource *root=scene_ref(state,r,0x34);
        if (state!=updated) {
            struct composition_resources *owner=state;
            struct composition_resource *link=root;
            for (unsigned j=0;link && link->type==0xb4 && j<128 && owner!=updated;j++)
                link=scene_shared_root(&owner,link);
            if (owner!=updated) continue;
        }
        struct scene_record *target=scene_reserve(s,1);
        if (!target) return 0;
        *target=(struct scene_record){r->hwnd,0,0,DCOMP_TARGET_LOWER+r->plane};
        if (!scene_walk(s,state,root,0,0,1,1,0)) return 0;
    }
    return 1;
}

static int composition_snapshot(struct composition_scene *s,struct composition_resources *state)
{
    if (!scene_targets(s,state,state)) return 0;
    if (!state) return 1;
    /* A commit of a hosted subtree must refresh its desktop targets too. */
    for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
        struct composition_resource *r=composition_find(state,i);
        if (!r || r->type!=0xb4 || !r->share_key || r->hwnd || !scene_ref(state,r,0x34)) continue;
        for (unsigned j=0;j<COMPOSITION_CHANNEL_LIMIT;j++) {
            struct composition_resources *other=composition_channels[j].resources;
            if (other!=state && !scene_targets(s,other,state)) return 0;
        }
        break;
    }
    return 1;
}

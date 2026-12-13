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
    struct composition_resource *image=brush;
    const uint32_t *rgba=NULL;
    if (brush->type==0x16) rgba=scene_property(brush,15,0,16);
    if (brush->type==0x69) {
        image=scene_ref(state,brush,1);
        rgba=scene_property(scene_ref(state,brush,0),15,0,16);
        if (!rgba) return 1;
    }
    if (rgba) __builtin_memcpy(color,rgba,16);
    color[3]*=scene_float(r,0x1a,1);
    for (unsigned i=0;i<4;i++) if (!(color[i]>=0 && color[i]<=1)) return 1;
    if (!color[3]) return 1;
    uintptr_t source=0;
    unsigned stride=0,format=0,sw=0,sh=0,insets[4]={0};
    struct composition_resource *grid=image && image->type==0x6f ? image : NULL;
    if (grid) image=scene_ref(state,grid,7);
    if (image && image->type==0xa7) {
        struct composition_resource *surface=scene_ref(state,image,0);
        const uint32_t *rect=scene_property(image,15,1,16);
        if (!surface || !surface->binding || !rect) return 1;
        struct warp_kmt_handle *b=find_warp_kmt_handle(surface->backing,WARP_BACKING);
        if (!b || b->presented_binding!=surface->binding) return 1;
        uint32_t desc[7];
        __builtin_memcpy(desc,b->allocation_data,sizeof(desc));
        format=desc[4];
        stride=desc[5];
        unsigned pixel=format==65 ? 1 : 4;
        if ((format!=65 && format!=87 && format!=28) || rect[0]>=rect[2] || rect[1]>=rect[3] ||
            rect[2]>stride/pixel || rect[3]>desc[2]) return 1;
        sw=rect[2]-rect[0]; sh=rect[3]-rect[1];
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
        source=b->view_address+rect[1]*stride+rect[0]*pixel;
        if (!guest_can_access(source,(sh-1)*stride+sw*pixel,READ)) return 1;
    } else if (brush->type!=0x16 || !rgba) return 1;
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

static int scene_walk(struct composition_scene *s,struct composition_resources *state,
                      struct composition_resource *r,float x,float y,unsigned depth)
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
        } else scene_manipulation(state,transform,&x,&y);
    }
    if (r->type==0xa4 && !scene_sprite(s,state,r,x,y)) return 0;
    for (unsigned i=0;i<r->child_count;i++)
        if (!scene_walk(s,state,composition_find(state,r->children[i]),x,y,depth+1)) return 0;
    return 1;
}

static int composition_snapshot(struct composition_scene *s,struct composition_resources *state)
{
    if (!state) return 1;
    for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
        struct composition_resource *r=composition_find(state,i);
        if (!r || !r->hwnd) continue;
        struct scene_record *target=scene_reserve(s,1);
        if (!target) return 0;
        *target=(struct scene_record){r->hwnd,0,0,DCOMP_TARGET_LOWER+r->plane};
        if (!scene_walk(s,state,scene_ref(state,r,0x34),0,0,0)) return 0;
    }
    return 1;
}

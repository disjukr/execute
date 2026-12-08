/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "win32u-gdi-abi.h"
#include "wine-gdi-font-types.h"

/* Opt-in memory DC and process-local DIB provider. The protected PEB table is a projection
 * for Wine GDI32's client checks, not the source of object identity or
 * lifetime. No compact GDI32 handles or native Windows objects enter here. */
#define WINE_GDI_OBJECT_LIMIT 256u
#define WINE_GDI_MAX_NAMESPACE 255u
#define WINE_GDI_DYNAMIC_FIRST 64u
#define WINE_GDI_PEB_TABLE_OFFSET 0xf8u
#define WINE_GDI_DIB_BUDGET (64u*1024u*1024u)
#define WINE_GDI_ROUND_PAGES(n) (((n)+PAGE-1)&~(size_t)(PAGE-1))
_Static_assert(sizeof(_GDI_HANDLE_ENTRY)==24 && offsetof(_GDI_HANDLE_ENTRY,UserPointer)==16,
               "Pinned Wine AMD64 GDI handle ABI");
_Static_assert(offsetof(DC_ATTR,map_mode)==60, "Pinned Wine AMD64 DC_ATTR layout");
_Static_assert(WINE_GDI_STOCK_BITMAP_INDEX < WINE_GDI_DYNAMIC_FIRST, "GDI stock reservation");
_Static_assert(WINE_GDI_DYNAMIC_FIRST + WINE_GDI_MAX_NAMESPACE * WINE_GDI_OBJECT_LIMIT <= GDI_MAX_HANDLE_COUNT,
               "GDI namespace partition");
uintptr_t map_guest_gdi_view(size_t size, unsigned writable);

/* Wine AMD64 bitmap/DIBSECTION layouts, not host structure layouts. */
struct wine_gdi_bitmap_info {
    uint32_t size;
    int32_t width,height;
    uint16_t planes,bpp;
    uint32_t compression,size_image;
    int32_t x_pixels_per_meter,y_pixels_per_meter;
    uint32_t colors_used,colors_important;
};
struct wine_gdi_bitmap {
    int32_t type,width,height,stride;
    uint16_t planes,bpp;
    uint32_t padding;
    uint64_t pixels;
};
struct wine_gdi_dibsection {
    struct wine_gdi_bitmap bitmap;
    struct wine_gdi_bitmap_info info;
    uint32_t masks[3],padding;
    uint64_t section;
    uint32_t offset,tail_padding;
};
_Static_assert(sizeof(struct wine_gdi_bitmap_info)==40 && sizeof(struct wine_gdi_bitmap)==32 &&
    offsetof(struct wine_gdi_bitmap,pixels)==24 && sizeof(struct wine_gdi_dibsection)==104 &&
    offsetof(struct wine_gdi_dibsection,section)==88 && offsetof(struct wine_gdi_dibsection,offset)==96,
    "Wine AMD64 BITMAP and DIBSECTION ABI");

struct wine_gdi_dib {
    uintptr_t pixels, view_base;
    size_t mapped;
    uint64_t section;
    struct wine_gdi_bitmap_info info;
    uint32_t section_offset,stride,owner,deleted;
};
struct wine_gdi_memory_object {
    uint32_t generation, handle;
    union {
        struct {
            uint32_t bitmap,seed,font;
            unsigned logical_width,logical_height;
            struct wine_gdi_font_resource *face;
            TEXTMETRICW metrics;
        } dc;
        struct { LOGFONTW request; unsigned selected,deleted; } font;
        struct wine_gdi_dib dib;
    } state;
};
static struct {
    uintptr_t peb, table, attrs;
    _GDI_HANDLE_ENTRY *table_backing;
    uint32_t pid, tid, first, stock, stock_font, font_serial;
    unsigned locked, seed_width, seed_height, seed_physical_width, seed_physical_height;
    size_t pixel_bytes,font_bytes;
    struct wine_gdi_font_resource *fonts;
#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
    struct wine_gdi_font_resource *catalog_pending[2];
    uint32_t catalog_generation;
    unsigned catalog_state;
#endif
    struct wine_gdi_memory_object objects[WINE_GDI_OBJECT_LIMIT];
    struct { unsigned width,height,bpp; uint32_t pixels; } stock_bitmap;
} wine_gdi_memory;

static void wine_gdi_lock(void)
{
    while (__atomic_exchange_n(&wine_gdi_memory.locked,1,__ATOMIC_ACQUIRE)) {}
}
static void wine_gdi_unlock(void)
{
    __atomic_store_n(&wine_gdi_memory.locked,0,__ATOMIC_RELEASE);
}

EXPORT("prepareWineGdiMemory") int prepare_wine_gdi_memory(unsigned namespace_id,
        unsigned logical_width,unsigned logical_height,unsigned physical_width,unsigned physical_height)
{
    const uintptr_t peb=current_peb();
    if (wine_gdi_memory.table || !namespace_id || namespace_id>WINE_GDI_MAX_NAMESPACE ||
        active->pid>UINT16_MAX || !guest_can_access(peb+WINE_GDI_PEB_TABLE_OFFSET,8,READ|WRITE))
        return 0;
    if ((logical_width || logical_height || physical_width || physical_height) &&
        (!logical_width || !logical_height || logical_width>16 || logical_height>16 ||
         physical_width!=logical_width*2 || physical_height!=logical_height*2))
        return 0; /* Only the explicitly seeded, exact 2x fixture configuration. */
    uintptr_t existing;
    guest_read(&existing,peb+WINE_GDI_PEB_TABLE_OFFSET,8);
    if (existing) return 0; /* Do not attach to or overwrite another GDI plane. */
    uintptr_t table=map_guest_gdi_view(GDI_MAX_HANDLE_COUNT*sizeof(_GDI_HANDLE_ENTRY),0);
    if (!table) return 0;
    uintptr_t attrs=map_guest_gdi_view(WINE_GDI_ROUND_PAGES(WINE_GDI_OBJECT_LIMIT*sizeof(DC_ATTR)),1);
    if (!attrs) {
        discard_guest_nls_view(table);
        return 0;
    }
    wine_gdi_memory.peb=peb;
    wine_gdi_memory.pid=active->pid;
    wine_gdi_memory.tid=active->tid;
    wine_gdi_memory.seed_width=logical_width;
    wine_gdi_memory.seed_height=logical_height;
    wine_gdi_memory.seed_physical_width=physical_width;
    wine_gdi_memory.seed_physical_height=physical_height;
    wine_gdi_memory.first=WINE_GDI_DYNAMIC_FIRST+(namespace_id-1)*WINE_GDI_OBJECT_LIMIT;
    wine_gdi_memory.table_backing=vm_host(table);
    wine_gdi_memory.attrs=attrs;
    wine_gdi_memory.table=table;
    const unsigned bitmap_type=NTGDI_OBJ_BITMAP >> NTGDI_HANDLE_TYPE_SHIFT;
    const uint16_t unique=(1u<<8)|bitmap_type|(NTGDI_HANDLE_STOCK_OBJECT >> NTGDI_HANDLE_TYPE_SHIFT);
    _GDI_HANDLE_ENTRY *stock=&wine_gdi_memory.table_backing[WINE_GDI_STOCK_BITMAP_INDEX];
    stock->Owner.ProcessId=(uint16_t)active->pid;
    stock->Unique=unique;
    stock->Type=(uint8_t)bitmap_type;
    wine_gdi_memory.stock=WINE_GDI_STOCK_BITMAP_INDEX|((uint32_t)unique<<NTGDI_HANDLE_TYPE_SHIFT);
    wine_gdi_memory.stock_bitmap.width=1;
    wine_gdi_memory.stock_bitmap.height=1;
    wine_gdi_memory.stock_bitmap.bpp=1;
    /* Default logical font exactly as Wine memory DC; no physical fallback. */
    const unsigned font_type=NTGDI_OBJ_FONT >> NTGDI_HANDLE_TYPE_SHIFT;
    const uint16_t font_unique=(1u<<8)|font_type|(NTGDI_HANDLE_STOCK_OBJECT >> NTGDI_HANDLE_TYPE_SHIFT);
    _GDI_HANDLE_ENTRY *stock_font=&wine_gdi_memory.table_backing[WINE_GDI_STOCK_FONT_INDEX];
    stock_font->Owner.ProcessId=(uint16_t)active->pid;
    stock_font->Unique=font_unique;
    stock_font->Type=(uint8_t)font_type;
    wine_gdi_memory.stock_font=WINE_GDI_STOCK_FONT_INDEX|((uint32_t)font_unique<<NTGDI_HANDLE_TYPE_SHIFT);
    guest_write(peb+WINE_GDI_PEB_TABLE_OFFSET,&table,8);
    return 1;
}

/* Compare first, before any provider lock or guest pointer/mapping access.
 * A non-owner Worker must not spin with a mapping reader lease. */
static int wine_gdi_memory_owned(void)
{
    return wine_gdi_memory.table && wine_gdi_memory.pid==active->pid &&
           wine_gdi_memory.tid==active->tid;
}

static void wine_gdi_release_view(const struct wine_gdi_dib *dib)
{
    if (dib->section) unmap_guest_dib_section_view(dib->view_base);
    else discard_guest_nls_view(dib->view_base);
}

EXPORT("closeWineGdiMemory") void close_wine_gdi_memory(void)
{
    if (!wine_gdi_memory_owned()) return;
    const uintptr_t peb=wine_gdi_memory.peb,table=wine_gdi_memory.table,attrs=wine_gdi_memory.attrs;
    if (guest_can_access(peb+WINE_GDI_PEB_TABLE_OFFSET,8,WRITE)) {
        const uintptr_t zero=0;
        guest_write(peb+WINE_GDI_PEB_TABLE_OFFSET,&zero,8);
    }
    for (unsigned i=0;i<WINE_GDI_OBJECT_LIMIT;++i) {
        struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[i];
        if ((obj->handle & 0x7f0000u)==NTGDI_OBJ_BITMAP)
            wine_gdi_release_view(&obj->state.dib);
    }
    wine_gdi_dispose_fonts();
    __builtin_memset(&wine_gdi_memory,0,sizeof(wine_gdi_memory));
    discard_guest_nls_view(table);
    discard_guest_nls_view(attrs);
}

static struct wine_gdi_memory_object *wine_gdi_object(uint64_t handle)
{
    if (handle>UINT32_MAX || wine_gdi_memory.pid!=active->pid) return NULL;
    const unsigned index=(uint16_t)handle;
    if (index<wine_gdi_memory.first || index-wine_gdi_memory.first>=WINE_GDI_OBJECT_LIMIT)
        return NULL;
    struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[index-wine_gdi_memory.first];
    return obj->handle && obj->handle==handle ? obj : NULL;
}
static struct wine_gdi_memory_object *wine_gdi_dc(uint64_t handle)
{
    return (handle & 0x7f0000u)==NTGDI_OBJ_MEMDC ? wine_gdi_object(handle) : NULL;
}
static struct wine_gdi_memory_object *wine_gdi_dib_object(uint64_t handle)
{
    return (handle & 0x7f0000u)==NTGDI_OBJ_BITMAP ? wine_gdi_object(handle) : NULL;
}
static struct wine_gdi_memory_object *wine_gdi_font_object(uint64_t handle)
{
    return (handle&0x7f0000u)==NTGDI_OBJ_FONT ? wine_gdi_object(handle) : NULL;
}
static unsigned wine_gdi_free_slot(void)
{
    for (unsigned i=0;i<WINE_GDI_OBJECT_LIMIT;++i) {
        struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[i];
        if (!obj->handle && obj->generation<0x7f) return i;
    }
    return WINE_GDI_OBJECT_LIMIT; /* Never revive stale generations. */
}
static uint32_t wine_gdi_alloc_handle(unsigned slot,unsigned type)
{
    struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[slot];
    const uint16_t unique=(++obj->generation<<8)|(type >> NTGDI_HANDLE_TYPE_SHIFT);
    return obj->handle=(wine_gdi_memory.first+slot)|((uint32_t)unique<<NTGDI_HANDLE_TYPE_SHIFT);
}
static void wine_gdi_publish(uint32_t handle,uintptr_t user)
{
    _GDI_HANDLE_ENTRY *entry=&wine_gdi_memory.table_backing[(uint16_t)handle];
    entry->Owner.ProcessId=(uint16_t)active->pid;
    entry->Unique=handle>>NTGDI_HANDLE_TYPE_SHIFT;
    entry->UserPointer=user;
    __atomic_store_n(&entry->Type,entry->ExtType&0x1f,__ATOMIC_RELEASE);
}
static void wine_gdi_hide(struct wine_gdi_memory_object *obj)
{
    _GDI_HANDLE_ENTRY *entry=&wine_gdi_memory.table_backing[(uint16_t)obj->handle];
    __atomic_store_n(&entry->Type,0,__ATOMIC_RELEASE);
    entry->UserPointer=0;
    obj->handle=0;
}
static void wine_gdi_free_dib(struct wine_gdi_memory_object *obj)
{
    wine_gdi_hide(obj);
    wine_gdi_release_view(&obj->state.dib);
    wine_gdi_memory.pixel_bytes-=obj->state.dib.mapped;
    obj->state.dib=(struct wine_gdi_dib){0};
}
static void wine_gdi_release_bitmap(uint32_t handle)
{
    struct wine_gdi_memory_object *bitmap=wine_gdi_dib_object(handle);
    if (!bitmap) return; /* Stock bitmap stays resident. */
    bitmap->state.dib.owner=0;
    if (bitmap->state.dib.deleted) wine_gdi_free_dib(bitmap);
}

static uint32_t wine_gdi_create_bitmap_locked(const struct wine_gdi_bitmap_info *info,
                                              uint32_t stride,size_t bytes,uint64_t section,
                                              uint32_t offset,uintptr_t *bits)
{
    const size_t budget=WINE_GDI_DIB_BUDGET-wine_gdi_memory.pixel_bytes;
    const unsigned slot=wine_gdi_free_slot();
    if (slot==WINE_GDI_OBJECT_LIMIT) return 0;
    uintptr_t base=0,pixels=0;
    size_t mapped;
    if (section) {
        mapped=map_guest_dib_section_view(section,offset,bytes,budget,&base,&pixels);
        if (!mapped) return 0;
    } else {
        mapped=WINE_GDI_ROUND_PAGES(bytes);
        if (mapped>budget) return 0;
        base=pixels=map_guest_gdi_view(mapped,1);
        if (!pixels) return 0;
    }
    const uint32_t handle=wine_gdi_alloc_handle(slot,NTGDI_OBJ_BITMAP);
    wine_gdi_memory.objects[slot].state.dib=(struct wine_gdi_dib){
        .pixels=pixels,.view_base=base,.mapped=mapped,.section=section,
        .info=*info,.section_offset=section ? offset : 0,.stride=stride,
    };
    wine_gdi_memory.objects[slot].state.dib.info.size_image=bytes;
    wine_gdi_memory.pixel_bytes+=mapped;
    wine_gdi_publish(handle,0);
    if (bits) *bits=pixels;
    return handle;
}

static uint32_t wine_gdi_create_dc(uint64_t related)
{
    uint32_t handle=0;
    wine_gdi_lock();
    if (wine_gdi_memory.pid!=active->pid || (related && !wine_gdi_dc(related))) goto done;
    const unsigned slot=wine_gdi_free_slot();
    if (slot==WINE_GDI_OBJECT_LIMIT) goto done;
    const uintptr_t attr_addr=wine_gdi_memory.attrs+slot*sizeof(DC_ATTR);
    if (!guest_can_access(attr_addr,sizeof(DC_ATTR),WRITE)) goto done;
    handle=wine_gdi_alloc_handle(slot,NTGDI_OBJ_MEMDC);
    struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[slot];
    __builtin_memset(&obj->state.dc,0,sizeof(obj->state.dc));
    obj->state.dc.bitmap=wine_gdi_memory.stock;
    obj->state.dc.font=wine_gdi_memory.stock_font;
    int32_t width=1,height=1;
    if (!related && wine_gdi_memory.seed_width) {
        width=wine_gdi_memory.seed_physical_width;
        height=wine_gdi_memory.seed_physical_height;
        const struct wine_gdi_bitmap_info seed_info={
            .size=sizeof(seed_info),.width=width,.height=height,.planes=1,.bpp=32,
        };
        const uint32_t seed=wine_gdi_create_bitmap_locked(&seed_info,width*4,width*height*4,0,0,NULL);
        if (!seed) {
            obj->handle=0;
            handle=0;
            goto done;
        }
        struct wine_gdi_memory_object *bitmap=wine_gdi_dib_object(seed);
        bitmap->state.dib.owner=handle;
        obj->state.dc.bitmap=obj->state.dc.seed=seed;
        obj->state.dc.logical_width=wine_gdi_memory.seed_width;
        obj->state.dc.logical_height=wine_gdi_memory.seed_height;
        wine_gdi_memory.seed_width=0;
    }
    /* Wine set_initial_dc_state and NtGdiCreateCompatibleDC defaults;
     * no surface, printer or font mapping in this provider. */
    const DC_ATTR attr={
        .hdc=handle,.background_color=0xffffff,.brush_color=0xffffff,
        .graphics_mode=1,.arc_direction=1,.background_mode=2,
        .poly_fill_mode=1,.rop_mode=13,.rel_abs_mode=1,.stretch_blt_mode=1,
        .map_mode=1,.vis_rect={0,0,width,height},.miter_limit=10.0f,
        .wnd_ext={1,1},.vport_ext={1,1},
    };
    guest_write(attr_addr,&attr,sizeof(attr));
    wine_gdi_publish(handle,attr_addr);
done:
    wine_gdi_unlock();
    return handle;
}

static uint32_t wine_gdi_create_dib(uint64_t dc,uint64_t section,uint32_t offset,uintptr_t bmi,
                                    const uint64_t *args)
{
    const uintptr_t bits=args[4];
    if (bits) {
        const uintptr_t zero=0;
        if (!guest_can_access(bits,8,WRITE)) return 0;
        guest_write(bits,&zero,8);
    }
    /* The original Wine caller, not the Windows private DPI/session contract.
     * Like ordinary CreateDIBSection, offset is ignored without a section. */
    if ((uint32_t)args[0] || (uint32_t)args[1] || (uint32_t)args[2] || args[3]) return 0;
    struct wine_gdi_bitmap_info info;
    if (!guest_can_access(bmi,sizeof(info),READ)) return 0;
    guest_read(&info,bmi,sizeof(info));
    if (info.size!=sizeof(info) || info.width<=0 || !info.height || info.height==INT32_MIN ||
        info.planes!=1 || info.bpp!=32 || info.compression || info.colors_used) return 0;
    const uint64_t stride=(uint64_t)info.width*4;
    const uint64_t rows=info.height<0 ? -(int64_t)info.height : info.height;
    const uint64_t bytes=stride*rows;
    if (bytes>WINE_GDI_DIB_BUDGET) return 0;
    uint32_t handle=0;
    wine_gdi_lock();
    if (wine_gdi_memory.pid!=active->pid || (dc && !wine_gdi_dc(dc))) goto done;
    uintptr_t pixels=0;
    handle=wine_gdi_create_bitmap_locked(&info,(uint32_t)stride,(size_t)bytes,section,offset,&pixels);
    if (handle && bits) guest_write(bits,&pixels,8);
done:
    wine_gdi_unlock();
    return handle;
}

static uint32_t wine_gdi_select_bitmap(uint64_t handle,uint64_t bitmap)
{
    uint32_t previous=0;
    wine_gdi_lock();
    struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (!dc) goto done;
    if (dc->state.dc.bitmap==bitmap) { previous=(uint32_t)bitmap; goto done; }
    struct wine_gdi_memory_object *selected=wine_gdi_dib_object(bitmap);
    if (bitmap!=wine_gdi_memory.stock && (!selected || selected->state.dib.owner ||
        selected->state.dib.deleted)) goto done;
    const uintptr_t rect_addr=wine_gdi_memory.attrs+
        (dc-wine_gdi_memory.objects)*sizeof(DC_ATTR)+offsetof(DC_ATTR,vis_rect);
    if (!guest_can_access(rect_addr,sizeof(struct wine_gdi_rect),WRITE)) goto done;
    struct wine_gdi_rect rect={0,0,1,1};
    if (selected) {
        struct wine_gdi_dib *dib=&selected->state.dib;
        dib->owner=dc->handle;
        rect.right=dib->info.width;
        rect.bottom=dib->info.height<0 ? -dib->info.height : dib->info.height;
    }
    previous=dc->state.dc.bitmap;
    dc->state.dc.bitmap=bitmap;
    guest_write(rect_addr,&rect,sizeof(rect));
    wine_gdi_release_bitmap(previous);
done:
    wine_gdi_unlock();
    return previous;
}

static int wine_gdi_delete_object(uint64_t handle)
{
    int ok=0;
    wine_gdi_lock();
    if (wine_gdi_memory.pid==active->pid &&
        (handle==wine_gdi_memory.stock || handle==wine_gdi_memory.stock_font)) {
        ok=1; /* A real system object is never released by DeleteObject. */
    } else {
        struct wine_gdi_memory_object *obj=wine_gdi_dib_object(handle);
        if (obj) {
            if (obj->state.dib.owner) obj->state.dib.deleted=1;
            else wine_gdi_free_dib(obj);
            ok=1;
        } else if ((obj=wine_gdi_font_object(handle))) {
            if (obj->state.font.selected) obj->state.font.deleted=1;
            else wine_gdi_hide(obj);
            ok=1;
        } else if ((obj=wine_gdi_dc(handle))) {
            wine_gdi_release_dc_font(obj);
            wine_gdi_hide(obj);
            const uintptr_t addr=wine_gdi_memory.attrs+(obj-wine_gdi_memory.objects)*sizeof(DC_ATTR);
            const DC_ATTR dead={0};
            if (guest_can_access(addr,sizeof(dead),WRITE)) guest_write(addr,&dead,sizeof(dead));
            const uint32_t seed=obj->state.dc.seed;
            wine_gdi_release_bitmap(obj->state.dc.bitmap);
            struct wine_gdi_memory_object *seed_obj=wine_gdi_dib_object(seed);
            if (seed_obj) {
                if (seed_obj->state.dib.owner) seed_obj->state.dib.deleted=1;
                else wine_gdi_free_dib(seed_obj);
            }
            obj->state.dc.bitmap=obj->state.dc.seed=0;
            obj->state.dc.logical_width=obj->state.dc.logical_height=0;
            ok=1;
        }
    }
    wine_gdi_unlock();
    if (ok) wine_gdi_reap_fonts();
    return ok;
}

static int wine_gdi_get_backing_scale(uint64_t handle,uintptr_t output)
{
    if (!guest_can_access(output,4,WRITE)) return 0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    uint32_t scale=0;
    if (dc) {
        scale=1; /* Ordinary selected bitmaps address physical pixels 1:1. */
        if (dc->state.dc.bitmap==dc->state.dc.seed && dc->state.dc.logical_width) {
            const struct wine_gdi_memory_object *bitmap=wine_gdi_dib_object(dc->state.dc.bitmap);
            scale=0;
            if (bitmap) {
                const struct wine_gdi_dib *dib=&bitmap->state.dib;
                if (dib->info.width>0 && dib->info.height>0 &&
                    dib->stride==(uint32_t)dib->info.width*4 &&
                    (size_t)dib->stride*(unsigned)dib->info.height<=dib->mapped &&
                    (unsigned)dib->info.width==dc->state.dc.logical_width*2 &&
                    (unsigned)dib->info.height==dc->state.dc.logical_height*2)
                    scale=2;
            }
        }
    }
    if (scale) guest_write(output,&scale,4);
    wine_gdi_unlock();
    return !!scale;
}

/* Exact pinned Wine DIB_GetObject/BITMAP_GetObject short/large buffer split.
 * Do not resolve a truncated, foreign, stale or non-bitmap handle. */
static unsigned wine_gdi_get_bitmap_object(uint64_t handle,int32_t count,uintptr_t out)
{
    unsigned result=0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *obj=wine_gdi_dib_object(handle);
    const int stock=handle==wine_gdi_memory.stock;
    if (!obj && !stock) goto done;
    if (!out) { result=sizeof(struct wine_gdi_bitmap); goto done; }
    if (out<0x10000) { set_last_error(998); goto done; } /* Wine rejects swapped arguments. */
    if (count<(int32_t)sizeof(struct wine_gdi_bitmap)) goto done;

    const unsigned size=obj && count>=(int32_t)sizeof(struct wine_gdi_dibsection) ?
        sizeof(struct wine_gdi_dibsection) : sizeof(struct wine_gdi_bitmap);
    if (!guest_can_access(out,size,WRITE)) { set_last_error(998); goto done; }
    struct wine_gdi_dibsection value={0};
    if (obj) {
        const struct wine_gdi_dib *dib=&obj->state.dib;
        value.info=dib->info;
        if (value.info.height<0) value.info.height=-value.info.height;
        value.bitmap.width=value.info.width;
        value.bitmap.height=value.info.height;
        value.bitmap.stride=dib->stride;
        value.bitmap.planes=value.info.planes;
        value.bitmap.bpp=value.info.bpp;
        value.bitmap.pixels=dib->pixels;
        value.section=dib->section;
        value.offset=dib->section_offset;
    } else {
        value.bitmap.width=wine_gdi_memory.stock_bitmap.width;
        value.bitmap.height=wine_gdi_memory.stock_bitmap.height;
        value.bitmap.planes=1;
        value.bitmap.bpp=wine_gdi_memory.stock_bitmap.bpp;
        value.bitmap.stride=((value.bitmap.width*value.bitmap.bpp+15)/16)*2;
        /* The stock DDB exposes no bits pointer. */
    }
    guest_write(out,&value,size);
    result=size;
done:
    wine_gdi_unlock();
    return result;
}

/* Pinned Wine GetCurrentObject(OBJ_BITMAP) requests NTGDI_OBJ_SURF, not
 * NTGDI_OBJ_BITMAP. This provider has no display DC, pen, brush or font. */
static uint32_t wine_gdi_get_dc_bitmap(uint64_t handle,uint32_t type)
{
    if (type!=NTGDI_OBJ_SURF) return 0;
    uint32_t result=0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (dc) {
        const uint32_t selected=dc->state.dc.bitmap;
        const struct wine_gdi_memory_object *bitmap=wine_gdi_dib_object(selected);
        if (selected==wine_gdi_memory.stock || (bitmap && bitmap->state.dib.owner==dc->handle))
            result=selected;
    }
    wine_gdi_unlock();
    return result;
}

/* Wine's DIB falls through to its identity-valued null-driver color
 * callbacks. Only the two public plain-RGB operations are implemented;
 * no palette lookup, other setters, or native DC participation. */
static int wine_gdi_set_dc_color(uint64_t handle,uint32_t selector,uint32_t value,uintptr_t previous)
{
    size_t field;
    if (selector==WINE_GDI_SET_BK_COLOR_SELECTOR) field=offsetof(DC_ATTR,background_color);
    else if (selector==WINE_GDI_SET_TEXT_COLOR_SELECTOR) field=offsetof(DC_ATTR,text_color);
    else return 0;
    if (!previous || previous>=VA_LIMIT || value&0xff000000u) return 0;
    const uintptr_t attrs=wine_gdi_memory.attrs;
    if (previous+sizeof(uint32_t)>attrs &&
        previous<attrs+WINE_GDI_OBJECT_LIMIT*sizeof(DC_ATTR)) return 0;

    uintptr_t address=0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (dc) address=attrs+(dc-wine_gdi_memory.objects)*sizeof(DC_ATTR);
    wine_gdi_unlock();
    if (!address) return 0;
    /* Only this initial owner can retire this private object. The mapping
     * transaction verifies both outputs before changing guest DC state. */
    int result=0;
    uint32_t owner,old;
    begin_mapping();
    if (guest_can_access(address,sizeof(owner),READ) &&
        guest_can_access(address+field,sizeof(old),READ|WRITE) &&
        guest_can_access(previous,sizeof(old),WRITE)) {
        guest_read(&owner,address,sizeof(owner));
        guest_read(&old,address+field,sizeof(old));
        if (owner==handle && !(old&0xff000000u)) {
            guest_write(previous,&old,sizeof(old));
            guest_write(address+field,&value,sizeof(value));
            result=1;
        }
    }
    end_mapping();
    return result;
}

#include "wine-gdi-font.h"

/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "win32u-gdi-abi.h"

/* Fixture-only memory DC provider. The protected PEB table is a projection
 * for Wine GDI32's client checks, not the source of object identity or
 * lifetime. No compact GDI32 handles or native Windows objects enter here. */
#define WINE_GDI_DC_LIMIT 256u
#define WINE_GDI_MAX_NAMESPACE 255u
#define WINE_GDI_DYNAMIC_FIRST 64u
#define WINE_GDI_PEB_TABLE_OFFSET 0xf8u
#define WINE_GDI_ROUND_PAGES(n) (((n)+PAGE-1)&~(size_t)(PAGE-1))
_Static_assert(sizeof(_GDI_HANDLE_ENTRY)==24 && offsetof(_GDI_HANDLE_ENTRY,UserPointer)==16,
               "Pinned Wine AMD64 GDI handle ABI");
_Static_assert(offsetof(DC_ATTR,map_mode)==60, "Pinned Wine AMD64 DC_ATTR layout");
_Static_assert(WINE_GDI_STOCK_BITMAP_INDEX < WINE_GDI_DYNAMIC_FIRST, "GDI stock reservation");
_Static_assert(WINE_GDI_DYNAMIC_FIRST + WINE_GDI_MAX_NAMESPACE * WINE_GDI_DC_LIMIT <= GDI_MAX_HANDLE_COUNT,
               "GDI namespace partition");
uintptr_t map_guest_gdi_view(size_t size, unsigned writable);

struct wine_gdi_memory_dc {
    uint32_t generation, handle, bitmap;
};
static struct {
    uintptr_t peb, table, attrs;
    _GDI_HANDLE_ENTRY *table_backing;
    uint32_t pid, first, stock;
    unsigned locked;
    struct wine_gdi_memory_dc dc[WINE_GDI_DC_LIMIT];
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

EXPORT("prepareWineGdiMemory") int prepare_wine_gdi_memory(unsigned namespace_id)
{
    const uintptr_t peb=current_peb();
    if (wine_gdi_memory.table || !namespace_id || namespace_id>WINE_GDI_MAX_NAMESPACE ||
        active->pid>UINT16_MAX || !guest_can_access(peb+WINE_GDI_PEB_TABLE_OFFSET,8,READ|WRITE))
        return 0;
    uintptr_t existing;
    guest_read(&existing,peb+WINE_GDI_PEB_TABLE_OFFSET,8);
    if (existing) return 0; /* Do not attach to or overwrite another GDI plane. */
    uintptr_t table=map_guest_gdi_view(GDI_MAX_HANDLE_COUNT*sizeof(_GDI_HANDLE_ENTRY),0);
    if (!table) return 0;
    uintptr_t attrs=map_guest_gdi_view(WINE_GDI_ROUND_PAGES(WINE_GDI_DC_LIMIT*sizeof(DC_ATTR)),1);
    if (!attrs) {
        discard_guest_nls_view(table);
        return 0;
    }
    wine_gdi_memory.peb=peb;
    wine_gdi_memory.pid=active->pid;
    wine_gdi_memory.first=WINE_GDI_DYNAMIC_FIRST+(namespace_id-1)*WINE_GDI_DC_LIMIT;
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
    guest_write(peb+WINE_GDI_PEB_TABLE_OFFSET,&table,8);
    return 1;
}

EXPORT("closeWineGdiMemory") void close_wine_gdi_memory(void)
{
    if (!wine_gdi_memory.table) return;
    const uintptr_t peb=wine_gdi_memory.peb,table=wine_gdi_memory.table,attrs=wine_gdi_memory.attrs;
    if (guest_can_access(peb+WINE_GDI_PEB_TABLE_OFFSET,8,WRITE)) {
        const uintptr_t zero=0;
        guest_write(peb+WINE_GDI_PEB_TABLE_OFFSET,&zero,8);
    }
    __builtin_memset(&wine_gdi_memory,0,sizeof(wine_gdi_memory));
    discard_guest_nls_view(table);
    discard_guest_nls_view(attrs);
}

static struct wine_gdi_memory_dc *wine_gdi_dc(uint64_t handle)
{
    if (handle>UINT32_MAX || wine_gdi_memory.pid!=active->pid) return NULL;
    const unsigned index=(uint16_t)handle;
    if (index<wine_gdi_memory.first || index-wine_gdi_memory.first>=WINE_GDI_DC_LIMIT)
        return NULL;
    struct wine_gdi_memory_dc *dc=&wine_gdi_memory.dc[index-wine_gdi_memory.first];
    return dc->handle && dc->handle==handle ? dc : NULL;
}

static uint32_t wine_gdi_create_dc(uint64_t related)
{
    uint32_t handle=0;
    wine_gdi_lock();
    if (wine_gdi_memory.pid!=active->pid || (related && !wine_gdi_dc(related))) goto done;
    for (unsigned i=0;i<WINE_GDI_DC_LIMIT;++i) {
        struct wine_gdi_memory_dc *dc=&wine_gdi_memory.dc[i];
        if (dc->handle || dc->generation==0x7f) continue; /* Never revive stale generations. */
        const uintptr_t attr_addr=wine_gdi_memory.attrs+i*sizeof(DC_ATTR);
        if (!guest_can_access(attr_addr,sizeof(DC_ATTR),WRITE)) goto done;
        const unsigned idx=wine_gdi_memory.first+i;
        const unsigned type=NTGDI_OBJ_MEMDC >> NTGDI_HANDLE_TYPE_SHIFT;
        const uint16_t unique=(++dc->generation<<8)|type;
        handle=idx|((uint32_t)unique<<NTGDI_HANDLE_TYPE_SHIFT);
        dc->handle=handle;
        dc->bitmap=wine_gdi_memory.stock;
        /* Selected defaults from Wine set_initial_dc_state and
         * NtGdiCreateCompatibleDC; no surface, printer or font mapping. */
        const DC_ATTR attr={
            .hdc=handle,.background_color=0xffffff,.brush_color=0xffffff,
            .graphics_mode=1,.arc_direction=1,.background_mode=2,
            .poly_fill_mode=1,.rop_mode=13,.rel_abs_mode=1,.stretch_blt_mode=1,
            .map_mode=1,.vis_rect={0,0,1,1},.miter_limit=10.0f,
            .wnd_ext={1,1},.vport_ext={1,1},
        };
        guest_write(attr_addr,&attr,sizeof(attr));
        _GDI_HANDLE_ENTRY *entry=&wine_gdi_memory.table_backing[idx];
        entry->Owner.ProcessId=(uint16_t)active->pid;
        entry->Unique=unique;
        entry->UserPointer=attr_addr;
        __atomic_store_n(&entry->Type,type&0x1f,__ATOMIC_RELEASE);
        break;
    }
done:
    wine_gdi_unlock();
    return handle;
}

static int wine_gdi_delete_object(uint64_t handle)
{
    int ok=0;
    wine_gdi_lock();
    if (wine_gdi_memory.pid==active->pid && handle==wine_gdi_memory.stock) {
        ok=1; /* A real system object is never released by DeleteObject. */
    } else {
        struct wine_gdi_memory_dc *dc=wine_gdi_dc(handle);
        if (dc) {
            _GDI_HANDLE_ENTRY *entry=&wine_gdi_memory.table_backing[(uint16_t)handle];
            __atomic_store_n(&entry->Type,0,__ATOMIC_RELEASE);
            const uintptr_t attr_addr=wine_gdi_memory.attrs+(dc-wine_gdi_memory.dc)*sizeof(DC_ATTR);
            const DC_ATTR dead={0};
            if (guest_can_access(attr_addr,sizeof(dead),WRITE)) guest_write(attr_addr,&dead,sizeof(dead));
            entry->UserPointer=0;
            dc->handle=dc->bitmap=0;
            ok=1;
        }
    }
    wine_gdi_unlock();
    return ok;
}

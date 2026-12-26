#include "memory.h"
#include "vm-usage.h"

#define EXPORT(n) __attribute__((export_name(n)))
#define ACCESS_VIOLATION 0xc0000005u

static int has_access(uintptr_t,size_t,unsigned);
void lock_guest_atomic(void);
void unlock_guest_atomic(void);
#ifdef EXECUTE_PULMU_CPU
void pulmu_lock_word(uintptr_t host);
void pulmu_unlock_word(uintptr_t host);
EXPORT("lockAtomic") void lock_atomic(uintptr_t host) { pulmu_lock_word(host); }
EXPORT("unlockAtomic") void unlock_atomic(uintptr_t host) { pulmu_unlock_word(host); }
#else
EXPORT("lockAtomic") void lock_atomic(uintptr_t host) { (void)host; lock_guest_atomic(); }
EXPORT("unlockAtomic") void unlock_atomic(uintptr_t host) { (void)host; unlock_guest_atomic(); }
#endif
EXPORT("guestCas128") int guest_cas128(uintptr_t dest, uint64_t high, uint64_t low, uintptr_t expected) {
    uint64_t *value = guest_span(dest,0,16,READ|WRITE);
    uint64_t compare[2];
    guest_read(compare,expected,sizeof(compare));
    if (!has_access(expected,sizeof(compare),WRITE)) guest_fault(expected,WRITE);
    lock_guest_atomic();
    int equal = value[0] == compare[0] && value[1] == compare[1];
    if (equal) { value[0] = low; value[1] = high; }
    else {
        compare[0]=value[0];
        compare[1]=value[1];
        guest_write(expected,compare,sizeof(compare));
    }
    unlock_guest_atomic();
    return equal;
}

/* Runs under the process mapping writer lock. Free runs are kept in address order
 * so a PE image or a single commit can obtain contiguous frames. */
struct run { size_t bytes; struct run *next; };
static struct run *available;

void vm_release_frames(void *memory, size_t bytes) {
    struct run *r = memory, **link = &available, *prev = NULL;
    while (*link && (uintptr_t)*link < (uintptr_t)r) { prev = *link; link = &prev->next; }
    /* Coalescing an untouched image must not fault in every page just
     * to write a temporary free-list link that is immediately discarded. */
    if (prev && (char *)prev + prev->bytes == (char *)r) {
        prev->bytes += bytes;
        r=prev;
    } else {
        r->bytes = bytes;
        r->next = *link;
        *link = r;
    }
    if (r->next && (char *)r + r->bytes == (char *)r->next) {
        r->bytes += r->next->bytes;
        r->next = r->next->next;
    }
}
static void *take_frames(size_t bytes,size_t overwritten) {
    struct run **link = &available;
    struct run *tail = NULL;
    while (*link && (*link)->bytes < bytes) {
        tail = *link;
        link = &tail->next;
    }
    void *memory;
    if (*link) {
        struct run saved = **link;
        memory = *link;
        if (saved.bytes == bytes) *link = saved.next;
        else {
            *link = (struct run *)((char *)memory+bytes);
            **link = (struct run){saved.bytes-bytes,saved.next};
        }
        if (bytes>overwritten) __builtin_memset((char *)memory+overwritten,0,bytes-overwritten);
    } else {
        /* Growing shared memory interrupts workers using this buffer. Amortize
         * small commits over 1 MiB. Near the limit try the exact size, then
         * extend any spare frames at the end for a contiguous allocation. */
        size_t need = (bytes+65535)/65536;
        size_t blocks = need < 16 ? 16 : need;
        size_t page = __builtin_wasm_memory_grow(0,blocks);
        if (page == SIZE_MAX && blocks > need) {
            blocks = need;
            page = __builtin_wasm_memory_grow(0,blocks);
        }
        if (page == SIZE_MAX) {
            if (!tail || (uintptr_t)tail+tail->bytes != __builtin_wasm_memory_size(0)*65536) return NULL;
            blocks = (bytes-tail->bytes+65535)/65536;
            if (blocks >= need) return NULL;
            page = __builtin_wasm_memory_grow(0,blocks);
            if (page == SIZE_MAX) return NULL;
            vm_release_frames((void *)(page*65536),blocks*65536);
            if (tail->bytes < bytes) return NULL;
            return take_frames(bytes,overwritten);
        }
        memory = (void *)(page*65536);
        if (blocks*65536 > bytes) vm_release_frames((char *)memory+bytes,blocks*65536-bytes);
    }
    /* memory.grow supplies zero-filled pages. */
    return memory;
}

void *vm_frames(size_t bytes) { return take_frames(bytes,0); }

static _Alignas(PAGE) uint64_t root[512];
enum { IMAGE_PAGES=VM_IMAGE_GROUP/PAGE };
struct image_chunk { struct vm_image *image; unsigned offset; int busy; };
struct leaf {
    uint64_t entries[512];
    uint8_t protection[512], page_flags[512];
    struct image_chunk images[512/IMAGE_PAGES];
};
enum { VM_BORROWED=1, VM_RESIDENT=2, VM_PRIVATE_COMMIT=4, VM_WRITE_WATCH=8, VM_LOCKED=16 };
enum { PTE_DIRTY=0x80, PTE_SECTION=0x100, PTE_IMAGE=0x200 };
static struct vm_usage usage;
_Static_assert(sizeof(struct leaf) <= 2*PAGE, "page-table leaf storage");
uintptr_t vm_root(void) { return (uintptr_t)root; }
static void *physical(uint64_t entry) { return (void *)((entry >> 10) << 12); }
static uint64_t encode(void *ptr) { return ((uintptr_t)ptr >> 12) << 10; }

static struct leaf *lookup(uintptr_t va, int create) {
    if (va >= VA_LIMIT) return NULL;
    uint64_t *table = root;
    for (unsigned shift = 39; shift >= 21; shift -= 9) {
        uint64_t *entry = &table[(va >> shift) & 511];
        if (!*entry) {
            if (!create) return NULL;
            void *node = vm_frames(shift == 21 ? 2*PAGE : PAGE);
            if (!node) return NULL;
            *entry = encode(node) | 1;
        }
        table = physical(*entry);
    }
    return (struct leaf *)table;
}
uint8_t *vm_protections(uintptr_t slab) {
    struct leaf *leaf = lookup(slab << 21,0);
    return leaf ? leaf->protection : NULL;
}
static uint64_t *pte(uintptr_t va) {
    struct leaf *leaf = lookup(va,0);
    return leaf ? &leaf->entries[(va >> 12)&511] : NULL;
}

#ifdef EXECUTE_PULMU_CPU
/* A 4 MiB index for the low 4 GiB of a WoW64 process. A nonzero
 * entry is the host frame number of a private, resident, ordinary
 * read/write page. The mapping writer owns this table. CPUs only
 * dereference entries while holding the exclusive mapping lease.
 * Never admit a write-watch page, even after its first write. */
static uint32_t *low_pages;

EXPORT("pulmuLowPages") uintptr_t pulmu_low_pages(void)
{
    return (uintptr_t)__atomic_load_n(&low_pages,__ATOMIC_ACQUIRE);
}

static uint32_t low_frame(uint64_t state,unsigned flags)
{
    const unsigned mask=PTE_IMAGE|PTE_SECTION|PTE_DIRTY|((EXEC|READ|WRITE)<<1);
    if ((state>>10)>UINT32_MAX ||
        (state&mask)!=(PTE_DIRTY|((READ|WRITE)<<1)) ||
        (flags&(VM_BORROWED|VM_WRITE_WATCH|VM_RESIDENT))!=VM_RESIDENT)
        return 0;
    return (uint32_t)(state>>10);
}

EXPORT("pulmuPrepareLowPages") void pulmu_prepare_low_pages(void)
{
    if (pulmu_low_pages()) return;
    begin_mapping();
    if (!low_pages) {
        uint32_t *table=vm_frames((1u<<20)*sizeof(*table));
        if (table) {
            for (unsigned slab=0;slab<2048;++slab) {
                struct leaf *leaf=lookup((uintptr_t)slab<<21,0);
                if (!leaf) continue;
                for (unsigned i=0;i<512;++i)
                    table[slab*512+i]=low_frame(leaf->entries[i],leaf->page_flags[i]);
            }
            __atomic_store_n(&low_pages,table,__ATOMIC_RELEASE);
        }
    }
    end_mapping();
}

/* A PE mapping already owns contiguous frames for every section. Leave
 * complete 64 KiB groups untouched until one of their pages is used. The
 * broker holds an immutable snapshot across all the process's workers.
 * The mapping writer exclusively owns group membership and references. */
struct vm_image {
    size_t refs;
    unsigned handle;
};
__attribute__((import_module("browser"), import_name("pinImage")))
extern void pin_image(unsigned handle, int acquire);
__attribute__((import_module("browser"), import_name("fillImage")))
extern void fill_image(unsigned handle, unsigned offset, void *dest, unsigned size);

__attribute__((import_module("browser"), import_name("captureImage")))
extern unsigned capture_image(unsigned file, unsigned length, int executable,
                              unsigned *handle, unsigned *headers);
unsigned vm_capture_image(unsigned file, size_t length, int executable, unsigned *handle, unsigned *headers)
{
    if (length<=VM_IMAGE_GROUP || length>UINT32_MAX) return 0;
    return capture_image(file,length,executable,handle,headers);
}

void vm_read_image(struct vm_image *image, unsigned offset, void *dest, unsigned size)
{
    fill_image(image->handle,offset,dest,size);
}

struct vm_image *vm_adopt_image(unsigned handle)
{
    if (!handle) return NULL;
    struct vm_image *image=vm_frames(PAGE);
    if (image) *image=(struct vm_image){1,handle};
    else pin_image(handle,0);
    return image;
}

struct vm_image *vm_open_image(unsigned handle)
{
    if (handle) pin_image(handle,1);
    return vm_adopt_image(handle);
}

void vm_close_image(struct vm_image *image)
{
    if (image && !--image->refs) {
        pin_image(image->handle,0);
        vm_release_frames(image,PAGE);
    }
}

void vm_defer_image(struct vm_image *image, uintptr_t va, unsigned offset, size_t bytes)
{
    const size_t group=VM_IMAGE_GROUP;
    if (!image || (va|bytes)&(group-1)) __builtin_trap();
    for (size_t n=0; n<bytes; n+=group) {
        struct leaf *leaf=lookup(va+n,0);
        unsigned first=((va+n)>>12)&511;
        struct image_chunk *chunk=&leaf->images[first/IMAGE_PAGES];
        if (chunk->image) __builtin_trap();
        *chunk=(struct image_chunk){image,offset+n,0};
        ++image->refs;
        for (unsigned j=0;j<IMAGE_PAGES;++j)
            leaf->entries[first+j]|=PTE_IMAGE;
        if (low_pages && va+n<=UINT32_MAX)
            __builtin_memset(low_pages+((va+n)>>12),0,IMAGE_PAGES*sizeof(*low_pages));
    }
}

/* Reader leases keep the frames stable across the synchronous request.
 * Publish completion only after the entire group is initialized. A write
 * to a just-published page must never be overwritten by a second reader. */
static __attribute__((noinline)) void page_in(uintptr_t va)
{
    struct leaf *leaf=lookup(va,0);
    unsigned first=((va>>12)&511)&~(IMAGE_PAGES-1);
    struct image_chunk *chunk=&leaf->images[first/IMAGE_PAGES];
    while (__atomic_exchange_n(&chunk->busy,1,__ATOMIC_ACQUIRE))
        __builtin_wasm_memory_atomic_wait32(&chunk->busy,1,-1);
    uint64_t *p=leaf->entries+first;
    uint64_t state=__atomic_load_n(p,__ATOMIC_RELAXED);
    if (state&PTE_IMAGE) {
        fill_image(chunk->image->handle,chunk->offset,physical(state),VM_IMAGE_GROUP);
        for (unsigned j=0;j<IMAGE_PAGES;++j)
            __atomic_fetch_and(p+j,~(uint64_t)PTE_IMAGE,__ATOMIC_RELEASE);
    }
    __atomic_store_n(&chunk->busy,0,__ATOMIC_RELEASE);
    __builtin_wasm_memory_atomic_notify(&chunk->busy,1);
}

/* On a partial decommit materialize the survivors before returning any
 * frames. A complete group can simply discard the mapping without I/O. */
static void detach_image(struct leaf *leaf,unsigned idx,uintptr_t pos,uintptr_t end)
{
    struct image_chunk *chunk=&leaf->images[idx/IMAGE_PAGES];
    if (!chunk->image) return;
    if ((idx%IMAGE_PAGES || end-pos<VM_IMAGE_GROUP) && (leaf->entries[idx]&PTE_IMAGE))
        page_in(pos);
    vm_close_image(chunk->image);
    chunk->image=NULL;
}
#else
unsigned vm_capture_image(unsigned file, size_t length, int executable, unsigned *handle, unsigned *headers)
{
    (void)file; (void)length; (void)executable; (void)handle; (void)headers;
    return 0;
}
struct vm_image *vm_adopt_image(unsigned handle) { (void)handle; return NULL; }
void vm_read_image(struct vm_image *image, unsigned offset, void *dest, unsigned size)
{
    (void)image; (void)offset; (void)dest; (void)size;
    __builtin_trap();
}
struct vm_image *vm_open_image(unsigned handle) { (void)handle; return NULL; }
void vm_close_image(struct vm_image *image) { (void)image; }
void vm_defer_image(struct vm_image *image, uintptr_t va, unsigned offset, size_t bytes)
{
    (void)image; (void)va; (void)offset; (void)bytes;
    __builtin_trap();
}
#endif

#ifdef EXECUTE_PULMU_CPU
/* The mapping writer invalidates cached data translations on every CPU.
 * Only executable mapping changes or code writes invalidate a fetch
 * snapshot. Sections always need a fresh lease. */
static uint64_t code_version;
static uint64_t code_mapping_version;
static uint64_t executable_sections;
/* Only the mapping writer changes these stamps. A collision can require
 * another byte comparison, never validate an unrelated executable page. */
static uint64_t executable_map_stamps[4096];

static unsigned executable_bucket(uint64_t va)
{
    return (unsigned)((va>>12)^(va>>24)^(va>>36))&4095;
}

EXPORT("pulmuEpoch") uint64_t pulmu_epoch(void)
{
    return __atomic_load_n(&code_version,__ATOMIC_ACQUIRE);
}

/* Private read-only instruction bytes proven by pulmu_code_current
 * cannot change under the same executable mappings. The process holds
 * a read lease for the full CPU invocation. Writes to RWX pages and
 * sections still advance code_version on their normal paths. */
EXPORT("pulmuMappingEpoch") uint64_t pulmu_mapping_epoch(void)
{
    return __atomic_load_n(&code_mapping_version,__ATOMIC_ACQUIRE);
}

/* Private linked regions can sample this aligned word in Memory64
 * without calling back into a host function while holding a stripe. */
EXPORT("pulmuEpochAddress") uintptr_t pulmu_epoch_address(void)
{
    return (uintptr_t)&code_version;
}

void pulmu_code_changed(void)
{
    __atomic_add_fetch(&code_version,1,__ATOMIC_RELEASE);
}

static void code_mapping(uint64_t va,uint64_t before,uint64_t after)
{
    const uint64_t execute=EXEC<<1;
    if (!((before|after)&execute)) return;
    if ((before&execute) && (before&PTE_SECTION)) --executable_sections;
    if ((after&execute) && (after&PTE_SECTION)) ++executable_sections;
    const uint64_t stamp=__atomic_add_fetch(&code_version,1,__ATOMIC_RELEASE);
    executable_map_stamps[executable_bucket(va)]=stamp;
    __atomic_store_n(&code_mapping_version,stamp,__ATOMIC_RELEASE);
}

/* The caller has a snapshot with execute permission at base from this
 * generation. Under the map read lease prove both the page and the fetch
 * suffix still immutable. Section views may have writable aliases.
 * Permission changes, writable code or uncertain mappings need a refetch. */
EXPORT("pulmuCodeCurrent") int pulmu_code_current(uint64_t base,uint64_t epoch)
{
    if ((base&(PAGE-1)) || base>=VA_LIMIT || epoch>pulmu_epoch()) return 0;
    for (unsigned n=0;n<2;n++) {
        const uint64_t va=base+n*PAGE;
        if (va>=VA_LIMIT) return 0;
        if (executable_map_stamps[executable_bucket(va)]>epoch) return 0;
        uint64_t *entry=pte(va);
        uint64_t state=entry ? __atomic_load_n(entry,__ATOMIC_ACQUIRE) : 0;
        if (state&(EXEC<<1)) {
            if (state&((WRITE<<1)|PTE_SECTION)) return 0;
        } else if (!n) return 0;
    }
    return 1;
}

static int may_write_code(uint64_t state)
{
    /* Two section views may share frames with different virtual addresses
     * and permissions. Treat stores through either mapping conservatively. */
    return (state&(EXEC<<1)) || ((state&PTE_SECTION) && executable_sections);
}

/* Called under the process mapping lease. Ask the outer Windows fault
 * handler to process write-watch, stack growth and inaccessible pages. */
uint64_t pulmu_page_lookup(uint64_t va,unsigned access)
{
    uint64_t *p=pte(va);
    const uint64_t state=p ? __atomic_load_n(p,__ATOMIC_ACQUIRE) : 0;
    if (!p || ((state>>1)&access)!=access ||
        ((access&WRITE) && !(state&PTE_DIRTY))) return UINT64_MAX;
    if (state&PTE_IMAGE) page_in(va);
    /* The same PTE certifies both rights. A clean write-watch page must
     * still fault on its first write. Never cache section or code aliases. */
    unsigned flags=((state&PTE_SECTION) ? PULMU_SECTION : 0) |
                   (may_write_code(state) ? PULMU_CODE : 0);
    if (!flags) flags=(unsigned)(state>>1)&((state&PTE_DIRTY) ? READ|WRITE : READ);
    return (uintptr_t)physical(state) | flags;
}
#endif
void *vm_host(uintptr_t va) {
    uint64_t *p = pte(va);
    uint64_t state=p ? __atomic_load_n(p,__ATOMIC_ACQUIRE) : 0;
#ifdef EXECUTE_PULMU_CPU
    if (state&PTE_IMAGE) page_in(va);
#endif
    return state ? (char *)physical(state)+(va%PAGE) : NULL;
}
static void clear_table(uint64_t *,unsigned,uintptr_t,uintptr_t,int);

static int prepare_frames(uintptr_t va,size_t size,int contiguous,size_t overwritten) {
    uintptr_t end=va+size;
    if (va>=VA_LIMIT || size>VA_LIMIT-va)
        return 0;
    /* Even if every existing Wasm page could back this range, a single
     * commit larger than linear memory needs at least this much growth. */
    size_t current = __builtin_wasm_memory_size(0) * 65536;
    if (!contiguous && size > current) {
        size_t blocks = (size-current+65535)/65536;
        size_t start = __builtin_wasm_memory_grow(0,blocks);
        if (start == SIZE_MAX) return 0;
        vm_release_frames((void *)(start*65536),blocks*65536);
    }
    for (uintptr_t pos=va; pos<end;) {
        if (!lookup(pos,1)) goto failed;
        uintptr_t next=((pos>>21)+1)<<21;
        pos=next<end ? next : end;
    }
    for (uintptr_t pos=va; pos<end;) {
        if (*pte(pos)) { pos+=PAGE; continue; }
        uintptr_t first=pos;
        do { pos+=PAGE; } while (pos<end && !*pte(pos));
        while (first<pos) {
            size_t bytes=pos-first;
            if (!contiguous && available) {
                size_t largest = 0;
                for (struct run *r=available; r && largest<bytes; r=r->next)
                    if (r->bytes > largest) largest=r->bytes;
                if (largest < bytes) bytes=largest;
            }
            uint8_t *frames;
            size_t skip=first-va<overwritten ? overwritten-(first-va) : 0;
            while (!(frames=take_frames(bytes,skip<bytes ? skip : bytes))) {
                if (contiguous || bytes==PAGE) goto failed;
                bytes=((bytes/PAGE+1)/2)*PAGE;
            }
            for (size_t i=0; i<bytes; i+=PAGE)
                *pte(first+i)=encode(frames+i);
            first+=bytes;
        }
    }
    return 1;
failed:
    clear_table(root,39,va,end,1);
    return 0;
}
int vm_prepare(uintptr_t va,size_t size) { return prepare_frames(va,size,0,0); }
int vm_prepare_contiguous(uintptr_t va,size_t size) { return prepare_frames(va,size,1,0); }
/* Only the private PE loader may leave the file prefix uninitialized.
 * Before releasing its writer lease it supplies those bytes, installs a
 * faulting image group, or discards the entire view on failure. */
int vm_prepare_image(uintptr_t va,size_t size,size_t raw)
{
    return raw<=size && prepare_frames(va,size,1,raw);
}
/* Area already belongs to the caller's locked view. The section owns these
 * frames; clearing a borrowed PTE must not release their backing. */
int vm_attach_frames(uintptr_t va, void *frames, size_t size)
{
    if (!size || va>=VA_LIMIT || size>VA_LIMIT-va || va%PAGE || size%PAGE) return 0;
    uintptr_t end=va+size;
    for (uintptr_t pos=va; pos<end;) {
        if (!lookup(pos,1)) {
            clear_table(root,39,va,end,1);
            return 0;
        }
        uintptr_t next=((pos>>21)+1)<<21;
        pos=next<end ? next : end;
    }
    for (size_t off=0; off<size; off+=PAGE) {
        uintptr_t pos=va+off;
        struct leaf *leaf=lookup(pos,0);
        unsigned i=(pos>>12)&511;
        if (leaf->entries[i]) __builtin_trap();
        leaf->entries[i]=encode((char *)frames+off);
        leaf->page_flags[i]=VM_BORROWED;
    }
    return 1;
}
static void account_page(struct leaf *leaf,unsigned index,unsigned flags)
{
    const unsigned before=leaf->page_flags[index];
    if ((before^flags)&VM_RESIDENT) {
        if (flags&VM_RESIDENT) {
            usage.resident+=PAGE;
            if (usage.resident>usage.peak_resident) usage.peak_resident=usage.resident;
        } else usage.resident-=PAGE;
    }
    if ((before^flags)&VM_PRIVATE_COMMIT) {
        if (flags&VM_PRIVATE_COMMIT) {
            usage.private_commit+=PAGE;
            if (usage.private_commit>usage.peak_private_commit) usage.peak_private_commit=usage.private_commit;
        } else usage.private_commit-=PAGE;
    }
    leaf->page_flags[index]=flags;
}

struct vm_usage current_vm_usage(void)
{
    begin_mapping();
    const struct vm_usage current=usage;
    end_mapping();
    return current;
}

EXPORT("queryGuestVmUsage") uint32_t query_guest_vm_usage(uintptr_t output)
{
    begin_mapping();
    const int writable=guest_can_access(output,sizeof(usage),WRITE);
    if (writable) guest_write(output,&usage,sizeof(usage));
    end_mapping();
    return writable ? 0 : ACCESS_VIOLATION;
}

void vm_install(uintptr_t va, unsigned prot, unsigned rights, int committed, int private_view, int write_watch) {
    struct leaf *leaf=lookup(va,0);
    unsigned idx=(va>>12)&511;
    uint64_t frame=leaf->entries[idx] & (~UINT64_C(1023)|PTE_IMAGE);
    if (!frame) __builtin_trap();
    unsigned flags=leaf->page_flags[idx]&VM_BORROWED;
    if (committed)
        flags|=VM_RESIDENT|(private_view ? VM_PRIVATE_COMMIT : 0)|(leaf->page_flags[idx]&VM_LOCKED);
    unsigned dirty=PTE_DIRTY;
    if (write_watch && committed) {
        /* The emulator faults on D=0 for a write while leaving W available
         * for permission checks. Keep prior writes across protection changes. */
        dirty=(leaf->page_flags[idx]&VM_WRITE_WATCH) ? leaf->entries[idx]&PTE_DIRTY : 0;
        flags|=VM_WRITE_WATCH;
    }
    account_page(leaf,idx,flags);
    const uint64_t updated=frame | (rights ? 0x51 | (rights<<1) : 0) |
        ((flags&VM_BORROWED) ? PTE_SECTION : 0) |
        ((rights || (flags&VM_WRITE_WATCH)) ? dirty : 0);
#ifdef EXECUTE_PULMU_CPU
    code_mapping(va,leaf->entries[idx],updated);
    if (low_pages && va<=UINT32_MAX) low_pages[va>>12]=low_frame(updated,flags);
#endif
    leaf->entries[idx]=updated;
    leaf->protection[idx]=prot;
}

int mark_guest_write_watch(uintptr_t va)
{
    struct leaf *leaf=lookup(va,0);
    const unsigned index=(va>>12)&511;
    if (!leaf || !(leaf->page_flags[index]&VM_WRITE_WATCH)) return 0;
    uint64_t *entry=&leaf->entries[index];
    const uint64_t state=__atomic_load_n(entry,__ATOMIC_RELAXED);
    if (!(state & (WRITE<<1))) return 0;
    /* Mapping readers can race to mark the page. Reset holds the writer lock. */
    if (!(state&PTE_DIRTY)) __atomic_fetch_or(entry,PTE_DIRTY,__ATOMIC_RELAXED);
    return 1;
}

/* The mapping writer lock keeps these page-table entries stable. A
 * decommit or unmap drops the lock automatically, like write-watch state. */
int guest_page_locked(uintptr_t va)
{
    struct leaf *leaf=lookup(va,0);
    return leaf && (leaf->page_flags[(va>>12)&511]&VM_LOCKED);
}

void set_guest_page_lock(uintptr_t va,int lock)
{
    struct leaf *leaf=lookup(va,0);
    if (lock) leaf->page_flags[(va>>12)&511]|=VM_LOCKED;
    else leaf->page_flags[(va>>12)&511]&=~VM_LOCKED;
}

int guest_write_watch_dirty(uintptr_t va)
{
    struct leaf *leaf=lookup(va,0);
    const unsigned index=(va>>12)&511;
    return leaf && (leaf->page_flags[index]&VM_WRITE_WATCH) && (leaf->entries[index]&PTE_DIRTY);
}

void clear_guest_write_watch(uintptr_t start,uintptr_t end)
{
    for (uintptr_t va=start;va<end;va+=PAGE) {
        struct leaf *leaf=lookup(va,0);
        const unsigned index=(va>>12)&511;
        if (leaf && (leaf->page_flags[index]&VM_WRITE_WATCH)) leaf->entries[index]&=~(uint64_t)PTE_DIRTY;
    }
    if (start<end) invalidate_pages(start,end);
}
static void clear_table(uint64_t *table,unsigned shift,uintptr_t pos,uintptr_t end,int pending_only) {
    while (pos < end) {
        uintptr_t next=((pos>>shift)+1)<<shift;
        if (next>end) next=end;
        unsigned idx=(pos>>shift)&511;
        if (table[idx]) {
            void *child=physical(table[idx]);
            if (shift==12 && (!pending_only || !((struct leaf *)table)->protection[idx])) {
                struct leaf *leaf=(struct leaf *)table;
#ifdef EXECUTE_PULMU_CPU
                detach_image(leaf,idx,pos,end);
#endif
                leaf->protection[idx]=0;
                if (!(leaf->page_flags[idx]&VM_BORROWED)) vm_release_frames(child,PAGE);
                account_page(leaf,idx,0);
#ifdef EXECUTE_PULMU_CPU
                code_mapping(pos,table[idx],0);
                if (low_pages && pos<=UINT32_MAX) low_pages[pos>>12]=0;
#endif
                table[idx]=0;
            } else if (shift>12) {
                clear_table(child,shift-9,pos,next,pending_only);
                uint64_t *entries=child;
                unsigned i=0;
                while (i<512 && !entries[i]) ++i;
                if (i==512) { vm_release_frames(child,shift==21 ? 2*PAGE : PAGE); table[idx]=0; }
            }
        }
        pos=next;
    }
}
void vm_clear(uintptr_t va,size_t size) { clear_table(root,39,va,va+size,0); }
static int has_access(uintptr_t va,size_t bytes,unsigned rights) {
    if (!bytes || va>=VA_LIMIT || bytes>VA_LIMIT-va) return 0;
    uintptr_t last=(va+bytes-1)/PAGE;
    for (uintptr_t page=va/PAGE; page<=last; ++page) {
        uint64_t *e=pte(page*PAGE);
        if (!e || ((__atomic_load_n(e,__ATOMIC_RELAXED)>>1)&rights)!=rights) return 0;
    }
    return 1;
}
static inline uint8_t *access_page(uint64_t va,unsigned access,int *section) {
    uint64_t *e=pte(va);
    uint64_t state=e ? __atomic_load_n(e,__ATOMIC_ACQUIRE) : 0;
    if (!e || ((state>>1)&access)!=access) guest_fault(va,access);
#ifdef EXECUTE_PULMU_CPU
    if (state&PTE_IMAGE) page_in(va);
#endif
    if (access&WRITE) {
#ifdef EXECUTE_PULMU_CPU
        if (may_write_code(state)) pulmu_code_changed();
#endif
        if (!(state&PTE_DIRTY)) mark_guest_write_watch(va);
        if (section) *section=!!(state&PTE_SECTION);
        else if (state&PTE_SECTION) section_access((uintptr_t)physical(state)/PAGE,SECTION_NATIVE_WRITE);
    }
    return (uint8_t *)physical(state)+va%PAGE;
}
uint8_t *translate(uint64_t va,unsigned access) {
    return access_page(va,access,NULL);
}

/* These operations finish before the pointer can escape. Publish the page
 * after the store so the broker can consume its bit without losing a write
 * that races an IPC handoff. Pointers returned by translate stay tracked. */
static inline void copy_chunk(uintptr_t va,const void *src,size_t size) {
    int section;
    uint8_t *out=access_page(va,WRITE,&section);
    __builtin_memmove(out,src,size);
    if (section) section_access((uintptr_t)out/PAGE,SECTION_STORED);
}
static inline void fill_chunk(uintptr_t va,int value,size_t size) {
    int section;
    uint8_t *out=access_page(va,WRITE,&section);
    __builtin_memset(out,value,size);
    if (section) section_access((uintptr_t)out/PAGE,SECTION_STORED);
}
uint32_t nt_memory_call(unsigned op, uint64_t process, uint64_t ap, uint64_t a3,
                        uint64_t a4, uint64_t a5, uint64_t a6) {
    int allocating=op==VM_ALLOC || op==VM_GUEST_ALLOC;
    uintptr_t sp=allocating ? a4 : a3;
    if (!has_access(ap,8,READ|WRITE) || !has_access(sp,8,READ|WRITE) ||
        (op==VM_PROTECT && !has_access(a5,4,WRITE))) return ACCESS_VIOLATION;
    uintptr_t addr, size;
    guest_read(&addr,ap,8);
    guest_read(&size,sp,8);
    unsigned old=~0u;
    unsigned status=(process && process<=UINT32_MAX ? child_memory_call : wine_vm_call)
        (op,process,&addr,&size,a3,allocating ? a5 : a4,allocating ? a6 : a4,&old);
    /* Wine may return PAGE_NOACCESS through old even when protection fails.
     * A successful call may also have revoked write access to its own outputs. */
    if (!status) {
        if (!has_access(ap,8,WRITE) || !has_access(sp,8,WRITE)) return ACCESS_VIOLATION;
        guest_write(ap,&addr,8);
        guest_write(sp,&size,8);
    }
    if (op==VM_PROTECT && old!=~0u) {
        if (!has_access(a5,4,WRITE)) return ACCESS_VIOLATION;
        guest_write(a5,&old,4);
    }
    return status;
}

int guest_can_access(uintptr_t va,size_t size,unsigned rights) {
    return has_access(va,size,rights);
}
EXPORT("guestCanRead") int guest_can_read(uintptr_t va,size_t size) {
    return guest_can_access(va,size,READ);
}
EXPORT("guestCanWrite") int guest_can_write(uintptr_t va,size_t size) {
    return guest_can_access(va,size,WRITE);
}
/* All pages must meet both masks. The static unwinder holds map exclusion. */
EXPORT("executeUnwindGuestRange")
int execute_unwind_guest_range(uintptr_t va,size_t size,unsigned want,unsigned deny)
{
    if (!size || va>=VA_LIMIT || size>VA_LIMIT-va || (want|deny)>7) return 0;
    const uintptr_t last=(va+size-1)&~(uintptr_t)(PAGE-1);
    for (uintptr_t page=va&~(uintptr_t)(PAGE-1);;page+=PAGE) {
        const uint64_t *entry=pte(page);
        uint64_t state=entry ? __atomic_load_n(entry,__ATOMIC_RELAXED) : 0;
        if (!state) return 0;
        unsigned rights=(state>>1)&7;
        if ((rights&want)!=want || (rights&deny)) return 0;
        if (page==last) return 1;
    }
}
static void validate(uintptr_t va,size_t size,unsigned access) {
    if (size && !has_access(va,size,access)) guest_fault(va,access);
}
static size_t chunk(uintptr_t va,size_t left) {
    size_t remain = PAGE-va%PAGE;
    return remain < left ? remain : left;
}
void guest_read(void *out,uintptr_t va,size_t size) {
    if (size && va<VA_LIMIT && size<=PAGE-va%PAGE) {
        __builtin_memcpy(out,translate(va,READ),size);
        return;
    }
    validate(va,size,READ);
    for (size_t n; size; va+=n,size-=n) {
        n=chunk(va,size);
        __builtin_memcpy(out,vm_host(va),n);
        out=(char *)out+n;
    }
}
void guest_write(uintptr_t va,const void *in,size_t size) {
    if (size && va<VA_LIMIT && size<=PAGE-va%PAGE) {
        copy_chunk(va,in,size);
        return;
    }
    validate(va,size,WRITE);
    for (size_t n; size; va+=n,size-=n) {
        n=chunk(va,size);
        copy_chunk(va,in,n);
        in=(const char *)in+n;
    }
}
EXPORT("gather") uint64_t gather(uintptr_t addr,uintptr_t off,unsigned width) {
    uint64_t value=0;
    if (addr+off<addr || width>8) guest_fault(addr,READ);
    guest_read(&value,addr+off,width);
    return value;
}
EXPORT("scatter") void scatter(uintptr_t addr,uintptr_t off,unsigned width,uint64_t value) {
    if (addr+off<addr || width>8) guest_fault(addr,WRITE);
    guest_write(addr+off,&value,width);
}
/* Optional zero-copy view under the mapping read lease. Never dirty a
 * write-watch page speculatively or cross a non-contiguous mapping. */
void *guest_linear(uintptr_t va,size_t size,unsigned access) {
    if (!size || va>=VA_LIMIT || size>VA_LIMIT-va) return NULL;
    uintptr_t start=va-va%PAGE,base=0;
    uint64_t required=(access<<1) | ((access&WRITE)?PTE_DIRTY:0);
    for (uintptr_t at=start;at<va+size;at+=PAGE) {
        uint64_t *e=pte(at);
        if (!e) return NULL;
        uint64_t state=__atomic_load_n(e,__ATOMIC_ACQUIRE);
        if ((state&required)!=required) return NULL;
        uintptr_t host=(uintptr_t)physical(state);
#ifdef EXECUTE_PULMU_CPU
        if (state&PTE_IMAGE) page_in(at);
        if ((access&WRITE) && may_write_code(state)) pulmu_code_changed();
#endif
        if ((access&WRITE) && (state&PTE_SECTION)) section_access(host/PAGE,SECTION_NATIVE_WRITE);
        if (at==start) base=host;
        else if (host!=base+(at-start)) return NULL;
    }
    return (void *)(base+va%PAGE);
}
/* The browser copies immediately under the current mapping lease. */
EXPORT("linearRead") uintptr_t linear_read(uintptr_t va,size_t size) {
    return (uintptr_t)guest_linear(va,size,READ);
}
EXPORT("linearCode") uintptr_t linear_code(uintptr_t va,size_t size) {
    return (uintptr_t)guest_linear(va,size,EXEC);
}
EXPORT("guestSpan") void *guest_span(uintptr_t address,uintptr_t offset,size_t size,unsigned access) {
    uintptr_t va=address+offset;
    if (va>=address && size && size<=PAGE-va%PAGE) return translate(va,access);
    if (va<address || !has_access(va,size,access)) guest_fault(va,access);
    uint8_t *first=vm_host(va);
    for (size_t n=PAGE-va%PAGE; n<size; n+=PAGE)
        if (vm_host(va+n)!=first+n) guest_fault(va+n,access);
    if (size && (access&WRITE)) {
        translate(va,WRITE);
        for (size_t n=PAGE-va%PAGE; n<size; n+=PAGE) translate(va+n,WRITE);
    }
    return first;
}
EXPORT("memset") uintptr_t heap_memset(uintptr_t va,int value,size_t size) {
    if (size && va<VA_LIMIT && size<=PAGE-va%PAGE) {
        fill_chunk(va,value,size);
        return va;
    }
    validate(va,size,WRITE);
    for (size_t i=0,n; i<size; i+=n) {
        n=chunk(va+i,size-i);
        fill_chunk(va+i,value,n);
    }
    return va;
}
EXPORT("NtAllocateVirtualMemory") unsigned heap_nt_alloc(uintptr_t process, uintptr_t address,
        uintptr_t zero_bits, uintptr_t size, unsigned flags, unsigned protection) {
    return nt_memory_call(VM_ALLOC, process, address, zero_bits, size, flags, protection);
}
EXPORT("NtFreeVirtualMemory") unsigned heap_nt_free(uintptr_t process, uintptr_t address,
        uintptr_t size, unsigned flags) {
    return nt_memory_call(VM_FREE, process, address, size, flags, 0, 0);
}

EXPORT("NtProtectVirtualMemory") unsigned wine_protect(uintptr_t process, uintptr_t address,
        uintptr_t size, unsigned prot, uintptr_t old) {
    return nt_memory_call(VM_PROTECT, process, address, size, prot, old, 0);
}
EXPORT("memcpy") uintptr_t guest_memcpy(uintptr_t dst, uintptr_t src, size_t size) {
    if (size && size<=PAGE-dst%PAGE && size<=PAGE-src%PAGE) {
        const void *source=translate(src,READ);
        copy_chunk(dst,source,size);
        return dst;
    }
    validate(dst,size,WRITE);
    validate(src,size,READ);
    for (size_t i=0,n; i<size; i+=n) {
        n=chunk(dst+i,chunk(src+i,size-i));
        copy_chunk(dst+i,vm_host(src+i),n);
    }
    return dst;
}

/* The image loader fixes up read-only IATs before any guest thread runs. */
__attribute__((export_name("bindI386Slot"))) void bind_i386_slot(uintptr_t va,uint32_t address)
{
    uint8_t *bytes[4];
    for (unsigned i=0;i<4;++i) bytes[i]=translate(va+i,READ);
    for (unsigned i=0;i<4;++i) *bytes[i]=(uint8_t)(address>>(8*i));
}

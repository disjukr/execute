/* The PE32 PEB and TEB are visible to generated machine code. Use the same
 * 32-bit slots for API calls and for code that addresses them through FS. */
struct tls_bitmap32 {
    ULONG count;
    ULONG *bits;
};
struct tls_peb32 {
    BYTE prefix[0x40];
    struct tls_bitmap32 *TlsBitmap;
    ULONG TlsBitmapBits[2];
    BYTE pad[0x150-0x4c];
    struct tls_bitmap32 *TlsExpansionBitmap;
    ULONG TlsExpansionBitmapBits[32];
};
struct tls_teb32 {
    BYTE prefix[0x30];
    struct tls_peb32 *Peb;
    BYTE pad[0xe10-0x34];
    void *TlsSlots[TLS_MINIMUM_AVAILABLE];
    BYTE reserved[0xf94-0xf10];
    void **TlsExpansionSlots;
};
_Static_assert(offsetof(struct tls_peb32,TlsExpansionBitmapBits)==0x154,"PEB32 TLS bitmaps");
_Static_assert(offsetof(struct tls_teb32,TlsExpansionSlots)==0xf94,"TEB32 TLS slots");

static struct tls_teb32 *tls_teb(void)
{
    return (struct tls_teb32 *)__readfsdword(0x18);
}

static void init_tls_slots(void)
{
    static struct tls_bitmap32 slots, more;
    struct tls_peb32 *peb=tls_teb()->Peb;
    slots=(struct tls_bitmap32){TLS_MINIMUM_AVAILABLE,peb->TlsBitmapBits};
    more=(struct tls_bitmap32){8*sizeof(peb->TlsExpansionBitmapBits),peb->TlsExpansionBitmapBits};
    peb->TlsBitmap=&slots;
    peb->TlsExpansionBitmap=&more;
    slots.bits[0]=1; /* ntdll reserves the first slot. */
}

/* Wine only requests single bits here, while holding the process lock. */
static DWORD tls_alloc_slot(struct tls_bitmap32 *map, DWORD first)
{
    for (DWORD i=first; i<map->count; i++) {
        ULONG mask=1u<<(i%32);
        if (!(map->bits[i/32]&mask)) {
            map->bits[i/32]|=mask;
            return i;
        }
    }
    return TLS_OUT_OF_INDEXES;
}

static BOOL tls_allocated(struct tls_bitmap32 *map, DWORD i)
{
    return i<map->count && !!(map->bits[i/32] & (1u<<(i%32)));
}

static void tls_clear(struct tls_bitmap32 *map, DWORD i)
{
    map->bits[i/32]&=~(1u<<(i%32));
}

static void zero_tls_slot(DWORD index)
{
    for (struct tls_thread *t=tls_threads; t; t=t->next) {
        struct tls_teb32 *teb=t->teb;
        if (index<TLS_MINIMUM_AVAILABLE) teb->TlsSlots[index]=NULL;
        else if (teb->TlsExpansionSlots) teb->TlsExpansionSlots[index-TLS_MINIMUM_AVAILABLE]=NULL;
    }
}

#define RtlAcquirePebLock() AcquireSRWLockExclusive(&tls_lock)
#define RtlReleasePebLock() ReleaseSRWLockExclusive(&tls_lock)
#define RtlFindClearBitsAndSet(map,n,i) tls_alloc_slot(map,i)
#define RtlClearBits(map,i,n) tls_clear(map,i)
#define RtlAreBitsSet(map,i,n) tls_allocated(map,i)
#include "wine-dynamic-tls32.inc"
#undef RtlAcquirePebLock
#undef RtlReleasePebLock
#undef RtlFindClearBitsAndSet
#undef RtlClearBits
#undef RtlAreBitsSet

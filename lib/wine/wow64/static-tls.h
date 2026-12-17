/* SPDX-License-Identifier: MIT */
/* Static PE TLS is separate from TlsAlloc. MSVC uses FS:[2c] and the
 * image's _tls_index directly, so the slot array must stay at a stable
 * address even when a different thread calls LoadLibrary. */
#define STATIC_TLS_SLOTS 1024
struct tls_thread {
    struct tls_thread *next;
    struct tls_teb32 *teb;
    void *slots[STATIC_TLS_SLOTS];
};
struct tls_image {
    DWORD base;
    IMAGE_TLS_DIRECTORY32 dir;
};
static struct tls_thread *tls_threads;
static struct tls_image tls_images[STATIC_TLS_SLOTS];
static DWORD tls_count;
static SRWLOCK tls_lock=SRWLOCK_INIT;

static void *tls_copy(const IMAGE_TLS_DIRECTORY32 *dir)
{
    DWORD length=dir->EndAddressOfRawData-dir->StartAddressOfRawData;
    DWORD align=(dir->Characteristics>>20)&15;
    DWORD mask=align ? (1u<<(align-1))-1 : 0;
    DWORD size=length+dir->SizeOfZeroFill;
    if (size>MAXDWORD-mask-sizeof(void *)) return NULL;
    BYTE *block=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size+mask+sizeof(void *));
    if (!block) return NULL;
    BYTE *data=(BYTE *)(((DWORD)(block+sizeof(void *))+mask)&~mask);
    ((void **)data)[-1]=block;
    const BYTE *src=(BYTE *)dir->StartAddressOfRawData;
    for (DWORD i=0;i<length;i++) data[i]=src[i];
    return data;
}

static void tls_free(void **ptr)
{
    if (*ptr) HeapFree(GetProcessHeap(),0,((void **)*ptr)[-1]);
    *ptr=NULL;
}

static BOOL tls_thread_init(void)
{
    struct tls_thread *t=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*t));
    if (!t) return FALSE;
    AcquireSRWLockExclusive(&tls_lock);
    for (DWORD i=0;i<tls_count;i++) {
        if (!tls_images[i].base || (t->slots[i]=tls_copy(&tls_images[i].dir))) continue;
        while (i) tls_free(&t->slots[--i]);
        ReleaseSRWLockExclusive(&tls_lock);
        HeapFree(GetProcessHeap(),0,t);
        return FALSE;
    }
    t->teb=(struct tls_teb32 *)__readfsdword(0x18);
    t->next=tls_threads;
    tls_threads=t;
    __writefsdword(0x2c,(DWORD)t->slots);
    ReleaseSRWLockExclusive(&tls_lock);
    return TRUE;
}

static void tls_thread_exit(void)
{
    void **slots=(void **)__readfsdword(0x2c);
    AcquireSRWLockExclusive(&tls_lock);
    struct tls_thread **p=&tls_threads;
    while (*p && (*p)->slots!=slots) p=&(*p)->next;
    if (*p) {
        struct tls_thread *t=*p;
        *p=t->next;
        __writefsdword(0x2c,0);
        for (DWORD i=0;i<tls_count;i++) tls_free(&t->slots[i]);
        HeapFree(GetProcessHeap(),0,t);
    }
    ReleaseSRWLockExclusive(&tls_lock);
    void *expansion=(void *)__readfsdword(0xf94);
    __writefsdword(0xf94,0);
    if (expansion) HeapFree(GetProcessHeap(),0,expansion);
}

static BOOL tls_register_images(void)
{
    DWORD base=0;
    IMAGE_TLS_DIRECTORY32 dir;
    while ((base=GuestModule(WOW_MODULE_TLS_NEXT,base,(DWORD)&dir,0))) {
        AcquireSRWLockExclusive(&tls_lock);
        DWORD slot=tls_count;
        for (DWORD i=0;i<tls_count;i++) {
            if (tls_images[i].base==base) { slot=i; break; }
            if (!tls_images[i].base) slot=i;
        }
        if (slot==STATIC_TLS_SLOTS) { ReleaseSRWLockExclusive(&tls_lock); return FALSE; }
        if (!tls_images[slot].base) {
            for (struct tls_thread *t=tls_threads;t;t=t->next) {
                if ((t->slots[slot]=tls_copy(&dir))) continue;
                for (t=tls_threads;t;t=t->next) tls_free(&t->slots[slot]);
                ReleaseSRWLockExclusive(&tls_lock);
                return FALSE;
            }
            *(DWORD *)dir.AddressOfIndex=slot;
            tls_images[slot]=(struct tls_image){base,dir};
            if (slot==tls_count) tls_count++;
        }
        ReleaseSRWLockExclusive(&tls_lock);
    }
    return TRUE;
}

static void tls_unregister_image(DWORD base)
{
    AcquireSRWLockExclusive(&tls_lock);
    for (DWORD i=0;i<tls_count;i++) {
        if (tls_images[i].base!=base) continue;
        for (struct tls_thread *t=tls_threads;t;t=t->next) tls_free(&t->slots[i]);
        tls_images[i].base=0;
        while (tls_count && !tls_images[tls_count-1].base) tls_count--;
        break;
    }
    ReleaseSRWLockExclusive(&tls_lock);
}

static void tls_callbacks(DWORD base,DWORD reason,void *reserved)
{
    PIMAGE_TLS_CALLBACK callback;
    for (DWORD i=0;(callback=(PIMAGE_TLS_CALLBACK)GuestModule(WOW_MODULE_TLS_CALLBACK,base,i,0));i++)
        callback((void *)base,reason,reserved);
}

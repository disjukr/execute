#include <windows.h>
#include <stddef.h>

struct rtl_heap_parameters {
    ULONG length;
    SIZE_T segment_reserve,segment_commit,decommit_free,decommit_total,maximum_alloc,virtual_threshold;
    SIZE_T initial_commit,initial_reserve;
    void *commit_routine;
    SIZE_T reserved[2];
};
_Static_assert(sizeof(struct rtl_heap_parameters)==0x60,"AMD64 parameters");
_Static_assert(offsetof(struct rtl_heap_parameters,initial_commit)==0x38,"AMD64 initial commit");
_Static_assert(offsetof(struct rtl_heap_parameters,initial_reserve)==0x40,"AMD64 initial reserve");

static BOOL inside_section_heap_view(const BYTE *base,const BYTE *block,SIZE_T size)
{
    const SIZE_T section_size=0x4000;
    return (UINT_PTR)block>=(UINT_PTR)base && size<=section_size &&
        (UINT_PTR)block-(UINT_PTR)base<=section_size-size;
}

static void check_section_rtl_heap(void)
{
    const SIZE_T section_size=0x4000;
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    HANDLE (WINAPI *create)(ULONG,void *,SIZE_T,SIZE_T,void *,struct rtl_heap_parameters *)=
        (void *)GetProcAddress(ntdll,"RtlCreateHeap");
    void *(WINAPI *allocate)(HANDLE,ULONG,SIZE_T)=(void *)GetProcAddress(ntdll,"RtlAllocateHeap");
    void *(WINAPI *reallocate)(HANDLE,ULONG,void *,SIZE_T)=(void *)GetProcAddress(ntdll,"RtlReAllocateHeap");
    SIZE_T (WINAPI *size)(HANDLE,ULONG,const void *)=(void *)GetProcAddress(ntdll,"RtlSizeHeap");
    BOOLEAN (WINAPI *free_block)(HANDLE,ULONG,void *)=(void *)GetProcAddress(ntdll,"RtlFreeHeap");
    HANDLE (WINAPI *destroy)(HANDLE)=(void *)GetProcAddress(ntdll,"RtlDestroyHeap");
    if (!create || !allocate || !reallocate || !size || !free_block || !destroy) ExitProcess(730);

    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,(DWORD)section_size,NULL);
    if (!section) ExitProcess(731);
    BYTE *base=MapViewOfFile(section,FILE_MAP_WRITE,0,0,section_size);
    BYTE *alias=MapViewOfFile(section,FILE_MAP_WRITE,0,0,section_size);
    if (!base || !alias || base==alias) ExitProcess(732);
    volatile BYTE *mirror=alias;
    struct rtl_heap_parameters params={.length=sizeof(params),
        .initial_commit=section_size,.initial_reserve=section_size};
    if (create(HEAP_NO_SERIALIZE,base+1,0,0,NULL,&params)) ExitProcess(733);
    params.initial_commit=params.initial_reserve=section_size+0x1000;
    if (create(HEAP_NO_SERIALIZE,base,0,0,NULL,&params)) ExitProcess(734);
    params.initial_commit=params.initial_reserve=section_size;

    HANDLE heap=create(HEAP_NO_SERIALIZE,base,0,0,NULL,&params);
    if (!heap) ExitProcess(735);
    DWORD old_protection=0;
    if (create(HEAP_NO_SERIALIZE,base,0,0,NULL,&params) ||
        create(HEAP_NO_SERIALIZE,alias,0,0,NULL,&params) ||
        UnmapViewOfFile(base) || VirtualProtect(base,section_size,PAGE_READONLY,&old_protection))
        ExitProcess(736);
    BYTE *block=allocate(heap,HEAP_ZERO_MEMORY,256);
    BYTE *neighbor=allocate(heap,0,256);
    if (!inside_section_heap_view(base,block,256) || !inside_section_heap_view(base,neighbor,256) || block==neighbor ||
        size(heap,0,block)!=256 || allocate(heap,0,section_size))
        ExitProcess(737);
    for (SIZE_T i=0;i<256;++i) if (block[i]) ExitProcess(738);
    SIZE_T offset=(UINT_PTR)block-(UINT_PTR)base;
    block[0]=0x35;
    block[255]=0xa7;
    if (mirror[offset]!=0x35 || mirror[offset+255]!=0xa7) ExitProcess(739);
    mirror[offset]=0x69;
    if (*(volatile BYTE *)block!=0x69 || reallocate(heap,0,block,section_size) ||
        size(heap,0,block)!=256 || *(volatile BYTE *)block!=0x69)
        ExitProcess(740);

    BYTE *grown=reallocate(heap,HEAP_ZERO_MEMORY,block,736);
    if (!inside_section_heap_view(base,grown,736) || size(heap,0,grown)!=736 ||
        grown[0]!=0x69 || grown[255]!=0xa7 || grown[256] || grown[735])
        ExitProcess(741);
    offset=(UINT_PTR)grown-(UINT_PTR)base;
    grown[735]=0x42;
    if (mirror[offset+735]!=0x42 || !free_block(heap,0,neighbor) ||
        !free_block(heap,0,grown) || destroy(heap))
        ExitProcess(742);

    /* The caller can reuse the mapped section regardless of its old bytes. */
    for (SIZE_T i=0;i<section_size;++i) mirror[i]=0xa5;
    heap=create(HEAP_NO_SERIALIZE,base,0,0,NULL,&params);
    if (!heap) ExitProcess(743);
    block=allocate(heap,HEAP_ZERO_MEMORY,64);
    if (!inside_section_heap_view(base,block,64) || size(heap,0,block)!=64 ||
        block[0] || block[63] || !free_block(heap,0,block) || destroy(heap))
        ExitProcess(744);

    /* Destroying the heap does not own or drop the caller's section views. */
    base[section_size-1]=0x5b;
    if (mirror[section_size-1]!=0x5b || !UnmapViewOfFile(base) ||
        mirror[section_size-1]!=0x5b || !UnmapViewOfFile(alias) ||
        !CloseHandle(section) || !FreeLibrary(ntdll))
        ExitProcess(745);
}

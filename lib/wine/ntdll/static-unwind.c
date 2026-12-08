/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included in the pinned Wine loader translation unit. Holds the loader
 * section while using its exact image index; the caller owns map exclusion. */
#include "../../process/static-unwind.h"

extern BOOL executeUnwindGuestRange(ULONG_PTR, SIZE_T, unsigned, unsigned);
#define SEH_READ 1u
#define SEH_WRITE 2u
#define SEH_EXEC 4u
#define SEH_MAX_FUNCTIONS 65536u
#define SEH_MAX_SECTIONS 96u

struct seh_image
{
    ULONG_PTR base;
    ULONG size;
    const IMAGE_SECTION_HEADER *sections;
    ULONG count;
    IMAGE_DATA_DIRECTORY table;
};

static BOOL seh_image_range(const struct seh_image *image, ULONG rva, ULONG len,
                            unsigned need, unsigned deny)
{
    return len && rva <= image->size && len <= image->size - rva &&
           executeUnwindGuestRange(image->base + rva,len,need,deny);
}

/* The max end describes the containing section, not a personality scope size. */
static ULONG seh_section(const struct seh_image *image, ULONG rva, ULONG len, BOOL code)
{
    const DWORD need=IMAGE_SCN_MEM_READ | (code ? IMAGE_SCN_MEM_EXECUTE : 0);
    const DWORD deny=IMAGE_SCN_MEM_WRITE | (code ? 0 : IMAGE_SCN_MEM_EXECUTE);
    ULONG end=0;
    if (!seh_image_range(image,rva,len,SEH_READ | (code ? SEH_EXEC : 0),
                         SEH_WRITE | (code ? 0 : SEH_EXEC))) return 0;
    for (unsigned i=0;i<image->count;++i)
    {
        const IMAGE_SECTION_HEADER *s=&image->sections[i];
        ULONG start=s->VirtualAddress, size=s->Misc.VirtualSize;
        if (start>image->size || size>image->size-start) return 0;
        if (rva<start || rva-start>size || len>size-(rva-start)) continue;
        if (end || (s->Characteristics&need)!=need || (s->Characteristics&deny)) return 0;
        end=start+size;
    }
    return end;
}

static NTSTATUS seh_image_view(const LDR_DATA_TABLE_ENTRY *module, struct seh_image *image)
{
    image->base=(ULONG_PTR)module->DllBase;
    image->size=module->SizeOfImage;
    if (!seh_image_range(image,0,sizeof(IMAGE_DOS_HEADER),SEH_READ,SEH_WRITE|SEH_EXEC))
        return STATUS_BAD_FUNCTION_TABLE;
    const IMAGE_DOS_HEADER *dos=(const void *)image->base;
    if (dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<(LONG)sizeof(*dos) ||
        !seh_image_range(image,dos->e_lfanew,sizeof(IMAGE_NT_HEADERS64),SEH_READ,SEH_WRITE|SEH_EXEC))
        return STATUS_BAD_FUNCTION_TABLE;
    const IMAGE_NT_HEADERS64 *nt=(const void *)(image->base+dos->e_lfanew);
    if (nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader!=sizeof(nt->OptionalHeader) ||
        nt->OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_EXCEPTION ||
        nt->OptionalHeader.SizeOfImage!=image->size) return STATUS_BAD_FUNCTION_TABLE;
    image->sections=IMAGE_FIRST_SECTION(nt);
    image->count=nt->FileHeader.NumberOfSections;
    unsigned sections_rva=(ULONG_PTR)image->sections-image->base;
    unsigned headers=nt->OptionalHeader.SizeOfHeaders;
    if (!image->count || image->count>SEH_MAX_SECTIONS || sections_rva>headers ||
        image->count*sizeof(IMAGE_SECTION_HEADER)>headers-sections_rva ||
        !seh_image_range(image,sections_rva,image->count*sizeof(IMAGE_SECTION_HEADER),
                         SEH_READ,SEH_WRITE|SEH_EXEC)) return STATUS_BAD_FUNCTION_TABLE;
    image->table=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    return STATUS_SUCCESS;
}

static BOOL seh_nonvolatile_gpr(unsigned reg)
{
    return reg==3 || reg==5 || reg==6 || reg==7 || reg>=12;
}

/* Prove this PC cannot enter the pinned epilogue recognizer's tail-jump
 * (which may invoke a dynamic lookup callback). Conservative ambiguity
 * rejection includes real epilogues and unclassified instruction starts. */
static BOOL seh_non_epilogue(const struct seh_image *image, ULONG pc, ULONG end)
{
    const BYTE *code=(const void *)(image->base+pc);
    unsigned op=code[0];
    if ((op&0xf0)==0x40)
    {
        if (end-pc<2) return FALSE;
        unsigned rex=op;
        op=code[1];
        if ((rex&0xf8)==0x48 && (op==0x81 || op==0x83 || op==0x8d)) return FALSE;
    }
    return (op<0x58 || op>0x5f) && op!=0xc2 && op!=0xc3 && op!=0xe9 &&
           op!=0xeb && op!=0xf3 && op!=0xff;
}

static NTSTATUS seh_validate_codes(const BYTE *info, ULONG_PTR stack_size)
{
    ULONG prolog=info[1], count=info[2], prior=prolog;
    ULONG_PTR total=0;
    for (unsigned i=0;i<count;)
    {
        const BYTE *code=info+4+2*i;
        unsigned off=code[0], op=code[1]&15, reg=code[1]>>4, slots=1;
        ULONG amount=0;
        if (!off || off>prior) return STATUS_BAD_FUNCTION_TABLE;
        prior=off;
        switch (op)
        {
        case 0: /* UWOP_PUSH_NONVOL */
            if (!seh_nonvolatile_gpr(reg)) return STATUS_BAD_FUNCTION_TABLE;
            amount=8;
            break;
        case 1: /* UWOP_ALLOC_LARGE */
            if (reg>1) return STATUS_BAD_FUNCTION_TABLE;
            slots=2+reg;
            if (count-i<slots) return STATUS_BAD_FUNCTION_TABLE;
            amount=(ULONG)code[2] | ((ULONG)code[3]<<8);
            if (reg) amount|=((ULONG)code[4]<<16) | ((ULONG)code[5]<<24);
            else amount*=8;
            if (!amount || (amount&7)) return STATUS_BAD_FUNCTION_TABLE;
            break;
        case 2: /* UWOP_ALLOC_SMALL */
            amount=(reg+1)*8;
            break;
        default:
            return STATUS_NOT_SUPPORTED;
        }
        if (amount>stack_size-total) return STATUS_BAD_STACK;
        total+=amount;
        i+=slots;
    }
    return STATUS_SUCCESS;
}

struct seh_entered_root
{
    ULONG_PTR entry, return_slot, return_pc;
};

static NTSTATUS seh_step_locked(CONTEXT *ctx, ULONG_PTR low, ULONG_PTR high,
                                struct execute_static_unwind_result_v1 *result,
                                const struct seh_entered_root *root, BOOL *at_root)
{
    LDR_DATA_TABLE_ENTRY *module;
    ULONG_PTR pc=ctx->Rip, sp=ctx->Rsp, frame=0;
    struct seh_image image;
    void *data=NULL;
    PEXCEPTION_ROUTINE handler=NULL;
    NTSTATUS status;
    if ((ctx->ContextFlags&CONTEXT_CONTROL)!=CONTEXT_CONTROL || !pc)
        return STATUS_INVALID_PARAMETER;
    if ((sp&7) || sp<low || sp>=high || high-sp<8) return STATUS_BAD_STACK;
    if (LdrFindEntryForAddress((const void *)pc,&module)) return STATUS_NOT_FOUND;
    if ((status=seh_image_view(module,&image))) return status;
    if (pc<image.base || pc-image.base>=image.size) return STATUS_BAD_FUNCTION_TABLE;
    if (!image.table.VirtualAddress && !image.table.Size) return STATUS_NOT_FOUND;
    if ((image.table.VirtualAddress&3) || image.table.Size%sizeof(RUNTIME_FUNCTION) ||
        !seh_section(&image,image.table.VirtualAddress,image.table.Size,FALSE))
        return STATUS_BAD_FUNCTION_TABLE;
    const ULONG count=image.table.Size/sizeof(RUNTIME_FUNCTION);
    if (count>SEH_MAX_FUNCTIONS) return STATUS_NOT_SUPPORTED;

    const RUNTIME_FUNCTION *table=(const void *)(image.base+image.table.VirtualAddress);
    const RUNTIME_FUNCTION *selected=NULL;
    ULONG prior=0, rva=pc-image.base;
    for (ULONG i=0;i<count;++i)
    {
        const RUNTIME_FUNCTION *f=&table[i];
        if (f->BeginAddress<prior || f->BeginAddress>=f->EndAddress ||
            f->EndAddress>image.size) return STATUS_BAD_FUNCTION_TABLE;
        if (rva>=f->BeginAddress && rva<f->EndAddress) selected=f;
        prior=f->EndAddress;
    }
    if (!selected) return STATUS_NOT_FOUND; /* Not equivalent to end of stack. */

    RUNTIME_FUNCTION function=*selected;
    if (!seh_section(&image,function.BeginAddress,function.EndAddress-function.BeginAddress,TRUE))
        return STATUS_BAD_FUNCTION_TABLE;
    if (function.UnwindData&3) return STATUS_NOT_SUPPORTED;
    if (!seh_section(&image,function.UnwindData,4,FALSE)) return STATUS_BAD_FUNCTION_TABLE;
    const BYTE *info=(const void *)(image.base+function.UnwindData);
    unsigned version=info[0]&7, flags=info[0]>>3, prolog=info[1];
    if (version!=1 || info[3] || flags&~(UNW_FLAG_EHANDLER|UNW_FLAG_UHANDLER))
        return STATUS_NOT_SUPPORTED;
    if (prolog>function.EndAddress-function.BeginAddress) return STATUS_BAD_FUNCTION_TABLE;
    BOOL in_prolog=rva-function.BeginAddress<prolog;
    if (!in_prolog && info[2] && !seh_non_epilogue(&image,rva,function.EndAddress))
        return STATUS_NOT_SUPPORTED;
    unsigned codes_end=4+((info[2]+1)&~1)*2;
    unsigned width=codes_end+(flags ? 4 : 0);
    ULONG end=seh_section(&image,function.UnwindData,width,FALSE);
    if (!end) return STATUS_BAD_FUNCTION_TABLE;
    if ((status=seh_validate_codes(info,high-sp))) return status;
    ULONG handler_rva=0;
    if (flags)
    {
        const BYTE *raw=info+codes_end;
        handler_rva=(ULONG)raw[0] | ((ULONG)raw[1]<<8) | ((ULONG)raw[2]<<16) | ((ULONG)raw[3]<<24);
        if (!handler_rva || !seh_section(&image,handler_rva,1,TRUE))
            return STATUS_BAD_FUNCTION_TABLE;
    }

    status=execute_seh_bounded_wine_step(image.base,pc,&function,ctx,&data,&frame,
                                         &low,&high,&handler);
    if (status) return status;
    if (ctx->Rsp<=sp || ctx->Rsp>high || (ctx->Rsp&7) || frame<low || frame>=high)
        return STATUS_BAD_STACK;
    if (root && ctx->Rip==root->return_pc)
    {
        /* The synthetic gate is also used to return from nested callbacks.
         * Only the original entry's real Win64 return slot and registered
         * function may prove completion of this search. Never follow a gate. */
        if (root->entry<image.base || root->entry-image.base<function.BeginAddress ||
            root->entry-image.base>=function.EndAddress ||
            ctx->Rsp!=root->return_slot+sizeof(ULONG64))
            return STATUS_NOT_SUPPORTED;
        *at_root=TRUE;
    }
    else if (!ctx->Rip || LdrFindEntryForAddress((const void *)ctx->Rip,&module) ||
             !executeUnwindGuestRange(ctx->Rip,1,SEH_EXEC,SEH_WRITE))
        return STATUS_NOT_SUPPORTED;
    if (!in_prolog && (flags&UNW_FLAG_EHANDLER))
    {
        if ((ULONG_PTR)handler!=image.base+handler_rva ||
            data!=(const void *)(image.base+function.UnwindData+width))
            return STATUS_BAD_FUNCTION_TABLE;
    }
    else if (handler || data) return STATUS_BAD_FUNCTION_TABLE;
    if (data && (!seh_section(&image,(ULONG_PTR)data-image.base,1,FALSE) ||
                 (ULONG_PTR)data>=image.base+end)) return STATUS_BAD_FUNCTION_TABLE;
    *result=(struct execute_static_unwind_result_v1){
        image.base,pc,(ULONG_PTR)selected,frame,(ULONG_PTR)handler,(ULONG_PTR)data,
        data ? image.base+end : 0,image.size
    };
    return STATUS_SUCCESS;
}

/* Transactional: commit the copied guest CONTEXT and snapshot only on success.
 * No waits while the core owns exclusive mapping, and no callback under either
 * lock. The caller must re-attest a snapshot before any later callback use. */
NTSTATUS execute_seh_unwind_static_v1(CONTEXT *context,
    struct execute_static_unwind_result_v1 *result, ULONG_PTR low, ULONG_PTR high)
{
    CONTEXT copy=*context;
    struct execute_static_unwind_result_v1 snapshot;
    if (!RtlTryEnterCriticalSection(&loader_section)) return STATUS_RETRY;
    NTSTATUS status=seh_step_locked(&copy,low,high,&snapshot,NULL,NULL);
    RtlLeaveCriticalSection(&loader_section);
    if (!status)
    {
        *context=copy;
        *result=snapshot;
    }
    return status;
}


/* No callback runs under either lock. Failure never changes the output. A
 * handler candidate wins even when it belongs to the outermost guest frame. */
NTSTATUS execute_seh_search_static_v1(const CONTEXT *context,
    struct execute_static_search_result_v1 *result, ULONG_PTR low, ULONG_PTR high,
    ULONG_PTR root_entry, ULONG_PTR return_slot, ULONG_PTR return_pc)
{
    CONTEXT copy=*context;
    const struct seh_entered_root root={root_entry,return_slot,return_pc};
    struct execute_static_unwind_result_v1 frame;
    ULONG frames=0, action=0;
    NTSTATUS status=STATUS_NOT_SUPPORTED;
    if (!RtlTryEnterCriticalSection(&loader_section)) return STATUS_RETRY;
    while (frames<32)
    {
        BOOL at_root=FALSE;
        status=seh_step_locked(&copy,low,high,&frame,&root,&at_root);
        if (status) break;
        ++frames;
        if (frame.handler)
        {
            action=EXECUTE_STATIC_SEARCH_HANDLER;
            break;
        }
        if (at_root)
        {
            action=EXECUTE_STATIC_SEARCH_EXHAUSTED;
            break;
        }
    }
    RtlLeaveCriticalSection(&loader_section);
    if (action)
        *result=(struct execute_static_search_result_v1){action,frames,frame};
    return status ? status : action ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

/* Called inside the caller's map-exclusive region. The loader lock is never
 * waited on and is released before possibly entering guest code. */
BOOL execute_seh_filter_owned_v1(ULONG_PTR pc)
{
    LDR_DATA_TABLE_ENTRY *module;
    struct seh_image image;
    if (!RtlTryEnterCriticalSection(&loader_section)) return FALSE;
    BOOL owned=!LdrFindEntryForAddress((const void *)pc,&module) &&
               !seh_image_view(module,&image) && pc>=image.base && pc-image.base<image.size &&
               seh_section(&image,pc-image.base,1,TRUE);
    RtlLeaveCriticalSection(&loader_section);
    return owned;
}

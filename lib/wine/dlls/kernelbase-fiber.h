/* AMD64 fibers run entirely inside the guest. The CPU resumes the PE
 * context saved by Wine, without suspending or replacing the host Worker.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "wine-fiber-context.inc"

static void CDECL start_fiber(void)
{
    struct fiber_data *fiber=NtCurrentTeb()->Tib.FiberData;
    fiber->start(fiber->param);
    ExitThread(1);
}

/* There is no host stack growth fault on this path. Commit the usable
 * stack up front, keeping an uncommitted page below its lower bound. */
static NTSTATUS allocate_fiber_stack(SIZE_T commit,SIZE_T reserve,INITIAL_TEB *stack)
{
    if (!reserve) {
        IMAGE_NT_HEADERS *nt=RtlImageNtHeader(NtCurrentTeb()->Peb->ImageBaseAddress);
        reserve=nt ? nt->OptionalHeader.SizeOfStackReserve : 0;
        if (!reserve) reserve=0x100000;
    }
    if (commit>reserve) reserve=commit;
    if (reserve>~(SIZE_T)0-0x10fff) return STATUS_NO_MEMORY;
    reserve=(reserve+0xffff)&~(SIZE_T)0xffff;
    BYTE *base=VirtualAlloc(NULL,reserve+0x1000,MEM_RESERVE,PAGE_READWRITE);
    if (!base) return STATUS_NO_MEMORY;
    if (!VirtualAlloc(base+0x1000,reserve,MEM_COMMIT,PAGE_READWRITE)) {
        VirtualFree(base,0,MEM_RELEASE);
        return STATUS_NO_MEMORY;
    }
    stack->DeallocationStack=base;
    stack->StackLimit=base+0x1000;
    stack->StackBase=base+0x1000+reserve;
    return STATUS_SUCCESS;
}

/* Wine's AMD64 assembly already saves the nonvolatile XMM registers.
 * FIBER_FLAG_FLOAT_SWITCH also preserves the floating point controls. */
static void save_fiber_controls(struct fiber_data *fiber)
{
    if (!(fiber->flags&FIBER_FLAG_FLOAT_SWITCH)) return;
    __asm__ volatile("stmxcsr %0" : "=m"(fiber->context.MxCsr));
    __asm__ volatile("fnstcw %0" : "=m"(fiber->context.FltSave.ControlWord));
}

static void restore_fiber_controls(const struct fiber_data *fiber)
{
    if (!(fiber->flags&FIBER_FLAG_FLOAT_SWITCH)) return;
    __asm__ volatile("ldmxcsr %0" : : "m"(fiber->context.MxCsr));
    __asm__ volatile("fldcw %0" : : "m"(fiber->context.FltSave.ControlWord));
}

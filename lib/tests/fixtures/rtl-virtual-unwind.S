.text
.globl virtual_probe
.globl virtual_probe_after_push
.globl virtual_probe_body
.globl virtual_probe_epilogue_adjust
.globl virtual_probe_handler
.seh_proc virtual_probe
virtual_probe:
    pushq %rbx
    .seh_pushreg %rbx
virtual_probe_after_push:
    subq $64, %rsp
    .seh_stackalloc 64
    movaps %xmm6, 32(%rsp)
    .seh_savexmm %xmm6, 32
    .seh_endprologue
virtual_probe_body:
    xorl %eax, %eax
    movaps 32(%rsp), %xmm6
virtual_probe_epilogue_adjust:
    addq $64, %rsp
    popq %rbx
    ret
    .seh_handler virtual_probe_handler, @except
    .seh_handlerdata
    .long 0x1234fedc
    .text
.seh_endproc

virtual_probe_handler:
    ud2 /* Virtual unwind returns its address, but must never invoke it. */

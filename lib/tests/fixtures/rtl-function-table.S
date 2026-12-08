.text
.globl unwind_probe
.seh_proc unwind_probe
unwind_probe:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    addq $40, %rsp
    ret
.seh_endproc

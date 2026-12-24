/* SPDX-License-Identifier: MIT */
#ifndef EXECUTE_CPU_H
#define EXECUTE_CPU_H

/* Windows process state is independent of the selected execution engine. */
#ifdef EXECUTE_PULMU_CPU
typedef struct {
    uint64_t gpr[16], rip, rflags, fs_base, gs_base;
    uint64_t xcr0, fpu_rip, fpu_rdp;
    uint16_t cs, ds, es, fs, gs, ss, fpu_cw, fpu_sw, fpu_tw, fpu_fop;
    uint32_t is_compat, mxcsr;
    uint64_t tls_base[1];
    uint32_t tls_limit[1], tls_flags[1];
    unsigned char st[8][16], ymm[16][32];
} process_regs;

typedef struct {
    unsigned access, insn;
    uint64_t addr;
} process_event;

typedef struct {
    uint64_t budget, icount;
    process_event ev;
    /* Architectural slots, stop reason, fault address, lock base and mask. */
    uint64_t frame[128];
    unsigned section_code;
    /* Non-executable private translations, protected by the mapping
     * read lease and invalidated on every change to the page table. */
    uint64_t page_tags[64], page_hosts[64], page_locks[64];
    /* Separate translations for the last builtin thunk and gate.
     * Their bytes and the loader binding are still checked on every use. */
    uint64_t leaf_tags[2], leaf_hosts[2];
} process_cpu;
#define PROCESS_CPU_SIZE sizeof(process_cpu)

enum { CPU_BUDGET=0, CPU_SYSCALL=1, CPU_FAULT=2, CPU_EXCEPTION=3, CPU_BREAKPOINT=4 };

static inline void cpu_init(process_cpu *p) { *p=(process_cpu){0}; }
static inline void cpu_load_segment(process_regs *r,unsigned index,uint16_t selector) {
    switch (index) {
    case 0: r->es=selector; break;
    case 1: r->cs=selector; r->is_compat=selector==0x23; break;
    case 2: r->ss=selector; break;
    case 3: r->ds=selector; break;
    case 4: r->fs=selector; r->fs_base=selector==0x63 ? r->tls_base[0] : 0; break;
    case 5: r->gs=selector; break;
    }
}
/* Drop every cached permission before reusing this CPU under a new
 * mapping. A zero tag grants no rights, even on virtual page zero. */
static inline void cpu_flush(process_cpu *p,uint64_t start,uint64_t end)
{
    (void)start; (void)end;
    __builtin_memset(p->page_tags,0,sizeof(p->page_tags));
    p->leaf_tags[0]=p->leaf_tags[1]=0;
}
static inline void cpu_set_root(process_cpu *p,uintptr_t root) { (void)root; cpu_flush(p,0,0); }
#else
#include "kw_emu.h"
typedef struct kw_x64_regs process_regs;
typedef struct kw_event process_event;
typedef struct kw_cpu process_cpu;
#define PROCESS_CPU_SIZE KW_CPU_SIZE
#define CPU_BUDGET KW_EV_BUDGET
#define CPU_SYSCALL KW_EV_SYSCALL
#define CPU_FAULT KW_EV_FAULT
#define CPU_BREAKPOINT KW_EV_BREAKPOINT
#define cpu_init kw_cpu_init
#define cpu_load_segment kw_x64_load_segment
#define cpu_set_root kw_set_pgd
#define cpu_flush kw_flush_tlb_range
#endif
#endif

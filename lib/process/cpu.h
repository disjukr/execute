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
    /* Private to this CPU while it owns the process map read lease. */
    uint64_t cached_pages;
    struct { uint64_t tag, host; } pages[64];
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
/* The data cache starts empty on each run. Executable snapshots are
 * validated separately through the epoch read by the dispatcher. */
static inline void cpu_set_root(process_cpu *p,uintptr_t root) { (void)p; (void)root; }
static inline void cpu_flush(process_cpu *p,uint64_t start,uint64_t end) { (void)p; (void)start; (void)end; }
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

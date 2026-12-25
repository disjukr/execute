/* SPDX-License-Identifier: MIT */
#ifndef EXECUTE_CPU_H
#define EXECUTE_CPU_H

/* Windows process state is independent of the selected execution engine. */
#ifdef EXECUTE_PULMU_CPU
/* The Windows register file is also the live execution frame. A host
 * callback can save the architectural context without saving private
 * address translations. RFLAGS is packed only for host consumers. */
typedef struct {
    union {
        uint64_t frame[128];
        struct {
            uint64_t gpr[16], rip, arithmetic[6], other_flags;
            uint64_t fs_base, gs_base;
            unsigned char xmm[16][16];
            uint64_t mxcsr, fpu_cw, fpu_sw, fpu_tw;
            uint64_t es, cs, ss, ds, fs, gs;
            uint64_t fpu_rip, fpu_rdp, fpu_fop, selectors;
            unsigned char st[8][16], ymm_high[16][16];
            uint64_t segment_bases[4], stop, fault, locks, lock_mask;
        };
    };
    uint64_t xcr0;
    uint32_t is_compat;
    uint64_t tls_base[1];
    uint32_t tls_limit[1], tls_flags[1];
} process_regs;

#define PULMU_SLOT(field, slot) _Static_assert(__builtin_offsetof(process_regs,field)==(slot)*8, "Pulmu frame: " #field)
PULMU_SLOT(gpr,0);
PULMU_SLOT(rip,16);
PULMU_SLOT(arithmetic,17);
PULMU_SLOT(other_flags,23);
PULMU_SLOT(fs_base,24);
PULMU_SLOT(xmm,26);
PULMU_SLOT(mxcsr,58);
PULMU_SLOT(fpu_tw,61);
PULMU_SLOT(es,62);
PULMU_SLOT(fs,66);
PULMU_SLOT(fpu_rip,68);
PULMU_SLOT(selectors,71);
PULMU_SLOT(st,72);
PULMU_SLOT(ymm_high,88);
PULMU_SLOT(segment_bases,120);
PULMU_SLOT(stop,124);
PULMU_SLOT(locks,126);
PULMU_SLOT(lock_mask,127);
PULMU_SLOT(xcr0,128);
#undef PULMU_SLOT

/* Host services need the packed flags only for thread contexts and
 * exception dispatch. Keep arithmetic flags split between calls. */
static inline uint64_t process_read_flags(const process_regs *r) {
    static const unsigned bits[6]={0,2,4,6,7,11};
    uint64_t value=r->other_flags;
    for (unsigned i=0;i<6;i++) value |= r->arithmetic[i]<<bits[i];
    return value;
}

static inline void process_write_flags(process_regs *r,uint64_t value) {
    static const unsigned bits[6]={0,2,4,6,7,11};
    for (unsigned i=0;i<6;i++) r->arithmetic[i]=(value>>bits[i])&1;
    r->other_flags=value&~UINT64_C(0x8d5);
}

typedef struct {
    unsigned access, insn;
    uint64_t addr;
} process_event;

typedef struct {
    uint64_t budget, icount;
    process_event ev;
    unsigned section_code;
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
/* Executable translations belong to the pooled CPU. Private data
 * translations follow the thread and check the mapping generation. */
static inline void cpu_flush(process_cpu *p,uint64_t start,uint64_t end)
{
    (void)start; (void)end;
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
static inline uint64_t process_read_flags(const process_regs *r) { return r->rflags; }
static inline void process_write_flags(process_regs *r,uint64_t value) { r->rflags=value; }
#endif
#endif

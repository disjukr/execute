// SPDX-License-Identifier: GPL-2.0-or-later
// Freestanding front end for Execute's kwemu. No Win32 process or loader.
#include "kw_emu.h"
#include <stdint.h>
#include <stddef.h>
#define OUT(name) __attribute__((export_name(name)))
#define PAGE 4096u
static _Alignas(32) unsigned char cpu_area[KW_CPU_SIZE];
#define cpu ((struct kw_cpu *)cpu_area)
static struct kw_x64_regs regs;
static _Alignas(PAGE) uint64_t tables[4][512];
static _Alignas(PAGE) unsigned char code[PAGE], data[PAGE];
static uint64_t versions[KW_SHARED_JIT_SLOTS];

__attribute__((import_module("thread"),import_name("callJit")))
extern uint64_t call_jit(unsigned, uint64_t, uint64_t, uint64_t, uint64_t);

uint64_t shared_jit_enter(unsigned index, uint64_t generation, uint64_t x,
                          uint64_t cpu_ptr, uint64_t irq, uint64_t left) {
    if (versions[index] != generation) return UINT64_MAX;
    return call_jit(index, x, cpu_ptr, irq, left);
}
static uint64_t pte(const void *address, uint64_t flags) {
    return ((uintptr_t)address >> 12 << 10) | flags;
}
OUT("setup") void setup(void) {
    kw_cpu_init(cpu);
    tables[0][0] = pte(tables[1], 1);
    tables[1][0] = pte(tables[2], 1);
    tables[2][0] = pte(tables[3], 1);
    tables[3][16] = pte(code, 1|2|8|16|64);
    tables[3][32] = pte(data, 1|2|4|16|64|128);
    kw_set_pgd(cpu, (uintptr_t)tables);
    kw_x64_load_segment(&regs, 1, 0x33);
    kw_x64_load_segment(&regs, 2, 0x2b);
    kw_x64_load_segment(&regs, 0, 0x2b);
    kw_x64_load_segment(&regs, 3, 0x2b);
    regs.mxcsr = 0x1f80;
    regs.fpu_cw = 0x037f;
    regs.fpu_tw = 0xffff;
    regs.xcr0 = 3;
}
OUT("reset") void reset(uint32_t pc, uint32_t n, uint64_t ax, uint64_t dx, uint32_t di) {
    regs.rip = pc;
    regs.rflags = 0x202;
    regs.gpr[0] = ax;
    regs.gpr[1] = n;
    regs.gpr[2] = dx;
    regs.gpr[7] = di;
}
OUT("run") uint32_t run(uint32_t count) {
    cpu->budget = count;
    return kw_x64_run(cpu, &regs);
}
OUT("install") void install(unsigned index, uint64_t generation) { versions[index] = generation; }
OUT("slots") unsigned slots(void) { return KW_SHARED_JIT_SLOTS; }
OUT("source") uint32_t source(void) { return (uintptr_t)code; }
OUT("data") uint32_t data_address(void) { return (uintptr_t)data; }
OUT("xmm") uint32_t xmm(void) { return (uintptr_t)regs.ymm; }
OUT("ax") uint64_t ax(void) { return regs.gpr[0]; }
OUT("cx") uint64_t cx(void) { return regs.gpr[1]; }
OUT("ip") uint64_t ip(void) { return regs.rip; }
OUT("remaining") uint64_t remaining(void) { return cpu->budget; }

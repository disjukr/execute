// SPDX-License-Identifier: GPL-2.0-or-later
//! Test-only kwemu interpreter. No imported system or guest services.
const std = @import("std");
const kw = @import("kw");

var machine: kw.Machine = undefined;
var pending: u32 = 0;

export fn init() *kw.state.Regs {
    machine = kw.Machine.init(std.heap.wasm_allocator, false) catch unreachable;
    machine.cpu.irq_pending = &pending;
    return &machine.regs;
}

export fn cpu() *kw.state.Cpu {
    return machine.cpu;
}

export fn irq() *u32 {
    return &pending;
}

export fn markEpoch() *u64 {
    return &kw.mmu.x64_mark_epoch.v;
}

export fn stripes() usize {
    return @intFromPtr(&kw.state.stripes16);
}

export fn pairLock() usize {
    return @intFromPtr(&kw.ctrl.pair_lock);
}

export fn ymmOffset() u32 {
    return @offsetOf(kw.state.Regs, "ymm");
}

export fn regsSize() u32 {
    return @sizeOf(kw.state.Regs);
}

export fn codeEpoch() *u64 {
    return &kw.mmu.x64_code_epoch.v;
}

export fn probe(va: u64, write: bool) bool {
    machine.cpu.probe(va, if (write) .write else .read) catch return false;
    return true;
}

export fn flush(va: u64) void {
    machine.cpu.flushRange(va, va + 4096);
}

export fn page(va: u64, permissions: u32) [*]u8 {
    const bytes = machine.mapPage(va, permissions);
    machine.cpu.flushRange(va, va + 4096);
    return bytes.ptr;
}

export fn interpret(budget: u32) u32 {
    machine.cpu.budget = budget;
    _ = kw.run.runRef(machine.cpu, &machine.regs);
    return @intCast(budget - machine.cpu.budget);
}

export fn event() u32 {
    return machine.cpu.ev.kind;
}

export fn fault() u64 {
    return machine.cpu.ev.addr;
}

export fn execute_section_access(_: *kw.state.Cpu, _: u64, _: u64, _: u32) void {}

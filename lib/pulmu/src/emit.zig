// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const kw = @import("kw");
const ir = @import("ir.zig");
const Graph = @import("graph.zig").Graph;
const Code = @import("wasm.zig").Code;
const Regs = kw.state.Regs;
const Cpu = kw.state.Cpu;
const Priv = @FieldType(Cpu, "priv");
const x64 = @offsetOf(Cpu, "priv") + @offsetOf(Priv, "x64");

// f(regs, cpu, live code, remaining instructions) -> retired instructions
const regs = 0;
const cpu = 1;
const code = 2;
const budget = 3;
const left = 4;
const entry = 5;
const resume_pc = 6;
const irq = 7;
const epoch = 8;
const cursor = 9;
const pred = 10;
const original_flags = 11;
const args = 12;
const temps = args + ir.slots;

fn poll(c: *Code) void {
    c.get(irq);
    c.mem(0x28, 2, 0);
    c.load(epoch, 0);
    c.load(cpu, x64 + @offsetOf(kw.state.Priv, "seen_epoch"));
    c.bytes("\x52\x72"); // i64.ne, i32.or
}

fn enter(c: *Code, g: Graph) void {
    c.get(budget);
    c.lit(g.blocks[0].count);
    c.byte(0x54); // lt_u
    c.load(regs, @offsetOf(Regs, "interrupt_shadow"));
    c.lit(0);
    c.bytes("\x52\x72");
    c.get(regs);
    c.mem(0x28, 2, @offsetOf(Regs, "is_compat"));
    c.byte(0x72);
    c.load(regs, @offsetOf(Regs, "rflags"));
    c.indexed(0x22, original_flags);
    c.lit(0x100); // single-step
    c.bytes("\x83\x50\x45\x72");
    c.rejectIf();
    c.load(cpu, @offsetOf(Cpu, "irq_pending"));
    c.indexed(0x22, irq);
    c.byte(0x50);
    c.bytes("\x04\x40");
    c.get(cpu);
    c.lit(@offsetOf(Cpu, "priv") + @offsetOf(Priv, "jit") + @offsetOf(@FieldType(Priv, "jit"), "zero"));
    c.byte(0x7c);
    c.set(irq);
    c.byte(0x0b);
    c.load(cpu, x64 + @offsetOf(kw.state.Priv, "epoch_ptr"));
    c.set(epoch);
    poll(c);
    c.rejectIf();
    c.load(regs, @offsetOf(Regs, "rip"));
    c.set(entry);
    c.get(entry);
    c.lit(4095);
    c.byte(0x83);
    c.lit(4096 - g.span.len);
    c.byte(0x56); // gt_u, the CPU validated one executable page
    c.rejectIf();

    // Compare the exact source bytes, including direct branch displacements.
    // Never read beyond the validated span, even in the final partial word.
    var pos: usize = 0;
    inline for (.{ 8, 4, 2, 1 }, .{ 0x29, 0x35, 0x33, 0x31 }) |n, op| {
        while (pos + n <= g.span.len) : (pos += n) {
            const T = std.meta.Int(.unsigned, n * 8);
            c.get(code);
            c.mem(op, 0, pos);
            c.lit(std.mem.readInt(T, g.span[pos..][0..n], .little));
            c.byte(0x52);
            c.rejectIf();
        }
    }
    c.get(budget);
    c.set(left);
    for (0..ir.slots) |i| {
        if (g.loads & ir.bit(i) == 0) continue;
        if (i < 16) {
            c.load(regs, i * 8);
        } else {
            c.get(original_flags);
            c.lit(ir.flag_bits[i - 16]);
            c.byte(0x88);
            c.lit(1);
            c.byte(0x83);
        }
        c.set(args + i);
    }
}

fn leave(c: *Code, g: Graph) void {
    c.get(regs);
    c.get(resume_pc);
    c.mem(0x37, 3, @offsetOf(Regs, "rip"));
    for (0..16) |i| {
        if (g.changed & ir.bit(i) == 0) continue;
        c.get(regs);
        c.get(args + i);
        c.mem(0x37, 3, i * 8);
    }
    var update: u64 = 0x10000; // RF clears on instruction execution.
    for (ir.flag_bits, 16..) |shift, i| {
        if (g.changed & ir.bit(i) != 0) update |= @as(u64, 1) << shift;
    }
    c.get(regs);
    c.get(original_flags);
    c.lit(~update);
    c.byte(0x83);
    for (ir.flag_bits, 16..) |shift, i| {
        if (g.changed & ir.bit(i) == 0) continue;
        c.get(args + i);
        c.lit(shift);
        c.bytes("\x86\x84");
    }
    c.mem(0x37, 3, @offsetOf(Regs, "rflags"));
    c.get(budget);
    c.get(left);
    c.bytes("\x7d\x0b");
}

fn get(c: *Code, b: *const ir.Block, r: ir.Ref) void {
    if (r < ir.slots) {
        c.get(args + r);
        return;
    }
    const n = b.nodes.items[r - ir.slots];
    switch (n.e.op) {
        .constant => c.lit(n.e.imm),
        .rip => c.get(entry),
        else => c.get(n.local),
    }
}

fn expressions(c: *Code, b: *const ir.Block, live: ir.Live) void {
    for (b.nodes.items) |n| {
        if (n.live != live) continue;
        const e = n.e;
        if (e.op == .constant or e.op == .rip) continue;
        get(c, b, e.a);
        if (e.b != ir.none) get(c, b, e.b);
        switch (e.op) {
            .constant, .rip => unreachable,
            .add => c.byte(0x7c),
            .sub => c.byte(0x7d),
            .and_ => c.byte(0x83),
            .or_ => c.byte(0x84),
            .xor => c.byte(0x85),
            .shl => c.byte(0x86),
            .shr => c.byte(0x88),
            .sar => c.byte(0x87),
            .eq => c.bytes("\x51\xad"),
            .lt => c.bytes("\x54\xad"),
            .popcnt => c.byte(0x7b),
            .extend8 => c.byte(0xc2),
            .extend16 => c.byte(0xc3),
            .extend32 => c.byte(0xc4),
            .select => {
                get(c, b, e.c);
                c.bytes("\xa7\x1b");
            },
        }
        c.set(n.local);
    }
}

// Parallel copy via the Wasm operand stack. No assignment can clobber
// another argument still needed by e.g. XCHG or a loop-carried recurrence.
fn transfer(c: *Code, b: *const ir.Block, mask: ir.Mask) void {
    const changed = b.changed & mask;
    for (b.state, 0..) |r, i| {
        if (changed & ir.bit(i) != 0) get(c, b, r);
    }
    var slot: usize = ir.slots;
    while (slot > 0) {
        slot -= 1;
        if (changed & ir.bit(slot) != 0) c.set(args + slot);
    }
}

fn choose(c: *Code, conditional: bool, yes: u64, no: u64) void {
    if (conditional and yes != no) {
        c.lit(yes);
        c.lit(no);
        c.get(pred);
        c.bytes("\xa7\x1b");
    } else c.lit(no);
}

fn branch(c: *Code, g: Graph, current: usize, target: u32, inner: usize, depth: usize) void {
    if (target == current) {
        c.indexed(0x0c, depth);
    } else if (target > current) {
        c.indexed(0x0c, target - current - 1 + inner + depth);
    } else {
        c.lit(target);
        c.set(cursor);
        c.indexed(0x0c, g.blocks.len - current - 1 + inner + depth);
    }
}

fn emitBlock(c: *Code, g: Graph, index: usize) void {
    const b = &g.blocks[index];
    const conditional = b.condition != ir.none;
    const no = g.index[b.next];
    const yes = if (conditional) g.index[b.taken] else no;
    const inner: usize = @intFromBool(no == index or yes == index);
    if (inner != 0) c.bytes("\x03\x40"); // direct self-loop
    const exit_depth = g.blocks.len - index + inner;
    expressions(c, b, .hot);
    c.get(left);
    c.lit(b.count);
    c.byte(0x7d);
    c.set(left);
    if (conditional) {
        get(c, b, b.condition);
        c.set(pred);
    }
    const can_continue = no != ir.none or yes != ir.none;
    if (can_continue) {
        c.get(left);
        choose(c, conditional, if (yes == ir.none) 0 else g.blocks[yes].count, if (no == ir.none) 0 else g.blocks[no].count);
        c.byte(0x54);
        if (no == ir.none or yes == ir.none) {
            c.get(pred);
            c.byte(0xa7);
            if (no == ir.none) c.byte(0x45);
            c.byte(0x72);
        }
        poll(c);
        c.bytes("\x72\x04\x40");
    }
    expressions(c, b, .exit);
    c.get(entry);
    choose(c, conditional, b.taken, b.next);
    c.byte(0x7c);
    c.set(resume_pc);
    transfer(c, b, ir.all);
    c.indexed(0x0c, exit_depth + @as(usize, @intFromBool(can_continue)));
    if (!can_continue) return;
    c.byte(0x0b);
    transfer(c, b, b.hot);
    if (yes != ir.none and no != ir.none and yes != no) {
        c.get(pred);
        c.bytes("\xa7\x04\x40");
        branch(c, g, index, yes, inner, 1);
        c.byte(0x0b);
    }
    branch(c, g, index, if (no == ir.none) yes else no, inner, 0);
    if (inner != 0) c.byte(0x0b);
}

pub fn emit(gpa: std.mem.Allocator, g: Graph) ![]const u8 {
    var c = Code{ .gpa = gpa };
    enter(&c, g);
    c.bytes("\x02\x40\x03\x40"); // common exit, backwards-edge dispatcher
    for (g.blocks) |_| c.bytes("\x02\x40");
    c.get(cursor);
    c.byte(0xa7);
    c.indexed(0x0e, g.blocks.len);
    for (0..g.blocks.len) |i| c.uint(i);
    c.uint(g.blocks.len + 1);
    var locals: u32 = temps;
    for (g.blocks, 0..) |b, i| {
        c.byte(0x0b);
        var local: u32 = temps;
        for (b.nodes.items) |*n| {
            if (n.live == .dead or n.e.op == .constant or n.e.op == .rip) continue;
            n.local = local;
            local += 1;
        }
        locals = @max(locals, local);
        emitBlock(&c, g, i);
    }
    c.bytes("\x0b\x0b");
    leave(&c, g);
    return c.module(locals - 4);
}

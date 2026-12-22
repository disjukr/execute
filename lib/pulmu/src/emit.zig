// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const kw = @import("kw");
const ir = @import("ir.zig");
const relocation = @import("relocation.zig");
const Graph = @import("graph.zig").Graph;
const Trace = @import("trace.zig").Trace;
const Code = @import("wasm.zig").Code;
const affine = @import("affine.zig");
const Layout = @import("layout.zig").Layout;
const Regs = kw.state.Regs;
const Cpu = kw.state.Cpu;
const Priv = @FieldType(Cpu, "priv");
const x64 = @offsetOf(Cpu, "priv") + @offsetOf(Priv, "x64");

// f(regs, cpu, live code, remaining instructions, mark epoch, stripes16, pair lock) -> retired
const regs = 0;
const cpu = 1;
const code = 2;
const budget = 3;
const mark_epoch = 4;
const stripes = 5;
const pair = 6;
const entry = 7;
const resume_pc = 8;
const irq = 9;
const epoch = 10;
const cursor = 11;
const pred = 12;
const original_flags = 13;
const left = 14;
const tlb = 15;
const va = 16;
const stripe = 17;
const sequence = 18;
const args = 19;
const temps = args + ir.slots;

fn laneOffset(slot: usize) usize {
    const lane = slot - ir.vector_start;
    return @offsetOf(Regs, "ymm") + (lane / 2) * @sizeOf(@TypeOf(@as(Regs, undefined).ymm[0])) + (lane % 2) * 8;
}

fn poll(c: *Code) void {
    c.get(irq);
    c.mem(0x28, 2, 0);
    c.load(epoch, 0);
    c.load(cpu, x64 + @offsetOf(kw.state.Priv, "seen_epoch"));
    c.bytes("\x52\x72"); // i64.ne, i32.or
    c.load(mark_epoch, 0);
    c.load(cpu, x64 + @offsetOf(kw.state.Priv, "seen_mark_epoch"));
    c.bytes("\x52\x72");
}

fn checkEntry(c: *Code, count: u32) void {
    c.get(budget);
    c.lit(count);
    c.byte(0x54); // lt_u
    c.load(regs, @offsetOf(Regs, "interrupt_shadow"));
    c.lit(0);
    c.bytes("\x52\x72");
    c.get(regs);
    c.mem(0x28, 2, @offsetOf(Regs, "is_compat"));
    c.byte(0x72);
    c.load(regs, @offsetOf(Regs, "rflags"));
    c.indexed(0x22, original_flags);
    c.lit(0x40100); // single-step or alignment checking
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
}

fn enter(c: *Code, g: Graph, split: u32) void {
    checkEntry(c, g.blocks[0].count);
    c.get(entry);
    c.lit(4095);
    c.byte(0x83);
    if (g.prefix != 0) {
        c.lit(g.prefix);
        c.byte(0x7d); // unsigned underflow rejects a prefix on the previous page
    }
    if (split != 0) {
        c.lit(4096 - split);
        c.byte(0x52); // ne, the first part must end exactly at the boundary
    } else {
        c.lit(4096 - g.span.len);
        c.byte(0x56); // gt_u, the CPU validated one executable page
    }
    c.rejectIf();
    if (split != 0) {
        checkBytes(c, g.span[0..split]);
        c.get(cpu);
        c.get(entry);
        c.lit(split - g.prefix);
        c.byte(0x7c);
        checkPage(c, g.span[split..]);
    } else checkBytes(c, g.span);
    // RIP-relative operands and side exits use offsets in the original
    // snapshot. The code pointer, by contrast, starts at the first live byte.
    if (g.blocks[0].start != 0) {
        c.get(entry);
        c.lit(g.blocks[0].start);
        c.byte(0x7d);
        c.set(entry);
    }

    loadState(c, g.loads);
}

// The CPU and the guest address are on the stack. A prediction can use
// only an executable mapping already published on this CPU. A cold page
// must not fault or modify any guest state.
fn checkPage(c: *Code, bytes: []const u8) void {
    c.lit(bytes.len);
    c.indexed(0x10, 0); // env.page(cpu, guest address, size)
    c.indexed(0x22, code);
    c.byte(0x50);
    c.rejectIf();
    checkBytes(c, bytes);
}

fn checkBytes(c: *Code, span: []const u8) void {
    // Validate every source byte with one conditional branch. Overlap
    // the last vector with the previous one to stay on the checked page.
    if (span.len >= 16) {
        var pos: usize = 0;
        while (true) {
            c.get(code);
            c.byte(0xfd);
            c.mem(0, 0, pos); // v128.load
            c.bytes("\xfd\x0c"); // v128.const
            c.bytes(span[pos..][0..16]);
            c.bytes("\xfd\x51"); // v128.xor
            if (pos != 0) c.bytes("\xfd\x50"); // v128.or
            if (pos + 16 == span.len) break;
            pos = @min(pos + 16, span.len - 16);
        }
        c.bytes("\xfd\x53"); // v128.any_true
    } else {
        var pos: usize = 0;
        inline for (.{ 8, 4, 2, 1 }, .{ 0x29, 0x35, 0x33, 0x31 }) |n, op| {
            if (pos + n <= span.len) {
                const T = std.meta.Int(.unsigned, n * 8);
                c.get(code);
                c.mem(op, 0, pos);
                c.lit(std.mem.readInt(T, span[pos..][0..n], .little));
                c.byte(0x52);
                if (pos != 0) c.byte(0x72);
                pos += n;
            }
        }
    }
    // A stale translation is distinct from a transient guard miss.
    c.bytes("\x04\x40\x42\x7f\x0f\x0b"); // if return -1 end
}

fn loadState(c: *Code, loads: ir.Mask) void {
    c.get(budget);
    c.set(left);
    for (0..ir.slots) |i| {
        if (loads & ir.bit(i) == 0) continue;
        if (i < 16) {
            c.load(regs, i * 8);
        } else if (i >= ir.vector_start) {
            c.load(regs, laneOffset(i));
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

fn leave(c: *Code, changed: ir.Mask) void {
    c.get(regs);
    c.get(resume_pc);
    c.mem(0x37, 3, @offsetOf(Regs, "rip"));
    for (0..16) |i| {
        if (changed & ir.bit(i) == 0) continue;
        c.get(regs);
        c.get(args + i);
        c.mem(0x37, 3, i * 8);
    }
    for (ir.vector_start..ir.slots) |i| {
        if (changed & ir.bit(i) == 0) continue;
        c.get(regs);
        c.get(args + i);
        c.mem(0x37, 3, laneOffset(i));
    }
    var update: u64 = 0x10000; // RF clears on instruction execution.
    for (ir.flag_bits, 16..) |shift, i| {
        if (changed & ir.bit(i) != 0) update |= @as(u64, 1) << shift;
    }
    c.get(regs);
    c.get(original_flags);
    c.lit(~update);
    c.byte(0x83);
    for (ir.flag_bits, 16..) |shift, i| {
        if (changed & ir.bit(i) == 0) continue;
        c.get(args + i);
        c.lit(shift);
        c.bytes("\x86\x84");
    }
    c.mem(0x37, 3, @offsetOf(Regs, "rflags"));
    c.get(budget);
    c.get(left);
    c.bytes("\x7d\x0b");
}

fn imageBase(c: *Code, image: u32) void {
    if (image == 0) {
        c.get(entry);
    } else {
        std.debug.assert(image <= c.bindings);
        c.indexed(0x23, image - 1); // global.get
    }
}

fn addressOf(c: *Code, pc: u64) void {
    imageBase(c, relocation.index(pc));
    c.lit(relocation.offset(pc));
    c.byte(0x7c);
}

fn inputs(c: *Code, b: *const ir.Block, e: ir.Expr) void {
    if (e.a != ir.none) get(c, b, e.a);
    switch (e.op) {
        .mask8, .mask32, .mask64 => c.bytes("\xfd\x12"), // i64x2.splat
        else => {},
    }
    if (e.b != ir.none) get(c, b, e.b);
}

fn get(c: *Code, b: *const ir.Block, r: ir.Ref) void {
    if (r < ir.slots) {
        c.get(args + r);
        return;
    }
    const n = &b.nodes.items[r - ir.slots];
    switch (n.e.op) {
        .constant => c.lit(n.e.imm),
        .rip => imageBase(c, @intCast(n.e.imm)),
        else => if (n.local == ir.none) {
            inputs(c, b, n.e);
            pure(c, b, n.e);
        } else c.get(n.local),
    }
}

// Reconstruct only the pure expressions needed by this guard. Ordered
// effects (including the original loads) always have hot locals, so a
// failed guard never re-reads memory or repeats a store. The output offset
// identifies this particular guard, even for two probes of the same RMW.
fn rebuild(c: *Code, b: *const ir.Block, r: ir.Ref, stamp: usize) void {
    if (r == ir.none or r < ir.slots) return;
    const n = &b.nodes.items[r - ir.slots];
    if (n.live == .hot or n.rebuilt == stamp or n.e.op == .constant or n.e.op == .rip) return;
    std.debug.assert(n.live != .dead);
    n.rebuilt = stamp;
    rebuild(c, b, n.e.a, stamp);
    rebuild(c, b, n.e.b, stamp);
    rebuild(c, b, n.e.c, stamp);
    if (n.local == ir.none) return; // Its consumer emits this expression.
    inputs(c, b, n.e);
    pure(c, b, n.e);
    c.set(n.local);
}

fn sideExit(c: *Code, b: *const ir.Block, s: *const ir.Snapshot, depth: usize) void {
    c.bytes("\x04\x40");
    if (s.retired == 0) {
        // A miss on the first instruction must leave even RF unchanged.
        c.get(budget);
        c.get(left);
        c.byte(0x51);
        c.rejectIf();
    } else {
        c.get(left);
        c.lit(s.retired);
        c.byte(0x7d);
        c.set(left);
    }
    addressOf(c, s.offset);
    c.set(resume_pc);
    var changed: ir.Mask = 0;
    const stamp = c.data.items.len;
    for (s.state, 0..) |r, i| {
        if (r == i) continue;
        changed |= ir.bit(i);
        rebuild(c, b, r, stamp);
    }
    transfer(c, b, &s.state, changed);
    c.indexed(0x0c, depth + 1);
    c.byte(0x0b);
}

// Guard exactly the same CPU data TLB used by kwemu. Index by the first
// byte, match the last byte's VPN. A split, unfilled entry, missing
// permission or code-marked write returns to the dispatcher before the op.
fn translationSlot(c: *Code) void {
    const Tlb = @typeInfo(@FieldType(Priv, "tlb_r")).array.child;
    comptime {
        std.debug.assert(@sizeOf(Tlb) == 16 and @offsetOf(Tlb, "tag") == 0 and @offsetOf(Tlb, "add") == 8);
        std.debug.assert(std.math.isPowerOfTwo(kw.mmu.dtlb_n) and kw.mmu.dtlb_n > 1);
    }
    c.set(va);
    c.get(cpu);
    c.get(va);
    c.lit(8);
    c.byte(0x88);
    c.lit((kw.mmu.dtlb_n - 1) << 4);
    c.bytes("\x83\x7c");
}

fn translationMiss(c: *Code, offset: usize, size: u64) void {
    translationSlot(c);
    c.indexed(0x22, tlb);
    c.mem(0x29, 3, offset);
    c.get(va);
    if (size > 1) {
        c.lit(size - 1);
        c.byte(0x7c);
    }
    c.lit(12);
    c.bytes("\x88\x52");
    c.get(va);
    c.lit(47);
    c.bytes("\x88\xa7\x72"); // reject addresses outside the low canonical half
}

fn translate(c: *Code, b: *const ir.Block, n: ir.Node, depth: usize) void {
    if (n.translation) |source| {
        c.get(source.local);
        c.lit(n.e.imm);
        c.byte(0x7c);
        return;
    }
    const offset = if (n.e.op == .probe_write) @as(usize, kw.jit.tlb_w_off) else @as(usize, kw.jit.tlb_r_off);
    if (n.guard) |s| {
        translationMiss(c, offset, n.e.imm);
        sideExit(c, b, s, depth);
    } else {
        // All incoming edges proved this TLB entry, but through
        // different definitions. Read only its stable addend.
        translationSlot(c);
        c.set(tlb);
    }
    c.load(tlb, offset + 8);
    c.get(va);
    c.byte(0x7c);
}

// Use the same host-address stripes as kwemu's interpreter, block JIT
// and CMPXCHG16B. Hand a busy stripe back before any write. After a
// successful CAS, only the two checked lane stores and release can run.
fn begin128(c: *Code, b: *const ir.Block, n: ir.Node, depth: usize) void {
    const locks = @typeInfo(@TypeOf(kw.state.stripes16)).array;
    comptime {
        std.debug.assert(locks.len == 64 and @sizeOf(locks.child) == 64);
        std.debug.assert(@offsetOf(locks.child, "seq") == 0);
    }
    c.lit(2);
    c.byte(0x86);
    c.lit(63 << 6);
    c.byte(0x83);
    c.get(stripes);
    c.byte(0x7c);
    c.indexed(0x22, stripe);
    c.bytes("\xfe\x10\x02\x00\xad"); // i32.atomic.load, extend
    c.indexed(0x22, sequence);
    c.bytes("\xa7\x41\x01\x71");
    sideExit(c, b, n.guard.?, depth);
    if (n.e.imm == 0) return;
    c.get(stripe);
    c.get(sequence);
    c.byte(0xa7);
    c.get(sequence);
    c.bytes("\xa7\x41\x01\x6a");
    c.bytes("\xfe\x48\x02\x00"); // i32.atomic.rmw.cmpxchg
    c.get(sequence);
    c.bytes("\xa7\x47");
    sideExit(c, b, n.guard.?, depth);
}

fn end128(c: *Code, b: *const ir.Block, n: ir.Node, depth: usize) void {
    c.get(stripe);
    if (n.e.imm == 0) {
        c.bytes("\xfe\x10\x02\x00");
        c.get(sequence);
        c.bytes("\xa7\x47"); // a writer raced the two reads
        sideExit(c, b, n.guard.?, depth);
    } else {
        c.get(sequence);
        c.bytes("\xa7\x41\x02\x6a\xfe\x17\x02\x00"); // publish seq + 2
    }
}

// Serialize with kwemu's software path for overlapping, unaligned RMWs.
// All checks precede acquisition. Never spin in Wasm, and never leave a
// held lock across a guard, helper call, back edge or scheduler poll.
fn atomic(c: *Code, b: *const ir.Block, n: ir.Node, depth: usize) void {
    const e = n.e;
    const rmw: ir.Atomic = @bitCast(e.imm);
    const lg: u2 = @intCast(@ctz(rmw.size / 8));
    if (lg != 0) {
        get(c, b, e.a);
        c.bytes("\xa7\x41");
        c.byte(rmw.size / 8 - 1);
        c.byte(0x71);
        sideExit(c, b, n.guard.?, depth);
    }
    c.get(pair);
    c.bytes("\x41\x00\x41\x01\xfe\x48\x02\x00"); // try to take pair_lock
    sideExit(c, b, n.guard.?, depth);
    get(c, b, e.a);
    if (e.c != ir.none) get(c, b, e.c);
    get(c, b, e.b);
    // Each Wasm RMW group has the same seven variants. The i64 result
    // opcodes are +4, +5, +6 and +1 for 8, 16, 32 and 64 bits.
    const base: u8 = switch (rmw.op) {
        .add => 0x1e,
        .sub => 0x25,
        .and_ => 0x2c,
        .or_ => 0x33,
        .xor => 0x3a,
        .xchg => 0x41,
        .cmpxchg => 0x48,
    };
    c.byte(0xfe);
    c.mem(base + ([_]u8{ 4, 5, 6, 1 })[lg], lg, 0);
    c.get(pair);
    c.bytes("\x41\x00\xfe\x17\x02\x00"); // release, leaving old value on stack
}

fn expressions(c: *Code, b: *const ir.Block, live: ir.Live, depth: usize) void {
    for (b.nodes.items) |n| {
        if (n.live != live or n.local == ir.none or n.hoisted) continue;
        if (n.translation != null and n.e.imm == 0) continue;
        const e = n.e;
        if (e.op == .constant or e.op == .rip) continue;
        if (e.op == .atomic) {
            atomic(c, b, n, depth);
            c.set(n.local);
            continue;
        }
        inputs(c, b, e);
        switch (e.op) {
            .constant, .rip => unreachable,
            .probe_read, .probe_write => translate(c, b, n, depth),
            .load => c.mem(switch (e.imm) {
                1 => 0x31,
                2 => 0x33,
                4 => 0x35,
                8 => 0x29,
                else => unreachable,
            }, 0, 0),
            .store => {
                c.mem(switch (e.imm) {
                    1 => 0x3c,
                    2 => 0x3d,
                    4 => 0x3e,
                    8 => 0x37,
                    else => unreachable,
                }, 0, 0);
                continue;
            },
            .check_target => {
                c.lit(47);
                c.bytes("\x88\xa7");
                sideExit(c, b, n.guard.?, depth);
                continue;
            },
            .check_edge => {
                c.byte(0x52); // i64.ne
                sideExit(c, b, n.guard.?, depth);
                continue;
            },
            .check_aligned => {
                c.bytes("\xa7\x41\x0f\x71");
                sideExit(c, b, n.guard.?, depth);
                continue;
            },
            .begin128 => {
                begin128(c, b, n, depth);
                continue;
            },
            .load_lane, .store_lane => {
                c.byte(0xfe);
                c.mem(if (e.op == .load_lane) 0x11 else 0x18, 3, @intCast(e.imm));
                if (e.op == .store_lane) continue;
            },
            .end128 => {
                end128(c, b, n, depth);
                continue;
            },
            else => pure(c, b, e),
        }
        c.set(n.local);
    }
}

fn pure(c: *Code, b: *const ir.Block, e: ir.Expr) void {
    switch (e.op) {
        .constant, .rip, .probe_read, .probe_write, .load, .store, .atomic, .check_target, .check_edge, .check_aligned, .begin128, .load_lane, .store_lane, .end128 => unreachable,
        .fs => c.load(regs, @offsetOf(Regs, "fs_base")),
        .gs => c.load(regs, @offsetOf(Regs, "gs_base")),
        .control => switch (@as(ir.Control, @enumFromInt(e.imm))) {
            .flags => c.get(original_flags),
            .mxcsr => {
                c.get(regs);
                c.mem(0x35, 2, @offsetOf(Regs, "mxcsr")); // i64.load32_u
            },
            inline else => |reg| {
                c.get(regs);
                c.mem(0x33, 1, @offsetOf(Regs, @tagName(reg))); // i64.load16_u
            },
        },
        .add => c.byte(0x7c),
        .sub => c.byte(0x7d),
        .mul => c.byte(0x7e),
        .and_ => c.byte(0x83),
        .or_ => c.byte(0x84),
        .xor => c.byte(0x85),
        .shl => c.byte(0x86),
        .shr => c.byte(0x88),
        .sar => c.byte(0x87),
        .eq => c.bytes("\x51\xad"),
        .lt => c.bytes("\x54\xad"),
        .popcnt => c.byte(0x7b),
        .mask8, .mask32, .mask64 => {
            c.bytes("\xfd\x1e\x01"); // i64x2.replace_lane 1
            switch (e.op) {
                .mask8 => c.bytes("\xfd\x64"), // i8x16.bitmask
                .mask32 => c.bytes("\xfd\xa4\x01"), // i32x4.bitmask
                .mask64 => c.bytes("\xfd\xc4\x01"), // i64x2.bitmask
                else => unreachable,
            }
            c.byte(0xad); // i64.extend_i32_u
        },
        .bswap => {
            c.bytes("\xfd\x12\xfd\x0c"); // i64x2.splat, v128.const
            c.bytes("\x07\x06\x05\x04\x03\x02\x01\x00\x0f\x0e\x0d\x0c\x0b\x0a\x09\x08");
            c.bytes("\xfd\x0e\xfd\x1d\x00"); // i8x16.swizzle, i64x2.extract_lane 0
        },
        .extend8 => c.byte(0xc2),
        .extend16 => c.byte(0xc3),
        .extend32 => c.byte(0xc4),
        .select => {
            get(c, b, e.c);
            c.bytes("\xa7\x1b");
        },
    }
}

// Parallel copy via the Wasm operand stack. No assignment can clobber
// another argument still needed by e.g. XCHG or a loop-carried recurrence.
fn transfer(c: *Code, b: *const ir.Block, state: *const ir.State, changed: ir.Mask) void {
    for (state, 0..) |r, i| {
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

fn scanVector(c: *Code, width: u8) void {
    if (width == 8) {
        c.bytes("\xfd\x5d\x00\x00"); // v128.load64_zero
    } else c.bytes("\xfd\x00\x00\x00"); // v128.load
}

fn advanceScan(c: *Code, r: usize, unit: u8) void {
    c.get(r);
    c.get(pred);
    if (unit == 2) c.bytes("\x42\x01\x86");
    c.byte(0x7c);
    c.set(r);
}

// Keep the last iteration scalar, including a NUL or mismatch.
// A cold or split vector read simply skips the prefix. The
// final scalar probe is guaranteed to hit the very same TLB translation
// after a successful vector read. We never leave the block or release
// its mapping lease until the scalar iteration restores x86 state.
fn emitScan(c: *Code, b: *const ir.Block, repeat_scan: bool) void {
    const scan = b.scan.?;
    const lanes = scan.lanes();
    const width = lanes * scan.unit;
    const index = args + @as(usize, scan.index);
    if (repeat_scan) c.bytes("\x03\x40"); // loop
    c.get(index);
    if (scan.indexed()) c.bytes("\x42\x01\x86"); // UTF-16 element index
    if (scan.base) |base| {
        c.get(args + @as(usize, base));
        c.byte(0x7c);
    }
    if (scan.displacement != 0) {
        c.lit(scan.displacement);
        c.byte(0x7c);
    }
    translationMiss(c, kw.jit.tlb_r_off, width);
    c.get(left);
    c.lit(lanes * scan.lap());
    c.bytes("\x54\x72");
    if (scan.remaining orelse scan.limit) |bound| {
        c.get(args + @as(usize, bound));
        if (scan.limit != null) {
            c.get(index);
            c.byte(0x7d);
        }
        c.lit(lanes);
        c.bytes("\x54\x72");
    }
    if (scan.right) |right| {
        // Save the first translation in scratch space. Do not load from
        // either address until both windows and the bound are checked.
        c.load(tlb, kw.jit.tlb_r_off + 8);
        c.get(va);
        c.byte(0x7c);
        c.set(stripe);
        if (scan.limit != null) c.get(index) else c.lit(scan.unit);
        c.get(args + @as(usize, right));
        c.byte(0x7c);
        translationMiss(c, kw.jit.tlb_r_off, width);
        c.byte(0x72);
    }
    c.bytes("\x45\x04\x40");
    c.load(tlb, kw.jit.tlb_r_off + 8);
    c.get(va);
    c.byte(0x7c);
    scanVector(c, width);
    if (scan.needle) |needle| {
        if (scan.keepSample()) c.indexed(0x22, temps);
        c.get(args + @as(usize, needle));
        c.byte(0xa7);
        c.bytes(if (scan.unit == 1) "\xfd\x0f" else "\xfd\x10"); // splat
        c.bytes(if (scan.unit == 1) "\xfd\x23" else "\xfd\x2d"); // eq
        if (scan.keepSample()) c.get(temps);
    }
    if (scan.right != null) {
        c.get(stripe);
        scanVector(c, width);
        if (scan.limit == null) c.indexed(0x22, temps); // reuse the same sample for the NUL test
        c.bytes(if (scan.unit == 1) "\xfd\x24" else "\xfd\x2e"); // ne
        if (scan.limit == null) c.get(temps);
    }
    if (scan.testNul()) {
        c.bytes("\xfd\x0c" ++ "\x00" ** 16);
        c.bytes(if (scan.unit == 1) "\xfd\x23" else "\xfd\x2d"); // eq
        if (scan.right != null or scan.needle != null) c.bytes("\xfd\x50"); // stop or NUL
    }
    if (scan.unit == 1) {
        c.bytes("\xfd\x64"); // i8x16.bitmask
    } else {
        c.bytes("\xfd\x84\x01"); // i16x8.bitmask
    }
    c.lit(@as(u64, 1) << @intCast(lanes - 1));
    c.bytes("\xa7\x72\x68\xad"); // cap the nonzero prefix with the last lane
    c.set(pred);
    advanceScan(c, index, if (scan.indexed()) 1 else scan.unit);
    if (scan.remaining) |r| {
        const count = args + @as(usize, r);
        c.get(count);
        c.get(pred);
        c.byte(0x7d);
        c.set(count);
    }
    if (scan.right != null and scan.limit == null) advanceScan(c, args + @as(usize, scan.right.?), scan.unit);
    c.get(left);
    c.get(pred);
    c.lit(scan.lap());
    c.bytes("\x7e\x7d");
    c.set(left);
    if (repeat_scan) {
        // Overlap the last lane. Even if the next vector misses its TLB
        // or budget check we still have one safe scalar lap in reserve.
        // An interrupt also falls through to that lap before exiting.
        c.get(pred);
        c.lit(lanes - 1);
        c.byte(0x51); // i64.eq
        poll(c);
        c.bytes("\x45\x71\x0d\x01"); // eqz, and, br_if loop
        c.byte(0x0b);
    }
    c.byte(0x0b);
}

fn emitPrefix(c: *Code, b: *const ir.Block, batch: *const affine.Batch) void {
    const gate = &batch.gate;
    const prefix = &batch.prefix;
    expressions(c, gate, .hot, 0);
    c.get(left);
    c.lit(batch.trips * b.count);
    c.byte(0x54);
    get(c, gate, gate.condition);
    c.bytes("\xa7\x72\x45\x04\x40"); // if neither short budget nor early exit
    expressions(c, prefix, .hot, 0);
    transfer(c, prefix, &prefix.state, prefix.changed);
    c.get(left);
    c.lit((batch.trips - 1) * b.count);
    c.byte(0x7d);
    c.set(left);
    c.byte(0x0b);
}

// Track the longest forward path since an interrupt/epoch check. A back
// edge always polls, so the incoming costs are final in address order.
// A batched self-loop can consume an entire interval in one pass.
fn pollAfter(g: Graph, pending: []u32, index: usize, no: u32, yes: u32) bool {
    if (g.blocks[index].scan != null) return true;
    const count = pending[index] + g.blocks[index].count;
    for ([_]u32{ no, yes }) |to| {
        if (to == ir.none) continue;
        if (to <= index) return true;
        const next = &g.blocks[to];
        if (next.scan != null or (next.condition != ir.none and next.taken == next.start)) return true;
        if (count + next.count > kw.poll_interval) return true;
    }
    for ([_]u32{ no, yes }) |to| {
        if (to != ir.none) pending[to] = @max(pending[to], count);
    }
    return false;
}

fn emitBlock(c: *Code, g: Graph, index: usize, batch: ?*const affine.Batch, pending: []u32, layout: Layout, repeat_scan: bool) void {
    const b = &g.blocks[index];
    const conditional = b.condition != ir.none;
    const no = if (b.target == ir.none) g.blockIndex(b.next) else ir.none;
    const yes = if (conditional) g.blockIndex(b.taken) else no;
    const exit_depth = layout.depth;
    if (batch) |plan| emitPrefix(c, b, plan);
    if (b.scan != null) emitScan(c, b, repeat_scan);
    expressions(c, b, .hot, exit_depth);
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
        if (pollAfter(g, pending, index, no, yes)) {
            poll(c);
            c.byte(0x72);
        }
        c.bytes("\x04\x40");
    }
    expressions(c, b, .exit, exit_depth);
    if (b.target != ir.none) {
        get(c, b, b.target);
    } else {
        // A conditional edge and its fallthrough use the same rel32
        // origin, including branches that leave the guarded span.
        std.debug.assert(!conditional or relocation.index(b.next) == relocation.index(b.taken));
        imageBase(c, relocation.index(b.next));
        choose(c, conditional, relocation.offset(b.taken), relocation.offset(b.next));
        c.byte(0x7c);
    }
    c.set(resume_pc);
    transfer(c, b, &b.state, b.changed);
    c.indexed(0x0c, exit_depth + @as(usize, @intFromBool(can_continue)));
    if (!can_continue) return;
    c.byte(0x0b);
    transfer(c, b, &b.state, b.changed & b.hot);
    var fallthrough = if (no == ir.none) yes else no;
    if (yes != ir.none and no != ir.none and yes != no) {
        c.get(pred);
        c.byte(0xa7);
        const invert = yes == index + 1;
        if (invert) {
            c.byte(0x45);
            fallthrough = yes;
        }
        layout.jump(c, cursor, index, if (invert) no else yes, true);
    }
    layout.jump(c, cursor, index, fallthrough, false);
}

fn assignLocals(b: *const ir.Block, first: u32) u32 {
    var local = first;
    for (b.nodes.items) |*n| {
        if (n.live == .dead or n.e.op == .constant or n.e.op == .rip or n.hoisted or n.pinned) continue;
        if (n.translation != null and n.e.imm == 0) {
            n.local = n.translation.?.local;
            continue;
        }
        // A pure, single-consumer expression can be generated directly
        // on the Wasm operand stack, even across argument shuffles.
        if (n.uses == 1 and !n.e.op.ordered()) {
            n.local = ir.none;
            continue;
        }
        n.local = local;
        local += 1;
    }
    return local;
}

pub const Options = struct {
    split: u32 = 0,
    batches: []const ?*const affine.Batch = &.{},
    repeat_scan: bool = false,
    layout: ?Layout = null,
    motion: @import("motion.zig").Plan = .{},
};

pub fn emit(gpa: std.mem.Allocator, g: Graph, options: Options) ![]const u8 {
    var c = Code{ .gpa = gpa };
    enter(&c, g, options.split);
    return emitBody(c, g, options);
}

fn emitBody(prelude: Code, g: Graph, options: Options) ![]const u8 {
    var c = prelude;
    const gpa = c.gpa;
    var layout = options.layout orelse try Layout.init(gpa, g);
    layout.begin(&c, cursor);
    const pending = try gpa.alloc(u32, g.blocks.len);
    @memset(pending, 0);
    const vector = for (g.blocks) |b| {
        const scan = b.scan orelse continue;
        if (scan.keepSample()) break true;
    } else false;
    var first = @as(u32, temps) + @intFromBool(vector);
    // A reused host pointer must survive the local shuffles of every
    // intervening block, including a branch around its last use.
    for (g.blocks) |b| {
        for (b.nodes.items) |*n| {
            if (!n.pinned or n.hoisted) continue;
            n.local = first;
            first += 1;
        }
    }
    const groups = options.motion.groups;
    for (groups) |group| {
        for (group.items) |move| {
            g.blocks[move.block].nodes.items[move.node].local = first;
            first += 1;
        }
    }
    var locals = first;
    for (g.blocks, 0..) |b, i| {
        layout.preheader(&c, i);
        // Forward edges land above these expressions. Back edges land
        // just below them, at the loop opcode opened by start().
        if (groups.len != 0) {
            for (groups[i].items) |move| {
                const block = &g.blocks[move.block];
                const n = &block.nodes.items[move.node];
                inputs(&c, block, n.e);
                if (n.e.op == .probe_read) {
                    translate(&c, block, n.*, layout.depth);
                } else pure(&c, block, n.e);
                c.set(n.local);
            }
        }
        layout.start(&c, i);
        locals = @max(locals, assignLocals(&b, first));
        const batch = if (options.batches.len == 0) null else options.batches[i];
        if (batch) |plan| {
            locals = @max(locals, assignLocals(&plan.gate, first), assignLocals(&plan.prefix, first));
        }
        emitBlock(&c, g, i, batch, pending, layout, options.repeat_scan);
    }
    layout.finish(&c);
    leave(&c, g.changed);
    return c.module(locals - entry, g.linked or options.split != 0, if (vector) temps - entry else null);
}

// A trace can cross pages through calls, returns and indirect jumps.
// Check all executable mappings and bytes before touching guest state.
// Keep the register file in locals over successive laps of the cycle.
pub fn emitTrace(gpa: std.mem.Allocator, trace: Trace, checked_entry: bool, bindings: u32, options: Options) ![]const u8 {
    var c = Code{ .gpa = gpa, .bindings = bindings };
    checkEntry(&c, trace.blocks[0].count);
    c.get(entry);
    c.lit(trace.members[0].pc);
    c.byte(0x7d);
    c.set(entry);
    c.get(entry);
    c.lit(4095);
    c.bytes("\x83\xa7");
    c.rejectIf();
    if (trace.end) |to| {
        // The continuation is outside our source spans. Check it again
        // after relocation, before a call or return can commit its RSP.
        addressOf(&c, to);
        c.lit(47);
        c.bytes("\x88\xa7");
        c.rejectIf();
    }
    for (trace.members, 0..) |member, i| {
        // For packaged pairs and import thunks the CPU has translated
        // and marked the caller's first page and supplied its live pointer.
        const first = @min(4096 - (member.origin() & 4095), member.bytes.len);
        if (checked_entry and i == 0) {
            checkBytes(&c, member.bytes[0..first]);
        } else {
            c.get(cpu);
            addressOf(&c, member.origin());
            checkPage(&c, member.bytes[0..first]);
        }
        if (first < member.bytes.len) {
            c.get(cpu);
            addressOf(&c, member.origin() + first);
            checkPage(&c, member.bytes[first..]);
        }
    }
    if (trace.continuation) |g| {
        loadState(&c, g.loads);
        return emitBody(c, g, options);
    }
    loadState(&c, trace.loads);
    c.bytes("\x02\x40"); // exit block
    c.bytes(if (trace.end != null) "\x02\x40" else "\x03\x40");
    var locals: u32 = temps;
    for (trace.blocks, 0..) |*b, i| {
        locals = @max(locals, assignLocals(b, temps));
        expressions(&c, b, .hot, 1);
        c.get(left);
        c.lit(b.count);
        c.byte(0x7d);
        c.set(left);
        const last = i + 1 == trace.blocks.len and trace.end != null;
        if (!last) {
            c.get(left);
            c.lit(trace.blocks[(i + 1) % trace.blocks.len].count);
            c.byte(0x54);
            poll(&c);
            c.bytes("\x72\x04\x40");
        }
        expressions(&c, b, .exit, 1);
        addressOf(&c, b.next);
        c.set(resume_pc);
        transfer(&c, b, &b.state, b.changed);
        if (last) break;
        c.bytes("\x0c\x02\x0b");
        transfer(&c, b, &b.state, b.changed & b.hot);
    }
    if (trace.end == null) c.bytes("\x0c\x00");
    c.bytes("\x0b\x0b");
    leave(&c, trace.changed);
    return c.module(locals - entry, true, null);
}

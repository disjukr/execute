// SPDX-License-Identifier: GPL-2.0-or-later
//! Block arguments are the values of the 16 GPRs and 6 independent
//! arithmetic flags at block entry. All expressions are immutable i64s,
//! including predicates (0 or 1). Node order is topological.
const std = @import("std");

pub const Ref = u32;
pub const none = std.math.maxInt(Ref);
pub const cf = 16;
pub const pf = 17;
pub const af = 18;
pub const zf = 19;
pub const sf = 20;
pub const of = 21;
pub const flag_bits = [_]u6{ 0, 2, 4, 6, 7, 11 };
// These values cannot change in a translated region. Arithmetic flags
// are separate SSA values and must be merged at the point of a PUSHF.
pub const Control = enum(u8) { es, cs, ss, ds, fs, gs, mxcsr, flags };
pub const vector_start = 16 + flag_bits.len;
pub const slots = vector_start + 2 * 16;
pub fn xmm(reg: u4) usize {
    return vector_start + 2 * @as(usize, reg);
}
pub const State = [slots]Ref;
pub const Mask = u64;
pub const all: Mask = (1 << slots) - 1;
pub fn bit(slot: usize) Mask {
    return @as(Mask, 1) << @intCast(slot);
}

pub const Op = enum {
    constant,
    rip,
    add,
    sub,
    mul,
    and_,
    or_,
    xor,
    shl,
    shr,
    sar,
    eq,
    lt,
    popcnt,
    bswap,
    mask8,
    mask32,
    mask64,
    select,
    extend8,
    extend16,
    extend32,
    fs,
    gs,
    control,
    probe_read,
    probe_write,
    load,
    store,
    atomic,
    check_target,
    check_edge,
    check_aligned,
    begin128,
    load_lane,
    store_lane,
    end128,

    pub fn ordered(op: Op) bool {
        return switch (op) {
            .probe_read, .probe_write, .load, .store, .atomic, .check_target, .check_edge, .check_aligned, .begin128, .load_lane, .store_lane, .end128 => true,
            else => false,
        };
    }
};

/// An ordered atomic returns the old, zero-extended value. a is the
/// write-checked host address, b is the operand and c the optional expected value.
pub const Atomic = packed struct(u64) {
    op: enum(u8) { add, sub, and_, or_, xor, xchg, cmpxchg },
    size: u8,
    reserved: u48 = 0,
};

pub const Expr = struct {
    op: Op,
    a: Ref = none,
    b: Ref = none,
    c: Ref = none,
    imm: u64 = 0,
};

pub const Live = enum { dead, guard, exit, hot };
pub const Snapshot = struct {
    state: State,
    offset: u64,
    retired: u32,
};
pub const Node = struct {
    e: Expr,
    live: Live = .dead,
    uses: u8 = 0,
    hoisted: bool = false,
    pinned: bool = false,
    local: u32 = 0,
    rebuilt: usize = 0,
    guard: ?*const Snapshot = null,
    translation: ?*const Node = null,
};

pub fn widthMask(width: u8) u64 {
    return @as(u64, std.math.maxInt(u64)) >> @as(u6, @intCast(64 - width));
}

fn signMask(comptime width: u8, lo: u64, hi: u64) u64 {
    const x = @as(u128, hi) << 64 | lo;
    var mask: u64 = 0;
    inline for (0..128 / width) |i| {
        mask |= @as(u64, @as(u1, @truncate(x >> ((i + 1) * width - 1)))) << i;
    }
    return mask;
}

pub fn evaluate(op: Op, a: u64, b: u64) u64 {
    return switch (op) {
        .mask8 => signMask(8, a, b),
        .mask32 => signMask(32, a, b),
        .mask64 => signMask(64, a, b),
        .add => a +% b,
        .sub => a -% b,
        .mul => a *% b,
        .and_ => a & b,
        .or_ => a | b,
        .xor => a ^ b,
        .shl => a << @truncate(b),
        .shr => a >> @truncate(b),
        .sar => @bitCast(@as(i64, @bitCast(a)) >> @truncate(b)),
        .eq => @intFromBool(a == b),
        .lt => @intFromBool(a < b),
        else => unreachable,
    };
}

pub fn evaluateUnary(op: Op, k: u64) u64 {
    if (op == .popcnt) return @popCount(k);
    if (op == .bswap) return @byteSwap(k);
    const shift: u6 = switch (op) {
        .extend8 => 56,
        .extend16 => 48,
        .extend32 => 32,
        else => unreachable,
    };
    return evaluate(.sar, k << shift, shift);
}

pub const Block = struct {
    gpa: std.mem.Allocator,
    start: u64,
    count: u32 = 0,
    scan: ?@import("scan.zig").Scan = null,
    next: u64 = 0,
    taken: u64 = 0,
    condition: Ref = none,
    target: Ref = none,
    comparison: ?struct { at: u32, a: Ref, b: Ref, width: u8 } = null,
    state: State = undefined,
    nodes: std.ArrayList(Node) = .empty,
    numbers: std.AutoHashMapUnmanaged(Expr, Ref) = .empty,
    inputs: Mask = 0,
    reads: Mask = 0,
    changed: Mask = 0,
    saved: Mask = 0,
    hot: Mask = 0,

    pub fn init(gpa: std.mem.Allocator, start: u64) Block {
        var b = Block{ .gpa = gpa, .start = start };
        for (&b.state, 0..) |*v, i| v.* = @intCast(i);
        return b;
    }

    fn argument(r: Ref) Mask {
        return if (r < slots) bit(r) else 0;
    }

    // Exclude pass-through slots when looking for substitutions. Full
    // liveness runs after rewriting and also covers every side exit.
    pub fn arguments(b: *const Block) Mask {
        var mask_ = argument(b.target) | argument(b.condition);
        for (b.state, 0..) |r, i| {
            if (r != i) mask_ |= argument(r);
        }
        for (b.nodes.items) |n| mask_ |= argument(n.e.a) | argument(n.e.b) | argument(n.e.c);
        return mask_;
    }

    pub fn value(b: *Block, e: Expr) !Ref {
        const entry = try b.numbers.getOrPut(b.gpa, e);
        if (!entry.found_existing) {
            entry.value_ptr.* = @intCast(slots + b.nodes.items.len);
            try b.nodes.append(b.gpa, .{ .e = e });
        }
        return entry.value_ptr.*;
    }

    pub fn imm(b: *Block, n: u64) !Ref {
        return b.value(.{ .op = .constant, .imm = n });
    }

    // A block has one mapping lease and never calls the host. A successful
    // TLB check dominates narrower checks of the same SSA address and
    // permission. The memory contents, including stripe counters, remain
    // observable at every access.
    pub fn effect(b: *Block, e: Expr, guard: ?*const Snapshot) !Ref {
        std.debug.assert(e.op.ordered());
        const r: Ref = @intCast(slots + b.nodes.items.len);
        if (e.op == .probe_read or e.op == .probe_write) {
            const checked = try b.numbers.getOrPut(b.gpa, .{ .op = e.op, .a = e.a });
            if (checked.found_existing) {
                const prior = checked.value_ptr.*;
                if (b.nodes.items[prior - slots].e.imm >= e.imm) return prior;
            }
            checked.value_ptr.* = r;
        }
        try b.nodes.append(b.gpa, .{ .e = e, .guard = guard, .live = .hot });
        return r;
    }

    pub fn snapshot(b: *Block, offset: u64) !*const Snapshot {
        const s = try b.gpa.create(Snapshot);
        s.* = .{ .state = b.state, .offset = offset, .retired = b.count - 1 };
        return s;
    }

    pub fn constant(b: *const Block, r: Ref) ?u64 {
        if (r < slots) return null;
        const e = b.nodes.items[r - slots].e;
        return if (e.op == .constant) e.imm else null;
    }

    pub fn binary(b: *Block, op: Op, lhs: Ref, rhs: Ref) !Ref {
        var x = lhs;
        var y = rhs;
        const cx = b.constant(x);
        const cy = b.constant(y);
        if (cx != null and cy != null) return b.imm(evaluate(op, cx.?, cy.?));
        if (x == y) switch (op) {
            .sub, .xor, .lt => return b.imm(0),
            .eq => return b.imm(1),
            .and_, .or_ => return x,
            else => {},
        };
        switch (op) {
            .add, .mul, .and_, .or_, .xor, .eq => {
                if (cx != null or (cy == null and x > y)) std.mem.swap(Ref, &x, &y);
            },
            else => {},
        }
        if (b.constant(y)) |k| switch (op) {
            .mul => {
                if (k == 0) return y;
                if (k == 1) return x;
            },
            .add, .sub, .or_, .xor, .shl, .shr, .sar => if (k == 0) return x,
            .lt => if (k == 0) return b.imm(0),
            .and_ => {
                if (k == 0) return y;
                if (k == std.math.maxInt(u64)) return x;
                if (x >= slots) {
                    const node = b.nodes.items[x - slots].e;
                    if (node.op == .and_) {
                        if (b.constant(node.b)) |prior| {
                            if (prior & k == prior) return x;
                            x = node.a;
                            y = try b.imm(prior & k);
                        }
                    } else if ((node.op == .eq or node.op == .lt) and k & 1 == 1) return x;
                }
            },
            else => {},
        };
        return b.value(.{ .op = op, .a = x, .b = y });
    }

    pub fn unary(b: *Block, op: Op, a: Ref) !Ref {
        if (b.constant(a)) |k| return b.imm(evaluateUnary(op, k));
        if (op == .bswap and a >= slots) {
            const inner = b.nodes.items[a - slots].e;
            if (inner.op == .bswap) return inner.a;
        }
        return b.value(.{ .op = op, .a = a });
    }

    pub fn select(b: *Block, condition: Ref, yes: Ref, no: Ref) !Ref {
        if (yes == no) return yes;
        if (b.constant(condition)) |v| return if (v != 0) yes else no;
        return b.value(.{ .op = .select, .a = yes, .b = no, .c = condition });
    }

    pub fn mask(b: *Block, a: Ref, size: u8) !Ref {
        if (size == 64) return a;
        return b.binary(.and_, a, try b.imm(widthMask(size)));
    }

    pub fn extract(b: *Block, a: Ref, index: u8) !Ref {
        return b.binary(.and_, try b.binary(.shr, a, try b.imm(index)), try b.imm(1));
    }

    fn mark(b: *Block, r: Ref, live: Live) void {
        if (r == none) return;
        if (r < slots) {
            b.inputs |= bit(r);
            b.reads |= bit(r);
            return;
        }
        const node = &b.nodes.items[r - slots];
        node.uses +|= 1;
        if (@intFromEnum(node.live) < @intFromEnum(live)) node.live = live;
    }

    // Two backwards sweeps. The first discovers every value needed to
    // reconstruct the machine on an exit. The second sinks work used only
    // on that exit out of the path to the next block (notably PF and AF).
    pub fn analyze(b: *Block, required: Mask) void {
        b.hot = required;
        for (b.nodes.items) |*node| node.uses = 0;
        for (b.state, 0..) |r, i| {
            if (r == i) {
                b.inputs |= bit(i);
                continue;
            }
            b.changed |= bit(i);
            b.mark(r, if (required & bit(i) != 0) .hot else .exit);
        }
        b.mark(b.condition, .hot);
        b.mark(b.target, .hot);
        var cursor = b.nodes.items.len;
        while (cursor > 0) {
            cursor -= 1;
            const n = b.nodes.items[cursor];
            if (n.live == .dead) continue;
            if (n.guard) |s| {
                for (s.state, 0..) |r, i| {
                    if (r == i) {
                        b.inputs |= bit(i);
                    } else {
                        b.saved |= bit(i);
                        b.mark(r, .guard);
                    }
                }
            }
            b.mark(n.e.a, n.live);
            b.mark(n.e.b, n.live);
            b.mark(n.e.c, n.live);
        }
    }
};

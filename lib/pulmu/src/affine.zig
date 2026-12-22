// SPDX-License-Identifier: GPL-2.0-or-later
//! Batch pure register loops with a proven affine exit test. Compose
//! affine recurrences algebraically, or unroll independent nonlinear work
//! into a single SSA block. A final ordinary trip reproduces every flag.
const std = @import("std");
const kw = @import("kw");
const ir = @import("ir.zig");
const Ref = ir.Ref;
const Block = ir.Block;
const low = std.math.maxInt(u32);
const full = std.math.maxInt(u64);

const Row = struct {
    coef: [16]u64 = @splat(0),
    bias: u64 = 0,

    fn arg(i: usize) Row {
        var r = Row{};
        r.coef[i] = 1;
        return r;
    }

    fn accumulate(r: *Row, term: *const Row, factor: u64) void {
        if (factor == 0) return;
        r.bias +%= term.bias *% factor;
        for (&r.coef, term.coef) |*dst, v| dst.* +%= v *% factor;
    }

    fn compose(r: *const Row, inner: *const [16]Row) Row {
        var out = Row{ .bias = r.bias };
        for (r.coef, inner) |k, *term| out.accumulate(term, k);
        return out;
    }

    fn sameTerms(r: *const Row, other: *const Row, mask: u64) bool {
        for (r.coef, other.coef) |x, y| if ((x ^ y) & mask != 0) return false;
        return true;
    }

    fn materialize(r: *const Row, block: *Block, width: u8) !Ref {
        const mask = ir.widthMask(width);
        var v = try block.imm(r.bias & mask);
        for (r.coef, 0..) |k, i| {
            const coefficient = k & mask;
            if (coefficient == 0) continue;
            const variable: Ref = @intCast(i);
            if (coefficient == mask) {
                v = try block.binary(.sub, v, variable);
            } else {
                const product = try block.binary(.mul, variable, try block.imm(coefficient));
                v = try block.binary(.add, v, product);
            }
        }
        return block.mask(v, width);
    }
};

// Losing upper bits is allowed anywhere in a 32-bit expression. A 64-bit
// consumer must never silently use the untruncated intermediate instead.
const Form = struct {
    row: Row,
    narrowed: bool = false,

    fn lift(b: *const Block, forms: []const ?Form, e: ir.Expr) ?Form {
        if (e.op == .constant) return .{ .row = .{ .bias = e.imm } };
        if (e.a == ir.none or e.b == ir.none) return null;
        const x = forms[e.a] orelse return null;
        const y = forms[e.b] orelse return null;
        var out = Form{ .row = .{}, .narrowed = x.narrowed or y.narrowed };
        switch (e.op) {
            .and_ => {
                if (b.constant(e.b) != low) return null;
                out.narrowed = true;
                out.row = x.row;
            },
            .add, .sub => {
                out.row = x.row;
                out.row.accumulate(&y.row, if (e.op == .sub) full else 1);
            },
            .shl => {
                const shift = b.constant(e.b) orelse return null;
                out.row.accumulate(&x.row, @as(u64, 1) << @truncate(shift));
            },
            .mul => out.row.accumulate(&x.row, b.constant(e.b) orelse return null),
            else => return null,
        }
        return out;
    }

    fn width(f: *const Form, b: *const Block, r: Ref) ?u8 {
        if (!f.narrowed) return 64;
        // The only supported truncation is AND 0xffffffff. A narrowed
        // expression must finish with that mask to discard upper carries.
        return if (r >= ir.slots and b.nodes.items[r - ir.slots].e.op == .and_) 32 else null;
    }
};

pub const Batch = struct {
    gate: Block,
    prefix: Block,
    trips: u32,
    unrolled: bool = false,
};

// Substitute the previous trip's outputs for this trip's inputs. Reuse
// value numbering across iterations and let liveness drop intermediate
// flags, induction tests and overwritten registers. For invariant read
// translations, share only the address. Emit each data load in order.
fn unroll(gpa: std.mem.Allocator, b: *const Block, skip: u32) !Block {
    var prefix = Block.init(gpa, b.start);
    const refs = try gpa.alloc(Ref, ir.slots + b.nodes.items.len);
    for (0..skip) |lap| {
        @memcpy(refs[0..ir.slots], &prefix.state);
        for (b.nodes.items, ir.slots..) |*n, i| {
            if (n.live == .dead) continue;
            const e = n.e;
            refs[i] = switch (e.op) {
                .probe_read => blk: {
                    if (lap != 0) continue;
                    const result: Ref = @intCast(ir.slots + prefix.nodes.items.len);
                    // The preheader's pointer has a dedicated local. This
                    // is a use of it, never a second speculative probe.
                    try prefix.nodes.append(gpa, .{
                        .e = .{ .op = .probe_read, .imm = if (n.hoisted) 0 else e.imm },
                        .translation = if (n.hoisted) n else n.translation.?,
                        .live = .hot,
                    });
                    break :blk result;
                },
                .load => try prefix.effect(.{ .op = .load, .a = refs[e.a], .imm = e.imm }, null),
                .constant, .rip, .control => try prefix.value(e),
                .extend8, .extend16, .extend32, .popcnt, .bswap => try prefix.unary(e.op, refs[e.a]),
                .select => try prefix.select(refs[e.c], refs[e.a], refs[e.b]),
                .fs, .gs => unreachable,
                else => try prefix.binary(e.op, refs[e.a], refs[e.b]),
            };
        }
        for (b.state[0..16], 0..) |r, i| {
            if (b.changed & b.inputs & ir.bit(i) != 0) prefix.state[i] = refs[r];
        }
    }
    prefix.analyze(ir.all);
    return prefix;
}

fn op(b: *const Block, r: Ref, kind: ir.Op) ?ir.Expr {
    if (r < ir.slots or r == ir.none) return null;
    const e = b.nodes.items[r - ir.slots].e;
    return if (e.op == kind) e else null;
}

// Recognize the SSA predicate itself. A compare and branch can be lowered
// to < or >= (including biased signed order), while arithmetic JNZ tests
// a single result for zero.
const Test = struct {
    a: Ref,
    b: Ref = ir.none,
    inverted: bool = false,

    fn recognize(block: *const Block) ?Test {
        var r = block.condition;
        const invert = op(block, r, .xor);
        if (invert) |flip| {
            if (block.constant(flip.b) != 1) return null;
            r = flip.a;
        }
        if (op(block, r, .lt)) |lt| return .{ .a = lt.a, .b = lt.b, .inverted = invert != null };
        if (invert == null) return null;
        const zero = op(block, r, .eq) orelse return null;
        if (block.constant(zero.b) != 0) return null;
        return .{ .a = zero.a };
    }
};

fn stride(row: *const Row, step: *const [16]Row, mask: u64) ?u64 {
    const next = row.compose(step);
    if (!row.sameTerms(&next, mask)) return null;
    return (next.bias -% row.bias) & mask;
}

// Return the last value tested by the skipped prefix. Guard against wrap
// so the values form an ordinary straight line between these endpoints.
fn lastValue(gate: *Block, first: Ref, bits: u8, delta: u64, skip: u32) !?Ref {
    if (skip == 1 or delta == 0) return first;
    const mask = ir.widthMask(bits);
    const descending = delta > mask / 2;
    const magnitude = if (descending) (0 -% delta) & mask else delta;
    if (magnitude > mask / (skip - 1)) return null;
    const distance = magnitude * (skip - 1);
    const wrap = if (descending)
        try gate.binary(.lt, first, try gate.imm(distance))
    else
        try gate.binary(.lt, try gate.imm(mask - distance), first);
    gate.condition = try gate.binary(.or_, gate.condition, wrap);
    return try gate.mask(try gate.binary(if (descending) .sub else .add, first, try gate.imm(distance)), bits);
}

pub fn plan(gpa: std.mem.Allocator, b: *const Block, read_loops: bool) !?Batch {
    if (b.condition == ir.none or b.taken != b.start or b.reads >> 16 != 0 or b.changed >> ir.vector_start != 0) return null;
    const trips = kw.poll_interval / b.count;
    if (trips < 2) return null;
    const predicate = Test.recognize(b) orelse return null;
    const forms = try gpa.alloc(?Form, ir.slots + b.nodes.items.len);
    for (0..16) |i| forms[i] = .{ .row = Row.arg(i) };
    @memset(forms[16..ir.slots], null);
    var uses: ?@import("uses.zig").Uses = null;
    for (b.nodes.items, ir.slots..) |n, i| {
        if (n.e.op == .fs or n.e.op == .gs) return null;
        if (n.e.op.ordered()) {
            if (!read_loops) return null;
            switch (n.e.op) {
                .probe_read => if (!n.hoisted and !(n.translation orelse return null).hoisted) return null,
                .load => {
                    if (uses == null) uses = try @import("uses.zig").Uses.init(b);
                    if (uses.?.heads[i] == ir.none) return null;
                },
                else => return null,
            }
        }
        forms[i] = Form.lift(b, forms, n.e);
    }
    const a = forms[predicate.a] orelse return null;
    var bits = a.width(b, predicate.a) orelse return null;
    var bound = Row{};
    if (predicate.b != ir.none) {
        const rhs = forms[predicate.b] orelse return null;
        const width = rhs.width(b, predicate.b) orelse return null;
        if (width != bits) {
            // Never truncate an arbitrary 64-bit operand to match a
            // narrower peer. A folded constant must fit the same domain.
            const wide = if (width == 64) predicate.b else predicate.a;
            if ((b.constant(wide) orelse return null) > low) return null;
            bits = 32;
        }
        bound = rhs.row;
    }
    const counter = &a.row;
    const mask = ir.widthMask(bits);
    var step: [16]Row = undefined;
    var widths: [16]u8 = undefined;
    var nonlinear = uses != null;
    for (b.state[0..16], 0..) |r, i| {
        if (forms[r]) |form| {
            if (form.width(b, r)) |width| {
                widths[i] = width;
                step[i] = form.row;
                continue;
            }
        }
        // An unknown update can be ignored in the test only if its
        // coefficient vanishes. The stride proof below checks all inputs,
        // including whether any unknown reappears on subsequent trips.
        if ((counter.coef[i] | bound.coef[i]) & mask != 0) return null;
        nonlinear = true;
        step[i] = Row.arg(i);
        widths[i] = 64;
    }
    const skip = trips - 1;
    var gate = Block.init(gpa, b.start);
    gate.condition = try gate.imm(0);

    // A zero-extending 32-bit write may feed a 64-bit value on the next
    // trip. Only simple inductions proven not to wrap may cross that edge.
    for (step, 0..) |row, j| {
        if (widths[j] == 64) continue;
        var wide = bits == 64 and (counter.coef[j] | bound.coef[j]) != 0;
        if (!nonlinear) for (step, widths) |other, width| {
            if (width == 64 and other.coef[j] != 0) wide = true;
        };
        if (!wide) continue;
        if (!row.sameTerms(&Row.arg(j), low)) return null;
        const increment: i64 = @as(i32, @bitCast(@as(u32, @truncate(row.bias))));
        step[j] = Row.arg(j);
        step[j].bias = @bitCast(increment);
        const span = @abs(increment) * skip;
        if (span > low) return null;
        const min = if (increment < 0) span else 0;
        const value = try gate.binary(.sub, @intCast(j), try gate.imm(min));
        const wrap = try gate.binary(.lt, try gate.imm(low - span), value);
        gate.condition = try gate.binary(.or_, gate.condition, wrap);
    }
    const delta = stride(counter, &step, mask) orelse return null;
    const first = try counter.materialize(&gate, bits);
    var exits: Ref = undefined;
    if (predicate.b == ir.none and (delta == 1 or delta == mask)) {
        // A unit step gives the exact distance to zero even across wrap.
        const distance = if (delta == 1)
            try gate.mask(try gate.binary(.sub, try gate.imm(0), first), bits)
        else
            first;
        exits = try gate.binary(.lt, distance, try gate.imm(skip));
    } else {
        const last = try lastValue(&gate, first, bits, delta, skip) orelse return null;
        if (predicate.b == ir.none) {
            const zero = try gate.imm(0);
            exits = try gate.binary(.or_, try gate.binary(.eq, first, zero), try gate.binary(.eq, last, zero));
        } else {
            // Both operands move linearly without wrap. The comparison
            // holds throughout the prefix iff it holds at both endpoints.
            const limit_delta = stride(&bound, &step, mask) orelse return null;
            const limit = try bound.materialize(&gate, bits);
            const end = try lastValue(&gate, limit, bits, limit_delta, skip) orelse return null;
            const start_lt = try gate.binary(.lt, first, limit);
            const end_lt = try gate.binary(.lt, last, end);
            exits = if (predicate.inverted)
                try gate.binary(.or_, start_lt, end_lt)
            else
                try gate.binary(.xor, try gate.binary(.and_, start_lt, end_lt), try gate.imm(1));
        }
    }
    gate.condition = try gate.binary(.or_, gate.condition, exits);
    gate.analyze(0);

    if (nonlinear) return .{
        .gate = gate,
        .prefix = try unroll(gpa, b, skip),
        .trips = trips,
        .unrolled = true,
    };
    var power = step;
    for (1..skip) |_| {
        const prior = power;
        for (&power, &step) |*out, *row| out.* = row.compose(&prior);
    }
    var prefix = Block.init(gpa, b.start);
    for (power, widths, 0..) |row, width, i| {
        if (b.changed & b.inputs & ir.bit(i) == 0) continue;
        prefix.state[i] = try row.materialize(&prefix, width);
    }
    prefix.analyze(ir.all);
    return .{ .gate = gate, .prefix = prefix, .trips = trips };
}

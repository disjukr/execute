// SPDX-License-Identifier: GPL-2.0-or-later
//! Sparse conditional constant propagation over block arguments. Only
//! feasible edges contribute to a join. A reachable argument starts out
//! constant or varying and can lose its constant at most once, including
//! when a back edge becomes feasible after visiting the loop header.
const std = @import("std");
const ir = @import("ir.zig");
const Graph = @import("graph.zig").Graph;
const rewrite = @import("rewrite.zig");
const Constants = rewrite.Constants;
const varying: Constants = @splat(null);

const Input = struct {
    reachable: bool = false,
    pending: bool = false,
    values: Constants = varying,

    fn meet(in: *Input, from: *const Constants) bool {
        if (!in.reachable) {
            in.reachable = true;
            in.values = from.*;
            return true;
        }
        var changed = false;
        for (&in.values, from) |*old, next| {
            if (old.* != null and old.* != next) {
                old.* = null;
                changed = true;
            }
        }
        return changed;
    }
};

pub const Stats = struct {
    constants: u32 = 0,
    folded: u32 = 0,
    removed: u32 = 0,
};

fn evaluate(values: []const ?u64, e: ir.Expr) ?u64 {
    if (e.op.ordered()) return null;
    switch (e.op) {
        .constant => return e.imm,
        .rip, .fs, .gs => return null,
        .select => {
            const c = values[e.c] orelse return if (values[e.a] == values[e.b]) values[e.a] else null;
            return values[if (c != 0) e.a else e.b];
        },
        .popcnt, .extend8, .extend16, .extend32 => return ir.evaluateUnary(e.op, values[e.a] orelse return null),
        else => {
            if ((e.op == .mul or e.op == .and_) and (values[e.a] == 0 or values[e.b] == 0)) return 0;
            if (e.op == .lt and values[e.b] == 0) return 0;
            return ir.evaluate(e.op, values[e.a] orelse return null, values[e.b] orelse return null);
        },
    }
}

fn argument(r: ir.Ref) ir.Mask {
    return if (r < ir.slots) ir.bit(r) else 0;
}

fn used(b: *const ir.Block) ir.Mask {
    var inputs = argument(b.target) | argument(b.condition);
    for (b.state, 0..) |r, i| {
        if (r != i) inputs |= argument(r);
    }
    for (b.nodes.items) |n| inputs |= argument(n.e.a) | argument(n.e.b) | argument(n.e.c);
    return inputs;
}

pub fn run(gpa: std.mem.Allocator, g: *Graph) !Stats {
    var stats = Stats{};
    if (g.blocks.len < 2) return stats;
    const inputs = try gpa.alloc(Input, g.blocks.len);
    @memset(inputs, .{});
    var work: std.ArrayList(u32) = .empty;
    try work.append(gpa, 0);
    inputs[0].reachable = true;
    var max: usize = 0;
    for (g.blocks) |b| max = @max(max, b.nodes.items.len);
    const values = try gpa.alloc(?u64, ir.slots + max);
    while (work.pop()) |i| {
        const b = &g.blocks[i];
        inputs[i].pending = false;
        var result = varying;
        var condition: ?u64 = null;
        // A scan can advance arguments implicitly before the scalar IR.
        // Do not infer values from a single scalar iteration.
        if (b.scan == null) {
            values[0..ir.slots].* = inputs[i].values;
            for (b.nodes.items, ir.slots..) |n, r| values[r] = evaluate(values, n.e);
            for (&result, b.state) |*k, r| k.* = values[r];
            if (b.condition != ir.none) condition = values[b.condition];
        }
        for (g.edges(b), 0..) |to, taken| {
            if (to == ir.none) continue;
            if (condition) |c| {
                if ((c != 0) != (taken != 0)) continue;
            }
            const next = &inputs[to];
            if (next.meet(&result) and !next.pending) {
                try work.append(gpa, to);
                next.pending = true;
            }
        }
    }

    // Preserve the physical span for live-code validation and all original
    // guest offsets for RIP-relative operands, budgets and side exits.
    var count: u32 = 0;
    for (g.blocks, inputs) |*b, *in| {
        const pc: usize = @intCast(b.start);
        if (!in.reachable) {
            g.index[pc] = ir.none;
            stats.removed += 1;
            continue;
        }
        if (b.scan == null) {
            const needed = used(b);
            var any = false;
            for (&in.values, 0..) |*k, j| {
                if (needed & ir.bit(j) == 0) k.* = null;
                if (k.* != null) {
                    stats.constants += 1;
                    any = true;
                }
            }
            if (any) {
                const conditional = b.condition != ir.none;
                try rewrite.block(b, &in.values, null);
                if (conditional and b.condition == ir.none) stats.folded += 1;
            }
        }
        g.index[pc] = count;
        g.blocks[count] = b.*;
        count += 1;
    }
    g.blocks = g.blocks[0..count];
    return stats;
}

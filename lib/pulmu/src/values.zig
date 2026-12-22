// SPDX-License-Identifier: GPL-2.0-or-later
//! Value numbers are function-wide. At a join retain an identity only
//! when every incoming edge delivers it. Cyclic arguments get distinct
//! phi identities unless the entire natural loop leaves the slot alone.
const std = @import("std");
const ir = @import("ir.zig");
const Flow = @import("flow.zig").Flow;
const Graph = @import("graph.zig").Graph;
const rewrite = @import("rewrite.zig");
const Ref = ir.Ref;
const none = ir.none;
const Allocator = std.mem.Allocator;

const Numbers = struct {
    exprs: std.AutoHashMapUnmanaged(ir.Expr, Ref) = .empty,
    count: Ref = 0,

    fn fresh(n: *Numbers) Ref {
        n.count += 1;
        return n.count - 1;
    }

    fn intern(n: *Numbers, gpa: Allocator, ids: []const Ref, expr: ir.Expr) !Ref {
        // Loads always get fresh identities, even across a pair of
        // provably identical translations. Guest memory is shared.
        if (expr.op.ordered()) return n.fresh();
        var key = expr;
        if (key.a != none) key.a = ids[key.a];
        if (key.b != none) key.b = ids[key.b];
        if (key.c != none) key.c = ids[key.c];
        switch (key.op) {
            .add, .mul, .and_, .or_, .xor, .eq => if (key.a > key.b) {
                std.mem.swap(Ref, &key.a, &key.b);
            },
            else => {},
        }
        const entry = try n.exprs.getOrPut(gpa, key);
        if (!entry.found_existing) entry.value_ptr.* = n.fresh();
        return entry.value_ptr.*;
    }
};

pub const Values = struct {
    blocks: [][]Ref,
    count: u32,

    pub fn init(gpa: Allocator, g: Graph, flow: Flow) !Values {
        var numbers = Numbers{};
        const blocks = try gpa.alloc([]Ref, g.blocks.len);
        for (flow.order) |i| {
            const b = &g.blocks[i];
            const ids = try gpa.alloc(Ref, ir.slots + b.nodes.items.len);
            blocks[i] = ids;
            for (0..ir.slots) |slot| {
                var same: Ref = none;
                if (i != 0 and b.scan == null) {
                    const header = flow.info[i];
                    for (header.preds.items) |p| {
                        if (flow.info[p].rank >= header.rank) {
                            if (header.loop == i and flow.dominates(i, p) and header.writes & ir.bit(slot) == 0)
                                continue;
                            same = none;
                            break;
                        }
                        const value = blocks[p][g.blocks[p].state[slot]];
                        if (same != none and same != value) {
                            same = none;
                            break;
                        }
                        same = value;
                    }
                }
                ids[slot] = if (same == none) numbers.fresh() else same;
            }
            for (b.nodes.items, ir.slots..) |n, r| ids[r] = try numbers.intern(gpa, ids, n.e);
        }
        return .{ .blocks = blocks, .count = numbers.count };
    }
};

fn unchanged(ids: []const Ref, state: *const ir.State) bool {
    for (state, 0..) |r, i| if (r != i and ids[r] == ids[i]) return true;
    return false;
}

fn redundantTransfer(b: *const ir.Block, ids: []const Ref) bool {
    if (unchanged(ids, &b.state)) return true;
    for (b.nodes.items) |n| {
        if (n.guard) |s| if (unchanged(ids, &s.state)) return true;
    }
    return false;
}

// Reuse a value in a live argument. The argument is a parallel copy on
// every incoming edge. This works across diamonds without introducing a
// speculative computation or reserving a local for every expression.
pub fn eliminate(gpa: Allocator, g: Graph, flow: Flow, transfers: *u32) !u32 {
    if (g.blocks.len < 2) return 0;
    const values = try Values.init(gpa, g, flow);
    const available = try gpa.alloc(Ref, values.count);
    @memset(available, none);
    var saved: u32 = 0;
    for (flow.order[1..]) |i| {
        const b = &g.blocks[i];
        if (b.scan != null) continue;
        const ids = values.blocks[i];
        const used = b.arguments();
        var substitutions: ?[]Ref = null;
        for (ids, 0..) |id, r| {
            if (r < ir.slots) {
                if (available[id] == none) {
                    available[id] = @intCast(r);
                    continue;
                }
                if (used & ir.bit(r) == 0) continue;
            } else {
                if (available[id] == none) continue;
                const op = b.nodes.items[r - ir.slots].e.op;
                if (op == .constant or op == .rip) continue;
            }
            if (substitutions == null) {
                substitutions = try gpa.alloc(Ref, ids.len);
                @memset(substitutions.?, none);
            }
            substitutions.?[r] = available[id];
            saved += 1;
        }
        for (ids[0..ir.slots]) |id| available[id] = none;
        if (substitutions == null and redundantTransfer(b, ids)) {
            substitutions = try gpa.alloc(Ref, ids.len);
            @memset(substitutions.?, none);
        }
        if (substitutions) |table| {
            try rewrite.block(b, null, .{ .refs = table, .ids = ids, .transfers = transfers });
        }
    }
    return saved;
}

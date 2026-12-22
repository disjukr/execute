// SPDX-License-Identifier: GPL-2.0-or-later
//! Demand-built CFG analyses. Indices here are block IDs, never guest
//! offsets. Keep DFS off the Wasm stack for arbitrarily deep branch chains.
const std = @import("std");
const Graph = @import("graph.zig").Graph;
const ir = @import("ir.zig");
const none = ir.none;
const Allocator = std.mem.Allocator;

const Info = struct {
    preds: std.ArrayList(u32) = .empty,
    rank: u32 = none,
    idom: u32 = none,
    child: u32 = none,
    sibling: u32 = none,
    begin: u32 = 0,
    end: u32 = 0,
    loop: u32 = none, // innermost enclosing natural loop, possibly self
    parent: u32 = none,
    visited: u32 = none,
    writes: ir.Mask = 0,
};

pub const Flow = struct {
    info: []Info,
    order: []const u32,
    loops: u32 = 0,

    pub fn init(gpa: Allocator, g: Graph) !Flow {
        const info = try gpa.alloc(Info, g.blocks.len);
        @memset(info, .{});
        const ids = try gpa.alloc(u32, g.blocks.len);
        const Frame = struct { block: u32, edge: usize = 0 };
        var stack: std.ArrayList(Frame) = .empty;
        try stack.append(gpa, .{ .block = 0 });
        info[0].rank = 0;
        var n: usize = 0;
        while (stack.items.len > 0) {
            const top = &stack.items[stack.items.len - 1];
            const i = top.block;
            const edges = g.edges(&g.blocks[i]);
            if (top.edge < edges.len) {
                const to = edges[top.edge];
                top.edge += 1;
                if (to == none or (top.edge == 2 and to == edges[0])) continue;
                try info[to].preds.append(gpa, i);
                if (info[to].rank != none) continue;
                info[to].rank = 0;
                try stack.append(gpa, .{ .block = to });
            } else {
                _ = stack.pop();
                ids[n] = i;
                n += 1;
            }
        }
        const order = ids[0..n];
        std.mem.reverse(u32, order);
        for (order, 0..) |i, rank| info[i].rank = @intCast(rank);
        var flow = Flow{ .info = info, .order = order };
        flow.dominators();
        return flow;
    }

    fn intersect(f: Flow, x: u32, y: u32) u32 {
        var a = x;
        var b = y;
        while (a != b) {
            while (f.info[a].rank > f.info[b].rank) a = f.info[a].idom;
            while (f.info[b].rank > f.info[a].rank) b = f.info[b].idom;
        }
        return a;
    }

    fn dominators(f: Flow) void {
        f.info[0].idom = 0;
        var changed = true;
        while (changed) {
            changed = false;
            for (f.order[1..]) |i| {
                const b = &f.info[i];
                var parent: u32 = none;
                for (b.preds.items) |p| {
                    if (f.info[p].idom == none) continue;
                    parent = if (parent == none) p else f.intersect(parent, p);
                }
                if (parent == b.idom) continue;
                b.idom = parent;
                changed = true;
            }
        }
        for (f.order[1..]) |i| {
            const b = &f.info[i];
            const parent = &f.info[b.idom];
            b.sibling = parent.child;
            parent.child = i;
        }
        // Preorder intervals make each dominance query constant time.
        var tick: u32 = 0;
        var cursor: u32 = 0;
        while (true) {
            const b = &f.info[cursor];
            b.begin = tick;
            tick += 1;
            if (b.child != none) {
                cursor = b.child;
                continue;
            }
            while (true) {
                const done = &f.info[cursor];
                done.end = tick;
                if (cursor == 0) return;
                if (done.sibling != none) {
                    cursor = done.sibling;
                    break;
                }
                cursor = done.idom;
            }
        }
    }

    pub fn dominates(f: Flow, a: u32, b: u32) bool {
        const parent = f.info[a];
        const child = f.info[b];
        return parent.begin <= child.begin and child.begin < parent.end and child.rank != none;
    }

    // Visit inner headers first. Merge all latches of a single header
    // before finding its parent. Non-dominating edges of irreducible
    // cycles are never assumed to form a loop.
    pub fn findLoops(f: *Flow, gpa: Allocator, g: Graph) !void {
        var work: std.ArrayList(u32) = .empty;
        var cursor = f.order.len;
        while (cursor > 0) {
            cursor -= 1;
            const h = f.order[cursor];
            const header = &f.info[h];
            for (header.preds.items) |p| {
                if (f.dominates(h, p)) try work.append(gpa, p);
            }
            if (work.items.len == 0) continue;
            f.loops += 1;
            try work.append(gpa, h);
            while (work.pop()) |i| {
                const b = &f.info[i];
                if (b.visited == h) continue;
                b.visited = h;
                if (b.loop == none) {
                    b.loop = h;
                } else if (b.loop == i and b.parent == none) {
                    b.parent = h;
                }
                header.writes |= writes(&g.blocks[i]);
                if (i != h) try work.appendSlice(gpa, b.preds.items);
            }
        }
    }
};

pub fn writes(b: *const ir.Block) ir.Mask {
    var mask: ir.Mask = 0;
    for (b.state, 0..) |r, i| {
        if (r != i) mask |= ir.bit(i);
    }
    if (b.scan) |scan| {
        mask |= ir.bit(scan.index);
        if (scan.remaining) |r| mask |= ir.bit(r);
        if (scan.right != null and scan.limit == null) mask |= ir.bit(scan.right.?);
    }
    return mask;
}

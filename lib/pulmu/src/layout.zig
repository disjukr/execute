// SPDX-License-Identifier: GPL-2.0-or-later
//! Nest single-entry loops in address order. Each forward jump has a
//! block ending at its destination. Each back edge targets a Wasm loop.
//! Crossed loops and entries into a loop body use a dispatch loop.
const std = @import("std");
const Graph = @import("graph.zig").Graph;
const ir = @import("ir.zig");
const Code = @import("wasm.zig").Code;

const Label = struct {
    earliest: usize = std.math.maxInt(usize),
    end: usize = 0,
    parent: usize = 0,
    children: usize = 0,
    base: usize = 0,
    self: bool = false,
};

pub const Layout = struct {
    labels: []Label,
    dispatch: bool = false,
    depth: usize = 0,

    pub fn init(gpa: std.mem.Allocator, g: Graph) !Layout {
        const n = g.blocks.len;
        const labels = try gpa.alloc(Label, n + 1);
        @memset(labels, .{});
        for (g.blocks, 0..) |b, i| {
            const next = if (b.target == ir.none) g.blockIndex(b.next) else ir.none;
            const taken = if (b.condition != ir.none) g.blockIndex(b.taken) else ir.none;
            for ([_]u32{ next, taken }) |to| {
                if (to == ir.none or to == i + 1) continue;
                const l = &labels[to];
                if (to <= i) {
                    l.end = i + 1;
                    if (to == i) l.self = true;
                } else l.earliest = @min(l.earliest, i);
            }
        }

        // A forward label belongs to the innermost enclosing loop. A loop
        // header itself is reached through a label in its parent scope.
        var parent = n;
        for (labels[0..n], 0..) |*l, i| {
            while (parent != n and labels[parent].end <= i) parent = labels[parent].parent;
            if (parent != n and (l.earliest < parent or l.end > labels[parent].end)) {
                for (labels[0..n], 0..) |*slot, j|
                    slot.* = .{ .base = n - j, .end = @intFromBool(slot.self) };
                return .{ .labels = labels[0..n], .dispatch = true };
            }
            l.parent = parent;
            if (l.earliest != std.math.maxInt(usize)) labels[parent].children += 1;
            l.base = labels[parent].children;
            if (l.end != 0) parent = i;
        }
        // .base is the number of labels remaining above the common exit
        // after closing the incoming forward label, before opening a loop.
        for (labels[0..n]) |*l| {
            const outer = labels[l.parent];
            const inherited = if (l.parent == n) 0 else outer.base + 1;
            l.base = inherited + outer.children - l.base;
        }
        return .{ .labels = labels[0..n], .depth = labels[n].children };
    }

    fn openBlocks(c: *Code, n: usize) void {
        for (0..n) |_| c.bytes("\x02\x40");
    }

    pub fn begin(l: *Layout, c: *Code, cursor: usize) void {
        c.bytes("\x02\x40"); // common exit
        if (!l.dispatch) return openBlocks(c, l.depth);
        c.bytes("\x03\x40");
        const n = l.labels.len;
        openBlocks(c, n);
        l.depth = 1 + n;
        c.get(cursor);
        c.byte(0xa7);
        c.indexed(0x0e, n);
        for (0..n) |i| c.uint(i);
        c.uint(n + 1);
    }

    pub fn hasLoop(l: Layout, i: usize) bool {
        return l.labels[i].end != 0;
    }

    pub fn preheader(l: *Layout, c: *Code, i: usize) void {
        const label = l.labels[i];
        std.debug.assert(l.depth >= label.base);
        for (label.base..l.depth) |_| c.byte(0x0b);
        l.depth = label.base;
    }

    pub fn start(l: *Layout, c: *Code, i: usize) void {
        const label = l.labels[i];
        if (label.end != 0) {
            c.bytes("\x03\x40");
            openBlocks(c, label.children);
            l.depth += 1 + label.children;
        }
    }

    pub fn jump(l: Layout, c: *Code, cursor: usize, from: usize, to: usize, conditional: bool) void {
        if (to == from + 1) {
            std.debug.assert(!conditional);
            return;
        }
        const depth = if (l.dispatch and to < from) blk: {
            c.lit(to);
            c.set(cursor);
            break :blk 1;
        } else l.labels[to].base + 1;
        std.debug.assert(l.depth >= depth);
        c.indexed(if (conditional) 0x0d else 0x0c, l.depth - depth);
    }

    pub fn finish(l: Layout, c: *Code) void {
        for (0..l.depth + 1) |_| c.byte(0x0b);
    }
};

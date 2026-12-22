// SPDX-License-Identifier: GPL-2.0-or-later
//! Recover unambiguous hot edges from a sampled exit and instruction
//! count. The sample influences fallthrough only. Both arms, all guards
//! and every instruction charge survive a stale or ambiguous profile.
const std = @import("std");
const ir = @import("ir.zig");
const Graph = @import("graph.zig").Graph;

const Bounds = struct {
    min: u32 = ir.none,
    max: u32 = 0,

    fn include(r: *Bounds, next: Bounds, cost: u32) void {
        if (next.min == ir.none) return;
        r.min = @min(r.min, next.min + cost);
        r.max = @max(r.max, next.max + cost);
    }

    fn matches(r: Bounds, count: u32) bool {
        return r.min <= count and count <= r.max;
    }
};

const Info = struct {
    preds: u32 = 0,
    placed: bool = false,
    suffix: Bounds = .{},
};

// A dynamic return could lead anywhere. A branch to a known address
// can contribute only if that address agrees with the observed exit.
fn range(info: []const Info, to: u32, target: u64, exit: ?u64) Bounds {
    if (to != ir.none) return info[to].suffix;
    if (exit != null and target != exit.?) return .{};
    return .{ .min = 0 };
}

fn successor(b: *const ir.Block, yes: bool, info: []const Info, to: u32, exit: ?u64) Bounds {
    if (b.target != ir.none) return .{ .min = 0 };
    return range(info, to, if (yes) b.taken else b.next, exit);
}

// Retain forward edge order. A join may move only after all its incoming
// blocks have been emitted. Loop headers stay with the existing natural
// loop layout, and disjoint cold regions retain their original ordering.
pub fn arrange(gpa: std.mem.Allocator, g: *Graph, length: u32, displacement: i64) !u32 {
    const n = g.blocks.len;
    if (length == 0 or length > g.span.len or n < 3 or g.linked) return 0;
    const exit: ?u64 = if (displacement == 0) null else g.blocks[0].start +% @as(u64, @bitCast(displacement));
    const info = try gpa.alloc(Info, n);
    @memset(info, .{});
    var i = n;
    while (i != 0) {
        i -= 1;
        const b = &g.blocks[i];
        for (g.edges(b), 0..) |to, arm| {
            if (arm == 1 and b.condition == ir.none) continue;
            if (to != ir.none) {
                if (to <= i) return 0;
                info[to].preds += 1;
            }
            info[i].suffix.include(successor(b, arm != 0, info, to, exit), b.count);
        }
    }
    if (!info[0].suffix.matches(length)) return 0;

    const order = try gpa.alloc(u32, n);
    var used: usize = 0;
    var improved: u32 = 0;
    var index: u32 = 0;
    var remaining = length;
    while (true) {
        const b = &g.blocks[index];
        info[index].placed = true;
        order[used] = index;
        used += 1;
        remaining -= b.count;
        if (remaining == 0) break;
        const edges = g.edges(b);
        for (edges) |to| if (to != ir.none) {
            info[to].preds -= 1;
        };
        const no = successor(b, false, info, edges[0], exit).matches(remaining);
        const yes = b.condition != ir.none and successor(b, true, info, edges[1], exit).matches(remaining);
        if (no == yes) break;
        const next = edges[@intFromBool(yes)];
        if (next == ir.none or info[next].preds != 0) break;
        if (next != index + 1) improved += 1;
        index = next;
    }
    if (improved == 0) return 0;
    for (info, 0..) |block, j| {
        if (block.placed) continue;
        order[used] = @intCast(j);
        used += 1;
    }
    const blocks = try gpa.alloc(ir.Block, n);
    for (blocks, order, 0..) |*b, from, j| {
        b.* = g.blocks[from];
        g.index[@intCast(b.start)] = @intCast(j);
    }
    g.blocks = blocks;
    return improved;
}

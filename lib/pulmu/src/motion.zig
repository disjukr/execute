// SPDX-License-Identifier: GPL-2.0-or-later
//! Move pure loop-invariant expressions into the structured loop's
//! preheader. No guest access, probe, condition guard or sequence counter
//! may move, even when its address is loop invariant.
const std = @import("std");
const ir = @import("ir.zig");
const Flow = @import("flow.zig").Flow;
const Graph = @import("graph.zig").Graph;
const Layout = @import("layout.zig").Layout;
const Uses = @import("uses.zig").Uses;

const ordered = ir.all + 1;
const Move = struct { block: u32, node: u32 };
const Group = std.ArrayList(Move);

pub const Plan = struct {
    groups: []Group = &.{},
    moved: u32 = 0,

    pub fn init(gpa: std.mem.Allocator, g: Graph, flow: Flow, layout: Layout) !Plan {
        // A dispatch loop can enter a block without passing a Wasm
        // preheader. Conservative fallback keeps all expressions in place.
        if (layout.dispatch or flow.loops == 0) return .{};
        var plan = Plan{ .groups = try gpa.alloc(Group, g.blocks.len) };
        @memset(plan.groups, .empty);
        for (flow.order) |i| {
            const inner = flow.info[i].loop;
            if (inner == ir.none) continue;
            const b = &g.blocks[i];
            const deps = try gpa.alloc(ir.Mask, ir.slots + b.nodes.items.len);
            for (0..ir.slots) |r| deps[r] = ir.bit(r);
            const where = try gpa.alloc(u32, b.nodes.items.len);
            @memset(where, ir.none);
            var any = false;
            for (b.nodes.items, ir.slots..) |*n, r| {
                deps[r] = ordered;
                if (n.live != .hot or n.e.op.ordered()) continue;
                var mask: ir.Mask = 0;
                for ([_]ir.Ref{ n.e.a, n.e.b, n.e.c }) |ref| {
                    if (ref != ir.none) mask |= deps[ref];
                }
                deps[r] = mask;
                if (mask & ordered != 0 or n.e.op == .constant or n.e.op == .rip) continue;
                var header = inner;
                while (header != ir.none) : (header = flow.info[header].parent) {
                    if (flow.info[header].writes & mask != 0 or !layout.hasLoop(header)) break;
                    where[r - ir.slots] = header;
                }
                if (where[r - ir.slots] == ir.none) continue;
                n.hoisted = true;
                any = true;
                plan.moved += 1;
            }
            if (!any) continue;
            const uses = try Uses.init(b);
            for (b.nodes.items, 0..) |*n, j| {
                if (!n.hoisted) continue;
                // A single user in the same preheader can consume its
                // operand directly from the stack. Exit users need a local.
                if (n.uses == 1) {
                    var it = uses.consumers(@intCast(j + ir.slots));
                    if (it.next()) |ref| {
                        if (where[ref - ir.slots] == where[j]) {
                            n.local = ir.none;
                            continue;
                        }
                    }
                }
                try plan.groups[where[j]].append(gpa, .{ .block = i, .node = @intCast(j) });
            }
        }
        return plan;
    }
};

// SPDX-License-Identifier: GPL-2.0-or-later
//! Move pure invariants and the first read translation of a structured
//! loop header to its preheader. Guest data and all stores stay in place.
const std = @import("std");
const ir = @import("ir.zig");
const Flow = @import("flow.zig").Flow;
const Graph = @import("graph.zig").Graph;
const Layout = @import("layout.zig").Layout;
const Uses = @import("uses.zig").Uses;

const ordered = ir.all + 1;
const Move = struct { block: u32, node: u32 };
const Group = std.ArrayList(Move);

// A header always executes on loop entry. The first read probe can
// fail here with exactly its original snapshot. Later laps retain the
// same CPU TLB under the mapping lease and still poll both epochs.
fn headerProbe(b: *const ir.Block, n: *const ir.Node) bool {
    if (b.scan != null or n.e.op != .probe_read or n.translation != null) return false;
    const guard = n.guard orelse return false;
    if (guard.retired != 0 or guard.offset != b.start) return false;
    for (guard.state, 0..) |v, slot| if (v != slot) return false;
    return true;
}

pub const Plan = struct {
    groups: []Group = &.{},
    moved: u32 = 0,
    probes: u32 = 0,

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
            var first = true;
            for (b.nodes.items, ir.slots..) |*n, r| {
                deps[r] = ordered;
                if (n.e.op.ordered()) {
                    const eligible = first and i == inner and n.live == .hot and headerProbe(b, n);
                    first = false;
                    if (!eligible or !layout.hasLoop(i)) continue;
                    const mask = deps[n.e.a];
                    if (mask & (ordered | flow.info[i].writes) != 0) continue;
                    where[r - ir.slots] = i;
                    n.hoisted = true;
                    any = true;
                    plan.probes += 1;
                    continue;
                }
                if (n.live != .hot) continue;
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
                if (!n.e.op.ordered() and n.uses == 1) {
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

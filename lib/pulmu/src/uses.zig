// SPDX-License-Identifier: GPL-2.0-or-later
//! Demand-built def-use chains for live expression consumers. The total
//! use count also includes block results and side-exit snapshots, which
//! are never mistaken for an ordinary expression consumer.
const std = @import("std");
const ir = @import("ir.zig");
const Use = struct { consumer: ir.Ref, next: ir.Ref };

pub const Uses = struct {
    heads: []ir.Ref,
    links: std.ArrayList(Use) = .empty,

    pub fn init(b: *const ir.Block) !Uses {
        var result = Uses{ .heads = try b.gpa.alloc(ir.Ref, ir.slots + b.nodes.items.len) };
        @memset(result.heads, ir.none);
        for (b.nodes.items, ir.slots..) |n, consumer| {
            if (n.live == .dead) continue;
            for ([3]ir.Ref{ n.e.a, n.e.b, n.e.c }) |operand| {
                if (operand == ir.none) continue;
                const head = &result.heads[operand];
                try result.links.append(b.gpa, .{ .consumer = @intCast(consumer), .next = head.* });
                head.* = @intCast(result.links.items.len - 1);
            }
        }
        return result;
    }

    pub const Iterator = struct {
        links: []const Use,
        cursor: ir.Ref,

        pub fn next(it: *Iterator) ?ir.Ref {
            if (it.cursor == ir.none) return null;
            const link = it.links[it.cursor];
            it.cursor = link.next;
            return link.consumer;
        }
    };

    pub fn consumers(u: Uses, r: ir.Ref) Iterator {
        return .{ .links = u.links.items, .cursor = u.heads[r] };
    }
};

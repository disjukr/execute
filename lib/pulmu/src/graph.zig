// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const kw = @import("kw");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
const lift = @import("lift.zig");

pub const Graph = struct {
    blocks: []ir.Block,
    index: []u32,
    span: []const u8,
    prefix: u32,
    changed: ir.Mask,
    loads: ir.Mask,

    pub fn blockIndex(g: Graph, offset: u64) u32 {
        return if (offset < g.index.len) g.index[@intCast(offset)] else ir.none;
    }

    pub fn successor(g: Graph, offset: u64) ?*ir.Block {
        const i = g.blockIndex(offset);
        return if (i == ir.none) null else &g.blocks[i];
    }

    pub fn build(gpa: std.mem.Allocator, bytes: []const u8, entry: u32) !?Graph {
        if (entry >= bytes.len) return null;
        const insns = try gpa.alloc(?x86.Insn, bytes.len + 1);
        @memset(insns, null);
        const leaders = try gpa.alloc(bool, bytes.len + 1);
        @memset(leaders, false);
        var queue: std.ArrayList(u32) = .empty;
        try queue.append(gpa, entry);
        var first = entry;
        var end: usize = 0;
        while (queue.pop()) |start| {
            var offset = start;
            var count: u32 = 0;
            leaders[start] = true;
            while (offset < bytes.len) {
                if (insns[offset] != null) {
                    leaders[offset] = true;
                    break;
                }
                if (count == kw.poll_interval) {
                    leaders[offset] = true;
                    count = 0;
                }
                const i = x86.at(bytes, offset) orelse break;
                first = @min(first, offset);
                insns[offset] = i;
                offset += i.raw.len;
                end = @max(end, offset);
                count += 1;
                if (i.endsPath()) break;
                if (i.isBranch()) {
                    if (i.kind == .branch) try queue.append(gpa, offset);
                    if (!i.external) try queue.append(gpa, @intCast(i.target));
                    break;
                }
            }
        }
        if (insns[entry] == null) return null;
        const index = try gpa.alloc(u32, bytes.len + 1);
        @memset(index, ir.none);
        var blocks: std.ArrayList(ir.Block) = .empty;
        var changed: ir.Mask = 0;
        // Keep block zero at the actual entry. Wrap to any reachable
        // earlier blocks without changing RIP-relative instruction offsets.
        const split = end - entry;
        for (0..end - first) |j| {
            const at = if (j < split) entry + j else first + (j - split);
            if (!leaders[at] or insns[at] == null) continue;
            index[at] = @intCast(blocks.items.len);
            var block = ir.Block.init(gpa, @intCast(at));
            var offset: u32 = @intCast(block.start);
            while (insns[offset]) |i| {
                offset += i.raw.len;
                block.next = offset;
                block.count += 1;
                try lift.instruction(&block, i, offset);
                if (i.isBranch() or i.endsPath() or leaders[offset]) break;
            }
            if (block.condition != ir.none) {
                if (block.constant(block.condition)) |taken| {
                    if (taken != 0) block.next = block.taken;
                    block.condition = ir.none;
                }
            }
            block.analyze(0);
            block.scan = @import("scan.zig").recognize(&block, insns);
            changed |= block.changed | block.saved;
            try blocks.append(gpa, block);
        }
        var g = Graph{
            .blocks = blocks.items,
            .index = index,
            .span = bytes[first..end],
            .prefix = entry - first,
            .changed = changed,
            .loads = changed,
        };
        for (g.blocks) |*b| {
            var mask: ir.Mask = 0;
            if (b.target == ir.none) {
                if (g.successor(b.next)) |next| mask |= next.inputs;
            }
            if (b.condition != ir.none) {
                if (g.successor(b.taken)) |taken| mask |= taken.inputs;
            }
            b.analyze(mask);
            g.loads |= b.reads;
        }
        g.loads &= g.blocks[0].inputs;
        return g;
    }
};

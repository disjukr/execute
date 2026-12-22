// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const kw = @import("kw");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
const lift = @import("lift.zig");

pub const Decoded = struct {
    insns: []const ?x86.Insn,
    leaders: []const bool,
    first: u32,
    entry: u32,
    end: usize,
    bytes: []const u8,
    calls: bool,
    call_end: ?u32,

    pub fn decode(gpa: std.mem.Allocator, bytes: []const u8, entry: u32) !?Decoded {
        return region(gpa, bytes, entry, bytes.len);
    }

    pub fn region(gpa: std.mem.Allocator, bytes: []const u8, entry: u32, boundary: usize) !?Decoded {
        if (entry >= bytes.len) return null;
        const insns = try gpa.alloc(?x86.Insn, bytes.len + 1);
        @memset(insns, null);
        const leaders = try gpa.alloc(bool, bytes.len + 1);
        @memset(leaders, false);
        var queue: std.ArrayList(u32) = .empty;
        try queue.append(gpa, entry);
        var first = entry;
        var end: usize = 0;
        var calls = false;
        var call_end: ?u32 = null;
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
                if (i.kind == .call) {
                    call_end = if (calls) null else offset;
                    calls = true;
                }
                if (i.endsPath()) break;
                if (i.isBranch()) {
                    if (i.kind == .branch) try queue.append(gpa, offset);
                    if (!i.external) {
                        // A jump alone cannot justify probing a second
                        // page on every invocation. Keep that edge as an
                        // exit unless a fall-through also reaches it.
                        if (offset <= boundary and i.target >= boundary) {
                            leaders[@intCast(i.target)] = true;
                        } else try queue.append(gpa, @intCast(i.target));
                    }
                    break;
                }
            }
        }
        if (insns[entry] == null) return null;
        return .{ .insns = insns, .leaders = leaders, .first = first, .entry = entry, .end = end, .bytes = bytes, .calls = calls, .call_end = call_end };
    }

    pub fn graph(d: Decoded, gpa: std.mem.Allocator) !Graph {
        return d.graphAt(gpa, 0, null, .none);
    }

    // A sampled call/return pair can lead into a full, branching
    // continuation. Keep guest PCs in the IR, and index only the bytes
    // of this span plus the separately checked inlined entry.
    pub const Rejoin = union(enum) { none, indirect, ret: u64 };

    pub fn graphAt(d: Decoded, gpa: std.mem.Allocator, origin: u64, header: ?ir.Block, rejoin: Rejoin) !Graph {
        const entry = d.entry;
        const bytes = d.bytes;
        const first = d.first;
        const end = d.end;
        const leaders = d.leaders;
        const insns = d.insns;
        const index = try gpa.alloc(u32, bytes.len + 1);
        @memset(index, ir.none);
        var blocks: std.ArrayList(ir.Block) = .empty;
        if (header) |b| try blocks.append(gpa, b);
        // Keep block zero at the actual entry. Wrap to any reachable
        // earlier blocks without changing RIP-relative instruction offsets.
        const split = end - entry;
        for (0..end - first) |j| {
            const at = if (j < split) entry + j else first + (j - split);
            if (!leaders[at] or insns[at] == null) continue;
            index[at] = @intCast(blocks.items.len);
            var block = ir.Block.init(gpa, origin + at);
            var offset: u32 = @intCast(at);
            while (insns[offset]) |instruction| {
                var i = instruction;
                if (i.isBranch()) i.target +%= origin;
                if (i.kind == .call and i.src == .imm) i.src.imm +%= origin;
                offset += i.raw.len;
                block.next = origin + offset;
                block.count += 1;
                if ((rejoin == .indirect and i.kind == .indirect) or (rejoin == .ret and i.kind == .ret)) {
                    // An unexpected destination side-exits before JMP or RET.
                    const expected = if (rejoin == .ret) rejoin.ret else header.?.start;
                    try lift.along(&block, i, block.next, expected);
                    block.next = expected;
                } else try lift.instruction(&block, i, block.next);
                if (i.isBranch() or i.endsPath() or leaders[offset]) break;
            }
            if (block.condition != ir.none) {
                if (block.constant(block.condition)) |taken| {
                    if (taken != 0) block.next = block.taken;
                    block.condition = ir.none;
                }
            }
            try blocks.append(gpa, block);
        }
        return Graph{
            .blocks = blocks.items,
            .index = index,
            .span = bytes[first..end],
            .prefix = entry - first,
            .origin = origin,
            .linked = header != null,
        };
    }
};

pub const Graph = struct {
    blocks: []ir.Block,
    index: []u32,
    span: []const u8,
    prefix: u32,
    origin: u64 = 0,
    linked: bool = false,
    tail: ?*const Tail = null,
    changed: ir.Mask = 0,
    loads: ir.Mask = 0,

    // Keep the callee and caller continuation in separate dense tables.
    // Their distance can be almost the full range of a rel32 operand.
    const Tail = struct {
        origin: u64,
        index: []u32,
        insns: []const ?x86.Insn,
    };

    pub fn appendTail(g: *Graph, gpa: std.mem.Allocator, origin: u64, d: Decoded) !void {
        const extra = try d.graphAt(gpa, origin, null, .none);
        const blocks = try gpa.alloc(ir.Block, g.blocks.len + extra.blocks.len);
        @memcpy(blocks[0..g.blocks.len], g.blocks);
        @memcpy(blocks[g.blocks.len..], extra.blocks);
        for (extra.index) |*index| {
            if (index.* != ir.none) index.* += @intCast(g.blocks.len);
        }
        const tail = try gpa.create(Tail);
        tail.* = .{ .origin = origin, .index = extra.index, .insns = d.insns };
        g.tail = tail;
        g.blocks = blocks;
    }

    pub fn indexSlot(g: Graph, offset: u64) ?*u32 {
        if (g.tail) |tail| {
            const at = offset -% tail.origin;
            if (at < tail.index.len - 1) return &tail.index[@intCast(at)];
        }
        const at = offset -% g.origin;
        return if (at < g.index.len) &g.index[@intCast(at)] else null;
    }

    pub fn blockIndex(g: Graph, offset: u64) u32 {
        if (g.linked and offset == g.blocks[0].start) return 0;
        return if (g.indexSlot(offset)) |slot| slot.* else ir.none;
    }

    pub fn successor(g: Graph, offset: u64) ?*ir.Block {
        const i = g.blockIndex(offset);
        return if (i == ir.none) null else &g.blocks[i];
    }

    pub fn edges(g: Graph, b: *const ir.Block) [2]u32 {
        return .{
            if (b.target == ir.none) g.blockIndex(b.next) else ir.none,
            if (b.condition != ir.none) g.blockIndex(b.taken) else ir.none,
        };
    }

    pub fn liveness(g: *Graph) void {
        for (g.blocks) |*b| {
            b.analyze(0);
            g.changed |= b.changed | b.saved;
        }
        g.loads = g.changed;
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
    }
};

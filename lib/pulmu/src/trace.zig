// SPDX-License-Identifier: GPL-2.0-or-later
//! Recover a path from observed function boundaries. A sample is
//! only a prediction. All instructions come from the decoder and all
//! nonconstant control transfers are guarded before they change state.
const std = @import("std");
const kw = @import("kw");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
const lift = @import("lift.zig");
const cfg = @import("graph.zig");

pub const Member = struct {
    pc: u64,
    prefix: u32,
    retired: u32,
    bytes: []u8,

    pub fn origin(m: Member) u64 {
        return m.pc - m.prefix;
    }

    fn decode(m: Member, at: u32) ?x86.Insn {
        var i = x86.at(m.bytes, at) orelse return null;
        if (i.isBranch()) i.target +%= m.origin();
        if (i.kind == .call and i.src == .imm) i.src.imm +%= m.origin();
        return i;
    }

    // Search by instruction count, remembering failed (depth, offset)
    // pairs so diamonds cannot cause exponential work. If several paths
    // are possible, a wrong choice takes the ordinary guarded exit.
    fn path(m: Member, gpa: std.mem.Allocator, target: u64) ![]Frame {
        const base = m.origin();
        const stack = try gpa.alloc(Frame, m.retired);
        var seen = try std.DynamicBitSetUnmanaged.initEmpty(gpa, m.retired * m.bytes.len);
        var depth: usize = 0;
        stack[0] = .{ .at = m.prefix };
        while (true) {
            const frame = &stack[depth];
            const key = depth * m.bytes.len + frame.at;
            if (!seen.isSet(key)) {
                if (m.decode(frame.at)) |i| {
                    const next = base + frame.at + i.raw.len;
                    const last = depth + 1 == stack.len;
                    if (i.endsPath()) {
                        if (last and (i.kind != .call or i.src != .imm or i.src.imm == target))
                            return stack;
                    } else {
                        const choices: [2]u64 = .{ if (i.kind == .jump) i.target else next, i.target };
                        const n: usize = if (i.kind == .branch) 2 else 1;
                        if (frame.tried < n) {
                            const to = choices[frame.tried];
                            frame.tried += 1;
                            if (last) {
                                if (to == target) return stack;
                            } else if (to >= base and to - base < m.bytes.len) {
                                depth += 1;
                                stack[depth] = .{ .at = @intCast(to - base) };
                            }
                            continue;
                        }
                    }
                }
                seen.set(key);
            }
            if (depth == 0) return error.NoPath;
            depth -= 1;
        }
    }
};

const Frame = struct {
    at: u32,
    tried: u2 = 0,
};

pub const Trace = struct {
    members: []const Member,
    blocks: []ir.Block,
    changed: ir.Mask,
    loads: ir.Mask,
    end: ?u64,
    continuation: ?cfg.Graph = null,

    // A fixed trace would have to guess which side of every conditional
    // follows the return. Instead, let both arms rejoin the same inlined
    // header. No instruction from the continuation is executed on a
    // failed call, return or page guard.
    pub fn withContinuation(gpa: std.mem.Allocator, members: []const Member, end: u64) !Trace {
        if (members.len != 3 or members[2].pc != end or members[0].pc == end) return error.NoPath;
        var path = try build(gpa, members[0..2], end);
        if (path.blocks.len != 1) return path;
        const tail = members[2];
        const d = (try cfg.Decoded.decode(gpa, tail.bytes, tail.prefix)) orelse return path;
        var g = try d.graphAt(gpa, tail.origin(), path.blocks[0]);
        if (g.blockIndex(end) != 1) return path;
        g.liveness();
        path.members = members;
        path.continuation = g;
        return path;
    }

    pub fn build(gpa: std.mem.Allocator, members: []const Member, end: ?u64) !Trace {
        if (members.len < 2) return error.NoPath;
        var blocks: std.ArrayList(ir.Block) = .empty;
        var block = ir.Block.init(gpa, members[0].pc);
        for (members, 0..) |m, j| {
            const target = if (j + 1 < members.len) members[j + 1].pc else end orelse members[0].pc;
            const path = try m.path(gpa, target);
            for (path, 0..) |frame, k| {
                const i = m.decode(frame.at).?;
                const next = m.origin() + frame.at + i.raw.len;
                const to = if (k + 1 == path.len) target else m.origin() + path[k + 1].at;
                block.count += 1;
                try lift.along(&block, i, next, to);
                block.next = to;
                if (block.count == kw.poll_interval) {
                    try blocks.append(gpa, block);
                    block = ir.Block.init(gpa, to);
                }
            }
        }
        if (block.count != 0) try blocks.append(gpa, block);
        var changed: ir.Mask = 0;
        var loads: ir.Mask = 0;
        for (blocks.items) |*b| {
            b.analyze(0);
            changed |= b.changed | b.saved;
        }
        for (blocks.items, 0..) |*b, j| {
            const live = if (j + 1 < blocks.items.len) blocks.items[j + 1].inputs else if (end == null) blocks.items[0].inputs else 0;
            b.analyze(live);
            loads |= b.reads;
        }
        return .{
            .members = members,
            .end = end,
            .blocks = blocks.items,
            .changed = changed,
            .loads = (loads | changed) & blocks.items[0].inputs,
        };
    }
};

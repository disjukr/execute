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

    // A packaged caller has one straight-line block ending in CALL
    // rel32. Prove the edge from the bytes, then include the callee's
    // whole available CFG. An escaping branch or a nested call leaves
    // the actual target in RIP, with the caller's push already visible.
    pub fn direct(gpa: std.mem.Allocator, members: []const Member, d: cfg.Decoded, resume_at: u32) !Trace {
        if (members.len != 2) return error.NoPath;
        const from = members[0];
        const to = members[1];
        if (resume_at >= from.bytes.len) return error.NoPath;
        const span = if (resume_at == 0) from.bytes.len else resume_at;
        const end = from.pc + span;
        if (from.prefix != 0 or to.prefix != 0 or from.retired > kw.poll_interval or
            (from.pc < to.pc + to.bytes.len and to.pc < from.pc + from.bytes.len)) return error.NoPath;
        var header = ir.Block.init(gpa, from.pc);
        var at: u32 = 0;
        while (at < span) {
            const i = from.decode(at) orelse return error.NoPath;
            at += i.raw.len;
            if (at > span) return error.NoPath;
            header.count += 1;
            if (at == span) {
                if (i.kind != .call or i.src != .imm or i.src.imm != to.pc or header.count != from.retired)
                    return error.NoPath;
                try lift.along(&header, i, end, to.pc);
            } else {
                if (i.isBranch() or i.endsPath()) return error.NoPath;
                try lift.instruction(&header, i, from.pc + at);
            }
        }
        header.next = to.pc;
        const rejoin: cfg.Decoded.Rejoin = if (resume_at == 0) .none else .{ .ret = end };
        var g = try d.graphAt(gpa, to.pc, header, rejoin);
        if (g.blockIndex(to.pc) != 1) return error.NoPath;
        if (resume_at != 0) {
            const tail = (try cfg.Decoded.decode(gpa, from.bytes[span..], 0)) orelse return error.NoPath;
            try g.appendTail(gpa, end, tail);
        }
        return .{
            .members = members,
            .end = end,
            .blocks = g.blocks[0..1],
            .continuation = g,
            .changed = 0,
            .loads = 0,
        };
    }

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
        var g = try d.graphAt(gpa, tail.origin(), path.blocks[0], .indirect);
        if (g.blockIndex(end) != 1) return path;
        g.liveness();
        path.members = members;
        path.continuation = g;
        return path;
    }

    // A PE import thunk has a single memory-indirect jump. Lift the
    // actual operand and guard its target before entering the DLL. The
    // destination is a full CFG and its indirect exits can go anywhere.
    pub fn forward(gpa: std.mem.Allocator, members: []const Member, d: cfg.Decoded) !Trace {
        const from = members[members.len - 2];
        const to = members[members.len - 1];
        const i = from.decode(0) orelse return error.NoPath;
        if (from.retired != 1 or from.prefix != 0 or i.raw.len != from.bytes.len or
            i.kind != .indirect or i.src != .address or
            (from.pc < to.origin() + to.bytes.len and to.origin() < from.pc + from.bytes.len)) return error.NoPath;
        var header = ir.Block.init(gpa, members[0].pc);
        var rejoin: cfg.Decoded.Rejoin = .none;
        if (members.len == 3) {
            // A hot caller preceding a thunk can itself be the return
            // address. Keep that loop in Wasm even when the callee has
            // arbitrarily many internal branches and loop iterations.
            const caller = members[0];
            if (caller.retired >= kw.poll_interval or caller.pc == from.pc or
                (caller.pc >= to.origin() and caller.pc < to.origin() + to.bytes.len)) return error.NoPath;
            const steps = try caller.path(gpa, from.pc);
            for (steps, 0..) |frame, k| {
                const op = caller.decode(frame.at).?;
                const next = caller.origin() + frame.at + op.raw.len;
                const last = k + 1 == steps.len;
                if (last and op.kind == .call and next == caller.pc) rejoin = .{ .ret = caller.pc };
                header.count += 1;
                try lift.along(&header, op, next, if (last) from.pc else caller.origin() + steps[k + 1].at);
            }
        }
        header.count += 1;
        try lift.along(&header, i, from.pc + i.raw.len, to.pc);
        header.next = to.pc;
        const g = try d.graphAt(gpa, to.origin(), header, rejoin);
        if (g.blockIndex(to.pc) != 1) return error.NoPath;
        return .{
            .members = members,
            .end = to.pc,
            .blocks = g.blocks[0..1],
            .continuation = g,
            .changed = 0,
            .loads = 0,
        };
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

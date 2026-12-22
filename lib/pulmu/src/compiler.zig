// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const cfg = @import("graph.zig");
const affine = @import("affine.zig");
const propagation = @import("sccp.zig");
const Flow = @import("flow.zig").Flow;
const backend = @import("emit.zig");
const memory_ssa = @import("memory.zig");
const trace = @import("trace.zig");

var arena = std.heap.ArenaAllocator.init(std.heap.wasm_allocator);
var input: []u8 = &.{};
var output: []const u8 = &.{};
var decoded: ?cfg.Decoded = null;
var graph: ?cfg.Graph = null;
var batches: []?*const affine.Batch = &.{};
var options: backend.Options = .{};
var scans: u32 = 0;
var folded: u32 = 0;
var unrolled: u32 = 0;
var propagated: propagation.Stats = .{};
var analysis: ?Flow = null;
var reused: u32 = 0;
var transfers: u32 = 0;
var proofs: memory_ssa.Stats = .{};
var fallthroughs: u32 = 0;

export fn prepare(len: u32) ?[*]u8 {
    _ = arena.reset(.retain_capacity);
    input = &.{};
    output = &.{};
    decoded = null;
    graph = null;
    batches = &.{};
    options = .{};
    scans = 0;
    folded = 0;
    unrolled = 0;
    propagated = .{};
    analysis = null;
    reused = 0;
    transfers = 0;
    proofs = .{};
    fallthroughs = 0;
    if (len == 0 or len > 4096) return null;
    input = arena.allocator().alloc(u8, len) catch return null;
    return input.ptr;
}

export fn resultSize() u32 {
    return @intCast(output.len);
}

export fn codeSize() u32 {
    return if (graph) |g| @intCast(g.span.len) else 0;
}

export fn codePrefix() u32 {
    return if (graph) |g| g.prefix else 0;
}

export fn foldedLoops() u32 {
    return folded;
}

export fn unrolledLoops() u32 {
    return unrolled;
}

export fn vectorScans() u32 {
    return scans;
}

export fn blockCount() u32 {
    return if (graph) |g| @intCast(g.blocks.len) else 0;
}

export fn entryCharge() u32 {
    return if (graph) |g| g.blocks[0].count else 0;
}

// The byte after a unique CALL, relative to the guarded span. A
// different path can still exit without calling. This is only a hint.
export fn callEnd() u32 {
    const d = decoded orelse return 0;
    return (d.call_end orelse return 0) - d.first;
}

// Allocation-free indications that the optional whole-function passes
// could do work. Skip sampling straight-line register-only translations.
export fn opportunities() u32 {
    const g = graph orelse return 0;
    var hints: u32 = if (g.blocks.len > 1) 1 else 0;
    if (scans != 0) hints |= 4;
    if (decoded.?.calls) hints |= 16;
    if (g.blocks.len == 1 and g.blocks[0].count == 1) {
        const i = decoded.?.insns[decoded.?.entry].?;
        if (i.kind == .indirect and i.src == .address) hints |= 32;
    }
    var probes: usize = 0;
    for (g.blocks, 0..) |b, i| {
        if (b.condition != @import("ir.zig").none and g.blockIndex(b.taken) <= i) hints |= 8;
        if (probes < 2) {
            for (b.nodes.items) |node| {
                if (node.e.op == .probe_read or node.e.op == .probe_write) probes += 1;
                if (probes == 2) break;
            }
        }
    }
    if (probes >= 2) hints |= 2;
    return hints;
}

export fn nodeCount(live: bool) u32 {
    var n: u32 = 0;
    const g = graph orelse return 0;
    for (g.blocks) |b| {
        for (b.nodes.items) |node| {
            if (!live or node.live != .dead) n += 1;
        }
    }
    return n;
}

// Keep the compiler import-free. The driver can time individual passes
// without crossing a JS boundary for every block or instruction.
export fn decode(offset: u32, page_left: u32) bool {
    if (offset >= input.len or page_left > 4096) return false;
    const boundary = if (page_left == 0) input.len else offset + page_left;
    decoded = cfg.Decoded.region(arena.allocator(), input, offset, boundary) catch return false;
    const d = decoded orelse return false;
    if (boundary - d.first > 4096) return false;
    options.split = if (boundary < d.end) @intCast(boundary - d.first) else 0;
    return true;
}

export fn lift() bool {
    const d = decoded orelse return false;
    graph = d.graph(arena.allocator()) catch return false;
    return true;
}

export fn sccp() bool {
    const g = if (graph) |*g| g else return false;
    propagated = propagation.run(arena.allocator(), g) catch return false;
    return true;
}

export fn propagatedConstants() u32 {
    return propagated.constants;
}

export fn foldedBranches() u32 {
    return propagated.folded;
}

export fn removedBlocks() u32 {
    return propagated.removed;
}

export fn placement(length: u32, displacement: i64) bool {
    const g = if (graph) |*g| g else return false;
    fallthroughs = @import("placement.zig").arrange(arena.allocator(), g, length, displacement) catch return false;
    return true;
}

export fn newFallthroughs() u32 {
    return fallthroughs;
}

export fn controlFlow() bool {
    const g = graph orelse return false;
    const gpa = arena.allocator();
    var flow = Flow.init(gpa, g) catch return false;
    flow.findLoops(gpa, g) catch return false;
    analysis = flow;
    return true;
}

export fn loopCount() u32 {
    return if (analysis) |flow| flow.loops else 0;
}

export fn gvn() bool {
    const g = graph orelse return false;
    const flow = analysis orelse return false;
    reused = @import("values.zig").eliminate(arena.allocator(), g, flow, &transfers) catch return false;
    return true;
}

export fn reusedValues() u32 {
    return reused;
}

export fn removedTransfers() u32 {
    return transfers;
}

export fn memorySSA() bool {
    const g = graph orelse return false;
    const flow = analysis orelse return false;
    proofs = memory_ssa.run(arena.allocator(), g, flow) catch return false;
    return true;
}

export fn removedGuards() u32 {
    return proofs.guards;
}

export fn memoryPhis() u32 {
    return proofs.phis;
}

export fn subranges() u32 {
    return proofs.subranges;
}

export fn liveness() bool {
    const g = if (graph) |*g| g else return false;
    g.liveness();
    return true;
}

export fn vectorize() bool {
    const g = graph orelse return false;
    for (g.blocks[@intFromBool(g.linked)..]) |*b| {
        var relative = b.*;
        var origin = g.origin;
        var insns = decoded.?.insns;
        if (g.tail) |tail| {
            if (b.start -% tail.origin < tail.index.len - 1) {
                origin = tail.origin;
                insns = tail.insns;
            }
        }
        relative.start -= origin;
        relative.taken -%= origin;
        b.scan = @import("scan.zig").recognize(&relative, insns);
        if (b.scan != null) scans += 1;
    }
    return true;
}

export fn loops(read_loops: bool) bool {
    const gpa = arena.allocator();
    const g = graph orelse return false;
    for (g.blocks, 0..) |*b, i| {
        const batch = (affine.plan(gpa, b, read_loops) catch return false) orelse continue;
        if (batches.len == 0) {
            batches = gpa.alloc(?*const affine.Batch, g.blocks.len) catch return false;
            @memset(batches, null);
        }
        const saved = gpa.create(affine.Batch) catch return false;
        saved.* = batch;
        batches[i] = saved;
        if (batch.unrolled) unrolled += 1 else folded += 1;
    }
    return true;
}

export fn licm() bool {
    const g = graph orelse return false;
    const flow = analysis orelse return false;
    if (flow.loops == 0) return true;
    const gpa = arena.allocator();
    const layout = @import("layout.zig").Layout.init(gpa, g) catch return false;
    options.layout = layout;
    options.motion = @import("motion.zig").Plan.init(gpa, g, flow, layout) catch return false;
    return true;
}

export fn hoisted() u32 {
    return options.motion.moved;
}

export fn hoistedProbes() u32 {
    return options.motion.probes;
}

export fn emit(repeat_scan: bool) ?[*]const u8 {
    const g = graph orelse return null;
    options.batches = batches;
    options.repeat_scan = repeat_scan;
    output = backend.emit(arena.allocator(), g, options) catch return null;
    return output.ptr;
}

// Optional linked-image analysis. Return counts followed by pairs of
// direct call sites and destinations, relative to the snapshot origin.
// Keep this out of the ordinary runtime translation path.
export fn linkedInfo() ?[*]const u32 {
    const g = graph orelse return null;
    const insns = decoded.?.insns;
    const info = arena.allocator().alloc(u32, 6 + 2 * g.blocks.len) catch return null;
    @memset(info[0..6], 0);
    for (g.blocks) |*b| {
        info[0] += b.count;
        var at: usize = @intCast(b.start);
        for (0..b.count) |_| {
            const i = insns[at] orelse return null;
            switch (i.kind) {
                .call => if (i.src == .imm) {
                    const pos = 6 + info[5] * 2;
                    info[pos] = @intCast(at);
                    info[pos + 1] = @truncate(i.src.imm);
                    info[5] += 1;
                } else {
                    info[1] += 1;
                },
                .ret => info[2] += 1,
                .indirect => info[3] += 1,
                else => {},
            }
            at += i.raw.len;
        }
        if (b.target == @import("ir.zig").none) {
            if (g.successor(b.next) == null) info[4] += 1;
            if (b.condition != @import("ir.zig").none and g.successor(b.taken) == null) info[4] += 1;
        }
    }
    return info.ptr;
}

// The worker packs one little-endian header before each live snapshot.
// Unbound traces use the current worker's PCs. Portable traces use
// RVAs and each foreign image has its own immutable Wasm global.
export fn compileTrace() ?[*]const u8 {
    return compileMembers(.{});
}

export fn compileForward() ?[*]const u8 {
    return compileMembers(.{ .forward = true });
}

export fn compileDirect(resume_at: u32) ?[*]const u8 {
    return compileMembers(.{ .direct = true, .resume_at = resume_at });
}

export fn compilePath(end: u64, continuation: bool, packaged: bool) ?[*]const u8 {
    if (end >> 47 != 0) return null;
    return compileMembers(.{ .end = end, .continuation = continuation, .packaged = packaged });
}

export fn compileBound(end: u64, open: bool, continuation: bool, forward: bool) ?[*]const u8 {
    if (end >> 32 != 0 or (continuation and !open) or (open and forward)) return null;
    return compileMembers(.{ .end = if (open) end else null, .continuation = continuation, .forward = forward, .bound = true });
}

const TraceOptions = struct {
    end: ?u64 = null,
    continuation: bool = false,
    packaged: bool = false,
    forward: bool = false,
    direct: bool = false,
    resume_at: u32 = 0,
    bound: bool = false,
};

fn compileMembers(opt: TraceOptions) ?[*]const u8 {
    const gpa = arena.allocator();
    var members: std.ArrayList(trace.Member) = .empty;
    var bindings: u32 = 0;
    var rest = input;
    while (rest.len != 0) {
        if (rest.len < 16) return null;
        var pc = std.mem.readInt(u64, rest[0..8], .little);
        const pre = std.mem.readInt(u16, rest[8..10], .little);
        const retired = std.mem.readInt(u16, rest[10..12], .little);
        const len = std.mem.readInt(u32, rest[12..16], .little);
        rest = rest[16..];
        if (retired == 0 or retired > len or len > rest.len or pre >= len) return null;
        if (pc >> 47 != 0 or pre > pc & 4095 or (pc + len - pre - 1) >> 47 != 0) return null;
        if (opt.bound) {
            const image: u32 = @intCast(pc >> 32);
            if (image > bindings + 1 or (members.items.len == 0 and image != 0)) return null;
            bindings = @max(bindings, image);
            pc = @import("relocation.zig").expand(image, @truncate(pc));
        }
        members.append(gpa, .{ .pc = pc, .prefix = pre, .retired = retired, .bytes = rest[0..len] }) catch return null;
        rest = rest[len..];
    }
    if (opt.forward or opt.direct) {
        if (members.items.len != 2 and members.items.len != 3) return null;
        const to = members.items[members.items.len - 1];
        decoded = cfg.Decoded.decode(gpa, to.bytes, to.prefix) catch return null;
        const d = decoded orelse return null;
        var path = if (opt.direct)
            trace.Trace.direct(gpa, members.items, d, opt.resume_at) catch return null
        else
            trace.Trace.forward(gpa, members.items, d) catch return null;
        graph = path.continuation;
        if (!vectorize() or !sccp() or !controlFlow() or !gvn() or !memorySSA() or
            !liveness() or !licm() or !loops(true)) return null;
        path.continuation = graph;
        path.blocks = graph.?.blocks[0..1];
        options.batches = batches;
        options.repeat_scan = true;
        output = backend.emitTrace(gpa, path, true, bindings, options) catch return null;
        return output.ptr;
    }
    const path = if (opt.continuation)
        trace.Trace.withContinuation(gpa, members.items, opt.end.?) catch return null
    else
        trace.Trace.build(gpa, members.items, opt.end) catch return null;
    if (opt.packaged and (path.members.len != 2 or path.members[0].prefix != 0 or path.blocks.len != 1)) return null;
    output = backend.emitTrace(gpa, path, opt.packaged, bindings, .{}) catch return null;
    return output.ptr;
}

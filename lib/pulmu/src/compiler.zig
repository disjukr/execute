// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const Graph = @import("graph.zig").Graph;
const emit = @import("emit.zig").emit;
const trace = @import("trace.zig");

var arena = std.heap.ArenaAllocator.init(std.heap.wasm_allocator);
var input: []u8 = &.{};
var output: []const u8 = &.{};
var span: u32 = 0;
var prefix: u32 = 0;
var folded: u32 = 0;
var unrolled: u32 = 0;

export fn prepare(len: u32) ?[*]u8 {
    _ = arena.reset(.retain_capacity);
    input = &.{};
    output = &.{};
    span = 0;
    prefix = 0;
    folded = 0;
    unrolled = 0;
    if (len == 0 or len > 4096) return null;
    input = arena.allocator().alloc(u8, len) catch return null;
    return input.ptr;
}

export fn resultSize() u32 {
    return @intCast(output.len);
}

export fn codeSize() u32 {
    return span;
}

export fn codePrefix() u32 {
    return prefix;
}

export fn foldedLoops() u32 {
    return folded;
}

export fn unrolledLoops() u32 {
    return unrolled;
}

export fn compile(offset: u32) ?[*]const u8 {
    const gpa = arena.allocator();
    const graph = (Graph.build(gpa, input, offset) catch return null) orelse return null;
    output = emit(gpa, graph, &folded, &unrolled) catch return null;
    span = @intCast(graph.span.len);
    prefix = graph.prefix;
    return output.ptr;
}

// The worker packs one little-endian header before each live snapshot.
// A call may enter a DLL more than 4 GiB from its caller. PCs belong
// to the current worker only. Persistent profiles still use image RVAs.
export fn compileTrace() ?[*]const u8 {
    const gpa = arena.allocator();
    var members: std.ArrayList(trace.Member) = .empty;
    var rest = input;
    while (rest.len != 0) {
        if (rest.len < 16) return null;
        const pc = std.mem.readInt(u64, rest[0..8], .little);
        const pre = std.mem.readInt(u16, rest[8..10], .little);
        const retired = std.mem.readInt(u16, rest[10..12], .little);
        const len = std.mem.readInt(u32, rest[12..16], .little);
        rest = rest[16..];
        if (retired == 0 or retired > len or len > rest.len or pre >= len) return null;
        if (pc >> 47 != 0 or pre > pc & 4095 or len - pre > 4096 - (pc & 4095)) return null;
        members.append(gpa, .{ .pc = pc, .prefix = pre, .retired = retired, .bytes = rest[0..len] }) catch return null;
        rest = rest[len..];
    }
    const cycle = trace.Trace.build(gpa, members.items) catch return null;
    output = @import("emit.zig").emitTrace(gpa, cycle) catch return null;
    return output.ptr;
}

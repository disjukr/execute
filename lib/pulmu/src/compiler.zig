// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const Graph = @import("graph.zig").Graph;
const emit = @import("emit.zig").emit;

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

// SPDX-License-Identifier: GPL-2.0-or-later
//! Minimal binary writer for a single, relocatable memory64 function.
//! Addresses and integer expressions are i64. A string comparison may
//! also need one v128 scratch local to reuse a single guest read.
const std = @import("std");

pub const Code = struct {
    gpa: std.mem.Allocator,
    data: std.ArrayList(u8) = .empty,
    failed: bool = false,
    bindings: u32 = 0,
    last_set: ?struct { index: usize, start: usize, end: usize } = null,

    pub fn byte(c: *Code, n: u8) void {
        c.data.append(c.gpa, n) catch {
            c.failed = true;
        };
    }

    pub fn bytes(c: *Code, s: []const u8) void {
        c.data.appendSlice(c.gpa, s) catch {
            c.failed = true;
        };
    }

    pub fn uint(c: *Code, value: usize) void {
        var n = value;
        while (n >= 128) : (n >>= 7) c.byte(@as(u8, @truncate(n)) | 0x80);
        c.byte(@intCast(n));
    }

    pub fn lit(c: *Code, value: u64) void {
        c.byte(0x42);
        var n: i64 = @bitCast(value);
        while (true) {
            const v: u8 = @as(u8, @truncate(@as(u64, @bitCast(n)))) & 0x7f;
            n >>= 7;
            if ((n == 0 and v < 64) or (n == -1 and v >= 64)) {
                c.byte(v);
                return;
            }
            c.byte(v | 0x80);
        }
    }

    pub fn indexed(c: *Code, op: u8, n: usize) void {
        c.byte(op);
        c.uint(n);
    }
    pub fn get(c: *Code, n: usize) void {
        // Fuse adjacent local.set/local.get without pattern matching the
        // bytes of immediates or assuming a one-byte local index.
        if (c.last_set) |prev| {
            if (!c.failed and prev.index == n and prev.end == c.data.items.len) {
                c.data.items[prev.start] = 0x22; // local.tee
                c.last_set = null;
                return;
            }
        }
        c.indexed(0x20, n);
    }
    pub fn set(c: *Code, n: usize) void {
        const start = c.data.items.len;
        c.indexed(0x21, n);
        c.last_set = .{ .index = n, .start = start, .end = c.data.items.len };
    }
    pub fn mem(c: *Code, op: u8, alignment: u8, offset: usize) void {
        c.byte(op);
        c.byte(alignment);
        c.uint(offset);
    }
    pub fn load(c: *Code, base: usize, offset: usize) void {
        c.get(base);
        c.mem(0x29, 3, offset);
    }
    pub fn rejectIf(c: *Code) void {
        c.bytes("\x04\x40\x42\x00\x0f\x0b"); // if return 0 end
    }

    pub fn module(c: *Code, locals: u32, trace: bool, vector: ?u32) ![]const u8 {
        if (c.failed) return error.OutOfMemory;
        var m = Code{ .gpa = c.gpa };
        m.bytes("\x00asm\x01\x00\x00\x00");
        // (func (param i64 i64 i64 i64 i64 i64 i64) (result i64))
        m.bytes(if (trace) "\x01\x13\x02" else "\x01\x0c\x01");
        m.bytes("\x60\x07\x7e\x7e\x7e\x7e\x7e\x7e\x7e\x01\x7e");
        if (trace) m.bytes("\x60\x03\x7e\x7e\x7e\x01\x7e");
        // (import "env" "memory" (memory i64 0 262144 shared))
        const memory = "\x03env\x06memory\x02\x07\x00\x80\x80\x10";
        const page = "\x03env\x04page\x00\x01";
        if (c.bindings == 0) {
            m.bytes(if (trace) "\x02\x1d\x02" else "\x02\x12\x01");
            m.bytes(memory);
            if (trace) m.bytes(page);
        } else {
            // Each instance supplies immutable i64 DLL bases by index.
            std.debug.assert(trace);
            var imports = Code{ .gpa = c.gpa };
            imports.uint(2 + c.bindings);
            imports.bytes(memory);
            imports.bytes(page);
            for (1..c.bindings + 1) |i| {
                var buf: [16]u8 = undefined;
                const name = std.fmt.bufPrint(&buf, "{d}", .{i}) catch unreachable;
                imports.bytes("\x03env");
                imports.uint(name.len);
                imports.bytes(name);
                imports.bytes("\x03\x7e\x00");
            }
            if (imports.failed) return error.OutOfMemory;
            m.indexed(2, imports.data.items.len);
            m.bytes(imports.data.items);
        }
        m.bytes("\x03\x02\x01\x00\x07\x05\x01\x01f\x00");
        m.byte(@intFromBool(trace));
        var decl = Code{ .gpa = c.gpa };
        if (vector) |at| {
            decl.byte(3);
            decl.uint(at);
            decl.bytes("\x7e\x01\x7b");
            decl.uint(locals - at - 1);
        } else {
            decl.byte(1);
            decl.uint(locals);
        }
        decl.byte(0x7e);
        const len = decl.data.items.len + c.data.items.len;
        const size_bytes = if (len == 0) 1 else (64 - @clz(len) + 6) / 7;
        m.indexed(10, 1 + size_bytes + len);
        m.byte(1);
        m.uint(len);
        m.bytes(decl.data.items);
        m.bytes(c.data.items);
        if (m.failed or decl.failed) return error.OutOfMemory;
        return m.data.items;
    }
};

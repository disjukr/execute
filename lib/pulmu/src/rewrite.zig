// SPDX-License-Identifier: GPL-2.0-or-later
//! Replay immutable expressions through the local simplifier after a
//! whole-function pass changes their operands. Rebuild every guard at the
//! original effect, including values needed only on a side exit.
const ir = @import("ir.zig");
const Ref = ir.Ref;
pub const Constants = [ir.slots]?u64;

fn remap(map: []const Ref, r: Ref) Ref {
    return if (r == ir.none) ir.none else map[r];
}

pub const Aliases = struct {
    refs: []const Ref,
    ids: []const Ref,
    transfers: *u32,
};

fn state(map: []const Ref, old: ir.State, aliases: ?Aliases) ir.State {
    var new: ir.State = undefined;
    for (old, 0..) |r, i| {
        // An untouched slot still holds its entry value in the argument
        // local. Do not add a constant store to every intervening exit.
        new[i] = if (r == i) r else map[r];
        // An incoming argument can be equal to an expression or another
        // argument on every predecessor. Prefer leaving the slot alone
        // even when the canonical value number uses a different slot.
        if (aliases) |a| {
            if (r != i and a.ids[r] == a.ids[i]) {
                new[i] = @intCast(i);
                a.transfers.* += 1;
            }
        }
    }
    return new;
}

fn simplify(b: *ir.Block, e: ir.Expr) !Ref {
    return switch (e.op) {
        .constant, .rip, .fs, .gs, .control => b.value(e),
        .popcnt, .bswap, .extend8, .extend16, .extend32 => b.unary(e.op, e.a),
        .select => b.select(e.c, e.a, e.b),
        else => b.binary(e.op, e.a, e.b),
    };
}

fn redundant(b: *const ir.Block, e: ir.Expr) bool {
    return switch (e.op) {
        .check_edge => e.a == e.b,
        .check_aligned => (b.constant(e.a) orelse return false) & 15 == 0,
        .check_target => (b.constant(e.a) orelse return false) >> 47 == 0,
        else => false,
    };
}

pub fn block(old: *ir.Block, args: ?*const Constants, aliases: ?Aliases) !void {
    var b = ir.Block.init(old.gpa, old.start);
    b.next = old.next;
    b.taken = old.taken;
    b.count = old.count;
    b.scan = old.scan;
    const map = try b.gpa.alloc(Ref, ir.slots + old.nodes.items.len);
    for (0..ir.slots) |i| {
        map[i] = @intCast(i);
        if (aliases) |a| {
            if (a.refs[i] != ir.none) map[i] = a.refs[i];
        }
        if (args) |values| {
            if (values[i]) |k| map[i] = try b.imm(k);
        }
    }
    var prior: ?*const ir.Snapshot = null;
    var snapshot: ?*ir.Snapshot = null;
    for (old.nodes.items, 0..) |node, i| {
        const result = &map[ir.slots + i];
        if (aliases) |a| {
            if (a.refs[ir.slots + i] != ir.none) {
                result.* = map[a.refs[ir.slots + i]];
                continue;
            }
        }
        var e = node.e;
        e.a = remap(map, e.a);
        e.b = remap(map, e.b);
        e.c = remap(map, e.c);
        if (!e.op.ordered()) {
            result.* = try simplify(&b, e);
            continue;
        }
        if (redundant(&b, e)) {
            result.* = ir.none;
            continue;
        }
        if (node.guard) |s| {
            if (s != prior) {
                snapshot = try b.gpa.create(ir.Snapshot);
                snapshot.?.* = .{ .state = state(map, s.state, aliases), .offset = s.offset, .retired = s.retired };
                prior = s;
            }
        }
        result.* = try b.effect(e, if (node.guard != null) snapshot else null);
    }
    b.state = state(map, old.state, aliases);
    b.target = remap(map, old.target);
    b.condition = remap(map, old.condition);
    if (b.condition != ir.none) {
        if (b.constant(b.condition)) |k| {
            if (k != 0) b.next = b.taken;
            b.condition = ir.none;
        }
    }
    old.* = b;
}

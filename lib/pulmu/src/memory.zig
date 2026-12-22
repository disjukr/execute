// SPDX-License-Identifier: GPL-2.0-or-later
//! Memory SSA for the read and write translation caches. A successful
//! probe defines a range in one address space. At a join, a phi keeps
//! only facts implied on every incoming edge. Guest data has a separate
//! ordered chain: even a load immediately following a store is observable.
//!
//! The mapping lease and CPU-local TLB last for a single invocation. The
//! generated code cannot refill a TLB, call the host or cross a failed
//! epoch check. A miss always leaves the invocation.
const std = @import("std");
const ir = @import("ir.zig");
const Graph = @import("graph.zig").Graph;
const Values = @import("values.zig").Values;
const Flow = @import("flow.zig").Flow;
const Allocator = std.mem.Allocator;

pub const Stats = struct { guards: u32 = 0, phis: u32 = 0, subranges: u32 = 0 };

const Address = struct {
    base: ir.Ref,
    displacement: u64 = 0,

    fn offset(a: Address, d: u64) Address {
        return .{ .base = a.base, .displacement = a.displacement +% d };
    }

    fn canonical(b: *const ir.Block, ids: []const ir.Ref, roots: []const Address, n: ir.Node, id: ir.Ref) Address {
        const e = n.e;
        if (e.op == .constant) return .{ .base = ir.none, .displacement = e.imm };
        if (e.op == .add or e.op == .sub) {
            if (b.constant(e.b)) |k| {
                return roots[ids[e.a]].offset(if (e.op == .add) k else 0 -% k);
            }
        }
        return .{ .base = id };
    }
};

const Fact = struct {
    op: ir.Op,
    addr: Address,
    bytes: u64,
    // Different successful probes can prove the same access on separate
    // arms. Only a unique defining probe has a reusable Wasm local.
    source: ?*ir.Node,

    fn covers(proof: Fact, access: Fact) bool {
        if (proof.op != access.op or proof.addr.base != access.addr.base) return false;
        const delta = access.addr.displacement -% proof.addr.displacement;
        if (proof.op == .check_aligned) return delta & 15 == 0;
        return proof.bytes >= access.bytes and delta <= proof.bytes - access.bytes;
    }
};

const Version = struct { fact: Fact, prior: ?*const Version };
const State = ?*const Version;

fn define(gpa: Allocator, prior: State, fact: Fact) !State {
    const version = try gpa.create(Version);
    version.* = .{ .prior = prior, .fact = fact };
    return version;
}

fn lookup(state: State, access: Fact) ?Fact {
    var cursor = state;
    while (cursor) |version| : (cursor = version.prior) {
        if (version.fact.covers(access)) return version.fact;
    }
    return null;
}

fn incoming(gpa: Allocator, flow: Flow, states: []const State, i: u32, stats: *Stats) !State {
    if (i == 0) return null;
    const block = flow.info[i];
    if (block.preds.items.len == 1) return states[block.idom];
    // At a loop header rely only on dominating definitions. There is no
    // assumption that a previous lap or a particular latch has run.
    const common = states[block.idom];
    for (block.preds.items) |p| {
        if (flow.info[p].rank >= block.rank or states[p] == common) return common;
    }
    var result = common;
    var cursor = states[block.preds.items[0]];
    next: while (cursor != common) : (cursor = cursor.?.prior) {
        var fact = cursor.?.fact;
        for (block.preds.items[1..]) |p| {
            const other = lookup(states[p], fact) orelse continue :next;
            if (other.source != fact.source) fact.source = null;
        }
        result = try define(gpa, result, fact);
        stats.phis += 1;
    }
    return result;
}

pub fn run(gpa: Allocator, g: Graph, flow: Flow) !Stats {
    var stats = Stats{};
    var count: usize = 0;
    for (g.blocks) |b| {
        for (b.nodes.items) |n| switch (n.e.op) {
            .probe_read, .probe_write, .check_aligned => count += 1,
            else => {},
        };
    }
    if (count < 2) return stats;
    const values = try Values.init(gpa, g, flow);
    const roots = try gpa.alloc(Address, values.count);
    for (roots, 0..) |*addr, id| addr.* = .{ .base = @intCast(id) };
    const states = try gpa.alloc(State, g.blocks.len);
    for (flow.order) |i| {
        const b = &g.blocks[i];
        const ids = values.blocks[i];
        var state = try incoming(gpa, flow, states, i, &stats);
        for (b.nodes.items, ir.slots..) |*n, r| {
            const id = ids[r];
            roots[id] = Address.canonical(b, ids, roots, n.*, id);
            const op = n.e.op;
            if (op != .probe_read and op != .probe_write and op != .check_aligned) continue;
            const fact = Fact{ .op = op, .addr = roots[ids[n.e.a]], .bytes = n.e.imm, .source = n };
            const proof = lookup(state, fact) orelse {
                state = try define(gpa, state, fact);
                continue;
            };
            stats.guards += 1;
            n.guard = null;
            if (op == .check_aligned) {
                n.live = .dead;
            } else if (proof.source) |source| {
                const delta = fact.addr.displacement -% proof.addr.displacement;
                if (delta != 0) stats.subranges += 1;
                source.pinned = true;
                n.translation = source;
                n.e.a = ir.none;
                n.e.imm = delta;
            }
        }
        states[i] = state;
    }
    return stats;
}
